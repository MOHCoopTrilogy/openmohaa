/*
===========================================================================
cg_ammohud.cpp - HZM coop [ammohud, user 2026-12-27]: the ammunition corner, "Loaded and spare".

The picture of what the held gun is loaded with, cut open, every shot taking one round out of it; beside it "x10", the
spare containers. No digits for the rounds in the gun. Which gun has which container is coop_mod/ammo_containers.txt in the
mod, written by gen_ammo_containers.py from the weapon files. Everything is drawn from the player state every frame, so a
followed player and a recording show the right thing and nothing new is sent.

Units: 1 unit = 1 pixel at 1080 lines. A picture stands on y = 0 with its right edge at x = 0. The pictures are white with
a dark edge baked in and get their colour from R_SetColor. tools/ammo_layout.py (offline sheets) holds the same numbers.

coop_ammoHud: 2 Detailed (default), 1 Simple (a full picture and the spare count), 0 Off (a machine gun's heat stays).

HEAT [user 2026-12-27: "I like C, this should only impact mgs, 30 cal, belt fed weapons, heavy machine guns"]: a barrel over
the ammunition that fills as the gun heats. CG_DrawMGHeat (cg_drawtools.cpp) knows the heat, this file draws it.
===========================================================================
*/

#include "cg_local.h"

extern "C" {
    qboolean CG_UseKeyLabel(char *out, int outSize);                      // cg_coopfeed.c
    void     CG_DrawPadLabel(float x, float y, float size, const char *label, float alpha);
}

typedef enum {
    AK_NONE, AK_BOX, AK_PISTOLMAG, AK_ENBLOC, AK_STRIPPER, AK_DRUM, AK_PAN, AK_CYLINDER, AK_SHELLS, AK_BELT,
    AK_ROCKET, AK_FAUST, AK_PIAT, AK_RGREN, AK_FRAG, AK_STICK, AK_SMOKE, AK_MINE, AK_NUM
} ammoKind_t;
static const char *const s_kindNames[AK_NUM] = {
    "none", "box", "pistolmag", "enbloc", "stripper", "drum", "pan", "cylinder", "shells", "belt",
    "rocket", "panzerfaust", "piat", "riflegrenade", "frag", "stick", "smoke", "mine"
};

typedef enum {
    AS_RD_PISTOL, AS_RD_RIFLE, AS_RD_PISTOL_L, AS_RD_UP, AS_RD_BELT, AS_RD_DOT, AS_RD_CHAM, AS_RD_SHELL, AS_RD_SHELL_UP,
    AS_BOX0, AS_BOX1, AS_BOX2, AS_PISTOL, AS_DRUM, AS_PAN, AS_CYL6, AS_CYL7, AS_GARAND, AS_SIX, AS_RAIL, AS_TUBE, AS_BREECH,
    AS_ROCKET, AS_FAUST, AS_PIAT, AS_RGREN, AS_FRAG, AS_STICK, AS_SMOKE, AS_MINE, AS_BELT_BAR, AS_BELT_SLOT,
    AS_REST0, AS_REST1, AS_MG0, AS_MG1, AS_KEY,
    AS_HBARREL, AS_HFILL, AS_HLOCK, AS_HSTEAM, AS_NUM
} ammoSprite_t;

// name, size in units including the 2 unit margin on every side (gen_ammo_art.py prints these)
#define SPR_PAD 2.0f
static struct {
    const char *name;
    float       w, h;
    qhandle_t   sh;
} s_spr[AS_NUM] = {
    {"rd_pistol", 21, 10}, {"rd_rifle", 24, 10}, {"rd_pistol_l", 32, 13}, {"rd_up", 13, 50}, {"rd_belt", 9, 38},
    {"rd_dot", 12, 12}, {"rd_cham", 20, 20}, {"rd_shell", 25, 17}, {"rd_shell_up", 19, 46},
    {"mag_box0", 48, 100}, {"mag_box1", 53, 100}, {"mag_box2", 58, 100}, {"mag_pistol", 39, 84}, {"mag_drum", 94, 100},
    {"mag_pan", 94, 100}, {"mag_cyl6", 70, 70}, {"mag_cyl7", 70, 70}, {"clip_garand", 78, 34}, {"clip_six", 66, 34},
    {"clip_rail", 64, 11}, {"mag_tube", 120, 23}, {"clip_breech", 48, 13},
    {"it_rocket", 102, 30}, {"it_faust", 104, 30}, {"it_piat", 96, 32}, {"it_rgren", 34, 82}, {"it_frag", 56, 78},
    {"it_stick", 28, 96}, {"it_smoke", 50, 82}, {"it_mine", 82, 44}, {"belt_bar", 12, 9}, {"belt_slot", 12, 9},
    {"mt_rest0", 80, 48}, {"mt_rest1", 80, 48}, {"mt_mg0", 80, 48}, {"mt_mg1", 80, 48}, {"mt_key", 30, 30},
    {"ht_barrel", 112, 17}, {"ht_fill", 112, 17}, {"ht_lock", 18, 22}, {"ht_steam", 12, 24},
};

