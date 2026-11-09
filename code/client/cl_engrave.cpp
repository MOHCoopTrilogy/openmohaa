/*
===========================================================================
HZM coop [engraving 2026-11-09] - the personal weapon engraving: words the player carves into every gun they hold.

User: "can we build a personal engraving that can be applied to any gun? They can engrave whatever words they want
(needs to be visible on any gun you hold so placement should be visible) and look like a knife carved the engraving
text?"

This file owns the TEXTURE. The text (cvar cl_engraveText, typed in the Armory) is sanitised, then cut letter by letter
with a small angular stroke alphabet - straight knife strokes, the way letters are scratched into a stock - into a
1024x128 RGBA image, which the renderer keeps under ENGRAVE_IMAGE (re.SetDynamicImage, tr_hzm_dynimage.c). It is
redone only when the text changes, and sent again after every renderer start (CL_StartHunkUsers), before the UI and
the cgame register the shaders that sample it (scripts/hzm_engrave.shader in the mod).

The image is not a picture of letters. RGB is a 2x-modulate map (128 = leave the gun alone) applied over the gun's own
lit surface, so the cut takes the wood's or the steel's colour and the scene's light: each V-groove has a lit wall and
a shadowed wall, a darker floor, a thin raised burr along the lip, and pale chips where the blade tore out a splinter.
Alpha is a highlight for steel (bright scratch on blued metal), added by the metal shader only. The cgame places it on
the gun (cg_engrave.c); the Armory and the weapon viewer show the same image.

Strokes are jittered per letter (angle, baseline, length, width along the cut) from a seed made of the text itself, so
the same words always carve the same way and no two letters are identical.
===========================================================================
*/
#include "client.h"

#define ENGRAVE_IMAGE   "textures/hzm/engrave_dyn.tga"
#define ENGRAVE_W       1024
#define ENGRAVE_H       128
#define ENGRAVE_SS      2            // supersampling of the cut
#define ENGRAVE_MAXLEN  20

static cvar_t *cl_engrave;          // 0 = off (nothing drawn; the cgame and UI read it too)
static cvar_t *cl_engraveText;      // the words, archived
static char    s_engraveDone[64];   // the text last carved
static int     s_engraveRenderer = -1;

// ------------------------------------------------------------------------------------------------- the alphabet
// A 4 x 6 grid (y up, baseline 0). '|' starts a new stroke. Round letters are cut as straight facets, as a knife does.
typedef struct {
    char        c;
    const char *strokes;
} engraveGlyph_t;

