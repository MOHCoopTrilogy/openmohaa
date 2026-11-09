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

#define ENGRAVE_IMAGE   "textures/hzm/engrave_dyn.tga"   // one line, 1024 x 128
#define ENGRAVE_IMAGE2  "textures/hzm/engrave_dyn2.tga"  // two lines, 512 x 128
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
    {'0', "1,0 0,1 0,5 1,6 3,6 4,5 4,1 3,0 1,0"},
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

// A knife point does not carve a bevel: it scratches. Each letter stroke is 2-4 thin passes of the point, a little off
// each other and diverging, at uneven pressure, skipping here and there, with fibres torn up along the edges and the odd
// slip off the end. What the image stores per pixel is how much of the surface was scratched away (scr) and a thin dark
// edge where the torn fibres catch grime (dark).
typedef struct {
    float scr;
    float dark;
} engraveCell_t;

static float Engrave_Noise1(float x, unsigned int seed) // smooth value noise, -1..1
{
    int          i = (int)floor(x);
    float        f = x - i, u = f * f * (3 - 2 * f);
    unsigned int h0 = ((unsigned int)i * 374761393u) ^ (seed * 668265263u), h1 = ((unsigned int)(i + 1) * 374761393u) ^ (seed * 668265263u);
    float        a, b;
    h0 = (h0 ^ (h0 >> 13)) * 1274126177u;
    h1 = (h1 ^ (h1 >> 13)) * 1274126177u;
    a  = (float)(h0 & 0xFFFF) / 32767.5f - 1.0f;
    b  = (float)(h1 & 0xFFFF) / 32767.5f - 1.0f;
    return a + (b - a) * u;
}

// one pass of the point from a to b: width w, pressure 0..1, with frayed edges and skips
static void Engrave_Pass(engraveCell_t *buf, int W, int H, float ax, float ay, float bx, float by, float w, float pressure,
                         unsigned int seed, float skip)
{
    float dx = bx - ax, dy = by - ay, len2 = dx * dx + dy * dy, len = (float)sqrt(len2), m = w * 2.2f + 2;
    int   x0, x1, y0, y1, x, y;

    if (len < 0.5f) {
        return;
    }
    x0 = (int)floor((ax < bx ? ax : bx) - m);
    x1 = (int)ceil((ax > bx ? ax : bx) + m);
    y0 = (int)floor((ay < by ? ay : by) - m);
    y1 = (int)ceil((ay > by ? ay : by) + m);
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > W - 1) x1 = W - 1;
    if (y1 > H - 1) y1 = H - 1;
    for (y = y0; y <= y1; y++) {
        for (x = x0; x <= x1; x++) {
            float px = x + 0.5f - ax, py = y + 0.5f - ay, t = (px * dx + py * dy) / len2, ex, ey, d, s, ww, pr;
            engraveCell_t *c;
            if (t < 0) t = 0;
            if (t > 1) t = 1;
            ex = px - dx * t;
            ey = py - dy * t;
            d  = (float)sqrt(ex * ex + ey * ey);
            s  = t * len; // arc length along the pass
            // the point skips where the grain fights it
            if (skip > 0 && Engrave_Noise1(s * 0.045f, seed + 7) > 1.0f - skip * 2.0f) {
                continue;
            }
            // frayed width: fast noise per side, pressure easing on and off along the pass, faint at the ends
            ww = w * (1.0f + 0.45f * Engrave_Noise1(s * 0.6f + ((ex * dy - ey * dx) > 0 ? 50.0f : 0.0f), seed)
                      + 0.25f * Engrave_Noise1(s * 0.13f, seed + 3));
            pr = pressure * (0.7f + 0.3f * Engrave_Noise1(s * 0.05f, seed + 11));
            {
                float endf = (s < w * 3 ? s / (w * 3) : 1.0f) * ((len - s) < w * 2 ? (len - s) / (w * 2) : 1.0f);
                pr *= 0.35f + 0.65f * endf;
            }
            if (ww < 0.3f) ww = 0.3f;
            c = &buf[y * W + x];
            if (d < ww) {
                float q = d / ww, I = pr * (1.0f - q * q);
                c->scr = 1.0f - (1.0f - c->scr) * (1.0f - I);
            } else if (d < ww * 1.9f) {
                float e = (1.0f - (d - ww) / (ww * 0.9f)) * pr * 0.5f;
                if (e > c->dark) c->dark = e;
            }
        }
    }
}

typedef struct {
    float x, y;
} engravePt_t;

