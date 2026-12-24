/*
===========================================================================
HZM coop [standins r8 2026-11-29] - BRING-YOUR-OWN-DISC EFFECT OVERRIDES (client only, no protocol change).

User ruling: "I don't want stand ins". A converted disc mission (coop_fl_1_1, coop_ea_1_11, ...) must show the disc's
own muzzle flash, muzzle light and bullet / blood decals - but the player's guns and the engine's impact marks use
STOCK names that every other map shares, and a level pak cannot override a stock name without leaking into every map
(TRAPS T6). So the swap happens here, per map, from a table the converted level pak supplies:

    fx/byo/<mapname>.fxmap          (mapname = the serverinfo mapname, '$spawn' cut, e.g. fx/byo/coop_fl_1_1.fxmap)

A client without the disc conversion has no such file and sees the stock look; every other map is unchanged.
Lines, '//' comments, first matching line wins (put gun-specific lines before generic ones):

    flash    <stock-model> <disc-model> <scale> <alpha> [<gun>]
        a gun's tagspawn / tagspawnlinked block whose model list names <stock-model> (exact path or a path ending
        in "/<stock-model>") spawns <disc-model> at <scale> / <alpha> instead - ONCE per shot: a second flash block
        the same gun runs in the same frame is dropped (the stock kar98 runs three muzsprite blocks; the disc one
        flash). <gun> (optional) = a substring the gun's tiki path must contain ("kar98", "mp40"); "1p" / "3p",
        alone or as a prefix ("1p:kar98"), limits the line to the first-person view gun / the world gun.
    flashoff <stock-model> [<gun>]
        a gun's block naming <stock-model> is dropped (the stock corona_util glows).
    dlight   <r> <g> <b> <radius> <life-seconds> [<gun>]
        a gun's tagdlight (the muzzle light) uses these values.
    dlightoff [<gun>]
        a gun's tagdlight is dropped (the disc gun has no muzzle light).
    (any dlight / dlightoff line also turns off the engine's per-bullet coop muzzle light, coop_muzzleLight, on this map)
    fxlight  <tiki> <r> <g> <b> <radius> <life-seconds>
        the FIRST dynamic light (tagdlight / origindlight / blockdlight) an effect tiki whose path contains <tiki>
        makes in a frame takes these values; the others it makes in that frame are dropped (the disc effect has one
        light). For explosion effects, e.g. "fxlight bazookaexp_base ...".
    entlight <model> <r> <g> <b> <radius> [<step-seconds> <mode> <i0> <i1> ... ]
        an entity drawn with a tiki whose path contains <model> and carrying a constant light (a projectile's
        "dlight") shows this light instead; with a curve the radius is scaled by i[step], stepping every
        <step-seconds>: mode 0 once, 1 loop, 2 ping-pong (up to 48 steps).
    decal    <stock-shader> <disc-shader|-> [<size-mult> [<life-seconds>]]
    markshader <hit-shader> <disc-shader> [<size-mult> [<life-seconds> [unlit]]]
        [collide6] a bullet hole whose trace hit a brush / surface of <hit-shader> (the BSP shader name, e.g. a converted
        map's textures/common/fl_coll_m5s_mark) is drawn with <disc-shader> instead of its surface's bhole_* (or that
        bhole's decal line): the disc's own per-material impact decal where one material's class differs from the
        class its surface family elected. Checked before the decal lines. [fidsmall] "unlit": the mark keeps its
        texture's own colour instead of the light grid's (CG_ImpactMark dolighting off) - the Anchor & Anvil m5
        cracked-glass star is light grey on the disc, and lit by our night grid it vanished on the dark glass.
        an impact mark (CG_ImpactMark: bullet holes bhole_*, blood, blastmark, bounce decals) drawn with
        <stock-shader> draws <disc-shader> at <size-mult> x the size; "-" draws nothing. <life-seconds> > 0: the
        mark fades out and is freed after that long (the disc decal's own life; stock bullet holes never fade).
    fxlightoff <tiki>
        every dynamic light an effect tiki whose path contains <tiki> makes is dropped (the disc effect has none).
    sfx <stock-model> <disc-model>
        [discfx 2026-12-01] the special-effect table (cg_specialfx LoadEffects: bullet hits bh_*, grenade / bazooka
        blasts grenexp_* / bazookaexp_*, ...) loads <disc-model> in place of <stock-model> (exact path or a path ending
        in "/<stock-model>") on this map. Read once per cgame init = per map load, so no other map sees it.
    model <stock-model> <model>
        [night blast 2026-12-24] a model the SERVER spawns (a model configstring: tank / truck / bridge / plane blasts a
        script puts down) is loaded as <model> in place of <stock-model> on this map (same name rule as sfx). Client only:
        the server keeps its own tiki, so <model> needs the same animations in the same order. Read once per cgame init =
        per map load. An older cgame skips the line and draws the stock model.
    hitsfx <hit-shader-prefix> <disc-model|->
        [discfx] a bullet hole whose trace hit a BSP shader whose name starts with <hit-shader-prefix> (and does not go
        on with a digit, so "..._m5" never takes "..._m50") plays <disc-model> instead of its surface's bh_* effect;
        "-" plays no effect (the disc material has none). The hole's sound and decal are unchanged. Up to 32 models.
    muzzlesfx <disc-model>
        [discfx] every gun volley on this map plays <disc-model> at the barrel along the shot (the disc's own muzzle
        puff, which its game code spawns each shot), and the mod's own chance-based smoke wisps (coop_smokeWhip*,
        coop_barrelSmoke) are not drawn here. Shares the 32 extra slots with hitsfx.
    hitsnd <hit-shader-prefix> <sound-alias>
        [flrest102 2026-12-05] a bullet hole whose trace hit a BSP shader whose name starts with <hit-shader-prefix>
        (the same prefix rule as hitsfx) plays <sound-alias> in place of its surface's snd_bh_* sound, at the same
        volume. For a disc material the converter gives its own collision shader while keeping MOHAA's surface type
        (EA 1_11 collision type 5 WoodHollow: SURF_WOOD for steps, decals and bullet physics, but the disc's own
        ProjType_Bullet_WoodHollow impact - EA FIDELITY C182). An older cgame skips the line (unknown directive) and
        keeps the surface's sound.

A "gun" = an emitter whose tiki path starts with models/weapons/ or models/statweapons/.
cg_hzmByoFx 0 = off (stock look), 1 = on (default), 2 = on + a ^~^~^ BYOFX line for each swap (rate-limited).
===========================================================================
*/

