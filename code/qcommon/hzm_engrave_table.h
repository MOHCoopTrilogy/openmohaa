/*
===========================================================================
HZM coop [Customize bench 2026-11-09] - the engraving / decal placement table, shared by the cgame (the gun in hand,
cg_engrave.c) and the client (the Armory / Customize bench model widgets, cl_engrave.cpp). Header only, plain C.

Inputs (all text, read by the caller and handed in as buffers):
  scripts/hzm_engrave_anchors.txt  (GENERATED, docs/tools/engrave/gen_engrave_anchors.py)
      anchor <key> o(3) u(3) v(3) width wood|metal lines           - the engraving's default spot ("engrave")
      spot <key> <name> o(3) u(3) v(3) width wood|metal lines sq du0 du1 dv0 dv1
                                                                     - named spots; du/dv = how far the centre may move
      use <tiki> <key>
      clip <key> <surface> min(3) max(3)                              - (gen_engrave_clips.py) the part a reload hides, a magazine:
                                                                     what lies in this box goes away with it (bug-14081)
  scripts/hzm_decals.txt           (GENERATED, docs/tools/engrave/gen_engrave_decals.py)
      decalinfo <name> <quad aspect w:h> <long side units> <category> <need image path | -> <label words...>
  scripts/hzm_finish_spots.txt     (GENERATED, docs/tools/engrave/gen_finish_spots.py)
      spot / face lines as above for the emblem that comes with a finish: fin_v in sight from the hip, fin_r / fin_l the
      biggest flat place on the right / left side
  scripts/hzm_finish_decals.txt    (finishes agent, gen_skins.py)
      decal <finish> <decal> <spot> <size|-> [du dv rot mirror]   - consecutive lines with the same finish + decal are
                                                                     alternatives: the first spot the gun has wins
Per gun, the player's bench choices (cvar cl_cust_<key>, items separated by ';'):
      t <spot> du dv rot scale mirror          the engraving
      d <decal> <spot> du dv rot scale mirror  a player emblem (at most HZE_MAX_PLAYER)
      notext | nofinish
  [free placement 2026-11-11] a piece put where the player clicked on the bench's gun carries its own frame instead of a
  spot's name (the bench ray-casts the click against the posed mesh and checks the size against it; this table only
  builds the quad, the same one for the bench and for the gun in hand):
      tf o(3) u(3) n(3) width kind metal rot scale mirror            the engraving (kind = the text layout 0 / 1 / 3)
      df <decal> o(3) u(3) n(3) width metal rot scale mirror         a player emblem
  o = the clicked point, n = the surface's outward normal there, u = the reading direction on the surface, width = the
  quad's width at SIZE 100 %, all in the gun's entity space like a spot. Strings without these load exactly as before.
An empty value = the defaults: the engraving on its anchor + the equipped finish's decals.
===========================================================================
*/
#ifndef HZM_ENGRAVE_TABLE_H
#define HZM_ENGRAVE_TABLE_H

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#define HZE_MAX_SPOTS   1536
#define HZE_MAX_USES    4096   // [benchfix] every finish variant has its own use line (1569 at v1.10.71): 1024 silently dropped guns
#define HZE_MAX_DECALS  64
#define HZE_MAX_FDECALS 160
#define HZE_MAX_CLIPS   256
#define HZE_MAX_QUADS   6
#define HZE_MAX_PLAYER  2
#define HZE_SCALE_MIN   0.5f   // [benchsize] SIZE range; the face is the real limit above 100 %
#define HZE_SCALE_MAX   2.0f
#define HZE_TEXT_DEFAULT 0.75f // [benchsize] SIZE 100 % = 3/4 of the biggest rectangle the spot holds: + has room on every gun
#define HZE_MIN_SQ      0.6f   // units: the smallest square an automatic emblem pick accepts on its first pass

typedef struct {
    char  key[48];
    char  name[16];
    float o[3], u[3], v[3];
    float width;
    int   metal, lines;
    float sq;                     // the largest square that fits around the centre (emblem size cap)
    float du0, du1, dv0, dv1;     // centre offset range on the patch (units, at the base size)
    // [benchfix] the whole usable flat face around the spot (a 'face' line): a grid in the spot's own (u, v) frame, from
    // (fu0, fv0), cells fcu x fcv units, fnu x fnv cells, a bit per cell (on the face, on screen, not hidden by the gun or
    // a hand). MOVE may put the quad anywhere every corner and edge point of it lands on a set cell. fnu 0 = no grid.
    float         fu0, fv0, fcu, fcv;
    int           fnu, fnv;
    unsigned char fbits[96];      // 48 x 16 cells
} hzeSpot_t;

typedef struct {
    char tiki[64];
    char key[48];
} hzeUse_t;

typedef struct {
    char  key[48];
    float mins[3], maxs[3];       // the posed first-person mesh (bench framing)
} hzeBounds_t;

typedef struct {
    char  name[32];
    char  category[16];
    float aspect;                 // quad width / height (one of HZE_ASPECTS)
    float size;                   // long side, units
    char  label[48];              // what the bench shows
    char  need[64];               // an image that must exist (MOH series art read from the player's own paks)
    int   missing;                // set by the caller when 'need' is absent: never drawn, never offered
} hzeDecal_t;

typedef struct {
    char  finish[32];
    char  decal[32];
    char  spot[16];
    float size;                   // <= 0: the decal's own size
    float du, dv, rot;
    int   mirror;
    int   group;
} hzeFDecal_t;

typedef struct {
    char  key[48];
    char  surf[32];
    float mins[3], maxs[3];       // in the gun's entity space
} hzeClip_t;

typedef struct {
    hzeSpot_t   spots[HZE_MAX_SPOTS];
    hzeUse_t    uses[HZE_MAX_USES];
    hzeDecal_t  decals[HZE_MAX_DECALS];
    hzeFDecal_t fdecals[HZE_MAX_FDECALS];
    hzeBounds_t bounds[HZE_MAX_SPOTS / 4];
    hzeClip_t   clips[HZE_MAX_CLIPS];
    int         numSpots, numUses, numDecals, numFDecals, numBounds, numClips;
} hzeTables_t;

typedef struct {
    float o[3], u[3], v[3];       // in the gun's entity space; u = along (image +s), v = up (image -t)
    float n[3];                   // the surface's outward normal (u x v unless mirrored)
    float width, aspect;
    int   kind;                   // 0 = engraving (one line), 1 = engraving (two lines, 4:1), 2 = decal, 3 = engraving (2:1)
    int   metal;
    int   decal;                  // hzeTables_t.decals index (kind 2)
    char  spot[16];
} hzeQuad_t;