// what a sprite is, for its colour
typedef enum { AR_BODY, AR_ROUND, AR_MARKED, AR_GHOST, AR_SLOT } ammoRole_t;
typedef struct {
    byte  spr, role;
    float x, y, w, h;
} ammoQuad_t;

#define AMMO_MAXQUADS 160
static ammoQuad_t s_q[AMMO_MAXQUADS];
static int        s_nq;

typedef struct {
    char  name[48];
    byte  kind, stack, curve;
    short cap;
} ammoRow_t;
#define AMMO_MAXROWS 256
static ammoRow_t s_rows[AMMO_MAXROWS];
static int       s_nRows   = 0;
static qboolean  s_bLoaded = qfalse;
// guns on mounts, by name (the "mount" / "vmg" / "cannon" lines of the same file)
typedef enum { MK_UNKNOWN, MK_MOUNT, MK_VEHMG, MK_CANNON } mountKind_t;
static struct {
    char name[48];
    int  kind;
} s_mounts[64];
static int        s_nMounts  = 0;
static float      s_fPicLeft = 0.0f; // left edge of the full picture, units from the picture's right edge (the mount prompt stands there)

static const vec3_t colGold  = {0.878f, 0.702f, 0.290f};
static const vec3_t colBody  = {0.808f, 0.651f, 0.290f};
static const vec3_t colCream = {0.941f, 0.910f, 0.824f};
static const vec3_t colAmber = {1.000f, 0.502f, 0.102f};
static const vec3_t colRed   = {0.910f, 0.188f, 0.141f};

// ---- the corner's place, in units from the right / bottom edge of the screen
#define CORNER_RIGHT  40.0f // right edge of the number's column
#define CORNER_BOTTOM 66.0f // the line the picture stands on: clear of the heat bar (its top is 24 up)
#define CORNER_TEXTW  64.0f
#define CORNER_GAP    10.0f
#define CORNER_TEXTK  2.7f

static float AmmoScale(void)
{
    return cgs.glconfig.vidHeight / 1080.0f;
}

static void AmmoLoad(void)
{
    char       *buf = NULL;
    const char *p, *e;
    long        len;
    int         i;

    if (s_bLoaded) {
        return;
    }
    s_bLoaded = qtrue;
    s_nRows   = 0;
    s_nMounts = 0;
    len       = cgi.FS_ReadFile("coop_mod/ammo_containers.txt", (void **)&buf, qtrue);
    if (len <= 0 || !buf) {
        cgi.Printf("ammo corner: coop_mod/ammo_containers.txt not found, containers are guessed from the magazine size\n");
        return;
    }
    for (p = buf; *p && s_nRows < AMMO_MAXROWS; p = *e ? e + 1 : e) {
        char        line[160], kind[24];
        const char *q1;
        char       *q2;
        int         stack, curve, cap;

        e = strchr(p, '\n');
        if (!e) {
            e = p + strlen(p);
        }
        if (e - p >= (int)sizeof(line) || !strncmp(p, "//", 2)) {
            continue;
        }
        memcpy(line, p, e - p);
        line[e - p] = 0;
        if (sscanf(line, "%23s %d %d %d", kind, &stack, &curve, &cap) != 4 || !(q1 = strchr(line, '"'))) {
            continue;
        }
        q2 = strrchr(line, '"');
        if (q2 <= q1) {
            continue;
        }
        *q2 = 0;
        i = !Q_stricmp(kind, "mount") ? MK_MOUNT : !Q_stricmp(kind, "vmg") ? MK_VEHMG : !Q_stricmp(kind, "cannon") ? MK_CANNON : MK_UNKNOWN;
        if (i != MK_UNKNOWN) {
            if (s_nMounts < (int)ARRAY_LEN(s_mounts)) {
                Q_strncpyz(s_mounts[s_nMounts].name, q1 + 1, sizeof(s_mounts[0].name));
                s_mounts[s_nMounts++].kind = i;
            }
            continue;
        }
        for (i = 0; i < AK_NUM && Q_stricmp(kind, s_kindNames[i]); i++) {}
        if (i == AK_NUM) {
            cgi.Printf("ammo corner: unknown container '%s' for %s\n", kind, q1 + 1);
            continue;
        }
        Q_strncpyz(s_rows[s_nRows].name, q1 + 1, sizeof(s_rows[0].name));
        s_rows[s_nRows].kind  = i;
        s_rows[s_nRows].stack = stack;
        s_rows[s_nRows].curve = Q_clamp_int(curve, 0, 2);
        s_rows[s_nRows].cap   = cap;
        s_nRows++;
    }
    cgi.FS_FreeFile(buf);
}

