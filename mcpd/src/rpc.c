/* rpc.c - cJSON-backed JSON-RPC 2.0 dispatch.
 *
 * Each method module in methods/ exports its handler functions
 * (prototypes in methods/methods.h); the mcpd_methods table at the
 * bottom of this file maps method names to them, and its description
 * strings are what proto.capabilities returns.
 */

#include "rpc.h"

#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "methods/methods.h"

/* ---- error helpers ------------------------------------------------ */

cJSON *rpc_make_error(int code, const char *message, cJSON *data) {
    cJSON *e = cJSON_CreateObject();
    if (!e) {
        if (data) cJSON_Delete(data);
        return NULL;
    }
    cJSON_AddNumberToObject(e, "code", (double)code);
    cJSON_AddStringToObject(e, "message", message ? message : "");
    if (data) cJSON_AddItemToObject(e, "data", data);
    return e;
}

/* ---- dispatch ----------------------------------------------------- */

static const method_entry *find_method(const char *name) {
    for (const method_entry *m = mcpd_methods; m->name != NULL; m++) {
        if (strcmp(m->name, name) == 0) return m;
    }
    return NULL;
}

/* The methods that move file contents over the link. */
static int is_transfer_method(const char *name) {
    static const char *const xfer[] = {
        "fs.read", "fs.write", "fs.write_chunk", "fs.stream_get", "fs.stream_put", NULL
    };
    for (int i = 0; xfer[i]; i++) {
        if (strcmp(name, xfer[i]) == 0) return 1;
    }
    return 0;
}

int rpc_dispatch(const char *req, size_t req_len,
                 char **out, size_t *out_len) {
    cJSON *root = cJSON_ParseWithLength(req, req_len);
    cJSON *id = NULL;
    cJSON *result = NULL;
    cJSON *err = NULL;

    if (!root || !cJSON_IsObject(root)) {
        err = rpc_make_error(-32700, "Parse error", NULL);
    } else {
        cJSON *id_node = cJSON_GetObjectItemCaseSensitive(root, "id");
        if (id_node) id = cJSON_Duplicate(id_node, 1);

        cJSON *method = cJSON_GetObjectItemCaseSensitive(root, "method");
        if (!cJSON_IsString(method) || method->valuestring == NULL) {
            err = rpc_make_error(-32600, "Invalid Request", NULL);
        } else {
            const method_entry *m = find_method(method->valuestring);
            if (!m) {
                cJSON *data = cJSON_CreateObject();
                if (data) cJSON_AddStringToObject(data, "method", method->valuestring);
                err = rpc_make_error(-32601, "Method not found", data);
            } else {
                cJSON *params = cJSON_GetObjectItemCaseSensitive(root, "params");
                /* A file transfer keeps the screen blanker away for its
                 * length (applib.c has the why). A raw stream's bytes
                 * move after this returns; stream.c holds for those. */
                int xfer = is_transfer_method(m->name);
                if (xfer) applib_blanker_hold();
                int rc = m->handler(params, &result, &err);
                if (xfer) applib_blanker_release();
                (void)rc;
            }
        }
    }

    /* Build response envelope. cJSON_CreateObject can return NULL on
     * OOM; bail with a non-zero return so the caller drops the
     * connection rather than producing a malformed response. */
    cJSON *envelope = cJSON_CreateObject();
    if (!envelope) {
        if (id) cJSON_Delete(id);
        if (result) cJSON_Delete(result);
        if (err) cJSON_Delete(err);
        cJSON_Delete(root);
        return -1;
    }
    cJSON_AddStringToObject(envelope, "jsonrpc", "2.0");
    if (id) cJSON_AddItemToObject(envelope, "id", id);
    else    cJSON_AddNullToObject(envelope, "id");
    if (err) {
        cJSON_AddItemToObject(envelope, "error", err);
        if (result) cJSON_Delete(result);
    } else if (result) {
        cJSON_AddItemToObject(envelope, "result", result);
    } else {
        /* Should not happen - handler returned neither. Synthesise. */
        cJSON_AddItemToObject(envelope, "error",
            rpc_make_error(-32603, "Internal error: handler returned neither result nor error", NULL));
    }

    char *printed = cJSON_PrintUnformatted(envelope);
    cJSON_Delete(envelope);
    cJSON_Delete(root);

    if (!printed) return -1;
    *out = printed;
    *out_len = strlen(printed);
    return 0;
}

