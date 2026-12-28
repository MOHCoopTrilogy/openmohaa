/*
===========================================================================
HZM coop [objpanel, v1.10.110] THE OBJECTIVES PANEL - the O key, drawn here instead of the old ui/coop_objectives.urc.

The user approved a mockup: a left-side plate ~380 px wide at 1080p (scaled by the screen HEIGHT, u = vidHeight / 1080,
so the same shape at 4:3, 16:9 and 21:9), near-black at 82 % with an 8 % white hairline and small rounded corners, no
gradients or glow:
  1. header: the mission name as small spaced capitals (warm grey), "Objectives" under it, "N of M done" on the right,
     a 3 px amber progress bar on an 8 % white track;
  2. primary rows: completed = green check, dimmed struck-through text; CURRENT = amber left bar, a faint amber tint,
     amber target, white text and a small amber line "Current . 142 m north-east"; open = hollow circle;
  3. "Secondary": dashed circle (check when done);
  4. "Pinned challenges" with "N / 5": title left, "have / target" right (or "Done" in green), a 4 px bar under it.
Sections with nothing in them do not draw. Text is word-wrapped to the measured width (a primary is re-joined from the
server's two 55-char lines coop_oN + coop_oNb first) and the last line is ellipsized if it still does not fit; a panel
taller than the free band (0.11H .. 0.775H or the item row's top if higher, between the compass bar and the health cluster) is scaled down to fit.

DIRECTION. The current objective's direction is the COMPASS bearing (north-east ...), not one relative to the player's
facing: it reads against the compass bar's own cardinal letters, and it does not change while the player turns to read
the panel. Distance and bearing are the compass bar's (cg_drawtools.cpp CG_CoopObjBearing: exact from the objective's
location when that provably is the point the stat follows, else "~N m" from the stat).

DATA. Nothing new on the wire for the rows: the client cvars the old menu already reads (global/objectives.scr
coop_objectivesSendPlayer, coop_mod/objectives.scr coop_so*, coop_mod/challenges.scr chal_pin_push coop_cp*). One new
server cvar, coop_objMission (the mission display name, global/objectives.scr). coop_objMarks (bug-13541, the compass
bar's extra targets) adds "4 targets . nearest 142 m" to the current row.

TOGGLE. O still runs ui/coop_objectives/obj_add.cfg / obj_rem.cfg (coop_objOpen 1/0); obj_add.cfg opens the old menu
through `vstr cg_hzmObjHud`, which this file keeps at "" while the panel owns the slot and at "ui_addhud
coop_objectives" otherwise. cg_hzmObjHud is NOT a coop_ name on purpose: a server may set any coop_ cvar (TRAPS T8),
and a vstr'd one would run whatever it wrote on the player's own key press. autoexec.cfg seeds the old-menu value, so a
cgame without this file keeps the old menu. cg_hzmObjPanel 1 (default, ARCHIVE) = this panel, 0 = the old menu.
Coop sessions only (coop_isCoopSession, the compass bar's flag); in MP the old path is untouched.

FADE. ~150 ms in and out. The old menu rode ui_hudAlpha, which coop_objOpen pins at 1 while open (CG_UpdateHudFade), so
the panel's own fade is the whole rule. Hidden (fading out) while scoped, spectating, dead, in a cutscene / letterbox,
under the scoreboard, the join card or the debrief (CG_CoopObjPanelGate).

coop_objPanelProbe 1 prints one ^~^~^ OBJPANEL line a second (open, alpha, rows, current, distance, height, fit).
===========================================================================
*/

#include "cg_local.h"
#include <ctype.h>

int  CG_CoopObjPanelGate(void);                                      // cg_drawtools.cpp
int  CG_CoopObjBearing(float *outUnits, int *outExact, int *outOctant); // cg_drawtools.cpp
void CG_CoopObjDistText(char *buf, int size, float units, int exact); // cg_drawtools.cpp
int  CG_CoopObjMarksNearest(float *outUnits);                         // cg_drawtools.cpp [bug-13541]

#define OP_TEX      "ui/hzm_objpanel/"
#define OP_NOBJ     8
#define OP_NSEC     5
#define OP_NPIN     5
#define OP_MAXLINES 3
#define OP_LINE     192
#define OP_OLDHUD   "ui_addhud coop_objectives"

typedef struct {
    cvar_t *txt, *txtB, *wrap, *shown, *done, *cur;
} opObjCv_t;

typedef struct {
    cvar_t *txt, *shown, *done;
} opCv3_t;

typedef struct {
    int   kind;  // 0 primary, 1 secondary
    int   state; // 0 open, 1 current, 2 done
    int   n;
    char  line[OP_MAXLINES][OP_LINE];
    float h;
} opRow_t;