#include "cg_local.h"

#define BYOFX_MAX   192 // [discfx] 64 -> 192: per-material hitsfx lines + the sfx swaps
#define BYOFX_CURVE 48
#define BYOFX_HITSFX_MAX 32 // [discfx] extra special-effect slots (cg_specialfx SFX_HZM_EXTRA)

typedef struct {
    int       kind; // 1 flash, 2 flashoff, 3 dlight, 4 decal, 5 dlightoff
    int       view; // 0 any, 1 first-person view gun only, 2 world gun only
    char      key[MAX_QPATH];
    char      repl[MAX_QPATH];
    char      gun[32];
    float     scale, alpha;
    float     rgb[3], radius, life;
    qhandle_t hFrom, hTo;
    int       mode, nCurve;
    float     curve[BYOFX_CURVE];
} byofx_t;

static byofx_t s_fx[BYOFX_MAX];
static int     s_numFx;
static int     s_numDecal;
static int     s_numMarkShader;     // [collide6] markshader lines
static int     s_numHitSfx;         // [discfx] hitsfx lines
static int     s_hits;              // [discfx] hitsfx impacts played
static int     s_numHitSnd;         // [flrest102] hitsnd lines
static int     s_hitSnds;           // [flrest102] hitsnd sounds played
// [discfx] model -> special-effect slot, kept across CG_HzmByoFxInit: the effects are loaded ONCE per cgame init
// (LoadEffects), but CG_ServerRestarted re-reads the fxmap afterwards, which reset every line's slot to -1 and
// silently turned every hitsfx / muzzlesfx off (first in-game test, 2026-12-01)
static struct {
    char model[MAX_QPATH];
    int  slot;
} s_slotMap[BYOFX_HITSFX_MAX];
static int     s_numSlotMap;

static int ByoFx_SlotOf(const char *model)
{
    int i;

    for (i = 0; i < s_numSlotMap; i++) {
        if (!Q_stricmp(s_slotMap[i].model, model)) {
            return s_slotMap[i].slot;
        }
    }
    return -1;
}
static int     s_hitShader = -1;    // [collide6] the BSP shader the bullet-hole trace hit (CG_HzmByoSetHitShader)
static char    s_map[MAX_QPATH];
static cvar_t *cg_hzmByoFx;
static int     s_lastEnt = -2, s_lastTime = -1;
static const void *s_lastTiki;

static int     s_logTime, s_swaps, s_drops, s_lights, s_decals;
static int     s_fxLightTime = -1;
static const void *s_fxLightTiki;

static int ByoFx_On(void)
{
    return s_numFx && cg_hzmByoFx && cg_hzmByoFx->integer;
}

static int ByoFx_IsGun(const char *tiki)
{
    return tiki
        && (!Q_stricmpn(tiki, "models/weapons/", 15) || !Q_stricmpn(tiki, "models/statweapons/", 19));
}

static int ByoFx_ModelMatch(const char *model, const char *key)
{
    size_t lm = strlen(model), lk = strlen(key);

    if (!Q_stricmp(model, key)) {
        return 1;
    }
    return lm > lk && model[lm - lk - 1] == '/' && !Q_stricmp(model + lm - lk, key);
}

