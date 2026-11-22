/*
===========================================================================
HZM coop [joincard 2026-11-08] JOIN CARD (v1.10.64, branch joincard-eng).

"For all maps, when someone joins and there is not an active player to spectate, I want a black screen and title card
to prevent the player from spectator freely on the whole map. ... The name of the mission, the players rank and name,
the location and the date."

A spectator who is NOT following anybody (PMF_SPECTATING without PMF_CAMERA_VIEW - the free-roam camera) sees a black
screen with a 1940s title card instead of the map: a big level title, then the soldier (rank + name), the place and
the date as plain centred lines revealed one at a time (each typed line ticks once), and a footer saying what happens
next. The reveal plays once per map; a re-shown card is up at once.
The server side (game.dll coop_specHold, player.cpp) makes such a spectator follow the first live teammate - the card
then goes, because a follow is a camera view - and holds him still while there is nobody to follow.

The card is shown only on a map whose server sent the text (coop_mod/joincard.scr, coop mission maps only), and only
while that text keeps arriving: the server re-sends it every 2 s to every spectating capable client, and a card whose
text is older than JC_STALE ms is dropped, so a lost message can never strand a black screen.

WIRE: one per-player script print (reliable server command, the feed's colour-byte guard):
  ~jC~kicker|mission|level|title|sub|speaker|quote|rank|name|place|date|unit  card text (resent while spectating);
                                                                             drawn: title, rank + name, unit, place, date
  ~jX~                                                                       drop it now
Capability in the userinfo: cg_hzmJoinCard 1 (an older cgame is never sent the tags).
Drawn in pixels scaled by the screen HEIGHT (u = vidHeight / 1080) and centred, so 4:3, 16:9 and 21:9 match.
Client cvars: coop_joinCardDebug 1 (one ^~^~^ JC line per message / show / hide). Console: jc_test [0|1] (QA, local).

[jcinstant 2026-11-22] user: "When you start any mission there is a few seconds where you still see spectate mode before
it fades into the mission title card etc. needs to be instant." The card waited for its first ~jC (the script's first
send came 2 s after map start), then JC_SETTLE, then a 350 ms fade from 0. Now the server's coop_specHold is a
SERVERINFO cvar (fgame/gamecvars.cpp; joincard.scr sets it inside the load's settle frames, so it is in the gamestate):
on such a map a free-roam spectator gets the black cover at full alpha from the FIRST rendered frame, before any card
text, for at most JC_PEND_MAX ms; the text fills in when it arrives and the reveal starts then. Off that flag (MP,
lobby, briefing, coop_joinCard 0, an older server) nothing changed.
[jcinstant 2026-11-22] user: "it only types once per line instead of playing the typing sound for each letter." Each
typed character now strikes one short key (coop_type_key1-6, random, slight pitch spread), none for a space, at most
one per frame on the local player's CHAN_MENU (a new key cuts the last one, so they never stack). The lines type one
after another at a person's pace (JC_CHAR_MS +- jitter) instead of all at once at 28 ms a character.
===========================================================================
*/

#include "cg_local.h"
#include "../qcommon/alias.h" // AliasListNode_t

#define JC_STALE   9000 // ms without a resend before the card is dropped
#define JC_SETTLE  500  // ms the free-roam state must hold before the card comes up (no flash at a map load)
// the reveal, one line at a time (ms from the card coming up): title, rule, soldier, unit, place, date, footer
#define JC_T_TITLE 0
#define JC_T_RULE  650
#define JC_T_WHO   900  // the first typed line; each next one starts JC_LINE_GAP after the last one is typed
#define JC_T_FOOT  3800
#define JC_T_DONE  4500 // at least; the reveal is done when the last line is typed
#define JC_CHAR_MS  46  // [jcinstant] typewriter: mean ms per character (+- JC_CHAR_JIT), one key strike each
#define JC_CHAR_JIT 14
#define JC_LINE_GAP 260 // ms between one typed line ending and the next starting (the carriage moving)
#define JC_PEND_MAX 8000 // [jcinstant] ms the load cover waits for the first card text before it lets go