// the gun's own line; a finish or model "Gun (Finish)" without one uses the line of "Gun"
static const ammoRow_t *AmmoFind(const char *weapon)
{
    static char             lastName[64] = "";
    static const ammoRow_t *last         = NULL;
    char                    n[64];
    int                     i;

    AmmoLoad();
    if (!weapon || !weapon[0]) {
        return NULL;
    }
    if (!strcmp(weapon, lastName)) {
        return last;
    }
    Q_strncpyz(lastName, weapon, sizeof(lastName));
    Q_strncpyz(n, weapon, sizeof(n));
    last = NULL;
    for (;;) {
        char *cut = NULL, *s;

        for (i = 0; i < s_nRows; i++) {
            if (!Q_stricmp(n, s_rows[i].name)) {
                last = &s_rows[i];
                return last;
            }
        }
        for (s = strstr(n, " ("); s; s = strstr(s + 1, " (")) {
            cut = s;
        }
        if (!cut) {
            return NULL;
        }
        *cut = 0;
    }
}

// x, y = the corner of the ART (without its margin), w, h its size (0 = as drawn)
static void Put(int spr, float x, float y, int role, float w = 0.0f, float h = 0.0f)
{
    ammoQuad_t *q;
    float       W = s_spr[spr].w, H = s_spr[spr].h, kx, ky;

    if (s_nq >= AMMO_MAXQUADS) {
        return;
    }
    kx = w > 0.0f ? w / (W - 2.0f * SPR_PAD) : 1.0f;
    ky = h > 0.0f ? h / (H - 2.0f * SPR_PAD) : 1.0f;
    q       = &s_q[s_nq++];
    q->spr  = spr;
    q->role = role;
    q->x    = x - SPR_PAD * kx;
    q->y    = y - SPR_PAD * ky;
    q->w    = W * kx;
    q->h    = H * ky;
}

