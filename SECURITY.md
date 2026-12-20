# Security policy

MCP-AmigaOS4 is a developer / lab tool. Both pieces — the host MCP
server and the AmigaOS-side daemon `MCPd` — expose a broad
capability surface (filesystem read / write, AmigaDOS shell
execution, kernel-state introspection, supervisor-mode physical-
memory reads on real hardware). The project ships with **no
built-in authentication, encryption, or access control on the
daemon's TCP listener**, and is designed to be operated on a
trusted, network-isolated link between the host running the MCP
server and the Amiga running `MCPd`.

## Operator responsibility

Responsibility for deploying this software safely rests with the
operator. In particular:

- **Network exposure**: `MCPd` listens on TCP port 4322 (and a UDP
  discovery responder on 4323) without authentication. **Do not
  expose those ports to an untrusted network.** Run targets on a
  private LAN, behind a host-only QEMU SLIRP NAT, or over an
  explicit point-to-point link to the host workstation. Anyone who
  can reach the listener can read and write any file accessible to
  the AmigaOS process and run arbitrary AmigaDOS commands. 2.0 adds
  no new port or listener: the `exec.*` job methods (`exec.status`,
  `exec.output`, `exec.kill`, `exec.list`) are new methods on the
  same unauthenticated TCP listener, so anyone who can reach it can
  also read the output of, or send break signals to, any job another
  client started. The raw file streams added in 2.3
  (`fs.stream_get`, `fs.stream_put`, `fs.stream_status`) are
  likewise methods on the same listener, with the same reach as
  `fs.read` / `fs.write`. The listener itself was hardened: it
  accepts nothing until every subsystem is up, a frame header no
  longer reserves memory before its body arrives, sockets are
  non-blocking and a connection that makes no progress for 120 s in
  the middle of a request or a reply is dropped (an idle connection
  between requests is kept), and connection workers are capped at 16. The
  discovery responder ignores probes under 64 bytes or without the
  `v` field and rate-limits its replies (globally and per source), so
  it can no longer serve as a UDP amplifier.
- **Deployment context**: the daemon, by design, lets a remote
  client read `SYS:` (and any other mounted volume), overwrite
  files, run `exec.cmd` against the AmigaDOS shell, modify task
  state via `debug.write_register` / `debug.write_memory`, and
  trigger a reboot or a soft power-off (`sys.cold_reboot`,
  `sys.mcu_cmd cmd="s"`). Treat a target running `MCPd` as fully owned by
  whoever holds the network path to it.
- **Out-of-band power control**: when the operator has wired the
  FTDI USB-TTL cable to the target's internal MCU header (X5000
  P18 / A1222 P15) and configured `[targets.<name>.channels.mcu]`,
  the host-side `power.*` tools (`power.on`, `power.off`,
  `power.toggle_stream`, `power.shell`) can boot, hard-reset, and
  shut down the box from MCP. This bypasses the daemon entirely
  and works regardless of AOS state. Treat the host workstation
  running `amiga-fleet-mcp` with cable attached as having physical
  power-button access to the target. One operational caveat: while a
  board is powered **off**, only `power.on` and `power.off` are safe
  to send. The other MCU shell commands (`power.identify`,
  `power.sensors`, `power.help`, `power.toggle_stream`,
  `power.shell`) can leave a cold MCU unresponsive to everything,
  recoverable only by cutting mains power to the PSU for about a
  minute. Boot the board first, then query it.
- **Keyboard / mouse injection is off by default**: the `input.*`
  methods (`input.type`, `input.key`, `input.click`, `input.drag`,
  `input.button`, `input.mouse_move`, `input.scroll`, `input.state`)
  let a remote client type and click on the target as the logged-in
  user, in whatever window happens to be focused. They are **disabled
  at the daemon** and return `-32003` until the operator either starts
  `MCPd` with `--enable-input` or creates the sentinel file
  `SYS:System/MCPd/ENABLE-INPUT` (see `MCPd-Enable-Input`) and
  restarts the daemon. The gate is read once at startup, so **no RPC
  method can switch it on** — enabling it needs filesystem access to
  the target. The host-side `[targets.<name>.input] enabled` flag is
  a wrong-target guard for the operator's convenience, **not** an
  access control: anything that can reach TCP 4322 bypasses the host
  entirely. Once the daemon gate is open, treat the machine as one
  whose keyboard and mouse are on the network. Do not enable it on a
  target reachable from an untrusted network.