typedef struct {
    char  spot[16];
    float du, dv, rot, scale;
    int   mirror;
    int   decal;                  // -1 = the engraving
    // [free placement] 1 = placed by a click on the bench: its own frame, no spot (du / dv unused)
    int   free;
    float fo[3], fu[3], fn[3];    // the point, the reading direction, the surface's outward normal (entity space)
    float fw;                     // the quad's width at SIZE 100 %
    int   fkind, fmetal;          // the text layout (0 / 1 / 3) and the material under it
} hzeItem_t;

#define HZE_FREE_SPOT "free"      // hzeQuad_t.spot of a free placement (never a spot's name)
#define HZE_CUST_MAX  640         // a cl_cust_<gun> / cl_custEdit string: three free pieces + the flags fit with room

typedef struct {
    hzeItem_t text;
    hzeItem_t emb[HZE_MAX_PLAYER];
    int       numEmb;
    int       notext, nofinish;
} hzeCust_t;

static const char *const hze_fallback[] = {"stock_l", "stock_r", "receiver_l", "receiver_r", "grip", "top", "butt", "engrave", NULL};
static const float       HZE_ASPECTS[]  = {0.5f, 0.75f, 1.0f, 1.5f, 2.0f, 3.0f, 4.0f, 8.0f};
#define HZE_NUM_ASPECTS 8

static int hze_stricmp(const char *a, const char *b)
{
    for (;; a++, b++) {
        int ca = (unsigned char)*a, cb = (unsigned char)*b;
        if (ca >= 'A' && ca <= 'Z') ca += 32;
        if (cb >= 'A' && cb <= 'Z') cb += 32;
        if (ca != cb) return ca - cb;
        if (!ca) return 0;
    }
}

static void hze_cpy(char *d, const char *s, int n)
{
    strncpy(d, s, n - 1);
    d[n - 1] = 0;
}

// next line of a text buffer into line[]; returns the rest or NULL
static const char *hze_line(const char *p, char *line, int size)
{
    const char *e;
    int         n;
    if (!p || !*p) return NULL;
    e = strchr(p, '\n');
    n = e ? (int)(e - p) : (int)strlen(p);
    if (n > size - 1) n = size - 1;
    memcpy(line, p, n);
    line[n] = 0;
    if (n && line[n - 1] == '\r') line[n - 1] = 0;
    return e ? e + 1 : p + strlen(p);
}

// the text layouts: 1 = one line on an 8:1 quad, 2 = two lines on 4:1, 3 = two lines on 2:1 (short words, engrave_short)
static float HZE_TextAspect(int lines)
{
    return lines == 3 ? 2.0f : (lines == 2 ? 4.0f : 8.0f);
}

static hzeSpot_t *hze_spot(hzeTables_t *t, const char *key, const char *name)
{
    int i;
    for (i = 0; i < t->numSpots; i++) {
        if (!hze_stricmp(t->spots[i].key, key) && !hze_stricmp(t->spots[i].name, name)) return &t->spots[i];
    }
    return NULL;
}

static void HZE_ParseAnchors(hzeTables_t *t, const char *buf)
{
    char        line[512], kw[16], a[64], b[64], mat[16];
    const char *p = buf;
    while ((p = hze_line(p, line, sizeof(line))) != NULL) {
        float f[16];
        int   ln = 1;
        if (sscanf(line, "%15s", kw) != 1 || kw[0] == '/' || kw[0] == '#') continue;
        if (!hze_stricmp(kw, "anchor")
            && sscanf(line, "%*s %63s %f %f %f %f %f %f %f %f %f %f %15s %d", a, &f[0], &f[1], &f[2], &f[3], &f[4], &f[5], &f[6], &f[7],
                      &f[8], &f[9], mat, &ln) >= 12) {
            hzeSpot_t *s = hze_spot(t, a, "engrave");
            if (!s) {
                if (t->numSpots >= HZE_MAX_SPOTS) continue;
                s = &t->spots[t->numSpots++];
                memset(s, 0, sizeof(*s));
            }
            hze_cpy(s->key, a, sizeof(s->key));
            hze_cpy(s->name, "engrave", sizeof(s->name));
            memcpy(s->o, f, 3 * sizeof(float));
            memcpy(s->u, f + 3, 3 * sizeof(float));
            memcpy(s->v, f + 6, 3 * sizeof(float));
            s->width = f[9];
            s->metal = !hze_stricmp(mat, "metal");
            s->lines = (ln == 2 || ln == 3) ? ln : 1;
            if (s->sq <= 0) s->sq = s->width / HZE_TextAspect(s->lines);
        } else if (!hze_stricmp(kw, "spot")
                   && sscanf(line, "%*s %63s %63s %f %f %f %f %f %f %f %f %f %f %15s %d %f %f %f %f %f", a, b, &f[0], &f[1], &f[2], &f[3],
                             &f[4], &f[5], &f[6], &f[7], &f[8], &f[9], mat, &ln, &f[10], &f[11], &f[12], &f[13], &f[14])
                          == 19) {
            hzeSpot_t *s = hze_spot(t, a, b);
            if (!s) {
                if (t->numSpots >= HZE_MAX_SPOTS) continue;
                s = &t->spots[t->numSpots++];
            }
            memset(s, 0, sizeof(*s));
            hze_cpy(s->key, a, sizeof(s->key));
            hze_cpy(s->name, b, sizeof(s->name));
            memcpy(s->o, f, 3 * sizeof(float));
            memcpy(s->u, f + 3, 3 * sizeof(float));
            memcpy(s->v, f + 6, 3 * sizeof(float));
            s->width = f[9];
            s->metal = !hze_stricmp(mat, "metal");
            s->lines = (ln == 2 || ln == 3) ? ln : 1;
            s->sq    = f[10];
            s->du0   = f[11];
            s->du1   = f[12];
            s->dv0   = f[13];
            s->dv1   = f[14];
        } else if (!hze_stricmp(kw, "face")) {
            char       hex[256];
            int        nu = 0, nv = 0, k;
            hzeSpot_t *sp;
            if (sscanf(line, "%*s %63s %63s %f %f %f %f %d %d %255s", a, b, &f[0], &f[1], &f[2], &f[3], &nu, &nv, hex) == 9
                && (sp = hze_spot(t, a, b)) != NULL && nu > 0 && nv > 0 && nu * nv <= 8 * (int)sizeof(sp->fbits)) {
                sp->fu0 = f[0], sp->fv0 = f[1], sp->fcu = f[2], sp->fcv = f[3], sp->fnu = nu, sp->fnv = nv;
                memset(sp->fbits, 0, sizeof(sp->fbits));
                for (k = 0; k < (int)sizeof(sp->fbits) && hex[2 * k] && hex[2 * k + 1]; k++) {
                    unsigned int byte = 0;
                    sscanf(hex + 2 * k, "%2x", &byte);
                    sp->fbits[k] = (unsigned char)byte;
                }
            }
        } else if (!hze_stricmp(kw, "bounds") && t->numBounds < HZE_MAX_SPOTS / 4
                   && sscanf(line, "%*s %47s %f %f %f %f %f %f", a, &f[0], &f[1], &f[2], &f[3], &f[4], &f[5]) == 7) {
            hzeBounds_t *bd = &t->bounds[t->numBounds++];
            hze_cpy(bd->key, a, sizeof(bd->key));
            memcpy(bd->mins, f, 3 * sizeof(float));
            memcpy(bd->maxs, f + 3, 3 * sizeof(float));
        } else if (!hze_stricmp(kw, "clip") && t->numClips < HZE_MAX_CLIPS
                   && sscanf(line, "%*s %47s %31s %f %f %f %f %f %f", a, b, &f[0], &f[1], &f[2], &f[3], &f[4], &f[5]) == 8) {
            hzeClip_t *c = &t->clips[t->numClips++];
            hze_cpy(c->key, a, sizeof(c->key));
            hze_cpy(c->surf, b, sizeof(c->surf));
            memcpy(c->mins, f, 3 * sizeof(float));
            memcpy(c->maxs, f + 3, 3 * sizeof(float));
        } else if (!hze_stricmp(kw, "use") && t->numUses < HZE_MAX_USES && sscanf(line, "%*s %63s %47s", a, b) == 2) {
            hze_cpy(t->uses[t->numUses].tiki, a, sizeof(t->uses[0].tiki));
            hze_cpy(t->uses[t->numUses].key, b, sizeof(t->uses[0].key));
            t->numUses++;
        }
    }
}

