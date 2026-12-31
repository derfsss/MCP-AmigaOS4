# Change log

## 2.10 — A restart as at power-on

### Changed

- **`sys.cold_reboot` uses `C:Reboot` on X1000, X5000 and A1222.** It
  leaves the hardware as at power-on. After `IExec->ColdReboot`, which
  MCPd used until now, the graphics card of an A1222 did not start. If
  the machine is still there after 60 seconds, MCPd calls
  `IExec->IceColdReboot` itself. All other machines are restarted as
  before, because `C:Reboot` stops a QEMU guest for good. The new
  parameter `method` (`auto`, `reboot`, `cold`) chooses one, and the
  answer says which was used.

## 2.9 — A complete list of tasks

2.9 includes everything from 2.7 and 2.8, which were never released on
their own.

### Fixed

- **`sys.tasks` gives each task once.** Now and then an answer had only
  part of the tasks, or listed many of them twice (seen: 178 for about
  100). The task lists were read under `Forbid()`, but interrupts change
  them too, and memory was allocated for the answer while they were
  read. They are now copied with interrupts disabled, and the answer is
  made afterwards. `events.wait` with `sys.task` read them in a similar
  way, so it could report tasks as removed and added again. It also
  follows up to 512 tasks now, not 128.

## 2.8 — A clean stop (never released on its own; ships in 2.9)

2.8 includes everything from 2.7, which was never released on its own.

### Fixed

- **MCPd stops cleanly at Ctrl-C.** The connection processes and the
  discovery responder run code of the MCPd binary, but MCPd did not
  wait for them (nor ever stop the responder), so they could go on in
  memory that was already free. It now asks each one to end, breaks
  the commands they wait for and leaves only when they are gone. A
  process that has crashed is not waited for.
- **MCPd's own processes cannot end too early.** A process that ends
  before `CreateNewProc()` has returned can damage DOS's process list.
  They now begin only after that.
- **The crash hook no longer outlives MCPd.** AmigaOS calls it whenever
  a program that has it opens or closes a library, or ends. The shell
  that ran MCPd and every program started through MCPd kept it after
  MCPd had ended, so the next such call jumped into freed memory. In
  practice stopping MCPd, or its restart by MCPd-Watchdog, could take
  the whole machine down.

## 2.7 — Modifier keys, held buttons, restore points (never released on its own; ships in 2.9)

2.7 includes everything from 2.6, which was never released on its
own. A 2.6 daemon has the screen methods but none of the input
changes below.

### Added

- **Modifier keys on mouse input.** `input.click` and `input.drag`
  take `qualifiers` (`["ctrl"]`, `["lshift"]`, ...): the keys are
  pressed before the button, set in the qualifier of each mouse event
  and released after it, so Ctrl+click and Shift+click reach programs
  as they do from a real keyboard and mouse. Ctrl+LAmiga+RAmiga is
  refused. The host refuses `qualifiers` for an MCPd without them.
- **Held mouse buttons.** `input.button` presses or releases one
  button and leaves it so: hold the right button over a menu, move
  with `input.mouse_move` (moves carry the held button) and release
  over an item, or drag in steps. `input.state` lists `buttons_down`;
  `input.click` and `input.drag` refuse a button held this way. The
  host refuses `state: "down"` where `allow_drag = false`.
- **A QEMU build per target.** A target's own `qemu_binary` overrides
  `paths.qemu_binary` for `qemu.start`.
- **Restore points for QEMU machines.** `qemu.restore_point_set`
  freezes a stopped machine's qcow2 disks behind overlays (the disk
  moves to `restore-point/` beside it and an empty overlay takes its
  name, so the machine's config and any other launcher are unchanged)
  and saves its Kickstart files. `qemu.rollback` (`confirm=true`)
  returns to that moment (0.06 s measured: it only replaces the
  overlay, never copies the disk),
  `qemu.restore_point_status` shows what is covered and changed, and
  `qemu.restore_point_remove` (`confirm=true`) keeps the current state
  and drops the point. Unlike `savevm` it works with a VirtFS share or
  virgl attached. Covered: qcow2 disks that only machines configured
  in the same folder use (a `work.qcow2` shared with machines in other
  folders is skipped and listed); every target using the files must be
  stopped. New
  optional `[paths] qemu_img` (default: beside `qemu_binary`).

## 2.6 — Several screens (never released on its own; ships in 2.9)

### Added

- **Screens by name.** `wb.screens` gives each screen its public
  name, whether it is in front or active, and its own pointer
  position; `wb.windows`, `wb.frontmost` and `input.state` give public
  names too, and `input.state` the default public screen. A title can
  change at any time and an index is only the depth order; the public
  name is the handle to use.
- **`wb.screenshot` by name.** `screen` captures a public screen
  wherever it is in the depth order, held open while it is captured.
- **Mouse input on a chosen screen.** Mouse events act on the
  frontmost screen. `input.mouse_move`, `input.click`, `input.drag`
  and `input.scroll` take `screen` and `to_front`: the call is refused
  if the named screen is not in front, or brings it there first with
  `to_front`. The new `input.screen_to_front` brings a screen forward
  on its own. Each result names the screen used. With several
  monitors, each showing its own screen, this is how input reaches
  the other monitor.
- The host tools refuse `screen` when the target's MCPd predates
  2.6, because an older daemon ignores the parameter and would act on
  the frontmost screen.

## 2.5 — Notifications that return

### Fixed

- **`app.notify` never returned, and on 2.4 it then stopped every
  file transfer.** application.library's `Notify()` blocks for good
  when it is called from a task other than the one that registered
  the application, and MCPd registered from its main task but posted
  from its connection workers. On 2.4, every transfer then waited
  behind the stuck call too, because the screen-blanker hold sets an
  application attribute; so did `sys.applications`. MCPd now has one
  process, "MCPd applib", that registers it and makes every such
  call; workers queue requests to it and never wait on the library
  for a transfer. `app.notify` gives up with an error after 10 s if
  the library does not answer. Seen on QEMU AmigaOne guests; the
  same code ran on every target.
- **Crash-hook reports went to the wrong connection.** A crash the
  IDebug hook caught was sent, as a `debug.exception` notification,
  to whichever connection looked first, subscribed or not, and to no
  other. It now goes to every connection subscribed to
  `debug.exception`, and to none that is not; a connection is never
  sent crashes from before it opened. `events.wait` with the
  `debug.exception` topic now also returns for these crashes. Each
  `debug.exception` event carries `data.source`: `"crash_hook"` or
  `"lastalert"`.
- **`fs.read` of 24 to 32 MiB dropped the connection.** The slice
  passed the daemon's 32 MiB check, but its base64 answer did not fit
  a frame. Slices are now capped at 25116672 bytes, the size the host
  already used, and a larger one is refused with an error.