static int ByoFx_GunMatch(const byofx_t *f, const char *tiki, int firstPerson)
{
    if ((f->view == 1 && !firstPerson) || (f->view == 2 && firstPerson)) {
        return 0;
    }
    return !f->gun[0] || Q_stristr(tiki, f->gun) != NULL;
}

// "1p" / "3p" alone or as a "1p:" / "3p:" prefix of the <gun> field
static void ByoFx_SplitView(byofx_t *f)
{
    int skip;

    if ((f->gun[0] == '1' || f->gun[0] == '3') && (f->gun[1] == 'p' || f->gun[1] == 'P')
        && (!f->gun[2] || f->gun[2] == ':')) {
        f->view = f->gun[0] == '1' ? 1 : 2;
        skip    = f->gun[2] ? 3 : 2;
        memmove(f->gun, f->gun + skip, strlen(f->gun + skip) + 1);
    }
}

static void ByoFx_Log(const char *what, const char *a, const char *b)
{
    if (cg_hzmByoFx->integer < 2 || cg.time - s_logTime < 500) {
        return;
    }
    s_logTime = cg.time;
    cgi.Printf(
        "^~^~^ BYOFX %s %s -> %s | swaps %d drops %d lights %d decals %d\n",
        what,
        a,
        b,
        s_swaps,
        s_drops,
        s_lights,
        s_decals
    );
}

