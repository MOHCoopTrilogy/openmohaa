/*
===========================================================================
HZM coop - demo editor menu (F1 during demo playback): the registration API.

Every demo tool puts one line in the menu by calling CL_DemoMenu_Add() from its own init (no shared list
to edit, so branches merge cleanly). The menu shows the tool's section, label and shortcut key, and drives
it through a cvar and/or a console command:

  DMK_TOGGLE  shows on/off from `cvar` (non-zero = on). A click runs `cmd` if set, else flips the cvar 0/1.
  DMK_VALUE   shows `cvar` with `fmt`, a slider over min..max and -/+ buttons of `step`. A change runs
              "<cmd> <value>" if `cmd` is set (for ROM cvars and side effects), else sets the cvar.
  DMK_TEXT    shows `cvar` as text, clicking opens a text box; Enter runs "<cmd> \"<text>\"" or sets the cvar.
  DMK_ACTION  a button: a click runs `cmd`. `cvar` (optional) is shown as a short status after the label.

The strings are copied, so string literals and temporaries are both fine. The menu only exists while a demo
plays; the shortcut keys do the same things without it.
===========================================================================
*/
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    DMK_TOGGLE,
    DMK_VALUE,
    DMK_TEXT,
    DMK_ACTION
} demoMenuKind_t;

typedef struct {
    const char    *section; // "Camera", "Picture", "Timeline", "Render", "Overlays", "Players"
    const char    *label;   // what the line says, e.g. "Clean shot"
    const char    *key;     // the shortcut shown beside it, e.g. "H" (NULL or "" = none)
    demoMenuKind_t kind;
    const char    *cvar;    // the state the line shows (see above)
    const char    *cmd;     // the command a click or change runs (see above)
    float          min, max, step; // DMK_VALUE
    const char    *fmt;     // DMK_VALUE display format, e.g. "%.2fx" (NULL = "%g")
} demoMenuItem_t;

void CL_DemoMenu_Add(const demoMenuItem_t *item);

// the panel (cl_demomenu.cpp; the editor's key / mouse / draw hooks call these)
qboolean CL_DemoMenu_IsOpen(void);
void     CL_DemoMenu_Toggle(void);
void     CL_DemoMenu_Close(void);
void     CL_DemoMenu_Mouse(int dx, int dy);
qboolean CL_DemoMenu_Key(int key, qboolean down);
qboolean CL_DemoMenu_Char(int ch);
void     CL_DemoMenu_Draw(void);
void     CL_DemoMenu_Test_f(void); // harness: demo_menutest

#ifdef __cplusplus
}
#endif
