"""Restore points for QEMU machines: freeze a machine's disks behind
qcow2 overlays and roll back to that moment later.

How it works, per disk (only while every QEMU using the disk is stopped):

- **set**: `hd0.qcow2` moves to `restore-point/hd0.qcow2` and becomes a
  read-only base. A new, empty `hd0.qcow2` is created in its place as an
  overlay on that base (backing path relative, `restore-point/hd0.qcow2`).
  The machine's config files are not touched: every launcher (amiga-fleet,
  kyvos, a project's own script) opens `hd0.qcow2` as before and QEMU
  follows the backing chain. From then on all writes land in the overlay.
- **rollback**: the overlay is replaced by a new empty one. Sub-second
  whatever the disk size.
- **set again** (`replace=True`): the overlay is committed into the base,
  which moves the restore point to now.
- **remove**: the overlay is committed into the base and the base moves
  back to `hd0.qcow2`: the machine keeps its current state and is a plain
  disk again.

Files the machine boots from (`-device loader,file=`, `-initrd`) inside
the machine folder are copied into `restore-point/` on set and copied
back on rollback, so a Kickstart changed since the set point is restored
with the disk.

What is covered: qcow2 disks that only machines configured in the
target's `qemu_config` folder use (its own disks, or a disk elsewhere
that only it boots; the base goes in `restore-point/` beside each disk).
Raw images, `fat:` folders, read-only and CD-ROM drives, and disks that
machines in other folders also use (such as a shared `work.qcow2`) are
left alone and reported as skipped.

Safety: every target in the fleet whose config uses one of the covered
files must be stopped (checked by our own process handle and by probing
the MCPd and QMP ports, so a guest started elsewhere counts too). On
Windows a file QEMU has open cannot be renamed or replaced, which is the
second line of defence: each disk is test-renamed before anything is
changed. A failed qemu-img leaves the machine as it was.
"""

from __future__ import annotations

import asyncio
import datetime as _dt
import filecmp
import json
import os
import shutil
import subprocess
import sys
from pathlib import Path
from typing import Any

from pydantic import BaseModel, Field

from ..errors import InternalError, InvalidParams, TargetError
from ..fleet import Fleet
from ..qemu.cmdline import _split_arg_string

#: Folder (inside the machine folder) that holds the restore point.
POINT_DIR = "restore-point"
#: Record of the boot files saved with the point.
POINT_FILE = "point.json"
#: qemu-img commit of a large overlay can take minutes.
QEMU_IMG_TIMEOUT_S = 3600.0


# ---------- result models -----------------------------------------------

class DiskState(BaseModel):
    path: str
    state: str
    """`set` (overlay on the restore point), `plain` (no restore point),
    or `foreign-backing` (an overlay on something else: left alone)."""
    changed_bytes: int | None = None
    """Size of the overlay file: roughly how much was written since the
    point was set."""


class SkippedFile(BaseModel):
    path: str
    reason: str


class BootFileState(BaseModel):
    path: str
    saved: bool
    changed: bool | None = None
    """True when the file differs from the copy saved with the point."""


class RestorePointStatus(BaseModel):
    target: str
    machine_dir: str
    point_dir: str
    has_point: bool
    created: str | None = None
    disks: list[DiskState] = Field(default_factory=list)
    boot_files: list[BootFileState] = Field(default_factory=list)
    skipped: list[SkippedFile] = Field(default_factory=list)
    shared_with: list[str] = Field(default_factory=list)
    """Other targets whose configs use one of the covered files."""


class RestorePointResult(BaseModel):
    target: str
    action: str
    disks: list[str] = Field(default_factory=list)
    boot_files: list[str] = Field(default_factory=list)
    skipped: list[SkippedFile] = Field(default_factory=list)
    shared_with: list[str] = Field(default_factory=list)
    detail: str = ""


# ---------- config parsing ----------------------------------------------

def _config_tokens(config_path: Path) -> list[str]:
    try:
        data = json.loads(config_path.read_text(encoding="utf-8"))
    except FileNotFoundError as e:
        raise InvalidParams(f"qemu_config not found: {config_path}") from e
    args: dict[str, str] = data.get("args", {}) or {}
    tokens: list[str] = []
    for value in args.values():
        if value and value.strip():
            tokens.extend(_split_arg_string(value))
    return tokens