void CG_HzmByoFxInit(void)
{
    const char *info;
    char        path[MAX_QPATH + 16], *p, *buf;
    char       *text, *next;
    const char *tok;
    long        len;

    s_numFx = s_numDecal = s_numMarkShader = s_numHitSfx = s_numHitSnd = 0;
    s_hitShader = -1;
    s_lastEnt = -2;
    s_lastTime = -1;
    s_lastTiki = NULL;
    s_swaps = s_drops = s_lights = s_decals = 0;
    cg_hzmByoFx = cgi.Cvar_Get("cg_hzmByoFx", "1", CVAR_ARCHIVE);

    info = CG_ConfigString(CS_SERVERINFO);
    Q_strncpyz(s_map, Info_ValueForKey(info, "mapname"), sizeof(s_map));
    p = strchr(s_map, '$');
    if (p) {
        *p = 0;
    }
    if (!s_map[0]) {
        return;
    }
    Com_sprintf(path, sizeof(path), "fx/byo/%s.fxmap", s_map);
    len = cgi.FS_ReadFile(path, (void **)&buf, qtrue);
    if (len <= 0 || !buf) {
        return;
    }

    // one line at a time: COM_ParseExt(.., qfalse) steps OVER the line break when a line has fewer tokens than read,
    // so tokenising the whole buffer swallowed the line after any line with an optional argument left out
    next = buf;
    while (*next && s_numFx < BYOFX_MAX) {
        byofx_t *f;
        char     line[2048];
        int      ll = 0;

        while (*next && *next != '\n' && ll < (int)sizeof(line) - 1) {
            line[ll++] = *next++;
        }
        while (*next && *next != '\n') {
            next++;
        }
        if (*next) {
            next++;
        }
        line[ll] = 0;
        text     = line;
        tok      = COM_ParseExt(&text, qfalse);
        if (!tok[0]) {
            continue;
        }
        f = &s_fx[s_numFx];
        memset(f, 0, sizeof(*f));
        if (!Q_stricmp(tok, "flash")) {
            f->kind = 1;
        } else if (!Q_stricmp(tok, "flashoff")) {
            f->kind = 2;
        } else if (!Q_stricmp(tok, "dlight")) {
            f->kind = 3;
        } else if (!Q_stricmp(tok, "decal")) {
            f->kind = 4;
        } else if (!Q_stricmp(tok, "dlightoff")) {
            f->kind = 5;
        } else if (!Q_stricmp(tok, "fxlight")) {
            f->kind = 6;
        } else if (!Q_stricmp(tok, "entlight")) {
            f->kind = 7;
        } else if (!Q_stricmp(tok, "fxlightoff")) {
            f->kind = 8;
        } else if (!Q_stricmp(tok, "markshader")) {
            f->kind = 9;
        } else if (!Q_stricmp(tok, "sfx")) {
            f->kind = 10; // [discfx]
        } else if (!Q_stricmp(tok, "hitsfx")) {
            f->kind = 11; // [discfx]
        } else if (!Q_stricmp(tok, "muzzlesfx")) {
            f->kind = 12; // [discfx]
        } else if (!Q_stricmp(tok, "hitsnd")) {
            f->kind = 13; // [flrest102] hitsnd <hit-shader-prefix> <sound-alias>
        } else if (!Q_stricmp(tok, "model")) {
            f->kind = 14; // [night blast] model <stock-model> <model>
        } else {
            cgi.Printf("^~^~^ BYOFX %s: unknown directive '%s' (line skipped)\n", path, tok);
            
            continue;
        }

#define NEXT() COM_ParseExt(&text, qfalse)
        switch (f->kind) {
        case 1:
            Q_strncpyz(f->key, NEXT(), sizeof(f->key));
            Q_strncpyz(f->repl, NEXT(), sizeof(f->repl));
            f->scale = atof(NEXT());
            f->alpha = atof(NEXT());
            Q_strncpyz(f->gun, NEXT(), sizeof(f->gun));
            ByoFx_SplitView(f);
            if (!f->key[0] || !f->repl[0] || f->scale <= 0) {
                f->kind = 0;
            } else {
                cgi.R_RegisterModel(f->repl);
            }
            break;
        case 2:
            Q_strncpyz(f->key, NEXT(), sizeof(f->key));
            Q_strncpyz(f->gun, NEXT(), sizeof(f->gun));
            ByoFx_SplitView(f);
            if (!f->key[0]) {
                f->kind = 0;
            }
            break;
        case 3:
            f->rgb[0] = atof(NEXT());
            f->rgb[1] = atof(NEXT());
            f->rgb[2] = atof(NEXT());
            f->radius = atof(NEXT());
            f->life   = atof(NEXT());
            Q_strncpyz(f->gun, NEXT(), sizeof(f->gun));
            ByoFx_SplitView(f);
            if (f->radius <= 0 || f->life <= 0) {
                f->kind = 0;
            }
            break;
        case 5:
            Q_strncpyz(f->gun, NEXT(), sizeof(f->gun));
            ByoFx_SplitView(f);
            break;
        case 8:
            Q_strncpyz(f->key, NEXT(), sizeof(f->key));
            if (!f->key[0]) {
                f->kind = 0;
            }
            break;
        case 6:
        case 7:
            Q_strncpyz(f->key, NEXT(), sizeof(f->key));
            f->rgb[0] = atof(NEXT());
            f->rgb[1] = atof(NEXT());
            f->rgb[2] = atof(NEXT());
            f->radius = atof(NEXT());
            if (f->kind == 6) {
                f->life = atof(NEXT());
                if (!f->key[0] || f->radius <= 0 || f->life <= 0) {
                    f->kind = 0;
                }
                break;
            }
            tok = NEXT();
            f->life = tok[0] ? atof(tok) : 0; // step seconds
            tok     = NEXT();
            f->mode = tok[0] ? atoi(tok) : 1;
            for (;;) {
                tok = NEXT();
                if (!tok[0] || f->nCurve >= BYOFX_CURVE) {
                    break;
                }
                f->curve[f->nCurve++] = atof(tok);
            }
            if (!f->key[0] || f->radius <= 0 || (f->nCurve && f->life <= 0)) {
                f->kind = 0;
            }
            break;
        case 9:
            // [collide6] markshader <hit-shader> <disc-shader> [mult] [life]: key = the BSP shader name the trace hit
            Q_strncpyz(f->key, NEXT(), sizeof(f->key));
            Q_strncpyz(f->repl, NEXT(), sizeof(f->repl));
            tok = NEXT();
            f->scale = tok[0] ? atof(tok) : 1.0f;
            tok = NEXT();
            f->life = tok[0] ? atof(tok) : 0;
            tok     = NEXT();
            f->mode = !Q_stricmp(tok, "unlit"); // [fidsmall] 1 = drawn unlit (CG_HzmByoDecalUnlit)
            if (!f->key[0] || !f->repl[0] || !strcmp(f->repl, "-") || f->scale <= 0) {
                f->kind = 0;
                break;
            }
            f->hTo = cgi.R_RegisterShader(f->repl);
            if (!f->hTo) {
                f->kind = 0;
            } else {
                s_numDecal++;
                s_numMarkShader++;
            }
            break;
        case 10:
        case 11:
        case 12:
        case 14:
            // [night blast] model <stock-model> <model>: read like sfx
            // [discfx] sfx <stock-model> <disc-model> / hitsfx <hit-shader-prefix> <disc-model|-> / muzzlesfx <disc-model>
            if (f->kind != 12) {
                Q_strncpyz(f->key, NEXT(), sizeof(f->key));
            } else {
                Q_strncpyz(f->key, "muzzle", sizeof(f->key));
            }
            Q_strncpyz(f->repl, NEXT(), sizeof(f->repl));
            f->mode = -1; // hitsfx: the special-effect slot, set by cg_specialfx LoadEffects
            if (!f->key[0] || !f->repl[0] || ((f->kind == 10 || f->kind == 14) && !strcmp(f->repl, "-"))) {
                f->kind = 0;
            } else if (f->kind == 11 || f->kind == 12) {
                s_numHitSfx++;
                f->mode = ByoFx_SlotOf(f->repl); // [discfx] a re-read keeps the slot LoadEffects gave this model
            }
            break;
        case 13:
            // [flrest102] hitsnd <hit-shader-prefix> <sound-alias>
            Q_strncpyz(f->key, NEXT(), sizeof(f->key));
            Q_strncpyz(f->repl, NEXT(), sizeof(f->repl));
            if (!f->key[0] || !f->repl[0]) {
                f->kind = 0;
            } else {
                s_numHitSnd++;
            }
            break;
        case 4:
            Q_strncpyz(f->key, NEXT(), sizeof(f->key));
            Q_strncpyz(f->repl, NEXT(), sizeof(f->repl));
            tok = NEXT();
            f->scale = tok[0] ? atof(tok) : 1.0f;
            tok = NEXT();
            f->life = tok[0] ? atof(tok) : 0; // seconds, 0 = the engine's own
            if (!f->key[0] || !f->repl[0] || f->scale <= 0) {
                f->kind = 0;
                break;
            }
            f->hFrom = cgi.R_RegisterShader(f->key);
            f->hTo   = strcmp(f->repl, "-") ? cgi.R_RegisterShader(f->repl) : 0;
            if (!f->hFrom) {
                f->kind = 0;
            } else {
                s_numDecal++;
            }
            break;
        }
#undef NEXT
        if (f->kind) {
            s_numFx++;
        } else {
            cgi.Printf("^~^~^ BYOFX %s: a malformed line was skipped\n", path);
        }
    }
    cgi.FS_FreeFile(buf);
    cgi.Printf("^~^~^ BYOFX %s: %d overrides (%d decals)\n", path, s_numFx, s_numDecal);
}