static const engraveGlyph_t s_glyphs[] = {
    {'A', "0,0 2,6 4,0 | 0.8,2.3 3.2,2.3"},
    {'B', "0,0 0,6 3,6 4,5 4,4.1 3,3.2 0,3.2 | 3,3.2 4,2.3 4,1 3,0 0,0"},
    {'C', "4,5 3,6 1,6 0,5 0,1 1,0 3,0 4,1"},
    {'D', "0,0 0,6 2.6,6 4,4.5 4,1.5 2.6,0 0,0"},
    {'E', "4,6 0,6 0,0 4,0 | 0,3.1 3,3.1"},
    {'F', "4,6 0,6 0,0 | 0,3.1 3,3.1"},
    {'G', "4,5 3,6 1,6 0,5 0,1 1,0 3,0 4,1 4,2.8 2.2,2.8"},
    {'H', "0,0 0,6 | 4,0 4,6 | 0,3.1 4,3.1"},
    {'I', "0.6,6 2.6,6 | 1.6,6 1.6,0 | 0.6,0 2.6,0"},
    {'J', "1.2,6 4,6 | 3.2,6 3.2,1 2.2,0 1,0 0,1"},
    {'K', "0,0 0,6 | 4,6 0,2.4 | 1.3,3.3 4,0"},
    {'L', "0,6 0,0 4,0"},
    {'M', "0,0 0,6 2,2.8 4,6 4,0"},
    {'N', "0,0 0,6 4,0 4,6"},
    {'O', "1,0 0,1 0,5 1,6 3,6 4,5 4,1 3,0 1,0"},
    {'P', "0,0 0,6 3,6 4,5 4,3.8 3,2.8 0,2.8"},
    {'Q', "1,0 0,1 0,5 1,6 3,6 4,5 4,1 3,0 1,0 | 2.4,1.6 4.3,-0.4"},
    {'R', "0,0 0,6 3,6 4,5 4,3.8 3,2.8 0,2.8 | 2,2.8 4,0"},
    {'S', "4,5 3,6 1,6 0,5 0,4 1,3.1 3,2.9 4,2 4,1 3,0 1,0 0,1"},
    {'T', "0,6 4,6 | 2,6 2,0"},
    {'U', "0,6 0,1 1,0 3,0 4,1 4,6"},
    {'V', "0,6 2,0 4,6"},
    {'W', "0,6 1,0 2,4 3,0 4,6"},
    {'X', "0,6 4,0 | 4,6 0,0"},
    {'Y', "0,6 2,3.2 4,6 | 2,3.2 2,0"},
    {'Z', "0,6 4,6 0,0 4,0"},
    {'0', "1,0 0,1 0,5 1,6 3,6 4,5 4,1 3,0 1,0 | 0.7,1 3.3,5"},
    {'1', "0.6,4.8 2,6 2,0 | 0.8,0 3.2,0"},
    {'2', "0,5 1,6 3,6 4,5 4,3.8 0,0 4,0"},
    {'3', "0,5 1,6 3,6 4,5 4,4.1 3,3.1 1.6,3.1 | 3,3.1 4,2.2 4,1 3,0 1,0 0,1"},
    {'4', "3,0 3,6 0,1.8 4,1.8"},
    {'5', "4,6 0.4,6 0,3.4 3,3.6 4,2.6 4,1 3,0 1,0 0,1"},
    {'6', "3.6,6 1.6,6 0,4 0,1 1,0 3,0 4,1 4,2.4 3,3.4 1,3.4 0,2.4"},
    {'7', "0,6 4,6 1.6,0"},
    {'8', "1,3.2 0,4.2 0,5.2 1,6 3,6 4,5.2 4,4.2 3,3.2 1,3.2 0,2.2 0,1 1,0 3,0 4,1 4,2.2 3,3.2"},
    {'9', "0.4,0 2.4,0 4,2 4,5 3,6 1,6 0,5 0,3.6 1,2.6 3,2.6 4,3.6"},
    {'.', "0.3,0 0.7,0.5"},
    {',', "0.8,0.6 0.2,-0.9"},
    {'-', "0.4,3 3.2,3"},
    {'\'', "0.6,6 0.4,4.5"},
    {'!', "0.5,6 0.5,1.8 | 0.3,0 0.7,0.5"},
    {'?', "0,5 1,6 3,6 4,5 4,4 2,2.6 2,1.6 | 1.8,0 2.2,0.5"},
    {'&', "4,0 1,4.4 1,5.4 1.8,6 2.8,6 3.4,5.2 3.2,4.4 0.4,2 0,1 1,0 2.6,0 4,1.8"},
    {'#', "1.2,0 1.8,6 | 2.8,0 3.4,6 | 0,2 4,2 | 0.4,4 4.2,4"},
    {'/', "0,0 3,6"},
    {':', "0.3,4 0.7,4.5 | 0.3,0.6 0.7,1.1"},
    {'(', "2,6 0.6,4.6 0.4,1.4 2,0"},
    {')', "0,6 1.4,4.6 1.6,1.4 0,0"},
    {'+', "2,1 2,5 | 0,3 4,3"},
    {'"', "0.4,6 0.4,4.6 | 1.6,6 1.6,4.6"},
    {'*', "2,1.6 2,5.2 | 0.6,4.4 3.4,2.4 | 0.6,2.4 3.4,4.4"},
    {'=', "0.4,2.2 3.6,2.2 | 0.4,3.8 3.6,3.8"},
    {'_', "0,-0.3 4,-0.3"},
    {'<', "3.6,5 0.4,3 3.6,1"},
    {'>', "0.4,5 3.6,3 0.4,1"},
    {'%', "0,0 4,6 | 0.4,5.2 1,5.8 | 3,0.8 3.6,0.2"},
    {'$', "4,5 3,5.6 1,5.6 0,4.6 1,3.2 3,2.8 4,1.6 3,0.4 1,0.4 0,1 | 2,6.4 2,-0.4"},
    {0, NULL}};