def _opts(value: str) -> dict[str, str]:
    out: dict[str, str] = {}
    for part in value.split(","):
        k, sep, v = part.partition("=")
        out[k.strip()] = v.strip() if sep else ""
    return out


class _Drive(BaseModel):
    path: str
    fmt: str | None
    readonly: bool
    cdrom: bool


def _parse_config(config_path: Path) -> tuple[list[_Drive], list[str]]:
    """(drives, boot files) named by a kyvos config."""
    tokens = _config_tokens(config_path)
    drives: list[_Drive] = []
    boot: list[str] = []
    for i, tok in enumerate(tokens[:-1]):
        nxt = tokens[i + 1]
        if tok == "-drive":
            o = _opts(nxt)
            if "file" not in o or not o["file"]:
                continue
            ro = o.get("readonly")
            drives.append(_Drive(
                path=o["file"],
                fmt=o.get("format"),
                readonly=ro is not None and ro in ("", "on", "true", "yes"),
                cdrom=o.get("media") == "cdrom",
            ))
        elif tok == "-device" and nxt.split(",")[0] == "loader":
            f = _opts(nxt).get("file")
            if f:
                boot.append(f)
        elif tok == "-initrd":
            boot.append(nxt)
    return drives, boot


def _norm(p: str | Path) -> str:
    return os.path.normcase(os.path.abspath(str(p)))


def _inside(path: str, folder: Path) -> bool:
    return Path(_norm(path)).parent == Path(_norm(folder))


class _Plan(BaseModel):
    machine_dir: Path
    disks: list[Path]
    boot_files: list[Path]
    skipped: list[SkippedFile]


def _plan(config_path: Path, fleet: Fleet | None = None) -> _Plan:
    """What a restore point for this config covers.

    A qcow2 disk is covered when every fleet target that uses it has its
    config in this config's folder: a machine's own disks, a disk in
    another folder that only this machine boots (qemu-pegasos2 boots
    backup-peg2-upd3's), but not a `work.qcow2` that machines in other
    folders share. Without a fleet only disks in the folder count.
    Kickstart files are those in the folder named by any of the targets
    that use the covered disks, so a point set through one of several
    configs sharing a disk also saves the others' Kickstarts.
    """
    machine_dir = config_path.parent
    drives, boot = _parse_config(config_path)
    disks: list[Path] = []
    skipped: list[SkippedFile] = []
    seen: set[str] = set()
    for d in drives:
        key = _norm(d.path)
        if key in seen:
            continue
        seen.add(key)
        if d.path.startswith("fat:"):
            reason = "host folder (fat:), not a disk image"
        elif d.cdrom:
            reason = "CD-ROM"
        elif d.readonly:
            reason = "read-only drive"
        elif not d.path.lower().endswith(".qcow2") and d.fmt != "qcow2":
            reason = "not qcow2 (overlays need a qcow2 file in place)"
        elif fleet is None:
            if _inside(d.path, machine_dir):
                disks.append(Path(d.path))
                continue
            reason = "outside the machine folder"
        else:
            elsewhere = [
                u for u in _users_of(fleet, [Path(d.path)])
                if _config_dir(fleet, u) != _norm(machine_dir)
            ]
            if not elsewhere:
                disks.append(Path(d.path))
                continue
            reason = ("shared with machines in other folders: "
                      + ", ".join(elsewhere))
        skipped.append(SkippedFile(path=d.path, reason=reason))

    configs = [config_path]
    if fleet is not None and disks:
        configs += [
            Path(c) for u in _users_of(fleet, disks)
            if (c := fleet.target_config(u).qemu_config) is not None
        ]
    boot_files: list[Path] = []
    seen_boot: set[str] = set()
    for i, c in enumerate(configs):
        names = boot if i == 0 else _parse_config(c)[1]
        for b in names:
            if _norm(b) in seen_boot:
                continue
            seen_boot.add(_norm(b))
            if _inside(b, machine_dir):
                boot_files.append(Path(b))
            elif i == 0:
                skipped.append(SkippedFile(
                    path=b, reason="boot file outside the machine folder"))
    return _Plan(machine_dir=machine_dir, disks=disks,
                 boot_files=boot_files, skipped=skipped)