static struct {
    char kicker[64], mission[64], level[96], title[64], sub[160], speaker[48], rank[48], name[48], place[64], date[64], unit[64];
    int  quote;
    int  have;     // text received for this map
    int  haveT;    // cg.time of the last ~jC
    int  condT;    // cg.time the show condition began (0 = not met)
    int  showT;    // cg.time the current showing began
    int  hideT;    // cg.time the card last went fully away
    int  test;     // jc_test: draw whatever the state
    int  played;   // the reveal has played on this map
    int  typed[4]; // [jcinstant] characters already struck per typed line (who, place, date, unit)
    int  clickT;   // cg.time of the last key strike
    int  pend;     // [jcinstant] the gamestate says this map runs the card (serverinfo coop_specHold 1)
    int  pendT;    // cg.time the load cover first went up (0 = not yet)
    float alpha;
    int  shown;    // debug edge
} jc;

static cvar_t       *s_jcDebug;
static fontheader_t *s_jcType, *s_jcHead;
static qhandle_t     s_jcVig;
static float         s_ju, s_jW, s_jH;

void CG_CoopJoinCardInit(void)
{
    memset(&jc, 0, sizeof(jc));
    s_jcDebug = cgi.Cvar_Get("coop_joinCardDebug", "0", 0);
    cgi.Cvar_Get("cg_hzmJoinCard", "1", CVAR_USERINFO | CVAR_ROM);
    s_jcType = s_jcHead = NULL;
    s_jcVig            = 0;
}

static void JC_Field(const char **pp, char *out, int size)
{
    const char *p = *pp;
    int         n = 0;

    while (*p && *p != '|') {
        if (n < size - 1 && *p != '\n' && *p != '\r') {
            out[n++] = *p;
        }
        p++;
    }
    out[n] = 0;
    if (*p == '|') {
        p++;
    }
    *pp = p;
}

qboolean CG_CoopJoinCardIntercept(const char *msg)
{
    const char *p = msg;
    char        q[8];

    if (!p) {
        return qfalse;
    }
    // ONLY the two colour bytes a server script print uses: chat can never forge a card
    if ((unsigned char)*p != 1 && (unsigned char)*p != 3) {
        return qfalse;
    }
    p++;
    if (p[0] != '~' || p[1] != 'j' || !p[2] || p[3] != '~') {
        return qfalse;
    }
    if (!s_jcDebug) {
        CG_CoopJoinCardInit();
    }
    if (p[2] == 'C') {
        p += 4;
        JC_Field(&p, jc.kicker, sizeof(jc.kicker));
        JC_Field(&p, jc.mission, sizeof(jc.mission));
        JC_Field(&p, jc.level, sizeof(jc.level));
        JC_Field(&p, jc.title, sizeof(jc.title));
        JC_Field(&p, jc.sub, sizeof(jc.sub));
        JC_Field(&p, jc.speaker, sizeof(jc.speaker));
        JC_Field(&p, q, sizeof(q));
        jc.quote = atoi(q);
        JC_Field(&p, jc.rank, sizeof(jc.rank));
        JC_Field(&p, jc.name, sizeof(jc.name));
        JC_Field(&p, jc.place, sizeof(jc.place));
        JC_Field(&p, jc.date, sizeof(jc.date));
        JC_Field(&p, jc.unit, sizeof(jc.unit)); // absent from an older server: stays empty
        Q_strupr(jc.title);
        Q_strupr(jc.kicker);
        jc.have  = 1;
        jc.haveT = cg.time;
        if (s_jcDebug->integer) {
            cgi.Printf("^~^~^ JC msg C t=%d title=%s place=%s date=%s\n", cg.time, jc.title, jc.place, jc.date);
        }
    } else if (p[2] == 'X') {
        jc.have = 0;
        if (s_jcDebug->integer) {
            cgi.Printf("^~^~^ JC msg X t=%d\n", cg.time);
        }
    }
    return qtrue;
}

