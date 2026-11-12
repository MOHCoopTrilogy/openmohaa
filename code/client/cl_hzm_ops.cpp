/*
===========================================================================
HZM coop [Live Operations, v1.10.71] bot-match CONTRACTS on the NEW GAME war map (docs/proposals/livemap_2026-11-09/PLAN.md)

User (2026-11-09): "Can we do like Payday does the crime.net map? Occasionally have TDM or Objective game modes pop up on
their respective TDM and obj maps and locations on the map. It'll put you into maps against bots." / "You can jump into these
without unlocking them obviously. And they are random."

The menu cannot run script and no server runs at the main menu, so the contract board lives here, in the client:

  THE ROLL      a pure function of the UTC clock (decision 3a: everyone on this table sees the same contracts at the same time).
                Each exclusion group's time is cut into HZM_OPS_WINDOW-minute windows; a window holds at most one contract,
                rolled from splitmix64(salt ^ key). The same integer maths is the REFERENCE in gen_ops.py::roll -
                `hzm_ops dump <utc>` prints this side's roll so the two can be compared line for line.
  THE BOARD     once a second, writes the ui_ops* cvars the NEW GAME widgets are gated on / linked to (menu-only, not archived):
                  ui_opsL<n> 1|0 live   ui_opsR<n> ring shader (time left in eighths)   ui_opsS<n> stamp shader (TDM / OBJ)
                  ui_opsA<n> ui_opsB<n> ui_opsM<n> ui_opsE<n> the hover slip's four lines; ui_opsN / ui_opsD<k> the flat menu's strip
  THE CARD      hzm_ops card <slot> | cardd <row> opens the dispatch card (ui_opsCard 1, ui_opsC*). The contract is FROZEN
                while its card is open - it never vanishes under the cursor, and DEPLOY works until FILE AWAY.
  DEPLOY        hzm_ops deploy: the stock ui_startdmmap path (never `map`, so the SP loading path cannot trigger), a 4-slot
                listen server on the contract's map, sv_maxbots latched before the load, and the contract handed to the MP
                script through ui_opsGo* (the MP side's operations script reads them while ui_opsLive is 1).
  THE RETURN    mp_ops.scr writes ui_opsResult won|lost; ~9 s later (or 10 s into an intermission) this disconnects (a
                listen host's disconnect also shuts its server down) and reopens NEW GAME with the card stamped. Leaving the
                match early returns the same way, with no stamp.

This file names no MP cvar token and no MP script path (check_mp_isolation clause 14): everything MP-side reads ui_ops*.
The bot aim tier is set by mp_ops.scr in the four non-archived bot_aim* cvars; their previous values are kept here and put
back when the operation ends, so an ordinary MP host after an operation gets the bots he had before.
===========================================================================
*/

#include "client.h"
#include "cl_hzm_ops_table.h"

#include <time.h>

typedef unsigned long long u64;

typedef struct {
    int  valid;
    int  born;       // UTC minute
    int  life;       // minutes
    int  entry, slot, group;
    int  bots, skill, mod;
    char side[8];
    char name[40];
    int  serial;
} hzmOpsContract_t;

static int              s_init;
static int              s_ngroups;
static int              s_nextTick;
static hzmOpsContract_t s_live[HZM_OPS_SHOW_MAX];
static int              s_nlive;
static hzmOpsContract_t s_card;          // the frozen contract of the open card
static int              s_cardOpen, s_cardRes;
static int              s_dispSlot[HZM_OPS_SHOW_MAX + 1];
// the operation in flight
static int  s_state;                     // 0 idle, 1 deployed (loading), 2 in the match, 3 leaving
static int  s_stateAt, s_joinAt, s_endAt, s_interAt, s_wasActive;
// [user 2026-11-11] Liberation also slows the reaction, so those two are saved and restored with the tier
#define HZM_OPS_NAIM 6
static char s_aimSaved[HZM_OPS_NAIM][32];
static const char *const s_aimCvars[HZM_OPS_NAIM] = {"bot_aimSpread", "bot_aimConvMs", "bot_aimAngErr",
                                                     "bot_aimTurnMax", "bot_reactMs",   "bot_reactRandMs"};
static const char *const s_aimDefault[HZM_OPS_NAIM] = {"1.0", "1800", "1.1", "200", "300", "350"};
// the test clock: ui_opsFakeUtc <utc> runs the board from that second (0 = the real clock)
static int  s_fakeBase, s_fakeAt;