static int HZE_Bounds(const hzeTables_t *t, const char *key, float *mins, float *maxs)
{
    int i;
    for (i = 0; i < t->numBounds; i++) {
        if (!hze_stricmp(t->bounds[i].key, key)) {
            memcpy(mins, t->bounds[i].mins, 3 * sizeof(float));
            memcpy(maxs, t->bounds[i].maxs, 3 * sizeof(float));
            return 1;
        }
    }
    return 0;
}

static int HZE_FindDecal(const hzeTables_t *t, const char *name)
{
    int i;
    for (i = 0; i < t->numDecals; i++) {
        if (!hze_stricmp(t->decals[i].name, name)) return i;
    }
    return -1;
}

static void HZE_ParseDecals(hzeTables_t *t, const char *buf)
{
    char        line[512], kw[16], a[64], c[32], path[64];
    const char *p = buf;
    float       asp, sz;
    int         used;
    while ((p = hze_line(p, line, sizeof(line))) != NULL) {
        if (sscanf(line, "%15s", kw) != 1 || hze_stricmp(kw, "decalinfo") || t->numDecals >= HZE_MAX_DECALS) continue;
        used = 0;
        if (sscanf(line, "%*s %31s %f %f %31s %63s %n", a, &asp, &sz, c, path, &used) >= 5 && HZE_FindDecal(t, a) < 0) {
            hzeDecal_t *d = &t->decals[t->numDecals++];
            memset(d, 0, sizeof(*d));
            hze_cpy(d->name, a, sizeof(d->name));
            hze_cpy(d->category, c, sizeof(d->category));
            d->aspect = asp > 0 ? asp : 1.0f;
            d->size   = sz > 0 ? sz : 2.0f;
            if (strcmp(path, "-")) hze_cpy(d->need, path, sizeof(d->need));
            hze_cpy(d->label, used > 0 ? line + used : a, sizeof(d->label));
        }
    }
}

static void HZE_ParseFinishDecals(hzeTables_t *t, const char *buf)
{
    char        line[512], kw[16], fin[32], dec[32], spot[16], size[16];
    const char *p = buf;
    int         group = 0;
    while ((p = hze_line(p, line, sizeof(line))) != NULL) {
        hzeFDecal_t *f;
        float        du = 0, dv = 0, rot = 0;
        int          mir = 0;
        if (sscanf(line, "%15s", kw) != 1 || hze_stricmp(kw, "decal") || t->numFDecals >= HZE_MAX_FDECALS) continue;
        if (sscanf(line, "%*s %31s %31s %15s %15s %f %f %f %d", fin, dec, spot, size, &du, &dv, &rot, &mir) < 4) continue;
        f = &t->fdecals[t->numFDecals];
        if (!(t->numFDecals > 0 && !hze_stricmp(f[-1].finish, fin) && !hze_stricmp(f[-1].decal, dec))) {
            group++;
        }
        memset(f, 0, sizeof(*f));
        hze_cpy(f->finish, fin, sizeof(f->finish));
        hze_cpy(f->decal, dec, sizeof(f->decal));
        hze_cpy(f->spot, spot, sizeof(f->spot));
        f->size   = (size[0] == '-' && !size[1]) ? 0.0f : (float)atof(size);
        f->du     = du;
        f->dv     = dv;
        f->rot    = rot;
        f->mirror = mir;
        f->group  = group;
        t->numFDecals++;
    }
}

// tiki path -> anchor key ("" when the gun has none)
static const char *HZE_KeyForTiki(const hzeTables_t *t, const char *tiki)
{
    int i;
    if (!tiki) return "";
    for (i = 0; i < t->numUses; i++) {
        if (!hze_stricmp(t->uses[i].tiki, tiki)) return t->uses[i].key;
    }
    return "";
}

static void HZE_ItemDefaults(hzeItem_t *it, int decal)
{
    memset(it, 0, sizeof(*it));
    it->scale = 1.0f;
    it->decal = decal;
}

// [free placement] f = o(3) u(3) n(3) width: the frame is made orthonormal here (the string carries 3 decimals), so
// every reader builds the same quad from it; a degenerate frame leaves the item on its spot
static void HZE_ItemSetFree(hzeItem_t *it, const float *f, int kind, int metal)
{
    float n[3] = {f[6], f[7], f[8]}, u[3] = {f[3], f[4], f[5]}, ln, lu, d;
    int   i;
    ln = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    if (ln < 1e-4f || !(f[9] > 0.01f)) return;
    for (i = 0; i < 3; i++) n[i] /= ln;
    d = u[0] * n[0] + u[1] * n[1] + u[2] * n[2];
    for (i = 0; i < 3; i++) u[i] -= d * n[i];
    lu = sqrtf(u[0] * u[0] + u[1] * u[1] + u[2] * u[2]);
    if (lu < 1e-4f) return;
    for (i = 0; i < 3; i++) {
        it->fo[i] = f[i];
        it->fu[i] = u[i] / lu;
        it->fn[i] = n[i];
    }
    it->fw     = f[9];
    it->fkind  = (kind == 1 || kind == 3) ? kind : 0;
    it->fmetal = metal ? 1 : 0;
    it->free   = 1;
    it->du = it->dv = 0;
    it->spot[0]     = 0;
}