- **`exec.cmd` output past 1 MiB was lost** once the command had
  finished: the capture file was deleted as soon as the first 1 MiB
  was returned. A truncated answer now keeps the file, so
  `exec.output` can read the rest from that offset; it goes when the
  job's slot is reused or MCPd stops.
- **A worker slot leaked** when a connection's worker failed to open
  its own socket library or claim its socket, counting towards the
  16-connection limit until MCPd restarted.
- **A failed `qemu_loadvm` froze the guest.** QEMU stops the VM to
  load a snapshot and, when the load fails (for example, no snapshot
  of that name), leaves it stopped in "restore-vm": the guest and
  MCPd then answer nothing until QEMU is restarted. `qemu_loadvm` now
  refuses a name that `info snapshots` does not list without touching
  the VM, and `qemu_savevm` / `qemu_loadvm` resume a VM that a failure
  left stopped (`vm_resumed` in the error's data).
- **`fleet_target_status` and `fleet_snapshot` called a running guest
  stopped** when this server had not started it, and called its QMP
  port unreachable while this server held the port's one connection.
  Both now count a guest whose ports answer as running, as
  `qemu_status` already did.
- **`sandbox_run_batch` could give guests each other's exit codes**
  when the kernel debug buffer filled during the batch. Exit codes are
  now matched to guests by path.

### Added

- `sys.applications` reports `allows_blanker` per application;
  MCPd's own entry is false while the blanker hold is on.

## 2.4 — Raw file streams and 8-bit screenshots

2.4 is the first release with the 2.3 work below (raw file streams,
faster small requests, connections that cannot be held for good),
plus:

### Changed

- **The version is declared once, in `VERSION` at the repository
  root.** MCPd's Makefile passes it to the compiler (a build outside
  the Makefile stops with an error instead of carrying an old number),
  the host package takes it through hatchling's dynamic version, and
  the release script reads it. It used to be repeated in five files
  that had to be changed together.

### Added

- **The screen blanker stays away during file transfers** (MCPd).
  A transfer has no user input for its whole length, so a blanker
  could start in the middle of one; on an X5000 an animated blanker
  then took enough CPU that uploads stalled for minutes and the link
  dropped. `fs.read`, `fs.write`, `fs.write_chunk`, `fs.stream_get`
  and `fs.stream_put` set application.library's
  `APPATTR_AllowsBlanker` to FALSE (which also stops a running
  blanker) and set it back 30 s after the last transfer. The user's
  blanker settings are not changed.

### Fixed

- **A restarted daemon kept the host's old answer about streams.**
  The host asked once per process whether a target's MCPd had
  `fs.stream_get` / `fs.stream_put`; after the daemon was upgraded
  and restarted, transfers stayed on the slower chunked path until
  the MCP server was restarted too. The answer is now asked again on
  each new connection.
- **`qemu_start` failed on a guest with a second network card**
  ("Property 'virtio-net-pci.hostfwd' not found"). The port forwards
  were appended to the last `-device` instead of the user-mode
  `-netdev`. They now go on the first user-mode netdev, skip host
  ports the config already forwards, and leave other netdev types
  alone.
- **`wb.screenshot` of an 8-bit (palette) screen returned garbage.**
  graphics.library's `ReadPixelArray` does not convert a CLUT screen
  to `PIXF_R8G8B8`; it writes nothing, so the PNG held whatever the
  capture buffer last contained (often exec's `0xABADCAFE` memory
  fill). Seen on an X5000 (RX Vega 64) and a QEMU AmigaOne (SM501).
  A screen of depth 8 or less is now read as pens and expanded
  through the screen's palette; deeper screens are read as before.

## 2.3 — Raw file streams (not released on its own; ships in 2.4)

Large files move as raw bytes instead of base64 inside JSON. The
daemon gains two methods; the host tools use them by themselves and
fall back on older daemons.

### Added

- **`fs.stream_get` / `fs.stream_put`** (MCPd): a JSON-RPC response
  followed on the same connection by the file's raw bytes. 64-bit
  offsets, 1 MiB disk calls, one connection per transfer. Errors that
  can be found before the bytes flow (path, offset, open) are normal
  JSON-RPC errors; a failure while they flow drops the connection.
- **`transfer` on `fs_upload` / `fs_download`**: `"auto"` (default)
  streams when the target's MCPd has the methods (uploads of 1 MiB
  and more), `"stream"` requires them, `"chunked"` keeps the old path.
  A stream that breaks resumes on a new connection from the size
  already transferred. Results report which path was used.
