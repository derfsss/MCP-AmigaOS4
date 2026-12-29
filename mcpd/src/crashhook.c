/* crashhook.c - live system-fault capture via IExec->AddDebugHook.
 *
 * Background:
 *   The events.wait long-poll watches ExecBase->LastAlert for change,
 *   but a crash whose alert code matches an already-recorded prior
 *   alert is missed (only the address payload changes). Doomdark's
 *   Revenge ran into exactly that on the X5000: ACPU_AddressErr
 *   (0x80000003) was already in LastAlert from a previous test, so
 *   the poller saw "no change" when the game crashed with the same
 *   code at a new address.
 *
 *   IDebug->AddDebugHook(task, &hook), registered on the daemon's
 *   main task (crashhook_init; tasks it creates inherit the hook),
 *   is invoked on a task fault BEFORE the GrimReaper handler runs.
 *   Passing NULL for "every task" is accepted but registers nothing
 *   on AOS 4.1 FE. The hook fires in a forbid-style
 *   context so we do the absolute minimum: snapshot a few register
 *   fields from the ExceptionContext that arrived in the hook
 *   message, bump a sequence number, return. Every connection worker
 *   calls crashhook_drain() on each 200 ms WaitSelect timeout and
 *   before each response; a connection subscribed to debug.exception
 *   (events.subscribe) gets each new crash once, as a debug.exception
 *   JSON-RPC notification, and every other connection skips it. A
 *   connection starts at the crash count it found, so it is never
 *   sent crashes from before it connected. events.wait with the
 *   debug.exception topic also returns when the count moves.
 *
 * Hook message layout (per exec.doc/AddDebugHook):
 *   [ uint32 type ; APTR content ]
 *   For DBHMT_EXCEPTION the content is a struct ExceptionContext *
 *   covering the trapping task's saved registers. We only handle
 *   that type; everything else returns 0 (continue normal handling).
 *
 * Limits:
 *   - One crash record. Two crashes within one 200 ms poll are both
 *     counted, but only the second one's registers are sent.
 *   - The hook returns 0 unconditionally, so normal exception
 *     handling (GrimReaper) still runs after us.
 */

#include "rpc.h"
#include "conn_ctx.h"
#include "workers.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <proto/exec.h>
#include <proto/dos.h>
#include <exec/exec.h>
#include <exec/tasks.h>
#include <exec/interrupts.h>
#include <exec/exectags.h>
#include <utility/hooks.h>


extern int frame_write(int sock, const char *buf, size_t len);


/* ---- captured state, written by hook, read by drain --------- */

struct _crash_record {
    volatile uint32_t seq;         /* bumped twice per crash: odd while
                                      the hook writes, even when done */
    volatile int   fire_count;     /* total times hook has been entered */
    volatile int   exception_count;/* times hook saw DBHMT_EXCEPTION */
    int            registered;     /* 1 if AddDebugHook returned TRUE */
    char           task_name[64];
    uint32_t       traptype;
    uint32_t       pc;             /* effective PC at fault */
    uint32_t       sp;             /* GPR1 at fault */
    uint32_t       lr;             /* link register */
    uint32_t       msr;
    uint32_t       cr;
    uint32_t       dar;            /* data-access fault address */
    uint32_t       dsisr;
    uint32_t       gpr[8];         /* first eight GPRs (0..7) */
};

static struct _crash_record _crash;
/* The hook, and code for it that does nothing. Neither is ever freed:
 * see crashhook_shutdown(). */
struct _lasting_hook {
    struct Hook hook;
    uint32      nothing[2];
};
static struct _lasting_hook *_hook = NULL;
static int8_t               _signal_bit = -1;
static struct Task         *_main_task  = NULL;


/* ---- hook entry ---------------------------------------------
 *
 * AOS4's CallHookPkt convention: (struct Hook *h, APTR object,
 * APTR message). For an IExec debug hook, `object` is the trapping
 * task and `message` is `[uint32 type; APTR content]`. For
 * DBHMT_EXCEPTION, content is a struct ExceptionContext *.
 *
 * Forbid-style context. No malloc, no Wait, no library calls
 * except the tightly-scoped IExec->Signal at the end.
 */
