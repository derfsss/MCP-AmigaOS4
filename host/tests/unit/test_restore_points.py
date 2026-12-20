"""Restore points (qcow2 overlays): config parsing everywhere, and a real
round trip with qemu-img / qemu-io where they are installed."""

from __future__ import annotations

import json
import os
import shutil
import socket
import subprocess
import sys
from pathlib import Path

import pytest

from amiga_fleet_mcp.config import (
    Config,
    McpdChannel,
    PathsConfig,
    TargetChannels,
    TargetConfig,
)
from amiga_fleet_mcp.errors import InvalidParams, TargetError
from amiga_fleet_mcp.fleet import Fleet
from amiga_fleet_mcp.tools import restore_points as rp


def _machine(root: Path, name: str = "m", *, shared: Path | None = None) -> Path:
    d = root / name
    d.mkdir()
    custom = (f"-drive file={d / 'hd0.qcow2'},if=none,id=vd0,format=qcow2 "
              "-device ide-hd,drive=vd0,bus=ide.0,unit=0")
    if shared is not None:
        custom += f" -drive file={shared},if=none,id=vd1,format=qcow2"
    custom += f" -drive file={d / 'cd.iso'},media=cdrom,if=none,id=cd"
    custom += f" -drive file={d / 'big.raw'},format=raw,if=none,id=r"
    cfg = {"args": {
        "machine": "-M amigaone",
        "loader": f"-device loader,addr=0x600000,file={d / 'kick.zip'}",
        "usbpath": "-drive file=fat:rw:S:\\temp,format=raw,if=none,id=u",
        "customargs": custom,
    }}
    (d / "config.json").write_text(json.dumps(cfg), encoding="utf-8")
    return d / "config.json"


def test_plan_covers_only_qcow2_inside_the_machine(tmp_path: Path) -> None:
    shared = tmp_path / "work.qcow2"
    cfg = _machine(tmp_path, shared=shared)
    plan = rp._plan(cfg)
    assert [p.name for p in plan.disks] == ["hd0.qcow2"]
    assert [p.name for p in plan.boot_files] == ["kick.zip"]
    reasons = {Path(s.path).name: s.reason for s in plan.skipped}
    assert "outside the machine folder" in reasons["work.qcow2"]
    assert reasons["cd.iso"] == "CD-ROM"
    assert "not qcow2" in reasons["big.raw"]
    assert any("fat:" in s.path for s in plan.skipped)


def test_users_of_finds_targets_sharing_a_disk(tmp_path: Path) -> None:
    a = _machine(tmp_path, "a")
    # A second config in the same folder (as vividus-a1 has three).
    b = a.parent / "config_b.json"
    b.write_text(a.read_text(encoding="utf-8"), encoding="utf-8")
    fleet = Fleet(Config(targets={
        "ta": TargetConfig(type="qemu", qemu_config=a),
        "tb": TargetConfig(type="qemu", qemu_config=b),
        "tc": TargetConfig(type="qemu", qemu_config=_machine(tmp_path, "c")),
    }))
    plan = rp._plan(a)
    assert sorted(rp._users_of(fleet, plan.disks)) == ["ta", "tb"]


def _write_cfg(path: Path, disks: list[Path], loader: Path | None = None) -> Path:
    custom = " ".join(f"-drive file={d},if=none,id=v{i},format=qcow2"
                      for i, d in enumerate(disks))
    args = {"customargs": custom}
    if loader is not None:
        args["loader"] = f"-device loader,addr=0x600000,file={loader}"
    path.parent.mkdir(exist_ok=True)
    path.write_text(json.dumps({"args": args}), encoding="utf-8")
    return path


def test_disk_only_this_machine_boots_is_covered_wherever_it_is(
        tmp_path: Path) -> None:
    # qemu-pegasos2 boots backup-peg2-upd3/hd0.qcow2 from its own folder;
    # QEMU_Machines/work.qcow2 is shared by machines in several folders.
    other_hd0 = tmp_path / "backup" / "hd0.qcow2"
    work = tmp_path / "work.qcow2"
    peg = _write_cfg(tmp_path / "peg" / "config.json", [other_hd0, work])
    a1 = _write_cfg(tmp_path / "a1" / "config.json", [tmp_path / "a1" / "hd0.qcow2", work])
    fleet = Fleet(Config(targets={
        "peg": TargetConfig(type="qemu", qemu_config=peg),
        "a1": TargetConfig(type="qemu", qemu_config=a1),
    }))
    plan = rp._plan(peg, fleet)
    assert plan.disks == [other_hd0]
    assert "shared with machines in other folders: a1" in plan.skipped[0].reason
    plan = rp._plan(a1, fleet)
    assert [p.name for p in plan.disks] == ["hd0.qcow2"]


def test_kickstarts_of_every_config_sharing_the_disk_are_saved(
        tmp_path: Path) -> None:
    d = tmp_path / "viv"
    hd0 = d / "hd0.qcow2"
    blob = _write_cfg(d / "config_blob.json", [hd0], d / "kickstart_board.zip")
    plain = _write_cfg(d / "config.json", [hd0], d / "kickstart.zip")
    fleet = Fleet(Config(targets={
        "blob": TargetConfig(type="qemu", qemu_config=blob),
        "plain": TargetConfig(type="qemu", qemu_config=plain),
    }))
    plan = rp._plan(blob, fleet)
    assert sorted(p.name for p in plan.boot_files) == [
        "kickstart.zip", "kickstart_board.zip"]