// ---------------------------------------------------------------------------------------------- drawing
static void JC_Col(float r, float g, float b, float a)
{
    vec4_t c;
    c[0] = r;
    c[1] = g;
    c[2] = b;
    c[3] = a;
    cgi.R_SetColor(c);
}

static void JC_Box(float x, float y, float w, float h, float r, float g, float b, float a)
{
    JC_Col(r, g, b, a);
    cgi.R_DrawBox(x, y, w, h);
}

static float JC_Scale(fontheader_t *f, float px)
{
    return (f == s_jcType ? px * 1.55f : px) / f->sgl[0]->height;
}

static float JC_TextW(fontheader_t *f, const char *s, float px)
{
    if (!f || !f->sgl[0] || f->sgl[0]->height <= 0 || !s) {
        return 0;
    }
    return (float)cgi.UI_FontStringWidth(f, s, -1) * JC_Scale(f, px);
}

// shrink px until s fits maxw
static float JC_Fit(fontheader_t *f, const char *s, float px, float maxw)
{
    float w = JC_TextW(f, s, px);
    if (w > maxw && w > 0) {
        px *= maxw / w;
    }
    return px;
}

// text with its cap height ~ px at a PIXEL position; align 0 left, 1 centre, 2 right; n = chars drawn (-1 all)
static void JC_Text(fontheader_t *f, const char *s, float x, float y, float px, int align, float r, float g, float b, float a, int n)
{
    vec2_t sc;
    float  w;
    vec4_t c;
    char   buf[192];

    if (!f || !f->sgl[0] || f->sgl[0]->height <= 0 || !s || !s[0] || a <= 0.003f) {
        return;
    }
    sc[0] = sc[1] = JC_Scale(f, px);
    w             = JC_TextW(f, s, px); // aligned on the FULL string, so a typed-in line does not slide
    if (align == 1) {
        x -= w * 0.5f;
    } else if (align == 2) {
        x -= w;
    }
    Q_strncpyz(buf, s, sizeof(buf));
    if (n >= 0 && n < (int)strlen(buf)) {
        buf[n] = 0;
    }
    if (!buf[0]) {
        return;
    }
    x    = (float)(int)(x + 0.5f);
    y    = (float)(int)(y + 0.5f);
    c[0] = c[1] = c[2] = 0;
    c[3]               = a * 0.8f;
    cgi.R_SetColor(c);
    cgi.R_DrawString(f, buf, (x + 2.0f * s_ju) / sc[0], (y + 2.0f * s_ju) / sc[1], -1, sc);
    JC_Col(r, g, b, a);
    cgi.R_DrawString(f, buf, x / sc[0], y / sc[1], -1, sc);
    if (f == s_jcType) {
        float d = s_ju > 0.75f ? (float)(int)(s_ju + 0.5f) : 1.0f; // typewriter double strike
        cgi.R_DrawString(f, buf, (x + d * 0.6f) / sc[0], y / sc[1], -1, sc);
    }
}

// one short typewriter key for one typed character (the debrief's coop_type_key1-6 aliases; their file if this map does
// not cache them). Local only: cgame-side, on this client's own entity; CHAN_MENU, so a new key cuts the last one.
static void JC_Tick(void)
{
    static const char *keys[] = {"coop_type_key1", "coop_type_key2", "coop_type_key3",
                                 "coop_type_key4", "coop_type_key5", "coop_type_key6"};
    AliasListNode_t   *node   = NULL;
    const char        *alias  = keys[rand() % 6];
    const char        *name;
    sfxHandle_t        h;
    char               path[MAX_QPATH];
    float              pitch = 0.95f + 0.10f * (float)(rand() % 1001) / 1000.0f;

    if (!cg.snap) {
        return;
    }
    name = cgi.Alias_FindRandom(alias, &node);
    if (name && node) {
        h = cgi.S_RegisterSound(name, node->streamed);
        cgi.S_StartSound(NULL, cg.snap->ps.clientNum, CHAN_MENU, h, node->volume * 0.3f, -1.0f, pitch, -1.0f, node->streamed);
        return;
    }
    Com_sprintf(path, sizeof(path), "sound/items/%s.wav", alias);
    h = cgi.S_RegisterSound(path, qfalse);
    cgi.S_StartSound(NULL, cg.snap->ps.clientNum, CHAN_MENU, h, 0.55f, -1.0f, pitch, -1.0f, qfalse);
}