static int HZE_WriteFree(const hzeItem_t *e, char *out, int size)
{
    return snprintf(out, size, "%.2f %.2f %.2f %.3f %.3f %.3f %.3f %.3f %.3f %.2f", e->fo[0], e->fo[1], e->fo[2], e->fu[0], e->fu[1],
                    e->fu[2], e->fn[0], e->fn[1], e->fn[2], e->fw);
}

static void HZE_ParseCust(const hzeTables_t *t, const char *s, hzeCust_t *c)
{
    char tok[256];
    memset(c, 0, sizeof(*c));
    HZE_ItemDefaults(&c->text, -1);
    while (s && *s) {
        const char *e = strchr(s, ';');
        int         n = e ? (int)(e - s) : (int)strlen(s);
        char        a[32], b[16];
        float       du = 0, dv = 0, rot = 0, sc = 1, f[10];
        int         mir = 0, kind = 0, metal = 1;
        if (n > (int)sizeof(tok) - 1) n = sizeof(tok) - 1;
        memcpy(tok, s, n);
        tok[n] = 0;
        s = e ? e + 1 : NULL;
        if (sscanf(tok, " %31s", a) != 1) continue;
        if (!hze_stricmp(a, "notext")) {
            c->notext = 1;
        } else if (!hze_stricmp(a, "nofinish")) {
            c->nofinish = 1;
        } else if (!hze_stricmp(a, "tf")) {
            // [free placement] the engraving where the player clicked
            if (sscanf(tok, " %*s %f %f %f %f %f %f %f %f %f %f %d %d %f %f %d", &f[0], &f[1], &f[2], &f[3], &f[4], &f[5], &f[6], &f[7],
                       &f[8], &f[9], &kind, &metal, &rot, &sc, &mir)
                < 12) {
                continue;
            }
            HZE_ItemDefaults(&c->text, -1);
            HZE_ItemSetFree(&c->text, f, kind, metal);
            c->text.rot = rot, c->text.scale = sc, c->text.mirror = mir;
        } else if (!hze_stricmp(a, "df") && c->numEmb < HZE_MAX_PLAYER) {
            char nm[32];
            int  k;
            if (sscanf(tok, " %*s %31s %f %f %f %f %f %f %f %f %f %f %d %f %f %d", nm, &f[0], &f[1], &f[2], &f[3], &f[4], &f[5], &f[6],
                       &f[7], &f[8], &f[9], &metal, &rot, &sc, &mir)
                < 12) {
                continue;
            }
            k = HZE_FindDecal(t, nm);
            if (k < 0) continue;
            HZE_ItemDefaults(&c->emb[c->numEmb], k);
            HZE_ItemSetFree(&c->emb[c->numEmb], f, 0, metal);
            c->emb[c->numEmb].rot = rot, c->emb[c->numEmb].scale = sc, c->emb[c->numEmb].mirror = mir;
            c->numEmb++;
        } else if (!hze_stricmp(a, "t") && sscanf(tok, " %*s %15s %f %f %f %f %d", b, &du, &dv, &rot, &sc, &mir) >= 1) {
            hze_cpy(c->text.spot, b, sizeof(c->text.spot));
            c->text.du = du, c->text.dv = dv, c->text.rot = rot, c->text.scale = sc, c->text.mirror = mir;
        } else if (!hze_stricmp(a, "d") && c->numEmb < HZE_MAX_PLAYER) {
            char nm[32];
            int  k;
            if (sscanf(tok, " %*s %31s %15s %f %f %f %f %d", nm, b, &du, &dv, &rot, &sc, &mir) < 2) continue;
            k = HZE_FindDecal(t, nm);
            if (k < 0) continue;
            HZE_ItemDefaults(&c->emb[c->numEmb], k);
            hze_cpy(c->emb[c->numEmb].spot, b, sizeof(c->emb[0].spot));
            c->emb[c->numEmb].du = du, c->emb[c->numEmb].dv = dv, c->emb[c->numEmb].rot = rot;
            c->emb[c->numEmb].scale = sc, c->emb[c->numEmb].mirror = mir;
            c->numEmb++;
        }
    }
}

static void HZE_WriteCust(const hzeTables_t *t, const hzeCust_t *c, char *out, int size)
{
    int i, n;
    out[0] = 0;
    n      = 0;
    if (c->notext) n += snprintf(out + n, size - n, "notext;");
    if (c->nofinish && n < size) n += snprintf(out + n, size - n, "nofinish;");
    if (!c->notext && n < size && c->text.free) {
        n += snprintf(out + n, size - n, "tf ");
        if (n < size) n += HZE_WriteFree(&c->text, out + n, size - n);
        if (n < size) n += snprintf(out + n, size - n, " %d %d %.0f %.2f %d;", c->text.fkind, c->text.fmetal, c->text.rot, c->text.scale, c->text.mirror);
    } else if (!c->notext && n < size && (c->text.spot[0] || c->text.du || c->text.dv || c->text.rot || c->text.scale != 1.0f || c->text.mirror)) {
        n += snprintf(out + n, size - n, "t %s %.3f %.3f %.0f %.2f %d;", c->text.spot[0] ? c->text.spot : "engrave", c->text.du, c->text.dv,
                      c->text.rot, c->text.scale, c->text.mirror);
    }
    for (i = 0; i < c->numEmb && n < size; i++) {
        const hzeItem_t *e = &c->emb[i];
        if (e->decal < 0 || e->decal >= t->numDecals) continue;
        if (e->free) {
            n += snprintf(out + n, size - n, "df %s ", t->decals[e->decal].name);
            if (n < size) n += HZE_WriteFree(e, out + n, size - n);
            if (n < size) n += snprintf(out + n, size - n, " %d %.0f %.2f %d;", e->fmetal, e->rot, e->scale, e->mirror);
            continue;
        }
        n += snprintf(out + n, size - n, "d %s %s %.3f %.3f %.0f %.2f %d;", t->decals[e->decal].name, e->spot[0] ? e->spot : "engrave",
                      e->du, e->dv, e->rot, e->scale, e->mirror);
    }
    if (n >= size) n = size - 1;
    if (n > 0 && out[n - 1] == ';') out[n - 1] = 0;
}