/*
====================
the roll - keep in step with gen_ops.py
====================
*/
static u64 OPS_Mix(u64 x)
{
    x += 0x9E3779B97F4A7C15ULL;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ULL;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBULL;
    return x ^ (x >> 31);
}

static u64 OPS_Rnd(long long t, int k)
{
    return OPS_Mix(HZM_OPS_SALT ^ ((u64)t * 0x9E3779B97F4A7C15ULL) ^ ((u64)k * 0xD1B54A32D192ED03ULL));
}

static int OPS_Phase(int g)
{
    return (int)(OPS_Rnd(g, 10) % HZM_OPS_WINDOW);
}

static long long OPS_FloorDiv(long long a, long long b)
{
    long long q = a / b;
    if ((a % b) && ((a < 0) != (b < 0))) {
        q--;
    }
    return q;
}

static int OPS_Contract(int g, long long k, hzmOpsContract_t *c)
{
    const long long key = k * 64 + g;
    int             mine[HZM_OPS_NENTRIES], n = 0, i, r, acc;

    memset(c, 0, sizeof(*c));
    // [LIBERATION] a place with only Liberation contracts opens fewer windows (the table's per-group share)
    if (OPS_Rnd(key, 0) % 100 >= (u64)(g < HZM_OPS_NGROUPS ? hzmOpsGroupPct[g] : HZM_OPS_ARRIVE_PCT)) {
        return 0;
    }
    for (i = 0; i < HZM_OPS_NENTRIES; i++) {
        if (hzmOpsSlots[hzmOpsEntries[i].slot].group == g) {
            mine[n++] = i;
        }
    }
    if (!n) {
        return 0;
    }
    // [LIBERATION] weighted pick (gen_ops.py entry_weights: the Liberation contracts of a mixed place share a fixed part)
    {
        int tot = 0;
        for (i = 0; i < n; i++) {
            tot += hzmOpsEntries[mine[i]].weight;
        }
        r        = (int)(OPS_Rnd(key, 1) % (u64)(tot > 0 ? tot : 1));
        c->entry = mine[n - 1];
        for (i = 0; i < n; i++) {
            if (r < hzmOpsEntries[mine[i]].weight) {
                c->entry = mine[i];
                break;
            }
            r -= hzmOpsEntries[mine[i]].weight;
        }
    }
    const hzmOpsEntry_t *e = &hzmOpsEntries[c->entry];
    c->slot  = e->slot;
    c->group = g;
    c->life  = HZM_OPS_LIFE_MIN + (int)(OPS_Rnd(key, 2) % HZM_OPS_LIFE_SPAN);
    c->born  = OPS_Phase(g) + (int)(k * HZM_OPS_WINDOW) + (int)(OPS_Rnd(key, 9) % (HZM_OPS_WINDOW - c->life + 1));
    c->bots  = e->botsMin + 2 * (int)(OPS_Rnd(key, 3) % ((e->botsMax - e->botsMin) / 2 + 1));
    r = (int)(OPS_Rnd(key, 4) % 100);
    acc = 0;
    c->skill = 0;
    for (i = 0; i < (int)ARRAY_LEN(hzmOpsSkills); i++) {
        acc += hzmOpsSkills[i].weight;
        if (r < acc) {
            c->skill = i;
            break;
        }
    }
    r = (int)(OPS_Rnd(key, 5) % 100);
    acc = 0;
    c->mod = 0;
    for (i = 0; i < (int)ARRAY_LEN(hzmOpsMods); i++) {
        acc += hzmOpsMods[i].weight;
        if (r < acc) {
            c->mod = i;
            break;
        }
    }
    if (!strcmp(hzmOpsSkills[c->skill].name, "ELITE") && !strcmp(hzmOpsMods[c->mod].name, "HARDCORE")) {
        c->mod = 0;
    }
    if (e->gt == HZM_OPS_GT_LIB) {
        // the Germans: the map's range, placed by skill (RECRUIT low .. ELITE high), +-1 (gen_ops.py lib_bots)
        const int ns = (int)ARRAY_LEN(hzmOpsSkills);
        const int b  = e->botsMin + (e->botsMax - e->botsMin) * c->skill / (ns - 1) + (int)(OPS_Rnd(key, 3) % 3) - 1;
        c->bots      = b < e->botsMin ? e->botsMin : (b > e->botsMax ? e->botsMax : b);
    }
    // [opsfix2, user 2026-11-10] the humans are always Allied: every contract is (OBJ maps are Allied-planting only)
    Q_strncpyz(c->side, "allies", sizeof(c->side));
    Com_sprintf(c->name, sizeof(c->name), "%s %s", hzmOpsAdj[OPS_Rnd(key, 7) % ARRAY_LEN(hzmOpsAdj)],
                hzmOpsNoun[OPS_Rnd(key, 8) % ARRAY_LEN(hzmOpsNoun)]);
    c->serial = 100 + (int)(((u64)key) % 9900);
    c->valid  = 1;
    return 1;
}

