# Command reference

Every command, MCP tool, MCP resource, MCP prompt, RPC method, and
helper script the project ships, with a one-line description of each. This is the
authoritative single page; see [USAGE.md](USAGE.md) for narrative
context.

## Host CLI: `amiga-fleet-mcp`

The host server. Invoked by an MCP client over stdio, or directly
for diagnostics.

| Flag | Purpose |
|---|---|
| *(no flag)* | Start the MCP server. The default mode when invoked by an MCP client. |
| `-h`, `--help` | Print usage and exit. |
| `--version` | Print the host package version and exit. |
| `--config PATH` | Path to a `config.toml`. Defaults to `$AMIGA_FLEET_CONFIG` or the platform default location. |
| `--inspect` | Load the config, list configured targets, and exit. Does not start MCP. |
| `--health-check` | Probe every configured target's MCPd channel; report advertised methods plus AmigaOS version per target. Exits non-zero if any target is unreachable. |
| `--list-tools` | Print every registered MCP tool name + title + first line of its docstring. Does not start MCP. |
| `--list-resources` | Print every registered MCP resource URI / template + title + mime type. Does not start MCP. |
| `--list-prompts` | Print every registered MCP prompt with its arguments (`?` = optional) and description. Does not start MCP. |
| `--doctor` | Check the whole setup, with a fix for each problem: which config was loaded and from where, the target settings, whether each target answers and runs the same MCPd major.minor as the host, and whether Claude Code or Claude Desktop has the server registered (printing the exact command to register it if not). A QEMU guest that isn't running is a warning, not a failure. Exits with the number of failed checks. Does not start MCP. |
| `--discover` | UDP-broadcast probe for MCPd instances on the LAN. Prints discovered targets and exits. Does not start MCP. |
| `--discover-timeout-ms N` | Window to wait for discovery responses. Default `1500`. |
| `--init` | Interactive setup wizard: walks through every config block and writes a validated `config.toml` (to `--config` if given, else the platform default). Does not start MCP. |
| `--non-interactive` | With `--init`: skip every prompt and write a server-only stub with no targets. |
| `--force` | With `--init`: overwrite an existing config without asking. |

## MCPd command-line arguments

The Amiga-side daemon. Invoked from a Shell on the target or via the
auto-start watchdog.

| Flag | Purpose |
|---|---|
| *(no flag)* | Bind on the default port and serve forever. |
| `--port N` | Listen on TCP port `N` instead of the default 4322. |
| `--version` | Print the daemon version and exit. |
| `--help`, `-h` | Print usage and exit. |
| `--enable-input` | Allow the `input.*` methods (keyboard / mouse injection). **Off by default.** Does *not* survive a restart — the watchdog relaunches without arguments — so for a persistent setting create `SYS:System/MCPd/ENABLE-INPUT` instead (`MCPd-Enable-Input`). See [SECURITY.md](SECURITY.md). |

## RPC methods (daemon side)

Every method advertised by `proto.capabilities` — 67 since MCPd 2.3
(64 in 2.0-2.2).
JSON-RPC 2.0 over a 4-byte big-endian length-prefix framed TCP socket
on port 4322.