typedef struct {
    char  title[OP_LINE];
    char  count[32];
    int   done;
    float frac;
} opPin_t;

static struct {
    int           init;
    cvar_t       *on, *hud, *open, *session, *mission, *probe, *lastMap, *forceK;
    int           mapChecked;
    opObjCv_t     o[OP_NOBJ];
    opCv3_t       s[OP_NSEC], p[OP_NPIN];
    fontheader_t *font;
    qhandle_t     hCheck, hRing, hTarget, hDash, hCFill, hCLine;
    float         fade;
    int           lastProbe;
    int           lastOpen;
    char          lastHud[64];
} op;

// colours (the approved mockup)
static const float OP_AMBER[3] = {0.851f, 0.643f, 0.255f}; // #d9a441
static const float OP_GREEN[3] = {0.498f, 0.682f, 0.353f}; // #7fae5a
static const float OP_DIM[3]   = {0.553f, 0.541f, 0.502f}; // #8d8a80
static const float OP_WARM[3]  = {0.722f, 0.698f, 0.620f}; // #b8b29e
static const float OP_TEXT[3]  = {0.910f, 0.898f, 0.863f}; // open rows
static const float OP_WHITE[3] = {1.0f, 1.0f, 1.0f};

float CG_CoopItemsTopPx(float *iconPxOut); // cg_coopfeed.c: the item row's top, in pixels
static float s_k; // pixels per 1080p unit this frame (u x fit)

void CG_CoopObjPanelInit(void)
{
    int i;

    memset(&op, 0, sizeof(op));
    op.on      = cgi.Cvar_Get("cg_hzmObjPanel", "1", CVAR_ARCHIVE);
    op.hud     = cgi.Cvar_Get("cg_hzmObjHud", OP_OLDHUD, 0);
    op.open    = cgi.Cvar_Get("coop_objOpen", "0", 0);
    op.session = cgi.Cvar_Get("coop_isCoopSession", "0", 0);
    op.mission = cgi.Cvar_Get("coop_objMission", "", 0); // eager: a stuffed set of a missing cvar lands user-created (bug-2318)
    // NOT cleared here: CG_Init also runs on a vid_restart, which would blank the name for the rest of the map (the
    // server sends it once per spawn). The first frame of a NEW map clears it instead (cg_hzmObjMap, CG_DrawCoopObjPanel).
    op.lastMap = cgi.Cvar_Get("cg_hzmObjMap", "", 0);
    // QA only: draw at a forced 1080p-relative scale (1 = 1080p, 1.333 = 1440p) with no fit, so a small test window
    // shows the panel's top at the glyph size of a real display (0 = off, the normal path)
    op.forceK = cgi.Cvar_Get("cg_hzmObjPanelK", "0", 0);
    op.probe   = cgi.Cvar_Get("coop_objPanelProbe", "0", 0);
    for (i = 0; i < OP_NOBJ; i++) {
        op.o[i].txt   = cgi.Cvar_Get(va("coop_o%d", i + 1), "", 0);
        op.o[i].txtB  = cgi.Cvar_Get(va("coop_o%db", i + 1), "", 0);
        op.o[i].wrap  = cgi.Cvar_Get(va("coop_o%dw", i + 1), "0", 0);
        op.o[i].shown = cgi.Cvar_Get(va("coop_o%dd", i + 1), "0", 0);
        op.o[i].done  = cgi.Cvar_Get(va("coop_o%ds", i + 1), "0", 0);
        op.o[i].cur   = cgi.Cvar_Get(va("coop_o%dc", i + 1), "0", 0);
    }
    for (i = 0; i < OP_NSEC; i++) {
        op.s[i].txt   = cgi.Cvar_Get(va("coop_so%d", i + 1), "", 0);
        op.s[i].shown = cgi.Cvar_Get(va("coop_so%dd", i + 1), "0", 0);
        op.s[i].done  = cgi.Cvar_Get(va("coop_so%ds", i + 1), "0", 0);
    }
    for (i = 0; i < OP_NPIN; i++) {
        op.p[i].txt   = cgi.Cvar_Get(va("coop_cp%d", i + 1), "", 0);
        op.p[i].shown = cgi.Cvar_Get(va("coop_cp%dd", i + 1), "0", 0);
        op.p[i].done  = cgi.Cvar_Get(va("coop_cp%ds", i + 1), "0", 0);
    }
    op.lastOpen = -1;
    op.init     = 1;
}