// the contracts live at UTC second utc, oldest first, at most HZM_OPS_SHOW_MAX
static int OPS_Roll(long long utc, hzmOpsContract_t *out)
{
    hzmOpsContract_t all[64];
    int              n = 0, g, j, i;
    const long long  now = OPS_FloorDiv(utc, 60);

    for (g = 0; g < s_ngroups && n < 62; g++) {
        const long long k = OPS_FloorDiv(now - OPS_Phase(g), HZM_OPS_WINDOW);
        for (j = -1; j <= 0; j++) {
            hzmOpsContract_t c;
            if (OPS_Contract(g, k + j, &c) && (long long)c.born * 60 <= utc && utc < (long long)(c.born + c.life) * 60) {
                all[n++] = c;
            }
        }
    }
    // oldest first, then by group (the reference sorts by (t, group))
    for (i = 1; i < n; i++) {
        hzmOpsContract_t x = all[i];
        for (j = i - 1; j >= 0 && (all[j].born > x.born || (all[j].born == x.born && all[j].group > x.group)); j--) {
            all[j + 1] = all[j];
        }
        all[j + 1] = x;
    }
    if (n > HZM_OPS_SHOW_MAX) {
        n = HZM_OPS_SHOW_MAX;
    }
    for (i = 0; i < n; i++) {
        out[i] = all[i];
    }
    return n;
}

// [user 2026-11-11] "when you fail an opp it doesnt disappear": the board is a pure roll of the clock, so a contract that
// was PLAYED (won or lost) came straight back on the map until its window ran out. A played contract is SPENT: its key
// (born minute . slot) goes into the archived ui_opsSpent list (the last HZM_OPS_SPENT_MAX, so it survives a restart) and
// the board leaves it out. The stamped card itself stays up until FILE AWAY (the open card is frozen on the map).
#define HZM_OPS_SPENT_MAX 12

static int OPS_IsSpent(const hzmOpsContract_t *c)
{
    const char *p = Cvar_VariableString("ui_opsSpent");
    const char *k = va("%d.%d", c->born, c->slot);
    const int   n = (int)strlen(k);

    while (*p) {
        if (!strncmp(p, k, n) && (p[n] == ' ' || !p[n])) {
            return 1;
        }
        while (*p && *p != ' ') {
            p++;
        }
        while (*p == ' ') {
            p++;
        }
    }
    return 0;
}

static void OPS_Spend(const hzmOpsContract_t *c)
{
    char        buf[256];
    const char *p;
    int         n = 0;

    if (!c->valid || OPS_IsSpent(c)) {
        return;
    }
    Com_sprintf(buf, sizeof(buf), "%d.%d %s", c->born, c->slot, Cvar_VariableString("ui_opsSpent"));
    for (p = buf; *p; p++) {                      // keep the newest HZM_OPS_SPENT_MAX keys
        if (*p == ' ' && ++n >= HZM_OPS_SPENT_MAX) {
            buf[p - buf] = 0;
            break;
        }
    }
    Cvar_Get("ui_opsSpent", "", CVAR_ARCHIVE);
    Cvar_Set("ui_opsSpent", buf);
    Com_Printf("^~^~^ OPS spent %d.%d\n", c->born, c->slot);
}

// the roll the BOARD shows: the clock's roll less the contracts already played
static int OPS_RollLive(long long utc, hzmOpsContract_t *out)
{
    int n = OPS_Roll(utc, out), i, k = 0;

    for (i = 0; i < n; i++) {
        if (!OPS_IsSpent(&out[i])) {
            out[k++] = out[i];
        }
    }
    return k;
}

