/*
HZM coop [bug-10330] demo animation tables.

A demo stores each entity's animations as NUMBERS (entityState_t frameInfo[].index): the
alias's rank in its tiki after TIKI_GetAnimOrder sorts the list and TIKI_InitTiki drops the
clips that fail to load. Any content change that adds, removes or renames an alias renumbers
every anim after it, so an old demo plays the wrong animations on a newer install.

Recording writes demos/<name>.animtab beside the demo: for every map in it, every model's
anim names in index order. Playback reads it and maps each recorded number to the anim of the
same name in the tikis loaded now. Demos without a sidecar play exactly as before.
*/
#pragma once

#include "q_shared.h"

#ifdef __cplusplus
extern "C" {
#endif

// returns the configstring at index, or "" / NULL
typedef const char *(*demoAnimTabCS_t)(int index);

// Record side. Appends the models not yet in the sidecar of demoPath ("demos/x.dm_17") for
// map `mapname`: models are CS(csModels + 1 .. csModels + maxModels - 1). Safe to call often.
void DemoAnimTab_Update(const char *demoPath, const char *mapname, demoAnimTabCS_t cs, int csModels, int maxModels);
// The sidecar of a demo copied or cut from another one (Film Room clip export).
void DemoAnimTab_Copy(const char *srcDemoPath, const char *dstDemoPath);
// Deletes the sidecar with its demo (homepath only).
void DemoAnimTab_Remove(const char *demoPath);
// "demos/x.dm_17" -> "demos/x.animtab"
void DemoAnimTab_PathFor(const char *demoPath, char *out, int outSize);

// Playback side.
void     DemoAnimTab_Load(const char *demoPath); // replaces any table loaded before; no sidecar = inactive
void     DemoAnimTab_Clear(void);
qboolean DemoAnimTab_Active(void);
// Rewrites es->frameInfo[].index from the recorded numbering to the loaded one. `modelName` is the
// entity's model configstring, `mapname` the demo's current map. A model the sidecar does not know is
// left untouched.
void DemoAnimTab_Remap(entityState_t *es, const char *mapname, const char *modelName);

#ifdef __cplusplus
}
#endif