static void OP_Media(void)
{
    if (op.font) {
        return;
    }
    op.font    = cgi.R_LoadFont("verdana-14");
    // WITH mips: 64 px art drawn at ~16 px
    op.hCheck  = cgi.R_RegisterShader(OP_TEX "op_check");
    op.hRing   = cgi.R_RegisterShader(OP_TEX "op_ring");
    op.hTarget = cgi.R_RegisterShader(OP_TEX "op_target");
    op.hDash   = cgi.R_RegisterShader(OP_TEX "op_dash");
    op.hCFill  = cgi.R_RegisterShader(OP_TEX "op_cfill");
    op.hCLine  = cgi.R_RegisterShader(OP_TEX "op_cline");
}

// ------------------------------------------------------------------------------------------------- primitives
static float OP_R(float v)
{
    return (float)floor(v + 0.5f);
}

static void OP_Col(const float *rgb, float a)
{
    vec4_t c;
    c[0] = rgb[0];
    c[1] = rgb[1];
    c[2] = rgb[2];
    c[3] = a;
    cgi.R_SetColor(c);
}

static void OP_Box(float x, float y, float w, float h, const float *rgb, float a)
{
    float x0 = OP_R(x), y0 = OP_R(y), x1 = OP_R(x + w), y1 = OP_R(y + h);
    if (x1 <= x0 || y1 <= y0 || a <= 0.003f) {
        return;
    }
    OP_Col(rgb, a);
    cgi.R_DrawBox(x0, y0, x1 - x0, y1 - y0);
}

static void OP_Pic(float x, float y, float w, float h, float s1, float t1, float s2, float t2, qhandle_t sh)
{
    if (!sh || w < 1.0f || h < 1.0f) {
        return;
    }
    cgi.R_DrawStretchPic(x, y, w, h, s1, t1, s2, t2, sh);
}

static void OP_Icon(qhandle_t sh, float cx, float cy, float size, const float *rgb, float a)
{
    float s = OP_R(size);
    OP_Col(rgb, a);
    OP_Pic(OP_R(cx - s * 0.5f), OP_R(cy - s * 0.5f), s, s, 0, 0, 1, 1, sh);
}

static float OP_TextW(const char *s, float px)
{
    if (!op.font || !op.font->sgl[0] || op.font->sgl[0]->height <= 0.0f || !s || !s[0]) {
        return 0.0f;
    }
    return (float)cgi.UI_FontStringWidth(op.font, s, -1) * px / op.font->sgl[0]->height;
}

// text with a glyph cell of px pixels, its TOP at y; align 0 left, 1 centre, 2 right
static void OP_Text(const char *s, float x, float y, float px, int align, const float *rgb, float a)
{
    vec2_t sc;
    float  w;

    if (!op.font || !op.font->sgl[0] || op.font->sgl[0]->height <= 0.0f || !s || !s[0] || a <= 0.003f) {
        return;
    }
    sc[0] = sc[1] = px / op.font->sgl[0]->height;
    w             = OP_TextW(s, px);
    if (align == 1) {
        x -= w * 0.5f;
    } else if (align == 2) {
        x -= w;
    }
    OP_Col(rgb, a);
    cgi.R_DrawString(op.font, s, OP_R(x) / sc[0], OP_R(y) / sc[1], -1, sc);
}

// spaced capitals (the mission label, the section labels); returns the drawn width
static float OP_Caps(const char *s, float x, float y, float px, float track, float maxw, const float *rgb, float a, qboolean draw)
{
    char  buf[OP_LINE], c[2];
    float w = 0.0f, cw, dotw;
    int   i, n;

    Q_strncpyz(buf, s, sizeof(buf));
    n = (int)strlen(buf);
    for (i = 0; i < n; i++) {
        buf[i] = (char)toupper((unsigned char)buf[i]);
    }
    c[1] = 0;
    c[0] = '.';
    dotw = OP_TextW("...", px);
    for (i = 0; i < n; i++) {
        c[0] = buf[i];
        cw   = OP_TextW(c, px);
        if (w + cw > maxw - (i < n - 1 ? dotw : 0.0f) && i < n - 1) {
            if (draw) {
                OP_Text("...", x + w, y, px, 0, rgb, a);
            }
            return w + dotw;
        }
        if (draw && buf[i] != ' ') {
            OP_Text(c, x + w, y, px, 0, rgb, a);
        }
        w += cw + track;
    }
    return w - track;
}

// cut to maxw with "..." (never mid-way through nothing: at least 1 char stays)
static void OP_Fit(const char *in, float px, float maxw, char *out, int size)
{
    int n;

    Q_strncpyz(out, in, size);
    if (OP_TextW(out, px) <= maxw) {
        return;
    }
    n = (int)strlen(out);
    while (n > 1) {
        n--;
        while (n > 1 && out[n - 1] == ' ') {
            n--;
        }
        out[n] = 0;
        Q_strncpyz(out + n, "...", size - n);
        if (OP_TextW(out, px) <= maxw) {
            return;
        }
        out[n] = 0;
    }
}