static long long OPS_Utc(void)
{
    const int fake = Cvar_VariableIntegerValue("ui_opsFakeUtc");
    if (fake > 0) {
        if (fake != s_fakeBase) {
            s_fakeBase = fake;
            s_fakeAt   = Sys_Milliseconds();
        }
        return (long long)fake + (Sys_Milliseconds() - s_fakeAt) / 1000;
    }
    s_fakeBase = 0;
    return (long long)time(NULL);
}

/*
====================
the board
====================
*/
static void OPS_SetIfChanged(const char *name, const char *val)
{
    if (strcmp(Cvar_VariableString(name), val)) {
        Cvar_Set(name, val);
    }
}

#define OPS_LIB_WORD "LIB\xC9RATION" // Latin-1 E-acute: courier-16 / verdana-12 map 0xC9 to their own glyph

static const char *OPS_ModeWord(int gt)
{
    return gt == HZM_OPS_GT_LIB ? OPS_LIB_WORD : (gt == 4 ? "OBJECTIVE" : "TEAM MATCH");
}

// [LIBERATION] the contract's time limit in minutes: the map's limits, linear in the German count (gen_ops.py lib_limit)
static int OPS_LibLimit(const hzmOpsEntry_t *e, int bots)
{
    const int span = e->botsMax - e->botsMin;
    if (span <= 0) {
        return e->limLo;
    }
    return e->limLo + ((e->limHi - e->limLo) * (bots - e->botsMin) + span / 2) / span;
}

static int OPS_Left(const hzmOpsContract_t *c, long long utc)
{
    long long left = (long long)(c->born + c->life) * 60 - utc;
    return left < 0 ? 0 : (int)left;
}

static void OPS_WriteCard(long long utc)
{
    const hzmOpsContract_t *c = &s_card;
    const hzmOpsEntry_t    *e = &hzmOpsEntries[c->entry];
    const hzmOpsSlot_t     *s = &hzmOpsSlots[c->slot];
    const int               left = OPS_Left(c, utc);
    const int               friends = (c->bots - 1) / 2, foes = c->bots - friends;
    const int               lib = e->gt == HZM_OPS_GT_LIB;
    const int               xp  = hzmOpsSkills[c->skill].xp * (lib ? HZM_OPS_LIB_XP_MULT : 1);
    const char             *foeSide = !Q_stricmp(c->side, "axis") ? "Allies" : "Axis";
    const char             *ownSide = !Q_stricmp(c->side, "axis") ? "Axis" : "Allied";

    OPS_SetIfChanged("ui_opsCSide", s->lon < 20.0f ? "1" : "2");   // 1 = the card on the right, 2 = left
    OPS_SetIfChanged("ui_opsCNo", va("No. %04d", c->serial));
    OPS_SetIfChanged("ui_opsCName", va("OPERATION %s", c->name));
    OPS_SetIfChanged("ui_opsCLoc1", s->loc1);
    OPS_SetIfChanged("ui_opsCLoc2", s->loc2);
    OPS_SetIfChanged("ui_opsCMap", e->name);
    if (lib) {
        // [LIBERATION] solo, one life, the co-op kit, Germans that never respawn
        OPS_SetIfChanged("ui_opsCMode", OPS_LIB_WORD " - SOLO HUNT");
        OPS_SetIfChanged("ui_opsCF1", "You, alone, with your kit");
        OPS_SetIfChanged("ui_opsCF2", va("vs %d Germans - one life", c->bots));
        OPS_SetIfChanged("ui_opsCLimit", va("%d min, no respawns", OPS_LibLimit(e, c->bots)));
        OPS_SetIfChanged("ui_opsCReward", va("+%d XP, a failure pays 0", xp));
    } else {
        OPS_SetIfChanged("ui_opsCMode", e->gt == 4 ? "OBJECTIVE - OBJ" : "TEAM MATCH - TDM");
        OPS_SetIfChanged("ui_opsCF1", e->gt == 4 ? va("You + %d %s sappers", friends, ownSide) : va("You + %d %s", friends, ownSide));
        OPS_SetIfChanged("ui_opsCF2", va("vs %d %s, %d bots", foes, foeSide, c->bots));
        OPS_SetIfChanged("ui_opsCLimit", e->gt == 4 ? "One round, no respawns" : va("%d min or %d kills", HZM_OPS_TIMELIMIT, 20 + 2 * c->bots));
        OPS_SetIfChanged("ui_opsCReward", va("+%d XP win, +%d loss", xp, xp / 2));
    }
    OPS_SetIfChanged("ui_opsCSkill", hzmOpsSkills[c->skill].name);
    OPS_SetIfChanged("ui_opsCMod", hzmOpsMods[c->mod].card);
    if (s_cardRes == 1) {
        OPS_SetIfChanged("ui_opsCExp", "RETURNED");
    } else if (s_cardRes == 2) {
        OPS_SetIfChanged("ui_opsCExp", "RETURNED");
    } else {
        OPS_SetIfChanged("ui_opsCExp", va("%d min %02d sec", left / 60, left % 60));
    }
    OPS_SetIfChanged("ui_opsCRes", va("%d", s_cardRes));
    // QA: ui_opsCharset 1 types every character a card or slip can print into the value lines (the font check)
    if (Cvar_VariableIntegerValue("ui_opsCharset")) {
        OPS_SetIfChanged("ui_opsCLoc1", "ABCDEFGHIJKLM");
        OPS_SetIfChanged("ui_opsCLoc2", "NOPQRSTUVWXYZ");
        OPS_SetIfChanged("ui_opsCMap", "abcdefghijklm");
        OPS_SetIfChanged("ui_opsCMode", "nopqrstuvwxyz");
        OPS_SetIfChanged("ui_opsCF1", "0123456789");
        OPS_SetIfChanged("ui_opsCF2", "+ - , . : /");
    }
}