/*
CG_HzmByoFlash - called by EndTagSpawn for every tagspawn / tagspawnlinked block before it spawns.
models: the block's model list. -> 0 = untouched, 1 = replace (outModel / outScale / outAlpha), 2 = drop the block.
*/
int CG_HzmByoFlash(
    const char  *tikiName,
    const void  *tiki,
    int          entnum,
    int          firstPerson,
    const char **models,
    int          numModels,
    const char **outModel,
    float       *outScale,
    float       *outAlpha
)
{
    int i, m;

    if (!ByoFx_On() || !ByoFx_IsGun(tikiName)) {
        return 0;
    }
    for (i = 0; i < s_numFx; i++) {
        const byofx_t *f = &s_fx[i];

        if ((f->kind != 1 && f->kind != 2) || !ByoFx_GunMatch(f, tikiName, firstPerson)) {
            continue;
        }
        for (m = 0; m < numModels; m++) {
            if (!ByoFx_ModelMatch(models[m], f->key)) {
                continue;
            }
            if (f->kind == 2) {
                s_drops++;
                return 2;
            }
            if (s_lastEnt == entnum && s_lastTiki == tiki && s_lastTime == cg.time) {
                s_drops++; // a second flash block of the same shot
                return 2;
            }
            s_lastEnt  = entnum;
            s_lastTiki = tiki;
            s_lastTime = cg.time;
            *outModel  = f->repl;
            *outScale  = f->scale;
            *outAlpha  = f->alpha;
            s_swaps++;
            ByoFx_Log(firstPerson ? "flash 1p" : "flash 3p", models[m], f->repl);
            return 1;
        }
    }
    return 0;
}

/*
CG_HzmByoDlight - called by TagDynamicLight. -> 1 when this gun's light takes the disc values, 2 = no light.
*/
int CG_HzmByoDlight(const char *tikiName, int firstPerson, float *rgb, float *radius, float *lifeSeconds)
{
    int i;

    if (!ByoFx_On() || !ByoFx_IsGun(tikiName)) {
        return 0;
    }
    for (i = 0; i < s_numFx; i++) {
        const byofx_t *f = &s_fx[i];

        if ((f->kind != 3 && f->kind != 5) || !ByoFx_GunMatch(f, tikiName, firstPerson)) {
            continue;
        }
        if (f->kind == 5) {
            s_drops++;
            return 2;
        }
        VectorCopy(f->rgb, rgb);
        *radius      = f->radius;
        *lifeSeconds = f->life;
        s_lights++;
        ByoFx_Log("dlight", tikiName, "disc");
        return 1;
    }
    return 0;
}

/*
CG_HzmByoFxSetEffect - a special effect (cg_specialfx.cpp: explosions, impacts) runs its commands with no current tiki;
it names its model here while they run, so fxlight / fxlightoff can match it (NULL = none running).
*/
static const char *s_effName;
static const void *s_effKey;

void CG_HzmByoFxSetEffect(const char *model, const void *key)
{
    s_effName = model;
    s_effKey  = key;
}

const char *CG_HzmByoFxEffectName(void)
{
    return s_effName;
}

const void *CG_HzmByoFxEffectKey(void)
{
    return s_effKey;
}

