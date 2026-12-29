/*
===========================================================================
HZM coop [user 2026-11-03] END-OF-MISSION DEBRIEF, take two (v1.10.62/63, branch debrief2).

"Can we do an overhaul of the progression at the end of each level, make a more visually appealing rank up bar,
make sure the rank insignia look crisp. The unlock items would be nice if it came on screen one at a time with a
picture of what it unlocked... like modern games do."

The old card was ~20 script huddraw slots (xp.scr::xp_summary_card, 62-73 / 127-134): a 640x480 virtual layer, so a
128 px emblem was stretched a third wider at 16:9, every animation step was a network message and the unlocks were
a list of names. This one is drawn here, procedurally, at the client's frame rate, in pixels scaled by the screen
HEIGHT only (u = vidHeight / 1080) and centred, so it is the same shape at 4:3, 16:9 and 21:9:

  1. a service-record sheet slides up over a darkened screen (War Department form, typed);
  2. the XP bar fills from the XP the player started the mission with to what he has now, bracket by bracket: every
     rank crossed flashes, swaps the insignia with a small pop, plays the rank-up ping and thumps a red PROMOTED
     stamp on the sheet; overflow carries into the next rank's bar;
  3. the citation tally (kills, valor ...) is typed in line by line;
  4. every new unlock (weapon, finish, headgear, uniform, gloves, perk, emote, medal, challenge, prestige) comes in
     as its own card with its picture, kind, name and what it is, holds, and leaves; at most 6, then "+N more";
  5. the sheet stays with a strip of everything earned until the server changes the map.
USE or JUMP (keyboard Space / pad A) skips: the bar to its end, the tally to complete, the current card to the next.

[bug-15106, user 2026-12-28 "is it possible to scroll through challenge pages at the end of a mission"] TURNING PAGES.
From the challenge sheet on, left / right (strafe keys, arrow keys, d-pad or left stick, mouse wheel) turn its pages both
ways; the first turn stops the timer for this player. Back from the first page and forward from the last lead to the
finished sheet (through the unlock cards not seen yet), and left / right there open the pages again. As many pages as it takes.
On the finished sheet USE is "Continue" when the server waits for it (op W: debrief2.scr). The server hears two things
from here, as the client command `coopdebrief <n>`: 1 = this player is turning pages, 2 = Continue. It answers with op S;
until that shows the state it is sent again every 1.25 s (a dedicated server drops a command less than 1 s after another).
A server without op W gets no command and moves on by its own clock, as before.

WIRE (coop_mod/debrief2.scr): per-player script prints, ~d<op>~<fields joined by "|">, guarded like the feed's ~f
tags (only the two colour bytes a server script print uses). B begin, K rank row, T tally row, U unlock card, M more,
G go. The capability is advertised in the userinfo (cg_hzmDebrief 1); an older cgame keeps the old script card.

Client cvars: coop_debrief2Debug 1 (one ^~^~^ DB2 line per message and per phase, for the harness).
Console: db2_test [ranks] [cards] stages a local debrief (QA only; draws, sends nothing).
===========================================================================
*/

#include "cg_local.h"
#include "../qcommon/alias.h" // AliasListNode_t (alias volume / streamed)
#include "../client/keycodes.h"

qboolean CG_BoundKeyLabel(const char *cmd, char *out, int outSize);                  // cg_coopfeed.c
void     CG_DrawPadLabel(float x, float y, float size, const char *label, float alpha); // cg_coopfeed.c

#define DB_MAXRANK 24
#define DB_MAXTALLY 8 // kills, valor, objectives, support, revives, mission, challenges (+1 spare)
#define DB_MAXCARD 6
#define DB_TEX "textures/hud/coop_db2/"

typedef struct {
    int  rank;
    int  floor;
    char name[48];
} dbRank_t;

typedef struct {
    char label[32];
    int  xp;
} dbTally_t;

typedef struct {
    char      kind[32];
    char      pic[96];
    char      name[72];
    char      desc[112];
    qhandle_t h;
    float     aspect;
} dbCard_t;

enum { DB_OFF, DB_LOADING, DB_IN, DB_FILL, DB_RANKUP, DB_TALLY, DB_CHAL, DB_CARDS, DB_SUMMARY };

#define DB_MAXCHAL   120 // challenge lines kept; more than any mission completes (the rest would be counted)
#define DB_CHAL_PAGE 6   // lines a page at most; fewer when descriptions take two or three lines
#define DB_CHAL_ROOM 372 // height for the lines of a page, in units of 1/1080 of the screen height
#define DB_WRAP      3   // lines a description may take

typedef struct {
    char title[96];
    char desc[256];
} dbChal_t;

static struct {
    int       phase;
    int       hardcore, mapXP, rank0, rank1, xpFrom, xpTo;
    char      mission[72];
    dbRank_t  ranks[DB_MAXRANK];
    int       nRanks;
    dbTally_t tally[DB_MAXTALLY];
    int       nTally;
    dbCard_t  cards[DB_MAXCARD];
    int       nCards, more;
    dbChal_t  chal[DB_MAXCHAL];
    int       nChal, chalTotal; // lines received, challenges completed this mission (may be more than the lines)
    int       chalPage, chalShown, chalT, chalOut;
    int       chalDir;                  // the side a page comes in from: 1 right, -1 left (turned back)
    int       pageFirst[DB_MAXCHAL + 1]; // first line of every page, then nChal
    int       nPages, layW, layH;       // the screen the pages were laid out for
    int       lineMs;                   // typing time of a line
    // turning pages and the wait (bug-15106)
    int       manual;                   // this player turned a page: nothing moves on by itself any more
    int       cardsDone;                // the unlock cards were shown
    int       waitOn, holdS;            // op W: the server takes "Continue"; the seconds it holds the map for everybody
    int       ready, sentAt;
    int       srvOwn, srvReady, srvTotal, srvLeft, srvLeftT; // op S
    int       flipArmed, flipHeld;
    // running state
    int   t0, phaseT;
    int   curRank;     // insignia / bar bracket shown
    float shownXP;     // the XP the bar and counter show
    float segFrom, segTo;
    int   segDur;
    int   flashT;      // cg.time of the last promotion moment (0 = never)
    int   stampT;
    int   stampSndAt; // cg.time the stamp's thud is due (0 = none)
    int   tallyShown;
    int   card, cardT, cardOut;
    int   skipArmed, skipHeld;
    int   promoted;
    int   cardHold, chalHold; // ms a card holds / ms per second of DB_ChalHold for a finished challenge page (shortened when there is a lot to show)
} db;

static cvar_t       *s_dbDebug;
static fontheader_t *s_fType, *s_fHead, *s_fBody;
static qhandle_t     s_hPaper, s_hFill, s_hTrack, s_hGlow, s_hVig, s_hShadow, s_hStamp, s_hPip;
static int           s_dbInit;
static qhandle_t     s_hKey;
static int           s_dbFlip;    // a page turn from a key event, taken by DB_Tick
static int           s_dbKeyHeld; // the key it came from, until it is released
static int           s_dbKeyT;

// HZM coop [objpanel v1.10.110] is the debrief on screen (the objectives panel never draws over it)
int CG_CoopDebriefActive(void)
{
    return (db.phase != DB_OFF && db.phase != DB_LOADING) ? 1 : 0;
}

void CG_CoopDebriefInit(void)
{
    memset(&db, 0, sizeof(db));
    s_dbDebug = cgi.Cvar_Get("coop_debrief2Debug", "0", 0);
    // CAPABILITY in the userinfo (same pattern as cg_hzmFeed): the server may send the ~d tags to this cgame
    cgi.Cvar_Get("cg_hzmDebrief", "1", CVAR_USERINFO | CVAR_ROM);
    s_fType = s_fHead = s_fBody = NULL;
    s_hPaper = 0;
    s_dbInit = 1;
    s_dbFlip = s_dbKeyHeld = 0;
}

static void DB_Media(void)
{
    if (s_hPaper) {
        return;
    }
    s_fType   = cgi.R_LoadFont("courier-20");
    s_fHead   = cgi.R_LoadFont("facfont-20");
    s_fBody   = cgi.R_LoadFont("verdana-14");
    s_hPaper  = cgi.R_RegisterShaderNoMip(DB_TEX "db2_paper");
    s_hFill   = cgi.R_RegisterShaderNoMip(DB_TEX "db2_fill");
    s_hTrack  = cgi.R_RegisterShaderNoMip(DB_TEX "db2_track");
    s_hGlow   = cgi.R_RegisterShaderNoMip(DB_TEX "db2_glow");
    s_hVig    = cgi.R_RegisterShaderNoMip(DB_TEX "db2_vignette");
    s_hShadow = cgi.R_RegisterShaderNoMip(DB_TEX "db2_shadow");
    s_hStamp  = cgi.R_RegisterShaderNoMip(DB_TEX "db2_stamp_promoted");
    s_hPip    = cgi.R_RegisterShaderNoMip(DB_TEX "db2_pip");
    s_hKey    = cgi.R_RegisterShader("textures/hud/loot/coop_loot_key"); // the key cap of the use / mount prompts
}

static qhandle_t DB_Insignia(int rank)
{
    static qhandle_t h[DB_MAXRANK];
    char             name[64];

    if (rank < 0) {
        rank = 0;
    }
    if (rank >= DB_MAXRANK) {
        rank = DB_MAXRANK - 1;
    }
    if (!h[rank]) {
        Com_sprintf(name, sizeof(name), DB_TEX "rank_%02d", rank);
        h[rank] = cgi.R_RegisterShaderNoMip(name);
    }
    return h[rank];
}