static uint32 _crash_hook_entry(struct Hook *h, APTR object, APTR message) {
    (void)h;

    _crash.fire_count++;
    if (!message) return 0;
    uint32_t *m = (uint32_t *)message;
    uint32_t mtype = m[0];
    if (mtype != DBHMT_EXCEPTION) return 0;
    _crash.exception_count++;

    /* m[1] is APTR content (the ExceptionContext). On PPC32 ABI
     * pointers are 4 bytes naturally aligned. */
    struct ExceptionContext *ctx = (struct ExceptionContext *)m[1];
    if (!ctx) return 0;

    _crash.seq++;                  /* odd: being written */
    struct Task *task = (struct Task *)object;
    workers_note_crash(task);
    const char *src = (task && task->tc_Node.ln_Name) ?
                      task->tc_Node.ln_Name : "<unnamed>";
    size_t i = 0;
    while (i < sizeof(_crash.task_name) - 1 && src[i]) {
        _crash.task_name[i] = src[i];
        i++;
    }
    _crash.task_name[i] = '\0';

    _crash.traptype = (uint32_t)ctx->Traptype;
    _crash.pc       = (uint32_t)ctx->ip;
    _crash.sp       = (uint32_t)ctx->gpr[1];
    _crash.lr       = (uint32_t)ctx->lr;
    _crash.msr      = (uint32_t)ctx->msr;
    _crash.cr       = (uint32_t)ctx->cr;
    _crash.dar      = (uint32_t)ctx->dar;
    _crash.dsisr    = (uint32_t)ctx->dsisr;
    for (int g = 0; g < 8; g++) {
        _crash.gpr[g] = (uint32_t)ctx->gpr[g];
    }
    _crash.seq++;                  /* even: complete */

    if (_main_task && _signal_bit >= 0) {
        IExec->Signal(_main_task, 1u << (uint32)_signal_bit);
    }
    /* Return 0 = continue normal trap handling (GrimReaper still
     * runs after us). */
    return 0;
}


/* ---- public entry points ----------------------------------- */

int crashhook_init(void) {
    _main_task = IExec->FindTask(NULL);

    int8_t sigbit = (int8_t)IExec->AllocSignal(-1);
    if (sigbit < 0) return -1;
    _signal_bit = sigbit;

    _hook = (struct _lasting_hook *)IExec->AllocVecTags(sizeof(*_hook),
        AVT_Type, MEMF_EXECUTABLE, AVT_ClearWithValue, 0, TAG_END);
    if (!_hook) {
        IExec->FreeSignal((LONG)_signal_bit);
        _signal_bit = -1;
        return -1;
    }
    _hook->nothing[0] = 0x38600000u;  /* li  r3,0 */
    _hook->nothing[1] = 0x4E800020u;  /* blr */
    IExec->CacheClearE(_hook->nothing, sizeof(_hook->nothing),
                       CACRF_ClearI | CACRF_ClearD);
    _hook->hook.h_Entry = (uint32(*)())_crash_hook_entry;

    /* AddDebugHook(task, hook): register on the given task. Pass our
     * own task so child tasks inherit the hook at creation time per
     * the autodoc ("Tasks created by a task with a debugger hook set
     * will automatically inherit the hook"). NULL is also accepted by
     * the kernel but doesn't seem to register the hook globally on
     * AOS 4.1 FE - children don't inherit. */
    if (!IDebug->AddDebugHook(_main_task, &_hook->hook)) {
        IExec->FreeVec(_hook);
        _hook = NULL;
        IExec->FreeSignal((LONG)_signal_bit);
        _signal_bit = -1;
        return -1;
    }
    _crash.registered = 1;
    return 0;
}

int crashhook_fire_count(void) { return _crash.fire_count; }
int crashhook_exception_count(void) { return _crash.exception_count; }
int crashhook_registered(void) { return _crash.registered; }


/* Before MCPd unloads. The hook is called whenever a task that has it
 * opens or closes a library, or ends, not only when it crashes. The
 * shell process that ran MCPd has it, and so has every program that was
 * started through MCPd, and these may run on for long. Exec has no call
 * that lists them, so the hook they have stays in memory and from now on
 * runs code, beside it, that does nothing. */