// [jcinstant] a person's pace: character i takes JC_CHAR_MS +- JC_CHAR_JIT ms (fixed per index, so a line always types
// the same way). JC_CharsAt = characters struck el ms into the line; JC_LineMs = the whole line.
static int JC_CharMs(int i)
{
    unsigned h = (unsigned)(i + 1) * 2654435761u;
    return JC_CHAR_MS - JC_CHAR_JIT + (int)((h >> 16) % (unsigned)(2 * JC_CHAR_JIT + 1));
}

static int JC_LineMs(const char *s)
{
    int i, ms = 0, len = s ? (int)strlen(s) : 0;
    for (i = 0; i < len; i++) {
        ms += JC_CharMs(i);
    }
    return ms;
}

static int JC_CharsAt(const char *s, int el)
{
    int i, len = s ? (int)strlen(s) : 0;
    if (el < 0) {
        return 0;
    }
    for (i = 0; i < len; i++) {
        el -= JC_CharMs(i);
        if (el < 0) {
            return i + 1; // character i is struck at the START of its slot
        }
    }
    return len;
}

static float JC_Ramp(int t, int start, int dur)
{
    float k;
    if (t <= start) {
        return 0;
    }
    k = (float)(t - start) / (float)dur;
    if (k >= 1) {
        return 1;
    }
    return 1.0f - (1.0f - k) * (1.0f - k);
}

// a typed line: short fade, characters revealed left to right (laid out on the full string). Returns 1 when a new
// non-space character was struck this frame (the caller sounds at most one key per frame).
static int JC_Typed(fontheader_t *f, const char *s, float x, float y, float px, const float *rgb, float a, int t, int start, int line)
{
    int n, i, key = 0;
    if (!s || !s[0] || t < start) {
        return 0;
    }
    n = JC_CharsAt(s, t - start);
    if (n > jc.typed[line]) {
        for (i = jc.typed[line]; i < n; i++) {
            if (s[i] != ' ') {
                key = 1;
            }
        }
        jc.typed[line] = n;
    }
    JC_Text(f, s, x, y, px, 1, rgb[0], rgb[1], rgb[2], a * JC_Ramp(t, start, 250), n);
    return key;
}

// 1 while this map's server keeps sending the card text (coop mission map with coop_specHold): the engine's "Press Use
// to enter free spectate mode" hint is false there, USE no longer leaves the follow (cg_drawtools.cpp)
int CG_CoopJoinCardMap(void)
{
    return jc.have && cg.time - jc.haveT <= JC_STALE && cg.time >= jc.haveT;
}

// [jcinstant] the load cover: the gamestate says this map runs the card, no card text yet, this client is a free-roam
// spectator, and the cover has not waited JC_PEND_MAX ms. Read from the serverinfo every frame until the text arrives
// (a server that set the flag after the gamestate went out sends it as a configstring update).
static qboolean JC_Pending(void)
{
    int fl;
    if (jc.have || jc.test || !cg.snap) {
        return qfalse;
    }
    jc.pend = atoi(Info_ValueForKey(CG_ConfigString(CS_SERVERINFO), "coop_specHold")) == 1;
    if (!jc.pend) {
        return qfalse;
    }
    fl = cg.predicted_player_state.pm_flags;
    if (!(fl & PMF_SPECTATING) || (fl & PMF_CAMERA_VIEW)) {
        return qfalse;
    }
    if (!jc.pendT) {
        jc.pendT = cg.time;
    }
    return cg.time - jc.pendT < JC_PEND_MAX && cg.time >= jc.pendT;
}