Some methods have target-specific prerequisites (Freescale QorIQ for
the CCSR / TLB / read_pa methods, `i2c.resource` /
`performancemonitor.resource` for the corresponding hardware probes,
the Cyrus MCU for `sys.mcu_cmd`, the QEMU GDB stub for whole-system
debug, source ISOs for the installer, a wired serial port for the
capture service). The full per-feature
breakdown lives in [INSTALL.md § Per-feature
prerequisites](INSTALL.md#per-feature-prerequisites).

### `proto.*`

| Method | Description |
|---|---|
| `proto.capabilities` | Server capability envelope: build metadata, methods, method names, namespace features, payload limits, board details. |
| `proto.version` | Server and protocol version. |

### `sys.*`

| Method | Description |
|---|---|
| `sys.version` | Kickstart and Workbench version strings. |
| `sys.tasks` | Ready and waiting tasks (name, type, priority, state). |
| `sys.libraries` | Opened libraries (name, version, revision, open count). |
| `sys.devices` | Opened devices in the same shape as `sys.libraries`. |
| `sys.ports` | Public message ports (name, priority, flags). |
| `sys.lastalert` | Most recent alert from `ExecBase->LastAlert`, with decoded subsystem / general / specific fields. |
| `sys.uptime` | Monotonic uptime via `ITimer->ReadEClock`. |
| `sys.memory` | Free / largest / total memory across `MEMF_ANY`, `MEMF_SHARED`, `MEMF_VIRTUAL`. |
| `sys.volumes` | Mounted volumes (LDF_VOLUMES walk). |
| `sys.assigns` | Active AmigaDOS assigns (LDF_ASSIGNS walk). |
| `sys.hardware` | CPU details, AttnFlags, and resource probes for board identification. |
| `sys.hardware.i2c` | Enumerate I²C buses and probe addresses via `i2c.resource`. |
| `sys.hardware.perfcounters` | Live CPU performance counters via `performancemonitor.resource`. |
| `sys.executable.symbols` | Read the ELF symbol table of a binary on the target via `elf.library`. |
| `sys.applications` | Applications registered with `application.library`: name, URL identifier, file name, description, hidden, and (MCPd 2.5+) `allows_blanker`, which is false on MCPd's own entry during file transfers and for 30 s after. |
| `sys.alert_decode` | Decode an arbitrary AmigaOS alert code. |
| `sys.modules` | Loaded libraries / devices / resources with load base + size, for crash-address mapping. |
| `sys.crashhook_status` | Diagnostic counters for the daemon's IDebug crash hook (registered, fire count, exception count). |
| `sys.cold_reboot` | Restarts the machine, with `C:Reboot` on X1000, X5000 and A1222, and `IExec->ColdReboot` elsewhere (`method` chooses). Requires `confirm: true`; the response flushes before the reboot fires. |
| `sys.read_ccsr` | Read 32-bit register(s) from the Freescale QorIQ CCSR aperture (CPU PA `0xFE000000+offset`). Supervisor-mode read serialised under `Forbid()` / `Permit()`. Used for SoC introspection on real hardware. |
| `sys.read_pa` | DANGEROUS supervisor-mode read at an address with no range check. `pa` is used as a 32-bit address (higher bits dropped) through the kernel's current mapping; misuse can crash the connection-handling task (the daemon listener stays up by design). |
| `sys.tlb_dump` | Dump all 64 TLB1 entries from a P5020 / P1022 target via `tlbre` / MAS registers. |
| `sys.mcu_cmd` | X5000 Cyrus MCU supervisor protocol over `serial.device` unit 1 (38400 8N1; `unit` 0-7 overrides). Sends `#<cmd>` and reads the `$` reply with a 5 s timeout. Documented commands `t` / `v` / `f` / `s` plus build-info `b`; `s` (power off) requires `confirm: true`. The canonical sensor path on X5000 (board / CPU temperatures, voltage rails, fan PWM/RPM, soft power-off). |

### `fs.*`

These are the daemon-side primitives. The byte-level methods
(`fs.read` / `fs.write` / `fs.write_chunk`) carry content as
base64 inside the JSON-RPC envelope — useful when the bytes only
exist in memory or in the conversation context rather than as a
file on the host. For "I have a host file, please transfer it"
in either direction, prefer the host-side wrappers
[`fs.upload` / `fs.download`](#per-target-tools) (described
below) — they wrap these primitives with auto-chunking,
auto-base64, auto-zlib, optional resume + SHA-256 verify.

| Method | Description |
|---|---|
| `fs.list` | Directory listing. Optional `recursive` + `max_depth`. |
| `fs.stat` | File or directory metadata. |
| `fs.read` | Byte-level read: returns base64 of `length` bytes from `offset` (defaults: whole file from 0). At most 25116672 bytes (just under 24 MiB) per call, so the base64 answer fits a frame; MCPd 2.5 refuses a larger slice with an error (older daemons dropped the connection). Loop client-side for larger ranges, or use `fs_download`. |
| `fs.write` | Byte-level one-shot write: takes base64 payload in the request, writes the whole file. Same ~24 MiB raw cap. For larger payloads use `fs.write_chunk` (or `fs.upload`). |
| `fs.write_chunk` | Byte-level chunked / resumable write at `offset`. First chunk truncates by default; later chunks seek-and-write. Optional `compression="zlib"` + `raw_size`. Optional `total_size` on the first chunk pre-extends the file. Building block for `fs.upload` on daemons before 2.3. |
| `fs.stream_get` | (2.3+) Raw bulk read. Params `path`, `offset` (default 0), `length` (default: to the end). The response `{path, offset, length, total_size}` is followed on the same connection by exactly `length` raw bytes, with no base64 and no further frames. A failure while the bytes flow drops the connection; resume from the bytes received. Building block for `fs.download`. |
| `fs.stream_put` | (2.3+) Raw bulk write. Params `path`, `offset` (0 creates or replaces the file; a larger offset resumes and must equal the file's current size), `length` (required). After the response `{..., ready: true}` the client sends exactly `length` raw bytes. A failure while they flow drops the connection; confirm with `fs.stat` on the same connection (the file is closed before the next request is read). Building block for `fs.upload`. |
| `fs.stream_status` | (2.3+) The last raw stream on this connection: `{dir ("get"|"put"), offset, bytes, complete, crc32}`. `crc32` is zlib's CRC-32 of the bytes moved; compare it with your own to check the stream end to end (a card that computes TCP checksums itself leaves the bytes before it unchecked by TCP). |
| `fs.delete` | Delete a path. Optional `recursive`. |
| `fs.makedir` | Create a directory. |
| `fs.rename` | Rename / move a file or directory. |
| `fs.protect` | Set protection bits on a path. |
| `fs.copy` | Copy a file *on the target* (preserves protection and date via `CLONE`). Both src and dst are paths on the same Amiga. |
| `fs.hash` | Streaming SHA-256 of a file. |
| `fs.sync` | Flush a filesystem's cached writes to disk and wait for the handler to confirm (`ACTION_FLUSH`). `path` (default `SYS:`) may name a volume, drawer or file. AmigaOS commits writes on its own schedule, so a write can still be only in RAM when a machine stops abruptly — a killed QEMU guest, a power cut, a cold reboot — and is then lost. `qemu.stop` calls this automatically. |

### `exec.*`

Every command runs as a **job** with an id (daemon 2.0+). A job
outlives the call that started it, so a caller whose wait ran out can
still follow it or stop it. Jobs run at priority **-2** by default and
are capped at 0, one below MCPd's own connection workers, which run
at +1 so a busy program at the normal priority can't starve MCPd. Programs a job starts itself with
`Run` begin at priority 0 whatever the job's priority. MCPd keeps the
last 32 job records; if all 32 are still running, a new job is
refused. Job shells run with requesters off, so a command that touches
a missing volume fails instead of opening "Please insert volume".

| Method | Description |
|---|---|
| `exec.cmd` | Run an AmigaDOS command and wait up to `timeout_ms` (enforced). Optional `args[]`, `cwd`, `priority`, `stream`, `sandboxed` (the command runs a program under SandboxVM; set by the host's sandbox mode). Returns `output`, `exit_code`, `result2` (IoErr), `job_id`, `state`, `pid`, `priority`, `elapsed_ms`, `truncated` (output over 1 MiB; on MCPd 2.5+ the rest stays readable with `exec.output` from that offset), `output_bytes` (the full size). Still running at the deadline: an error (-32001) whose `data.job_id` names the job, or with `return_running: true` a normal result with `state: "running"` and `exit_code: null`. Either way the command **keeps running**. |
| `exec.status` | A job's state without its output: running or exited, `exit_code`, `result2`, `pid`, `priority`, `elapsed_ms`, free memory before and after, the break signals sent. `job_id`. |
| `exec.output` | Read a job's output from `offset` (up to `max_bytes`, default 64 KiB), running or finished; `eof` once it has exited and all of it was read. AmigaDOS often flushes a command's output only when the command ends, so a running job may show less than it has printed. Output that `exec.cmd` already returned in full is deleted. |
| `exec.kill` | Send a running job a break signal (`signal` c, d, e or f; default c) and wait up to `wait_ms` (default 2000) for it to exit. A program that ignores breaks keeps running and comes back `exited: false`; nothing is removed by force. `force: true` is accepted only for a `sandboxed` job: it sends CTRL-F, SandboxVM's abort signal. The process id is checked against the live process list first. |
| `exec.list` | Every job record, newest first, plus `worker_priority`, `default_priority` and `max_priority`. |

### `wb.*` (Workbench / Intuition)

| Method | Description |
|---|---|
| `wb.screens` | List every open screen, front to back (walk from `IntuitionBase->FirstScreen`): `public_name` (the stable handle; `null` for a private screen), `frontmost`, `active`, `mouse_x`/`mouse_y` (each screen's own pointer position), title and geometry. |
| `wb.windows` | List windows across all screens, each with its screen's title, `screen_public_name` and index. |
| `wb.publicscreens` | Public-screens registry via `LockPubScreenList`. |
| `wb.frontmost` | Frontmost screen, active screen (each with `public_name`), and active window. |
| `wb.screenshot` | Capture a screen to a PNG: by `screen` (a public screen name, held open while it is captured) or by `screen_index` (depth order, 0 = frontmost). The PNG is written on the target via `graphics.library` ReadPixelArray + `z.library` encode; the host tool downloads it. Works on real hardware **and** QEMU (unlike `qemu.screenshot`, which is QMP-only). |

### `input.*` (keyboard / mouse injection)

> ⚠️ **Disabled by default.** Every method here returns `-32003`
> unless `MCPd` was started with `--enable-input` *or* the sentinel
> file `SYS:System/MCPd/ENABLE-INPUT` exists (run `MCPd-Enable-Input`
> on the target, then restart the daemon). The gate is read once at
> startup, so no RPC can turn it on. Enabling it lets any client that
> can reach port 4322 type and click on the machine as the logged-in
> user. Read [SECURITY.md](SECURITY.md) first.
>
> The host side has a second, independent gate:
> `[targets.<name>.input] enabled = true`. Both must be open.

| Method | Confirm | Description |
|---|---|---|
| `input.state` | — | Pointer position (the frontmost screen's), frontmost/active screen (title and `*_public_name`), `default_public_screen`, active window + geometry, `buttons_down` (buttons held by `input.button`). **Call this before `input.click`** so you know what you are about to click on. |
| `input.type` | ✅ | Type a string as keystrokes. `text` (≤512 chars; the host tool's own default limit is 128, `[targets.<name>.input] max_text_len`), `keymap` (`system` default / `us`), `delay_ms`. Layout-correct: characters are mapped through the target's `keymap.library` (`MapANSI`), including dead-key sequences. Unmappable characters are returned in `unmapped[]`, never silently dropped. |
| `input.key` | ✅ | Press a key or chord: `keys: ["lamiga","q"]` (the host tool also takes `chord: "lamiga+q"`). All but the last entry must be modifiers. `ctrl+lamiga+ramiga` **reboots the machine** and additionally requires `confirm_reset: true`. |
| `input.mouse_move` | — | Move the pointer: `x`+`y` (absolute) or `dx`/`dy` (relative, ±4096). Absolute targets are clamped to the frontmost screen and the achieved position is returned. `steps` (default 1) splits the motion into several events. `absolute_mode`: `delta` (default: read the pointer, then move by the difference) or `raw` (a true absolute event, for A/B testing on hardware). |
| `input.click` | ✅ | Click at the pointer, or at `x`/`y`. `button` (`left`/`right`/`middle`), `count` (1–8), `qualifiers` (modifier keys held during the click, e.g. `["ctrl"]` or `["lshift"]`; names as for `input.key`, `ctrl+lamiga+ramiga` refused). Returns the pointer position actually achieved, as `mouse_move` and `drag` do. |
| `input.drag` | ✅ | Press at `from_x`/`from_y`, move to `to_x`/`to_y`, release. `qualifiers` as for `input.click`. The button is always released, even if the call aborts on a budget overrun. |
| `input.button` | ✅ | Press (`state: "down"`) or release (`state: "up"`) one `button` and leave it so: hold the right button over a menu, move with `input.mouse_move` (moves carry the held button), release over an item. Optional `x`/`y` pre-move and `qualifiers`. A down is **not** released when the call returns — send the `up`; `input.click`/`input.drag` refuse a button held this way. A down on a held button sends nothing; an up without `x`/`y` ignores `screen`, so it always releases. |
| `input.screen_to_front` | — | Bring a public screen (`screen`, required) to the front so the mouse methods act on it. Returns `was_front` and the screen now in front. With one monitor it hides the screen that was in front; with several, each monitor keeps showing its own frontmost screen. |
| `input.scroll` | — | Mouse wheel. `clicks` (1–32), `direction`, `style`: `native` (default, AmigaOS 4's own `IECLASS_MOUSEWHEEL`, which applications receive as `IDCMP_EXTENDEDMOUSE` wheel data) or `newmouse` (the legacy NewMouse rawkey codes; on the X5000 an ordinary Intuition window receives nothing from these). |

**Several screens or monitors.** Intuition keeps a pointer position
per screen, and injected mouse events act on the frontmost screen;
absolute coordinates are that screen's. `mouse_move`, `click`, `drag`
and `scroll` take `screen` (a public name, as `wb.screens` lists it)
and `to_front`: with `screen` alone the call is refused, and nothing
is sent, if that screen is not in front (the error names the one
that is); with `to_front: true` it is brought to the front first.
Each result carries `screen`, the screen the events went to. Without
`screen` the methods behave as before. The host tools refuse
`screen` on an MCPd older than 2.6, which would ignore it.

Per-call caps enforced by the daemon: 256 events, 20 s wall clock,
512 characters of text, 64 drag steps, `delay_ms` 0–1000. A call that
hits a cap stops cleanly and returns `truncated: true`.

Named keys for `input.key`: `shift` `lshift` `rshift` `ctrl` `alt`
`lalt` `ralt` `amiga` `lamiga` `ramiga` `capslock`; `f1`–`f12` (F11/F12 are the AOS4 SDK's `RAWKEY_F11` 0x4B / `RAWKEY_F12` 0x6F, checked on the X5000); `esc`
`return` `tab` `backspace` `del` `help` `space` `up` `down` `left`
`right`; `kp0`–`kp9` `kpdot` `kpenter` `kpminus` `kpplus` `kpmul`
`kpdiv`. A single printable character (`"q"`) also works.

### `debug.*`

| Method | Description |
|---|---|
| `debug.task_snapshot` | Snapshot a named task: registers + frame-chain backtrace via `IDebug->ReadTaskContext`. |
| `debug.symbol` | Resolve an address to module / function / source via `IDebug->ObtainDebugSymbol`. |
| `debug.stacktrace` | Symbolicated backtrace of a named task via `IDebug->StackTrace`. |
| `debug.write_memory` | Write base64 bytes to an arbitrary memory address (requires `confirm: true`). |
| `debug.write_register` | Modify one register in a task's saved exception context (requires `confirm: true`). |

### `events.*`

| Method | Description |
|---|---|
| `events.wait` | Long-poll the given topics (default all three; no subscription needed); returns on first delta or timeout (default 5000 ms, max 60000). |
| `events.subscribe` | Server-push: set this connection's topics (`sys.lastalert`, `debug.exception`). Daemon emits `events.notify` notifications on change. A `debug.exception` subscriber gets every crash the IDebug hook catches after the connection opened (`data.source: "crash_hook"`, with registers) as well as dead-end alerts (`"lastalert"`); unsubscribed connections get neither (MCPd 2.5; 2.4 and earlier sent each hook crash to whichever connection looked first). |
| `events.unsubscribe` | Server-push: clear the subscription. |
| `events.test_emit` | Synthesize a JSON-RPC notification (test path for the server-push wiring). |

### `app.*`

| Method | Description |
|---|---|
| `app.notify` | Post a Ringhio notification via `application.library`. `title`, `text`, `priority` (default 0; above 8 flashes the screen, 10 stays until closed). Returns `result_code`, `queued`. Fails after 10 s if the library does not answer. Before 2.5 this call never returned (see CHANGELOG). |

## MCP tools (host side)

Most tools wrap one of the RPC methods above, with an MCP schema for
parameters and result. The `qemu.*`, `fleet.*`, `tests.*`,
`installer.*`, `serial.*`, `power.*`, `sandbox.*` and `notify.*`
tools, `sys_debug_ring` and `fs_upload` / `fs_download` run on the
host (some of them call daemon methods underneath). `amiga-fleet-mcp --list-tools`
prints the live list.

### Per-target tools

| Tool | Wraps |
|---|---|
| `proto_capabilities` | `proto.capabilities` |
| `sys_version` / `sys_tasks` / `sys_libraries` / `sys_devices` / `sys_ports` / `sys_lastalert` / `sys_uptime` / `sys_memory` / `sys_volumes` / `sys_assigns` / `sys_hardware` / `sys_hardware_i2c` / `sys_hardware_perfcounters` / `sys_executable_symbols` / `sys_applications` / `sys_alert_decode` / `sys_cold_reboot` / `sys_read_ccsr` / `sys_read_pa` / `sys_tlb_dump` / `sys_mcu_cmd` | `sys.*` |
| `sys_debug_ring` | Host-side tool, not a daemon RPC method: runs `C:DumpDebugBuffer` through `exec.cmd` to read the kernel debug ring. Returns the most recent `max_lines` lines, the truncation flag, raw byte size, and an ISO-8601 host capture timestamp. Useful for post-install forensics, hardware bring-up, and as the primitive that `sandbox.last_trap` filters against. `since_s` is reserved for a future timestamp-aware trim — accepted but not yet used (DumpDebugBuffer entries don't carry per-line timestamps). **The AmigaOS debug buffer does not wrap**: once full it stops accepting entries, so on a machine with a verbose driver (a real X5000 with amdgpu-os4 fills ~80 KB during boot) nothing logged after that point is visible here — including MCPd's own beacons and any later trap. Check `raw_size` against a second call: if it doesn't grow, the buffer is exhausted and this tool can't see anything current. |
| `fs_list` / `fs_stat` / `fs_read` / `fs_write` / `fs_write_chunk` / `fs_delete` / `fs_makedir` / `fs_rename` / `fs_protect` / `fs_copy` / `fs_hash` / `fs_sync` | `fs.*` (daemon-side primitives — see [`fs.*`](#fs)) |
| `fs_upload` / `fs_download` | Host-side whole-file wrappers. `transfer="auto"` (default) uses the raw streams `fs.stream_put` / `fs.stream_get` on MCPd 2.3+ (uploads of 1 MiB and more; a broken stream resumes by itself on a new connection) and falls back to `fs.write_chunk` / `fs.read` (auto-chunk, auto-base64, auto-zlib) on older daemons; `"stream"` or `"chunked"` forces one. Each stream is checked with `fs.stream_status`'s CRC-32 where the daemon has it (`crc32_verified` in the result: true when one checked stream carried the whole file, false after a resume); a mismatch sends or fetches that stream again. Optional `resume` + `verify=True` (SHA-256 of both ends). **Use these for "I have a host file, please move it"** — they do not exist as daemon RPC methods, only as MCP tools. |
| `exec_cmd` | `exec.cmd`, except that a command still running at `timeout_s` returns `state: "running"` and its `job_id` instead of raising. **Do not re-run it**: follow it with `exec_status` / `exec_output`, or stop it with `exec_kill`. `priority` defaults to `[defaults] exec_priority`. `sandbox: true` runs `command` (a program path) under SandboxVM so a crash is contained: the result gains a `sandbox` block with the guest's output, `trap_kind` and SandboxVM's trap report (ip, dar, dsisr, registers) from the debug ring, plus `end_reason` (`exit` / `trap` / `aborted` / `timeout`). `sandbox_extmem_mb`, `sandbox_window_mb` and `sandbox_deny_libs` override the target's `[sandbox]` defaults; `sandbox_time_limit_s` passes SandboxVM's `-T` limit (SandboxVM 1.1+). ExtMem machines only. See [USAGE.md § Running commands](USAGE.md#running-commands-exec). |
| `exec_status` / `exec_output` / `exec_kill` / `exec_list` | `exec.*` job follow-up (`exec_kill` takes `wait_s`; `force=True` only for sandboxed jobs, and only where `sandbox_probe` reports `abort_supported`, which needs SandboxVM 1.1 or later). |
| `wb_screens` / `wb_windows` / `wb_publicscreens` / `wb_frontmost` | `wb.*` introspection |
| `wb_screenshot` | `wb.screenshot` — capture a screen to PNG on the target, download it, optionally inline it as base64. Works on real hardware, unlike the QMP-based `qemu_screenshot`. |
| `input_state` / `input_type` / `input_key` / `input_mouse_move` / `input_click` / `input_drag` / `input_button` / `input_scroll` / `input_screen_to_front` | `input.*` — **disabled by default**, needs the daemon gate *and* `[targets.<name>.input] enabled = true`. See [`input.*`](#input-keyboard--mouse-injection). |
| `debug_task_snapshot` / `debug_symbol` / `debug_stacktrace` / `debug_write_memory` / `debug_write_register` / `debug_read_registers` / `debug_read_memory` / `debug_set_breakpoint` / `debug_clear_breakpoint` / `debug_step` / `debug_continue` / `debug_backtrace` / `debug_stop_reason` / `debug_detach` | `debug.*` (per-task IDebug + whole-system GDB stub). `debug_write_memory` and `debug_write_register` send the daemon's `confirm: true` themselves, so calling the tool is the confirmation. |
| `events_wait` | `events.wait` (long-poll only). The other three `events.*` methods are exposed only as daemon RPC; clients invoke them via the transport directly. |
| `app_notify` | `app.notify` |

### QEMU lifecycle tools (per-target, QEMU only)

| Tool | Description |
|---|---|
| `qemu_start` | Boot a target from its `qemu_config`. |
| `qemu_stop` | Stop the guest. Works on one this process did not start (falls back to QMP `quit`). Flushes the guest's filesystem first via `fs.sync` whenever the guest's MCPd answers, so an abrupt stop does not discard recent writes. Against a daemon without `fs.sync` it instead waits up to `settle_s` (default 10) after the last write made through this process; `settle_s=0` skips that wait. The result's `settled` field says which happened. |
| `qemu_reset` | Restart the guest by stopping and starting it — the only restart an AmigaOS 4 guest reliably survives. `system_reset=True` sends the raw QMP command instead, for non-AmigaOS guests. |
| `qemu_status` | Whether a guest is alive, whoever started it, plus `owned` — true only when this process holds the QEMU handle (a `pid` is available only then). |
| `qemu_screenshot` | PNG of the framebuffer via QMP `screendump`. |
| `qemu_savevm` / `qemu_loadvm` / `qemu_list_snapshots` / `qemu_delete_snapshot` | Guest-state checkpoint / restore / inspect / delete (qcow2 internal snapshots, RAM included). QEMU refuses `savevm` while a VirtFS share (`SHARED:`) is mounted. `qemu_loadvm` refuses a name `info snapshots` does not list; a failed save or load leaves the VM running. |
| `qemu_restore_point_set` | Set a restore point for a stopped machine. Each covered qcow2 disk moves to `restore-point/<name>` beside it and an empty overlay on it takes the disk's place, so configs and other launchers see no change. A disk is covered when every target using it has its config in this target's config folder. Kickstart files (`-device loader,file=` / `-initrd`) in that folder, of every target using the covered disks, are copied there too. Disks also used by machines in other folders (a shared `work.qcow2`), raw images, `fat:` folders, read-only and CD-ROM drives are skipped and listed. `replace=true` moves an existing point to now (commits the overlay into the base). Refused while any target using the files is running. |
| `qemu_rollback` | Return a stopped machine to its restore point: each overlay is replaced by an empty one and the saved Kickstart files are copied back. Requires `confirm=true`. |
| `qemu_restore_point_status` | Whether a point is set, its date, each disk's state (`set`, `plain`, `foreign-backing`) and overlay size, whether each Kickstart file differs from its saved copy, what was skipped, and which other targets share the files. |
| `qemu_restore_point_remove` | Drop the restore point and keep the current state: the overlay is committed into the base, which becomes the plain disk again. Requires `confirm=true`. |

The captured QEMU serial output is exposed as the read-only resource
`amiga://{target}/qemu/serial_log`, not as a tool.

### Multi-target tools (`fleet.*`)

| Tool | Description |
|---|---|
| `fleet_list_targets` | List configured targets with their channel summary. Optional `tags` filter (a target must carry every tag). |
| `fleet_target_status` | Per-target reachability: `qemu_running` (true when the guest's ports answer, whoever started it), `mcpd_reachable`, `qmp_reachable`. |
| `fleet_snapshot` | One-call health summary across the entire fleet. |
| `fleet_run_on_all` | Run a method on every (or tag-filtered) target in parallel. |
| `fleet_barrier` | Same as `run_on_all` but with a per-target timeout (`per_target_timeout_s`, default 30); a slow target gets a -32002 entry. |
| `fleet_quorum_run` | Fan out, return as soon as `quorum` targets succeed and cancel the rest (`overall_timeout_s`, default 60). |
| `fleet_relay` | Copy a file from one target to another via the host. |
| `fleet_discover` | Probe for MCPd instances: UDP broadcast for machines on the LAN, plus a direct probe to the forwarded discovery port of every configured QEMU target (a guest behind `hostfwd` cannot hear a broadcast). Each responder is reported with the endpoint the host can actually reach and, where it matches a configured forward, the `target` name; `target` is `null` for a daemon the config doesn't know about. |

### Notification helpers

| Tool | Description |
|---|---|
| `notify_fleet` | Broadcast a Ringhio popup to every (or tag-filtered) target in parallel. |
| `notify_on_alert` | Long-poll a target's `debug.exception` topic; post a popup when one fires. |

### Test orchestration (`tests.*`)

| Tool | Description |
|---|---|
| `tests_list_suites` | Enumerate available test suites from the AmigaQemuTests harness. |
| `tests_run_suite` | Run a specific suite. Optional `priority` for the jobs it starts (default `[defaults] exec_priority`). |
| `tests_run_standard_dos_tests` | Convenience wrapper around the standard DOS test set. |
| `tests_parse_output` | Parse harness output into structured pass / fail counts. |

### Native installer (`installer.*`)

End-to-end AmigaOS 4.1 FE install pipeline.

The frequently-repeated parameters (`dest_volume`, `sources_dir`,
`machine`, `iso_filename`) can be defaulted in `config.toml`
under `[defaults]` so a typical session does not have to repeat
them on every call — see [USAGE.md § Per-tool
defaults](USAGE.md#per-tool-defaults).

The tools that change the target need `confirm=True`:
`installer_copy_tree`, `installer_apply_lha`,
`installer_write_kicklayout`, `installer_patch_kicklayout`,
`installer_stage`, and `installer_install_x5000` / `installer_run`
when `dry_run=False`.

| Tool | Description |
|---|---|
| `installer_list_machines` | List supported target machines with their canonical IDs, friendly names, and aliases. |
| `installer_required_files` | For a given machine, the file manifest the installer expects under `sources_dir`. Honours `[defaults] machine`. |
| `installer_scan_sources` | Walk a host-side directory and report which install files are present, ambiguous, or unsupported. Honours `[defaults] sources_dir`. |
| `installer_preflight` | Composite pre-install safety check: `sources_dir` validity, machine resolution, dest-volume mount + cleanliness, mandatory-binaries availability. Read-only. Honours `[defaults] dest_volume / sources_dir / machine`. |
| `installer_stage` | Upload ISO + Update LHAs + Enhancer + extras + MCPd + bundled AmiDock prefs into `<dest>:tmp/`. Multi-GB upload; requires `confirm: true`. The AOS 4.1 diskimage tools are sourced from the running AmigaOS / install ISO, not staged from the host. Honours `[defaults] dest_volume / sources_dir / machine / iso_filename`. |
| `installer_mount_iso` | Mount an ISO via `diskimage.device` + `MountDiskImage`. Reversible via `installer_unmount_iso`. |
| `installer_unmount_iso` | Eject an ISO from a `diskimage.device` unit. Idempotent. |
| `installer_copy_tree` | Recursive AmigaDOS `Copy ALL CLONE QUIET` between paths on a target. |
| `installer_apply_lha` | Extract an LHA archive to a destination directory via `LhA x`. |
| `installer_read_kicklayout` | Read `<dest_volume>Kickstart/Kicklayout` as text. Honours `[defaults] dest_volume`. |
| `installer_write_kicklayout` | Write Kicklayout content; backs up the existing file first. Honours `[defaults] dest_volume`. |
| `installer_patch_kicklayout` | Atomic read-modify-write of Kicklayout: add modules + verbatim text replacement. Honours `[defaults] dest_volume`. |
| `installer_install_x5000` | Run the AmigaOne X5000 install sequence end-to-end. Defaults to `dry_run=True`. Honours `[defaults] dest_volume / sources_dir / iso_filename`. |
| `installer_run` | Dispatcher to any per-machine install sequence. Honours `[defaults] dest_volume / sources_dir / machine / iso_filename`. |
| `installer_verify` | Walk the per-machine post-install manifest and verify each file is present (with optional SHA-256). Honours `[defaults] dest_volume / machine`. |

### Serial capture (`serial.*`)

Host-side capture of a target's debug UART (for example, an
X5000's rear-panel DB9). Useful for reading kernel-debug output
during boot or crash investigation without tying up the cable in a
terminal program.

Every tool takes `channel`: `uboot` (the default, the rear-panel
DB9) or `mcu`, matching `[targets.<name>.channels.uboot]` /
`[targets.<name>.channels.mcu]`. On `serial_status` it is an optional
filter instead, with no default.

| Tool | Description |
|---|---|
| `serial_start` | Open the configured serial port and start a background capture to a host-side log. |
| `serial_stop` | Stop a running capture. Idempotent. |
| `serial_status` | List active captures. Optional filters by target and port. |
| `serial_read` | Read bytes from a capture log starting at `offset`. |
| `serial_tail` | Read the last `max_bytes` of a capture log. |
| `serial_clear` | Truncate the capture log. Capture must be stopped. |

### Power control (`power.*`)

Host-side driver for the X5000 / A1222 internal MCU debug shell,
reached via the FTDI USB-TTL header on the Amiga motherboard
(X5000 P18, A1222 P15). Bypasses MCPd entirely — works even when
AOS / MCPd are off or wedged. `power.on` is the only software path
to boot a fully-off X5000.

Requires `[targets.<name>.channels.mcu]` configured with the host
serial port + 38400 baud. Honours `[server] default_target`.

| Tool | Confirm | Description |
|---|---|---|
| `power_help` | — | List the MCU shell's commands (`help`). |
| `power_identify` | — | MCU H/W + F/W revisions (`id`). |
| `power_identify_dates` | — | MCU + CPLD build date and time (`id date`). |
| `power_sensors` | — | Voltages + temperatures, human-formatted (`v`). For the structured wire form, use `sys.mcu_cmd cmd="v"`. |
| `power_toggle_stream` | **yes** | Toggle continuous-emission state (`q`). Optional `watch_s` to capture for N seconds and auto-toggle off. |
| `power_on` | **yes** | Power up all supplies (`p`). Boots a powered-off X5000; **resets if already on**. |
| `power_off` | **yes** | Shut down all supplies (`s`). |
| `power_shell` | **yes** | Generic shell-command passthrough (escape hatch). |

While a board is powered off, only `power.on` and `power.off` are safe to send: every other MCU command leaves a cold MCU unresponsive to everything, including `power.on`, until the PSU is switched off at the mains for about a minute. The query tools therefore refuse when the target's daemon is unreachable, which is the available evidence that a board is off. Pass `force=True` to override — a machine mid-boot, or one whose daemon died, looks the same from here.

### Sandbox harness (`sandbox.*`)

Driver- and program-iteration loop on top of
[SandboxVM](https://github.com/derfsss/SandboxVM) — a PPC AOS4 binary
that runs guest ELFs inside a sandboxed `IExec` clone with a
`tc_TrapCode` trampoline that catches DSI / ISI / illegal /
alignment / privilege traps so the host process survives. Lets an
agent edit-compile-deploy-run a binary without power-cycling on
every crash.

Every `sandbox.*` call probes the target up front. The probe
fails fast with a typed code (`SANDBOXVM_MISSING`,
`SANDBOXVM_BROKEN`, `SANDBOXVM_INCOMPATIBLE_TARGET`) so a
misconfigured target raises an obvious error rather than
half-running.

Pegasos II is refused at probe time — SandboxVM requires ExtMem
(X5000 / X1000 / A1222 / QEMU AmigaOne).

| Tool | Confirm | Description |
|---|---|---|
| `sandbox_probe` | — | Path resolution + executability + machine compatibility. Returns a structured `SandboxProbeResult`, including `sandboxvm_version` (from the binary's `$VER`) and `abort_supported` (SandboxVM 1.1+, needed for `exec_kill force=True`). Bypasses the in-process probe cache (60 s TTL). |
| `sandbox_deploy` | **yes** | Upload sandboxvm to the target. Convenience wrapper around `fs.upload`: source from `[paths] sandboxvm` (or explicit `source` arg), dest from `[targets.<name>.sandbox.path]` (defaults to `SYS:Tools/sandboxvm`). Verifies via SHA-256 and re-probes the just-uploaded path so the cache can't be shadowed by a legacy default-path binary. |
| `sandbox_run_guest` | — | Run one guest ELF. Probe-gated, lock-serialised, `T:capture` files slurped + classified. Returns `exit_code` (sandboxvm's own: 0 clean, positive guest rc, negative trap type with SandboxVM 1.0; with 1.1 a guest's positive rc passes through capped at 127, every trap is 50, aborted 51, timed out 52; on 50 the trap kind is read from SandboxVM's report in the debug ring), `trap_kind` (`DSI`/`ISI`/`alignment`/`program`/`fp_unavailable` when matched), `trap_fingerprint` (`kmod_libcall_null4` for the documented `HD_SCSICMD via DoIO` limitation), `stdout` / `stderr` / `capture_paths`. |
| `sandbox_run_driver` | — | Load a driver via SandboxVM resident-driver mode (`-r`). Scans the driver's `RTF_AUTOINIT` Resident, applies PPC ELF relocations, and calls `CLT_InitFunc` with the sandboxed `IExec`. With `test=` set, runs the test ELF as a follow-on guest in the same Guest context so `OpenLibrary(<driver-name>)` resolves through the resident-lib registry. Same return shape as `run_guest`. |
| `sandbox_run_batch` | — | Run up to 16 guests sequentially in a single SandboxVM invocation. Returns a `BatchRunResult` with per-entry classification + the aggregate (last non-zero rc, mirrors SandboxVM's own convention). Per-guest argv and per-guest deny-lists are NOT supported (SandboxVM constraint); use `sandbox.run_guest` per-binary if you need either. Optional `priority` for the batch's job. |
| `sandbox_last_trap` | — | Filter the kernel debug ring for SandboxVM trap signatures. Wraps `sys.debug_ring` with a 3-attempt × 200 ms retry loop so a `last_trap` call immediately after a crashed `run_guest` doesn't race the kernel ring write. Returns the matched trap block plus structured `trap_kind` / `fingerprint` / `traptype_hex`. `found=False` is the legitimate "no trap to report" outcome. |

For arbitrary AmigaDOS commands without the SandboxVM harness, use
`exec.cmd`. For JSON-config-driven multi-step test bundles without
SandboxVM, use `tests.run_suite`.

### Namespace dispatchers

Each major namespace also has a single dispatcher tool that takes a
`method` argument and a parameter dict. They cover the same surface
as the fine-grained tools above and are useful when a client wants
to script an operation by method name rather than by tool name.

| Dispatcher | Routes to |
|---|---|
| `fs` | `fs.*` |
| `exec` | `exec.*` (`cmd` returns a running job at its timeout, like `exec_cmd`) |
| `sys` | `sys.*` |
| `wb` | `wb.*` |
| `input` | `input.*` (disabled by default) |
| `debug` | `debug.*` |
| `qemu` | `qemu.*` |
| `fleet` | `fleet.*` |
| `tests` | `tests.*` |
| `events` | `events.*` |
| `app` | `app.*` |
| `installer` | `installer.*` |
| `serial` | `serial.*` |
| `power` | `power.*` |
| `sandbox` | `sandbox.*` |

## MCP resources

Live, read-only data exposed under the `amiga://` URI scheme.

| URI | Description |
|---|---|
| `amiga://fleet/targets` | Configured targets: name, type, display name, machine, MCPd / QMP / GDB endpoints, and whether this server's QEMU process for it is running. |
| `amiga://{target}/sys/version` | Per-target Kickstart / Workbench snapshot. |
| `amiga://{target}/sys/tasks` | Per-target live task list. |
| `amiga://{target}/proto/capabilities` | Per-target daemon capability report. |
| `amiga://{target}/qemu/serial_log` | QEMU serial output captured since this server's last `qemu.start` of the target: the last 1 MiB (empty for a guest this server didn't start, or a remote target). |
| `amiga://runs/` | Index of archived tool-call runs. |
| `amiga://runs/{run_id}` | Metadata for a specific run. |
| `amiga://runs/{run_id}/calls` | NDJSON of tool calls in a run (capped at 1 MiB). |

## MCP prompts

Ready-made workflows. A client lists them and, when the user picks
one, sends the filled-in text to the model, which then calls the
tools it names. In Claude Code they appear as
`/mcp__amiga-fleet__<name>` commands. Arguments are optional except
the file paths and `repro`; with no `target`, the model asks which
one.

| Prompt | Arguments | What it does |
|---|---|---|
| `getting_started` | `target` | Read-only tour of one machine: version and board, volumes, memory, tasks, a screenshot, then three suggestions for what to ask next. |
| `investigate_crash` | `target`, `what_happened` | Collects the evidence after a crash or hang (`sys_lastalert` + `sys_alert_decode`, `sys_debug_ring`, the crash hook's `debug.exception` report, tasks and jobs, a screenshot) and explains the likely cause. Changes nothing. |
| `deploy_and_run` | `local_path`, `target`, `remote_dir` (default `RAM:`), `args` | Uploads a program, sets its `e` bit if needed, and runs it, under SandboxVM when `sandbox_probe` says it's available. |
| `check_fleet` | `tags` (comma-separated) | `fleet_snapshot` (uptime, free memory and last alert per target), decodes any alert, and sums it up in one table. |
| `safe_reboot` | `target` | Cold boot without losing writes: no running jobs, `fs_sync`, a fresh serial log, then `power_off` / `power_on` on real hardware or `qemu_stop` / `qemu_start` on QEMU (never `sys_cold_reboot` on an X5000, never `qemu_reset`), and wait for the `[MCPd] ready` line. Asks first. |
| `deploy_library` | `local_path`, `remote_path`, `target` | Dated backup with `fs_rename`, `fs_upload` with verify, the cold boot above, then confirms the new version is the one loaded. Never `Avail FLUSH`. |
| `run_test_batch` | `local_script`, `target`, `remote_dir` (default `RAM:`), `results` | Runs an AmigaDOS script as a tracked job with a short timeout, follows it with `exec_status` / `exec_output` without re-running it, and collects the results. |
| `ab_test_fix` | `repro`, `local_path`, `remote_path`, `target` | Runs the reproduction (expect a failure), deploys the fix with a cold boot, checks it's loaded, runs it again (expect a pass), and tables before against after. |

## Helper scripts

Located in `scripts/`. Run with `python scripts/<name>.py`, using the
Python from `host/.venv`: most scripts import `amiga_fleet_mcp`, and
some import `qmp_client` / `serial_client` from the `qemu-runner`
package, which is installed only as a host dependency.

### Install / lifecycle

| Script | Description |
|---|---|
| `install_mcpd_autostart.py [endpoint] [binary]` | Drop MCPd at `SYS:System/MCPd/`, upload the watchdog, patch `S:Network-Startup`. Idempotent. |
| `x5000_bootstrap_mcpd.py --host <ip>` | One-time bootstrap: upload `mcpd/MCPd` to `RAM:MCPd` on the target and launch it through a SerialShell already running there. |
| `x5000_kill_mcpd.py --host <ip>` | Stop a running MCPd through SerialShell (`Break N C`) so a new build can be bootstrapped. |
| `install_mcpd_via_serialshell.py --host <ip> [--port 4321] [--mcpd-binary F] [--mcpd-install-script F] [--serialshell-binary F]` | Bring MCPd up on a machine that only has SerialShell: uploads a fresh SerialShell to `C:`, then MCPd and `MCPd-Install`, and runs the install. |

### Validation

| Script | Description |
|---|---|
| `validate.py --endpoint host:port [--rounds 1,2,3,4,5]` | Parametric runner for the validation suites against any endpoint. |
| `validate_full.py --endpoint host:port [--skip-stress] [--skip-mcp]` | Capability sweep covering connectivity, fs, exec, sys, wb, debug, events, application library, edge cases, MCPd 2.x jobs, chunked and streamed transfers (CRC-checked), the screen-blanker hold, `wb.screenshot` (including 8-bit screens), stress, and the host MCP protocol layer. Checks skip when the daemon lacks the method. The place for coverage of a new method. |
| `validate_regressions.py --endpoint host:port` | Regression checks for the bugs fixed in MCPd 2.5, on a freshly booted QEMU guest: `app.notify` answers and transfers still work after it, the blanker hold is visible, `fs.read` refuses a slice too large for a frame without dropping the connection, a truncated `exec.cmd` answer leaves the rest readable, crash-hook reports reach only `debug.exception` subscribers, and the 16-worker cap holds and frees its slots. Runs a deliberately crashing program (leaves a GrimReaper requester). |
| `validate_input.py --target <name> [--shared-dir DIR] [--restart-mode qemu\|cold\|manual] [--keep-running]` | End-to-end check of the `input.*` gate and injection path on a live target: refuses everything by default, opens only after `MCPd-Enable-Input` + a restart, types ASCII and non-ASCII into a Shell (byte-checked through the guest's `SHARED:` volume), drags a window, verifies the `confirm` guards, then closes the gate again. By default kills/relaunches QEMU for the restarts; on real hardware use `--restart-mode cold` (`sys.cold_reboot`, with an MCU power-cycle fallback) or `manual`. |
| `validate_durability.py --endpoint host:port [--skip-long]` | Out-of-the-box durability sweep: raw-socket frame fuzzing, JSON-RPC envelope abuse, error-code coverage, connection lifecycle, long-running stability, filesystem corner cases, exec.cmd corners, subscription state transitions, concurrency, numeric boundaries, cross-method workflows, MCP resources, fleet host tools, CLI flags. |
| `round1_validation.py` … `round5_serverpush_validation.py` | The individual suites; standalone, against `$MCPD_ENDPOINT` (default `127.0.0.1:4322`). |
| `qemu_install_test.py` | End-to-end: launch QEMU, bootstrap, install, kill+relaunch, verify auto-start, run rounds 1-4. |
| `concurrent_x5000_qemu.py` | Drive an X5000 and a QEMU pegasos2 guest simultaneously; verifies fleet fan-out, relay, barrier. |
| `x5000_probe.py --host <ip>` | Pre-MCPd probe through SerialShell: `Version FULL`, `Info`, `Avail FLUSH`. |
| `x5000_method_sweep.py` | Exercise a core subset of methods (fs, sys, wb, exec, plus `sys.tlb_dump` / `sys.mcu_cmd t` on boards that have them) on a live target. |

### Installer

| Script | Description |
|---|---|
| `run_installer_x5000.py` | Drive an end-to-end X5000 install via `installer_run`. **Live**: runs with `dry_run=False, confirm=True`. |
| `run_installer_stage.py` | Drive `installer_stage` to upload the ISO + Update LHAs + Enhancer + extras + MCPd to a target. |
| `build_release_lha.py --target <name> [--version V] [--out DIR]` | Assemble the release archive on an AmigaOS target (a QEMU guest is fine) so the AmigaOS protection bits are baked into the file users download. Stages the daemon, the install scripts and a README, sets the executable and script bits, runs `LhA`, extracts the result again to prove the flags survived, then downloads the archive and tidies up after itself. |
| `deploy_mcpd_x5000.py` | One-shot deploy of a freshly built MCPd to a running X5000: chunked upload of the binary only (no autostart or watchdog changes; use `install_mcpd_autostart.py` for those). |

### Diagnostics and probes

| Script | Description |
|---|---|
| `tail_serial.py --port COMx --out FILE [--baud N]` | Open a serial port directly and log it to a file, without an MCP server. |
| `validate_serial_tools.py` | Smoke-test the host-side `serial.*` capture lifecycle. |
| `investigate_crash.py` | Pull a crash snapshot via `debug.*` after a target has alerted. |
| `test_crashhook.py` | Run a NULL-dereferencing binary and check the IDebug crash hook sends a `debug.exception` notification and updates `sys.crashhook_status`. |
| `test_events_soak.py` | Long-running event-channel soak test. |
| `probe_x5000_uboot.py`, `probe_x5000_mcu.py`, `probe_mcu_debug.py`, `probe_x5000_netinterfaces.py` | Hardware-specific probes used during X5000 bring-up. |
| `fetch_x5000_kickstart.py` | Pull the live `SYS:Kickstart/` tree off a real X5000 for offline analysis. |
| `fix_a1222_network_startup.py`, `fix_x5000_disk_info_and_neticon.py`, `fix_emu10kx_via_serialshell.py` | Targeted fix-up scripts for known target-specific quirks (the last uses SerialShell to move the `emu10kx.audio` driver that stops an X5000 install booting out of `BootTest:DEVS/AHI/`). |
| `crashtest.c` | Deliberate-crash fixture for the `debug.exception` crash hook: dereferences an unmapped address. Cross-compile with `ppc-amigaos-gcc -o crashtest crashtest.c`. |
| `apply-patches.sh` | Applies `third-party/<name>-patches/*.patch` to the matching submodules (`git apply`); a no-op when there are none. |

## AmigaDOS install scripts

Located in `mcpd/install/`. Run from a Shell on the target with
`Execute <name>`.

| Script | Description |
|---|---|
| `MCPd-Install` | Install MCPd to `SYS:System/MCPd/MCPd`, set protection bits, back up `S:Network-Startup`, idempotently append the launch line. Also copies the two input scripts below — copied, never run. |
| `MCPd-Enable-Input` | Create `SYS:System/MCPd/ENABLE-INPUT`, the persistent gate for the `input.*` namespace. Prints a warning first; needs an MCPd restart to take effect. Also installed by `installer.stage` + the `install_mcpd` step, and by `scripts/install_mcpd_autostart.py`. |
| `MCPd-Disable-Input` | Remove the sentinel again. Needs an MCPd restart; does not undo a `--enable-input` flag on a running daemon's command line. |
| `MCPd-Uninstall` | Restore `S:Network-Startup` from backup; remove `SYS:System/MCPd/` (sentinel and both input scripts included). |
| `MCPd-Watchdog` | Relaunch wrapper: runs MCPd in a loop with a five-second back-off between exits. Writes `T:MCPd-Watchdog.log`. |

## Build commands

| Command | Description |
|---|---|
| `cd mcpd && make docker-build` | Cross-compile MCPd via the `walkero/amigagccondocker:os4-gcc11` Docker image. |
| `cd mcpd && make all` | Cross-compile MCPd using a locally-installed `ppc-amigaos-gcc`. |
| `cd mcpd && make clean` | Remove built artefacts. |
| `cd host && uv sync` | Install host dependencies into `.venv/`. |
| `cd host && uv build` | Build a wheel + sdist into `host/dist/`. |
| `cd host && uv run pytest tests/unit -q` | Run the unit-test suite. |
| `cd host && uv run mypy src/amiga_fleet_mcp` | Strict type-check. |
| `cd host && uv run ruff check src` | Lint. |