// greedy word wrap into at most OP_MAXLINES lines; the last one takes the rest, ellipsized
static int OP_Wrap(const char *in, float px, float maxw, char lines[OP_MAXLINES][OP_LINE])
{
    char        cur[OP_LINE], test[OP_LINE * 2];
    const char *p = in;
    int         n = 0;

    cur[0] = 0;
    while (*p == ' ') {
        p++;
    }
    while (*p) {
        char        word[OP_LINE];
        int         wl = 0;
        const char *q  = p;

        while (*q && *q != ' ' && wl < OP_LINE - 1) {
            word[wl++] = *q++;
        }
        word[wl] = 0;
        while (*q && *q != ' ') {
            q++; // a word longer than a line buffer: the rest is dropped (OP_Fit ellipsizes the line)
        }
        if (n == OP_MAXLINES - 1) {
            // last line: everything that is left, ellipsized
            Com_sprintf(test, sizeof(test), "%s%s%s", cur, cur[0] ? " " : "", p);
            OP_Fit(test, px, maxw, lines[n], OP_LINE);
            return n + 1;
        }
        Com_sprintf(test, sizeof(test), "%s%s%s", cur, cur[0] ? " " : "", word);
        if (!cur[0] || OP_TextW(test, px) <= maxw) {
            Q_strncpyz(cur, test, sizeof(cur));
        } else {
            OP_Fit(cur, px, maxw, lines[n], OP_LINE);
            n++;
            cur[0] = 0;
            if (n == OP_MAXLINES - 1) {
                continue; // re-read this word into the last line
            }
            Q_strncpyz(cur, word, sizeof(cur));
        }
        p = q;
        while (*p == ' ') {
            p++;
        }
    }
    if (cur[0] || !n) {
        OP_Fit(cur, px, maxw, lines[n], OP_LINE);
        n++;
    }
    return n;
}

// the plate: rounded fill + hairline, corners from the two quarter textures (UV-flipped per corner)
static void OP_Plate(float x, float y, float w, float h, float a)
{
    static const float ink[3] = {0.035f, 0.035f, 0.040f};
    float              r      = OP_R(6.0f * s_k), t = OP_R(s_k);

    if (r < 3.0f) {
        r = 3.0f;
    }
    if (t < 1.0f) {
        t = 1.0f;
    }
    x = OP_R(x);
    y = OP_R(y);
    w = OP_R(w);
    h = OP_R(h);
    OP_Col(ink, 0.82f * a);
    OP_Pic(x, y, r, r, 0, 0, 1, 1, op.hCFill);
    OP_Pic(x + w - r, y, r, r, 1, 0, 0, 1, op.hCFill);
    OP_Pic(x, y + h - r, r, r, 0, 1, 1, 0, op.hCFill);
    OP_Pic(x + w - r, y + h - r, r, r, 1, 1, 0, 0, op.hCFill);
    OP_Box(x + r, y, w - 2 * r, r, ink, 0.82f * a);
    OP_Box(x, y + r, w, h - 2 * r, ink, 0.82f * a);
    OP_Box(x + r, y + h - r, w - 2 * r, r, ink, 0.82f * a);

    OP_Col(OP_WHITE, 0.08f * a);
    OP_Pic(x, y, r, r, 0, 0, 1, 1, op.hCLine);
    OP_Pic(x + w - r, y, r, r, 1, 0, 0, 1, op.hCLine);
    OP_Pic(x, y + h - r, r, r, 0, 1, 1, 0, op.hCLine);
    OP_Pic(x + w - r, y + h - r, r, r, 1, 1, 0, 0, op.hCLine);
    OP_Box(x + r, y, w - 2 * r, t, OP_WHITE, 0.08f * a);
    OP_Box(x + r, y + h - t, w - 2 * r, t, OP_WHITE, 0.08f * a);
    OP_Box(x, y + r, t, h - 2 * r, OP_WHITE, 0.08f * a);
    OP_Box(x + w - t, y + r, t, h - 2 * r, OP_WHITE, 0.08f * a);
}

// ------------------------------------------------------------------------------------------------- the model
static opRow_t s_rows[OP_NOBJ + OP_NSEC];
static opPin_t s_pins[OP_NPIN];
static int     s_nPri, s_nSec, s_nPin, s_nDone, s_cur;
static char    s_sub[3][64]; // the current row's amber line, in dot-separated segments
static int     s_nSub;