/*
CG_HzmByoGunLightsOwned - 1 when this map's fxmap sets the gun lights (any dlight / dlightoff line): the engine's own
per-bullet coop muzzle light (cg_parsemsg, coop_muzzleLight) is then skipped, so a disc gun with no light shows none and
a disc gun with a light shows only its own. The bullet message names no gun, so this is per map, not per gun.
*/
int CG_HzmByoGunLightsOwned(void)
{
    int i;

    if (!ByoFx_On()) {
        return 0;
    }
    for (i = 0; i < s_numFx; i++) {
        if (s_fx[i].kind == 3 || s_fx[i].kind == 5) {
            return 1;
        }
    }
    return 0;
}

/*
CG_HzmByoBlastLightsOwned - 1 when this map's fxmap sets explosion lights (any fxlight / fxlightoff line): the engine's
own orange coop explosion light (cg_parsemsg, coop_explLight) is then skipped, so a blast shows only the disc's light.
*/
int CG_HzmByoBlastLightsOwned(void)
{
    int i;

    if (!ByoFx_On()) {
        return 0;
    }
    for (i = 0; i < s_numFx; i++) {
        if (s_fx[i].kind == 6 || s_fx[i].kind == 8) {
            return 1;
        }
    }
    return 0;
}

/*
CG_HzmByoDecal - called by CG_ImpactMark. -> the shader to draw (0 = none); *sizeMult scales the mark.
*/
qhandle_t CG_HzmByoDecal(qhandle_t shader, float *sizeMult)
{
    int i;

    *sizeMult = 1.0f;
    if (!s_numDecal || !cg_hzmByoFx || !cg_hzmByoFx->integer || !shader) {
        return shader;
    }
    // [collide6] a markshader line for the shader the bullet's trace hit wins over the surface's decal line
    if (s_numMarkShader && s_hitShader >= 0) {
        baseshader_t *bs = cgi.GetShader(s_hitShader);

        if (bs && bs->shader[0]) {
            for (i = 0; i < s_numFx; i++) {
                const byofx_t *f = &s_fx[i];

                if (f->kind == 9 && !Q_stricmp(f->key, bs->shader)) {
                    *sizeMult = f->scale;
                    s_decals++;
                    ByoFx_Log("markshader", f->key, f->repl);
                    return f->hTo;
                }
            }
        }
    }
    for (i = 0; i < s_numFx; i++) {
        const byofx_t *f = &s_fx[i];

        if (f->kind == 4 && f->hFrom == shader) {
            *sizeMult = f->scale;
            s_decals++;
            ByoFx_Log("decal", f->key, f->repl);
            return f->hTo;
        }
    }
    return shader;
}

/*
CG_HzmByoFxLight - called by the dynamic-light commands of any tiki (tagdlight / origindlight / blockdlight).
-> 0 untouched, 1 = take rgb / radius / lifeSeconds, 2 = drop this light (a later light of the same effect, same frame).
*/
int CG_HzmByoFxLight(const char *tikiName, const void *tiki, float *rgb, float *radius, float *lifeSeconds)
{
    int i;

    if (!ByoFx_On() || !tikiName) {
        return 0;
    }
    for (i = 0; i < s_numFx; i++) {
        const byofx_t *f = &s_fx[i];

        if ((f->kind != 6 && f->kind != 8) || !Q_stristr(tikiName, f->key)) {
            continue;
        }
        if (f->kind == 8) {
            s_drops++;
            return 2;
        }
        if (s_fxLightTiki == tiki && s_fxLightTime == cg.time) {
            s_drops++;
            return 2;
        }
        s_fxLightTiki = tiki;
        s_fxLightTime = cg.time;
        VectorCopy(f->rgb, rgb);
        *radius      = f->radius;
        *lifeSeconds = f->life;
        s_lights++;
        ByoFx_Log("fxlight", tikiName, "disc");
        return 1;
    }
    return 0;
}

/*
CG_HzmByoEntLight - called by CG_EntityEffects for an entity with a constant light. -> 1 = draw rgb / *radius instead.
*/
int CG_HzmByoEntLight(const char *tikiName, float *rgb, float *radius)
{
    int i, step, n;

    if (!ByoFx_On() || !tikiName) {
        return 0;
    }
    for (i = 0; i < s_numFx; i++) {
        const byofx_t *f = &s_fx[i];
        float          k = 1.0f;

        if (f->kind != 7 || !Q_stristr(tikiName, f->key)) {
            continue;
        }
        n = f->nCurve;
        if (n > 0) {
            step = (int)(cg.time / (f->life * 1000.0f));
            if (f->mode == 2 && n > 1) {
                step %= 2 * (n - 1);
                if (step >= n) {
                    step = 2 * (n - 1) - step;
                }
            } else if (f->mode == 0) {
                step = n - 1; // "once" has no start time here: hold the last step
            } else {
                step %= n;
            }
            k = f->curve[step];
        }
        VectorCopy(f->rgb, rgb);
        *radius = f->radius * k;
        return 1;
    }
    return 0;
}

