# Installation

This document covers installing MCP-AmigaOS4 from pre-built artefacts.
For build instructions see [BUILD.md](BUILD.md). For day-to-day usage
see [USAGE.md](USAGE.md).

The project consists of two artefacts that are installed in two
different places:

1. The host MCP server (**`amiga-fleet-mcp`**) — a Python package that
   runs on the workstation alongside the MCP client.
2. The Amiga-side daemon (**`MCPd`**) — a PowerPC AmigaOS 4 ELF binary
   that runs on each target.

## Runtime requirements

### Host workstation

| Requirement | Version | Purpose |
|---|---|---|
| Operating system | Linux, macOS, or Windows 10+ | Any platform that runs Python and (optionally) Docker. |
| Python | 3.11 or later | Host server runtime. The server uses the standard library `tomllib`, which is 3.11+. |
| `uv` *or* `pip` | current | Python dependency manager. `uv` is recommended for reproducibility; plain `pip` works. |
| `git` | current | Needed at install time: the `qemu-runner` dependency is installed straight from GitHub at a pinned commit. |
| Docker Desktop | current | **Optional.** Required only if you intend to cross-compile MCPd from source rather than use a pre-built binary. |
| QEMU PPC | 8.0 or later | **Optional.** Required only for QEMU targets. The binary `qemu-system-ppc` (Linux/macOS) or `qemu-system-ppc.exe` (Windows). Set up the emulated machine with [Kyvos](https://ko-fi.com/s/6476fdadd2) first; see [QEMU_CONFIG.md](QEMU_CONFIG.md). |
| MCP client | per client | Claude Code, Claude Desktop, or any other MCP-aware client capable of launching a stdio server. |
| TCP/UDP outbound | ports 4322 (TCP), 4323 (UDP) | Reach to MCPd and discovery on each target. |

### AmigaOS 4 target

| Requirement | Notes |
|---|---|
| AmigaOS 4.1 Final Edition (Update 1 or later) | Ships Kickstart 54.x and Workbench 53.x. Update 3 is the canonical test target. |
| `bsdsocket.library` (Roadshow) | TCP/UDP stack. Bundled with AmigaOS 4.1 FE. |
| `application.library` v53.11 or later | Used for `sys.applications`, `app.notify`, and AmiDock registration. Bundled with AmigaOS 4.1 FE. |
| `dos.library`, `intuition.library`, `graphics.library` | Standard system libraries. |
| `z.library` v53 or later | Used for compressed uploads (`fs.upload`) and for PNG encoding in `wb.screenshot`. Bundled with AmigaOS 4.1 FE Update 2 and later. Without it, uploads fall back to uncompressed transfers and `wb.screenshot` is unavailable. |
| `keymap.library` | Used by `input.type` for layout-correct typing. Bundled; a built-in US table is the fallback. |
| `i2c.resource`, `performancemonitor.resource`, `xena.resource`, `acpi.resource`, `fsldma.resource` | **Optional.** Only required for the corresponding `sys.hardware.*` methods. Not all targets expose all resources. |
| Free disk space | Approximately 400 KiB on the boot volume for `SYS:System/MCPd/` (the daemon is ~300 KiB, plus the install scripts). |
| Free memory | Approximately 1 MiB working set for the daemon plus its peer tasks. |
| Network connectivity | Wired Ethernet or working WiFi via Roadshow. |

The daemon does not require any specific board model; board detection
is automatic (from `expansion.library` `GetMachineInfo`, with a CPU
guess as the fallback). Boards currently recognised: X5000 (P5020), X1000
(PA6T-1682M), A1222 (P1022), Pegasos2, SAM440/460, AmigaOne XE/Micro.

## Per-feature prerequisites

The core surface (`fs.*`, `exec.*`, `sys.version` / `tasks` /
`libraries` / `devices` / `ports` / `lastalert` / `uptime` / `memory`
/ `volumes` / `assigns` / `hardware` / `applications` /
`alert_decode`, `wb.*` introspection, `events.*`, `proto.*`) works on
every supported target out of the box. The features below have
additional requirements.

### `sys.hardware.i2c`

Requires `i2c.resource` to be available on the target. Present on
A-EON-built AmigaOne hardware; absent on QEMU and on most older
boards. Returns `available=false` cleanly when missing.

### `sys.hardware.perfcounters`

Requires `performancemonitor.resource`. Same availability profile as
above.

### `sys.executable.symbols`

Requires `elf.library` v52 or later. Bundled with AmigaOS 4.1 FE.

### `sys.mcu_cmd` (X5000 only)

Talks the Cyrus board's MCU supervisor protocol (TRM section 8.1)
over `serial.device` unit 1 at 38400 8N1, and is the canonical
sensor path on X5000 (board / CPU temperatures, fan PWM/RPM, voltage
rails, soft power-off). Requirements:

- AmigaOne X5000 / Cyrus motherboard with internal MCU (no other
  board exposes this protocol).
- The internal P18 / P15 MCU debug header is **not** required for
  this method — the MCU's runtime UART1 is wired through the
  on-board `serial.device` unit 1, so no external cable is needed.
- `cmd="s"` (soft power-off) is gated by `confirm: true`.

Talks the documented MCU protocol directly via AOS's `serial.device`
— no closed-source dependency.

### `sys.read_ccsr`, `sys.read_pa`, `sys.tlb_dump` (Freescale QorIQ only)

These methods read SoC-internal state through TLB1-mapped supervisor
addresses. They require:

- A Freescale QorIQ CPU: P5020 (X5000) or P1022 (A1222).
  Will return errors on any other PowerPC variant.
- Real hardware. QEMU's e500 model does not implement the full CCSR
  aperture, the MCU UART, or some of the perfmon counters.

`sys.read_pa` is **dangerous**: it performs an unchecked
supervisor-mode load at an address it uses as 32 bits wide (higher
bits are dropped), through the kernel's current mapping. A wrong PA
takes a DSI exception that crashes the connection-handling task
(the daemon's main listener stays up by design — see the
spawn-per-connection isolation note in `mcpd/src/main.c`). Use the
TLB1 dump first to identify mapped regions; do not call from
production scripts.

### `sys.cold_reboot`

Restarts the machine. Requires `confirm: true`. The response flushes
before the reboot fires; clients should expect the connection to drop
soon afterwards. `method` chooses how:

- `"reboot"`: the command `C:Reboot`, which leaves the hardware as at
  power-on. It shuts the disks down first, which takes about 20
  seconds on an A1222. If the machine is still there after 60, MCPd calls
  `IExec->IceColdReboot` itself. It stops a QEMU guest for good.
- `"cold"`: `IExec->ColdReboot`, the only way before MCPd 2.10. After
  it, the graphics card of an A1222 did not start.
- `"auto"` (default): `"reboot"` on X1000, X5000 and A1222, `"cold"`
  on all other machines, because those can be QEMU guests.

**Not** reliable on QEMU AmigaOS 4 guests — the
guest's reboot path leaves QEMU in an unrecoverable state; kill the
QEMU process and start a fresh one instead.

### `wb.screenshot`

`z.library` v53 or later, which ships with AmigaOS 4.1 FE Update 2 and
later. The daemon encodes the PNG itself — AmigaOS 4.1 has no PNG
*writer* datatype — so there is nothing else to install.

Screens deeper than 8 bits per pixel are captured directly. A screen
of 8 bits or less (a palette screen) is read as pens and expanded
through the screen's palette (MCPd 2.4 and later; older daemons
returned garbage for these). The result reports the geometry and
depth it actually read.