static float hze_clamp(float x, float a, float b)
{
    return x < a ? a : (x > b ? b : x);
}

// is this spot already covered by a placed quad: the same name, or a rectangle overlapping the quad on the same face
// (a top and a side never overlap; a long engraving covers the whole patch it sits on)
static int HZE_Taken(const hzeSpot_t *s, const hzeQuad_t *placed, int numPlaced)
{
    int j;
    for (j = 0; j < numPlaced; j++) {
        const hzeQuad_t *q = &placed[j];
        float d[3], sn[3], du, dv, hs, hq, facing;
        if (!hze_stricmp(q->spot, s->name)) return 1;
        sn[0] = s->u[1] * s->v[2] - s->u[2] * s->v[1];
        sn[1] = s->u[2] * s->v[0] - s->u[0] * s->v[2];
        sn[2] = s->u[0] * s->v[1] - s->u[1] * s->v[0];
        facing = sn[0] * q->n[0] + sn[1] * q->n[1] + sn[2] * q->n[2];
        if (facing < 0.7f) continue;
        d[0] = s->o[0] - q->o[0], d[1] = s->o[1] - q->o[1], d[2] = s->o[2] - q->o[2];
        du = fabsf(d[0] * q->u[0] + d[1] * q->u[1] + d[2] * q->u[2]);
        dv = fabsf(d[0] * q->v[0] + d[1] * q->v[1] + d[2] * q->v[2]);
        hs = s->sq > 0 ? s->sq : s->width / HZE_TextAspect(s->lines);
        hq = q->width / q->aspect;
        if (du < 0.5f * (q->width + (s->sq > 0 ? s->sq : s->width)) * 0.9f && dv < 0.5f * (hq + hs) * 0.9f) return 1;
    }
    return 0;
}

// a spot of this gun by name (taken or not: the player's choice), or (when 'fallback') the first free one in the fallback order
static const hzeSpot_t *HZE_PickSpot(const hzeTables_t *t, const char *key, const char *want, int fallback, const hzeQuad_t *placed, int numPlaced)
{
    int k, pass;
    if (want && want[0]) {
        const hzeSpot_t *s = hze_spot((hzeTables_t *)t, key, want);
        if (s && (!fallback || !HZE_Taken(s, placed, numPlaced))) return s;
        if (!fallback) return s;
    }
    // automatic picks prefer a spot an emblem can actually be seen on (a slide top or a sight face is a sliver)
    for (pass = 0; pass < 2; pass++) {
        for (k = 0; hze_fallback[k]; k++) {
            const hzeSpot_t *s = hze_spot((hzeTables_t *)t, key, hze_fallback[k]);
            if (s && !HZE_Taken(s, placed, numPlaced) && (pass || s->sq >= HZE_MIN_SQ)) return s;
        }
    }
    return NULL;
}

// place a quad of the given base width / aspect on a spot, nudged; returns 1 when it was placed
// is the point (du, dv) of the spot's frame on a usable cell of its face?
static int HZE_FaceAt(const hzeSpot_t *s, float du, float dv)
{
    int i = (int)floorf((du - s->fu0) / s->fcu), j = (int)floorf((dv - s->fv0) / s->fcv), b;
    if (i < 0 || j < 0 || i >= s->fnu || j >= s->fnv) return 0;
    b = j * s->fnu + i;
    return (s->fbits[b >> 3] >> (7 - (b & 7))) & 1;
}

// does a quad (half sizes hw x hh, turned r radians) centred at (du, dv) lie wholly on the face? 5 x 3 points on it
static int HZE_Fits(const hzeSpot_t *s, float du, float dv, float hw, float hh, float r)
{
    float cr = cosf(r), sr = sinf(r);
    int   a, b;
    if (s->fnu <= 0) {
        return du >= s->du0 - 1e-3f && du <= s->du1 + 1e-3f && dv >= s->dv0 - 1e-3f && dv <= s->dv1 + 1e-3f;
    }
    for (a = -2; a <= 2; a++) {
        for (b = -1; b <= 1; b++) {
            float x = hw * a * 0.5f * 0.98f, y = hh * b * 0.98f;
            if (!HZE_FaceAt(s, du + cr * x - sr * y, dv + sr * x + cr * y)) return 0;
        }
    }
    return 1;
}

// the nearest reachable placement to (du, dv): the furthest point on the straight line from the spot's own centre (which
// always fits - it is the solver's rectangle) that keeps the quad on the face; a quad too big for the centre keeps the centre
static void HZE_ClampOnFace(const hzeSpot_t *s, float hw, float hh, float r, float *du, float *dv)
{
    float lo = 0.0f, hi = 1.0f;
    int   k;
    if (HZE_Fits(s, *du, *dv, hw, hh, r)) return;
    if (HZE_Fits(s, *du, 0.0f, hw, hh, r)) {
        // the along-the-gun place is fine, only the height overshoots: keep the place, clamp the height (a press of ^ at
        // the top edge must not throw the piece back to the middle)
        for (k = 0; k < 14; k++) {
            float m = 0.5f * (lo + hi);
            if (HZE_Fits(s, *du, *dv * m, hw, hh, r)) lo = m;
            else hi = m;
        }
        *dv *= lo * 0.98f; // a hair inside: the value is stored as text and read back
        return;
    }
    if (HZE_Fits(s, 0.0f, *dv, hw, hh, r)) {
        for (k = 0; k < 14; k++) {
            float m = 0.5f * (lo + hi);
            if (HZE_Fits(s, *du * m, *dv, hw, hh, r)) lo = m;
            else hi = m;
        }
        *du *= lo * 0.99f;
        return;
    }
    if (!HZE_Fits(s, 0.0f, 0.0f, hw, hh, r)) {
        *du = *dv = 0.0f;
        return;
    }
    for (k = 0; k < 14; k++) {
        float m = 0.5f * (lo + hi);
        if (HZE_Fits(s, *du * m, *dv * m, hw, hh, r)) lo = m;
        else hi = m;
    }
    *du *= lo * 0.99f, *dv *= lo * 0.99f;
}

// [benchsize] the place nearest (du, dv) where the whole quad fits on the face (every cell centre tried); 0 = nowhere
static int HZE_FindRoom(const hzeSpot_t *s, float hw, float hh, float r, float *du, float *dv)
{
    float best = 1e9f, bu = 0, bv = 0;
    int   i, j, found = 0;
    if (s->fnu <= 0) return 0;
    for (j = 0; j < s->fnv; j++) {
        for (i = 0; i < s->fnu; i++) {
            float cu = s->fu0 + (i + 0.5f) * s->fcu, cv = s->fv0 + (j + 0.5f) * s->fcv;
            float d  = (cu - *du) * (cu - *du) + (cv - *dv) * (cv - *dv);
            if (d < best && HZE_Fits(s, cu, cv, hw, hh, r)) {
                best = d, bu = cu, bv = cv, found = 1;
            }
        }
    }
    if (found) *du = bu, *dv = bv;
    return found;
}