#define ENGRAVE_MAXPTS 24
typedef struct {
    int   n;
    float x[ENGRAVE_MAXPTS], y[ENGRAVE_MAXPTS];
} engraveStroke_t;

static int Engrave_ParseGlyph(char c, engraveStroke_t *out, int maxStrokes, float *minx, float *maxx)
{
    const engraveGlyph_t *g;
    const char           *p;
    int                   ns = 0;

    for (g = s_glyphs; g->c; g++) {
        if (g->c == c) {
            break;
        }
    }
    *minx = 0;
    *maxx = 0;
    if (!g->c) {
        return 0;
    }
    *minx = 99;
    *maxx = -99;
    out[0].n = 0;
    for (p = g->strokes; *p;) {
        float x, y;
        int   used;

        while (*p == ' ') {
            p++;
        }
        if (*p == '|') {
            p++;
            if (out[ns].n > 0 && ns + 1 < maxStrokes) {
                ns++;
                out[ns].n = 0;
            }
            continue;
        }
        if (!*p || sscanf(p, "%f,%f%n", &x, &y, &used) != 2) {
            break;
        }
        p += used;
        if (out[ns].n < ENGRAVE_MAXPTS) {
            out[ns].x[out[ns].n] = x;
            out[ns].y[out[ns].n] = y;
            out[ns].n++;
            if (x < *minx) *minx = x;
            if (x > *maxx) *maxx = x;
        }
    }
    return out[ns].n > 0 ? ns + 1 : ns;
}

// ------------------------------------------------------------------------------------------------- text
// printable ASCII only, trimmed, runs of spaces folded, upper case (the alphabet is capitals), at most ENGRAVE_MAXLEN
void CL_Engrave_Sanitize(const char *in, char *out, int outSize)
{
    int n = 0, space = 0;

    for (; in && *in && n < outSize - 1 && n < ENGRAVE_MAXLEN; in++) {
        unsigned char c = (unsigned char)*in;
        const engraveGlyph_t *g;

        if (c >= 'a' && c <= 'z') {
            c = (unsigned char)(c - 'a' + 'A');
        }
        if (c == ' ' || c == '\t') {
            space = n > 0;
            continue;
        }
        if (c < 33 || c > 126) {
            continue;
        }
        for (g = s_glyphs; g->c && g->c != (char)c; g++) {
        }
        if (!g->c) {
            continue; // no cut for it (e.g. '@', '^', '~', '{', '|')
        }
        if (space && n < outSize - 2 && n < ENGRAVE_MAXLEN - 1) {
            out[n++] = ' ';
        }
        space    = 0;
        out[n++] = (char)c;
    }
    out[n] = 0;
}

// ------------------------------------------------------------------------------------------------- carving
static unsigned int s_rng;

static float Engrave_Rand(void) // 0..1
{
    s_rng = s_rng * 1664525u + 1013904223u;
    return (float)((s_rng >> 8) & 0xFFFF) / 65535.0f;
}

static float Engrave_Sym(float a)
{
    return (Engrave_Rand() * 2.0f - 1.0f) * a;
}

typedef struct {
    float depth;  // 0..1 V depth at this pixel (max over the cuts)
    float nx, ny; // unit vector from the cut's centre line to this pixel (which wall)
    float rim;    // 0..1 lip / burr just outside a cut
    float chip;   // 0..1 torn chip
} engraveCell_t;