/*
CG_HzmByoDecalLife - the life in ms of a mark drawn with this (already remapped) shader, 0 = the engine's own rule.
*/
int CG_HzmByoDecalLife(qhandle_t shader)
{
    int i;

    if (!s_numDecal || !shader) {
        return 0;
    }
    for (i = 0; i < s_numFx; i++) {
        if ((s_fx[i].kind == 4 || s_fx[i].kind == 9) && s_fx[i].hTo == shader && s_fx[i].life > 0) {
            return (int)(s_fx[i].life * 1000.0f);
        }
    }
    return 0;
}

/*
CG_HzmByoDecalUnlit - [fidsmall] 1 when the markshader line that drew this (already remapped) shader says "unlit".
*/
int CG_HzmByoDecalUnlit(qhandle_t shader)
{
    int i;

    if (!s_numMarkShader || !shader) {
        return 0;
    }
    for (i = 0; i < s_numFx; i++) {
        if (s_fx[i].kind == 9 && s_fx[i].hTo == shader && s_fx[i].mode == 1) {
            return 1;
        }
    }
    return 0;
}

/*
CG_HzmByoSetHitShader - [collide6] CG_MakeBulletHole names the BSP shader its trace hit (-1 = none) around its
CG_ImpactMark call, so CG_HzmByoDecal can apply a markshader line keyed on it.
*/
void CG_HzmByoSetHitShader(int shaderNum)
{
    s_hitShader = shaderNum;
}

/*
CG_HzmByoHoleLog - [fidsmall, bug-11905] cg_hzmByoFx 3 (developer aid, unthrottled): one line per bullet hole - the
BSP shader its trace hit, the surface / content flags, the entity, the hole family and what happened to it
(stage: "skip" = no mark tried, "mark" = CG_ImpactMark called). CG_HzmByoMarkLog: the decal CG_ImpactMark drew
and how many surface fragments it landed on (0 = projected onto nothing).
*/
void CG_HzmByoHoleLog(
    const char *stage, int shaderNum, int surfaceFlags, int contents, int entityNum, const float *endpos, const char *hole,
    float radius
)
{
    const char *name = "-";

    if (!cg_hzmByoFx || cg_hzmByoFx->integer < 3) {
        return;
    }
    if (shaderNum >= 0) {
        baseshader_t *bs = cgi.GetShader(shaderNum);
        if (bs && bs->shader[0]) {
            name = bs->shader;
        }
    }
    cgi.Printf(
        "^~^~^ BYOHIT %s shader %s surf 0x%x cont 0x%x ent %d at ( %.1f %.1f %.1f ) hole %s r %.2f\n",
        stage,
        name,
        surfaceFlags,
        contents,
        entityNum,
        endpos[0],
        endpos[1],
        endpos[2],
        hole,
        radius
    );
}

void CG_HzmByoMarkLog(qhandle_t stock, qhandle_t drawn, int numFragments, const float *origin)
{
    if (!cg_hzmByoFx || cg_hzmByoFx->integer < 3) {
        return;
    }
    cgi.Printf(
        "^~^~^ BYOMARK stock %d drawn %d%s fragments %d at ( %.1f %.1f %.1f )\n",
        stock,
        drawn,
        drawn != stock ? " (disc decal)" : "",
        numFragments,
        origin[0],
        origin[1],
        origin[2]
    );
}

/*
[discfx 2026-12-01] CG_HzmByoSfxModel - called by cg_specialfx LoadEffects for each special effect's model:
-> the disc model an "sfx" line names for it on this map, or NULL (keep the stock one).
*/
const char *CG_HzmByoSfxModel(const char *model)
{
    int i;

    if (!ByoFx_On() || !model) {
        return NULL;
    }
    for (i = 0; i < s_numFx; i++) {
        if (s_fx[i].kind == 10 && ByoFx_ModelMatch(model, s_fx[i].key)) {
            ByoFx_Log("sfx", model, s_fx[i].repl);
            return s_fx[i].repl;
        }
    }
    return NULL;
}

/*
[night blast 2026-12-24] CG_HzmByoServerModel - called by CG_ProcessConfigString for each model the server uses:
-> the model a "model" line names for it on this map, or the same name.
*/
const char *CG_HzmByoServerModel(const char *model)
{
    int i;

    if (!ByoFx_On() || !model) {
        return model;
    }
    for (i = 0; i < s_numFx; i++) {
        if (s_fx[i].kind == 14 && ByoFx_ModelMatch(model, s_fx[i].key)) {
            if (cg_hzmByoFx->integer >= 2) {
                cgi.Printf("^~^~^ BYOFX model %s -> %s\n", model, s_fx[i].repl);
            }
            return s_fx[i].repl;
        }
    }
    return model;
}