void crashhook_shutdown(void) {
    if (_hook) {
        IDebug->AddDebugHook(_main_task, NULL);
        _hook->hook.h_Entry = (uint32(*)())(void *)_hook->nothing;
        _hook = NULL;
        /* A task may have been interrupted inside the old code. */
        IDOS->Delay(TICKS_PER_SECOND / 10);
        _crash.registered = 0;
    }
    if (_signal_bit >= 0) {
        IExec->FreeSignal((LONG)_signal_bit);
        _signal_bit = -1;
    }
}


uint32_t crashhook_signal_mask(void) {
    if (_signal_bit < 0) return 0;
    return 1u << (uint32_t)_signal_bit;
}


/* Public extern - sys.c provides this. */
extern void _add_decoded_alert(cJSON *parent, uint32_t code);


/* The crash count, as an even sequence number (0: none yet). */
uint32_t crashhook_seq(void) {
    return _crash.seq & ~1u;
}

/* Copy the last crash into `data` (task, registers, synthetic alert
 * code, decoded). Retries if a crash lands while it copies. Returns
 * its sequence number, 0 if there has been none. */
uint32_t crashhook_fill(cJSON *data) {
    struct _crash_record c;
    uint32_t s1, s2;
    int tries = 0;
    do {
        s1 = _crash.seq;
        memcpy(&c, (const void *)&_crash, sizeof(c));
        s2 = _crash.seq;
    } while ((s1 != s2 || (s1 & 1u)) && ++tries < 1000);
    if (s1 == 0) return 0;
    c.task_name[sizeof(c.task_name) - 1] = '\0';
    cJSON_AddStringToObject(data, "source", "crash_hook");
    cJSON_AddStringToObject(data, "task", c.task_name);
    cJSON_AddNumberToObject(data, "traptype", (double)c.traptype);
    cJSON_AddNumberToObject(data, "pc",       (double)c.pc);
    cJSON_AddNumberToObject(data, "sp",       (double)c.sp);
    cJSON_AddNumberToObject(data, "lr",       (double)c.lr);
    cJSON_AddNumberToObject(data, "msr",      (double)c.msr);
    cJSON_AddNumberToObject(data, "cr",       (double)c.cr);
    cJSON_AddNumberToObject(data, "dar",      (double)c.dar);
    cJSON_AddNumberToObject(data, "dsisr",    (double)c.dsisr);
    cJSON *gpr = cJSON_AddArrayToObject(data, "gpr");
    for (int g = 0; g < 8; g++) {
        cJSON_AddItemToArray(gpr, cJSON_CreateNumber((double)c.gpr[g]));
    }
    /* Synthetic alert code for downstream decoders. PowerPC traps
     * map roughly to the AOS 0x80000000 + traptype convention. */
    uint32_t synthetic = 0x80000000u | (c.traptype & 0xFFFFu);
    cJSON_AddNumberToObject(data, "alert_code", (double)synthetic);
    _add_decoded_alert(data, synthetic);
    return s1;
}

extern int events_wants_debug_exception(void);

int crashhook_drain(int sock) {
    struct conn_ctx *ctx = mcpd_conn_ctx();
    if (!ctx) return 0;
    uint32_t cur = crashhook_seq();
    if (cur == ctx->crash_seen) return 0;
    ctx->crash_seen = cur;
    if (!events_wants_debug_exception()) return 0;

    cJSON *env = cJSON_CreateObject();
    if (!env) return 0;
    cJSON_AddStringToObject(env, "jsonrpc", "2.0");
    cJSON_AddStringToObject(env, "method", "events.notify");
    cJSON *params = cJSON_AddObjectToObject(env, "params");
    cJSON_AddStringToObject(params, "topic", "debug.exception");
    cJSON *data = cJSON_AddObjectToObject(params, "data");
    (void)crashhook_fill(data);

    char *json = cJSON_PrintUnformatted(env);
    cJSON_Delete(env);
    if (!json) return 0;
    frame_write(sock, json, strlen(json));
    free(json);
    return 1;
}