// ---------------------------------------------------------------------------------------------- wire
static void DB_Field(const char **pp, char *out, int size)
{
    const char *p = *pp;
    int         n = 0;

    while (*p && *p != '|') {
        if (n < size - 1) {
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

static int DB_IntField(const char **pp)
{
    char b[24];
    DB_Field(pp, b, sizeof(b));
    return atoi(b);
}

static void DB_Start(void);
static void DB_Layout(void);

qboolean CG_CoopDebriefIntercept(const char *msg)
{
    const char *p = msg;
    char        op;

    if (!p) {
        return qfalse;
    }
    // ONLY the two colour bytes a server script print uses (the feed's rule): chat can never forge a debrief
    if ((unsigned char)*p != 1 && (unsigned char)*p != 3) {
        return qfalse;
    }
    p++;
    if (p[0] != '~' || p[1] != 'd' || !p[2] || p[3] != '~') {
        return qfalse;
    }
    if (!s_dbInit) {
        CG_CoopDebriefInit();
    }
    op = p[2];
    p += 4;
    if (s_dbDebug && s_dbDebug->integer) {
        cgi.Printf("^~^~^ DB2 msg %c t=%d %s", op, cg.time, p);
    }
    switch (op) {
    case 'B':
        memset(&db, 0, sizeof(db));
        db.phase    = DB_LOADING;
        db.hardcore = DB_IntField(&p);
        db.mapXP    = DB_IntField(&p);
        db.rank0    = DB_IntField(&p);
        db.rank1    = DB_IntField(&p);
        db.xpFrom   = DB_IntField(&p);
        db.xpTo     = DB_IntField(&p);
        DB_Field(&p, db.mission, sizeof(db.mission));
        {
            // the print carries a trailing newline
            int n = (int)strlen(db.mission);
            while (n > 0 && (db.mission[n - 1] == '\n' || db.mission[n - 1] == '\r')) {
                db.mission[--n] = 0;
            }
        }
        break;
    case 'K':
        if (db.phase == DB_LOADING && db.nRanks < DB_MAXRANK) {
            dbRank_t *r = &db.ranks[db.nRanks++];
            r->rank     = DB_IntField(&p);
            r->floor    = DB_IntField(&p);
            DB_Field(&p, r->name, sizeof(r->name));
            Q_strupr(r->name);
        }
        break;
    case 'T':
        if (db.phase == DB_LOADING && db.nTally < DB_MAXTALLY) {
            dbTally_t *t = &db.tally[db.nTally++];
            DB_Field(&p, t->label, sizeof(t->label));
            t->xp = DB_IntField(&p);
        }
        break;
    case 'U':
        if (db.phase == DB_LOADING && db.nCards < DB_MAXCARD) {
            dbCard_t *c = &db.cards[db.nCards++];
            DB_Field(&p, c->kind, sizeof(c->kind));
            DB_Field(&p, c->pic, sizeof(c->pic));
            DB_Field(&p, c->name, sizeof(c->name));
            Q_strupr(c->name);
            DB_Field(&p, c->desc, sizeof(c->desc));
            {
                int n = (int)strlen(c->desc);
                while (n > 0 && (c->desc[n - 1] == '\n' || c->desc[n - 1] == '\r')) {
                    c->desc[--n] = 0;
                }
            }
        }
        break;
    case 'N':
        db.chalTotal = DB_IntField(&p);
        break;
    case 'C':
        if (db.phase == DB_LOADING && db.nChal < DB_MAXCHAL) {
            dbChal_t *ch = &db.chal[db.nChal++];
            int       n;
            DB_Field(&p, ch->title, sizeof(ch->title));
            DB_Field(&p, ch->desc, sizeof(ch->desc));
            n = (int)strlen(ch->desc);
            while (n > 0 && (ch->desc[n - 1] == '\n' || ch->desc[n - 1] == '\r')) {
                ch->desc[--n] = 0;
            }
            Q_strupr(ch->title);
        }
        break;
    case 'M':
        db.more = DB_IntField(&p);
        break;
    case 'W': // the server takes "Continue" (sent before G): seconds it holds the map for everybody, seconds a reader can add
        db.waitOn = 1;
        db.holdS  = DB_IntField(&p);
        break;
    case 'S': // own state as the server has it, players ready, players, seconds left (0 = the usual time still runs)
        db.srvOwn   = DB_IntField(&p);
        db.srvReady = DB_IntField(&p);
        db.srvTotal = DB_IntField(&p);
        db.srvLeft  = DB_IntField(&p);
        db.srvLeftT = cg.time;
        break;
    case 'G':
        if (db.phase == DB_LOADING) {
            DB_Start();
        }
        break;
    case 'X':
        db.phase = DB_OFF;
        break;
    default:
        break;
    }
    return qtrue;
}

// ---------------------------------------------------------------------------------------------- rank table
static const dbRank_t *DB_Rank(int rank)
{
    int i;
    for (i = 0; i < db.nRanks; i++) {
        if (db.ranks[i].rank == rank) {
            return &db.ranks[i];
        }
    }
    return NULL;
}

static int DB_Floor(int rank)
{
    const dbRank_t *r = DB_Rank(rank);
    return r ? r->floor : 0;
}

// ceil of a bracket: the next rank's floor, or -1 at the top rank (the bar reads full)
static int DB_Ceil(int rank)
{
    const dbRank_t *r = DB_Rank(rank + 1);
    return r ? r->floor : -1;
}

static const char *DB_RankName(int rank)
{
    const dbRank_t *r = DB_Rank(rank);
    return r ? r->name : "";
}

// ---------------------------------------------------------------------------------------------- sound
// Levels (measured in an unmuted capture, s_volume 0.9, quiet bed - docs/proposals/debrief2_2026-11-03/tools/audio_levels.py):
// CHAN_MENU / CHAN_LOCAL take the 2D path (volume applies); the other channels the 3D path at the listener, where these
// cues came out at fixed levels whatever the volume. Ping (3D) ~-9.5 dBFS, typewriter (2D, 0.45 x alias 1.8) ~-11, stamp
// knock (2D, 3.5) ~-15, paper (2D, 0.6) ~-15: the promotion leads, nothing clips.
static void DB_Sound(const char *alias, float vol, int chan)
{
    AliasListNode_t *node = NULL;
    const char      *name;
    sfxHandle_t      h;

    if (!cg.snap) {
        return;
    }
    if (s_dbDebug && s_dbDebug->integer) {
        cgi.Printf("^~^~^ DB2 snd t=%d %s x%.2f\n", cg.time, alias, vol);
    }
    name = cgi.Alias_FindRandom(alias, &node);
    if (name && node) {
        h = cgi.S_RegisterSound(name, node->streamed);
        cgi.S_StartSound(NULL, cg.snap->ps.clientNum, chan, h, node->volume * vol, -1.0f, 1.0f, -1.0f, node->streamed);
        return;
    }
    // a plain sound file (stock menu / item sounds have no alias)
    if (Q_stricmpn(alias, "sound/", 6)) {
        // an alias this map does not cache (the coop typewriter keys are ubersound aliases with a maps filter): its file
        char path[MAX_QPATH];
        Com_sprintf(path, sizeof(path), !Q_stricmp(alias, "coop_rankup_cine") ? "sound/coop/%s.wav" : "sound/items/%s.wav", alias);
        h = cgi.S_RegisterSound(path, qfalse);
        cgi.S_StartSound(NULL, cg.snap->ps.clientNum, chan, h, vol * (!Q_stricmp(alias, "coop_rankup_cine") ? 1.4f : 1.8f), -1.0f, 1.0f, -1.0f, qfalse); // the alias volume (ubersound)
        return;
    }
    h = cgi.S_RegisterSound(alias, qfalse);
    cgi.S_StartSound(NULL, cg.snap->ps.clientNum, chan, h, vol, -1.0f, 1.0f, -1.0f, qfalse);
}

static void DB_TypeKey(void)
{
    static const char *keys[] = {"coop_type_key1", "coop_type_key2", "coop_type_key3", "coop_type_key4", "coop_type_key5", "coop_type_key6"};
    DB_Sound(keys[rand() % 6], 0.45f, CHAN_MENU);
}

// ---------------------------------------------------------------------------------------------- phases
static void DB_Phase(int ph)
{
    db.phase  = ph;
    db.phaseT = cg.time;
    if (s_dbDebug && s_dbDebug->integer) {
        cgi.Printf("^~^~^ DB2 phase %d t=%d rank=%d xp=%.0f card=%d\n", ph, cg.time, db.curRank, db.shownXP, db.card);
    }
}

// set up the fill of the bracket db.curRank, from db.shownXP toward the final total
static qboolean DB_NextSegment(void)
{
    int   floor = DB_Floor(db.curRank), ceil = DB_Ceil(db.curRank);
    float to    = (float)db.xpTo;
    float frac;

    if (db.shownXP < floor) {
        db.shownXP = (float)floor;
    }
    if (ceil > 0 && to > ceil) {
        to = (float)ceil;
    }
    if (to <= db.shownXP + 0.5f) {
        return qfalse;
    }
    db.segFrom = db.shownXP;
    db.segTo   = to;
    frac       = (ceil > floor) ? (to - db.shownXP) / (float)(ceil - floor) : 1.0f;
    // a full bracket takes ~1.9 s, a sliver at least 0.7 s: slow enough to watch, never a crawl
    db.segDur = 700 + (int)(1200.0f * frac);
    // many promotions in one mission: the whole bar stays within ~6.5 s so the unlock cards still get their turn
    if (db.rank1 - db.rank0 >= 3) {
        db.segDur = (int)(db.segDur * 0.55f);
    }
    DB_Phase(DB_FILL);
    return qtrue;
}

// [bug-13529, user 2026-12-20 "challenges don't stay up long enough"] a finished page of n challenges stays up long enough
// to be READ: each line is a name and what it took. 2 s + 1.5 s a line (one 3.5 s, six 11 s), was 2.2 s for any number.
// debrief2.scr::db2_send counts the same time for the server's hold
static float DB_ChalHold(int n)
{
    return 2.0f + 1.5f * (float)(n > DB_CHAL_PAGE ? DB_CHAL_PAGE : n);
}

// lines on page p
static int DB_OnPage(int p)
{
    return (p >= 0 && p < db.nPages) ? db.pageFirst[p + 1] - db.pageFirst[p] : 0;
}

static void DB_Start(void)
{
    int i;

    DB_Media();
    DB_Layout();
    s_dbFlip = 0;
    db.t0         = cg.time;
    db.curRank    = db.rank0;
    db.shownXP    = (float)db.xpFrom;
    db.flashT     = 0;
    db.stampT     = 0;
    db.tallyShown = 0;
    db.card       = 0;
    db.skipArmed  = 0;
    db.promoted   = 0;
    {
        // the server holds the map at most 50 s (xp.scr::xp_summary): when the whole sequence would run longer, the
        // card and challenge-page holds shrink (to no less than half) so the finished sheet is still seen before the load
        int   ups    = db.rank1 - db.rank0, pages = db.nPages, cards = db.nCards + (db.more > 0 ? 1 : 0);
        float fixed, budget, want, k;

        // two pages (12 lines) are typed and held as ever; more of them share the time the server gives (it does not grow
        // with them), a player who wants to read turns the pages himself
        db.lineMs = db.nChal > 12 ? 4200 / db.nChal : 350;
        fixed     = 0.65f + (ups == 0 ? 2.5f : (ups == 1 ? 4.5f : 6.5f)) + db.nTally * 0.3f + 1.0f + db.nChal * db.lineMs * 0.001f
                    + pages * 0.75f + cards * 0.75f + 3.0f;
        budget    = 41.0f;
        if (db.nChal > 12 && db.holdS > 0 && db.holdS - 4 < budget) {
            budget = (float)(db.holdS - 4);
        }
        budget -= fixed; // at a 40 s hold the next map's intermission screen came up ~36 s in (measured): finish ~9 s early
        want = cards * 2.3f;
        for (i = 0; i < pages; i++) {
            want += DB_ChalHold(DB_OnPage(i));
        }
        k = (want > 0.0f && budget < want) ? budget / want : 1.0f;
        if (k < 0.2f) {
            k = 0.2f;
        }
        db.chalHold = (int)(1000 * (k < 0.5f && db.nChal <= 12 ? 0.5f : k));
        db.cardHold = (int)(2300 * (k < 0.5f ? 0.5f : k));
    }
    for (i = 0; i < db.nCards; i++) {
        dbCard_t *c = &db.cards[i];
        int       w, h;
        c->h      = c->pic[0] ? cgi.R_RegisterShaderNoMip(c->pic) : 0;
        w         = c->h ? cgi.R_GetShaderWidth(c->h) : 0;
        h         = c->h ? cgi.R_GetShaderHeight(c->h) : 0;
        c->aspect = (w > 0 && h > 0) ? (float)w / (float)h : 2.0f;
    }
    DB_Phase(DB_IN);
    DB_Sound("sound/items/Item_PaperPU_02.wav", 0.6f, CHAN_LOCAL);
}

static void DB_Promote(void)
{
    if (db.curRank < db.rank1) {
        db.curRank++;
    }
    db.flashT   = cg.time;
    db.stampT   = cg.time;
    db.stampSndAt = cg.time + 170;
    db.promoted = 1;
    // the rank-up ping (sound/coop/coop_rankup_cine.wav, the M1 ping with its tail reversed), at its alias level
    DB_Sound("coop_rankup_cine", 1.0f, CHAN_ANNOUNCER);
}

static void DB_FinishBar(void)
{
    // skip: every bracket at once, one promotion moment if any rank was crossed on the way
    qboolean crossed = (db.curRank < db.rank1);
    db.curRank       = db.rank1;
    db.shownXP       = (float)db.xpTo;
    if (crossed) {
        db.flashT   = cg.time;
        db.stampT   = cg.time;
        db.stampSndAt = cg.time + 170;
        db.promoted = 1;
        DB_Sound("coop_rankup_cine", 1.0f, CHAN_ANNOUNCER);
    }
    DB_Phase(DB_TALLY);
}

// this frame's new presses: 1 = USE, 2 = JUMP. *flip = a page turn from the strafe keys / the left stick (-1, 1, 0)
static int DB_Pressed(int *flip)
{
    usercmd_t cmd;
    int       down = 0, side = 0;

    *flip = 0;
    if (cgi.GetUserCmd(cgi.GetCurrentCmdNumber(), &cmd)) {
        down = ((cmd.buttons & BUTTON_USE) ? 1 : 0) | (cmd.upmove > 0 ? 2 : 0);
        side = cmd.rightmove > 20 ? 1 : (cmd.rightmove < -20 ? -1 : 0);
    }
    // edge only, and armed only after everything was released once (a key held through the mission end is neither a skip
    // nor a page turn)
    if (!side) {
        db.flipArmed = 1;
        db.flipHeld  = 0;
    } else if (db.flipArmed && db.flipHeld != side) {
        db.flipHeld = side;
        *flip       = side;
    }
    if (!down) {
        db.skipArmed = 1;
        db.skipHeld  = 0;
        return 0;
    }
    if (!db.skipArmed || db.skipHeld) {
        return 0;
    }
    db.skipHeld = 1;
    if (s_dbDebug && s_dbDebug->integer) {
        cgi.Printf("^~^~^ DB2 skip t=%d phase=%d card=%d use=%d jump=%d\n", cg.time, db.phase, db.card, down & 1, (down & 2) ? 1 : 0);
    }
    return down;
}

// pages can be turned: from the challenge sheet on
static qboolean DB_CanFlip(void)
{
    return (db.nPages > 0 && (db.phase == DB_CHAL || db.phase == DB_CARDS || db.phase == DB_SUMMARY)) ? qtrue : qfalse;
}

// Raw key events (CG_CheckCaptureKey): arrow keys, d-pad and mouse wheel turn pages whatever they are bound to, and their
// binds stay quiet meanwhile. A release is taken only when its press was.
qboolean CG_CoopDebriefKey(int key, qboolean down)
{
    int dir = 0;

    if (key == K_LEFTARROW || key == K_PAD0_DPAD_LEFT || key == K_MWHEELUP) {
        dir = -1;
    } else if (key == K_RIGHTARROW || key == K_PAD0_DPAD_RIGHT || key == K_MWHEELDOWN) {
        dir = 1;
    }
    if (!dir) {
        return qfalse;
    }
    if (!down) {
        if (s_dbKeyHeld != key) {
            return qfalse;
        }
        s_dbKeyHeld = 0;
        return qtrue;
    }
    if (!DB_CanFlip()) {
        return qfalse;
    }
    if (s_dbKeyHeld == key && cg.time - s_dbKeyT < 400 && cg.time >= s_dbKeyT) {
        return qtrue; // the keyboard's own repeat: a held arrow turns a page every 0.4 s, not thirty a second
    }
    s_dbKeyHeld = key;
    s_dbKeyT    = cg.time;
    s_dbFlip    = dir;
    return qtrue;
}

#define DB_CARD_IN   420
#define DB_CARD_HOLD db.cardHold
#define DB_CARD_OUT  320

// bring up page p of the challenge sheet; dir = the side it comes from. A page the player turned to is complete at once
static void DB_ShowPage(int p, int dir)
{
    db.chalPage  = p;
    db.chalDir   = dir;
    db.chalT     = cg.time;
    db.chalOut   = 0;
    db.chalShown = db.manual ? DB_OnPage(p) : 0;
    if (db.phase != DB_CHAL) {
        DB_Phase(DB_CHAL);
    }
    if (s_dbDebug && s_dbDebug->integer) {
        cgi.Printf("^~^~^ DB2 page %d/%d t=%d manual=%d\n", p + 1, db.nPages, cg.time, db.manual);
    }
    DB_Sound((p & 1) ? "sound/items/Item_PaperPU_03.wav" : "sound/items/Item_PaperPU_02.wav", 0.6f, CHAN_LOCAL);
}

// past the challenge sheet: the unlock cards that were not shown yet, then the finished sheet
static void DB_LeaveChal(void)
{
    if (!db.cardsDone && (db.nCards > 0 || db.more > 0)) {
        db.cardT   = cg.time;
        db.cardOut = 0;
        DB_Phase(DB_CARDS);
        DB_Sound("sound/items/Item_PaperPU_01.wav", 0.6f, CHAN_LOCAL);
    } else {
        DB_Phase(DB_SUMMARY);
    }
}

static void DB_Flip(int dir)
{
    if (!DB_CanFlip()) {
        return;
    }
    if (db.phase == DB_CARDS && dir > 0) {
        if (!db.cardOut) {
            db.cardOut = cg.time; // forward among the cards = the next card
        }
        return;
    }
    db.manual = 1;
    if (db.phase == DB_CHAL) {
        if (dir > 0) {
            if (db.chalPage + 1 < db.nPages) {
                DB_ShowPage(db.chalPage + 1, 1);
            } else {
                DB_LeaveChal();
            }
        } else if (db.chalPage > 0) {
            DB_ShowPage(db.chalPage - 1, -1);
        } else {
            DB_Phase(DB_SUMMARY);
        }
    } else {
        DB_ShowPage(dir > 0 ? 0 : db.nPages - 1, dir);
    }
}

// tell the server "turning pages" (1) / "Continue" (2) until its op S shows it
static void DB_Report(void)
{
    int want = db.ready ? 2 : (db.manual ? 1 : 0);

    if (!db.waitOn || want <= db.srvOwn || cg.demoPlayback) {
        return;
    }
    if (db.sentAt && cg.time - db.sentAt < 1250) {
        return;
    }
    db.sentAt = cg.time;
    cgi.SendClientCommand(va("coopdebrief %d", want));
    if (s_dbDebug && s_dbDebug->integer) {
        cgi.Printf("^~^~^ DB2 report %d t=%d\n", want, cg.time);
    }
}

static void DB_Tick(void)
{
    int      t = cg.time - db.phaseT, flip;
    int      press = DB_Pressed(&flip);
    qboolean skip  = press ? qtrue : qfalse;

    if (s_dbFlip) {
        flip     = s_dbFlip;
        s_dbFlip = 0;
    }
    if (flip) {
        DB_Flip(flip);
        t = cg.time - db.phaseT;
    }
    DB_Report();

    if (db.stampSndAt && cg.time >= db.stampSndAt) {
        // stock foley (Pak3): the short wooden knock of a door shutting - the rubber stamp meeting the desk (fs_wood_land_01
        // came out 16 dB under the ping whatever its volume: the engine plays sound/characters/ footsteps lower)
        db.stampSndAt = 0;
        DB_Sound("sound/mechanics/DoorWoodClose_03.wav", 3.5f, CHAN_LOCAL); // this file mixes ~15 dB under its sample peak (measured): 3.5 lands it at ~-15 dBFS
    }

    switch (db.phase) {
    case DB_IN:
        if (t >= 650 || skip) {
            if (!DB_NextSegment()) {
                DB_Phase(DB_TALLY);
            }
        }
        break;
    case DB_FILL:
        if (skip) {
            DB_FinishBar();
            break;
        }
        {
            float k = (float)t / (float)db.segDur;
            if (k > 1.0f) {
                k = 1.0f;
            }
            k          = 1.0f - (1.0f - k) * (1.0f - k) * (1.0f - k); // ease out: fast start, settles on the value
            db.shownXP = db.segFrom + (db.segTo - db.segFrom) * k;
            if (t >= db.segDur) {
                int ceil = DB_Ceil(db.curRank);
                db.shownXP = db.segTo;
                if (ceil > 0 && db.shownXP >= ceil && db.curRank < db.rank1) {
                    DB_Promote();
                    DB_Phase(DB_RANKUP);
                } else {
                    DB_Phase(DB_TALLY);
                }
            }
        }
        break;
    case DB_RANKUP:
        if (skip) {
            DB_FinishBar();
            break;
        }
        if (t >= (db.rank1 - db.rank0 >= 3 ? 750 : 1250)) {
            if (!DB_NextSegment()) {
                DB_Phase(DB_TALLY);
            }
        }
        break;
    case DB_TALLY:
        if (skip) {
            // every line at once, and straight on to the cards
            db.tallyShown = db.nTally;
            db.phaseT     = cg.time - (250 + db.nTally * 300 + 700);
            t             = cg.time - db.phaseT;
        }
        if (db.tallyShown < db.nTally && t >= 250 + db.tallyShown * 300) {
            db.tallyShown++;
            DB_TypeKey();
        }
        if (db.tallyShown >= db.nTally && t >= 250 + db.nTally * 300 + 700) {
            if (db.nPages > 0) {
                DB_ShowPage(0, 1);
            } else {
                DB_LeaveChal();
            }
        }
        break;
    case DB_CHAL: {
        // the CHALLENGES COMPLETED sheet: one line typed in every 0.35 s, a complete page holds DB_ChalHold, then the
        // next one slides in. Skip: an unfinished page completes at once, a complete page leaves. Once the player has
        // turned a page himself nothing leaves by itself, and skip closes the sheet.
        int onPage = DB_OnPage(db.chalPage), ct = cg.time - db.chalT;
        if (db.manual) {
            if (skip) {
                DB_LeaveChal();
            }
            break;
        }
        if (skip && !db.chalOut) {
            if (db.chalShown < onPage) {
                db.chalShown = onPage;
                db.chalT     = cg.time - (420 + onPage * db.lineMs);
                ct           = cg.time - db.chalT;
            } else {
                db.chalOut = cg.time;
            }
        }
        if (!db.chalOut && db.chalShown < onPage && ct >= 420 + db.chalShown * db.lineMs) {
            db.chalShown++;
            DB_TypeKey();
        }
        if (!db.chalOut && db.chalShown >= onPage && ct >= 420 + onPage * db.lineMs + (int)(db.chalHold * DB_ChalHold(onPage))) {
            db.chalOut = cg.time;
        }
        if (db.chalOut && cg.time - db.chalOut >= 320) {
            if (db.chalPage + 1 < db.nPages) {
                DB_ShowPage(db.chalPage + 1, 1);
            } else {
                DB_LeaveChal();
            }
        }
        break;
    }
    case DB_CARDS: {
        int n  = db.nCards + (db.more > 0 ? 1 : 0);
        int ct = cg.time - db.cardT;
        if (skip && !db.cardOut && ct > 150) {
            db.cardOut = cg.time;
        }
        if (!db.cardOut && ct >= DB_CARD_IN + DB_CARD_HOLD) {
            db.cardOut = cg.time;
        }
        if (db.cardOut && cg.time - db.cardOut >= DB_CARD_OUT) {
            db.card++;
            if (s_dbDebug && s_dbDebug->integer) {
                cgi.Printf("^~^~^ DB2 card %d/%d t=%d\n", db.card + 1, n, cg.time);
            }
            if (db.card >= n) {
                db.cardsDone = 1;
                DB_Phase(DB_SUMMARY);
            } else {
                db.cardT   = cg.time;
                db.cardOut = 0;
                DB_Sound((db.card & 1) ? "sound/items/Item_PaperPU_03.wav" : "sound/items/Item_PaperPU_01.wav", 0.6f, CHAN_LOCAL);
            }
        }
        break;
    }
    case DB_SUMMARY:
        // USE on the finished sheet = Continue: the squad moves on when everybody has said so (t: not the press that
        // closed the sheet before)
        if ((press & 1) && db.waitOn && !db.ready && t > 200) {
            db.ready  = 1;
            db.sentAt = 0;
            DB_TypeKey();
        }
        break;
    default:
        break;
    }
}

// ---------------------------------------------------------------------------------------------- drawing
static float s_u, s_W, s_H;

static void DB_Col(float r, float g, float b, float a)
{
    vec4_t c;
    c[0] = r;
    c[1] = g;
    c[2] = b;
    c[3] = a;
    cgi.R_SetColor(c);
}

static void DB_Box(float x, float y, float w, float h, float r, float g, float b, float a)
{
    DB_Col(r, g, b, a);
    cgi.R_DrawBox(x, y, w, h);
}

static void DB_Pic(float x, float y, float w, float h, qhandle_t sh, float a)
{
    if (!sh || w < 1.0f || h < 1.0f) {
        return;
    }
    DB_Col(1, 1, 1, a);
    cgi.R_DrawStretchPic(x, y, w, h, 0, 0, 1, 1, sh);
}

static float DB_TextW(fontheader_t *f, const char *s, float px)
{
    if (!f || !f->sgl[0] || f->sgl[0]->height <= 0) {
        return 0;
    }
    if (f == s_fType) {
        px *= 1.55f; // same scale DB_Text draws the typewriter face at
    }
    return (float)cgi.UI_FontStringWidth(f, s, -1) * px / f->sgl[0]->height;
}

// text with its cap height ~ px, drawn at a PIXEL position; align 0 left, 1 centre, 2 right
static void DB_Text(fontheader_t *f, const char *s, float x, float y, float px, int align, const float *rgba, float shadow)
{
    vec2_t sc;
    float  w;
    vec4_t c;

    if (!f || !f->sgl[0] || f->sgl[0]->height <= 0 || !s || !s[0]) {
        return;
    }
    if (f == s_fType) {
        px *= 1.55f;
    }
    sc[0] = sc[1] = px / f->sgl[0]->height;
    w             = DB_TextW(f, s, px);
    if (align == 1) {
        x -= w * 0.5f;
    } else if (align == 2) {
        x -= w;
    }
    x = (float)(int)(x + 0.5f);
    y = (float)(int)(y + 0.5f);
    if (shadow > 0) {
        c[0] = c[1] = c[2] = 0;
        c[3]               = rgba[3] * shadow;
        cgi.R_SetColor(c);
        cgi.R_DrawString(f, s, (x + 1.0f + s_u) / sc[0], (y + 1.0f + s_u) / sc[1], -1, sc);
    }
    cgi.R_SetColor(rgba);
    cgi.R_DrawString(f, s, x / sc[0], y / sc[1], -1, sc);
    if (f == s_fType) {
        // a typewriter's double strike: the thin courier strokes read as typed ink, not as hairlines
        float d = s_u > 0.75f ? (float)(int)(s_u + 0.5f) : 1.0f;
        cgi.R_DrawString(f, s, (x + d * 0.6f) / sc[0], y / sc[1], -1, sc);
    }
}

static void DB_Commas(int v, char *out, int size)
{
    char raw[24];
    int  n, i, j = 0, lead;

    Com_sprintf(raw, sizeof(raw), "%d", v < 0 ? -v : v);
    n    = (int)strlen(raw);
    lead = n % 3;
    if (v < 0 && j < size - 1) {
        out[j++] = '-';
    }
    for (i = 0; i < n && j < size - 1; i++) {
        if (i && ((i - lead) % 3) == 0 && j < size - 1) {
            out[j++] = ',';
        }
        out[j++] = raw[i];
    }
    out[j] = 0;
}

static float DB_Ease(float k)
{
    if (k <= 0) {
        return 0;
    }
    if (k >= 1) {
        return 1;
    }
    return 1.0f - (1.0f - k) * (1.0f - k) * (1.0f - k);
}

// an image fitted into a box keeping its aspect (never stretched)
static void DB_PicFit(float x, float y, float w, float h, qhandle_t sh, float aspect, float a)
{
    float dw = w, dh = w / aspect;
    if (dh > h) {
        dh = h;
        dw = h * aspect;
    }
    DB_Pic(x + (w - dw) * 0.5f, y + (h - dh) * 0.5f, dw, dh, sh, a);
}

// paper with a double inked border, tiled at a fixed texel density so it never stretches
static void DB_Paper(float x, float y, float w, float h, float a)
{
    float tile = 512.0f * s_u;
    DB_Pic(x - 18 * s_u, y - 10 * s_u, w + 36 * s_u, h + 40 * s_u, s_hShadow, 0.8f * a);
    DB_Col(1, 1, 1, a);
    cgi.R_DrawStretchPic(x, y, w, h, 0, 0, w / tile, h / tile, s_hPaper);
    {
        float i = 14 * s_u, t = (float)(int)(2 * s_u + 0.5f), t2 = (float)(int)(1 * s_u + 0.5f);
        float ink[3] = {0.20f, 0.16f, 0.11f};
        if (t < 1) t = 1;
        if (t2 < 1) t2 = 1;
        DB_Box(x + i, y + i, w - 2 * i, t, ink[0], ink[1], ink[2], 0.75f * a);
        DB_Box(x + i, y + h - i - t, w - 2 * i, t, ink[0], ink[1], ink[2], 0.75f * a);
        DB_Box(x + i, y + i, t, h - 2 * i, ink[0], ink[1], ink[2], 0.75f * a);
        DB_Box(x + w - i - t, y + i, t, h - 2 * i, ink[0], ink[1], ink[2], 0.75f * a);
        i += 6 * s_u;
        DB_Box(x + i, y + i, w - 2 * i, t2, ink[0], ink[1], ink[2], 0.45f * a);
        DB_Box(x + i, y + h - i - t2, w - 2 * i, t2, ink[0], ink[1], ink[2], 0.45f * a);
        DB_Box(x + i, y + i, t2, h - 2 * i, ink[0], ink[1], ink[2], 0.45f * a);
        DB_Box(x + w - i - t2, y + i, t2, h - 2 * i, ink[0], ink[1], ink[2], 0.45f * a);
    }
}

static const float INK[4]   = {0.16f, 0.13f, 0.09f, 1.0f};
static const float INK2[4]  = {0.33f, 0.28f, 0.21f, 1.0f};
static const float RED[4]   = {0.58f, 0.10f, 0.08f, 1.0f};
static const float BRASS[4] = {0.98f, 0.84f, 0.48f, 1.0f};
static const float CREAM[4] = {0.96f, 0.93f, 0.85f, 1.0f};

static void DB_A(float *dst, const float *src, float a)
{
    dst[0] = src[0];
    dst[1] = src[1];
    dst[2] = src[2];
    dst[3] = src[3] * a;
}

static void DB_DrawSheet(float px, float py, float pw, float ph, float a)
{
    float  u = s_u, c[4], x, y, bw, bx, by, bh, frac;
    char   b1[48], b2[48], line[160];
    int    floor, ceil, i;
    float  flash = 0.0f;

    DB_Paper(px, py, pw, ph, a);
    x = px + 44 * u;
    y = py + 34 * u;

    // ---- header: the form line, typed
    DB_A(c, INK2, a * 0.85f);
    DB_Text(s_fType, "WAR DEPARTMENT  -  SERVICE RECORD  -  W.D., A.G.O. FORM 20", x, y, 15 * u, 0, c, 0);
    if (db.hardcore) {
        DB_A(c, RED, a);
        DB_Text(s_fType, "HARDCORE", px + pw - 44 * u, y, 15 * u, 2, c, 0);
    }
    DB_Box(x, y + 26 * u, pw - 88 * u, (float)(int)(1.5f * u + 0.5f), INK[0], INK[1], INK[2], 0.6f * a);

    // ---- title, mission, XP earned
    DB_A(c, INK, a);
    DB_Text(s_fHead, "MISSION DEBRIEF", x, y + 44 * u, 40 * u, 0, c, 0);
    DB_A(c, INK2, a);
    DB_Text(s_fType, db.mission, x, y + 96 * u, 20 * u, 0, c, 0);
    {
        int earned = (int)(db.shownXP - (float)db.xpFrom + 0.5f);
        if (earned < 0) {
            earned = 0;
        }
        DB_Commas(earned, b1, sizeof(b1));
        Com_sprintf(line, sizeof(line), "+%s XP", b1);
        DB_A(c, INK, a);
        DB_Text(s_fHead, line, px + pw - 44 * u, y + 44 * u, 40 * u, 2, c, 0);
        DB_A(c, INK2, a);
        DB_Text(s_fType, "EARNED THIS MISSION", px + pw - 44 * u, y + 96 * u, 15 * u, 2, c, 0);
    }

    // ---- rank block
    by = py + 196 * u;
    if (db.flashT) {
        float k = (cg.time - db.flashT) / 900.0f;
        if (k < 1.0f) {
            flash = 1.0f - k;
        }
    }
    {
        float isz = 176 * u, ix = x - 4 * u, iy = by - 6 * u, pop = 1.0f;
        if (flash > 0) {
            pop = 1.0f + 0.22f * flash * flash;
            DB_Col(1.0f, 0.86f, 0.5f, 0.85f * flash * a);
            cgi.R_DrawStretchPic(ix - 70 * u, iy - 70 * u, isz + 140 * u, isz + 140 * u, 0, 0, 1, 1, s_hGlow);
        }
        DB_Pic(ix + isz * 0.5f * (1 - pop), iy + isz * 0.5f * (1 - pop), isz * pop, isz * pop, DB_Insignia(db.curRank), a);
    }
    bx = x + 200 * u;
    bw = pw - (bx - px) - 150 * u;
    bh = 30 * u;
    DB_A(c, INK2, a);
    DB_Text(s_fType, "GRADE", bx, by + 8 * u, 14 * u, 0, c, 0);
    DB_A(c, INK, a);
    DB_Text(s_fHead, DB_RankName(db.curRank), bx, by + 36 * u, 32 * u, 0, c, 0);

    floor = DB_Floor(db.curRank);
    ceil  = DB_Ceil(db.curRank);
    frac  = (ceil > floor) ? (db.shownXP - floor) / (float)(ceil - floor) : 1.0f;
    if (frac < 0) frac = 0;
    if (frac > 1) frac = 1;
    if (db.phase == DB_RANKUP) {
        // the bar was full at the moment of promotion: under the new insignia it drains back to empty, then the
        // overflow fills the new bracket (a bar left full there read as "this rank is maxed")
        float k = (cg.time - db.phaseT) / 380.0f;
        frac    = k >= 1.0f ? 0.0f : 1.0f - k * k;
    }
    {
        float ty = by + 94 * u, fw = bw * frac;
        // recessed track with an inked frame, brass fill, ten ruled segments, a bright leading edge
        DB_Box(bx - 3 * u, ty - 3 * u, bw + 6 * u, bh + 6 * u, INK[0], INK[1], INK[2], 0.85f * a);
        DB_Pic(bx, ty, bw, bh, s_hTrack, a);
        if (fw >= 1.0f) {
            DB_Col(1, 1, 1, a);
            cgi.R_DrawStretchPic(bx, ty, fw, bh, 0, 0, 1, 1, s_hFill);
        }
        for (i = 1; i < 10; i++) {
            float tx = bx + bw * i / 10.0f;
            DB_Box((float)(int)tx, ty, (float)(int)(2 * u + 0.5f) > 1 ? (float)(int)(2 * u + 0.5f) : 1.0f, bh, 0.10f, 0.08f, 0.05f, 0.55f * a);
        }
        if (fw >= 1.0f && frac < 1.0f && (db.phase == DB_FILL)) {
            DB_Col(1.0f, 0.9f, 0.6f, 0.9f * a);
            cgi.R_DrawStretchPic(bx + fw - 26 * u, ty - 22 * u, 52 * u, bh + 44 * u, 0, 0, 1, 1, s_hGlow);
        }
        if (flash > 0) {
            DB_Box(bx, ty, bw, bh, 1.0f, 0.95f, 0.75f, 0.7f * flash * a); // a flat flash (a shaderless pic is not white in every renderer)
        }
        // numbers under the bar
        if (ceil > 0) {
            DB_Commas((int)(db.shownXP + 0.5f), b1, sizeof(b1));
            DB_Commas(ceil, b2, sizeof(b2));
            Com_sprintf(line, sizeof(line), "%s / %s XP", b1, b2);
        } else {
            DB_Commas((int)(db.shownXP + 0.5f), b1, sizeof(b1));
            Com_sprintf(line, sizeof(line), "%s XP  -  HIGHEST GRADE", b1);
        }
        DB_A(c, INK2, a);
        DB_Text(s_fType, line, bx, ty + bh + 14 * u, 17 * u, 0, c, 0);
        if (ceil > 0 && DB_Rank(db.curRank + 1)) {
            float nsz = 74 * u;
            Com_sprintf(line, sizeof(line), "NEXT: %s", DB_RankName(db.curRank + 1));
            DB_Text(s_fType, line, bx + bw, ty + bh + 14 * u, 17 * u, 2, c, 0);
            DB_Pic(bx + bw + 30 * u, ty + bh * 0.5f - nsz * 0.5f, nsz, nsz, DB_Insignia(db.curRank + 1), 0.55f * a);
        }
    }
    // the PROMOTED stamp thumps down on the sheet and stays
    if (db.stampT) {
        float k = (cg.time - db.stampT) / 170.0f, sc, sw = 300 * u, sh = 103 * u, sx, sy;
        if (k > 1) k = 1;
        sc = 1.0f + 0.35f * (1.0f - k) * (1.0f - k);
        sx = px + pw - 70 * u - sw;
        sy = py + 166 * u;
        {
            // the thump grows round the stamp's centre: never past the sheet's inner border, never up onto the XP total
            // (it sat over "+1,300 XP" and hung off the right edge at the first frame of every promotion)
            float cxs = sx + sw * 0.5f, cys = sy + sh * 0.5f;
            float hw  = cxs - (px + 24 * u) < (px + pw - 24 * u) - cxs ? cxs - (px + 24 * u) : (px + pw - 24 * u) - cxs;
            float hh  = cys - (py + 158 * u);
            if (sc * sw * 0.5f > hw) sc = hw / (sw * 0.5f);
            if (sc * sh * 0.5f > hh) sc = hh / (sh * 0.5f);
            if (sc < 1.0f) sc = 1.0f;
        }
        DB_Pic(sx + sw * 0.5f * (1 - sc), sy + sh * 0.5f * (1 - sc), sw * sc, sh * sc, s_hStamp, a * (0.25f + 0.75f * k));
    }

    // ---- citations (the old category tally), typed in one by one
    y = py + 380 * u;
    DB_A(c, INK2, a);
    DB_Text(s_fType, "CITATIONS", x, y, 15 * u, 0, c, 0);
    if (db.chalTotal > 0 && (db.phase == DB_CARDS || db.phase == DB_SUMMARY)) {
        Com_sprintf(line, sizeof(line), db.chalTotal == 1 ? "1 CHALLENGE COMPLETED" : "%d CHALLENGES COMPLETED", db.chalTotal);
        DB_A(c, RED, a);
        DB_Text(s_fType, line, px + pw - 44 * u, y, 15 * u, 2, c, 0);
    }
    DB_Box(x, y + 24 * u, pw - 88 * u, (float)(int)(1 * u + 0.5f) > 1 ? (float)(int)(1 * u + 0.5f) : 1.0f, INK[0], INK[1], INK[2], 0.35f * a);
    for (i = 0; i < db.tallyShown && i < db.nTally; i++) {
        float colw = (pw - 88 * u - 60 * u) * 0.5f;
        float tx = x + (i % 2) * (colw + 60 * u), tyy = y + 42 * u + (i / 2) * 44 * u;
        char  dots[96];
        float lw, vw, dw;
        int   nd;
        DB_Commas(db.tally[i].xp, b1, sizeof(b1));
        Com_sprintf(b2, sizeof(b2), "+%s XP", b1);
        DB_A(c, INK, a);
        DB_Text(s_fType, db.tally[i].label, tx, tyy, 20 * u, 0, c, 0);
        DB_Text(s_fType, b2, tx + colw, tyy, 20 * u, 2, c, 0);
        lw = DB_TextW(s_fType, db.tally[i].label, 20 * u);
        vw = DB_TextW(s_fType, b2, 20 * u);
        dw = DB_TextW(s_fType, ".", 20 * u);
        nd = dw > 0 ? (int)((colw - lw - vw - 24 * u) / dw) : 0;
        if (nd > 90) nd = 90;
        if (nd > 0) {
            memset(dots, '.', nd);
            dots[nd] = 0;
            // the leaders end a space short of the value, measured as drawn (a run of dots is wider than n single dots)
            while (nd > 0 && DB_TextW(s_fType, dots, 20 * u) > colw - lw - vw - 24 * u) {
                dots[--nd] = 0;
            }
            DB_A(c, INK2, a * 0.6f);
            DB_Text(s_fType, dots, tx + lw + 12 * u, tyy, 20 * u, 0, c, 0);
        }
    }

    // ---- footer: the strip of everything earned (summary), the skip hint
    y = py + ph - 118 * u;
    if (db.phase == DB_SUMMARY && (db.nCards || db.more)) {
        float k = DB_Ease((cg.time - db.phaseT) / 400.0f), tw = 128 * u, th = 62 * u, gap = 12 * u, tx;
        int   n = db.nCards;
        DB_A(c, INK2, a * k);
        DB_Text(s_fType, "ADDED TO YOUR KIT", x, y - 4 * u, 15 * u, 0, c, 0);
        tx = x;
        for (i = 0; i < n; i++) {
            DB_Box(tx, y + 22 * u, tw, th, 0.17f, 0.18f, 0.14f, 0.92f * a * k);
            DB_PicFit(tx + 6 * u, y + 26 * u, tw - 12 * u, th - 8 * u, db.cards[i].h, db.cards[i].aspect, a * k);
            tx += tw + gap;
        }
        if (db.more > 0) {
            Com_sprintf(line, sizeof(line), "+%d MORE", db.more);
            DB_A(c, INK, a * k);
            DB_Text(s_fType, line, tx + 6 * u, y + 22 * u + th * 0.5f - 10 * u, 20 * u, 0, c, 0);
        }
    }
}

static void DB_DrawCard(float a)
{
    int       n  = db.nCards + (db.more > 0 ? 1 : 0);
    float     u  = s_u, cw = 940 * u, ch = 540 * u, cx, cy, k, off = 0, al, c[4];
    int       ct = cg.time - db.cardT;
    char      line[64];

    if (db.card >= n) {
        return;
    }
    if (cw > s_W * 0.92f) {
        cw = s_W * 0.92f;
    }
    k = DB_Ease(ct / (float)DB_CARD_IN);
    if (db.cardOut) {
        float ko = (cg.time - db.cardOut) / (float)DB_CARD_OUT;
        if (ko > 1) ko = 1;
        off = -ko * ko * s_W * 0.35f;
        al  = 1.0f - ko;
    } else {
        off = (1.0f - k) * s_W * 0.55f;
        al  = k;
    }
    al *= a;
    cx = s_W * 0.5f - cw * 0.5f + off;
    cy = s_H * 0.5f - ch * 0.5f + 40 * u;
    // the sheet behind dims while a card is up
    DB_Box(0, 0, s_W, s_H, 0, 0, 0, 0.45f * a);
    DB_Paper(cx, cy, cw, ch, al);

    if (db.card < db.nCards) {
        dbCard_t *cd = &db.cards[db.card];
        float     plx = cx + 34 * u, ply = cy + 34 * u, plw = cw - 68 * u, plh = 300 * u;
        // the dark photo plate the picture sits on (the loot silhouettes are cream: they need a dark ground)
        DB_Box(plx, ply, plw, plh, 0.13f, 0.14f, 0.11f, 0.96f * al);
        DB_Box(plx, ply, plw, 3 * u, 0, 0, 0, 0.5f * al);
        DB_PicFit(plx + 30 * u, ply + 16 * u, plw - 60 * u, plh - 32 * u, cd->h, cd->aspect, al);
        DB_Pic(plx + 14 * u, ply + 14 * u, 22 * u, 22 * u, s_hPip, al);
        DB_A(c, CREAM, al * 0.9f);
        DB_Text(s_fType, "NEW", plx + 44 * u, ply + 16 * u, 15 * u, 0, c, 0.6f);
        Com_sprintf(line, sizeof(line), "%d / %d", db.card + 1, n);
        DB_Text(s_fType, line, plx + plw - 16 * u, ply + 16 * u, 15 * u, 2, c, 0.6f);
        DB_A(c, RED, al);
        DB_Text(s_fType, cd->kind, cx + 40 * u, ply + plh + 22 * u, 17 * u, 0, c, 0);
        DB_A(c, INK, al);
        {
            float px = 34 * u;
            // a long name steps down until it fits the card
            while (px > 20 * u && DB_TextW(s_fHead, cd->name, px) > cw - 80 * u) {
                px -= 2 * u;
            }
            DB_Text(s_fHead, cd->name, cx + 40 * u, ply + plh + 48 * u, px, 0, c, 0);
        }
        DB_A(c, INK2, al);
        DB_Text(s_fType, cd->desc, cx + 40 * u, ply + plh + 98 * u, 18 * u, 0, c, 0);
    } else {
        // "+N more": no picture, a typed line
        DB_A(c, INK, al);
        Com_sprintf(line, sizeof(line), "+%d MORE", db.more);
        DB_Text(s_fHead, line, cx + cw * 0.5f, cy + ch * 0.5f - 40 * u, 44 * u, 1, c, 0);
        DB_A(c, INK2, al);
        DB_Text(s_fType, "All of it is in your Service Record", cx + cw * 0.5f, cy + ch * 0.5f + 22 * u, 18 * u, 1, c, 0);
    }
}

// a text broken at spaces into at most DB_WRAP lines of maxw pixels (descriptions are the Service Record's own wording,
// some are long); returns the number of lines
static int DB_Wrap(fontheader_t *f, const char *in, float px, float maxw, char out[DB_WRAP][256])
{
    int n = 0;

    while (*in == ' ') {
        in++;
    }
    while (*in && n < DB_WRAP) {
        int len = 0, brk = 0;

        while (in[len] && len < 255) {
            out[n][len]     = in[len];
            out[n][len + 1] = 0;
            if (len > 0 && DB_TextW(f, out[n], px) > maxw) {
                break;
            }
            len++;
            if (!in[len] || in[len] == ' ') {
                brk = len;
            }
        }
        if (!brk) {
            brk = len; // one word wider than the line
        }
        out[n][brk] = 0;
        in += brk;
        while (*in == ' ') {
            in++;
        }
        n++;
    }
    return n;
}

static void DB_Metrics(void)
{
    s_W = (float)cgs.glconfig.vidWidth;
    s_H = (float)cgs.glconfig.vidHeight;
    s_u = s_H / 1080.0f;
}

static float DB_CardW(void)
{
    float cw = 940 * s_u;
    return cw > s_W * 0.92f ? s_W * 0.92f : cw;
}

// height of a challenge line in units: the title and its 1-3 lines of description
static float DB_RowH(int descLines)
{
    return 38.0f + 20.0f * (descLines < 1 ? 1 : descLines);
}

// share the challenge lines out over pages: up to six on one, as many as fit with their descriptions in full
static void DB_Layout(void)
{
    char  w[DB_WRAP][256];
    int   i, cnt = 0, keep = db.nPages > 0 ? db.pageFirst[db.chalPage] : 0;
    float h = 0;

    DB_Metrics();
    db.layW   = cgs.glconfig.vidWidth;
    db.layH   = cgs.glconfig.vidHeight;
    db.nPages = 0;
    for (i = 0; i < db.nChal; i++) {
        float row = DB_RowH(DB_Wrap(s_fType, db.chal[i].desc, 15 * s_u, DB_CardW() - 118 * s_u, w));
        if (cnt == 0 || cnt >= DB_CHAL_PAGE || h + row > DB_CHAL_ROOM) {
            db.pageFirst[db.nPages++] = i;
            cnt                       = 0;
            h                         = 0;
        }
        h += row;
        cnt++;
    }
    db.pageFirst[db.nPages] = db.nChal;
    // a new screen size in the middle: stay on the page that holds the same line
    db.chalPage = 0;
    for (i = 0; i < db.nPages; i++) {
        if (db.pageFirst[i] <= keep) {
            db.chalPage = i;
        }
    }
    if (db.chalShown > DB_OnPage(db.chalPage) || db.manual) {
        db.chalShown = DB_OnPage(db.chalPage);
    }
}

static void DB_DrawChal(float a)
{
    float u = s_u, cw = DB_CardW(), ch = 540 * u, cx, cy, k, off, al, c[4], x, y, lw, ly;
    int   ct = cg.time - db.chalT, first = db.pageFirst[db.chalPage], i;
    char  line[160], w[DB_WRAP][256];

    // a page the player turned to is there quicker than one the show brings
    k = DB_Ease(ct / (db.manual ? 200.0f : 420.0f));
    if (db.chalOut) {
        float ko = (cg.time - db.chalOut) / 320.0f;
        if (ko > 1) ko = 1;
        off = -ko * ko * s_W * 0.35f;
        al  = 1.0f - ko;
    } else {
        off = (1.0f - k) * s_W * (db.manual ? 0.12f : 0.55f) * (db.chalDir < 0 ? -1.0f : 1.0f);
        al  = k;
    }
    al *= a;
    cx = s_W * 0.5f - cw * 0.5f + off;
    cy = s_H * 0.5f - ch * 0.5f + 40 * u;
    DB_Box(0, 0, s_W, s_H, 0, 0, 0, 0.45f * a);
    DB_Paper(cx, cy, cw, ch, al);
    x  = cx + 44 * u;
    y  = cy + 36 * u;
    lw = cw - 88 * u;
    DB_A(c, RED, al);
    DB_Text(s_fType, "COMMENDATIONS", x, y, 15 * u, 0, c, 0);
    if (db.nPages > 1) {
        Com_sprintf(line, sizeof(line), "PAGE %d / %d", db.chalPage + 1, db.nPages);
        DB_A(c, INK2, al);
        DB_Text(s_fType, line, cx + cw - 44 * u, y, 15 * u, 2, c, 0);
    }
    DB_A(c, INK, al);
    DB_Text(s_fHead, "CHALLENGES COMPLETED", x, y + 26 * u, 34 * u, 0, c, 0);
    DB_Box(x, y + 74 * u, lw, (float)(int)(1.5f * u + 0.5f) > 1 ? (float)(int)(1.5f * u + 0.5f) : 1.0f, INK[0], INK[1], INK[2], 0.6f * al);
    ly = y + 92 * u;
    for (i = 0; i < db.chalShown && first + i < db.nChal; i++) {
        dbChal_t *e  = &db.chal[first + i];
        float     px = 22 * u;
        int       j, n = DB_Wrap(s_fType, e->desc, 15 * u, lw - 30 * u, w);
        DB_Pic(x, ly + 4 * u, 18 * u, 18 * u, s_hPip, al);
        DB_A(c, INK, al);
        while (px > 12 * u && DB_TextW(s_fHead, e->title, px) > lw - 30 * u) {
            px -= u; // a long name steps down until it fits
        }
        DB_Text(s_fHead, e->title, x + 30 * u, ly, px, 0, c, 0);
        DB_A(c, INK2, al);
        for (j = 0; j < n; j++) {
            DB_Text(s_fType, w[j], x + 30 * u, ly + (28 + 20 * j) * u, 15 * u, 0, c, 0);
        }
        ly += DB_RowH(n) * u;
    }
    // the last page names what an older server did not send (it stops at two pages of lines)
    if (db.chalPage == db.nPages - 1 && db.chalTotal > db.nChal && db.chalShown >= DB_OnPage(db.chalPage)) {
        Com_sprintf(line, sizeof(line), "+%d MORE - ALL OF THEM ARE IN YOUR SERVICE RECORD", db.chalTotal - db.nChal);
        DB_A(c, INK, al);
        DB_Text(s_fType, line, x, cy + ch - 46 * u, 15 * u, 0, c, 0);
    }
}

// ---- the key bar under the sheet: key caps (controller buttons while a pad is in use) and what they do
typedef struct {
    char s[64];
    int  cap;
} dbBar_t;

static float DB_CapW(const char *s, float h)
{
    float w;

    if (s[0] == 1) {
        return h; // a controller button's two bytes (cg_coopfeed.c PADLBL)
    }
    w = DB_TextW(s_fBody, s, h * 0.56f) + h * 0.62f;
    return w < h ? h : w;
}

static void DB_Cap(const char *s, float x, float y, float h, float a)
{
    float w = DB_CapW(s, h), t = (float)(int)(h / 3.0f);

    if (s[0] == 1) {
        CG_DrawPadLabel(x, y, h, s, a);
        return;
    }
    DB_Col(1, 1, 1, a);
    cgi.R_DrawStretchPic(x, y, t, h, 0, 0, 1 / 3.0f, 1, s_hKey);
    cgi.R_DrawStretchPic(x + t, y, w - 2 * t, h, 1 / 3.0f, 0, 2 / 3.0f, 1, s_hKey);
    cgi.R_DrawStretchPic(x + w - t, y, t, h, 2 / 3.0f, 0, 1, 1, s_hKey);
    {
        float c[4];
        DB_A(c, CREAM, a);
        DB_Text(s_fBody, s, x + w * 0.5f, y + h * 0.21f, h * 0.56f, 1, c, 0);
    }
}

static void DB_BarAdd(dbBar_t *b, int *n, const char *s, int cap)
{
    Q_strncpyz(b[*n].s, s, sizeof(b[*n].s));
    b[(*n)++].cap = cap;
}

static void DB_DrawBar(float a)
{
    static cvar_t *pad;
    dbBar_t        b[8];
    char           use[24], left[24], right[24], line[96];
    int            n = 0, i, secs;
    float          u = s_u, h = 34 * u, x, y = s_H * 0.5f + 384 * u, w = 0, c[4];

    if (!pad) {
        pad = cgi.Cvar_Get("in_padActive", "0", 0);
    }
    if (!CG_BoundKeyLabel("+use", use, sizeof(use))) {
        Q_strncpyz(use, "USE", sizeof(use));
    }
    if (pad->integer) {
        // the d-pad's two buttons: glyphs 10 and 11 of the sheet (cg_coopfeed.c s_padGlyphs)
        left[0] = right[0] = 1;
        left[1] = 'a' + 10;
        right[1] = 'a' + 11;
        left[2] = right[2] = 0;
    } else {
        if (!CG_BoundKeyLabel("+moveleft", left, sizeof(left))) {
            Q_strncpyz(left, "LEFT", sizeof(left)); // the arrow keys always work
        }
        if (!CG_BoundKeyLabel("+moveright", right, sizeof(right))) {
            Q_strncpyz(right, "RIGHT", sizeof(right));
        }
    }
    switch (db.phase) {
    case DB_CHAL:
        DB_BarAdd(b, &n, left, 1);
        DB_BarAdd(b, &n, right, 1);
        DB_BarAdd(b, &n, "TURN PAGE", 0);
        DB_BarAdd(b, &n, use, 1);
        DB_BarAdd(b, &n, db.manual ? "CLOSE" : "NEXT", 0);
        break;
    case DB_CARDS:
    case DB_SUMMARY:
        if (db.nPages > 0) {
            DB_BarAdd(b, &n, left, 1);
            DB_BarAdd(b, &n, "CHALLENGES", 0);
        }
        if (db.phase == DB_CARDS) {
            DB_BarAdd(b, &n, use, 1);
            DB_BarAdd(b, &n, "NEXT", 0);
        } else if (db.waitOn && !db.ready) {
            DB_BarAdd(b, &n, use, 1);
            DB_BarAdd(b, &n, "CONTINUE", 0);
        } else if (db.waitOn) {
            DB_BarAdd(b, &n, "READY", 0);
        }
        break;
    default:
        DB_BarAdd(b, &n, use, 1);
        DB_BarAdd(b, &n, "SKIP", 0);
        break;
    }
    // widths: 8 between two caps and before a caption, 40 after a caption
    for (i = 0; i < n; i++) {
        w += (b[i].cap ? DB_CapW(b[i].s, h) : DB_TextW(s_fType, b[i].s, 17 * u)) + (i == n - 1 ? 0 : (b[i].cap ? 10 * u : 44 * u));
    }
    x = (float)(int)(s_W * 0.5f - w * 0.5f);
    DB_A(c, CREAM, a);
    for (i = 0; i < n; i++) {
        if (b[i].cap) {
            DB_Cap(b[i].s, x, y, h, a);
            x += DB_CapW(b[i].s, h) + 10 * u;
        } else {
            DB_Text(s_fType, b[i].s, x, y + 5 * u, 17 * u, 0, c, 0.8f);
            x += DB_TextW(s_fType, b[i].s, 17 * u) + 44 * u;
        }
    }
    // the squad: who is ready, and the time left once the server waits only for readers
    secs    = db.srvLeft > 0 ? db.srvLeft - (cg.time - db.srvLeftT) / 1000 : 0;
    line[0] = 0;
    if (db.srvTotal > 1 && db.srvReady > 0) {
        Com_sprintf(line, sizeof(line), "%d OF %d READY", db.srvReady, db.srvTotal);
    }
    if (secs > 0) {
        Q_strcat(line, sizeof(line), va("%sMOVING ON IN %d S", line[0] ? "  -  " : "", secs));
    }
    if (line[0]) {
        DB_A(c, BRASS, a);
        DB_Text(s_fType, line, s_W * 0.5f, y + 48 * u, 15 * u, 1, c, 0.8f);
    }
}

void CG_DrawCoopDebrief(void)
{
    float pw, ph, px, py, a, k;

    if (db.phase == DB_OFF || db.phase == DB_LOADING) {
        return;
    }
    if (cg.time < db.t0 || cg.time - db.t0 > (db.waitOn ? 600000 : 120000)) {
        db.phase = DB_OFF; // a stale debrief (demo seek, a server that never changed the map) never sticks
        return;
    }
    DB_Media();
    if (db.layW != cgs.glconfig.vidWidth || db.layH != cgs.glconfig.vidHeight) {
        DB_Layout();
    }
    DB_Tick();
    DB_Metrics();

    k = DB_Ease((cg.time - db.t0) / 650.0f);
    a = k;
    // darken the world: a flat veil plus a vignette, so the sheet reads on snow and on night maps alike
    DB_Box(0, 0, s_W, s_H, 0, 0, 0, 0.62f * a);
    DB_Pic(0, 0, s_W, s_H, s_hVig, 0.9f * a);

    pw = 1180 * s_u;
    if (pw > s_W * 0.94f) {
        pw = s_W * 0.94f;
    }
    ph = 720 * s_u;
    px = s_W * 0.5f - pw * 0.5f;
    py = s_H * 0.5f - ph * 0.5f + (1.0f - k) * 60 * s_u;
    DB_DrawSheet(px, py, pw, ph, a);
    if (db.phase == DB_CHAL) {
        DB_DrawChal(1.0f);
    }
    if (db.phase == DB_CARDS) {
        DB_DrawCard(1.0f);
    }
    DB_DrawBar(a);
    cgi.R_SetColor(NULL);
}

// ---------------------------------------------------------------------------------------------- QA
// db2_test [ranks crossed] [cards]: feeds a fake debrief through the same parser (local only, sends nothing)
void CG_CoopDebriefTest_f(void)
{
    static const char *ranks[] = {"Private", "Private First Class", "Technician Fifth Grade", "Corporal", "Technician Fourth Grade",
                                  "Sergeant", "Technician Third Grade", "Staff Sergeant", "Technical Sergeant", "First Sergeant",
                                  "Master Sergeant", "Second Lieutenant", "First Lieutenant", "Captain", "Major", "Lieutenant Colonel",
                                  "Colonel", "Brigadier General", "Major General", "Lieutenant General", "General", "General of the Army"};
    static const int   xp[] = {0, 500, 1200, 2200, 3600, 5500, 8000, 11500, 16000, 22000, 30000, 41000, 55000, 73000, 95000,
                               122000, 155000, 200000, 260000, 330000, 410000, 500000};
    static const char *cards[] = {
        "WEAPON|textures/hud/loot/w_m1garand|M1 Garand|Issued: pick it in the Armory",
        "WEAPON FINISH|textures/hud/coop_db2/fin_gold|Gold|Apply it to your guns in the Armory",
        "HEADGEAR|textures/hud/coop_db2/cat_helmet|1st Rangers Helmet (Sergeant)|Wear it from the Armory",
        "MEDAL AWARDED|textures/hud/coop_sr/medal6|Bronze Star Medal|Complete every Combat challenge",
        "CHALLENGE COMPLETE|textures/hud/coop_db2/cat_challenge|Lights Out|Commendation entered in your Service Record",
        "EMOTE|textures/hud/coop_db2/cat_emote|Wave|Use it from the Tab wheel"};
    char buf[256];
    int  r0 = 2, up = 1, nc = 4, i, from, to;

    if (cgi.Argc() > 1) {
        up = atoi(cgi.Argv(1));
    }
    if (cgi.Argc() > 2) {
        nc = atoi(cgi.Argv(2));
    }
    if (cgi.Argc() > 3) {
        r0 = atoi(cgi.Argv(3));
    }
    if (r0 < 0) r0 = 0;
    if (r0 > 21) r0 = 21;
    if (up < 0) up = 0;
    if (r0 + up > 21) up = 21 - r0;
    from = xp[r0] + (r0 < 21 ? (xp[r0 + 1] - xp[r0]) * 6 / 10 : 0);
    to   = (up > 0) ? xp[r0 + up] + (r0 + up < 21 ? (xp[r0 + up + 1] - xp[r0 + up]) * 3 / 10 : 0) : from + (r0 < 21 ? (xp[r0 + 1] - xp[r0]) / 4 : 300);
    Com_sprintf(buf, sizeof(buf), "\x03~dB~0|%d|%d|%d|%d|%d|Operation Torch - Arzew\n", to - from, r0, r0 + up, from, to);
    CG_CoopDebriefIntercept(buf);
    for (i = r0; i <= r0 + up + 1 && i <= 21; i++) {
        Com_sprintf(buf, sizeof(buf), "\x03~dK~%d|%d|%s\n", i, xp[i], ranks[i]);
        CG_CoopDebriefIntercept(buf);
    }
    CG_CoopDebriefIntercept("\x03~dT~Kills|60\n");
    CG_CoopDebriefIntercept("\x03~dT~Valor|35\n");
    CG_CoopDebriefIntercept("\x03~dT~Objectives|40\n");
    CG_CoopDebriefIntercept("\x03~dT~Mission|175\n");
    {
        static const char *chals[] = {"Lights Out|Kill 5 enemies with a melee attack in one mission",
                                      "Sharpshooter|Get 10 head shots with a bolt-action rifle",
                                      "No Man Left Behind|Revive 3 teammates in one mission without going down yourself",
                                      "Tank Buster|Destroy 2 tanks with rockets",
                                      "Ghost|Finish a mission without raising an alarm",
                                      "Demolition Man|Plant 5 explosives",
                                      "Defused|Frontline (own disc): defuse all eight charges under Nijmegen Bridge without a lookout ever warning his squad"};
        int nch = cgi.Argc() > 4 ? atoi(cgi.Argv(4)) : 3;
        Com_sprintf(buf, sizeof(buf), "\x03~dN~%d\n", nch);
        CG_CoopDebriefIntercept(buf);
        for (i = 0; i < nch; i++) {
            Com_sprintf(buf, sizeof(buf), "\x03~dC~%s\n", chals[i % 7]);
            CG_CoopDebriefIntercept(buf);
        }
    }
    for (i = 0; i < nc && i < 6; i++) {
        Com_sprintf(buf, sizeof(buf), "\x03~dU~%s\n", cards[i]);
        CG_CoopDebriefIntercept(buf);
    }
    if (nc > 6) {
        Com_sprintf(buf, sizeof(buf), "\x03~dM~%d\n", nc - 6);
        CG_CoopDebriefIntercept(buf);
    }
    CG_CoopDebriefIntercept("\x03~dW~38|60\n");
    CG_CoopDebriefIntercept("\x03~dG~\n");
}
