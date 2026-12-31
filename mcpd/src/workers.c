/* workers.c - see workers.h. */

#include "workers.h"
#include "jobs.h"
#include "rpc.h"

#include <string.h>

#include <proto/exec.h>
#include <proto/dos.h>
#include <dos/dos.h>
#include <dos/dostags.h>
#include <exec/ports.h>
#include <utility/hooks.h>

/* The connections, and the discovery responder. */
#define WORKER_SLOTS (MCPD_MAX_CLIENTS + 1)

/* workers_stop(): ticks between two looks, and how many looks a worker
 * that crashed, or that DOS no longer lists, still gets (3 s). */
#define STOP_POLL_TICKS 5
#define STOP_LOST_ROUNDS (3 * TICKS_PER_SECOND / STOP_POLL_TICKS)

struct worker {
    /* First, so a message pulled off the port is the worker itself. */
    struct DeathMessage dm;
    int               in_use;
    void            (*entry)(int32 arg);
    int32             arg;
    uint32            pid;
    struct Task      *task;      /* compared only, never followed */
    volatile int      crashed;
};

static struct worker  *g_workers;  /* WORKER_SLOTS, MEMF_SHARED */
static struct MsgPort *g_port;     /* PA_IGNORE: drained, never waited on */
static volatile int    g_stopping;

int workers_init(void) {
    g_workers = (struct worker *)IExec->AllocVecTags(
        sizeof(struct worker) * WORKER_SLOTS,
        AVT_Type, MEMF_SHARED, AVT_ClearWithValue, 0, TAG_END);
    g_port = (struct MsgPort *)IExec->AllocSysObjectTags(
        ASOT_PORT, ASOPORT_Action, PA_IGNORE, ASOPORT_AllocSig, FALSE,
        TAG_END);
    if (!g_workers || !g_port) {
        if (g_port) IExec->FreeSysObject(ASOT_PORT, g_port);
        if (g_workers) IExec->FreeVec(g_workers);
        g_workers = NULL;
        g_port = NULL;
        return -1;
    }
    return 0;
}

/* Free the slots of the workers that have ended. */
static void _drain(void) {
    struct Message *m;
    while ((m = IExec->GetMsg(g_port)) != NULL) {
        struct worker *w = (struct worker *)m;
        w->task = NULL;
        w->in_use = 0;
    }
}

static struct worker *_free_slot(void) {
    if (!g_workers) return NULL;
    _drain();
    for (int i = 0; i < WORKER_SLOTS; i++) {
        if (!g_workers[i].in_use) return &g_workers[i];
    }
    return NULL;
}

int workers_room(void) {
    return _free_slot() != NULL;
}

static int32 _worker_entry(STRPTR args, int32 len, struct ExecBase *sysbase) {
    (void)args; (void)len; (void)sysbase;
    /* Before anything else: wait until CreateNewProcTags() has returned
     * in the parent. A process that has ended by then can damage DOS's
     * process list. A lower priority would not hold it back, because
     * CreateNewProcTags() may itself wait. */
    IExec->Wait(SIGBREAKF_CTRL_F);

    struct Task *me = IExec->FindTask(NULL);
    struct worker *w = (struct worker *)me->tc_UserData;
    /* frame.c takes a set tc_UserData for a conn_ctx. */
    me->tc_UserData = NULL;
    w->entry(w->arg);
    return RETURN_OK;
}