static void OPS_Board(void)
{
    const long long  utc = OPS_Utc();
    hzmOpsContract_t shown[HZM_OPS_NSLOTS];
    int              has[HZM_OPS_NSLOTS];
    int              i, k;

    s_nlive = OPS_RollLive(utc, s_live);
    memset(has, 0, sizeof(has));
    for (i = 0; i < s_nlive; i++) {
        has[s_live[i].slot] = 1;
        shown[s_live[i].slot] = s_live[i];
    }
    if (s_cardOpen && s_card.valid) {                 // the open card's contract stays on the map (frozen), even past expiry
        has[s_card.slot]   = 1;
        shown[s_card.slot] = s_card;
    }
    for (i = 0; i < HZM_OPS_NSLOTS; i++) {
        const int n = i + 1;
        OPS_SetIfChanged(va("ui_opsL%d", n), has[i] ? "1" : "0");
        if (!has[i]) {
            continue;
        }
        const hzmOpsContract_t *c = &shown[i];
        const hzmOpsEntry_t    *e = &hzmOpsEntries[c->entry];
        const int               left = OPS_Left(c, utc);
        int                     eighths = (left * 8 + c->life * 60 - 1) / (c->life * 60);
        if (eighths < 1) {
            eighths = 1;
        }
        OPS_SetIfChanged(va("ui_opsR%d", n), va("textures/menu/hzm_ops_ring%d", eighths));
        OPS_SetIfChanged(va("ui_opsS%d", n), e->gt == HZM_OPS_GT_LIB ? "textures/menu/hzm_ops_stamp_lib"
                                             : (e->gt == 4 ? "textures/menu/hzm_ops_stamp_obj" : "textures/menu/hzm_ops_stamp_tdm"));
        OPS_SetIfChanged(va("ui_opsA%d", n), hzmOpsSlots[i].slip);
        OPS_SetIfChanged(va("ui_opsB%d", n), e->gt == HZM_OPS_GT_LIB ? va("%s  %d GERMANS", OPS_ModeWord(e->gt), c->bots)
                                                                    : va("%s  %d BOTS", OPS_ModeWord(e->gt), c->bots));
        OPS_SetIfChanged(va("ui_opsM%d", n), hzmOpsMods[c->mod].name[0] ? va("%s  %s", hzmOpsSkills[c->skill].name, hzmOpsMods[c->mod].name)
                                                                      : hzmOpsSkills[c->skill].name);
        OPS_SetIfChanged(va("ui_opsE%d", n), va("EXPIRES %d:%02d", left / 60, left % 60));
    }
    // the flat menu's strip: display rows 1..SHOW_MAX
    for (k = 1; k <= HZM_OPS_SHOW_MAX; k++) {
        if (k <= s_nlive) {
            const hzmOpsContract_t *c = &s_live[k - 1];
            const int               left = OPS_Left(c, utc);
            s_dispSlot[k] = c->slot + 1;
            const int gtk = hzmOpsEntries[c->entry].gt;
            OPS_SetIfChanged(va("ui_opsD%d", k), va("%s %s %d:%02d", hzmOpsEntries[c->entry].name,
                                                    gtk == HZM_OPS_GT_LIB ? OPS_LIB_WORD : (gtk == 4 ? "OBJ" : "TDM"), left / 60,
                                                    left % 60));
            OPS_SetIfChanged(va("ui_opsD%dOn", k), "1");
        } else {
            s_dispSlot[k] = 0;
            OPS_SetIfChanged(va("ui_opsD%dOn", k), "0");
        }
    }
    OPS_SetIfChanged("ui_opsN", va("%d", s_nlive));
    if (s_cardOpen) {
        OPS_WriteCard(utc);
    }
    OPS_SetIfChanged("ui_opsCard", s_cardOpen ? "1" : "0");
}