#define K(v) ((v) * s_k)

// layout sizes, 1080p units
#define OP_W       380.0f
#define OP_PADX    20.0f
#define OP_ICONCOL 28.0f
#define OP_PX_PRI  15.0f
#define OP_LH_PRI  20.0f
#define OP_PX_SEC  14.0f
#define OP_LH_SEC  19.0f
#define OP_PX_SUB  12.5f
#define OP_LH_SUB  17.0f
#define OP_PX_CAPS 11.0f
#define OP_PX_HEAD 23.0f
#define OP_ROWPAD  7.0f
// readability floor: below ~780p the panel stops shrinking with the screen (15 px text at 1080p would be 9 px at
// 648p, where the bitmap font's glyph boxes read as letter-spaced). It still shrinks to fit the band (fit, min 0.6).
#define OP_MINK    0.72f

static const char *const s_dirWords[8] = {"north", "north-east", "east", "south-east", "south", "south-west", "west", "north-west"};

static qboolean OP_Blank(const char *s)
{
    while (*s == ' ') {
        s++;
    }
    return *s ? qfalse : qtrue;
}

static void OP_ParsePin(const char *s, opPin_t *pin, int done)
{
    const char *sep = NULL, *q = s;
    int         have, tgt;

    while ((q = strstr(q, " - ")) != NULL) {
        sep = q;
        q += 3;
    }
    pin->done  = done;
    pin->frac  = done ? 1.0f : 0.0f;
    pin->count[0] = 0;
    if (sep && sscanf(sep + 3, "%d/%d", &have, &tgt) == 2) {
        int n = (int)(sep - s);
        if (n >= OP_LINE) {
            n = OP_LINE - 1;
        }
        memcpy(pin->title, s, n);
        pin->title[n] = 0;
        if (tgt > 0) {
            if (have > tgt) {
                have = tgt;
            }
            if (!done) {
                pin->frac = (float)have / (float)tgt;
            }
        }
        Com_sprintf(pin->count, sizeof(pin->count), "%d / %d", have, tgt);
    } else {
        Q_strncpyz(pin->title, s, sizeof(pin->title));
    }
}

static void OP_BuildSub(void)
{
    float units = 0.0f, mUnits = 0.0f;
    int   exact = 0, oct = 0, b, nm;
    char  d[32];

    s_nSub = 0;
    Q_strncpyz(s_sub[s_nSub++], "Current", sizeof(s_sub[0]));
    nm = CG_CoopObjMarksNearest(&mUnits);
    if (nm >= 2) {
        // [bug-13541] several live targets at once (the Anchor & Anvil trucks): count + the nearest
        Com_sprintf(s_sub[s_nSub++], sizeof(s_sub[0]), "%d targets", nm);
        CG_CoopObjDistText(d, sizeof(d), mUnits, 1);
        Com_sprintf(s_sub[s_nSub++], sizeof(s_sub[0]), "nearest %s", d);
        return;
    }
    b = CG_CoopObjBearing(&units, &exact, &oct);
    if (b == 1) {
        CG_CoopObjDistText(d, sizeof(d), units, exact);
        Com_sprintf(s_sub[s_nSub++], sizeof(s_sub[0]), "%s %s", d, s_dirWords[oct & 7]);
    } else if (b == 2) {
        Q_strncpyz(s_sub[s_nSub++], "you are here", sizeof(s_sub[0]));
    }
}

