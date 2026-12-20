"""qemu.start picks the target's own qemu_binary before paths.qemu_binary."""

from __future__ import annotations

import json
import subprocess
from pathlib import Path
from typing import Any

import pytest

from amiga_fleet_mcp.config import Config, PathsConfig, ServerConfig, TargetConfig
from amiga_fleet_mcp.fleet import Fleet
from amiga_fleet_mcp.tools import qemu as qemu_tool


class _Proc:
    pid = 4242

    def poll(self) -> None:
        return None


def _fleet(tmp_path: Path, own: Path | None) -> Fleet:
    cfg = tmp_path / "config.json"
    cfg.write_text(json.dumps({"args": {"machine": "-M amigaone"}}), encoding="utf-8")
    return Fleet(Config(
        server=ServerConfig(archive_root=tmp_path / "archive"),
        paths=PathsConfig(qemu_binary=tmp_path / "global" / "qemu-system-ppc.exe"),
        targets={"t": TargetConfig(type="qemu", qemu_config=cfg, qemu_binary=own)},
    ))


@pytest.mark.parametrize("own", [None, "celeritas"])
async def test_start_uses_target_binary(
    tmp_path: Path, monkeypatch: pytest.MonkeyPatch, own: str | None,
) -> None:
    seen: dict[str, Any] = {}

    def fake_popen(cmd: list[str], **kw: Any) -> _Proc:
        seen["cmd"], seen["cwd"] = cmd, kw["cwd"]
        return _Proc()

    monkeypatch.setattr(subprocess, "Popen", fake_popen)
    binary = tmp_path / own / "qemu-system-ppc.exe" if own else None
    fleet = _fleet(tmp_path, binary)
    await qemu_tool.qemu_start(fleet, "t")
    want = binary or tmp_path / "global" / "qemu-system-ppc.exe"
    assert seen["cmd"][0] == str(want)
    assert seen["cwd"] == str(want.parent)
