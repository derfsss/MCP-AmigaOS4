/* pubscr.c - public screen names; see pubscr.h. */

#include "pubscr.h"

#include <string.h>

#include <proto/exec.h>
#include <proto/intuition.h>
#include <intuition/intuition.h>
#include <intuition/screens.h>

void pubscr_snapshot(struct IntuitionIFace *ii, pubscr_list *out)
{
    out->n = 0;
    if (!ii) return;

    /* Nothing but copying happens under the lock (intuition.doc,
     * LockPubScreenList: the LockIBase rules apply). */
    struct List *list = ii->LockPubScreenList();
    if (!list) return;
    for (struct Node *n = list->lh_Head;
         n->ln_Succ != NULL && out->n < PUBSCR_MAX; n = n->ln_Succ) {
        struct PubScreenNode *psn = (struct PubScreenNode *)n;
        pubscr_entry *e = &out->e[out->n];
        const char *nm = n->ln_Name ? n->ln_Name : "";
        size_t i = 0;
        for (; i + 1 < sizeof(e->name) && nm[i]; i++)
            e->name[i] = nm[i];
        e->name[i] = '\0';
        e->scr = psn->psn_Screen;
        out->n++;
    }
    ii->UnlockPubScreenList();
}

const char *pubscr_name(const pubscr_list *l, const struct Screen *s)
{
    if (!s) return NULL;
    for (int i = 0; i < l->n; i++)
        if (l->e[i].scr == s && l->e[i].name[0])
            return l->e[i].name;
    return NULL;
}
