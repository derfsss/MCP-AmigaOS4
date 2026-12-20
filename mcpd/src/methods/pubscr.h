/* pubscr.h - public screen names for the screen-aware methods.
 *
 * Several methods (wb.screens, wb.windows, wb.frontmost, wb.screenshot,
 * input.*) report or select a screen by its public name, which is
 * stable, where a screen's title is not (an application changes it at
 * will) and its index is only its current depth order.
 *
 * The name of a screen comes from the public screen list. intuition.doc
 * says LockPubScreenList() is "intended only for the Public Screen
 * Manager" and that no Intuition, graphics or dos call may be made
 * while it is held, so the list is copied out under the lock with
 * nothing else called, and matched against the screen chain later,
 * under LockIBase(), by comparing pointers only.
 */
#ifndef MCPD_PUBSCR_H
#define MCPD_PUBSCR_H

#include <stddef.h>

struct IntuitionIFace;
struct Screen;

#define PUBSCR_MAX  16    /* public screens copied; more are left out */
#define PUBSCR_NAME 140   /* MAXPUBSCREENNAME (139) + NUL, screens.h */

typedef struct {
    const struct Screen *scr;
    char name[PUBSCR_NAME];
} pubscr_entry;

typedef struct {
    int n;
    pubscr_entry e[PUBSCR_MAX];
} pubscr_list;

/* Copy the public screen list: each screen's pointer and name. */
void pubscr_snapshot(struct IntuitionIFace *ii, pubscr_list *out);

/* The public name of `s` in a snapshot, or NULL if it is not public.
 * The pointer is compared, never dereferenced. */
const char *pubscr_name(const pubscr_list *l, const struct Screen *s);

#endif