static void AmmoLayout(int kind, int stack, int curve, int cap, int clip)
{
    int i, j;

    s_nq = 0;
    if (kind == AK_NONE) {
        return;
    }
    if (cap < 1) {
        cap = 1;
    }
    clip = Q_clamp_int(clip, 0, kind == AK_BELT ? 520 : cap);

    if ((kind == AK_BOX || kind == AK_PISTOLMAG) && stack == 2) {
        int   cv = kind == AK_PISTOLMAG ? 0 : curve, rows = (cap + 1) / 2;
        float w = 44.0f + 5.0f * cv, p = Q_min(82.0f / (rows + 0.5f), 8.6f), h = p * (rows + 0.5f) + 14.0f;
        float rh = Q_min(p * 0.98f, 7.6f), rw = 18.5f, base = -5.0f - rh;

        Put(AS_BOX0 + cv, -w, -h, AR_BODY, w, h);
        for (i = 0; i < clip; i++) {
            float y = base - (i / 2) * p - ((i & 1) ? p * 0.5f : 0.0f), f = (y + rh * 0.5f + h) / h;
            Put(rh > 6.2f ? AS_RD_RIFLE : AS_RD_PISTOL, -w + 3.0f + 5.0f * cv * f * f + ((i & 1) ? rw + 1.0f : 0.0f), y, AR_ROUND, rw, rh);
        }
    } else if (kind == AK_BOX || kind == AK_PISTOLMAG) {
        float p = Q_min(68.0f / cap, 10.5f);

        Put(AS_PISTOL, -35, -80, AR_BODY);
        for (i = 0; i < clip; i++) {
            Put(AS_RD_PISTOL_L, -31.5f, -5.0f - (i + 1) * p, AR_ROUND, 28.0f, p * 0.92f);
        }
    } else if (kind == AK_ENBLOC) {
        float w = cap > 6 ? 74.0f : 62.0f, p = (w - 4.0f) / cap;

        for (i = 0; i < clip; i++) {
            Put(AS_RD_UP, -w + 2.0f + i * p, -(52.0f + ((stack == 2 && (i & 1)) ? 5.0f : 0.0f)), AR_ROUND, p * 0.96f, 46.0f);
        }
        Put(cap > 6 ? AS_GARAND : AS_SIX, -w, -30, AR_BODY);
    } else if (kind == AK_STRIPPER) {
        int   per = (cap % 5) ? cap : 5, groups = cap / per;
        float p = (groups == 1 && cap <= 5) ? 11.0f : 8.6f, rw = Q_min(p * 0.92f, 9.0f), gw = per * p + 3.0f;
        float x = -(gw * groups + 7.0f * (groups - 1));

        for (j = 0; j < groups; j++, x += gw + 7.0f) {
            for (i = 0; i < per; i++) {
                if (j * per + i < clip) {
                    Put(AS_RD_UP, x + 1.5f + i * p + (p - rw) * 0.5f, -52, AR_ROUND, rw, 48.0f);
                }
            }
            Put(AS_RAIL, x, -7, AR_BODY, gw, 7.0f);
        }
    } else if (kind == AK_DRUM || kind == AK_PAN) {
        static const float rBig[3] = {37.5f, 29.5f, 21.5f}, rSmall[3] = {37.0f, 28.0f, 0.0f};
        const float       *r  = cap > 50 ? rBig : rSmall;
        int                nr[3], n = 0;

        nr[0] = cap > 50 ? 30 : 27;
        nr[1] = cap > 50 ? 23 : (cap <= 47 ? 20 : 23);
        nr[2] = cap > 50 ? 17 : 0;
        Put(kind == AK_DRUM ? AS_DRUM : AS_PAN, -90, -96, AR_BODY);
        // the rounds leave from the mouth, outer ring first
        for (j = 0; j < 3; j++) {
            for (i = 0; i < nr[j] && n < cap; i++, n++) {
                float a, d;
                if (n < cap - clip) {
                    continue;
                }
                a = 2.0f * M_PI * i / nr[j] - M_PI * 0.5f;
                d = Q_min(2.0f * M_PI * r[j] / nr[j] * 0.97f, 8.2f);
                Put(AS_RD_DOT, -45.0f + r[j] * cos(a) - d * 0.5f, -45.0f + r[j] * sin(a) - d * 0.5f, AR_ROUND, d, d);
            }
        }
    } else if (kind == AK_CYLINDER) {
        int n = cap > 6 ? 7 : 6;

        Put(n == 7 ? AS_CYL7 : AS_CYL6, -66, -66, AR_BODY);
        for (i = Q_max(n - clip, 0); i < n; i++) {
            float a = 2.0f * M_PI * i / n - M_PI * 0.5f;
            Put(AS_RD_CHAM, -41.0f + 21.5f * cos(a), -41.0f + 21.5f * sin(a), AR_ROUND);
        }
    } else if (kind == AK_SHELLS && cap <= 2) {
        for (i = 0; i < clip; i++) {
            Put(AS_RD_SHELL_UP, -39.0f + i * 19.0f, -49, AR_ROUND);
        }
        Put(AS_BREECH, -44, -9, AR_BODY);
    } else if (kind == AK_SHELLS) {
        float p = 110.0f / cap;

        Put(AS_TUBE, -116, -19, AR_BODY);
        for (i = 0; i < clip; i++) {
            Put(AS_RD_SHELL, -111.0f + i * p, -16, AR_ROUND, Q_min(p - 1.0f, 21.0f), 13.0f);
        }
    } else if (kind == AK_BELT) {
        int n = clip > 0 ? Q_min(clip, 20) : 20, bars = clip - 20;

        for (i = 0; i < n; i++) {
            float u = (i - 9.5f) / 9.5f;
            Put(AS_RD_BELT, -5.4f - i * 5.4f, -42.0f - 5.0f * (1.0f - u * u), clip <= 0 ? AR_GHOST : ((clip - i) % 5 == 0 ? AR_MARKED : AR_ROUND));
        }
        for (i = 0; bars > 0; i++, bars -= 20) {
            float f = Q_max(Q_min(bars, 20) / 20.0f, 0.25f), x = -8.0f - (i % 13) * 8.4f, y = i >= 13 ? 2.0f : -5.0f;
            Put(AS_BELT_SLOT, x, y, AR_SLOT);
            Put(AS_BELT_BAR, x + 8.0f * (1.0f - f), y, AR_BODY, 8.0f * f, 5.0f);
        }
    } else {
        int s = AS_ROCKET + (kind - AK_ROCKET);
        Put(s, -(s_spr[s].w - 2.0f * SPR_PAD), -(s_spr[s].h - 2.0f * SPR_PAD), clip > 0 ? AR_ROUND : AR_GHOST);
    }
}