// a stroke as the hand made it: a wobbling, slightly bowed line, cut in several passes
static void Engrave_Stroke(engraveCell_t *buf, int W, int H, float ax, float ay, float bx, float by, float unit)
{
    float dx = bx - ax, dy = by - ay, len = (float)sqrt(dx * dx + dy * dy), tx, ty, nx, ny, bow;
    int   passes, p, k, nsub;

    if (len < 0.5f) {
        return;
    }
    tx   = dx / len;
    ty   = dy / len;
    nx   = -ty;
    ny   = tx;
    bow  = Engrave_Sym(0.07f) * len; // not ruled: it bows a little
    nsub = 2 + (int)(len / (unit * 0.9f));
    if (nsub > 10) nsub = 10;
    passes = 2 + (int)(Engrave_Rand() * 2.99f); // 2-4 passes of the point
    for (p = 0; p < passes; p++) {
        // each pass starts and ends a little off the others, and wanders on its own
        float        o0 = Engrave_Sym(0.11f) * unit, o1 = Engrave_Sym(0.15f) * unit, e0 = Engrave_Sym(0.18f) * unit,
              e1 = Engrave_Sym(0.22f) * unit;
        float        w = unit * (0.10f + Engrave_Rand() * 0.07f), pr = p == 0 ? 0.95f + Engrave_Rand() * 0.05f : 0.45f + Engrave_Rand() * 0.5f;
        float        skip = Engrave_Rand() < 0.35f ? 0.12f + Engrave_Rand() * 0.18f : 0.0f;
        engravePt_t  q[12];
        unsigned int ps = (unsigned int)(Engrave_Rand() * 65535.0f);
        for (k = 0; k <= nsub; k++) {
            float t = (float)k / nsub, ext = -e0 + (len + e0 + e1) * t, off = o0 + (o1 - o0) * t + bow * 4.0f * t * (1 - t);
            off += Engrave_Noise1(t * 3.0f, ps) * unit * 0.05f;
            q[k].x = ax + tx * ext + nx * off;
            q[k].y = ay + ty * ext + ny * off;
        }
        for (k = 0; k < nsub; k++) {
            Engrave_Pass(buf, W, H, q[k].x, q[k].y, q[k + 1].x, q[k + 1].y, w, pr, ps * 31u + 1u + k * 101u, skip);
        }
    }
    // now and then the point slips off the end
    if (Engrave_Rand() < 0.12f) {
        float a = (float)atan2(ty, tx) + Engrave_Sym(0.6f), l = unit * (0.4f + Engrave_Rand() * 0.9f);
        Engrave_Pass(buf, W, H, bx, by, bx + (float)cos(a) * l, by + (float)sin(a) * l, unit * 0.045f, 0.35f + Engrave_Rand() * 0.3f,
                     (unsigned int)(Engrave_Rand() * 65535.0f), 0.0f);
    }
    // torn fibres: short hairlines off the edge, mostly along the stroke
    {
        int nf = (int)(len / (unit * 0.8f) * Engrave_Rand());
        for (k = 0; k < nf; k++) {
            float t = Engrave_Rand(), side = Engrave_Rand() < 0.5f ? -1.0f : 1.0f, cx = ax + dx * t + nx * side * unit * 0.12f,
                  cy = ay + dy * t + ny * side * unit * 0.12f, a = (float)atan2(ty, tx) + side * (0.25f + Engrave_Rand() * 0.4f),
                  l = unit * (0.15f + Engrave_Rand() * 0.25f);
            Engrave_Pass(buf, W, H, cx, cy, cx + (float)cos(a) * l, cy + (float)sin(a) * l, unit * 0.03f, 0.3f + Engrave_Rand() * 0.3f,
                         (unsigned int)(Engrave_Rand() * 65535.0f), 0.0f);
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

// the hand's layout of one line: every letter its own size; the spacing loose and uneven; the last few cramped as the
// room ran out. Returns the line's total advance in glyph units (filled in adv/hf/wf).
static float Engrave_Measure(const char *text, int n, float *adv, float *hf, float *wf)
{
    float total = 0;
    int   i;

    for (i = 0; i < n; i++) {
        engraveStroke_t st[8];
        float           mn, mx, cramp = (n > 6 && i >= n - 3) ? 0.82f : 1.0f;
        hf[i] = (1.0f + Engrave_Sym(0.12f)) * (cramp < 1 ? 0.93f : 1.0f);
        wf[i] = (1.0f + Engrave_Sym(0.16f)) * cramp;
        if (text[i] == ' ') {
            adv[i] = (3.0f + Engrave_Rand() * 1.2f) * cramp;
        } else {
            Engrave_ParseGlyph(text[i], st, 8, &mn, &mx);
            adv[i] = (mx - mn) * wf[i] + (1.0f + Engrave_Rand() * 0.9f) * cramp;
        }
        total += adv[i];
    }
    return total;
}

// cut one line of n characters, centred on the band's middle (cy), at unit px per glyph unit
static void Engrave_Line(engraveCell_t *buf, int W, int H, const char *text, int n, const float *adv, const float *hf, const float *wf,
                         float total, float unit, float cy)
{
    float x = (W - total * unit) * 0.5f, base = cy + 3.0f * unit, tilt = Engrave_Sym(0.035f);
    float wanderA = (0.25f + Engrave_Rand() * 0.25f) * unit, wanderF = 0.5f + Engrave_Rand() * 0.6f, wanderP = Engrave_Rand() * 6.28f;
    int   i;

    for (i = 0; i < n; i++) {
        engraveStroke_t st[8];
        float mn, mx, rot = tilt + Engrave_Sym(0.06f) + (Engrave_Rand() < 0.2f ? Engrave_Sym(0.08f) : 0.0f), cs, sn, bl;
        int   ns, s, p;

        if (text[i] == ' ') {
            x += adv[i] * unit;
            continue;
        }
        cs = (float)cos(rot);
        sn = (float)sin(rot);
        bl = base - (x - W * 0.5f) * (float)tan(tilt) + (float)sin(wanderP + x / unit * wanderF * 0.25f) * wanderA + Engrave_Sym(0.15f) * unit;
        ns = Engrave_ParseGlyph(text[i], st, 8, &mn, &mx);
        for (s = 0; s < ns; s++) {
            float gx[ENGRAVE_MAXPTS], gy[ENGRAVE_MAXPTS], bar = 0;
            // a crossbar (a short level stroke in the middle of the letter) sits wherever the hand put it
            if (st[s].n == 2 && (float)fabs(st[s].y[0] - st[s].y[1]) < 0.3f && st[s].y[0] > 1.2f && st[s].y[0] < 4.8f) {
                bar = Engrave_Sym(0.45f);
            }
            for (p = 0; p < st[s].n; p++) {
                float lx = (st[s].x[p] - mn - (mx - mn) * 0.5f) * wf[i] + Engrave_Sym(0.2f), ly = (st[s].y[p] + bar - 3.0f) * hf[i] + Engrave_Sym(0.2f);
                float rx = lx * cs - ly * sn, ry = lx * sn + ly * cs;
                gx[p]    = x + ((mx - mn) * 0.5f * wf[i] + rx) * unit;
                gy[p]    = bl - (ry + 3.0f * hf[i]) * unit;
            }
            // corners overshoot or fall short: each stroke end is pushed out or pulled in
            if (st[s].n >= 2) {
                int L = st[s].n - 1, e;
                for (e = 0; e < 2; e++) {
                    int   a0 = e ? L : 0, a1 = e ? L - 1 : 1;
                    float ex = gx[a0] - gx[a1], ey = gy[a0] - gy[a1], el = (float)sqrt(ex * ex + ey * ey) + 1e-3f,
                          o = (Engrave_Rand() * 0.55f - 0.2f) * unit;
                    gx[a0] += ex / el * o;
                    gy[a0] += ey / el * o;
                }
            }
            for (p = 0; p + 1 < st[s].n; p++) {
                if (Engrave_Rand() < 0.1f) {
                    // the stroke was restarted: two cuts that do not quite line up
                    float t = 0.35f + Engrave_Rand() * 0.3f, mx2 = gx[p] + (gx[p + 1] - gx[p]) * t, my2 = gy[p] + (gy[p + 1] - gy[p]) * t;
                    Engrave_Stroke(buf, W, H, gx[p], gy[p], mx2 + Engrave_Sym(0.12f) * unit, my2 + Engrave_Sym(0.12f) * unit, unit);
                    Engrave_Stroke(buf, W, H, mx2 + Engrave_Sym(0.15f) * unit, my2 + Engrave_Sym(0.15f) * unit, gx[p + 1], gy[p + 1], unit);
                } else {
                    Engrave_Stroke(buf, W, H, gx[p], gy[p], gx[p + 1], gy[p + 1], unit);
                }
            }
        }
        x += adv[i] * unit;
    }
}

// fills rgba (OW x OH) with the text cut in `lines` lines (1, or 2 split at the space nearest the middle); empty = neutral
static void Engrave_Carve(const char *text, byte *rgba, int OW, int OH, int lines)
{
    const int      W = OW * ENGRAVE_SS, H = OH * ENGRAVE_SS;
    engraveCell_t *buf = (engraveCell_t *)Z_Malloc(sizeof(engraveCell_t) * W * H);
    float          adv[2][ENGRAVE_MAXLEN + 1], hf[2][ENGRAVE_MAXLEN + 1], wf[2][ENGRAVE_MAXLEN + 1], total[2] = {0, 0}, unit = 1e9f;
    int            i, n = (int)strlen(text), px, py, start[2] = {0, 0}, len[2] = {0, 0}, nl = 1;

    memset(buf, 0, sizeof(engraveCell_t) * W * H);
    s_rng = Engrave_Hash(text) | 1u;
    len[0] = n;
    if (lines >= 2 && n >= 6) {
        // split at the space nearest the middle (a word never breaks); one long word splits in the middle
        int best = -1;
        for (i = 1; i < n - 1; i++) {
            if (text[i] == ' ' && (best < 0 || abs(i - n / 2) < abs(best - n / 2))) {
                best = i;
            }
        }
        if (best < 0) {
            len[0]   = n / 2;
            start[1] = n / 2;
        } else {
            len[0]   = best;
            start[1] = best + 1;
        }
        len[1] = n - start[1];
        nl     = 2;
    }
    for (i = 0; i < nl; i++) {
        float bandH = (float)H / nl, u;
        total[i]    = Engrave_Measure(text + start[i], len[i], adv[i], hf[i], wf[i]);
        u           = (bandH - (nl == 1 ? 14 : 6) * ENGRAVE_SS) / (6.0f + (nl == 1 ? 2.4f : 1.4f)); // cap height + room for the wander
        if (total[i] > 0 && total[i] * u > W - 48 * ENGRAVE_SS) {
            u = (float)(W - 48 * ENGRAVE_SS) / total[i]; // a clear margin at both ends: the quad's edge never cuts a letter
        }
        if (len[i] > 0 && u < unit) {
            unit = u; // both lines at the same letter size
        }
    }
    for (i = 0; i < nl && n > 0; i++) {
        Engrave_Line(buf, W, H, text + start[i], len[i], adv[i], hf[i], wf[i], total[i], unit, (float)H / nl * (i + 0.5f));
    }

    // RGB: 2x-modulate (128 = untouched). The scratch lifts the stain off: pale, fibrous raw wood (on steel, bright metal
    // through the bluing - the alpha, used only by the steel shader). A thin grimy edge sits along the torn fibres.
    for (py = 0; py < OH; py++) {
        for (px = 0; px < OW; px++) {
            float m = 0, a = 0;
            int   sx, sy;
            for (sy = 0; sy < ENGRAVE_SS; sy++) {
                for (sx = 0; sx < ENGRAVE_SS; sx++) {
                    int                  X = px * ENGRAVE_SS + sx, Y = py * ENGRAVE_SS + sy;
                    const engraveCell_t *c   = &buf[Y * W + X];
                    float                fib = 0.88f + 0.12f * Engrave_Noise1(X * 0.9f + Engrave_Noise1(Y * 0.07f, 5) * 6.0f, 9); // grain
                    float                mod = 0.5f * (1.0f + 1.0f * c->scr * fib) * (1.0f - 0.38f * c->dark * (1.0f - c->scr));
                    m += mod;
                    a += c->scr;
                }
            }
            m /= ENGRAVE_SS * ENGRAVE_SS;
            a /= ENGRAVE_SS * ENGRAVE_SS;
            {
                int   v = (int)(m * 255.0f + 0.5f), al = (int)(a * 255.0f + 0.5f);
                byte *o = &rgba[(py * OW + px) * 4];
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
// two images: one line (8:1, the long anchors) and two lines (4:1, short surfaces); the anchor table says which a gun uses
static void CL_Engrave_Upload(const char *text)
{
    byte *rgba;
    int   t0 = Sys_Milliseconds();

    if (!re.SetDynamicImage) {
        return;
    }
    rgba = (byte *)Z_Malloc(ENGRAVE_W * ENGRAVE_H * 4);
    Engrave_Carve(text, rgba, ENGRAVE_W, ENGRAVE_H, 1);
    re.SetDynamicImage(ENGRAVE_IMAGE, ENGRAVE_W, ENGRAVE_H, rgba);
    Engrave_Carve(text, rgba, ENGRAVE_W / 2, ENGRAVE_H, 2);
    re.SetDynamicImage(ENGRAVE_IMAGE2, ENGRAVE_W / 2, ENGRAVE_H, rgba);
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