static qboolean JC_Condition(void)
{
    int fl;
    if (jc.test) {
        return qtrue;
    }
    if (!jc.have || !cg.snap) {
        return qfalse;
    }
    if (cg.time - jc.haveT > JC_STALE || cg.time < jc.haveT) {
        return qfalse;
    }
    fl = cg.predicted_player_state.pm_flags;
    return (fl & PMF_SPECTATING) && !(fl & PMF_CAMERA_VIEW);
}

// [jcinstant] 0..1: how much of the screen the card (or its load cover) hides this frame. CG_UpdateHudFade runs before
// the card is drawn, so the load cover is tested here too - the UI chrome is gone on the first frame as well.
static float JC_CoverNow(void)
{
    if (JC_Pending()) {
        return 1.0f;
    }
    if (!jc.played && !jc.hideT && !jc.test && JC_Condition()) {
        return 1.0f; // the first showing goes up at once in CG_DrawCoopJoinCard, which runs after the HUD fade
    }
    return jc.alpha < 0.0f ? 0.0f : (jc.alpha > 1.0f ? 1.0f : jc.alpha);
}

float CG_CoopJoinCardCover(void)
{
    static float last = -1.0f;
    float        c;
    if (!s_jcDebug) {
        CG_CoopJoinCardInit();
    }
    c = JC_CoverNow();
    if (s_jcDebug->integer && (c != last) && (c == 0.0f || c == 1.0f || last < 0.0f)) {
        cgi.Printf("^~^~^ JC cover %.2f t=%d have=%d snap=%d pmf=%d\n", c, cg.time, jc.have, cg.snap != NULL,
                   cg.predicted_player_state.pm_flags);
    }
    last = c;
    return c;
}

