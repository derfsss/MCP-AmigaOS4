# Building from source

This document covers compiling the project from source. For installing
pre-built artefacts see [INSTALL.md](INSTALL.md). For day-to-day usage
see [USAGE.md](USAGE.md).

The build produces two artefacts:

1. **`mcpd/MCPd`** — a PowerPC AmigaOS 4 ELF binary, cross-compiled
   inside a Docker container.
2. **`amiga-fleet-mcp`** — a Python distribution (wheel + sdist) for
   the host server.

The two builds are independent. If a pre-built MCPd binary is already
available, the host-side build alone is sufficient.

## Build requirements

### Common

| Requirement | Version | Purpose |
|---|---|---|
| `git` | 2.20 or later | Submodule fetch (`third-party/cjson`), and installing the host's `qemu-runner` dependency, which comes straight from GitHub at a pinned commit. |
| Disk space | 1 GiB free | Build artefacts, Docker layers, virtualenvs. |

### MCPd (Amiga-side daemon)

| Requirement | Version | Purpose |
|---|---|---|
| Docker Desktop *or* Docker Engine | 20.10 or later | Hosts the cross-compile container. The Makefile pulls `walkero/amigagccondocker:os4-gcc11` (≈1.5 GiB image). |
| `make` | GNU Make 4.x | Drives the cross-compile via the bundled `Makefile`. On Windows, install via MSYS2 (`pacman -S make`) or use the Linux subsystem. |
| Network access to Docker Hub | one-time, ≈1.5 GiB pull | Required to fetch the cross-compile image on first build. The image is cached locally afterwards. |
| Toolchain (alternative to Docker) | `ppc-amigaos-gcc 11.5.0` from [`adtools`](https://github.com/sba1/adtools) | Native cross-compile without Docker. Only required if you prefer to avoid containers. |

### Host server (Python package)

| Requirement | Version | Purpose |
|---|---|---|
| Python | 3.11, 3.12, or 3.13 | Host server runtime. |
| `uv` *or* `pip` + `venv` | current | Dependency installer. `uv` is the recommended development environment. |
| `hatchling` | 1.18 or later | Build backend. Installed automatically by `uv build` or `pip wheel`. |

### Runtime test infrastructure (optional)

These are not strictly required to compile, but the included
end-to-end validation scripts depend on them:

| Requirement | Version | Purpose |
|---|---|---|
| `qemu-system-ppc` | 8.0 or later | QEMU validation scripts. |
| AmigaOS 4 QEMU image | — | A bootable AmigaOS 4.1 FE image. The image path is referenced from the per-target `qemu_config` field in the host configuration. |
| AmigaOne X5000 hardware | optional | Real-hardware validation; not required to build. |

## Building MCPd

### Cross-compile via Docker (recommended)

```sh
cd mcpd
make docker-build
```

The Makefile mounts the project root into the container at `/src` and
runs `make all` inside. Output: `mcpd/MCPd` (approximately 300 KiB
PowerPC ELF, including the cJSON parser and the full RPC method
registry).

On Windows under MSYS2, the Makefile auto-detects the host and
converts paths via `pwd -W`. If a Docker error reports
`Access is denied` on a Windows path, the shell is mangling the mount
spec; invoke Docker directly:

```sh
MSYS_NO_PATHCONV=1 docker run --rm \
  -v "$(cygpath -w "$(pwd)/.."):/src" \
  -w /src/mcpd \
  walkero/amigagccondocker:os4-gcc11 make all
```

### Cross-compile natively

If `ppc-amigaos-gcc` (from the
[`adtools`](https://github.com/sba1/adtools) toolchain) is on `PATH`:

```sh
cd mcpd
make all
```

The Makefile auto-detects the toolchain via `CC ?= ppc-amigaos-gcc`.

### Source layout

```
mcpd/
  Makefile
  src/
    main.c              listener loop, accept + spawn-per-connection
    conn_ctx.h          per-task connection context (bsdsocket
                        interface, fd) addressed via tc_UserData
    frame.c, frame.h    4-byte BE length-prefix framing
    rpc.c, rpc.h        JSON-RPC dispatch + method registry
    b64.c, b64.h        base64 codec
    sha256.c, sha256.h  public-domain SHA-256 reference impl
    crc32.c, crc32.h    CRC-32 for checking raw streams end to end
    discovery.c/h       UDP discovery responder peer task
    jobs.c, jobs.h      job table for exec.* (32 records), job and
                        worker priorities
    workers.c/h         the processes for connections and discovery:
                        started, counted and ended here
    crashhook.c         IDebug crash hook (captures DAR + register
                        state on user-task DSI / ISI faults)
    methods/
      proto.c           proto.capabilities, proto.version
      methods.h         handler prototypes for every method
      sys.c             sys.* introspection (18 of the 23 sys.*
                        methods; the rest are in hwres.c, elfm.c,
                        applib.c and mcu.c)
      fs.c              fs.* (12 methods, incl. fs.sync)
      stream.c          fs.stream_get / fs.stream_put /
                        fs.stream_status (raw byte streams)
      exec.c            exec.* (cmd, status, output, kill, list)
      wb.c              wb.* (4 introspection methods)
      screen.c          wb.screenshot (ReadPixelArray + PNG encode
                        through z.library)
      input.c           input.* (7 methods, keyboard / mouse
                        injection; gated off by default)
      debug.c           debug.* (5 methods, IDebug-driven)
      events.c          events.{wait,subscribe,unsubscribe,test_emit}
      hwres.c           sys.hardware.{i2c,perfcounters}
      elfm.c            sys.executable.symbols (ELF reader)
      applib.c          sys.applications, app.notify, app-register glue,
                        screen-blanker hold during file transfers
      mcu.c             sys.mcu_cmd (X5000 Cyrus MCU UART supervisor)
      amigautil.c       SystemTagList wrapper
      helpers.c         param parsing helpers
  install/
    MCPd-Install        AmigaDOS install script
    MCPd-Uninstall      AmigaDOS uninstall script
    MCPd-Watchdog       relaunch wrapper
    MCPd-Enable-Input   opens the input.* gate (operator action)
    MCPd-Disable-Input  closes it again
third-party/cjson       cJSON 1.7.18 (submodule, at the repository root)
VERSION                 the version, read by the Makefile
```

### Version number

The version is declared once, in the `VERSION` file at the repository
root. `mcpd/Makefile` reads it and passes it to the compiler as
`MCPD_VERSION_STR`; a build that bypasses the Makefile stops with an
error in `rpc.h`. The host package takes the same file through
hatchling's dynamic version (`[tool.hatch.version]` in
`host/pyproject.toml`), and `scripts/build_release_lha.py` names the
archive from it. To change the version, edit `VERSION` and nothing
else.

### Adding a new RPC method

1. Implement the handler in an existing or new
   `mcpd/src/methods/*.c` file. The signature is
   `int my_method(cJSON *params, cJSON **out_result, cJSON **out_err)`.
2. Add the handler prototype to `mcpd/src/methods/methods.h` and a
   registry entry to the `mcpd_methods[]` table in `mcpd/src/rpc.c`.
3. If the file is new, list it in `mcpd/Makefile` under `SRCS`.
4. Rebuild and redeploy via `scripts/install_mcpd_autostart.py`.
5. Add a host-side wrapper in `host/src/amiga_fleet_mcp/tools/` and
   register it as an MCP tool in `host/src/amiga_fleet_mcp/server.py`.
6. Add coverage to `scripts/validate_full.py` (each check skips when
   the daemon does not list the method).

## Building the host server

### Using `uv`

```sh
cd host
uv sync
uv run amiga-fleet-mcp --version
```

`uv sync` installs the project plus dev dependencies into `.venv/`
from the committed `host/uv.lock`, so you get exactly the versions CI
tested against. CI runs it with `--frozen`, which additionally fails
if the lock and `pyproject.toml` have drifted apart.

To take a dependency update deliberately:

```sh
uv lock --upgrade        # or --upgrade-package <name>
uv sync
```

and commit the resulting `uv.lock` with whatever the upgrade required.
The versions in `pyproject.toml` carry upper bounds on the majors
(`mcp[cli]>=2.3,<3`, `pydantic>=2.12,<3`) because the server is
written against those APIs — since 2.0, the mcp 2.x `MCPServer` API;
lifting a bound is a porting change, not a version bump.

### Using `pip`

```sh
cd host
python -m venv .venv
. .venv/bin/activate          # Windows: .venv\Scripts\activate
pip install -e . --group dev  # pip 25.1+; the dev tools are a
                              # dependency group, not an extra
amiga-fleet-mcp --version
```

### Building distributables

```sh
cd host
uv build
```

Output: `host/dist/amiga_fleet_mcp-<version>-py3-none-any.whl` and the
matching sdist.

### Tests

```sh
cd host
uv run pytest tests/unit -q                  # unit tests (≈420)
uv run mypy src                              # type-check
uv run ruff check src tests                  # lint
```

End-to-end validation (requires running daemon and/or QEMU) is driven
by the scripts described in [USAGE.md](USAGE.md).

## Continuous integration

`.github/workflows/ci.yml` exercises:

- **Host job**: `uv sync --dev --frozen` against Python 3.11 / 3.12 /
  3.13, then `ruff check src tests`, `mypy src`, `pytest -q`, and an
  `amiga-fleet-mcp --version` smoke test.
- **MCPd job**: checks out the submodules, pulls
  `walkero/amigagccondocker:os4-gcc11` and runs `make all` in `mcpd/`
  with the project root mounted at `/src`, then checks that
  `mcpd/MCPd` was produced. Keep the build free of new warnings; CI
  does not fail on them.

Both jobs run on every push and pull request to `main` and
`develop`. End-to-end QEMU validation runs locally
on demand and is not part of CI.

## Third-party dependencies

The full per-dependency licence index is in
[THIRD_PARTY_LICENSES.md](THIRD_PARTY_LICENSES.md). The project's
internal policy, in brief:

- Submodules only — no vendored copies.
- Permissive licences only (MIT, BSD-2/3, Apache-2.0, ISC, Zlib,
  MPL-2.0). GPL excluded for static linking. LGPL acceptable for
  AmigaOS shared libraries that are not bundled (for example,
  `amissl.library` for the planned TLS option).
- Per-dependency patching strategy is one of: (a) fork on
  `derfsss/<name>`, (b) submodule pinned at upstream commit plus
  `third-party/<name>-patches/*.patch` applied at build time, or
  (c) clean upstream commit with no patches.

Currently the only third-party dependency in MCPd is **cJSON 1.7.18**,
included as a clean upstream submodule (strategy (c)).

## Source of truth

The `mcpd/` and `host/` source trees define behaviour. Where a
document and the code disagree, the code is right — and the quickest
way to settle a question about a *running* system is to ask it:

```sh
uv run amiga-fleet-mcp --list-tools     # the live host tool surface
```

`proto.capabilities` reports the daemon's own method list, payload
limits, build metadata, and detected board, derived at runtime rather
than from a hand-maintained table.