static void SetCol(const vec3_t c, float a)
{
    vec4_t v;
    v[0] = c[0];
    v[1] = c[1];
    v[2] = c[2];
    v[3] = a;
    cgi.R_SetColor(v);
}

static qhandle_t Shader(int spr)
{
    if (!s_spr[spr].sh) {
        s_spr[spr].sh = cgi.R_RegisterShader(va("textures/hud/ammo/%s", s_spr[spr].name));
    }
    return s_spr[spr].sh;
}

// the HUD's font with a thin dark edge; x, y and k in pixels
static void EdgeText(const char *s, float x, float y, float k, const vec3_t col, float a)
{
    static const float off[5][2] = {{-1, 0}, {1, 0}, {0, -1}, {0, 1}, {0, 0}};
    float              e = Q_max(1.0f, k * 0.55f), scale[2];
    int                i;

    scale[0] = scale[1] = k;
    for (i = 0; i < 5; i++) {
        SetCol(i < 4 ? vec3_origin : col, i < 4 ? a * 0.8f : a);
        cgi.R_DrawString(cgs.media.objectiveFont, s, (x + off[i][0] * e) / k, (y + off[i][1] * e) / k, -1, scale);
    }
}

// lowAt = the clip size the "low" colour counts from; spare < 0 = no number
static void DrawCorner(int kind, int stack, int curve, int cap, int clip, int lowAt, int spare, qboolean simple, float a)
{
    float         s = AmmoScale(), rx = cgs.glconfig.vidWidth - CORNER_RIGHT * s, by = cgs.glconfig.vidHeight - CORNER_BOTTOM * s;
    float         ax = rx - CORNER_TEXTW * s;
    const float  *col, *c;
    int           i;

    col = clip <= 0 ? colRed : ((lowAt > 1 && clip * 4 <= lowAt) ? colAmber : colGold);
    AmmoLayout(kind, stack, curve, cap, simple ? cap : clip);
    for (i = 0; i < s_nq; i++) {
        const ammoQuad_t *q  = &s_q[i];
        float             qa = a;

        c = col;
        if (q->role == AR_MARKED && col == colGold) {
            c = colCream;
        } else if (q->role == AR_BODY && kind != AK_BELT && col == colGold) {
            c = colBody;
        } else if (q->role == AR_GHOST) {
            qa *= 0.6f;
        }
        SetCol(c, qa);
        cgi.R_DrawStretchPic(ax + (q->x - CORNER_GAP) * s, by + q->y * s, q->w * s, q->h * s, 0.0f, 0.0f, 1.0f, 1.0f, Shader(q->spr));
    }
    if (spare >= 0) {
        EdgeText(va("x%i", Q_min(spare, 99)), ax, by - 13.6f * CORNER_TEXTK * s, CORNER_TEXTK * s, spare ? colCream : colRed, a);
    }
    cgi.R_SetColor(NULL);
}

// how far left the full picture reaches: fixed for a gun, so the mount prompt beside it does not wander as rounds leave
static void NoteLeft(int kind, int stack, int curve, int cap)
{
    static int last = -1;
    int        key  = kind | (stack << 5) | (curve << 8) | (cap << 11), i;

    if (key == last) {
        return;
    }
    last       = key;
    s_fPicLeft = 0.0f;
    s_nq       = 0;
    AmmoLayout(kind, stack, curve, cap, cap);
    for (i = 0; i < s_nq; i++) {
        s_fPicLeft = Q_min(s_fPicLeft, s_q[i].x);
    }
}

static float HeatScaleTop(qboolean belt, qboolean picture)
{
    return !picture ? -18.0f : belt ? -64.0f : -110.0f;
}