// rows + heights at the current s_k; returns the panel height
static float OP_Layout(void)
{
    float textW = K(OP_W - 2.0f * OP_PADX - OP_ICONCOL), h;
    int   i, nr = 0;
    char  joined[OP_LINE * 2];

    s_nPri = s_nSec = s_nPin = s_nDone = s_nSub = 0;
    s_cur  = -1;
    for (i = 0; i < OP_NOBJ; i++) {
        opObjCv_t *c = &op.o[i];
        opRow_t   *r;
        if (!c->shown->integer || OP_Blank(c->txt->string) || !Q_stricmp(c->txt->string, "Empty")) {
            continue;
        }
        r       = &s_rows[nr++];
        r->kind = 0;
        r->state = c->done->integer ? 2 : (c->cur->integer ? 1 : 0);
        if (c->wrap->integer && !OP_Blank(c->txtB->string)) {
            Com_sprintf(joined, sizeof(joined), "%s %s", c->txt->string, c->txtB->string);
        } else {
            Q_strncpyz(joined, c->txt->string, sizeof(joined));
        }
        r->n = OP_Wrap(joined, K(OP_PX_PRI), textW, r->line);
        r->h = K(OP_ROWPAD * 2.0f + OP_LH_PRI * r->n + (r->state == 1 ? OP_LH_SUB : 0.0f));
        if (r->state == 2) {
            s_nDone++;
        }
        if (r->state == 1 && s_cur < 0) {
            s_cur = nr - 1;
        }
        s_nPri++;
    }
    for (i = 0; i < OP_NSEC; i++) {
        opCv3_t *c = &op.s[i];
        opRow_t *r;
        if (!c->shown->integer || OP_Blank(c->txt->string)) {
            continue;
        }
        r        = &s_rows[nr++];
        r->kind  = 1;
        r->state = c->done->integer ? 2 : 0;
        r->n     = OP_Wrap(c->txt->string, K(OP_PX_SEC), textW, r->line);
        r->h     = K(6.0f * 2.0f + OP_LH_SEC * r->n);
        s_nSec++;
    }
    for (i = 0; i < OP_NPIN; i++) {
        opCv3_t *c = &op.p[i];
        if (!c->shown->integer || OP_Blank(c->txt->string)) {
            continue;
        }
        OP_ParsePin(c->txt->string, &s_pins[s_nPin++], c->done->integer);
    }
    if (s_cur >= 0) {
        OP_BuildSub();
    }

    // header 16 top + 16 label + 30 heading, the bar block (bar + 14) only with primaries
    h = K(16.0f + 16.0f + 30.0f) + (s_nPri ? K(4.0f) + OP_R(K(3.0f)) + K(12.0f) : K(8.0f));
    for (i = 0; i < nr; i++) {
        if (s_rows[i].kind == 1 && (i == 0 || s_rows[i - 1].kind == 0)) {
            h += K(12.0f + 24.0f); // section gap + divider + label
        }
        h += s_rows[i].h + K(2.0f);
    }
    if (!nr && !s_nPin) {
        h += K(OP_LH_PRI + 4.0f); // "No objectives yet"
    }
    if (s_nPin) {
        h += K(12.0f + 24.0f) + (float)s_nPin * K(44.0f);
    }
    return h + K(12.0f);
}

static void OP_Section(const char *label, const char *right, float x, float w, float *y, float a)
{
    *y += K(12.0f);
    OP_Box(x, *y, w, OP_R(s_k) < 1.0f ? 1.0f : OP_R(s_k), OP_WHITE, 0.06f * a);
    OP_Caps(label, x, *y + K(10.0f), K(OP_PX_CAPS), K(1.6f), w * 0.7f, OP_WARM, a, qtrue);
    if (right) {
        OP_Text(right, x + w, *y + K(9.5f), K(12.5f), 2, OP_DIM, a);
    }
    *y += K(24.0f);
}

static void OP_DrawRow(const opRow_t *r, float px0, float pw, float x, float y, float a)
{
    float        pxT  = K(r->kind ? OP_PX_SEC : OP_PX_PRI), lh = K(r->kind ? OP_LH_SEC : OP_LH_PRI);
    float        pad  = K(r->kind ? 6.0f : OP_ROWPAD), tx = x + K(OP_ICONCOL), t = OP_R(s_k) < 1.0f ? 1.0f : OP_R(s_k);
    float        icy  = y + pad + lh * 0.5f, isz = K(r->kind ? 15.0f : 16.0f);
    const float *tc   = OP_TEXT;
    float        ta   = a;
    int          i;

    if (r->state == 1) {
        OP_Box(px0 + 1.0f, y, pw - 2.0f, r->h, OP_AMBER, 0.075f * a);
        OP_Box(px0 + 1.0f, y, OP_R(K(3.0f)) < 2.0f ? 2.0f : OP_R(K(3.0f)), r->h, OP_AMBER, a);
        OP_Icon(op.hTarget, x + K(8.0f), icy, isz, OP_AMBER, a);
        tc = OP_WHITE;
    } else if (r->state == 2) {
        OP_Icon(op.hCheck, x + K(8.0f), icy, isz * 1.1f, OP_GREEN, a);
        tc = OP_DIM;
    } else {
        OP_Icon(r->kind ? op.hDash : op.hRing, x + K(8.0f), icy, isz, OP_TEXT, 0.75f * a);
    }
    for (i = 0; i < r->n; i++) {
        float ly = y + pad + lh * (float)i + (lh - pxT) * 0.5f;
        OP_Text(r->line[i], tx, ly, pxT, 0, tc, ta);
        if (r->state == 2) {
            OP_Box(tx, OP_R(ly + pxT * 0.55f), OP_TextW(r->line[i], pxT), t, OP_DIM, 0.9f * a);
        }
    }
    if (r->state == 1 && s_nSub) {
        float sy = y + pad + lh * (float)r->n + (K(OP_LH_SUB) - K(OP_PX_SUB)) * 0.5f - K(1.0f), sx = tx;
        float dot = OP_R(K(3.0f)) < 2.0f ? 2.0f : OP_R(K(3.0f));
        for (i = 0; i < s_nSub; i++) {
            if (i) {
                sx += K(6.0f);
                OP_Box(sx, OP_R(sy + K(OP_PX_SUB) * 0.5f - dot * 0.5f), dot, dot, OP_AMBER, 0.85f * a);
                sx += dot + K(6.0f);
            }
            OP_Text(s_sub[i], sx, sy, K(OP_PX_SUB), 0, OP_AMBER, a);
            sx += OP_TextW(s_sub[i], K(OP_PX_SUB));
        }
    }
}