static void Engrave_Segment(engraveCell_t *buf, int W, int H, float ax, float ay, float bx, float by, float w0, float w1,
                            float wob, float wobPhase, int capA, int capB, float lean)
{
    float dx = bx - ax, dy = by - ay, len2 = dx * dx + dy * dy, len = (float)sqrt(len2), wmax = (w0 > w1 ? w0 : w1) * 1.15f;
    int   x0, x1, y0, y1, x, y;

    if (len < 0.5f) {
        return;
    }
    x0 = (int)floor((ax < bx ? ax : bx) - wmax - 3);
    x1 = (int)ceil((ax > bx ? ax : bx) + wmax + 3);
    y0 = (int)floor((ay < by ? ay : by) - wmax - 3);
    y1 = (int)ceil((ay > by ? ay : by) + wmax + 3);
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > W - 1) x1 = W - 1;
    if (y1 > H - 1) y1 = H - 1;
    for (y = y0; y <= y1; y++) {
        for (x = x0; x <= x1; x++) {
            float          px = x + 0.5f - ax, py = y + 0.5f - ay, t = (px * dx + py * dy) / len2, cx, cy, ex, ey, d, d0, w, k;
            engraveCell_t *c;

            if (t < 0) t = 0;
            if (t > 1) t = 1;
            cx = ax + dx * t;
            cy = ay + dy * t;
            ex = x + 0.5f - cx;
            ey = y + 0.5f - cy;
            d  = (float)sqrt(ex * ex + ey * ey);
            d0 = d;
            // the blade's width along the cut: from w0 to w1, a slow wobble, and a taper where the knife goes in and out
            w = w0 + (w1 - w0) * t;
            w *= 1.0f + wob * (float)sin(wobPhase + t * len * 0.21f) + wob * 0.5f * (float)sin(wobPhase * 1.7f + t * len * 0.63f);
            k = 1.0f;
            if (capA && t * len < w * 1.4f) {
                k = 0.5f + 0.5f * (t * len) / (w * 1.4f);
            }
            if (capB && (1.0f - t) * len < w * 1.4f) {
                float k2 = 0.5f + 0.5f * ((1.0f - t) * len) / (w * 1.4f);
                k        = k < k2 ? k : k2;
            }
            w *= k;
            c = &buf[y * W + x];
            if (t > 0.0f && t < 1.0f) {
                // inside the cut's length: the knife leans, so one wall is wide and shallow, the other narrow and steep
                float sd = (dx * ey - dy * ex) / len, ws = sd >= 0 ? w * (1.0f + lean) : w * (1.0f - lean);
                d0 = sd >= 0 ? sd : -sd;
                d  = d0 * w / ws;
            }
            if (d < w) {
                float depth = 1.0f - d / w;
                if (depth > c->depth) {
                    c->depth = depth;
                    if (d0 > 1e-4f) {
                        c->nx = ex / d0;
                        c->ny = ey / d0;
                    } else {
                        c->nx = -dy / len;
                        c->ny = dx / len;
                    }
                }
            } else if (c->depth <= 0 && d < w + 2.6f * ENGRAVE_SS) {
                float r = 1.0f - (d - w) / (2.6f * ENGRAVE_SS);
                if (r > c->rim) {
                    c->rim = r;
                    c->nx  = d0 > 1e-4f ? ex / d0 : 0;
                    c->ny  = d0 > 1e-4f ? ey / d0 : 0;
                }
            }
        }
    }
}

