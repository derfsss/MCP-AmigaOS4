/* workers.h - the processes that run MCPd's own code: one for each
 * connection, and the discovery responder.
 *
 * Each has a slot with a DeathMessage that DOS replies to at the end of
 * the process (NP_NotifyOnDeathMessage), so its slot is free again, and
 * MCPd may unload, only once it no longer runs any of our code. Only the
 * main process calls the functions here, except where noted. */
#ifndef MCPD_WORKERS_H
#define MCPD_WORKERS_H

#include <exec/types.h>
#include <exec/tasks.h>

/* Set up the slots. Call once from main(). Returns 0 on success. */
int workers_init(void);

/* Whether a slot is free for one more connection. */
int workers_room(void);

/* Run entry(arg) in a new process. It begins only after
 * CreateNewProcTags() has returned here. Returns 0 on success. */
int worker_start(void (*entry)(int32 arg), int32 arg,
                 const char *name, int priority);

/* True from the moment workers_stop() is called. Workers look at it
 * between requests and in long waits. Any process may call this. */
int workers_stopping(void);

/* A task has crashed: remember it if it is a worker. Called by the
 * crash hook; makes no system calls. */
void workers_note_crash(struct Task *task);

/* Ask every worker to end, and break the running jobs they may wait
 * for; return once all have ended. A worker that crashed is not waited
 * for: it stays suspended for as long as nobody ends it. */
void workers_stop(void);

#endif
