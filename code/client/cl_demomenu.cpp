/*
===========================================================================
HZM coop - demo editor menu (F1 during demo playback). See cl_demomenu.h for the registration API.
This file owns the item list and (demo-cams) the panel.
===========================================================================
*/
#include "client.h"
#include "cl_demomenu.h"

#define DM_MAX_ITEMS 96

typedef struct {
    char           section[24];
    char           label[48];
    char           key[16];
    demoMenuKind_t kind;
    char           cvar[64];
    char           cmd[96];
    float          min, max, step;
    char           fmt[16];
} dmItem_t;

static dmItem_t s_dmItems[DM_MAX_ITEMS];
static int      s_dmNumItems;

void CL_DemoMenu_Add(const demoMenuItem_t *in)
{
    dmItem_t *it;
    int       i;

    if (!in || !in->label) {
        return;
    }
    // re-registering the same label (a second init, a vid_restart) replaces the line
    for (i = 0; i < s_dmNumItems; i++) {
        if (!Q_stricmp(s_dmItems[i].label, in->label)) {
            break;
        }
    }
    if (i == s_dmNumItems) {
        if (s_dmNumItems >= DM_MAX_ITEMS) {
            Com_Printf("Demo menu: full, '%s' not added\n", in->label);
            return;
        }
        s_dmNumItems++;
    }
    it = &s_dmItems[i];
    Com_Memset(it, 0, sizeof(*it));
    Q_strncpyz(it->section, in->section ? in->section : "Tools", sizeof(it->section));
    Q_strncpyz(it->label, in->label, sizeof(it->label));
    Q_strncpyz(it->key, in->key ? in->key : "", sizeof(it->key));
    it->kind = in->kind;
    Q_strncpyz(it->cvar, in->cvar ? in->cvar : "", sizeof(it->cvar));
    Q_strncpyz(it->cmd, in->cmd ? in->cmd : "", sizeof(it->cmd));
    it->min  = in->min;
    it->max  = in->max;
    it->step = in->step;
    Q_strncpyz(it->fmt, in->fmt ? in->fmt : "%g", sizeof(it->fmt));
}