static void Engrave_Chip(engraveCell_t *buf, int W, int H, float cx, float cy, float r, float ang)
{
    // a small torn triangle at the lip: the point toward the outside, ragged
    float ax = cx + (float)cos(ang) * r * 1.05f, ay = cy + (float)sin(ang) * r * 1.05f;
    float bx = cx + (float)cos(ang + 2.2f) * r, by = cy + (float)sin(ang + 2.2f) * r;
    float qx = cx + (float)cos(ang - 2.2f) * r, qy = cy + (float)sin(ang - 2.2f) * r;
    int   x, y, x0 = (int)(cx - 2 * r - 1), x1 = (int)(cx + 2 * r + 1), y0 = (int)(cy - 2 * r - 1), y1 = (int)(cy + 2 * r + 1);

    for (y = y0; y <= y1; y++) {
        for (x = x0; x <= x1; x++) {
            float px = x + 0.5f, py = y + 0.5f, s1, s2, s3;
            if (x < 0 || y < 0 || x >= W || y >= H) {
                continue;
            }
            s1 = (bx - ax) * (py - ay) - (by - ay) * (px - ax);
            s2 = (qx - bx) * (py - by) - (qy - by) * (px - bx);
            s3 = (ax - qx) * (py - qy) - (ay - qy) * (px - qx);
            if ((s1 >= 0 && s2 >= 0 && s3 >= 0) || (s1 <= 0 && s2 <= 0 && s3 <= 0)) {
                engraveCell_t *c = &buf[y * W + x];
                if (c->depth < 0.05f) {
                    c->chip = 1.0f;
                }
            }
        }
    }
}

static unsigned int Engrave_Hash(const char *s)
{
    unsigned int h = 2166136261u;
    for (; *s; s++) {
        h = (h ^ (unsigned char)*s) * 16777619u;
    }
    return h;
}