/*
[discfx] the hitsfx models, in line order: LoadEffects loads model n ("-" = none) into an extra special-effect slot
and names the slot back (CG_HzmByoHitSfxSetSlot).
*/
int CG_HzmByoHitSfxNum(void)
{
    return ByoFx_On() ? s_numHitSfx : 0;
}

const char *CG_HzmByoHitSfxModel(int n)
{
    int i;

    for (i = 0; i < s_numFx; i++) {
        if ((s_fx[i].kind == 11 || s_fx[i].kind == 12) && n-- == 0) {
            return s_fx[i].repl;
        }
    }
    return NULL;
}

void CG_HzmByoHitSfxSetSlot(int n, int slot)
{
    int i;

    for (i = 0; i < s_numFx; i++) {
        if ((s_fx[i].kind == 11 || s_fx[i].kind == 12) && n-- == 0) {
            s_fx[i].mode = slot;
            if (ByoFx_SlotOf(s_fx[i].repl) < 0 && s_numSlotMap < BYOFX_HITSFX_MAX) {
                Q_strncpyz(s_slotMap[s_numSlotMap].model, s_fx[i].repl, sizeof(s_slotMap[0].model));
                s_slotMap[s_numSlotMap++].slot = slot;
            }
            return;
        }
    }
}

/*
[discfx] CG_HzmByoHitSfx - CG_MakeBulletHole asks, for the BSP shader its trace hit: -> -2 = no hitsfx line (the
surface's own bh_* effect), -1 = the disc material plays no effect, >= 0 = the special-effect slot to play instead.
*/
int CG_HzmByoHitSfx(int shaderNum)
{
    baseshader_t *bs;
    int           i;

    if (!s_numHitSfx || shaderNum < 0 || !ByoFx_On()) {
        return -2;
    }
    bs = cgi.GetShader(shaderNum);
    if (!bs || !bs->shader[0]) {
        return -2;
    }
    for (i = 0; i < s_numFx; i++) {
        const byofx_t *f = &s_fx[i];
        size_t         lk;

        if (f->kind != 11) {
            continue;
        }
        lk = strlen(f->key);
        if (Q_stricmpn(bs->shader, f->key, lk) || (bs->shader[lk] >= '0' && bs->shader[lk] <= '9')) {
            continue;
        }
        if (!strcmp(f->repl, "-")) {
            return -1;
        }
        if (f->mode >= 0) {
            static int s_hitLogTime = -100000; // [discfx] its own rate limit: the hole's decal line logs in the same frame
            s_hits++;
            if (cg_hzmByoFx->integer >= 2 && cg.time - s_hitLogTime >= 500) {
                s_hitLogTime = cg.time;
                cgi.Printf("^~^~^ BYOFX hitsfx %s -> %s | hits %d\n", bs->shader, f->repl, s_hits);
            }
            return f->mode;
        }
        return -2;
    }
    return -2;
}

/*
[flrest102] CG_HzmByoHitSnd - the bullet-hole sound code asks, for the BSP shader its trace hit: -> NULL = no hitsnd
line (the surface's own snd_bh_* alias), else the alias to play in its place (EA FIDELITY C182)
*/
const char *CG_HzmByoHitSnd(int shaderNum)
{
    baseshader_t *bs;
    int           i;

    if (!s_numHitSnd || shaderNum < 0 || !ByoFx_On()) {
        return NULL;
    }
    bs = cgi.GetShader(shaderNum);
    if (!bs || !bs->shader[0]) {
        return NULL;
    }
    for (i = 0; i < s_numFx; i++) {
        const byofx_t *f = &s_fx[i];
        size_t         lk;

        if (f->kind != 13) {
            continue;
        }
        lk = strlen(f->key);
        if (Q_stricmpn(bs->shader, f->key, lk) || (bs->shader[lk] >= '0' && bs->shader[lk] <= '9')) {
            continue;
        }
        s_hitSnds++;
        if (cg_hzmByoFx->integer >= 2) {
            cgi.Printf("^~^~^ BYOFX hitsnd %s -> %s | sounds %d t %d\n", bs->shader, f->repl, s_hitSnds, cg.time);
        }
        return f->repl;
    }
    return NULL;
}

/*
[discfx] CG_HzmByoMuzzleSfx - the gun-volley code asks: -> -2 = no muzzlesfx line (the mod's own smoke wisps), >= 0 =
the special-effect slot of the disc's muzzle puff (played every volley; the wisps are then skipped).
*/
int CG_HzmByoMuzzleSfx(void)
{
    int i;

    if (!s_numHitSfx || !ByoFx_On()) {
        return -2;
    }
    for (i = 0; i < s_numFx; i++) {
        if (s_fx[i].kind == 12) {
            return s_fx[i].mode >= 0 ? s_fx[i].mode : -2;
        }
    }
    return -2;
}