- **`fs.stream_status`** (MCPd): the CRC-32 of the bytes the last
  stream on the connection moved. `fs_upload` / `fs_download` check
  every stream against their own CRC-32 when the daemon has it, send
  or fetch a stream again on a mismatch, and report `crc32_verified`
  (true when one checked stream carried the whole file; a resumed
  transfer leaves the broken stream's bytes unchecked).
  TCP's checksum does not cover the bytes before the network card when
  the card computes it, so this is the end-to-end check;
  `verify=True` (SHA-256 of the whole file) stays available.

### Measured

QEMU AmigaOne guest (virtio-net, user-mode networking), 128 MiB of
random data, same boot, SHA-256 checked both ways:

| | chunked | stream |
|---|---|---|
| upload, Roadshow | 5.93 MiB/s | 17.65 MiB/s |
| download, Roadshow | 2.30 MiB/s | 4.19 MiB/s |
| upload, rustsocket | 5.93 MiB/s | 14.90 MiB/s |
| download, rustsocket | 2.56 MiB/s | 4.45 MiB/s |

Checks and limits, QEMU AmigaOne guests (virtio-net), Roadshow 1.15
and rustsocket, each with the new daemon:

| | Roadshow | rustsocket |
|---|---|---|
| host stops reading a 256 MiB `fs.stream_get` | dropped after 126 s (before: never) | dropped after 128 s |
| host stops sending in an `fs.stream_put` | dropped after 120 s (before: never) | dropped after 121 s |
| upload and download broken once by the host | resumed, SHA-256 matches | the same |
| idle connection, 390 s | answers | answers |
| small request (`proto.version`), median | 3.2-16 ms -> 0.8-2.0 ms | 1.4-2.2 ms -> 1.4-1.5 ms |

AmigaOne X5000 (I210, igb.device), 256 MiB to RAM:, SHA-256 checked,
one fresh boot per run: Roadshow, old daemon 34.8 / 24.9 and 64.1 /
66.4 MiB/s up / down, small requests 46-48 ms; new daemon 55.2 / 54.7
and 53.6 / 56.0 MiB/s, 0.2-0.3 ms. rustsocket, new daemon: 50.0 /
51.3 MiB/s, 0.3 ms. Stalls, resume, idle and the method sweep pass on
both stacks there too.

Stream speeds on QEMU are unchanged within the run-to-run spread (Roadshow,
three alternating pairs: upload 15.3-19.9 MiB/s before, 15.0-17.6
after; download 3.6-4.4 and 3.3-4.0).

### Fixed

- **A peer that stopped reading or sending held a connection for
  good on some stacks.** The daemon relied on `SO_RCVTIMEO`, which
  Roadshow 1.15 ignores (as it ignores `SO_SNDTIMEO`): a host that
  vanished in the middle of a frame or a stream left the worker, and
  a stream's file, held until the next reboot. Connections are now
  non-blocking: each read and write is tried, waits with `WaitSelect`
  only when it would block, and the connection is dropped after 120 s
  without progress, on any stack.
  The socket options and `SO_KEEPALIVE` are still set, for stacks
  that honour them (how soon a dead idle connection goes depends on
  the stack's keepalive timing; not measured).
- **Responses waited for the host's delayed ACK.** The daemon sent a
  frame's 4-byte header and its body in two `send()` calls, so Nagle
  held the body until the header was acknowledged. Frames up to
  256 KiB now go out in one `send()`, and connections set
  `TCP_NODELAY`: Roadshow 1.15 cuts even one small `send()` into
  ~100-byte pieces and Nagle held the rest. Raw streams and frames
  over 256 KiB (`fs.read` answers) turn Nagle back on while they go:
  without it Roadshow sent a large `send()` in small segments. Small requests: 15-16 ms -> about 1 ms on a QEMU
  guest; 46-48 ms -> 0.2-0.3 ms on an AmigaOne X5000 over an I210.
- **Resuming a broken upload could fail instead of resuming.** The
  host read the file's size straight after the break, while the
  daemon could still be writing what it had buffered and still held
  the file open, so the resumed `fs.stream_put` was refused. The host
  now closes the broken stream, waits for the size to stop changing,
  and retries a refused resume.
- **Chunked uploads of incompressible data failed "frame too large".**
  24 MiB of raw bytes is exactly 32 MiB of base64, the frame limit,
  with no room for the request around it. Any chunk sent uncompressed
  hit it: `compression="none"`, and also the default `"auto"` on data
  zlib cannot shrink by 5% (archives, images, random data) of 24 MiB
  or more. Chunks are now clamped to what fits a frame.
- **Chunked downloads of 24 MiB or more failed.** The same limit the
  other way: a 24 MiB `fs.read` answers with 32 MiB of base64 plus the
  envelope, so the daemon could not send it and dropped the
  connection (`transfer="chunked"`, or any download from a daemon
  without streams). Reads are now clamped the same way.

## 2.2 — Doctor and ready-made workflows

2.2 adds a setup checker and ready-made workflows. Tools, parameters,
config files and the daemon protocol are unchanged from 2.1; MCPd is
rebuilt only to carry the new version number. Every workflow was run
on a QEMU AmigaOne guest and on a real X5000.

### Added

- **`--doctor`** checks a whole setup and prints a fix for each
  problem: which config was loaded and from where, the target
  settings, whether each target answers and runs the same MCPd
  version as the host, and whether Claude Code or Claude Desktop has
  the server registered, with the exact command to register it if
  not. A stopped QEMU guest is a warning, not a failure.
- **MCP prompts**, ready-made workflows any MCP client can offer:
  `getting_started`, `investigate_crash`, `deploy_and_run`,
  `check_fleet`, `safe_reboot`, `deploy_library`, `run_test_batch`
  and `ab_test_fix`. Each names the tools to call in order and the
  AmigaOS traps to watch for at each step: cold-boot rather than
  `Avail FLUSH` to load new code, never re-run a job that outlived its
  timeout, check the version in memory rather than the file on disk.
  The last four come from the sequences used most in day-to-day
  driver work on the X5000. `--list-prompts` prints them.
- **`.mcp.json`** in the repository root, so Claude Code started in a
  uv checkout offers the server without a `claude mcp add` step.

## 2.1 — Setup help for first-time MCP users

2.1 makes the server easier to set up for people new to MCP. Tools,
parameters, config files and the daemon protocol are unchanged from
2.0; MCPd is rebuilt only to carry the new version number.

### Changed

- Run by hand from a terminal, the stdio server now says on stderr
  that it is waiting for an MCP client, instead of sitting silent
  and looking hung. The README quick start gains a step for
  registering the server with an MCP client.
- INSTALL.md describes each way to run the server: the launch
  command for uv, pip and `python -m`, setup for Claude Code, Claude
  Desktop, VS Code and other clients, the HTTP transport, and the
  check-and-exit flags.
- The README and INSTALL.md are written for readers who have never
  used an MCP server: a "New to MCP?" section that explains client,
  server and MCPd, a numbered quick start from `git clone` to the
  first question, per-client steps that say what success looks like,
  and troubleshooting for "it just hangs" and a server that won't
  start.

## 2.0 — Tracked jobs, sandboxed commands, and the mcp 2 SDK

2.0 is a major version because the host server moved to the mcp 2.x
Python SDK; tools, parameters and config files carry over. On the
daemon, every command now runs as a tracked job that can be followed,
read and stopped after the call that started it has returned, and
MCPd's connection workers now run above ordinary programs, so a busy
program can no longer starve the daemon. A job can also run under SandboxVM, so a crashing
program is contained and its trap reported. And a command that
outlived its timeout is no longer run a second time: the host reports
it as still running and never resends a request that may already have
run. 143 tools in 15 namespaces, 8 resources, 64 daemon methods.

v1.4 was never tagged or released; its changes are included here.

### Added

- **Commands run as tracked jobs** (#25). Every `exec.cmd` gets a
  `job_id`, a recorded process id, an exact exit code and `result2`
  (IoErr). New daemon methods and tools: `exec.status`, `exec.output`
  (read a job's output by offset, while it runs or after),
  `exec.kill` (CTRL-C/D/E/F, checked against the live process list,
  and it reports when a program ignored the break) and `exec.list`,
  plus an `exec` dispatcher. 138 -> 143 tools; 60 -> 64 daemon
  methods.
- **Sandboxed jobs** (#25). `exec_cmd sandbox=true` runs a program
  under SandboxVM as an ordinary tracked job (same id, status, output,
  kill, priority), so a crash in it is contained and reported. The
  result's `sandbox` block carries the guest's output, the trap kind
  and SandboxVM's trap report from the debug ring (ip, dar, dsisr,
  registers). That report is matched to the job by its unique name,
  because `sandboxvm` exits 50 when its guest aborts rather than
  passing the guest's code on. `exec_kill force=true` is accepted
  only for sandboxed jobs and needs **SandboxVM 1.1**, which aborts a
  guest on CTRL-F (derfsss/SandboxVM#1). `sandbox_probe` reads the
  binary's `$VER` into `sandboxvm_version` and reports
  `abort_supported`. With 1.1 the `sandbox` block also has
  `end_reason` (exit / trap / aborted / timeout, from sandboxvm's exit
  codes 50 / 51 / 52), and `sandbox_time_limit_s` passes SandboxVM's
  new `-T` limit.
- **Priority for started work** (#24). Jobs run at priority -2 by
  default, can be set per call (`priority` on `exec_cmd`,
  `tests.run_suite`, `sandbox.run_batch`) or in `[defaults]
  exec_priority`, and are capped at 0, below MCPd's workers. Two
  documented limits: programs a job starts with `Run` begin at
  priority 0 whatever the job's priority, and a running job's output
  often appears only when it ends (AmigaDOS buffers it).
- **`fs.sync`** — flush a filesystem's cached writes to disk and wait
  for the handler to confirm (`ACTION_FLUSH`). AmigaOS commits writes
  on its own schedule, so a write can still be only in RAM when a
  machine stops abruptly. `qemu.stop` calls it automatically; call it
  directly before a cold reboot or cutting power. 137 → 138 tools,
  59 → 60 daemon methods.
- **Archive retention** — `[server] archive_keep_runs` (default 50),
  `serial_log_keep` (default 20 per target) and
  `serial_log_max_total_mb` (default 512 per target). Neither the run
  archive nor the serial logs were pruned before; one development
  machine had accumulated 3.2 GB. A count alone is not a bound on the
  disk — twenty logs of 150 MB is still 3 GB — so the serial logs
  also have a size budget, oldest deleted first. The newest is never
  deleted: a running guest is probably still writing to it.
- **`qemu.status` reports `owned`** — whether *this* process holds the
  QEMU handle, as distinct from whether a guest is running at all.
- **`power.*` refuses query commands on a board that looks powered
  off**, with `force=True` to override. Only `power.on` / `power.off`
  are safe to send to a cold MCU; anything else leaves it
  unresponsive until the PSU is switched off at the mains.
- **`sandbox.last_trap` reports `ring_usable`** — `found=False` with
  `ring_usable=False` means "cannot tell", not "no trap".
- **`sandbox.run_batch` reports `ring_usable` and per-entry
  `exit_code_known`** — the same distinction for per-guest exit codes,
  which are read from the same debug ring. `aggregate_exit_code` comes
  from SandboxVM itself and stays trustworthy either way.
- **`scripts/build_release_lha.py`** — assembles the MCPd release
  archive on an AmigaOS target (a QEMU guest will do), so the AmigaOS
  protection bits are already correct in the file users download.
  Protection bits belong to the file rather than the byte stream, and
  no cross-platform container preserves them: a bare ELF moved onto an
  Amiga over SMB, a USB stick, or a browser download arrives with the
  executable bit protected and refuses to run. The script stages the
  daemon, the install scripts and a README, sets the executable and
  script bits, runs `LhA`, then extracts the archive again and checks
  the flags came back before accepting it. `MCPd-1.3.lha` is attached
  to the v1.3 release.

### Changed

- **The host server is ported to the mcp 2.x SDK** (#17), which is why
  this release is 2.0. It runs on `mcp.server.mcpserver.MCPServer`
  (mcp >= 2.3, < 3; pydantic >= 2.12) and reports its version to
  clients. Two behaviours had to be kept on purpose:
  - **Tool errors still reach the model as readable text.** mcp 2
    hides the message of any exception that isn't its `ToolError`,
    so every error now derives from `ToolError`. The text also
    carries the error's data, for example
    `Object not found [data: {"path": ...}]` or a still-running
    `job_id`.
  - `[server] mcp_http_addr` is now actually used for the `sse` and
    `streamable-http` transports (1.x never passed it on).

  Checked with the mcp 2 client over stdio against the real server
  and a QEMU guest.
- **A command that outlives its timeout keeps running and says so.**
  The `exec_cmd` tool now returns `state: "running"` with its
  `job_id` instead of failing, so it is never mistaken for a command
  that did not start. On the daemon, `timeout_ms` is now enforced
  (the old synchronous path ignored it). Without the new
  `return_running` flag, a timeout is an error carrying the
  `job_id`, which keeps the "ran to completion" meaning for internal
  callers and older hosts.
- **MCPd's connection workers run at +1**, above ordinary programs
  and level with the listener, instead of -1. At -1, a program
  spinning at 100% at priority 0 starved MCPd on the X5000 for its
  whole run (a dEQP error path; the crash dump showed a worker stuck
  in the Ready queue). Jobs default to -2 and are now capped at 0.
  The ready beacon reports `worker_pri`.
- Job shells run with requesters off (`pr_WindowPtr = -1`). An
  asynchronous shell does not inherit that from the daemon, so a
  command touching a missing volume opened "Please insert volume" on
  the target's screen and blocked until someone answered it (seen on
  the X5000; CTRL-C does not clear it). It now fails at once.
- Config keys nothing read are gone: `[paths] combi_installer`,
  `spe_tests` and `adtools_gdb`, and the target keys `master_image`
  and `idle_timeout_s`. Old files that still have them load as before.
- **qemu-runner is now a package dependency, not a local checkout.**
  `host/pyproject.toml` installs it from
  `git+https://github.com/derfsss/qemu-runner` at qemu-runner v1.3.1
  (MIT; pinned by commit), and
  the QMP transport and `scripts/` import `qmp_client` /
  `serial_client` directly. `[paths] qemu_runner` and
  `$QEMU_RUNNER_DIR` are gone; an old `qemu_runner = ...` line is
  ignored. That commit also fixes a QMPClient bug: when an async event
  and a reply arrived in one read, the reply was lost.
- The setup wizard no longer asks for a qemu-runner path, and also
  looks for `amiga_qemu_tests` under `~/Projects/Testing/`.
- Documentation pass across the README and everything it links to,
  checked against the live tool surface rather than against itself.
  `z.library`, `keymap.library` and `graphics.library` are now listed
  as target requirements; `input.*`, `sandbox.*` and `wb.screenshot`
  have per-feature prerequisite entries; the README gained a quick
  start; and `CONTRIBUTING.md` now says to branch from `develop`
  rather than the protected release branch.
- Two behaviours that are easy to misread are now written down: the
  AmigaOS kernel debug buffer does not wrap (so `sys.debug_ring` can
  be blind to everything logged after boot on a machine with a
  verbose driver), and only `power.on` / `power.off` are safe to send
  to the MCU while a board is powered off.

### Fixed

- **`input.scroll` now sends AmigaOS 4's own wheel event** (#18).
  It used to send NewMouse rawkey codes (0x7A-0x7D), which the AOS4
  SDK doesn't define as wheel codes at all (`lowlevel.h` has 0x7A as
  `RAWKEY_PORT0_JOY_DOWN`). On the X5000 an ordinary Intuition window
  received nothing from them. The default is now
  `IECLASS_MOUSEWHEEL`, which the window received as
  `IDCMP_EXTENDEDMOUSE` wheel data (y +1 per click down, -1 up).
  `style: "newmouse"` keeps the old codes for programs that read
  them.
- **`input.key` knows F11 and F12** (#18): 0x4B and 0x6F, taken from
  the SDK's `RAWKEY_F11` / `RAWKEY_F12` and seen arriving as those
  rawkeys in a window on the X5000.
- **A command that outran its timeout was run a second time** (#22,
  #23). The host transport handled `OSError` before `TimeoutError`, and
  since Python 3.11 a timeout *is* an `OSError`. So a slow `exec.cmd`
  looked like a dropped connection and was sent again. The second copy
  typically failed with "unable to open redirection file" while the
  first kept running, and two timeouts in a row surfaced as an empty
  `MCPd I/O failed:`. Now:
  - A timeout is reported as a timeout and never resent.
  - After a request has gone out, only read-only methods are resent.
  - Every transport error carries `data.may_have_run`.
  - A connection the daemon has dropped, or that has been idle for
    100 s, is replaced *before* sending, so the first call after an
    idle spell still works without a resend.

  The GDB transport had the same ordering bug, and would have repeated
  a step or a memory write; it is fixed too.
- **Several daemon booleans were always `true`.** `cJSON_False` is a
  type flag (1), not a boolean, and it was passed where one was
  expected. Affected: `exec.cmd` `truncated` / `streamed`, `fs.sync`
  `flushed` (a failed flush reported success), `fs.delete` `recursive`
  and `sys.crashhook_status` `registered`.
- **`qemu.stop` could kill a guest with writes still in its cache.**
  It flushed only when this process had written to the target, so
  uploads by a script, another session or a job on the guest were
  invisible to it, and it reported `settled: nothing-written`. It now
  calls `fs.sync` first whenever the guest's MCPd answers, so the
  guest's most recent writes are on disk before it is stopped.
- **Board detection was wrong for Pegasos II and SAM440.** It guessed
  from the CPU: a G4 Pegasos II came out as `amigaone` and a 440EP
  SAM440 as `pegasos2`. `proto.capabilities` `board.detected` now comes
  from expansion.library's `GetMachineInfo(GMIT_Machine)`, with the
  OS's own name in the new `board.machine` field (for example "Pegasos
  II"). The CPU guess is kept only as a fallback, and now says
  `amigaone-or-pegasos2` when it can't tell them apart.
- `proto.capabilities` `limits.max_concurrent_clients` said 1; it is 16.
- **A call to a starved daemon could hang past its own timeout.**
  Connecting and closing had no time limit. Against an X5000 whose
  MCPd was starved by a priority-0 program spinning at 100% (a dEQP
  error path), a reconnect stalled the caller about 30 s beyond its
  10 s request timeout. Both now have limits: 10 s to connect, 2 s to
  close.
- `mcpd/Makefile` now rebuilds when a header changes. Before, editing
  `rpc.h` left a stale binary until `make clean`.
- **The daemon announced a port it might not be listening on.**
  Discovery reported `tcp_port: 4322` literally, regardless of
  `--port`, sending clients to an endpoint that could refuse the
  connection or belong to a different machine.
- **A four-byte frame header could reserve 32 MiB.** The payload was
  allocated before any of the body arrived, with no receive timeout
  and no cap on concurrent connection workers, so a wedged client held
  both indefinitely. The body's first byte is now read before the
  allocation, a 120 s silence timeout drops stalled connections, and
  workers are capped at 16.
- **The discovery responder answered any datagram**, making it a ~7x
  UDP amplifier aimed at whatever return address a sender chose. A
  probe must now be at least 64 bytes and carry the `v` field, which
  the host's own 77-byte probe always has, and replies are bounded by
  a global budget (24 burst, 8/s) with a per-source budget (4 burst,
  1/s) underneath it. A forged source address defeats per-source
  limiting by design, which is why the global ceiling is the one that
  matters; the per-source one stops a single real host spending it.
  Measured on a guest: 200 probes at once now draw 4 replies, while a
  normal `fleet.discover` and a once-a-second poll are untouched.
- **The daemon accepted connections before it could serve them.**
  `listen()` ran before discovery, `application.library`
  registration, the crash hook and the input gate were set up, so a
  client could connect and get a reply shaped by a half-built daemon.
  The socket is still bound early — a port clash should fail fast —
  but nothing is accepted until every subsystem a request could reach
  is up. The host-side warmup stays, since it is what lets a 2.0 host
  talk to the 1.2 and 1.3 daemons already deployed.
- **`qemu.stop` / `qemu.status` reported a running guest as stopped**
  when this process had not started it, so restart sequences silently
  operated on a machine they believed they had replaced.
- **`qemu.reset` sent the one command AmigaOS 4 guests do not
  survive.** It now stops and starts the guest.
- **A late cold-start warmup reply desynchronised the next request**,
  surfacing as `MCPd response id=-100 != 5` on the first call after a
  guest restart.
- **Blocking `time.sleep()` in the upload retry path** froze the whole
  event loop, including every other target, for up to 1.5 s a time.
- **Base64 payloads were archived in full**, putting a second copy of
  every uploaded file in the audit log (41 MB for a single run).
- **`[targets.<name>.input] max_events` did nothing.** It is now
  enforced, and `max_text_len` defaults to 128 — the length that
  actually fits the event budget, where 512 was only ever typed in
  part.
- **Two QEMU targets can now run at the same time, and both are
  discoverable.** Every QEMU target forwarded the UDP discovery port
  with the same host-side number, so starting a second guest failed on
  a duplicate `hostfwd` rule. The host side now follows the target's
  `endpoint` port, which is already unique, and
  `[targets.<name>.channels.mcpd] discovery_port` overrides it.
- `fleet.discover` now finds local QEMU guests. It probes the
  forwarded discovery port of each configured QEMU target as well as
  broadcasting, because a guest behind `hostfwd` never hears a
  broadcast. Responders matching a known forward are reported with the
  endpoint the host can actually reach — previously they would have
  come back announcing the port the daemon binds *inside* the guest —
  and with the name of the configured `target` they belong to.
  Daemons that answer but are not in the configuration are still
  listed, with `target: null`.

## 1.3 — Sandboxed iteration, screen capture, and input injection

### Added

- **`input.*` — keyboard and mouse injection**, via `input.device`
  `IND_WRITEEVENT` on the Amiga side. Seven methods: `input.state`
  (read-only pointer / focus / geometry), `input.type`, `input.key`,
  `input.mouse_move`, `input.click`, `input.drag`, `input.scroll`.
  Works on real hardware and QEMU alike since it goes through MCPd
  rather than QMP. Registered as seven fine-grained MCP tools plus an
  `input` namespace dispatcher.
- **Disabled by default at both layers.** The daemon gate is the real
  control: `input.*` returns `-32003` unless MCPd was started with the
  new `--enable-input` flag *or* the sentinel file
  `SYS:System/MCPd/ENABLE-INPUT` exists. The gate is read once at
  startup, so no RPC method can switch it on — enabling requires
  filesystem access to the target and a daemon restart. The sentinel
  is the primary mechanism because `MCPd-Watchdog` relaunches MCPd
  with no arguments, so a CLI-flag-only gate would be silently lost on
  the first restart. `proto.capabilities` now reports
  `input.enabled`, and the methods stay advertised when off so clients
  can distinguish "switched off" from "old daemon".
- **Host-side gate**: new `[targets.<name>.input]` config block
  (`enabled`, `max_text_len`, `max_events`, `default_delay_ms`,
  `allow_drag`), defaulting to absent. Raises `NotCapable` naming both
  gates. The `--init` wizard asks about it, defaulting to no.
- **New install scripts** `MCPd-Enable-Input` / `MCPd-Disable-Input`,
  copied but never run -- by `MCPd-Install`, by `installer.stage` +
  the `install_mcpd` sequence step, and by
  `scripts/install_mcpd_autostart.py`, so a machine provisioned any of
  the three ways has the documented persistent way to open the gate.
- `confirm: true` required on the committing operations (`type`,
  `key`, `click`, `drag`); not on `mouse_move`, `scroll`, `state`.
  `ctrl+lamiga+ramiga` additionally requires `confirm_reset: true`
  because it reboots the machine.
- Per-call caps enforced daemon-side: 256 events, 20 s wall clock, 512
  characters, 64 drag steps, `delay_ms` 0–1000. Held modifiers and
  mouse buttons are always released before returning, including on the
  abort path, so a truncated drag cannot leave a stuck mouse button.

- **Layout-correct typing.** `input.type` maps characters through the
  target's `keymap.library` (`MapANSI`), including dead-key sequences,
  so non-US keymaps receive the intended characters. Verified
  end-to-end on a German (QWERTZ) AmigaOS 4.1 FE guest: typing
  `Echo TYPED-OK >T:typed.txt` into a Shell produced exactly that
  file. `keymap="us"` forces the built-in table, which is also the
  automatic fallback; the result reports which path ran. Text is
  decoded from UTF-8 to codepoints before mapping (both mapping paths
  are one-byte ANSI), so an accented character is one keystroke rather
  than one per UTF-8 byte; codepoints above U+00FF, which no Amiga
  keymap can generate, are reported in `unmapped[]`. The 512 cap
  counts characters on both sides.
- **The input gate is visible in the kernel debug ring.** MCPd emits
  `[MCPd] input_gate state=... source=...` at startup and adds
  `input=on|off` to the `[MCPd] ready` beacon, both readable through
  `sys.debug_ring`. The startup banner alone goes to stdout, which is
  `NIL:` on the watchdog auto-start path -- invisible exactly where it
  matters most.


- **`wb.screenshot`** — capture an AmigaOS screen to a PNG on the
  target and bring it back to the host. The daemon grabs the chosen
  screen (frontmost, or by `screen_index`) with `graphics.library`
  ReadPixelArray and PNG-encodes it using the already-linked
  `z.library` (deflate + CRC32); AmigaOS 4.1 ships no PNG *writer*
  datatype, so the encoding is done directly rather than via
  `datatypes.library`. The host tool downloads the file (`fs.download`)
  and optionally inlines it as base64. Unlike `qemu.screenshot` (QMP
  `screendump`, QEMU-only), this works on real X5000 / A1222 hardware
  too, and fans out via `fleet.run_on_all`.

- **`sandbox.*` namespace** — driver- and program-iteration loop on
  top of [SandboxVM](https://github.com/derfsss/SandboxVM), an AOS4
  in-process sandbox host that survives guest crashes (DSI / ISI /
  alignment / privilege traps). Five tools plus one shared primitive:
  - `sandbox.probe` — path resolution + executability +
    Pegasos II refusal. Three typed error codes
    (`SANDBOXVM_MISSING` / `SANDBOXVM_BROKEN` /
    `SANDBOXVM_INCOMPATIBLE_TARGET`). Probe cache (60 s TTL) for
    chatty workflows; eager re-probe via the tool itself.
  - `sandbox.deploy` — wraps `fs.upload` with SHA-256 verify +
    cache invalidation + path-pinned post-deploy probe.
  - `sandbox.run_guest` — runs one guest ELF, slurps
    `T:sandboxvm-<name>.{out,err}` captures, decodes SandboxVM's
    exit-code convention into `trap_kind` (DSI / ISI / alignment /
    program / fp_unavailable) and the documented kmod-libcall
    NULL+4 fingerprint.
  - `sandbox.run_driver` — resident-driver mode (`-r`) with
    optional `-t` follow-on test guest. Loads the driver via
    `RTF_AUTOINIT` Resident + `CLT_InitFunc` so a test program in
    the same Guest can `OpenLibrary` the driver by name.
  - `sandbox.run_batch` — up to 16 guests sequentially in one
    sandboxvm invocation. Per-guest exit codes recovered from the
    kernel debug ring; aggregate exit follows SandboxVM's
    `last_nonzero` convention. Multi-target fan-out via
    `fleet.run_on_all`.
  - `sandbox.last_trap` — filter-on-top of `sys.debug_ring` for
    SandboxVM trap signatures. 3-attempt × 200 ms retry handles
    the kernel-ring write race after a crashed `run_guest`.
- **`sys.debug_ring`** — new primitive that reads the kernel debug
  ring via `c:DumpDebugBuffer`. Lifted out of `sandbox.last_trap`
  during the namespace-overlap review so the rest of the project
  (post-install forensics, hardware bring-up) can use it too.
- **`[paths] sandboxvm`** — host-side path to a built
  `bin/sandboxvm`, used by `sandbox.deploy` source resolution.
- **`[targets.<name>.sandbox]` block** — per-target SandboxVM
  overrides: AOS path, default `-m` extmem MB, default `-w`
  window MB, always-on `-x` deny-libs.
- **Bundled `AmiDock.amiga.com.xml`** as a package resource. The
  installer's `patch_amidock_prefs` step previously skipped
  silently when no XML was staged; it now uses the bundled prefs
  by default, so a fresh install ships with Filer / Ranger /
  IBrowse / DiskImageGUI in the dock subdrawers.
- **`installer.dismount_combi_device`** — new step at the end of
  the install pipeline. Ejects the install ISO from
  `diskimage.device` unit 50 (defensive, even though `unmount_iso`
  ran), deletes the installer-written `DEVS:DOSDrivers/COMBI`
  mountfile (only when it carries the installer's marker so a
  user-owned COMBI: is left alone), and issues
  `c:Dismount COMBI: FORCE` to drop the live DOS entry.

- **MCPd readiness beacon in the kernel debug ring.** MCPd now emits
  a single machine-parseable line via `IExec->DebugPrintF` once the
  listen socket is bound and accepting:

  ```
  [MCPd] ready name=MCPd version=1.3 build_date=02.08.2026 build_time=18:18:04 port=4322
  ```

  The pre-existing `Printf` banner goes to stdout, which is `NIL:` on
  the auto-start path (`S:Network-Startup` -> `Run >NIL: <NIL: Execute
  MCPd-Watchdog`), so it never landed anywhere observable. The debug
  ring survives regardless of how MCPd was launched, so anything
  reading `C:DumpDebugBuffer` (`sys.debug_ring`, a serial capture, a
  boot watcher) can detect "MCPd is up" without opening a socket.
  Because the line is emitted *after* bind+listen succeed, seeing it
  means the port is genuinely accepting rather than merely that the
  binary loaded. Two companion lines cover the other outcomes:
  `[MCPd] startup_failed version=... reason=bsdsocket|listen ...` and
  `[MCPd] shutdown version=...` (clean exit, so a reader can tell a
  clean stop from a crash). The `[MCPd] ` prefix and the `key=value`
  shape are a parsed interface — keep them stable.

  Note that `sys.debug_ring` reaches `C:DumpDebugBuffer` *through*
  MCPd, so it cannot detect a daemon that failed to start; for that,
  read a serial capture (`serial.*`, or QEMU's `-serial stdio` log
  with `debuglevel=1`), which does not depend on the daemon.

  Validated on QEMU AmigaOne across two cold boots: the beacon
  appears in both the serial log and `sys.debug_ring`, and the
  shutdown line is emitted on a clean `Break`.

- **Build time is now stamped into the binary.** New `MCPD_TIME`
  macro (`BUILD_TIME := $(shell date +%H:%M:%S)` in `mcpd/Makefile`),
  so two builds made on the same day are distinguishable. Surfaced in
  the readiness beacon, `MCPd --version`, `proto.version.build_time`
  and `proto.capabilities.build.time`. Deliberately *not* added to
  the `$VER` cookie: AmigaDOS `Version` parses `(DD.MM.YYYY)` and a
  time component would break it.

### Changed

- **MCPd's listener process now runs at priority 1** (was: whatever
  it inherited from the launching Shell, i.e. 0). The accept+spawn
  loop burns almost no CPU, so running it just above Workbench keeps
  the daemon responsive to new connections on a loaded machine. The
  per-connection worker processes are unchanged at -1, so the actual
  heavy RPC work (chunked uploads, recursive copies, `exec.cmd`
  subprocesses) still yields to the user. Confirmed on QEMU
  AmigaOne: `Status FULL` reports
  `priority 1 ... SYS:System/MCPd/MCPd` after a cold boot, with
  `exec.cmd` subprocesses still at -1.

- **MCPd version bumped to 1.3.** `mcpd/src/main.c` `MCPD_VERSION`,
  `mcpd/src/rpc.h` `MCPD_SERVER_VERSION` (`mcpd/1.3`), and
  `mcpd/Makefile` `VERSION` — the last of which had drifted and was
  still reading `1.1` while the shipped v1.2 binary reported `1.2`.

- **`installer.*` no longer requires a host-side
  `diskimage-bootstrap/` directory.** The AOS 4.1 diskimage tools
  (`MountDiskImage` / `diskimage.device` / `CDFileSystem`) ship
  with AOS 4.1 itself; `stage_diskimage_tools` is now a probe
  that fails loudly if the running system is missing any of them
  (which would mean the install host isn't a working AOS 4.1
  install). The dest drive picks up fresh copies via the normal
  `copy_base_os` pull from `<ISO>:System/`. Drops `bootstrap_dir`
  from `installer.preflight` / `installer.stage` /
  `[defaults] bootstrap_dir`; the `--init` wizard no longer
  prompts for it.
- **`sandbox.probe` doesn't gate on banner content.** Real-X5000
  testing showed sandboxvm's printf-based usage banner is
  occasionally captured as empty by MCPd's exec.cmd (clib4 /
  newlib stdio buffering not flushed before the process detaches
  from its inherited Output() handle). The probe now treats any
  structured `exec.cmd` exit as proof the binary started.

### Fixed

- **Dependency majors are now capped** (`mcp[cli]>=1.0.0,<2`,
  `pydantic>=2.0,<3`). `uv.lock` is not committed, so CI resolves
  dependencies fresh on every run; the unbounded `mcp` requirement
  picked up mcp 2.2.0, which removed the 1.x
  `from mcp.server.fastmcp import FastMCP` entry point this server is
  written against, and the type-check failed for reasons unrelated to
  anything in the repo. Lift the cap in a change that ports to the 2.x
  API and is tested against it.

### Known limitations (`input.*`)

- F11/F12 are deliberately absent from the rawkey table: their AOS4
  codes were never verified on hardware, and an unknown key name fails
  cleanly where a wrong code would silently press something else. The
  NewMouse wheel constants remain unverified (behind `#ifndef` guards
  so a missing header cannot break the build).
- `input.mouse_move` defaults to a read-position-then-relative-delta
  strategy and reports the position actually achieved, but does not
  retry to converge. `input.click`'s pre-move and `input.drag`'s
  move-to-start do not read back at all, so pointer acceleration on
  real hardware could land them off-target; only QEMU pegasos2 has
  been measured. `absolute_mode="raw"` remains available to A/B the
  true-absolute event form.
- `input.click` does not report the achieved pointer position the way
  `input.mouse_move` and `input.drag` do.

### Tool count

- 121 → 137 tools (+6 `sandbox.*`, +`sys.debug_ring`,
  +`wb.screenshot`, +8 `input.*` including its dispatcher).
  13 → 14 namespaces.

## 1.2 — Guided setup and whole-file transfers

### Added

- **`amiga-fleet-mcp --init`** — guided setup wizard. Walks
  through `[server]`, `[paths]`, `[targets.*]` (one or more), and
  `[defaults]`, then validates the generated TOML through the same
  Pydantic schema the server uses at startup before writing it to
  the platform default location (or wherever `--config` points).
  Supports `--force` to overwrite without prompting and
  `--non-interactive` for CI smoke tests. 10 new unit tests cover
  the TOML emitter (round-trips through `tomllib`, handles
  backslashes / quotes / quoted keys) plus four scripted-prompt
  flows (QEMU target, remote + FTDI MCU cable, abort-on-overwrite,
  zero-targets).
- **`[paths]` documentation** — new "Helper paths" subsection in
  USAGE.md explains which tool surface needs each `[paths]` entry
  (`qemu_runner` → `qemu.*` + QMP, `amiga_qemu_tests` → `tests.*`,
  `qemu_binary` → `qemu.start`). Error messages from those tool
  surfaces now point at this section and at `--init`.
- **AGENTS_SETUP.md** — deterministic setup spec for AI agents.
  Decision tree, detection commands, minimal config templates per
  scenario, validation steps, and what each common error means.
- **INSTALL.md venv command** — split `python` into `python3` /
  `py -3` to match modern Linux/macOS defaults and the Windows
  launcher convention.
- **`host/config.example.toml`** — `[paths]` entries are now
  commented-out by default with per-key "required by tool surface
  X" notes (the un-commented `<placeholder>` form previously made
  them look mandatory).

- **`fs.upload` and `fs.download`** — whole-file transfer
  wrappers that hide the chunking + base64 + zlib mechanics.
  Point at a single file in either direction; works for any
  size and any byte content (binary-clean):
  - **`fs.upload(target, local_path, remote_path, ...)`**:
    auto-chunks files larger than fit in one JSON-RPC frame,
    auto-base64-encodes each chunk, auto-zlib-compresses
    when `compression="auto"` (default) and the result is at
    least 5% smaller. Skips pre-compressed .lha / .zip / .iso
    payloads automatically. No separate reassembly step —
    chunks land at their byte offsets in the destination file
    via `fs.write_chunk`.
  - **`fs.download(target, remote_path, local_path, ...)`**:
    auto-pages via repeated `fs.read(offset, length)` calls,
    auto-base64-decodes on receipt.
  - Both support `resume=True` (continues from the existing
    on-target / on-disk size) and `verify=True` (SHA-256
    both sides via `fs.hash` + local hashlib walk; raises on
    mismatch).
  - Available as fine-grained tools `fs_upload` / `fs_download`
    and via the `fs` namespace dispatcher
    (`fs(method="upload" / "download", params={...})`).
- 15 new unit tests under `tests/unit/test_fs_transfer.py`
  covering single-chunk + multi-chunk + auto-zlib + resume +
  verify paths, plus a binary-clean round-trip with all 256
  byte values to prove the auto-base64 path doesn't corrupt
  binary content.

### Tool count

- 118 → 121 tools (+`fs.upload`, +`fs.download`, +1 from the
  fine-grained registration shape).

## 1.1 — Out-of-band power control

### Added

- **`power.*` namespace** — host-side driver for the Amiga's
  internal MCU debug shell (X5000 P18 / A1222 P15) over an FTDI
  USB-TTL cable wired to the host. Bypasses MCPd entirely, so the
  tools work regardless of AOS / MCPd state. Eight tools:
  `power.help`, `power.identify`, `power.identify_dates`,
  `power.sensors`, `power.toggle_stream`, `power.on`, `power.off`,
  `power.shell`. The four destructive ones (`on` / `off` /
  `toggle_stream` / `shell`) require `confirm: true` — same
  accidental-fire guard as `sys.cold_reboot`.
- **`power.on` is the only software path to boot a fully-off
  X5000.** Empirically a full off-then-boot cycle (`power.off` →
  `power.on` → MCPd reachable) takes ~80 s on real X5000.
  Recovery channel for wedged-network situations where
  `sys.cold_reboot` can't reach the daemon any more.
- New `[targets.<name>.channels.mcu]` configuration block
  surfaces the FTDI USB-TTL cable to the new namespace
  (`port`, `baud = 38400`). The schema field already existed; v1.1
  adds the first consumer.

### Tool count

- 109 → 118 tools (+8 fine-grained `power.*` + 1 namespace
  dispatcher).

### Internal

- New host-side `transports/p18.py` async pyserial driver.
- `tools/power.py` with channel-resolution + confirm-gate
  helpers; integrates with the existing `serial.*` capture
  registry (returns `NotCapable` if the same port is being
  captured, since the two surfaces share the underlying file
  handle).
- 18 new unit tests under `tests/unit/test_power.py` exercising
  every confirm path + every channel-resolution edge case with a
  mock-patched transport.

## 1.0 — Initial public release

First public release of MCP-AmigaOS4.

### Highlights

- **Two-piece architecture**: `amiga-fleet-mcp` (Python MCP server,
  host-side) + `MCPd` (C daemon, runs on each AmigaOS 4 target).
  JSON-RPC 2.0 over framed TCP on port 4322.
- **More than 100 typed MCP tools** across `fs.*`, `exec.cmd`,
  `sys.*`, `wb.*`, `debug.*`, `qemu.*`, `fleet.*`, `tests.*`,
  `events.*`, `app.notify`, `notify.*`, `installer.*`, and
  `serial.*`.
- **Multi-target fleets**: `fleet.run_on_all`, `fleet.barrier`,
  `fleet.quorum_run`, `fleet.relay`, all with optional tag
  filters. Works across any mix of QEMU guests and real hardware
  in one session.
- **LAN-local discovery** via UDP broadcast on port 4323
  (`fleet.discover`).
- **QEMU lifecycle + snapshots**: `qemu.start` / `stop` / `reset`
  / `screenshot` / `savevm` / `loadvm` / `list_snapshots` /
  `delete_snapshot`.
- **Live debug**: per-task IDebug snapshots + symbolicated stack
  traces on a real Amiga, plus whole-system register and memory
  access through QEMU's GDB stub on emulated targets.
- **Native AmigaOS 4.1 FE installer pipeline** (`installer.*`):
  preflight, ISO mount, recursive copy, LHA extraction,
  Kicklayout patching, staged upload, post-install verification,
  and per-machine sequences.
- **Live X5000 hardware introspection**: Cyrus MCU supervisor
  protocol over UART1 (`sys.mcu_cmd`), Freescale QorIQ CCSR reads
  (`sys.read_ccsr`), TLB1 dump (`sys.tlb_dump`), and (with care)
  arbitrary supervisor-mode physical-address reads
  (`sys.read_pa`).
- **Auto-start install** (`scripts/install_mcpd_autostart.py`):
  drops MCPd into `SYS:System/MCPd/`, registers a watchdog, and
  patches `S:Network-Startup`. Boot-to-bind ≈ 11 s on an X5000.
- **Per-tool parameter defaults** via a `[defaults]` block in
  `config.toml` (`dest_volume`, `sources_dir`, `bootstrap_dir`,
  `machine`, `iso_filename`). Set frequently-repeated values
  once and skip them in subsequent tool calls.

### Supported targets

- **QEMU**: Pegasos2 (validated end-to-end), AmigaOne, SAM460ex.
- **Real hardware**: AmigaOne X5000 (validated, Freescale P5020
  / E5500). AmigaOne A1222 / Tabor and AmigaOne X1000 / Nemo are
  recognised by board detection but not yet exercised in CI.

### Build environment

MCPd's cross-compile build is reproducible via the
`walkero/amigagccondocker:os4-gcc11` Docker image: AmigaOS 4.1 FE
SDK 54.16 with GCC 11.5. The exact SDK identifier is embedded in
each MCPd binary and surfaced via `proto.version` /
`proto.capabilities` `build.sdk`.