def _config_dir(fleet: Fleet, target: str) -> str:
    c = fleet.target_config(target).qemu_config
    return _norm(Path(c).parent) if c is not None else ""


# ---------- guards --------------------------------------------------------

def _users_of(fleet: Fleet, files: list[Path]) -> list[str]:
    """Every qemu target whose config names one of `files`."""
    want = {_norm(f) for f in files}
    users: list[str] = []
    for name in fleet.list_targets():
        cfg = fleet.target_config(name)
        if cfg.type != "qemu" or cfg.qemu_config is None:
            continue
        try:
            drives, boot = _parse_config(Path(cfg.qemu_config))
        except (InvalidParams, ValueError, OSError):
            continue
        named = {_norm(d.path) for d in drives} | {_norm(b) for b in boot}
        if named & want:
            users.append(name)
    return users


def _running(fleet: Fleet, target: str) -> bool:
    from .qemu import _can_connect

    proc = fleet.qemu_process(target)
    if proc is not None and proc.poll() is None:
        return True
    cfg = fleet.target_config(target)
    for chan in (cfg.channels.qmp, cfg.channels.mcpd):
        if chan is not None and chan.enabled and _can_connect(chan.host, chan.port, 1.0):
            return True
    return False


def _assert_stopped(fleet: Fleet, users: list[str]) -> None:
    running = [t for t in users if _running(fleet, t)]
    if running:
        raise TargetError(
            "stop QEMU first: these targets use the machine's files and are "
            f"running: {', '.join(running)}",
            data={"running": running},
        )


def _assert_not_open(path: Path) -> None:
    """Windows refuses to rename a file another process has open (QEMU
    included); try a rename and put it back. Elsewhere this proves
    nothing, and the port guard is all there is."""
    if not path.exists():
        return
    probe = path.with_name(path.name + ".rp-check")
    try:
        os.rename(path, probe)
    except OSError as e:
        raise TargetError(
            f"{path} is in use (a QEMU still has it open?): {e}",
            data={"path": str(path)},
        ) from e
    os.rename(probe, path)


# ---------- qemu-img ------------------------------------------------------

def _qemu_img(fleet: Fleet) -> Path:
    paths = fleet.config.paths
    if paths.qemu_img is not None:
        return Path(paths.qemu_img)
    if paths.qemu_binary is None:
        raise InvalidParams(
            "set paths.qemu_img (or paths.qemu_binary, with qemu-img beside it)")
    exe = "qemu-img.exe" if sys.platform == "win32" else "qemu-img"
    found = Path(paths.qemu_binary).parent / exe
    if not found.exists():
        raise InvalidParams(f"qemu-img not found at {found}; set paths.qemu_img")
    return found


async def _run_img(img: Path, args: list[str], cwd: Path) -> str:
    def go() -> subprocess.CompletedProcess[str]:
        return subprocess.run(
            [str(img), *args], cwd=str(cwd), capture_output=True, text=True,
            timeout=QEMU_IMG_TIMEOUT_S,
        )
    res = await asyncio.to_thread(go)
    if res.returncode != 0:
        raise InternalError(
            f"qemu-img {args[0]} failed: {(res.stderr or res.stdout).strip()}",
            data={"args": args, "returncode": res.returncode},
        )
    return res.stdout


async def _backing(img: Path, disk: Path) -> str | None:
    out = await _run_img(img, ["info", "--output=json", "-U", disk.name], disk.parent)
    info: dict[str, Any] = json.loads(out)
    b = info.get("backing-filename")
    return str(b) if b else None


def _base_of(disk: Path) -> Path:
    return disk.parent / POINT_DIR / disk.name


def _point_rel(disk: Path) -> str:
    return f"{POINT_DIR}/{disk.name}"


def _is_ours(backing: str | None, disk: Path) -> bool:
    return backing is not None and backing.replace("\\", "/") == _point_rel(disk)


async def _new_overlay(img: Path, disk: Path) -> None:
    """Create an empty overlay for `disk` on its restore-point base and
    put it in place. Built under a temporary name first, so a failure
    never leaves the machine without a disk."""
    tmp = disk.with_name(disk.name + ".rp-new")
    if tmp.exists():
        tmp.unlink()
    await _run_img(img, ["create", "-q", "-f", "qcow2", "-F", "qcow2",
                         "-b", _point_rel(disk), tmp.name], disk.parent)
    os.replace(tmp, disk)