- **Confirm-gated destructive operations**: `sys.cold_reboot`,
  `sys.mcu_cmd cmd="s"`, the mutating `installer.*` tools, the
  destructive `power.*` tools (`power.on` / `power.off` /
  `power.toggle_stream` / `power.shell`), and the committing
  `input.*` tools (`input.type` / `input.key` / `input.click` /
  `input.drag` / `input.button`), and `qemu.rollback` /
  `qemu.restore_point_remove` all require an explicit `confirm: true`
  parameter.
  The daemon's `debug.write_memory` and `debug.write_register` also
  refuse a request without `confirm: true`, but the host's
  `debug_write_*` tools have no `confirm` parameter and always send
  it, so for an MCP client those two are not guarded. This is a
  guardrail against accidental fire, **not** an authentication
  mechanism. A connected client can always pass `confirm: true`.
- **Stopping jobs**: `exec.kill` only sends AmigaDOS break signals
  (CTRL-C / D / E / F) to a job's own process, after checking that the
  process is still alive; a program that ignores them keeps running.
  It cannot remove an arbitrary task. `force: true` is accepted only
  for jobs started under SandboxVM (`exec_cmd sandbox=true`), where it
  asks SandboxVM 1.1+ to abort its guest. Jobs run below MCPd's own
  priority (default -2, capped at 0) so a runaway job cannot starve
  the daemon, which keeps the machine reachable for recovery. Job
  shells run with requesters suppressed, so a command cannot leave a
  modal "Please insert volume" requester blocking the target.
- **Sandboxing is crash containment, not isolation**: SandboxVM
  catches the trap that follows a bad access, at the API boundary; it
  is not an MMU boundary, and a wild store from a sandboxed program
  can still corrupt system memory. Do not use it for untrusted code.
- **Per-connection fault isolation is not a security boundary**:
  `MCPd` spawns a fresh AmigaOS Process per accepted connection so
  one buggy client can't take down the daemon's main listener.
  This is an availability property; it does not isolate clients
  from each other's filesystem effects.
- **Sensitive material**: do not rely on the project for secrets
  hygiene. Anything readable on the target Amiga is reachable via
  `fs.read`. Do not store credentials, keys, or other sensitive
  material on a volume `MCPd` can see. This extends to the host-side
  run archive: every tool call is recorded with its parameters, so
  **any string typed through `input.type` is written to the archive
  JSONL in cleartext**. That is intended — it is an audit log, and
  silently redacting one is worse than not keeping it — but it means
  you must not type passwords through `input.type`. The
  `text_sha256` field in the result exists so a reviewer can confirm
  what was typed without re-reading the plaintext.

## Design limits worth knowing

These are documented behaviours, not vulnerabilities:

- `sys.read_pa` performs an unchecked supervisor-mode read at any
  address (taken as 32 bits wide). A bad address takes a DSI exception
  that crashes the connection-handler task. The daemon's main
  listener stays up by design.
- The `exec.cmd` argument quoting is best-effort. Pass user-
  supplied strings through your own shell quoting before handing
  them to the tool.
- The MCPd framing layer caps individual frames at 32 MiB. Larger
  payloads go as raw byte streams (`fs.stream_put` /
  `fs.stream_get`, MCPd 2.3+) or through `fs.write_chunk`
  (resumable, optionally zlib-compressed); `fs.upload` /
  `fs.download` pick the path for you.
- `input.type` maps characters through the target's own
  `keymap.library`, so it is layout-correct. If `keymap.library`
  cannot be opened it silently falls back to a built-in US table;
  the result's `keymap` field reports which path ran, and callers
  who care should check it.
- MCPd announces the gate at startup in the kernel debug ring
  (`[MCPd] input_gate state=... source=...`, plus `input=on|off` on
  the readiness beacon), because its stdout banner goes to `NIL:` on
  the watchdog auto-start path. **Do not treat the ring as the
  authoritative reading**: AmigaOS's debug buffer does not wrap, so on
  a machine whose buffer is already full when MCPd starts -- a real
  X5000 with a verbose graphics driver fills ~80 KB during boot -- the
  daemon's lines never land there at all. `proto.capabilities`
  (`input.enabled`) is the reading that is always correct.
- `input.*` calls are capped per call (256 events, 20 s wall clock,
  512 characters of text) and the daemon always releases any held
  modifier or mouse button before returning, including on the abort
  path — a truncated `input.drag` cannot leave the target with a
  stuck mouse button. The gate itself is unchanged in 2.0. The one
  deliberate exception is `input.button` with `state: "down"`, which
  leaves its button pressed until the caller sends `state: "up"`
  (`input.state` lists `buttons_down`); the host refuses it where
  `allow_drag = false`.

## Supported versions

The latest tagged release on `main` is the only supported version.
There is no managed-disclosure process and no fix SLA — this is a
solo-maintained project. If you believe you've found a behaviour
that materially differs from the documented design, please open
an issue at <https://github.com/derfsss/MCP-AmigaOS4/issues>.