void CG_DrawCoopJoinCard(void)
{
    float    a, cx, y, px, rowY, k;
    int      t, onTeam, pend, key, tUnit, tPlace, tDate, tDone;
    const float CREAM[3] = {0.95f, 0.92f, 0.83f}, BRASS[3] = {0.86f, 0.71f, 0.40f}, GREY[3] = {0.62f, 0.59f, 0.53f};

    if (!s_jcDebug) {
        CG_CoopJoinCardInit();
    }
    // show / hide with a settle delay and short fades (never a one-frame flash at a map load)
    pend = JC_Pending();
    if (pend) {
        // [jcinstant] the load cover: opaque from the very first frame, no settle, no fade in
        k        = 1.0f;
        jc.alpha = 1.0f;
        if (!jc.condT) {
            jc.condT = cg.time;
        }
    } else if (JC_Condition()) {
        if (!jc.condT) {
            jc.condT = cg.time;
        }
        if (!jc.played && !jc.hideT && !jc.test) {
            // [jcinstant] the FIRST showing on this map (the text came with the load): up at once, no settle, no fade
            // in - the settle only guards a re-show (a follow lost mid-map) against a one-frame flash
            k        = 1.0f;
            jc.alpha = 1.0f;
        } else {
            k = (cg.time - jc.condT >= JC_SETTLE || jc.test || jc.alpha > 0.0f) ? 1.0f : 0.0f;
        }
    } else {
        jc.condT = 0;
        k        = 0.0f;
    }
    if (jc.alpha <= 0.0f) {
        jc.showT = 0; // the reveal starts when the card is up AND its text is here (below)
    }
    if (k > jc.alpha) {
        jc.alpha += cg.frametime / 350.0f;
        if (jc.alpha > k) jc.alpha = k;
    } else if (k < jc.alpha) {
        jc.alpha -= cg.frametime / 300.0f;
        if (jc.alpha <= 0) {
            jc.alpha = 0;
            jc.hideT = cg.time;
        }
    }
    if ((jc.alpha > 0) != jc.shown) {
        jc.shown = jc.alpha > 0;
        if (s_jcDebug->integer) {
            cgi.Printf("^~^~^ JC %s t=%d title=%s\n", jc.shown ? "show" : "hide", cg.time, jc.title);
        }
    }
    if (jc.alpha <= 0.0f) {
        return;
    }
    if (!s_jcType) {
        s_jcType = cgi.R_LoadFont("courier-20");
        s_jcHead = cgi.R_LoadFont("facfont-20");
        s_jcVig  = cgi.R_RegisterShaderNoMip("textures/hud/coop_db2/db2_vignette");
    }
    s_jW = (float)cgs.glconfig.vidWidth;
    s_jH = (float)cgs.glconfig.vidHeight;
    s_ju = s_jH / 1080.0f;
    a    = jc.alpha;
    cx   = s_jW * 0.5f;

    // the black screen: opaque once faded in, so nothing of the map shows
    JC_Box(0, 0, s_jW, s_jH, 0.015f, 0.014f, 0.012f, a);
    if (s_jcVig) {
        JC_Col(1, 1, 1, 0.5f * a);
        cgi.R_DrawStretchPic(0, 0, s_jW, s_jH, 0, 0, 1, 1, s_jcVig);
    }
    if (!jc.have && !jc.test) {
        cgi.R_SetColor(NULL); // [jcinstant] the load cover alone, until the text arrives
        return;
    }
    if (!jc.showT) {
        // the line-by-line reveal plays ONCE per map; a re-shown card (lost the follow again) is up at once, silent
        int i;
        jc.showT = jc.played ? cg.time - 60000 : cg.time;
        for (i = 0; i < 4; i++) {
            jc.typed[i] = jc.played ? 999 : 0;
        }
        if (s_jcDebug->integer) {
            cgi.Printf("^~^~^ JC reveal t=%d pendT=%d played=%d\n", cg.time, jc.pendT, jc.played);
        }
    }
    t = cg.time - jc.showT;

    // 1. the title (the line under it - jc.sub / jc.speaker - is still sent, but the user dropped it from the card)
    y  = s_jH * 0.5f - 180 * s_ju;
    px = JC_Fit(s_jcHead, jc.title, 86 * s_ju, s_jW * 0.9f);
    JC_Text(s_jcHead, jc.title, cx, y, px, 1, CREAM[0], CREAM[1], CREAM[2], a * JC_Ramp(t, JC_T_TITLE, 600), -1);

    // a short rule, then who / where / when: plain centred lines, typed in one after another
    rowY = y + px + 44 * s_ju;
    {
        float rw = 360 * s_ju * JC_Ramp(t, JC_T_RULE, 500);
        float th = (float)(int)(1 * s_ju + 0.5f);
        JC_Box(cx - rw * 0.5f, rowY, rw, th < 1 ? 1 : th, BRASS[0], BRASS[1], BRASS[2], 0.5f * a);
    }
    {
        char who[112];
        if (jc.rank[0]) {
            Com_sprintf(who, sizeof(who), "%s %s", jc.rank, jc.name);
        } else {
            Q_strncpyz(who, jc.name, sizeof(who));
        }
        // [jcinstant] one line after another, each typed key by key
        tUnit  = JC_T_WHO + (who[0] ? JC_LineMs(who) + JC_LINE_GAP : 0);
        tPlace = tUnit + (jc.unit[0] ? JC_LineMs(jc.unit) + JC_LINE_GAP : 0);
        tDate  = tPlace + (jc.place[0] ? JC_LineMs(jc.place) + JC_LINE_GAP : 0);
        tDone  = tDate + JC_LineMs(jc.date);
        if (t > tDone && t > JC_T_DONE) {
            jc.played = 1;
        }
        key = 0;
        rowY += 30 * s_ju;
        px = JC_Fit(s_jcHead, who, 30 * s_ju, s_jW * 0.86f);
        key |= JC_Typed(s_jcHead, who, cx, rowY, px, CREAM, a, t, JC_T_WHO, 0);
        rowY += px + 22 * s_ju;
        if (jc.unit[0]) {
            px = JC_Fit(s_jcType, jc.unit, 16 * s_ju, s_jW * 0.86f);
            key |= JC_Typed(s_jcType, jc.unit, cx, rowY, px, GREY, a, t, tUnit, 3);
            rowY += 46 * s_ju;
        } else {
            rowY += 4 * s_ju;
        }
        px = JC_Fit(s_jcType, jc.place, 19 * s_ju, s_jW * 0.86f);
        key |= JC_Typed(s_jcType, jc.place, cx, rowY, px, CREAM, a, t, tPlace, 1);
        rowY += 40 * s_ju;
        px = JC_Fit(s_jcType, jc.date, 19 * s_ju, s_jW * 0.86f);
        key |= JC_Typed(s_jcType, jc.date, cx, rowY, px, BRASS, a, t, tDate, 2);
        // one key per frame at most, never two inside 20 ms, and none once the card is fading away
        if (key && k > 0.0f && (cg.time - jc.clickT >= 20 || cg.time < jc.clickT)) {
            jc.clickT = cg.time;
            JC_Tick();
            if (s_jcDebug->integer >= 2) {
                cgi.Printf("^~^~^ JC key t=%d typed=%d,%d,%d,%d\n", t, jc.typed[0], jc.typed[1], jc.typed[2], jc.typed[3]);
            }
        }
    }

    // 6. what happens next
    onTeam = cg.snap && (cg.snap->ps.stats[STAT_TEAM] == TEAM_ALLIES || cg.snap->ps.stats[STAT_TEAM] == TEAM_AXIS);
    {
        float pulse = 0.65f + 0.35f * (float)sin(cg.time * 0.0035f);
        JC_Text(s_jcType, onTeam ? "AWAITING A TEAMMATE IN THE FIELD" : "PRESS FIRE TO JOIN THE BATTLE", cx, s_jH - 96 * s_ju,
                15 * s_ju, 1, GREY[0], GREY[1], GREY[2], a * pulse * JC_Ramp(t, JC_T_FOOT, 600), -1);
    }
    cgi.R_SetColor(NULL);
}