# ---------- the point record ---------------------------------------------

def _read_point(point_dir: Path) -> dict[str, Any]:
    f = point_dir / POINT_FILE
    if not f.exists():
        return {}
    data: dict[str, Any] = json.loads(f.read_text(encoding="utf-8"))
    return data


def _write_point(point_dir: Path, data: dict[str, Any]) -> None:
    (point_dir / POINT_FILE).write_text(json.dumps(data, indent=2), encoding="utf-8")


def _target_plan(fleet: Fleet, target: str) -> tuple[_Plan, list[str]]:
    cfg = fleet.target_config(target)
    if cfg.type != "qemu" or cfg.qemu_config is None:
        raise InvalidParams(
            "restore points need a type=qemu target with qemu_config",
            data={"target": target},
        )
    plan = _plan(Path(cfg.qemu_config), fleet)
    users = _users_of(fleet, plan.disks + plan.boot_files)
    if target not in users:
        users.append(target)
    return plan, users


# ---------- tools ---------------------------------------------------------

async def restore_point_status(fleet: Fleet, target: str) -> RestorePointStatus:
    """What a restore point covers for `target` and what has changed."""
    plan, users = _target_plan(fleet, target)
    img = _qemu_img(fleet)
    point_dir = plan.machine_dir / POINT_DIR
    record = _read_point(point_dir)
    disks: list[DiskState] = []
    for d in plan.disks:
        if not d.exists():
            plan.skipped.append(SkippedFile(path=str(d), reason="file not found"))
            continue
        b = await _backing(img, d)
        if _is_ours(b, d):
            disks.append(DiskState(path=str(d), state="set",
                                   changed_bytes=d.stat().st_size))
        elif b:
            disks.append(DiskState(path=str(d), state="foreign-backing"))
        else:
            disks.append(DiskState(path=str(d), state="plain"))
    saved = set(record.get("boot_files", []))
    boot: list[BootFileState] = []
    for f in plan.boot_files:
        copy = point_dir / f.name
        if f.name in saved and copy.exists():
            boot.append(BootFileState(
                path=str(f), saved=True,
                changed=not (f.exists() and filecmp.cmp(f, copy, shallow=False))))
        else:
            boot.append(BootFileState(path=str(f), saved=False))
    return RestorePointStatus(
        target=target, machine_dir=str(plan.machine_dir),
        point_dir=str(point_dir),
        has_point=any(x.state == "set" for x in disks),
        created=record.get("created"),
        disks=disks, boot_files=boot, skipped=plan.skipped,
        shared_with=[u for u in users if u != target],
    )


async def restore_point_set(
    fleet: Fleet, target: str, *, replace: bool = False,
) -> RestorePointResult:
    """Make the machine's current disks and boot files the point that
    `rollback` returns to. With a point already set, `replace=True`
    moves it to now (commits the changes into the base); without it the
    call is refused."""
    plan, users = _target_plan(fleet, target)
    if not plan.disks:
        raise InvalidParams(
            "no qcow2 disk this machine has to itself to protect",
            data={"skipped": [s.model_dump() for s in plan.skipped]},
        )
    _assert_stopped(fleet, users)
    img = _qemu_img(fleet)
    point_dir = plan.machine_dir / POINT_DIR

    states: dict[Path, str | None] = {}
    for d in plan.disks:
        if not d.exists():
            raise InvalidParams(f"disk not found: {d}")
        _assert_not_open(d)
        states[d] = await _backing(img, d)
        if states[d] is not None and not _is_ours(states[d], d):
            raise InvalidParams(
                f"{d} is already an overlay on {states[d]!r}, not one of ours; "
                "left alone", data={"path": str(d)})
    already = [d for d, b in states.items() if b is not None]
    if already and not replace:
        raise InvalidParams(
            "a restore point is already set; pass replace=true to move it to "
            "now, or use qemu_rollback / qemu_restore_point_remove",
            data={"disks": [str(d) for d in already]},
        )

    point_dir.mkdir(exist_ok=True)
    for d, b in states.items():
        if b is not None:
            # Commit empties the overlay: the point is now.
            await _run_img(img, ["commit", "-q", d.name], d.parent)
            continue
        base = _base_of(d)
        base.parent.mkdir(exist_ok=True)
        if base.exists():
            raise InvalidParams(
                f"{base} exists but {d} is not an overlay on it; "
                "resolve by hand", data={"path": str(base)})
        os.rename(d, base)
        try:
            await _new_overlay(img, d)
        except Exception:
            os.rename(base, d)
            raise

    # Every Kickstart now present is part of the new point. Names a
    # previous point saved and this plan no longer lists stay in the
    # record, so remove still deletes their copies.
    saved: list[str] = []
    for f in plan.boot_files:
        if f.exists():
            shutil.copy2(f, point_dir / f.name)
            saved.append(f.name)
    old = _read_point(point_dir).get("boot_files", []) if already else []
    _write_point(point_dir, {
        "created": _dt.datetime.now().isoformat(timespec="seconds"),
        "set_by_target": target,
        "boot_files": sorted(set(saved) | set(old)),
    })
    return RestorePointResult(
        target=target, action="replaced" if already else "set",
        disks=[str(d) for d in plan.disks], boot_files=saved,
        skipped=plan.skipped, shared_with=[u for u in users if u != target],
    )