/*
====================
commands
====================
*/
static void OPS_OpenCardSlot(int slot1)
{
    int i;
    if (slot1 < 1 || slot1 > HZM_OPS_NSLOTS) {
        return;
    }
    if (s_cardOpen && s_card.valid && s_card.slot == slot1 - 1) {
        return;                                   // already open: keep it frozen
    }
    s_nlive = OPS_RollLive(OPS_Utc(), s_live);    // the roll as of now, not as of the last board tick (up to 1 s old)
    for (i = 0; i < s_nlive; i++) {
        if (s_live[i].slot == slot1 - 1) {
            s_card     = s_live[i];
            s_cardOpen = 1;
            s_cardRes  = 0;
            Com_Printf("^~^~^ OPS card slot=%s map=%s op=%s\n", hzmOpsSlots[s_card.slot].key, hzmOpsEntries[s_card.entry].bsp, s_card.name);
            OPS_Board();
            return;
        }
    }
}

static void OPS_AimRestore(void)
{
    int i;
    for (i = 0; i < HZM_OPS_NAIM; i++) {
        Cvar_Set(s_aimCvars[i], s_aimSaved[i][0] ? s_aimSaved[i] : s_aimDefault[i]);
    }
}

static void OPS_Deploy(void)
{
    const hzmOpsContract_t *c;
    const hzmOpsEntry_t    *e;
    int                     i;

    if (!s_cardOpen || !s_card.valid || s_state) {
        return;
    }
    c = &s_card;
    e = &hzmOpsEntries[c->entry];
    for (i = 0; i < HZM_OPS_NAIM; i++) {
        Q_strncpyz(s_aimSaved[i], Cvar_VariableString(s_aimCvars[i]), sizeof(s_aimSaved[i]));
    }
    // the contract, for the MP operations script (a listen server shares this cvar table)
    Cvar_Set("ui_opsGoMap", e->bsp);
    Cvar_Set("ui_opsGoGt", va("%d", e->gt));
    const int lib = e->gt == HZM_OPS_GT_LIB;
    Cvar_Set("ui_opsGoFill", va("%d", c->bots + 1));
    Cvar_Set("ui_opsGoSkill", hzmOpsSkills[c->skill].name);
    Cvar_Set("ui_opsGoMod", hzmOpsMods[c->mod].name);
    Cvar_Set("ui_opsGoSide", c->side);
    Cvar_Set("ui_opsGoName", c->name);
    Cvar_Set("ui_opsGoXp", va("%d", hzmOpsSkills[c->skill].xp * (lib ? HZM_OPS_LIB_XP_MULT : 1)));
    Cvar_Set("ui_opsGoMode", lib ? "LIB" : (e->gt == 4 ? "OBJ" : "TDM")); // the MP script tells the solo hunt apart by this
    Cvar_Set("ui_opsGoLimit", lib ? va("%d", OPS_LibLimit(e, c->bots)) : "0");
    Cvar_Set("ui_opsGoFrags", va("%d", 20 + 2 * c->bots));
    Cvar_Set("ui_opsResult", "");
    Cvar_Set("ui_opsPhase", "");                 // mp_ops.scr notes the round-start scores on the first load
    Cvar_Set("ui_opsLive", "1");
    // the stock MP launch (UI_StartDMMap_f): a private 4-slot listen server, never a raw `map`
    Cvar_Set("ui_dmmap", e->bsp);
    Cvar_Set("sv_maplist", e->bsp);
    Cvar_Set("ui_dedicated", "0");
    Cvar_Set("ui_maxclients", "4");
    Cvar_Set("ui_gamespy", "0");
    // a Liberation match has no engine limit at all: the contract's own clock in mp_ops.scr is the only one (user rule)
    Cvar_Set("ui_timelimit", lib ? "0" : va("%d", HZM_OPS_TIMELIMIT));
    Cvar_Set("ui_fraglimit", (e->gt == 4 || lib) ? "0" : va("%d", 20 + 2 * c->bots));
    Cvar_Set("ui_hostname", va("HZM Op %s", c->name));
    Cvar_Set("sv_mpForceArena", "0");
    Cvar_Set("sv_maxbots", lib ? "26" : "16");    // CVAR_LATCH: must be up before the load or there is no bot navigation
    Cvar_Set("sv_numbots", "0");
    s_state   = 1;
    s_stateAt = cls.realtime;
    s_wasActive = 0;
    s_endAt = s_interAt = 0;
    Com_Printf("^~^~^ OPS deploy map=%s gt=%d bots=%d skill=%s mod=%s side=%s op=%s\n", e->bsp, e->gt, c->bots,
               hzmOpsSkills[c->skill].name, hzmOpsMods[c->mod].name[0] ? hzmOpsMods[c->mod].name : "-", c->side, c->name);
    Cbuf_AddText(va("set ui_scene_hot 0; ui_startdmmap %d\n", e->gt));
}