static int HZE_Place(const hzeSpot_t *s, float width, float aspect, const hzeItem_t *it, hzeQuad_t *q)
{
    float sc = it ? hze_clamp(it->scale, HZE_SCALE_MIN, HZE_SCALE_MAX) : 1.0f, du = it ? it->du : 0, dv = it ? it->dv : 0;
    float r = it ? hze_clamp(it->rot, -30.0f, 30.0f) * 0.01745329f : 0.0f, cr = cosf(r), sr = sinf(r), grow;
    int   i;

    width *= sc;
    grow = (sc - 1.0f) * 0.5f;
    if (s->fnu > 0) {
        // [benchfix] anywhere on the face: the whole quad stays on usable cells (no edge, no corner, no hand).
        // [benchsize] a bigger piece first looks for room ELSEWHERE on the face (the nearest place it fits whole: the
        // solver's rectangle sits where the hip view reads it best, rarely where the face is widest); only a piece the face
        // has no room for anywhere is made smaller (down to 40 %), so SIZE + is limited by the face, never by the spot's
        // first rectangle
        if (!HZE_Fits(s, du, dv, width * 0.5f, width * 0.5f / aspect, r)) {
            float bu = du, bv = dv;
            if (HZE_FindRoom(s, width * 0.5f, width * 0.5f / aspect, r, &bu, &bv)) {
                du = bu, dv = bv;
            }
        }
        if (!HZE_Fits(s, du, dv, width * 0.5f, width * 0.5f / aspect, r) && !HZE_Fits(s, 0.0f, 0.0f, width * 0.5f, width * 0.5f / aspect, r)) {
            float lo = 0.4f, hi = 1.0f;
            int   k;
            for (k = 0; k < 10; k++) {
                float m = 0.5f * (lo + hi);
                if (HZE_Fits(s, 0.0f, 0.0f, width * m * 0.5f, width * m * 0.5f / aspect, r)) lo = m;
                else hi = m;
            }
            width *= lo;
        }
        HZE_ClampOnFace(s, width * 0.5f, width * 0.5f / aspect, r, &du, &dv);
    } else {
        // no face grid (an older table): the centre's range shrinks as the quad grows, so the quad stays on its patch
        float g0 = grow > 0 ? grow * width / sc : 0, h0 = grow > 0 ? grow * width / sc / aspect : 0;
        float a0 = s->du0 + g0, a1 = s->du1 - g0, b0 = s->dv0 + h0, b1 = s->dv1 - h0;
        du = a0 <= a1 ? hze_clamp(du, a0, a1) : 0.5f * (s->du0 + s->du1);
        dv = b0 <= b1 ? hze_clamp(dv, b0, b1) : 0.5f * (s->dv0 + s->dv1);
    }
    for (i = 0; i < 3; i++) {
        q->o[i] = s->o[i] + s->u[i] * du + s->v[i] * dv;
        q->u[i] = cr * s->u[i] + sr * s->v[i];
        q->v[i] = -sr * s->u[i] + cr * s->v[i];
        if (it && it->mirror) q->u[i] = -q->u[i];
    }
    q->n[0] = s->u[1] * s->v[2] - s->u[2] * s->v[1];
    q->n[1] = s->u[2] * s->v[0] - s->u[0] * s->v[2];
    q->n[2] = s->u[0] * s->v[1] - s->u[1] * s->v[0];
    q->width  = width;
    q->aspect = aspect;
    q->metal  = s->metal;
    hze_cpy(q->spot, s->name, sizeof(q->spot));
    return 1;
}

static int HZE_PlaceDecal(const hzeTables_t *t, const hzeSpot_t *s, int decal, float size, const hzeItem_t *it, hzeQuad_t *q)
{
    const hzeDecal_t *d = &t->decals[decal];
    float             L = size > 0 ? size : d->size, w, h, k = 1.0f, cap = s->sq > 0 ? s->sq * 1.15f : L;
    w = d->aspect >= 1.0f ? L : L * d->aspect;
    h = w / d->aspect;
    if (h > cap) k = cap / h;
    if (w * k > s->width * 1.05f) k = s->width * 1.05f / w;
    HZE_Place(s, w * k, d->aspect, it, q);
    q->kind  = 2;
    q->decal = decal;
    return 1;
}

static const char *HZE_FinishOf(const char *tiki, const char *key)
{
    const char *b = tiki, *p;
    size_t      n = strlen(key);
    for (p = tiki; *p; p++) {
        if (*p == '/' || *p == '\\') b = p + 1;
    }
    if (!n || strlen(b) <= n + 4) return "";
    {
        char tmp[64];
        hze_cpy(tmp, b, sizeof(tmp));
        tmp[n] = 0;
        if (hze_stricmp(tmp, key) || b[n] != '_') return "";
    }
    b += n + 1; // "<finish>.tik"
    // [bug-14037] the second finish set's files are <gun>_fs2_<finish>.tik, hzm_finish_decals.txt lists <finish>
    if (!strncmp(b, "fs2_", 4)) b += 4;
    return b;
}

// [bug-14037] do two pieces on faces looking the same way touch? (a hair of room between them counts as touching)
static int HZE_QuadsTouch(const hzeQuad_t *a, const hzeQuad_t *b)
{
    const float gap = 0.12f;
    int         k, i;
    if (a->n[0] * b->n[0] + a->n[1] * b->n[1] + a->n[2] * b->n[2] < 0.5f) return 0;
    for (k = 0; k < 4; k++) {
        // separating axes: the two sides of each rectangle
        const hzeQuad_t *q = k < 2 ? a : b;
        const float     *x = (k & 1) ? q->v : q->u;
        float            d = 0, ra = 0, rb = 0, au = 0, av = 0, bu = 0, bv = 0;
        for (i = 0; i < 3; i++) {
            d += (b->o[i] - a->o[i]) * x[i];
            au += a->u[i] * x[i], av += a->v[i] * x[i], bu += b->u[i] * x[i], bv += b->v[i] * x[i];
        }
        ra = 0.5f * a->width * (fabsf(au) + fabsf(av) / a->aspect);
        rb = 0.5f * b->width * (fabsf(bu) + fabsf(bv) / b->aspect);
        if (fabsf(d) > ra + rb + gap) return 0;
    }
    return 1;
}