static void OP_DrawPin(const opPin_t *p, float x, float w, float y, float a)
{
    char         title[OP_LINE];
    const char  *cnt  = p->done ? "Done" : p->count;
    const float *ccol = p->done ? OP_GREEN : OP_DIM;
    float        cw   = OP_TextW(cnt, K(13.0f)), barH = OP_R(K(4.0f)), ty = y + K(6.0f);

    if (barH < 3.0f) {
        barH = 3.0f;
    }
    OP_Fit(p->title, K(14.0f), w - cw - K(14.0f), title, sizeof(title));
    OP_Text(title, x, ty + K(2.0f), K(14.0f), 0, p->done ? OP_DIM : OP_TEXT, a);
    OP_Text(cnt, x + w, ty + K(2.5f), K(13.0f), 2, ccol, a);
    ty += K(19.0f + 6.0f);
    OP_Box(x, ty, w, barH, OP_WHITE, 0.08f * a);
    if (p->frac > 0.0f) {
        float fw = OP_R(w * (p->frac > 1.0f ? 1.0f : p->frac));
        if (fw < 1.0f) {
            fw = 1.0f;
        }
        OP_Box(x, ty, fw, barH, p->done ? OP_GREEN : OP_AMBER, a);
    }
}

// keep obj_add.cfg's `vstr cg_hzmObjHud` pointed at the right menu; hand an open menu over when the owner changes
static void OP_HudSwitch(qboolean panel)
{
    const char *want = panel ? "" : OP_OLDHUD;

    if (strcmp(op.hud->string, want)) {
        cgi.Cvar_Set("cg_hzmObjHud", want);
    }
    if (op.lastOpen >= 0 && panel != (qboolean)op.lastOpen && op.open->integer) {
        cgi.SendConsoleCommand(panel ? "ui_removehud coop_objectives\n" : "ui_addhud coop_objectives\n");
    }
    op.lastOpen = panel ? 1 : 0;
}