static void OPS_Cmd_f(void)
{
    const char *a = Cmd_Argv(1);

    if (!Q_stricmp(a, "card")) {
        OPS_OpenCardSlot(atoi(Cmd_Argv(2)));
    } else if (!Q_stricmp(a, "cardd")) {
        const int k = atoi(Cmd_Argv(2));
        if (k >= 1 && k <= HZM_OPS_SHOW_MAX && s_dispSlot[k]) {
            OPS_OpenCardSlot(s_dispSlot[k]);
        }
    } else if (!Q_stricmp(a, "close")) {
        s_cardOpen = 0;
        s_cardRes  = 0;
        OPS_Board();
    } else if (!Q_stricmp(a, "escape")) {
        if (s_cardOpen) {                         // ESC closes the card first, then (next press) leaves the map
            s_cardOpen = 0;
            s_cardRes  = 0;
            OPS_Board();
        } else {
            Cbuf_AddText("set ui_scene_hot 0; popmenu 1\n");
        }
    } else if (!Q_stricmp(a, "deploy")) {
        OPS_Deploy();
    } else if (!Q_stricmp(a, "dump")) {
        hzmOpsContract_t l[HZM_OPS_SHOW_MAX];
        const long long  utc = Cmd_Argc() > 2 ? atoll(Cmd_Argv(2)) : OPS_Utc();
        const int        n   = OPS_Roll(utc, l);
        int              i;
        for (i = 0; i < n; i++) {
            const hzmOpsEntry_t *e = &hzmOpsEntries[l[i].entry];
            char                 nm[40];
            int                  j;
            Q_strncpyz(nm, l[i].name, sizeof(nm));
            for (j = 0; nm[j]; j++) {
                if (nm[j] == ' ') {
                    nm[j] = '_';
                }
            }
            Com_Printf("OPS t=%d slot=%s map=%s mode=%s bots=%d skill=%s mod=%s side=%s life=%d left=%d name=%s serial=%d\n", l[i].born,
                       hzmOpsSlots[l[i].slot].key, e->bsp, e->gt == HZM_OPS_GT_LIB ? "LIB" : (e->gt == 4 ? "OBJ" : "TDM"), l[i].bots, hzmOpsSkills[l[i].skill].name,
                       hzmOpsMods[l[i].mod].name[0] ? hzmOpsMods[l[i].mod].name : "-", l[i].side, l[i].life, OPS_Left(&l[i], utc), nm,
                       l[i].serial);
        }
        Com_Printf("^~^~^ OPS dump utc=%lld n=%d\n", utc, n);
    } else {
        Com_Printf("hzm_ops card <slot> | cardd <row> | close | escape | deploy | dump [utc]\n");
    }
}