static int HZE_TouchesAny(const hzeQuad_t *q, const hzeQuad_t *placed, int numPlaced)
{
    int j;
    for (j = 0; j < numPlaced; j++) {
        if (HZE_QuadsTouch(q, &placed[j])) return 1;
    }
    return 0;
}

// [bug-14037] the emblem that comes with a finish: 'scale' x its own size on this spot's face, at the spot's centre or the
// nearest place where all of it lies on the face and clear of the player's words and emblems; 0 = no such place
static int HZE_PlaceFinish(const hzeTables_t *t, const hzeSpot_t *s, int decal, float size, float scale, const hzeItem_t *it,
                           const hzeQuad_t *placed, int numPlaced, hzeQuad_t *q)
{
    const hzeDecal_t *d = &t->decals[decal];
    float             L = (size > 0 ? size : d->size) * scale, w = d->aspect >= 1.0f ? L : L * d->aspect, h = w / d->aspect;
    float             best = 1e9f;
    int               i, j;
    if (s->fnu <= 0) return 0; // no face grid: nothing says where the flat part ends
    if (HZE_Fits(s, it->du, it->dv, w * 0.5f, h * 0.5f, it->rot * 0.01745329f)) {
        HZE_Place(s, w, d->aspect, it, q);
        if (!HZE_TouchesAny(q, placed, numPlaced)) best = 0;
    }
    for (j = 0; j < s->fnv && best > 0; j++) {
        for (i = 0; i < s->fnu; i++) {
            hzeQuad_t c;
            hzeItem_t m = *it;
            float     e;
            m.du = s->fu0 + (i + 0.5f) * s->fcu, m.dv = s->fv0 + (j + 0.5f) * s->fcv;
            e    = (m.du - it->du) * (m.du - it->du) + (m.dv - it->dv) * (m.dv - it->dv) + 1e-6f;
            if (e >= best || !HZE_Fits(s, m.du, m.dv, w * 0.5f, h * 0.5f, m.rot * 0.01745329f)) continue;
            HZE_Place(s, w, d->aspect, &m, &c);
            if (HZE_TouchesAny(&c, placed, numPlaced)) continue;
            best = e, *q = c;
        }
    }
    if (best >= 1e9f) return 0;
    q->kind  = 2;
    q->decal = decal;
    return 1;
}

// [bug-14037] the number of this gun among those with finish emblems (the bit order of the u_finoff userinfo string that
// tells the other players whose emblem is taken off), -1 = none. The order is the table's own: the same files, the same order.
static int HZE_FinishGunIndex(const hzeTables_t *t, const char *key)
{
    int i, n = 0;
    for (i = 0; i < t->numUses; i++) {
        const char *e = t->uses[i].tiki + strlen(t->uses[i].tiki);
        if (e - t->uses[i].tiki <= 17 || hze_stricmp(e - 17, "_fs2_airborne.tik")) continue;
        if (!hze_stricmp(t->uses[i].key, key)) return n;
        n++;
    }
    return -1;
}

// does this finish bring an emblem?
static int HZE_FinishHasEmblem(const hzeTables_t *t, const char *tiki, const char *key)
{
    char finish[32];
    int  i;
    hze_cpy(finish, HZE_FinishOf(tiki, key), sizeof(finish));
    if (strlen(finish) <= 4) return 0;
    finish[strlen(finish) - 4] = 0;
    for (i = 0; i < t->numFDecals; i++) {
        if (!hze_stricmp(t->fdecals[i].finish, finish)) return 1;
    }
    return 0;
}

// every quad for this gun: the engraving, the finish's decals, the player's emblems
// [benchsize] the letters' height on a text quad of each layout: cap height = this x quad height (Engrave_Carve)
static float HZE_TextCapFrac(int kind)
{
    return kind == 0 ? 0.50f : 0.39f;
}

static int HZE_KindOfLines(int lines)
{
    return lines == 3 ? 3 : (lines == 2 ? 1 : 0);
}

static float HZE_AspectOfKind(int kind)
{
    return kind == 3 ? 2.0f : (kind == 1 ? 4.0f : 8.0f);
}

// [benchsize] the words at SIZE s: the letters s times as tall as on the spot's own layout. The spot's rectangle is
// already the biggest of its layout there, so for s > 1 the other layouts are tried too (one long line along a long
// face, two lines on a tall one) - the layout that gets the letters nearest the asked height wins; the face is the
// only limit (HZE_Place keeps every one of them whole on it)
static void HZE_PlaceText(const hzeSpot_t *s, const hzeItem_t *it, hzeQuad_t *q)
{
    const int   base   = HZE_KindOfLines(s->lines);
    const float sc     = it ? hze_clamp(it->scale, HZE_SCALE_MIN, HZE_SCALE_MAX) : 1.0f;
    const float w0     = s->width * HZE_TEXT_DEFAULT;
    const float cap0   = HZE_TextCapFrac(base) * w0 / HZE_AspectOfKind(base);
    const float target = cap0 * sc;
    static const int kinds[3] = {0, 1, 3};
    float       best = -1.0f;
    int         k;
    hzeQuad_t   tq;
    hzeItem_t   ti;

    // the spot's own layout first (also the only one for SIZE <= 100 %)
    HZE_Place(s, w0, HZE_AspectOfKind(base), it, q);
    q->kind = base;
    best    = HZE_TextCapFrac(base) * q->width / q->aspect;
    if (sc <= 1.0f || best >= target * 0.98f || s->fnu <= 0) {
        q->decal = -1;
        return;
    }
    for (k = 0; k < 3; k++) {
        float asp, w, cap;
        if (kinds[k] == base) {
            continue;
        }
        asp = HZE_AspectOfKind(kinds[k]);
        w   = target / HZE_TextCapFrac(kinds[k]) * asp; // the width that carries letters of the asked height
        ti       = *it;
        ti.scale = 1.0f;
        HZE_Place(s, w, asp, &ti, &tq);
        cap = HZE_TextCapFrac(kinds[k]) * tq.width / tq.aspect;
        if (cap > best * 1.02f && cap <= target * 1.02f) {
            best    = cap;
            *q      = tq;
            q->kind = kinds[k];
        }
    }
    q->decal = -1;
}