// fills rgba (ENGRAVE_W x ENGRAVE_H); an empty text leaves it neutral
static void Engrave_Carve(const char *text, byte *rgba)
{
    const int      W = ENGRAVE_W * ENGRAVE_SS, H = ENGRAVE_H * ENGRAVE_SS;
    engraveCell_t *buf = (engraveCell_t *)Z_Malloc(sizeof(engraveCell_t) * W * H);
    float          adv[ENGRAVE_MAXLEN + 1], total = 0, unit, x, base;
    int            i, n = (int)strlen(text), px, py;
    const float    LX = -0.55f, LY = -0.62f, LZ = 0.56f; // light from the upper left, in image space (y down)

    memset(buf, 0, sizeof(engraveCell_t) * W * H);
    s_rng = Engrave_Hash(text) | 1u;

    // advances: the glyph's own width + a gap; a space is 3 units
    for (i = 0; i < n; i++) {
        engraveStroke_t st[8];
        float           mn, mx;
        if (text[i] == ' ') {
            adv[i] = 3.0f;
        } else {
            Engrave_ParseGlyph(text[i], st, 8, &mn, &mx);
            adv[i] = (mx - mn) + 1.5f;
        }
        total += adv[i];
    }
    if (n > 0) {
        float hUnits = 6.0f + 2.2f; // cap height + room for the cut's width and descenders
        unit         = (float)(H - 6 * ENGRAVE_SS) / hUnits;
        if (total * unit > W - 16 * ENGRAVE_SS) {
            unit = (float)(W - 16 * ENGRAVE_SS) / total;
        }
        x    = (W - total * unit) * 0.5f;
        base = H * 0.5f + 3.0f * unit; // y down: the baseline sits below the middle by half the cap height

        for (i = 0; i < n; i++) {
            engraveStroke_t st[8];
            float           mn, mx, rot = Engrave_Sym(0.045f), sc = 1.0f + Engrave_Sym(0.04f), dyl = Engrave_Sym(0.14f);
            float           cs = (float)cos(rot), sn = (float)sin(rot);
            int             ns, s, p;

            if (text[i] == ' ') {
                x += adv[i] * unit;
                continue;
            }
            ns = Engrave_ParseGlyph(text[i], st, 8, &mn, &mx);
            for (s = 0; s < ns; s++) {
                float w = unit * 0.40f * (0.86f + Engrave_Rand() * 0.24f), wob = 0.05f + Engrave_Rand() * 0.06f,
                      ph = Engrave_Rand() * 6.28f, lean = 0.22f + Engrave_Rand() * 0.18f, gx[ENGRAVE_MAXPTS], gy[ENGRAVE_MAXPTS];
                // jitter every point of the stroke a little; the knife overshoots the ends a touch
                for (p = 0; p < st[s].n; p++) {
                    float lx = (st[s].x[p] - mn - (mx - mn) * 0.5f) * sc + Engrave_Sym(0.10f),
                          ly = (st[s].y[p] - 3.0f) * sc + Engrave_Sym(0.10f) + dyl;
                    float rx = lx * cs - ly * sn, ry = lx * sn + ly * cs;
                    gx[p]    = x + ((mx - mn) * 0.5f + rx) * unit;
                    gy[p]    = base - (ry + 3.0f) * unit;
                }
                if (st[s].n >= 2) {
                    float ex = gx[1] - gx[0], ey = gy[1] - gy[0], el = (float)sqrt(ex * ex + ey * ey) + 1e-3f, o = 0.12f * unit;
                    int   L  = st[s].n - 1;
                    gx[0] -= ex / el * o;
                    gy[0] -= ey / el * o;
                    ex = gx[L] - gx[L - 1];
                    ey = gy[L] - gy[L - 1];
                    el = (float)sqrt(ex * ex + ey * ey) + 1e-3f;
                    gx[L] += ex / el * o;
                    gy[L] += ey / el * o;
                }
                for (p = 0; p + 1 < st[s].n; p++) {
                    float w0 = w * (0.9f + Engrave_Rand() * 0.2f), w1 = w * (0.9f + Engrave_Rand() * 0.2f);
                    float sl = (float)sqrt((gx[p + 1] - gx[p]) * (gx[p + 1] - gx[p]) + (gy[p + 1] - gy[p]) * (gy[p + 1] - gy[p]));
                    int   c, nc;
                    Engrave_Segment(buf, W, H, gx[p], gy[p], gx[p + 1], gy[p + 1], w0, w1, wob, ph + p * 1.3f, p == 0, p + 2 == st[s].n, lean);
                    // chips torn out along the lip, more on long cuts
                    nc = (int)(sl / (unit * 2.2f) + Engrave_Rand() * 1.2f);
                    for (c = 0; c < nc; c++) {
                        float t = 0.15f + Engrave_Rand() * 0.7f, side = Engrave_Rand() < 0.5f ? -1.0f : 1.0f;
                        float tx = (gx[p + 1] - gx[p]) / (sl + 1e-3f), ty = (gy[p + 1] - gy[p]) / (sl + 1e-3f);
                        float nx = -ty * side, ny = tx * side, ww = (w0 + (w1 - w0) * t);
                        float cxp = gx[p] + (gx[p + 1] - gx[p]) * t + nx * ww * 0.85f, cyp = gy[p] + (gy[p + 1] - gy[p]) * t + ny * ww * 0.85f;
                        Engrave_Chip(buf, W, H, cxp, cyp, ww * (0.25f + Engrave_Rand() * 0.25f), (float)atan2(ny, nx) + Engrave_Sym(0.5f));
                    }
                }
            }
            x += adv[i] * unit;
        }
    }

    // shade, then box-filter the supersamples down
    for (py = 0; py < ENGRAVE_H; py++) {
        for (px = 0; px < ENGRAVE_W; px++) {
            float m = 0, a = 0;
            int   sx, sy;
            for (sy = 0; sy < ENGRAVE_SS; sy++) {
                for (sx = 0; sx < ENGRAVE_SS; sx++) {
                    const engraveCell_t *c = &buf[(py * ENGRAVE_SS + sy) * W + px * ENGRAVE_SS + sx];
                    float                mod = 0.5f, hi = 0;
                    if (c->depth > 0) {
                        // V wall: its normal leans toward the cut's centre line; steeper near the lip
                        float k = 1.15f, nx = -c->nx * k, ny = -c->ny * k, nz = 1.0f, nl = (float)sqrt(nx * nx + ny * ny + nz * nz);
                        float lam = (nx * LX + ny * LY + nz * LZ) / nl / LZ; // 1 = as lit as the flat surface
                        float ao  = 1.0f - 0.38f * c->depth;                  // the floor of the cut sees less light
                        if (lam < 0.12f) lam = 0.12f;
                        mod = 0.5f * lam * ao * 1.18f; // fresh-cut wood paler than the stained surface
                        if (mod > 0.95f) mod = 0.95f;
                        hi = lam > 1.0f ? (lam - 1.0f) * 0.9f * (1.0f - 0.6f * c->depth) : 0;
                    } else if (c->chip > 0) {
                        mod = 0.68f;
                        hi  = 0.22f;
                    } else if (c->rim > 0) {
                        // the raised burr: catches light on the side facing it
                        float facing = -(c->nx * LX + c->ny * LY);
                        mod          = 0.5f + c->rim * (facing > 0 ? 0.07f : -0.05f) * (facing > 0 ? facing : -facing) * 1.6f;
                        hi           = facing > 0 ? c->rim * facing * 0.35f : 0;
                    }
                    m += mod;
                    a += hi;
                }
            }
            m /= ENGRAVE_SS * ENGRAVE_SS;
            a /= ENGRAVE_SS * ENGRAVE_SS;
            {
                int v = (int)(m * 255.0f + 0.5f), al = (int)(a * 255.0f + 0.5f);
                byte *o = &rgba[(py * ENGRAVE_W + px) * 4];
                if (v < 0) v = 0;
                if (v > 255) v = 255;
                if (al > 255) al = 255;
                o[0] = o[1] = o[2] = (byte)v;
                o[3]             = (byte)al;
            }
        }
    }
    Z_Free(buf);
}