def test_guard_sees_a_sharing_guest_started_elsewhere(tmp_path: Path) -> None:
    d = tmp_path / "viv"
    hd0 = d / "hd0.qcow2"
    a = _write_cfg(d / "a.json", [hd0])
    b = _write_cfg(d / "b.json", [hd0])
    srv = socket.socket()
    srv.bind(("127.0.0.1", 0))
    srv.listen(1)
    port = srv.getsockname()[1]
    try:
        fleet = Fleet(Config(targets={
            "a": TargetConfig(type="qemu", qemu_config=a),
            "b": TargetConfig(type="qemu", qemu_config=b, channels=TargetChannels(
                mcpd=McpdChannel(endpoint=f"127.0.0.1:{port}"))),
        }))
        _, users = rp._target_plan(fleet, "a")
        assert sorted(users) == ["a", "b"]
        with pytest.raises(TargetError, match="running: b"):
            rp._assert_stopped(fleet, users)
    finally:
        srv.close()
    rp._assert_stopped(fleet, users)


@pytest.mark.asyncio
async def test_rollback_and_remove_need_confirm(tmp_path: Path) -> None:
    fleet = Fleet(Config(targets={
        "t": TargetConfig(type="qemu", qemu_config=_machine(tmp_path))}))
    with pytest.raises(InvalidParams, match="confirm"):
        await rp.rollback(fleet, "t")
    with pytest.raises(InvalidParams, match="confirm"):
        await rp.restore_point_remove(fleet, "t")


# ---------- real qemu-img round trip --------------------------------------

def _find(tool: str) -> Path | None:
    exe = tool + (".exe" if sys.platform == "win32" else "")
    env = os.environ.get("AMIGA_FLEET_QEMU_DIR")
    if env and (Path(env) / exe).exists():
        return Path(env) / exe
    w = shutil.which(tool)
    return Path(w) if w else None


QEMU_IMG = _find("qemu-img")
QEMU_IO = _find("qemu-io")
needs_qemu = pytest.mark.skipif(
    QEMU_IMG is None or QEMU_IO is None, reason="qemu-img / qemu-io not installed")


def _io(disk: Path, cmd: str) -> str:
    assert QEMU_IO is not None
    r = subprocess.run([str(QEMU_IO), "-f", "qcow2", "-c", cmd, str(disk)],
                       capture_output=True, text=True, check=True)
    return r.stdout + r.stderr


def _has(disk: Path, pattern: int) -> bool:
    return "verification failed" not in _io(disk, f"read -P {pattern:#x} 0 64k")


@needs_qemu
@pytest.mark.asyncio
async def test_set_rollback_replace_remove_round_trip(tmp_path: Path) -> None:
    assert QEMU_IMG is not None
    cfg = _machine(tmp_path)
    d = cfg.parent
    disk = d / "hd0.qcow2"
    subprocess.run([str(QEMU_IMG), "create", "-q", "-f", "qcow2", str(disk), "4M"],
                   check=True)
    _io(disk, "write -P 0xaa 0 64k")
    (d / "kick.zip").write_bytes(b"kick-1")
    fleet = Fleet(Config(paths=PathsConfig(qemu_img=QEMU_IMG), targets={
        "t": TargetConfig(type="qemu", qemu_config=cfg)}))

    st = await rp.restore_point_status(fleet, "t")
    assert not st.has_point and st.disks[0].state == "plain"

    r = await rp.restore_point_set(fleet, "t")
    assert r.action == "set" and r.boot_files == ["kick.zip"]
    assert (d / rp.POINT_DIR / "hd0.qcow2").exists()
    st = await rp.restore_point_status(fleet, "t")
    assert st.has_point and st.disks[0].state == "set"
    assert st.boot_files[0].changed is False

    with pytest.raises(InvalidParams, match="already set"):
        await rp.restore_point_set(fleet, "t")

    # Change the machine, then roll back.
    _io(disk, "write -P 0xbb 0 64k")
    (d / "kick.zip").write_bytes(b"kick-2")
    assert _has(disk, 0xBB)
    assert (await rp.restore_point_status(fleet, "t")).boot_files[0].changed
    r = await rp.rollback(fleet, "t", confirm=True)
    assert r.action == "rolled-back"
    assert _has(disk, 0xAA)
    assert (d / "kick.zip").read_bytes() == b"kick-1"

    # Move the point to a new state.
    _io(disk, "write -P 0xcc 0 64k")
    r = await rp.restore_point_set(fleet, "t", replace=True)
    assert r.action == "replaced"
    _io(disk, "write -P 0xdd 0 64k")
    await rp.rollback(fleet, "t", confirm=True)
    assert _has(disk, 0xCC)

    # Remove: keep the current state, plain disk again.
    _io(disk, "write -P 0xee 0 64k")
    r = await rp.restore_point_remove(fleet, "t", confirm=True)
    assert r.action == "removed"
    assert not (d / rp.POINT_DIR).exists()
    assert _has(disk, 0xEE)
    st = await rp.restore_point_status(fleet, "t")
    assert st.disks[0].state == "plain"
    with pytest.raises(InvalidParams, match="no restore point"):
        await rp.rollback(fleet, "t", confirm=True)


@needs_qemu
@pytest.mark.skipif(sys.platform != "win32", reason="Windows file-sharing rule")
def test_open_disk_is_refused(tmp_path: Path) -> None:
    f = tmp_path / "hd0.qcow2"
    f.write_bytes(b"x")
    with f.open("rb"):
        # Python opens with FILE_SHARE_DELETE off on Windows, like QEMU.
        with pytest.raises(TargetError, match="in use"):
            rp._assert_not_open(f)
    rp._assert_not_open(f)
    assert f.exists()