/* ---- method registry ---------------------------------------------
 *
 * Method handler prototypes live in methods/methods.h (already
 * included at the top of this file). Adding a new method requires
 * adding its prototype there too - the compiler will refuse to link
 * a typo rather than discovering it at runtime.
 */

const method_entry mcpd_methods[] = {
    { "proto.capabilities", proto_capabilities, "Server capability advertisement" },
    { "proto.version",      proto_version,      "Server / protocol version" },
    { "sys.version",        sys_version,        "AmigaOS Kickstart / Workbench version" },
    { "sys.tasks",          sys_tasks,          "List ready + waiting tasks" },
    { "sys.libraries",      sys_libraries,      "List opened libraries with version + open count" },
    { "sys.devices",        sys_devices,        "List opened devices" },
    { "sys.modules",        sys_modules,        "Loaded libraries/devices/resources with load base + size (for crash address mapping)" },
    { "sys.crashhook_status", sys_crashhook_status, "IDebug crash-hook diagnostics: registered, fire_count, exception_count" },
    { "sys.ports",          sys_ports,          "List public message ports" },
    { "sys.lastalert",      sys_lastalert,      "ExecBase->LastAlert (most recent system alert code)" },
    { "sys.uptime",         sys_uptime,         "Monotonic uptime via timer.device ITimer->ReadEClock" },
    { "sys.memory",         sys_memory,         "Free / largest / total memory across MEMF_ANY / SHARED / VIRTUAL" },
    { "sys.volumes",        sys_volumes,        "Mounted volumes from DOS list (LDF_VOLUMES)" },
    { "sys.assigns",        sys_assigns,        "Active AmigaDOS assigns (LDF_ASSIGNS)" },
    { "sys.hardware",       sys_hardware,       "CPU + AttnFlags + resource probes for board identification" },
    { "sys.hardware.i2c",   sys_hardware_i2c,   "Enumerate I2C buses + probe devices via i2c.resource" },
    { "sys.hardware.perfcounters", sys_hardware_perfcounters,
      "Live CPU perf counters via performancemonitor.resource" },
    { "sys.executable.symbols", sys_executable_symbols,
      "Read ELF symbol table from a binary on the target via elf.library" },
    { "sys.applications",   sys_applications,   "Registered applications via application.library GetApplicationList: appID, name, url_identifier, filename, description, hidden, allows_blanker (MCPd's own is false during file transfers and for 30 s after)" },
    { "sys.alert_decode",   sys_alert_decode,   "Decode an arbitrary alert code (subsystem/general/specific)" },
    { "sys.cold_reboot",    sys_cold_reboot,    "Restart the machine (requires confirm:true; delay_ms default 500, 100..5000; the RPC response is flushed first). method: \"reboot\" = C:Reboot, hardware as at power-on, not for QEMU; \"cold\" = IExec->ColdReboot; \"auto\" (default) = reboot on X1000, X5000 and A1222, cold elsewhere. Call fs.sync first." },
    { "sys.read_ccsr",      sys_read_ccsr,      "Read 32-bit register(s) from Freescale QorIQ CCSR (CPU PA 0xFE000000+offset). Supervisor-mode read; serialised via Forbid/Permit. Used for SoC introspection (PCIe outbound windows, LAW registers, etc) for QEMU machine bring-up." },
    { "sys.tlb_dump",       sys_tlb_dump,       "Dump all 64 TLB1 entries (kernel-managed variable-size pages) via tlbre/MAS regs. Returns valid + TID + TS + TSIZE + EPN + RPN (36-bit) + WIMG + perms per entry. Used to verify VA->PA mappings (CCSR, PCI mem/IO windows) for QEMU machine bring-up. Read-only; safe at runtime." },
    { "sys.read_pa",        sys_read_pa,        "DANGEROUS: supervisor-mode read at any address, with no range check. pa is used as a 32-bit address (higher bits are dropped) and read through the kernel's current TLB mapping, so only identity-mapped regions read as physical. params: pa (REQUIRED, aligned to width), count (default 1), width (1/2/4, default 4). Returns values, values_hex, bytes_b64. *** Wrong pa -> DSI in supervisor mode -> connection-handler TASK CRASHES *** (daemon main + other connections survive by design; reconnect to recover). The 'safe' regions (verified): CCSR aperture (0xFE000000..0xFF000000) and explicit-IPROT'd kernel DMA at 0x01000000..0x02470000. TLB1 entries 62/63 nominally cover 0..2GiB but kernel traps protect chunks of it (0x00000000, 0x00001000, 0x40000000 all DSI in tests). Run sys.tlb_dump first. Cap: count*width <= 4096." },
    { "sys.mcu_cmd",        sys_mcu_cmd,        "X5000 Cyrus MCU serial supervisor protocol (TRM 8.1). params: cmd (1..16 chars, e.g. 't', 'v', 'f', 's'), unit (0..7, default 1), confirm:true (REQUIRED for cmd 's', which powers the board off). Opens serial.device unit at 38400 8N1, sends '#cmd\\n', reads '$reply\\n' with 5s timeout. The canonical sensor path on X5000." },
    { "app.notify",         app_notify,         "Post a Ringhio notification via application.library. params: title, text, priority (default 0; >8 flashes the screen, 10 stays until closed). Returns result_code, queued. Fails after 10 s if application.library does not answer" },
    { "fs.list",            fs_list,            "List a directory (returns name+type per entry, size for files). params: path, recursive (default false), max_depth (1..16, default 8)" },
    { "fs.stat",            fs_stat,            "Stat one file or directory" },
    { "fs.read",            fs_read,            "Read a file or a slice of it. params: path, offset (default 0), length (default to the end). Returns path, size (bytes read), offset, total_size, content_b64. A slice is at most 25116672 bytes (its base64 answer must fit the 32 MiB frame); a larger one is refused. Use fs.stream_get for more." },
    { "fs.write",           fs_write,           "Write a file (base64 input; optional compression='zlib' + raw_size hint)" },
    { "fs.write_chunk",     fs_write_chunk,     "Chunked / resumable write at offset. params: path, offset (REQUIRED), content_b64, compression ('none' | 'zlib'), raw_size, truncate (default true at offset 0: replace the file; false patches it in place). Returns path, offset, written, total_so_far." },
    { "fs.delete",          fs_delete,          "Delete a file or directory. recursive:true deletes a directory and everything in it (AmigaDOS Delete ALL)" },
    { "fs.makedir",         fs_makedir,         "Create a directory" },
    { "fs.rename",          fs_rename,          "Rename / move a file or directory" },
    { "fs.protect",         fs_protect,         "Set protection bits on a path" },
    { "fs.copy",            fs_copy,            "Copy a file (preserves protection + date via CLONE)" },
    { "fs.stream_get",      fs_stream_get,      "Raw bulk read: params path, offset (default 0), length (default to the end). The response {path, offset, length, total_size} is followed on the connection by exactly `length` raw bytes. A failure mid-stream drops the connection; resume from the bytes received." },
    { "fs.stream_put",      fs_stream_put,      "Raw bulk write: params path, offset (0 creates/replaces; >0 resumes and must equal the file's size), length (required). After the response {..., ready:true} the client sends exactly `length` raw bytes. A failure mid-stream drops the connection; confirm with fs.stat on the same connection, resume from its size." },
    { "fs.stream_status",   fs_stream_status,   "The last raw stream on this connection: {dir (get|put), offset, bytes, complete, crc32}. crc32 is zlib's CRC-32 of the bytes moved; compare it with your own to check the stream end to end." },
    { "fs.sync",            fs_sync,            "Flush a filesystem's cached writes to disk and wait for it (ACTION_FLUSH). params: path (default \"SYS:\"). AmigaOS buffers writes and flushes on its own schedule, so a guest killed or a machine powered off shortly after a write can lose it; call this when the write has to be durable before something abrupt happens. Returns path + flushed." },
    { "fs.hash",            fs_hash,            "Streaming SHA-256 of a file (algo=sha256 only for now)" },
    { "exec.cmd",           exec_cmd,           "Run an AmigaDOS command as a tracked job and wait up to timeout_ms for it. params: command, args[], cwd, timeout_ms (default 30000; timeout_s also accepted), priority (default -2, capped below the daemon's workers), sandboxed (the command runs a program under SandboxVM; lets exec.kill force it), return_running (on timeout return {state:running, job_id} instead of an error), stream (send new output as proc.stdout notifications while waiting). Returns output (the first 1 MiB at most; when truncated, exec.output reads the rest), output_bytes, truncated, exit_code, result2, job_id, state, streamed." },
    { "exec.status",        exec_status,        "State of a job started by exec.cmd: running/exited, exit_code, pid, priority, elapsed_ms, free memory before/after. params: job_id." },
    { "exec.output",        exec_output,        "Read a job's output, running or finished. params: job_id, offset, max_bytes (default 64 KiB). Returns output, bytes, total_bytes, eof." },
    { "exec.kill",          exec_kill,          "Send a running job a break signal and wait for it to exit. params: job_id, signal (c|d|e|f, default c), wait_ms (default 2000), force (sandboxed jobs only: sends SandboxVM its abort signal, CTRL-F). A program that ignores breaks keeps running; reported as exited=false." },
    { "exec.list",          exec_list,          "Every job record MCPd holds, newest first, plus the worker and job priority limits." },
    { "wb.screens",         wb_screens,         "List every open screen, front to back: public_name (the stable handle; null if private), frontmost, active, mouse_x/mouse_y (each screen's own pointer position), title, geometry, window count" },
    { "wb.windows",         wb_windows,         "List windows across all screens, each with its screen's title, public name and index" },
    { "wb.publicscreens",   wb_publicscreens,   "Public screens registry (LockPubScreenList)" },
    { "wb.frontmost",       wb_frontmost,       "Frontmost screen + active screen (title, public_name) + active window" },
    { "wb.screenshot",      wb_screenshot,      "Capture a screen to a PNG file on the target. params: screen (a public screen name; the screen is held open while captured) or screen_index (depth order, default 0 = frontmost), path (default T:mcpd-shot.png). Captures via graphics.library ReadPixelArray + encodes PNG via z.library; works on real hardware AND QEMU (unlike qemu.screenshot which is QMP-only). Returns path/format/width/height/depth/bytes." },
    { "input.state",        input_state,
      "DISABLED BY DEFAULT (-32003 unless MCPd was started with --enable-input or SYS:System/MCPd/ENABLE-INPUT exists). Read-only: pointer position (the frontmost screen's), frontmost/active screen (title and public name), default public screen, active window + geometry. Call this before input.click to know what you are about to click on." },
    { "input.type",         input_type,
      "DISABLED BY DEFAULT (see input.state). Type a string as rawkey events via input.device. params: text (UTF-8, <=512 characters, REQUIRED), keymap (\"system\" default | \"us\"), delay_ms (0..1000), confirm:true (REQUIRED). Layout-correct: characters map through the target's own keymap.library (MapANSI), including dead-key sequences; \"us\" forces the built-in table, which is also the fallback when keymap.library cannot be opened. The result's keymap field says which path ran. Characters the keymap cannot generate, and anything above U+00FF, are reported in unmapped[], not silently dropped." },
    { "input.key",          input_key,
      "DISABLED BY DEFAULT (see input.state). Press a key or chord. params: keys (array, e.g. [\"lamiga\",\"q\"]; all but the last must be modifiers), delay_ms, confirm:true (REQUIRED). ctrl+lamiga+ramiga REBOOTS the machine and additionally requires confirm_reset:true." },
    { "input.mouse_move",   input_mouse_move,
      "DISABLED BY DEFAULT (see input.state). Move the pointer. params: x+y (absolute) OR dx/dy (relative, +-4096), absolute_mode (\"delta\" default | \"raw\"), steps (1..64), delay_ms. No confirm -- motion commits nothing. Absolute targets are clamped to the frontmost screen; the achieved position is returned. screen (a public screen name) + to_front (bool): mouse input goes to the frontmost screen, so a named screen must be in front (refused otherwise) unless to_front brings it there; the result names the screen used." },
    { "input.click",        input_click,
      "DISABLED BY DEFAULT (see input.state). Click at the pointer, or at x+y if given. params: button (\"left\"|\"right\"|\"middle\"), count (1..8), x, y, delay_ms, qualifiers (optional array of modifiers: shift/lshift/rshift, ctrl, alt/lalt/ralt, amiga/lamiga/ramiga, capslock; pressed before the click, set in ie_Qualifier, released after), confirm:true (REQUIRED -- lands on whatever is under the pointer; call input.state first). Returns the pointer position actually achieved. screen (a public screen name) + to_front (bool): mouse input goes to the frontmost screen, so a named screen must be in front (refused otherwise) unless to_front brings it there; the result names the screen used." },
    { "input.drag",         input_drag,
      "DISABLED BY DEFAULT (see input.state). Press at from_x/from_y, move to to_x/to_y, release. params: from_x, from_y, to_x, to_y (all REQUIRED), button, steps (1..64), delay_ms, qualifiers (optional, as input.click), confirm:true (REQUIRED). The button is always released, even if the call aborts on a budget overrun. screen (a public screen name) + to_front (bool): mouse input goes to the frontmost screen, so a named screen must be in front (refused otherwise) unless to_front brings it there; the result names the screen used." },
    { "input.button",       input_button,
      "DISABLED BY DEFAULT (see input.state). Press OR release one mouse button and leave it so (hold the right button over a menu, move with input.mouse_move, release over an item). params: button (\"left\"|\"right\"|\"middle\"), state (\"down\"|\"up\", REQUIRED), x, y (optional pre-move), qualifiers (optional, as input.click), delay_ms, confirm:true (REQUIRED). A down is NOT released when the call returns: send state=\"up\" yourself; input.state lists buttons_down, and input.click/input.drag refuse a button held this way. A down on a button already held sends nothing (sent:false); an up without x/y skips the screen check, so it always releases. screen (a public screen name) + to_front (bool): mouse input goes to the frontmost screen, so a named screen must be in front (refused otherwise) unless to_front brings it there; the result names the screen used." },
    { "input.scroll",       input_scroll,
      "DISABLED BY DEFAULT (see input.state). Mouse wheel. params: clicks (1..32), direction (\"up\"|\"down\"|\"left\"|\"right\", default \"down\"), style (\"native\" default: IECLASS_MOUSEWHEEL events | \"newmouse\": legacy NewMouse rawmouse codes), delay_ms. No confirm -- scrolling commits nothing. screen (a public screen name) + to_front (bool): mouse input goes to the frontmost screen, so a named screen must be in front (refused otherwise) unless to_front brings it there; the result names the screen used." },
    { "input.screen_to_front", input_screen_to_front,
      "DISABLED BY DEFAULT (see input.state). Bring a public screen to the front so the mouse methods act on it. params: screen (public name, REQUIRED). Returns was_front and the screen now in front. No confirm -- it commits nothing in any program." },
    { "debug.task_snapshot", debug_task_snapshot,
      "Snapshot a named task: registers + backtrace via IDebug->ReadTaskContext" },
    { "debug.symbol",       debug_symbol,
      "Resolve an address to module/function/source via IDebug->ObtainDebugSymbol" },
    { "debug.stacktrace",   debug_stacktrace,
      "Symbolicated backtrace of a named task via IDebug->StackTrace" },
    { "debug.write_memory", debug_write_memory,
      "Write base64 bytes to an arbitrary memory address (requires confirm: true)" },
    { "debug.write_register", debug_write_register,
      "Modify one register in a task's saved ExceptionContext (requires confirm: true)" },
    { "events.wait",        events_wait,
      "Long-poll for events. params: topics (any of sys.lastalert, sys.task, debug.exception; default all), timeout_ms (default 5000, max 60000). Returns {events, elapsed_ms}: the first changes seen, or events:[] on timeout. debug.exception covers dead-end alerts (data.source lastalert) and crashes the IDebug hook catches (crash_hook). Independent of events.subscribe" },
    { "events.subscribe",   events_subscribe,
      "Server-push: set this connection's topics (sys.lastalert, debug.exception; sys.task is events.wait only); daemon emits events.notify JSON-RPC notifications on change; debug.exception includes every crash the IDebug hook catches after this connection opened (data.source crash_hook, with registers). Replaces any earlier list" },
    { "events.unsubscribe", events_unsubscribe,
      "Server-push: clear subscription; stop receiving notifications" },
    { "events.test_emit",   events_test_emit,
      "Synthesize a JSON-RPC notification (test path for server-push wiring)" },
    { NULL, NULL, NULL }
};