int worker_start(void (*entry)(int32 arg), int32 arg,
                 const char *name, int priority) {
    struct worker *w = _free_slot();
    if (!w) return -1;
    memset(w, 0, sizeof(*w));
    w->dm.dm_Msg.mn_ReplyPort = g_port;
    w->dm.dm_Msg.mn_Length = sizeof(w->dm);
    w->entry = entry;
    w->arg = arg;

    struct Process *p = IDOS->CreateNewProcTags(
        NP_Entry,                (Tag)_worker_entry,
        NP_Name,                 (Tag)name,
        /* Comfortable headroom for the deepest method handler. */
        NP_StackSize,            65536,
        NP_Priority,             priority,
        NP_UserData,             (Tag)w,
        NP_NotifyOnDeathMessage, (Tag)&w->dm,
        NP_Output,               (Tag)ZERO,
        NP_Input,                (Tag)ZERO,
        NP_Error,                (Tag)ZERO,
        NP_CloseOutput,          FALSE,
        NP_CloseInput,           FALSE,
        NP_CloseError,           FALSE,
        TAG_DONE);
    if (!p) return -1;
    /* It waits for the signal below, so `p` is still there. */
    w->pid = p->pr_ProcessID;
    w->task = &p->pr_Task;
    w->in_use = 1;
    IExec->Signal(&p->pr_Task, SIGBREAKF_CTRL_F);
    return 0;
}

int workers_stopping(void) {
    return g_stopping;
}

void workers_note_crash(struct Task *task) {
    struct worker *w = g_workers;
    if (!w || !task) return;
    for (int i = 0; i < WORKER_SLOTS; i++) {
        if (w[i].in_use && w[i].task == task) w[i].crashed = 1;
    }
}

struct scan_ctx {
    uint32 magic;
    uint32 pid;
    int    found;
};
#define SCAN_MAGIC 0x4D435057u  /* "MCPW" */

/* ProcessScan calls this with the process list held, so the process
 * cannot end between the id check and the Signal. As in jobs.c, the
 * context is told from the Process by its magic word. */
static int32 _break_hook(struct Hook *h, APTR a, APTR b) {
    (void)h;
    struct scan_ctx *ctx = (struct scan_ctx *)a;
    struct Process *p = (struct Process *)b;
    if (!ctx || ctx->magic != SCAN_MAGIC) {
        ctx = (struct scan_ctx *)b;
        p = (struct Process *)a;
    }
    if (p && p->pr_ProcessID == ctx->pid) {
        IExec->Signal(&p->pr_Task, SIGBREAKF_CTRL_C);
        ctx->found = 1;
        return 1;  /* stop scanning */
    }
    return 0;
}

/* CTRL-C for a worker; 0 if DOS does not list it any more. */
static int _break_worker(uint32 pid) {
    struct scan_ctx ctx = { SCAN_MAGIC, pid, 0 };
    struct Hook hook;
    memset(&hook, 0, sizeof(hook));
    hook.h_Entry = (HOOKFUNC)_break_hook;
    IDOS->ProcessScan(&hook, &ctx, 0);
    return ctx.found;
}

void workers_stop(void) {
    if (!g_workers) return;
    g_stopping = 1;

    int lost = 0;
    for (int round = 0; ; round++) {
        int waiting = 0;
        lost = 0;
        /* Every round, not once: a worker may take the signal in one
         * call and go on to wait in the next. */
        jobs_break_running();
        _drain();
        for (int i = 0; i < WORKER_SLOTS; i++) {
            struct worker *w = &g_workers[i];
            if (!w->in_use) continue;
            if (w->crashed || !_break_worker(w->pid)) lost++;
            else waiting++;
        }
        if (waiting == 0 && (lost == 0 || round >= STOP_LOST_ROUNDS)) break;
        if (round && round % (10 * TICKS_PER_SECOND / STOP_POLL_TICKS) == 0) {
            IExec->DebugPrintF("[MCPd] shutdown waiting for %ld worker(s)\n",
                               (long)waiting);
        }
        IDOS->Delay(STOP_POLL_TICKS);
    }
    if (lost) {
        /* DOS writes to the slot and the port should such a worker end
         * after all, so both stay allocated. */
        IExec->DebugPrintF("[MCPd] shutdown leaves %ld crashed worker(s)\n",
                           (long)lost);
        g_workers = NULL;
        g_port = NULL;
        return;
    }
    struct worker *w = g_workers;
    g_workers = NULL;  /* the crash hook looks here */
    IExec->FreeSysObject(ASOT_PORT, g_port);
    IExec->FreeVec(w);
    g_port = NULL;
}