// ---------------------------------------------------------------------------------------------- QA
// jc_test [1|0]: draw a sample card locally (sends nothing). jc_test 0 stops it.
void CG_CoopJoinCardTest_f(void)
{
    if (!s_jcDebug) {
        CG_CoopJoinCardInit();
    }
    if (cgi.Argc() > 1 && !atoi(cgi.Argv(1))) {
        jc.test = 0;
        return;
    }
    if (!jc.have) {
        Q_strncpyz(jc.kicker, "SPEARHEAD - MISSION 2", sizeof(jc.kicker));
        Q_strncpyz(jc.mission, "Bastogne", sizeof(jc.mission));
        jc.level[0] = 0;
        Q_strncpyz(jc.title, "CHRISTMAS PRESENT", sizeof(jc.title));
        Q_strncpyz(jc.sub, "All right boys, it's now or never.", sizeof(jc.sub));
        jc.speaker[0] = 0;
        jc.quote      = 1;
        Q_strncpyz(jc.rank, "Staff Sergeant", sizeof(jc.rank));
        Q_strncpyz(jc.name, "Barnes", sizeof(jc.name));
        Q_strncpyz(jc.place, "Ardennes Forest, Belgium", sizeof(jc.place));
        Q_strncpyz(jc.date, "December 25, 1944 - 0700 hrs", sizeof(jc.date));
        Q_strncpyz(jc.unit, "501st PIR, 101st Airborne Division", sizeof(jc.unit));
    }
    jc.test  = 1;
    jc.showT = 0;
    jc.alpha = 0;
    jc.played = 0; // replay the reveal
    memset(jc.typed, 0, sizeof(jc.typed));
}