// [free placement] the quad of a piece the player put down with a click: centred on the clicked point, flat on the
// surface's tangent plane there (n), reading along u, turned by TILT, sized by SIZE. No spot, no face: the bench checked
// the size against the mesh when it was placed, and re-checks on every MOVE / TILT / SIZE press.
static void HZE_PlaceFree(const hzeItem_t *it, float aspect, hzeQuad_t *q)
{
    float       sc = hze_clamp(it->scale, HZE_SCALE_MIN, HZE_SCALE_MAX);
    float       r  = hze_clamp(it->rot, -30.0f, 30.0f) * 0.01745329f, cr = cosf(r), sr = sinf(r);
    const float *u = it->fu, *n = it->fn;
    float       v[3];
    int         i;
    v[0] = n[1] * u[2] - n[2] * u[1]; // v = n x u, so u x v = n: read from outside, the piece is not mirrored
    v[1] = n[2] * u[0] - n[0] * u[2];
    v[2] = n[0] * u[1] - n[1] * u[0];
    for (i = 0; i < 3; i++) {
        q->o[i] = it->fo[i];
        q->u[i] = cr * u[i] + sr * v[i];
        q->v[i] = -sr * u[i] + cr * v[i];
        q->n[i] = n[i];
        if (it->mirror) q->u[i] = -q->u[i];
    }
    q->width  = it->fw * sc;
    q->aspect = aspect;
    q->metal  = it->fmetal;
    q->decal  = it->decal;
    q->kind   = it->decal >= 0 ? 2 : it->fkind;
    hze_cpy(q->spot, HZE_FREE_SPOT, sizeof(q->spot));
}

// textLen: the letters of the words (0 = none); words of up to HZE_SHORT_LEN letters use the gun's engrave_short spot (two
// lines on a 2:1 quad: bigger letters) when it has one and the player kept the default place
#define HZE_SHORT_LEN 10
// world = the gun as others see it (a comrade's, one's own in third person, on the ground): fin_w, a place clear of the left
// hand of the third person poses, goes before the places chosen for the owner's own view
static int HZE_BuildView(const hzeTables_t *t, const char *tiki, const char *custStr, int textLen, hzeQuad_t *out, int maxq, int world)
{
    const char *key = HZE_KeyForTiki(t, tiki), *fin;
    hzeCust_t   c;
    char        finish[32];
    int         nq = 0, i, g;

    if (!key[0]) return 0;
    HZE_ParseCust(t, custStr, &c);
    fin = HZE_FinishOf(tiki, key);
    hze_cpy(finish, fin, sizeof(finish));
    if (strlen(finish) > 4) finish[strlen(finish) - 4] = 0; // drop ".tik"

    if (textLen > 0 && !c.notext && nq < maxq && c.text.free) {
        HZE_PlaceFree(&c.text, HZE_AspectOfKind(c.text.fkind), &out[nq]);
        nq++;
    } else if (textLen > 0 && !c.notext && nq < maxq) {
        const hzeSpot_t *s = NULL;
        if (textLen <= HZE_SHORT_LEN && (!c.text.spot[0] || !hze_stricmp(c.text.spot, "engrave"))) {
            s = hze_spot((hzeTables_t *)t, key, "engrave_short");
        }
        if (!s) {
            s = HZE_PickSpot(t, key, c.text.spot[0] ? c.text.spot : "engrave", 1, out, 0);
        }
        if (s) {
            HZE_PlaceText(s, &c.text, &out[nq]);
            out[nq].decal = -1;
            nq++;
        }
    }
    for (i = 0; i < c.numEmb && nq < maxq; i++) {
        const hzeSpot_t *s;
        if (c.emb[i].free) {
            if (c.emb[i].decal >= 0 && c.emb[i].decal < t->numDecals && !t->decals[c.emb[i].decal].missing) {
                HZE_PlaceFree(&c.emb[i], t->decals[c.emb[i].decal].aspect, &out[nq]);
                nq++;
            }
            continue;
        }
        s = HZE_PickSpot(t, key, c.emb[i].spot, 0, out, nq);
        if (s && !t->decals[c.emb[i].decal].missing && HZE_PlaceDecal(t, s, c.emb[i].decal, 0, &c.emb[i], &out[nq])) {
            nq++;
        }
    }
    if (!c.nofinish) {
        for (g = 0, i = 0; i < t->numFDecals && nq < maxq; i++) {
            const hzeFDecal_t *f = &t->fdecals[i];
            int                j, d, k, done = 0;
            hzeItem_t          it;
            if (f->group == g) continue; // this group is already placed (or failed)
            if (!(f->finish[0] == '*' || (finish[0] && !hze_stricmp(f->finish, finish)))) continue;
            d = HZE_FindDecal(t, f->decal);
            if (d < 0 || t->decals[d].missing) continue;
            // [bug-14037] a side face the player sees in first person when it holds the emblem at a readable size, else the
            // big flat place on the gun's right (the side the Armory shows), else on its left (hzm_finish_spots.txt), else the same again smaller; a gun
            // without room beside the player's own pieces shows none
            if (world) {
                static const float  wscale[8] = {1.0f, 0.8f, 0.65f, 0.6f, 0.5f, 0.45f, 0.42f, 0.36f};
                const hzeSpot_t    *s         = hze_spot((hzeTables_t *)t, key, "fin_w");
                for (k = 0; k < 8 && s && !done; k++) {
                    HZE_ItemDefaults(&it, d);
                    it.du = f->du, it.dv = f->dv, it.rot = f->rot, it.mirror = f->mirror;
                    done = HZE_PlaceFinish(t, s, d, f->size, wscale[k], &it, out, nq, &out[nq]);
                }
            }
            for (k = 0; k < 13 && !done; k++) {
                static const char *const where[3][2] = {{"fin_v", NULL}, {"fin_r", NULL}, {"fin_l", NULL}};
                static const struct { int where; float scale; } step[13] = {
                    {0, 1.0f}, {0, 0.8f}, {0, 0.65f}, {1, 1.0f}, {1, 0.8f}, {2, 1.0f}, {2, 0.8f}, {1, 0.6f}, {2, 0.6f}, {1, 0.45f}, {2, 0.45f},
                    // the Nagant revolver (Afrika Korps, Trench Art) and the Welrod (Parade) hold no more than 43 percent
                    {1, 0.42f}, {2, 0.42f}};
                for (j = 0; where[step[k].where][j] && !done; j++) {
                    const hzeSpot_t *s = hze_spot((hzeTables_t *)t, key, where[step[k].where][j]);
                    if (!s) continue;
                    HZE_ItemDefaults(&it, d);
                    it.du = f->du, it.dv = f->dv, it.rot = f->rot, it.mirror = f->mirror;
                    done = HZE_PlaceFinish(t, s, d, f->size, step[k].scale, &it, out, nq, &out[nq]);
                }
            }
            g = f->group;
            nq += done;
        }
    }
    return nq;
}

static int HZE_Build(const hzeTables_t *t, const char *tiki, const char *custStr, int textLen, hzeQuad_t *out, int maxq)
{
    return HZE_BuildView(t, tiki, custStr, textLen, out, maxq, 0);
}

#endif