static int AmmoMode(void)
{
    static cvar_t *cv = NULL;

    if (!cv) {
        cv = cgi.Cvar_Get("coop_ammoHud", "2", CVAR_ARCHIVE);
    }
    return cv->integer;
}

/*
A gun on a mount, a vehicle or a tank: its belt comes packed with the heat in STAT_MGHEAT (belt < 0 = endless: nothing is
drawn). The spare belts beside a gun an AI crew left are coop_mgSpare (coop_mod/leftgun.scr, 0 = none known): a number only
when there are some. The size of the belt is not sent; "low" counts from the most rounds seen since the player got on, and a
belt already under 20 when they do is low from the start.
*/
void CG_AmmoHudTurret(int belt, qboolean draw)
{
    static int     seenMax = -1, lastEnt = -1, lastTime = 0;
    static cvar_t *pSpare = NULL;
    int            ent = cg.snap->ps.clientNum * 1024 + (cg.snap->ps.activeItems[1] & 1023);

    if (ent != lastEnt || cg.time < lastTime || cg.time - lastTime > 300) {
        seenMax = belt < 20 ? 80 : belt; // a new gun, or off it for a moment
        lastEnt = ent;
    }
    lastTime = cg.time;
    if (belt > seenMax) {
        seenMax = belt;
    }
    if (!draw || belt < 0 || AmmoMode() <= 0) {
        return;
    }
    if (!pSpare) {
        pSpare = cgi.Cvar_Get("coop_mgSpare", "0", 0);
    }
    DrawCorner(AK_BELT, 1, 0, Q_max(seenMax, 100), belt, seenMax, pSpare->integer > 0 ? pSpare->integer : -1, AmmoMode() == 1 ? qtrue : qfalse, 1.0f);
}

void CG_AmmoHudCarried(float alpha)
{
    const playerState_t *ps   = &cg.snap->ps;
    const char          *name = CG_ConfigString(CS_WEAPONS + ps->activeItems[1]);
    const ammoRow_t     *row;
    int                  reserve = Q_max(ps->stats[STAT_AMMO], 0), clip = Q_max(ps->stats[STAT_CLIPAMMO], 0), cap = ps->stats[STAT_MAXCLIPAMMO];
    int                  kind, stack = 1, curve = 0, spare;

    // the driver of a vehicle is shown the vehicle's gun, papers and binoculars have no class: nothing to count
    if (!ps->stats[STAT_EQUIPPED_WEAPON]) {
        s_fPicLeft = 0.0f;
        return;
    }
    row = AmmoFind(name);
    if (row) {
        kind  = row->kind;
        stack = row->stack;
        curve = row->curve;
        if (cap <= 0) {
            cap = row->cap;
        }
    } else {
        // a gun without a line (a converted disc mission's own, a new one): go by the size of its magazine
        kind  = cap <= 1 ? AK_NONE : cap <= 8 ? AK_PISTOLMAG : cap <= 40 ? AK_BOX : cap <= 75 ? AK_DRUM : AK_BELT;
        stack = 2 - (cap <= 8);
    }
    if (kind >= AK_RGREN) {
        // thrown, laid or fired one by one: the number is all of them. A rifle grenade's cap and clip are the RIFLE's.
        cap   = 1;
        clip  = reserve > 0;
        spare = reserve;
    } else if (kind >= AK_ROCKET) {
        spare = Q_max(reserve - clip, 0); // the server adds the loaded one to the stock of a single-shot launcher
        cap   = 1;
    } else if (cap <= 1) {
        spare = Q_max(reserve - clip, 0);
    } else if (kind == AK_BELT) {
        spare = (reserve + cap - 1) / cap; // a part belt counts as one, as on the mount
    } else {
        spare = reserve / cap;
    }
    NoteLeft(kind, stack, curve, cap);
    if (kind == AK_NONE || alpha <= 0.02f || AmmoMode() <= 0) {
        return;
    }
    DrawCorner(kind, stack, curve, cap, clip, cap, spare, AmmoMode() == 1 ? qtrue : qfalse, alpha);
}