void CG_DrawCoopObjPanel(void)
{
    float    u, H, W, a, target, ph, pw, px, py, ix, iw, y, fit = 1.0f, top, bot;
    qboolean panel;
    int      i, gate;
    char     buf[64];

    if (!op.init) {
        return;
    }
    if (!op.mapChecked && cgs.mapname[0]) {
        // a new map: the last map's mission name never shows (the server re-sends it ~2 s after spawn)
        if (strcmp(op.lastMap->string, cgs.mapname)) {
            cgi.Cvar_Set("coop_objMission", "");
            cgi.Cvar_Set("cg_hzmObjMap", cgs.mapname);
        }
        op.mapChecked = 1;
    }
    panel = (op.on->integer && op.session->integer) ? qtrue : qfalse;
    OP_HudSwitch(panel);
    gate   = CG_CoopObjPanelGate();
    target = (panel && op.open->integer && gate) ? 1.0f : 0.0f;
    if (cg.frametime > 0) {
        float step = (float)cg.frametime / 150.0f;
        // it stops at the target: always one step up or down let the open panel flicker, worse the slower the picture came
        if (target > op.fade) {
            op.fade = op.fade + step > target ? target : op.fade + step;
        } else {
            op.fade = op.fade - step < target ? target : op.fade - step;
        }
    }
    a = op.fade * op.fade * (3.0f - 2.0f * op.fade);

    W = (float)cgs.glconfig.vidWidth;
    H = (float)cgs.glconfig.vidHeight;
    u = H / 1080.0f;
    if (op.forceK->value > 0.0f) {
        u = op.forceK->value;
    }
    if (a <= 0.004f || W < 64.0f) {
        if (op.probe->integer && cg.time - op.lastProbe > 1000) {
            op.lastProbe = cg.time;
            cgi.Printf("^~^~^ OBJPANEL closed panel=%d open=%d gate=%d session=%d hud='%s'\n", panel, op.open->integer,
                       gate, op.session->integer, op.hud->string);
        }
        return;
    }
    OP_Media();

    // fit between the compass bar / XP popup and the health cluster
    top  = OP_R(0.11f * H);
    bot  = OP_R(0.775f * H);
    {
        // clear of the item counters (medkit / sandbag / ammo, cg_coopfeed.c): ~0.79H at 16:9, but the row is lifted
        // over the fixed-size health cluster on short screens (0.73H at 1152x482, the 21:9 test window)
        float items = CG_CoopItemsTopPx(NULL) - OP_R(8.0f * u);
        if (items < bot) {
            bot = OP_R(items);
        }
    }
    s_k  = u < OP_MINK ? OP_MINK : u;
    ph   = OP_Layout();
    if (ph > bot - top && op.forceK->value <= 0.0f) {
        fit = (bot - top) / ph;
        if (fit < 0.6f) {
            fit = 0.6f;
        }
        s_k = (u < OP_MINK ? OP_MINK : u) * fit;
        ph  = OP_Layout();
    }
    pw = OP_R(K(OP_W));
    px = OP_R(28.0f * u);
    py = OP_R(0.45f * H - ph * 0.5f);
    if (py < top) {
        py = top;
    }
    if (py + ph > bot && bot - ph >= top) {
        py = OP_R(bot - ph);
    }
    ix = px + OP_R(K(OP_PADX));
    iw = pw - 2.0f * OP_R(K(OP_PADX));

    OP_Plate(px, py, pw, ph, a);

    // header
    y = py + K(16.0f);
    {
        const char *m = op.mission->string;
        char        mapb[64];
        if (OP_Blank(m)) {
            COM_StripExtension(COM_SkipPath(cgs.mapname), mapb, sizeof(mapb));
            m = mapb;
        }
        OP_Caps(m, ix, y, K(OP_PX_CAPS), K(1.6f), iw, OP_WARM, a, qtrue);
    }
    y += K(16.0f);
    OP_Text("Objectives", ix, y, K(OP_PX_HEAD), 0, OP_WHITE, a);
    if (s_nPri) {
        Com_sprintf(buf, sizeof(buf), "%d of %d done", s_nDone, s_nPri);
        OP_Text(buf, ix + iw, y + K(8.5f), K(13.0f), 2, OP_DIM, a);
    }
    y += K(30.0f);
    if (s_nPri) {
        float bh = OP_R(K(3.0f)) < 2.0f ? 2.0f : OP_R(K(3.0f));
        y += K(4.0f);
        OP_Box(ix, y, iw, bh, OP_WHITE, 0.08f * a);
        if (s_nDone > 0) {
            OP_Box(ix, y, OP_R(iw * (float)s_nDone / (float)s_nPri), bh, OP_AMBER, a);
        }
        y += OP_R(K(3.0f)) + K(12.0f);
    } else {
        y += K(8.0f);
    }

    // rows
    for (i = 0; i < s_nPri + s_nSec; i++) {
        if (s_rows[i].kind == 1 && (i == 0 || s_rows[i - 1].kind == 0)) {
            OP_Section("Secondary", NULL, ix, iw, &y, a);
        }
        OP_DrawRow(&s_rows[i], px, pw, ix, y, a);
        y += s_rows[i].h + K(2.0f);
    }
    if (!s_nPri && !s_nSec && !s_nPin) {
        OP_Text("No objectives yet", ix, y + K(2.0f), K(OP_PX_SEC), 0, OP_DIM, a);
        y += K(OP_LH_PRI + 4.0f);
    }
    if (s_nPin) {
        Com_sprintf(buf, sizeof(buf), "%d / 5", s_nPin);
        OP_Section("Pinned challenges", buf, ix, iw, &y, a);
        for (i = 0; i < s_nPin; i++) {
            OP_DrawPin(&s_pins[i], ix, iw, y, a);
            y += K(44.0f);
        }
    }
    cgi.R_SetColor(NULL);

    if (op.probe->integer && cg.time - op.lastProbe > 1000) {
        op.lastProbe = cg.time;
        cgi.Printf(
            "^~^~^ OBJPANEL open a=%.2f pri=%d done=%d sec=%d pins=%d cur=%d sub='%s %s %s' x=%d y=%d w=%d h=%d fit=%.2f "
            "end=%d mission='%s'\n",
            a, s_nPri, s_nDone, s_nSec, s_nPin, s_cur, s_nSub > 0 ? s_sub[0] : "", s_nSub > 1 ? s_sub[1] : "",
            s_nSub > 2 ? s_sub[2] : "", (int)px, (int)py, (int)pw, (int)ph, fit, (int)(y + K(12.0f)), op.mission->string
        );
    }
}