// ------------------------------------------------------------------------------------------------- upload
static void CL_Engrave_Upload(const char *text)
{
    byte *rgba;
    int   t0 = Sys_Milliseconds();

    if (!re.SetDynamicImage) {
        return;
    }
    rgba = (byte *)Z_Malloc(ENGRAVE_W * ENGRAVE_H * 4);
    Engrave_Carve(text, rgba);
    re.SetDynamicImage(ENGRAVE_IMAGE, ENGRAVE_W, ENGRAVE_H, rgba);
    Z_Free(rgba);
    Q_strncpyz(s_engraveDone, text, sizeof(s_engraveDone));
    Com_DPrintf("^~^~^ ENGRAVE carved \"%s\" in %d ms\n", text, Sys_Milliseconds() - t0);
}

static void CL_Engrave_Register(void)
{
    if (!cl_engrave) {
        cl_engrave     = Cvar_Get("cl_engrave", "1", CVAR_ARCHIVE);
        cl_engraveText = Cvar_Get("cl_engraveText", "", CVAR_ARCHIVE);
    }
}

// the text as it will be carved (sanitised); written back into the cvar when typing left anything out
static const char *CL_Engrave_Text(void)
{
    static char clean[64];

    CL_Engrave_Register();
    CL_Engrave_Sanitize(cl_engraveText->string, clean, sizeof(clean));
    return clean;
}

// every renderer start (CL_StartHunkUsers), before the UI and the cgame register the shaders that sample the image
void CL_Engrave_RendererStarted(void)
{
    CL_Engrave_Upload(CL_Engrave_Text());
    s_engraveRenderer = 1;
}

// every client frame: re-carve only when the words changed
void CL_Engrave_Frame(void)
{
    const char *t;

    if (s_engraveRenderer < 0 || !cls.rendererRegistered) {
        return;
    }
    t = CL_Engrave_Text();
    if (strcmp(t, s_engraveDone)) {
        CL_Engrave_Upload(t);
    }
}