/*
The heat of a machine gun, 0..1: a barrel that fills cream -> amber -> red. hot = it overheated and is cooling down (red
outline, steam); locked = the 2 s after that in which it will not fire (all red, a padlock, pulsing). A carried gun shows
nothing while it is quite cold; a gun on a mount always shows it, a vehicle's gun from its first burst (its driver has the
same gun in his player state and must not see one).
*/
void CG_AmmoHudHeat(float heat, qboolean hot, qboolean locked, qboolean mounted, int belt)
{
    static int      lastEnt = -1, lastTime = 0;
    static qboolean seen    = qfalse;
    const char     *name    = cg.snap->ps.activeItems[1] >= 0 ? CG_ConfigString(CS_WEAPONS + cg.snap->ps.activeItems[1]) : "";
    float           s = AmmoScale(), right, x, y, u, a = 1.0f;
    vec3_t          hc;
    int             i;
    qboolean        bBelt = mounted, bPicture;

    if (mounted) {
        int ent = cg.snap->ps.clientNum * 1024 + (cg.snap->ps.activeItems[1] & 1023), kind = MK_UNKNOWN;

        AmmoLoad();
        for (i = 0; i < s_nMounts; i++) {
            if (!Q_stricmp(name, s_mounts[i].name)) {
                kind = s_mounts[i].kind;
                break;
            }
        }
        if (ent != lastEnt || cg.time < lastTime || cg.time - lastTime > 300) {
            seen = qfalse;
        }
        lastEnt  = ent;
        lastTime = cg.time;
        if (heat > 0.01f) {
            seen = qtrue; // a vehicle gun that heats sends at least 1 of 63, cold too (VehicleTurretGun::UpdateFireControl)
        }
        if (heat < 0.02f) {
            heat = 0.0f;
        }
        if (kind == MK_CANNON || (kind != MK_MOUNT && !seen)) {
            return;
        }
        bPicture = (belt >= 0 && AmmoMode() > 0) ? qtrue : qfalse;
    } else {
        const ammoRow_t *row = AmmoFind(name);

        if (heat <= 0.005f) {
            return;
        }
        bBelt    = (row && row->kind == AK_BELT) ? qtrue : qfalse;
        bPicture = AmmoMode() > 0 ? qtrue : qfalse;
    }
    heat = Q_clamp_float(heat, 0.0f, 1.0f);
    {
        static const vec3_t c0 = {0.941f, 0.910f, 0.824f}, c1 = {1.0f, 0.549f, 0.118f}, c2 = {1.0f, 0.220f, 0.110f};
        const float        *p = heat < 0.55f ? c0 : c1, *q = heat < 0.55f ? c1 : c2;
        float               f = heat < 0.55f ? heat / 0.55f : Q_min((heat - 0.55f) / 0.35f, 1.0f);

        for (i = 0; i < 3; i++) {
            hc[i] = hot ? c2[i] : p[i] + (q[i] - p[i]) * f;
        }
    }
    if (locked) {
        heat = 1.0f; // it is falling already, but nothing comes out: all red until the trigger works again
        a    = 0.78f + 0.22f * (float)sin((double)cg.time * 0.014);
    }
    right = cgs.glconfig.vidWidth - (CORNER_RIGHT + CORNER_TEXTW + CORNER_GAP) * s;
    x     = right - 108.0f * s;
    y     = cgs.glconfig.vidHeight + (HeatScaleTop(bBelt, bPicture) - CORNER_BOTTOM) * s;
    SetCol(hot ? hc : colBody, a);
    cgi.R_DrawStretchPic(x - SPR_PAD * s, y - SPR_PAD * s, 112.0f * s, 17.0f * s, 0.0f, 0.0f, 1.0f, 1.0f, Shader(AS_HBARREL));
    if (heat > 0.005f) {
        u = (SPR_PAD + 108.0f * heat) / 112.0f;
        if (heat >= 1.0f) {
            u = 1.0f;
        }
        SetCol(hc, a);
        cgi.R_DrawStretchPic(x - SPR_PAD * s, y - SPR_PAD * s, 112.0f * u * s, 17.0f * s, 0.0f, 0.0f, u, 1.0f, Shader(AS_HFILL));
    }
    if (locked) {
        SetCol(hc, 1.0f);
        cgi.R_DrawStretchPic(x - (19.0f + SPR_PAD) * s, y - (3.0f + SPR_PAD) * s, 18.0f * s, 22.0f * s, 0.0f, 0.0f, 1.0f, 1.0f, Shader(AS_HLOCK));
    }
    if (hot) {
        static const vec3_t steam = {0.94f, 0.94f, 0.94f};

        for (i = 0; i < 4; i++) {
            float f = (float)((cg.time + i * 410) % 1300) / 1300.0f; // rises and thins out

            SetCol(steam, (locked ? 0.95f : 0.25f + 0.45f * heat) * (float)sin(M_PI * f));
            cgi.R_DrawStretchPic(
                x + (12.0f + 26.0f * i - SPR_PAD) * s, y - (17.0f + 7.0f * f + SPR_PAD) * s, 12.0f * s, 24.0f * s, 0.0f, 0.0f, 1.0f, 1.0f, Shader(AS_HSTEAM)
            );
        }
    }
    cgi.R_SetColor(NULL);
}