### `input.*` (keyboard / mouse injection)

No extra software, but **two deliberate acts** — this is the one part
of the surface that is off until someone switches it on:

1. **On the target.** Run `Execute SYS:System/MCPd/MCPd-Enable-Input`
   from a Shell and restart MCPd. That creates
   `SYS:System/MCPd/ENABLE-INPUT`, which the daemon reads once at
   startup. `MCPd --enable-input` does the same for a single run, but
   does not survive the watchdog relaunching the daemon.
2. **In the host config.** Add to the target's block:

   ```toml
   [targets.<name>.input]
   enabled = true
   ```

Until both are set, every `input.*` call is refused. The daemon-side
gate is the real control — the host flag only prevents an agent
firing input at the wrong machine. Read
[SECURITY.md](SECURITY.md) before enabling either.

`MCPd-Disable-Input` removes the sentinel again; both scripts are
installed alongside the daemon but never run by the installer.

### `sandbox.*` (crash-survivable program / driver runs)

Requires the [SandboxVM](https://github.com/derfsss/SandboxVM) binary
on the target — `sandbox.deploy` will upload it for you, or place it
at `SYS:Tools/sandboxvm` by hand. `sandbox.probe` reports which of
`SYS:Tools/sandboxvm`, `SYS:Utilities/sandboxvm`, or `C:sandboxvm` it
found, and the path can be pinned per target:

```toml
[targets.<name>.sandbox]
path = "Tools:sandboxvm"
```

The machine must have ExtMem, so this works on X5000, A1222, X1000
and QEMU AmigaOne but not on Pegasos2; `sandbox.probe` reports
`SANDBOXVM_INCOMPATIBLE_TARGET` rather than failing obscurely. The
same applies to `exec_cmd sandbox=true`.

Stopping a sandboxed job with `exec_kill force=True`, and
`exec_cmd`'s `sandbox_time_limit_s`, need **SandboxVM 1.1** or later.
`sandbox.probe` reports the installed `sandboxvm_version` and
`abort_supported`; an older binary still runs guests, it just cannot
be aborted from outside.

### `wb.*` and `app.notify`

`wb.*` requires `intuition.library` (always present on AmigaOS 4).
`app.notify` requires `application.library` v53.11 or later (bundled
with AmigaOS 4.1 FE) and a running Ringhio daemon (also bundled).

### `debug.*` (per-task IDebug methods)

`debug.task_snapshot`, `debug.symbol`, `debug.stacktrace`,
`debug.write_memory`, and `debug.write_register` need `IDebug` on
the target. Bundled with the AmigaOS 4 SDK and present on all
AmigaOS 4.1 FE installs.

### `debug.*` (whole-system GDB-stub methods, QEMU only)

`debug.read_registers`, `debug.read_memory`, `debug.set_breakpoint`,
`debug.clear_breakpoint`, `debug.step`, `debug.continue`,
`debug.backtrace`, `debug.stop_reason`, and `debug.detach` drive
QEMU's GDB Remote Serial Protocol stub.

- Requires a `[targets.<name>.channels.gdb]` block in the config
  with `enabled = true` and an `endpoint` (typically
  `127.0.0.1:1234`).
- The host server auto-injects `-gdb tcp::PORT` into the QEMU
  command line when a `gdb` channel is present.
- Real hardware has no GDB stub; these tools are QEMU-only.

### `qemu.*`

Requires:

- A `[targets.<name>.channels.qmp]` block with the QMP socket
  endpoint in the config.
- `qemu-system-ppc` 8.0 or later on the host.
- A working machine config (`qemu_config = "..."`) pointing at the
  per-machine JSON: a Kyvos `config.json`, or one written from
  `host/qemu-config.example.json` (format in
  [QEMU_CONFIG.md](QEMU_CONFIG.md)).

`qemu.savevm` / `loadvm` / `list_snapshots` / `delete_snapshot`
additionally require a qcow2 backing image with snapshot support.
The restore-point tools (`qemu.restore_point_set`, `rollback`,
`restore_point_status`, `restore_point_remove`) need `qemu-img`, found
beside `qemu_binary` unless `[paths] qemu_img` names it, and qcow2
disks that no machine in another folder uses. While a point is set, `hd0.qcow2`
is an overlay: a copy of it alone is not a whole disk, so copy the
`restore-point/` folder with it, or remove the point first.

### `installer.*`

Drives an end-to-end AmigaOS 4.1 FE install. Requirements:

- A host-side `sources_dir` containing the official Hyperion ISO
  for the target machine (`AmigaOneX5000InstallCD-<rev>.iso`,
  `AmigaOneA1222InstallCD-<rev>.iso`, etc.) plus the relevant
  Update LHAs (`AmigaOS4.1FinalEditionUpdateN-NN.NN.lha`), Enhancer
  Software LHA (`enhancer_software_2.2.lha`), and per-machine
  extras (X5000 needs `NGFCheck.lha` + `NGFS.lha`). Run
  `installer.required_files` for the machine to see the full list.
- A built `MCPd` binary, either in `sources_dir` or in the
  install-support tree (set `$AMIGA_INSTALL_SUPPORT_DIR`).
- A formatted destination volume on the target that is **not** the
  current system volume. `installer.preflight` checks this and
  refuses to proceed against a system volume.

  Note: the AOS 4.1 diskimage tools (`MountDiskImage`,
  `diskimage.device`, `CDFileSystem`) are sourced from the running
  AmigaOS at install time and pulled onto the dest drive via
  `copy_base_os` from the install ISO — no host-side
  `diskimage-bootstrap/` directory is required.
- The A1222 install path additionally requires a mounted RESCUEV2:
  or AAATECH0: USB volume on the target with the bootloader files;
  preflight emits a warning when targeting A1222.

### `serial.*`

Captures bytes from a host-side serial port into a log file.
Requirements:

- `pyserial` on the host (declared as a dependency of the host
  package; installed automatically by `uv sync` / `pip install`).
- A serial port wired to the target's debug UART. For X5000, that
  is the rear-panel DB9 (visible to the host as `/dev/ttyUSBn` or
  `COMn`); for A1222 it is the equivalent header. The port name is
  configured per target under `[targets.<name>.channels.uboot]` (the
  default channel; `[targets.<name>.channels.mcu]` is the other one).
- Operating-system permission to open the port. On Linux that
  usually means membership of the `dialout` (Debian/Ubuntu) or
  `uucp` (Arch) group.

`serial.*` does not depend on MCPd; the capture runs purely on the
host.

### `power.*` (X5000 / A1222 internal MCU header only)

Drives the Amiga's internal MCU debug shell over a host-side
FTDI USB-TTL cable. Requirements:

- `pyserial` on the host (same dependency as `serial.*`; already
  installed).
- An FTDI USB-TTL cable (3.3 V, 6-pin) wired to the target's
  internal MCU header — **X5000 P18** or **A1222 P15**. Standard
  FTDI colour-coded cable: black on pin 1, green on pin 6. **Not
  the same cable as the rear-panel DB9 console** — that's the
  U-Boot / kernel-debug UART, not the MCU.
- Per-target configuration:

  ```toml
  [targets.x5000-real.channels.mcu]
  enabled = true
  port    = "COM5"            # or /dev/ttyUSB1 on Linux/macOS
  baud    = 38400             # MCU is fixed at 38400 8N1
  ```

- Operating-system permission to open the port (same group
  membership requirements as `serial.*` — `dialout` on Debian /
  Ubuntu, `uucp` on Arch).

The hardware-destructive tools (`power.on`, `power.off`,
`power.toggle_stream`, `power.shell`) require `confirm: true` on
every call — same accidental-fire guard as `sys.cold_reboot`.

`power.*` does not depend on MCPd; it bypasses the SoC entirely.
This is the only software path to boot a fully-off X5000 (the
MCU's `p` command brings up the supplies regardless of AOS / MCPd
state).

If `[channels.mcu]` is not configured for the target, every
`power.*` call returns `NotCapable`. If `serial.*` is currently
capturing the same port, `power.*` returns `NotCapable` until the
capture is stopped — the two surfaces share the underlying
serial-port file handle.

## Installing the host server

### Using `uv` (recommended)

```sh
cd host
uv sync
uv run amiga-fleet-mcp --version
```

`uv sync` resolves and installs the host package and its dev
dependencies into a local `.venv/`.

### Using `pip`

```sh
cd host
python3 -m venv .venv         # Windows: py -3 -m venv .venv
. .venv/bin/activate          # Windows: .venv\Scripts\activate
pip install -e .
amiga-fleet-mcp --version
```

> Use `python3` / `py -3` rather than bare `python`: modern Linux
> and macOS often ship `python3` only, and the Windows launcher
> uses `py -3` to disambiguate from any 2.x install on `$PATH`.

### Wiring the server into an MCP client

**If you've never used an MCP server before:** `amiga-fleet-mcp` is
not a program you run and type into. It is a helper for an AI app
(the *MCP client*: Claude Code, Claude Desktop, an IDE). You set it
up once by telling the app the command that starts it. From then
on the app starts it in the background every time it opens and
stops it when it closes, and you just talk to the AI.

So setting up a client comes down to three things:

1. Write the config that lists your Amigas, if you haven't yet
   ([Writing the config](#writing-the-config), at the end of this
   section), and check it with `--health-check`.
2. Find **the launch command** for your install (next section).
3. Give that command to your AI app, using the steps for that app
   below.

Then open the app and ask it something about your Amiga, such as
*"What's the uptime of my A1222?"*. If it answers, everything works.

> **Why it seems to hang when you run it yourself:** the server
> talks to the app over its standard input and output (the "stdio"
> transport, set by `[server] mcp_transport = "stdio"`). Run by hand
> in a terminal, it logs the archive folder and your target list,
> prints a note that it is waiting for an MCP client on stdin, then
> waits for the app's messages, which never come. That is normal, not
> a hang. Press Ctrl-C to quit. To check your setup by
> hand, use the commands in
> [Running it by hand for checks](#running-it-by-hand-for-checks).

#### The launch command

Every client needs one command line that starts the server. Pick
the one that matches how you installed it:

| Installed with | Command the client runs |
|---|---|
| `uv sync` (recommended) | `uv --directory /path/to/MCP-AmigaOS4/host run amiga-fleet-mcp` |
| `pip install -e .` into a venv | `/path/to/MCP-AmigaOS4/host/.venv/bin/amiga-fleet-mcp` (Windows: `...\host\.venv\Scripts\amiga-fleet-mcp.exe`) |
| `pip install` into a Python already on `PATH` | `amiga-fleet-mcp` |
| Any of the above, as a module | `<that venv's python> -m amiga_fleet_mcp` |

Notes:

- `--directory` matters for uv: the client starts the server from
  its own working directory, not from `host/`.
- A client never activates a venv. Give it the full path to the
  venv's `amiga-fleet-mcp`, not a bare `amiga-fleet-mcp`.
- GUI clients (Claude Desktop, IDEs) often don't inherit your shell
  `PATH`. If the client reports that `uv` is not found, give the
  full path to `uv` (`where uv` on Windows, `which uv` elsewhere).
- The config is found in this order: `--config <path>`, then the
  `AMIGA_FLEET_CONFIG` environment variable, then the platform
  default written by `--init` (see below). With the default location
  you need neither.

#### Claude Code

[Claude Code](https://docs.claude.com/en/docs/claude-code/overview)
runs in a terminal. Install it first if you haven't.

**Shortcut, if you installed with uv:** start `claude` in the root of
your clone of this repository. The repository's `.mcp.json` declares
the server, and Claude Code asks once whether to use it; say yes. It
only works when Claude Code is started in that folder, so to use the
server from your own projects, register it as below.

To register it yourself, in the same terminal (any folder):

1. Register the server. Replace the path with where you cloned this
   repository; on Windows it looks like
   `C:/Users/you/MCP-AmigaOS4/host`:

   ```sh
   claude mcp add amiga-fleet -- uv --directory /path/to/MCP-AmigaOS4/host run amiga-fleet-mcp
   ```

2. Start Claude Code with `claude`, and type `/mcp`. `amiga-fleet`
   should be listed as connected.
3. Ask it something, e.g. *"List the volumes on my Amiga."* The
   first time it uses a tool, Claude Code asks for your permission.

Everything after `--` is the launch command from the table, so a
pip install is `claude mcp add amiga-fleet -- /path/to/.venv/bin/amiga-fleet-mcp`.
Add `--config /path/to/config.toml` at the end if the config isn't
in the default location. The server is registered for the current
project by default; add `--scope user` (before the name) to make it
available in every project. Check it with `claude mcp list`, or
`/mcp` inside a session.

#### Claude Desktop

Edit `claude_desktop_config.json` (Settings -> Developer -> Edit
Config; on Windows it is
`%APPDATA%\Claude\claude_desktop_config.json`, on macOS
`~/Library/Application Support/Claude/claude_desktop_config.json`)
and restart Claude Desktop:

```json
{
  "mcpServers": {
    "amiga-fleet": {
      "command": "uv",
      "args": ["--directory", "/path/to/MCP-AmigaOS4/host",
               "run", "amiga-fleet-mcp"]
    }
  }
}
```

If the file already has other servers in `mcpServers`, add the
`"amiga-fleet": {...}` entry next to them rather than replacing the
file. After the restart, the tools appear under the tools / connectors
button in the chat box. A wrongly typed command shows up as an error
about the server under Settings -> Developer.

For a pip install, set `command` to the venv's `amiga-fleet-mcp`
and leave `args` empty. In JSON on Windows, write paths with forward
slashes or doubled backslashes (`C:/Users/me/MCP-AmigaOS4/host`).

#### Other MCP clients (VS Code, Cursor, ...)

Any client that launches stdio servers takes the same `command` +
`args` pair. VS Code reads `.vscode/mcp.json`:

```json
{
  "servers": {
    "amiga-fleet": {
      "type": "stdio",
      "command": "uv",
      "args": ["--directory", "/path/to/MCP-AmigaOS4/host",
               "run", "amiga-fleet-mcp"]
    }
  }
}
```

Cursor uses `~/.cursor/mcp.json` with the same `mcpServers` shape as
Claude Desktop. For anything else, look up where your client keeps
its MCP server list and give it the launch command.

#### HTTP transport (one long-running server)

To run the server yourself and have clients connect over HTTP (for
example, several clients sharing one server), set in `config.toml`:

```toml
[server]
mcp_transport = "streamable-http"   # or "sse" for older clients
mcp_http_addr = "127.0.0.1:7180"
```

Then start it by hand, using any launch command from the table. In
this mode it does stay running in the terminal. Clients connect to
`http://127.0.0.1:7180/mcp` (`/sse` for the SSE transport). For
Claude Code:

```sh
claude mcp add --transport http amiga-fleet http://127.0.0.1:7180/mcp
```

The HTTP endpoint has no authentication, and every connection gets
the full tool surface, including shell access on every target. Keep
`mcp_http_addr` on `127.0.0.1` unless you know who can reach it.

#### Running it by hand for checks

These flags run, print and exit. They don't need a client:

```sh
uv run amiga-fleet-mcp --doctor          # check everything, with fixes
uv run amiga-fleet-mcp --health-check    # probe every target
uv run amiga-fleet-mcp --inspect         # show the parsed targets
uv run amiga-fleet-mcp --list-tools      # list the MCP tools
uv run amiga-fleet-mcp --list-prompts    # list the ready-made workflows
uv run amiga-fleet-mcp --discover        # find MCPd on the LAN
```

(From `host/`. With a pip install, drop `uv run`.)

#### Writing the config

For a guided setup, run the wizard:

```sh
amiga-fleet-mcp --init
```

It walks through every config block, validates the result through
the same schema the server uses at startup, and writes
`config.toml` to the platform default
(`%APPDATA%\amiga-fleet-mcp\config.toml` on Windows,
`~/.config/amiga-fleet-mcp/config.toml` elsewhere). Pass `--config
/some/other/path.toml` to redirect the destination, `--force` to
overwrite without prompting, or `--non-interactive` to emit a
no-targets stub useful for CI smoke tests.

If you'd rather hand-edit, copy `host/config.example.toml` to a
permanent location (for example
`~/.config/amiga-fleet-mcp/config.toml`) and edit the `[targets.*]`
blocks. See [USAGE.md](USAGE.md) for the configuration schema.

The starter config also ships with a commented `[defaults]` block —
uncomment and fill it in to give frequently-repeated parameters
(`dest_volume`, `sources_dir`, `machine`, `iso_filename`,
`exec_priority`) a fleet-wide default. See [USAGE.md § Per-tool
defaults](USAGE.md#per-tool-defaults) for the full list of keys.

If an AI agent is doing the install, point it at
[AGENTS_SETUP.md](AGENTS_SETUP.md) — a deterministic spec (detection
commands, decision tree, minimal config templates, validation steps,
and an error → cause table) it can execute without further human
input.

## Installing MCPd on a target

The auto-start installer needs MCPd to be running on the target
*once* so that the daemon's own filesystem methods can deploy it
persistently. Pick whichever first-time transfer method matches
your environment.

> **Before you bind port 4322**: MCPd has no authentication on
> its TCP listener and a complete connection has full filesystem
> + AmigaDOS shell access on the target. Run targets on a
> private LAN, behind a host-only QEMU NAT, or over a
> point-to-point link. Don't expose 4322 / 4323 to an untrusted
> network. See [SECURITY.md](SECURITY.md) for the full operator-
> responsibility model.

### Step 1: One-time bootstrap

#### Real hardware (X5000 / A1222 / X1000 / SAM460 / classic AmigaOne)

- **Web browser on the target.** If you have a working browser
  on the Amiga (IBrowse, OWB, NetSurf, AWeb-AP1, ...) and
  Roadshow is up, just download the binary directly from the
  GitHub release page:

  ```
  https://github.com/derfsss/MCP-AmigaOS4/releases/latest
  ```

  The bare binary is the `MCPd-<version>` asset. Save it somewhere
  writable as `MCPd`, then proceed to the launch step below. Easiest option for users who already have an Amiga on
  the LAN.
- **USB stick.** Copy `mcpd/MCPd` onto a FAT-formatted USB stick
  on the host workstation, plug it into the target, then copy
  from `USB0:` (or wherever it mounts) to a writable AmigaDOS
  volume — typically `RAM:` for the one-time launch.
- **SMB networking.** Share the host directory containing
  `mcpd/MCPd` over SMB, then mount that share on the target via
  Workbench → `SYS:Tools/smbfs`. Roadshow + smbfs ship with
  AmigaOS 4.1 FE.
- **SerialShell.** Install
  [SerialShell](https://os4depot.net/) (search OS4Depot for
  *serialshell*) on the target, then drive the upload + launch
  from the host:

  ```sh
  python scripts/x5000_bootstrap_mcpd.py --host <target-ip>
  ```

  Run it with the Python from `host/.venv`, which has the
  `qemu-runner` package the script's SerialShell client comes from.
  This is the most automated option — the script uploads the
  binary to `RAM:MCPd` and launches it in a single command.
  SerialShell is a third-party tool; MCPd doesn't depend on
  it at run time.

#### QEMU guests (pegasos2 / amigaone / sam460ex)

Set the guest up with [Kyvos](https://ko-fi.com/s/6476fdadd2) and
start it once from the server first; [QEMU_CONFIG.md](QEMU_CONFIG.md)
has the whole sequence. Then:

- **Release archive.** Download `MCPd-<version>.lha` in the guest and
  run `MCPd-Install` from the `MCPd` drawer it unpacks, as in
  [Manual install](#manual-install-no-host-helper). The simplest
  route; it also sets up auto-start.
- **Web browser on the guest.** Same idea as real hardware —
  if the guest image includes a browser (IBrowse, OWB,
  NetSurf, ...) and the SLIRP NAT lets it reach
  `github.com`, fetch the `MCPd-<version>` asset from
  `https://github.com/derfsss/MCP-AmigaOS4/releases/latest`
  from inside the guest.
- **USB share.** Hand the binary to the guest by attaching a
  host file as a USB-storage device on the QEMU command line,
  then mount it inside the guest.
- **9P share.** Mount a host directory directly inside the guest
  using the
  [virtio9p driver](https://os4depot.net/) (search OS4Depot for
  *virtio9p*). No copy step needed — the file appears live on
  the AmigaDOS side as soon as it's written on the host.
  Recommended when iterating quickly during development.
- **SerialShell.** Same procedure as real hardware. The QEMU
  guest needs SerialShell pre-installed and the host reaches it
  via the guest's TCP-forward port (typically 4321 → hostfwd
  4421 in qemu-runner-shaped configs).

#### Once MCPd is on a writable volume

Run it from a Shell on the target:

```
Protect MCPd +rwed
Run >NIL: <NIL: MCPd
```

TCP port 4322 should become reachable from the host within a few
seconds.

### Step 2: Persistent auto-start

Once MCPd is reachable, install it into a persistent location and wire
it into the AmigaOS startup sequence:

```sh
python scripts/install_mcpd_autostart.py <target-ip>:4322
```

The installer performs these steps:

1. Creates the `SYS:System/MCPd/` drawer.
2. Copies the binary to `SYS:System/MCPd/MCPd` and clears the
   `e`-protected bit (AmigaOS new-file default).
3. Uploads the watchdog script `SYS:System/MCPd/MCPd-Watchdog`, which
   relaunches MCPd if it ever exits, with a 5 s back-off, plus the
   `MCPd-Enable-Input` / `MCPd-Disable-Input` operator scripts.
   Those two are only copied, never run: keyboard / mouse injection
   (`input.*`) stays disabled until you execute `MCPd-Enable-Input`
   on the target yourself and restart MCPd. See
   [SECURITY.md](SECURITY.md).
4. Creates a one-time backup of `S:Network-Startup` at
   `S:Network-Startup.before-mcpd`.
5. Idempotently appends a launch line that runs the watchdog from the
   `Network-Startup` script. A bare `Run >NIL: <NIL:
   SYS:System/MCPd/MCPd` line left by `MCPd-Install` is replaced with
   the watchdog line instead.
6. Reads `S:Network-Startup` back to check the watchdog line is there.

After the next reboot, MCPd binds on `:4322` within approximately
eleven seconds of cold boot.

### Manual install (no host helper)

The simplest route is the release archive. Download
`MCPd-<version>.lha` from the
[latest release](https://github.com/derfsss/MCP-AmigaOS4/releases/latest)
onto the Amiga and, from a Shell:

```
LhA x MCPd-<version>.lha
CD MCPd
Execute MCPd-Install
```

`MCPd-Install` looks for the `MCPd` binary in the current directory,
so run it from inside the `MCPd` drawer the archive unpacks.

The archive is assembled on AmigaOS, so every file already carries the
right protection bits — the daemon is runnable the moment it is
extracted.

**Why that matters.** AmigaOS protection bits are a property of the
file, not of its contents, and no cross-platform container preserves
them. A bare `MCPd` ELF fetched from the release page and moved onto
the Amiga over SMB, a USB stick, or a browser download arrives with
the `e` (executable) bit protected, and the daemon then refuses to run
for a reason that looks nothing like the cause. If you do transfer the
bare binary that way, fix it by hand:

```
Protect SYS:System/MCPd/MCPd +rwed
```

`MCPd-Install` and `scripts/install_mcpd_autostart.py` both set the
bits themselves, so only manual copies need this.

Alternatively, copy `mcpd/MCPd` and the scripts from `mcpd/install/`
onto the target yourself, then:

```
CD <directory containing the files>
Execute MCPd-Install
```

`MCPd-Install` copies the binary and the two input scripts to
`SYS:System/MCPd/`, backs up `S:Network-Startup` once, and appends a
line that runs MCPd directly (`Run >NIL: <NIL: SYS:System/MCPd/MCPd`).
Unlike the host helper it does not install `MCPd-Watchdog`, so a
daemon that exits is not restarted until the next boot. Running
`scripts/install_mcpd_autostart.py` afterwards switches that line to
the watchdog.

### Uninstalling

`MCPd-Uninstall` is not copied into `SYS:System/MCPd/` by any of the
installers, so run it from where you have it: the `MCPd` drawer the
release archive unpacked, or a copy of `mcpd/install/MCPd-Uninstall`.
From a Shell on the target:

```
CD MCPd
Execute MCPd-Uninstall
```

This restores `S:Network-Startup` from the `.before-mcpd` backup
(and deletes the backup), then removes the `SYS:System/MCPd/` drawer.
Without a backup it leaves `S:Network-Startup` alone, and the MCPd
line has to be removed by hand. Reboot, or stop the running MCPd, to
take effect.

## Verifying the installation

Run the validation suite against the freshly-installed daemon:

```sh
python scripts/validate.py --endpoint <target-ip>:4322 --rounds 1,2,3,4,5
```

A successful install reports:

```
[summary] endpoint=<target-ip>:4322  rounds=[1, 2, 3, 4, 5]  failures=0/5
```

## Network port reference

| Port | Protocol | Direction | Use |
|---|---|---|---|
| 4322 | TCP | host → target | MCPd JSON-RPC (request / response and server-push notifications). |
| 4323 | UDP | host → target (broadcast) | `fleet.discover` probe. |
| 4323 | UDP | target → host (unicast) | Discovery response. |

For QEMU targets these ports are forwarded via `slirp` `hostfwd`
clauses. The in-guest ports are always 4322 and 4323; the **host**
side of each forward must be unique per guest, or the second QEMU
refuses to start on a duplicate rule. Set the TCP one through the
target's `endpoint`; the UDP discovery forward follows it
automatically, and `[targets.<name>.channels.mcpd] discovery_port`
overrides it if that number is already taken.

`fleet.discover` knows about those forwards and probes them directly,
so local guests show up alongside real hardware even though a
broadcast never reaches them.

## Troubleshooting

- **`amiga-fleet-mcp` just sits there after printing the targets** —
  it is waiting for an MCP client, which is normal. Register it with
  your AI app instead of running it by hand
  ([Wiring the server into an MCP client](#wiring-the-server-into-an-mcp-client)).
  Use `--health-check` to test the connection to your Amigas by hand.
- **Not sure what's wrong** — run `amiga-fleet-mcp --doctor`. It
  checks the config, every target, the MCPd versions and whether
  Claude Code or Claude Desktop has the server registered, and prints
  a fix for each problem it finds.
- **The AI app says the server failed to start, or `amiga-fleet`
  isn't listed** — the launch command is wrong. Run the exact same
  command in a terminal: it should print the targets and wait. If it
  errors instead, fix that first. Common causes: the path after
  `--directory` doesn't point at the `host` folder; `uv` isn't on the
  app's `PATH` (give the full path to `uv`); a pip install given as
  bare `amiga-fleet-mcp` instead of the venv's full path.
- **The server starts but tools fail with a connection error** — the
  PC can't reach MCPd. Run `--health-check`. Check MCPd is running on
  the Amiga, the IP address in `config.toml` is right, and nothing
  blocks TCP port 4322.
- **`bind(:4322) failed`** — usually a stale connection in TIME_WAIT.
  Recent MCPd builds set `SO_LINGER linger=0` to mitigate. If a fresh
  bind still fails, reboot the target or temporarily run on an
  alternative port via `MCPd --port 4422`.
- **`Method not found`** — the deployed binary is older than the
  client's wire schema. `exec.status`, `exec.output`, `exec.kill` and
  `exec.list` need MCPd 2.0; `exec_cmd` itself still works against an
  older daemon, without job fields. Daemons before 2.0 also lack
  `fs.sync`, so `qemu_stop` can't flush them: pass `settle_s=50`. Install the latest release, or
  rebuild and redeploy with `scripts/install_mcpd_autostart.py`.
- **Watchdog log empty** — the daemon's stdout is redirected to NIL
  by the watchdog launch line; structured events go through MCP.
  Inspect `T:MCPd-Watchdog.log` on the target for restart history.
- **`input.*` returns `-32003`** — the daemon gate is shut. Run
  `MCPd-Enable-Input` on the target and restart MCPd;
  `proto.capabilities` then reports `input.enabled: true`. If it still
  reports `false` after a reboot, check the sentinel really exists at
  `SYS:System/MCPd/ENABLE-INPUT` — a `--enable-input` flag is lost
  whenever the watchdog relaunches the daemon.
- **`NotCapable: input injection is not enabled for this target`** —
  that one is the *host* gate: add `[targets.<name>.input] enabled =
  true` to your config.
- **`sys.debug_ring` looks frozen** — the AmigaOS kernel debug buffer
  does not wrap. Once full it stops accepting entries, so a machine
  with a verbose driver can exhaust it during boot and show nothing
  logged afterwards. Call `sys.debug_ring` twice a minute apart: if
  `raw_size` doesn't grow on an active machine, the buffer is full.
  Use a `serial.*` capture instead, which is not subject to it.
- **`sandbox.probe` returns `SANDBOXVM_INCOMPATIBLE_TARGET`** — the
  machine has no ExtMem. `sandbox.*` needs an X5000, A1222, X1000 or
  QEMU AmigaOne.
- **`exec_kill force=True` returns `NotCapable`** — the SandboxVM on
  the target cannot abort a guest. Install SandboxVM 1.1 or later
  (`sandbox.deploy`). A plain break signal (`force=False`) still
  works.
- **A command "timed out" but is still running** — that is by design:
  `exec_cmd` returns `state: "running"` and the `job_id`. Follow it
  with `exec_status` / `exec_output` or stop it with `exec_kill`; do
  not run it again.