/*
====================
CL_HzmOps_Frame - every client frame; the board work runs once a second, the return watcher is a few compares
====================
*/
void CL_HzmOps_Frame(void)
{
    int i;

    if (!s_init) {
        s_init = 1;
        // [user 2026-11-11] the played-contract list is archived: registered here so the config value keeps the flag
        Cvar_Get("ui_opsSpent", "", CVAR_ARCHIVE);
        for (i = 0; i < HZM_OPS_NSLOTS; i++) {
            if (hzmOpsSlots[i].group + 1 > s_ngroups) {
                s_ngroups = hzmOpsSlots[i].group + 1;
            }
        }
        Cmd_AddCommand("hzm_ops", OPS_Cmd_f);
        Cvar_Set("ui_opsLive", "0");              // never carried over from a crashed session
        Cvar_Set("ui_opsCard", "0");
    }

    // ---- the operation in flight
    if (s_state && Cvar_VariableIntegerValue("ui_opsLive") != 1) {
        s_state = 0;                              // cleared from outside (console): stand down
        OPS_AimRestore();
    }
    if (s_state == 1) {
        if (clc.state == CA_ACTIVE) {
            s_state     = 2;
            s_wasActive = 1;
            s_joinAt    = cls.realtime + 1500;
            s_stateAt   = cls.realtime;
        } else if (cls.realtime - s_stateAt > 120000) {
            Com_Printf("^~^~^ OPS deploy timed out - standing down\n");
            s_state = 0;
            Cvar_Set("ui_opsLive", "0");
            OPS_AimRestore();
        }
    } else if (s_state == 2 || s_state == 3) {
        if (clc.state == CA_ACTIVE) {
            if (s_joinAt && cls.realtime >= s_joinAt) {
                s_joinAt = 0;                     // put the player on the contract's side (the team menu is skipped)
                Cbuf_AddText(va("popmenu 0; join_team %s\n", Cvar_VariableString("ui_opsGoSide")));
            }
            const char *res = Cvar_VariableString("ui_opsResult");
            if (s_state == 2 && res[0] && !s_endAt) {
                // the round card / the scoreboard stay up a moment; a Liberation result comes home before the engine's
                // round restart (5 s after the round is called), a refused one (void) at once
                const int libGo = !Q_stricmp(Cvar_VariableString("ui_opsGoMode"), "LIB");
                s_endAt         = cls.realtime + (!Q_stricmp(res, "void") ? 500 : (libGo ? 4500 : 9000));
            }
            if (s_state == 2 && (cl.snap.ps.pm_flags & PMF_INTERMISSION)) {
                if (!s_interAt) {
                    s_interAt = cls.realtime;
                } else if (cls.realtime - s_interAt > 10000 && !s_endAt) {
                    s_endAt = cls.realtime;
                }
            }
            if (s_state == 2 && s_endAt && cls.realtime >= s_endAt) {
                s_state   = 3;
                s_stateAt = cls.realtime;
                Com_Printf("^~^~^ OPS end result=%s - returning to the war map\n", res[0] ? res : "none");
                Cbuf_AddText("disconnect\n");
            }
        } else if (clc.state == CA_DISCONNECTED && cls.realtime - s_stateAt > 400) {
            const char *res = Cvar_VariableString("ui_opsResult");
            s_cardRes  = !Q_stricmp(res, "won") ? 1 : (!Q_stricmp(res, "lost") ? 2 : 0);
            s_cardOpen = s_card.valid ? 1 : 0;
            if (s_cardRes) {
                OPS_Spend(&s_card);               // played, won or lost: off the map once its card is filed away
            }
            s_state    = 0;
            Cvar_Set("ui_opsLive", "0");
            OPS_AimRestore();
            OPS_Board();
            Com_Printf("^~^~^ OPS return card=%d res=%d\n", s_cardOpen, s_cardRes);
            Cbuf_AddText(Cvar_VariableIntegerValue("ui_atticMain") ? "pushmenu hzm_newgame3d\n" : "pushmenu hzm_ngflat\n");
        }
    }

    if (cls.realtime < s_nextTick && s_nextTick - cls.realtime < 2000) {
        return;
    }
    s_nextTick = cls.realtime + 1000;
    if (clc.state == CA_ACTIVE || clc.state == CA_LOADING || clc.state == CA_PRIMED) {
        return;                                   // in a game: the board is a menu thing
    }
    OPS_Board();
}