/*
The mount prompt (user 2026-12-27, "the key and picture"): the bound Use key and a drawing, no words. Offered = the gun over
the rest, amber, breathing; mounted = the gun down on it, blue-white. A machine gun shows its bipod.
*/
void CG_AmmoHudMount(float env, qboolean offered)
{
    static char  key[16]  = "";
    static int   nextKey  = 0;
    float        s = AmmoScale(), right, y, h = 26.0f * s, kw, tw = 0.0f, gap = 7.0f * s, k = 1.0f * s, a;
    float        cw, ch;
    const vec3_t cOff = {1.0f, 0.745f, 0.329f}, cOn = {0.722f, 0.941f, 1.0f};
    const float *col  = env > 0.004f ? cOn : cOff;
    const char  *name = cg.snap && cg.snap->ps.activeItems[1] >= 0 ? CG_ConfigString(CS_WEAPONS + cg.snap->ps.activeItems[1]) : "";
    qboolean     pad;
    int          spr;

    if (cg.time >= nextKey || nextKey - cg.time > 250) {
        nextKey = cg.time + 200; // a rebind, or a hand moving to the pad
        if (!CG_UseKeyLabel(key, sizeof(key))) {
            key[0] = 0;
        }
    }
    a     = env > 0.004f ? Q_min(0.65f + 0.35f * env, 1.0f) : 0.88f + 0.12f * (float)sin((double)cg.time * 0.006);
    spr   = (BG_CoopHandHeatPerRound(name) > 0.0f ? AS_MG0 : AS_REST0) + (env > 0.004f ? 1 : 0);
    right = cgs.glconfig.vidWidth - (CORNER_RIGHT + CORNER_TEXTW + CORNER_GAP + 14.0f) * s
          + (spr >= AS_MG0 ? Q_min(s_fPicLeft, -129.0f) : s_fPicLeft) * s; // clear of the barrel and its padlock
    cw    = s_spr[spr].w * s;
    ch    = s_spr[spr].h * s;
    y     = cgs.glconfig.vidHeight - CORNER_BOTTOM * s;
    SetCol(col, a);
    cgi.R_DrawStretchPic(right - cw + SPR_PAD * s, y - ch + SPR_PAD * s, cw, ch, 0.0f, 0.0f, 1.0f, 1.0f, Shader(spr));
    if (key[0]) {
        float kx, ky = y - 8.0f * s - h;

        pad = (key[0] == 1) ? qtrue : qfalse;
        kw  = h;
        if (!pad) {
            k  = 1.45f * s;
            tw = cgi.UI_FontStringWidth(cgs.media.objectiveFont, key, -1) * k;
            kw = Q_max(h, tw + 12.0f * s); // the cap grows with the name; the picture moves closer first
            gap = Q_max(3.0f * s, gap - (kw - h) * 0.15f);
        }
        kx = right - (s_spr[spr].w - 2.0f * SPR_PAD) * s - gap - kw;
        if (pad) {
            CG_DrawPadLabel(kx, ky, h, key, a);
        } else {
            float W = s_spr[AS_KEY].w, m = SPR_PAD * s, e = 10.0f, u = e / W;
            // the frame in three parts: a longer name stretches the middle, never the corners
            SetCol(col, a);
            cgi.R_DrawStretchPic(kx - m, ky - m, e * s, h + 2 * m, 0.0f, 0.0f, u, 1.0f, Shader(AS_KEY));
            cgi.R_DrawStretchPic(kx - m + e * s, ky - m, kw + 2 * m - 2 * e * s, h + 2 * m, u, 0.0f, 1.0f - u, 1.0f, Shader(AS_KEY));
            cgi.R_DrawStretchPic(kx + kw + m - e * s, ky - m, e * s, h + 2 * m, 1.0f - u, 0.0f, 1.0f, 1.0f, Shader(AS_KEY));
            EdgeText(key, kx + (kw - tw) * 0.5f, ky + h * 0.5f - 7.6f * k, k, colCream, a);
        }
    }
    cgi.R_SetColor(NULL);
}