async def rollback(
    fleet: Fleet, target: str, *, confirm: bool = False,
) -> RestorePointResult:
    """Return the machine to its restore point: every change made to the
    covered disks since then is thrown away, and saved boot files are
    copied back. Destructive: requires confirm=True."""
    if not confirm:
        raise InvalidParams(
            "qemu.rollback discards every disk change since the restore "
            "point; pass confirm=true")
    plan, users = _target_plan(fleet, target)
    _assert_stopped(fleet, users)
    img = _qemu_img(fleet)
    point_dir = plan.machine_dir / POINT_DIR
    ours = []
    for d in plan.disks:
        if d.exists() and _is_ours(await _backing(img, d), d):
            _assert_not_open(d)
            ours.append(d)
    if not ours:
        raise InvalidParams("no restore point is set for this machine",
                            data={"target": target})
    for d in ours:
        await _new_overlay(img, d)
    restored: list[str] = []
    for name in _read_point(point_dir).get("boot_files", []):
        src = point_dir / name
        if src.exists():
            shutil.copy2(src, plan.machine_dir / name)
            restored.append(name)
    return RestorePointResult(
        target=target, action="rolled-back",
        disks=[str(d) for d in ours], boot_files=restored,
        skipped=plan.skipped, shared_with=[u for u in users if u != target],
    )


async def restore_point_remove(
    fleet: Fleet, target: str, *, confirm: bool = False,
) -> RestorePointResult:
    """Drop the restore point and keep the machine as it is now: the
    overlay is committed into the base and the base becomes the plain
    disk again. The saved boot files are deleted. Requires confirm=True
    (the point cannot be returned to afterwards)."""
    if not confirm:
        raise InvalidParams(
            "qemu.restore_point_remove deletes the restore point (the "
            "machine keeps its current state); pass confirm=true")
    plan, users = _target_plan(fleet, target)
    _assert_stopped(fleet, users)
    img = _qemu_img(fleet)
    point_dir = plan.machine_dir / POINT_DIR
    done: list[str] = []
    for d in plan.disks:
        if not (d.exists() and _is_ours(await _backing(img, d), d)):
            continue
        _assert_not_open(d)
        await _run_img(img, ["commit", "-q", "-d", d.name], d.parent)
        os.replace(_base_of(d), d)
        done.append(str(d))
        other = d.parent / POINT_DIR
        if other != point_dir and other.exists() and not any(other.iterdir()):
            other.rmdir()
    record = _read_point(point_dir)
    for name in record.get("boot_files", []):
        (point_dir / name).unlink(missing_ok=True)
    (point_dir / POINT_FILE).unlink(missing_ok=True)
    left = list(point_dir.iterdir()) if point_dir.exists() else []
    if point_dir.exists() and not left:
        point_dir.rmdir()
    if not done and not record:
        raise InvalidParams("no restore point is set for this machine",
                            data={"target": target})
    return RestorePointResult(
        target=target, action="removed", disks=done,
        boot_files=list(record.get("boot_files", [])),
        skipped=plan.skipped, shared_with=[u for u in users if u != target],
        detail=(f"left in {point_dir}: {[p.name for p in left]}" if left else ""),
    )
