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
#include "../qcommon/tiki.h" // TIKI_Name (Customize bench)

#define ENGRAVE_IMAGE   "textures/hzm/engrave_dyn.tga"   // one line, 1024 x 128
#define ENGRAVE_IMAGE2  "textures/hzm/engrave_dyn2.tga"  // two lines, 512 x 128
#define ENGRAVE_IMAGE3  "textures/hzm/engrave_dyn3.tga"  // two lines, 512 x 256 (short words on a 2:1 quad)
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
    Engrave_Carve(text, rgba, ENGRAVE_W / 2, ENGRAVE_H * 2, 2); // same pixel count as the 1024 x 128 buffer
    re.SetDynamicImage(ENGRAVE_IMAGE3, ENGRAVE_W / 2, ENGRAVE_H * 2, rgba);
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

// the letters of the words as they will be cut (spaces not counted): picks the short-words spot
static int CL_Engrave_Letters(void)
{
    const char *p = CL_Engrave_Text();
    int         n = 0;
    for (; *p; p++) {
        if (*p != ' ') {
            n++;
        }
    }
    return n;
}

// ================================================================================================= Customize bench
// [Customize bench 2026-11-09] The same placement table the cgame uses (qcommon/hzm_engrave_table.h), here for the UI:
//   - every model widget that shows a gun with an anchor draws the engraving / emblems on it (Armory cards and hero,
//     the bench's own preview), through CL_Engrave_AddToEntity from CL_Draw3DModel;
//   - the "hzmcust" command the bench menu (ui/coop_custom.urc) drives: it edits the gun the Armory is inspecting
//     (coop_loPrev), keeps the unsaved choices in cl_custEdit (the cgame shows them live on that gun when it is held),
//     and SAVE writes them to the archived cvar cl_cust_<gun>.
#include "../qcommon/hzm_engrave_table.h"

static hzeTables_t *s_bt;            // loaded on first use and after every renderer start
static qhandle_t    s_bQuad[4], s_bShText[8], s_bQa[HZE_NUM_ASPECTS], s_bShDecal[HZE_MAX_DECALS];
static int          s_bReg;          // models / shaders registered for this renderer
static hzeCust_t    s_edit;
static char         s_editKey[48], s_editTiki[MAX_QPATH];
static int          s_editItem;      // 0 = the engraving, 1.. = emblem slots
static int          s_editDirty;

static void CL_Bench_ReadInto(const char *path, void (*parse)(hzeTables_t *, const char *))
{
    void *buf = NULL;
    long  len = FS_ReadFileEx(path, &buf, qtrue);
    if (len > 0 && buf) {
        parse(s_bt, (const char *)buf);
        FS_FreeFile(buf);
    }
}

static void CL_Bench_Load(void)
{
    int i;
    if (!s_bt) {
        s_bt = (hzeTables_t *)Z_Malloc(sizeof(hzeTables_t));
    }
    memset(s_bt, 0, sizeof(hzeTables_t));
    CL_Bench_ReadInto("scripts/hzm_engrave_anchors.txt", HZE_ParseAnchors);
    CL_Bench_ReadInto("scripts/hzm_decals.txt", HZE_ParseDecals);
    CL_Bench_ReadInto("scripts/hzm_finish_decals.txt", HZE_ParseFinishDecals);
    for (i = 0; i < s_bt->numDecals; i++) {
        s_bt->decals[i].missing = s_bt->decals[i].need[0] && FS_ReadFileEx(s_bt->decals[i].need, NULL, qtrue) <= 0;
    }
    s_bReg = 0;
}

static void CL_Bench_Register(void)
{
    int i;
    if (s_bReg || !cls.rendererRegistered) {
        return;
    }
    s_bQuad[0]   = re.RegisterModel("models/hzm/engrave_quad.tik");
    s_bQuad[1]   = re.RegisterModel("models/hzm/engrave_quad2.tik");
    s_bShText[0] = re.RegisterShader("textures/hzm/engrave_wood");
    s_bShText[1] = re.RegisterShader("textures/hzm/engrave_metal");
    s_bShText[2] = re.RegisterShader("textures/hzm/engrave_wood2");
    s_bShText[3] = re.RegisterShader("textures/hzm/engrave_metal2");
    s_bQuad[3]   = re.RegisterModel("models/hzm/engrave_quad3.tik");
    s_bShText[6] = re.RegisterShader("textures/hzm/engrave_wood3");
    s_bShText[7] = re.RegisterShader("textures/hzm/engrave_metal3");
    for (i = 0; i < HZE_NUM_ASPECTS; i++) {
        s_bQa[i] = re.RegisterModel(va("models/hzm/engrave_qa%03d.tik", (int)(HZE_ASPECTS[i] * 100.0f + 0.5f)));
    }
    memset(s_bShDecal, 0, sizeof(s_bShDecal));
    s_bReg = 1;
}

static const char *CL_Bench_CustFor(const char *key)
{
    cvar_t *ek = Cvar_FindVar("cl_custEditKey");
    if (ek && ek->string[0] && !Q_stricmp(ek->string, key)) {
        return Cvar_VariableString("cl_custEdit");
    }
    return Cvar_VariableString(va("cl_cust_%s", key));
}

// a model widget drew this entity: add the engraving / emblems when it is a gun with an anchor
void CL_Engrave_AddToEntity(const refEntity_t *ent)
{
    hzeQuad_t   quads[HZE_MAX_QUADS];
    const char *name, *key;
    int         nq, k, i;

    if (!ent || !ent->tiki || !Cvar_VariableIntegerValue("cl_engrave")) {
        return;
    }
    if (!s_bt) {
        CL_Bench_Load();
    }
    CL_Bench_Register();
    name = TIKI_Name((dtiki_t *)ent->tiki);
    key  = HZE_KeyForTiki(s_bt, name);
    if (!key[0]) {
        return;
    }
    nq = HZE_Build(s_bt, name, CL_Bench_CustFor(key), CL_Engrave_Letters(), quads, HZE_MAX_QUADS);
    for (k = 0; k < nq; k++) {
        const hzeQuad_t *hq = &quads[k];
        refEntity_t      q;
        vec3_t           o, u, v, n, sn;
        int              best = 0;

        VectorCopy(ent->origin, o);
        VectorClear(u);
        VectorClear(v);
        VectorClear(sn);
        for (i = 0; i < 3; i++) {
            VectorMA(o, hq->o[i] * ent->scale, ent->axis[i], o);
            VectorMA(u, hq->u[i], ent->axis[i], u);
            VectorMA(v, hq->v[i], ent->axis[i], v);
            VectorMA(sn, hq->n[i], ent->axis[i], sn);
        }
        VectorNormalize(u);
        VectorNormalize(v);
        VectorNormalize(sn);
        CrossProduct(u, v, n);
        VectorNormalize(n);
        CrossProduct(n, u, v);
        VectorNormalize(v);
        VectorMA(o, 0.03f * (1.0f + 0.5f * k) * ent->scale, sn, o);

        memset(&q, 0, sizeof(q));
        q.reType = RT_MODEL;
        if (hq->kind != 2) {
            q.hModel       = s_bQuad[hq->kind];
            q.customShader = s_bShText[hq->kind * 2 + (hq->metal ? 1 : 0)];
        } else {
            for (i = 1; i < HZE_NUM_ASPECTS; i++) {
                if (fabs(HZE_ASPECTS[i] - hq->aspect) < fabs(HZE_ASPECTS[best] - hq->aspect)) {
                    best = i;
                }
            }
            q.hModel = s_bQa[best];
            if (!s_bShDecal[hq->decal]) {
                s_bShDecal[hq->decal] = re.RegisterShader(va("textures/hzm/decal/%s", s_bt->decals[hq->decal].name));
            }
            q.customShader = s_bShDecal[hq->decal];
        }
        q.tiki = re.R_Model_GetHandle(q.hModel);
        if (!q.tiki) {
            continue;
        }
        VectorCopy(u, q.axis[0]);
        VectorNegate(n, q.axis[1]);
        VectorCopy(v, q.axis[2]);
        VectorCopy(o, q.origin);
        VectorCopy(o, q.oldorigin);
        q.scale         = hq->width * ent->scale;
        q.renderfx      = ent->renderfx | RF_NOSHADOW;
        VectorCopy(ent->lightingOrigin, q.lightingOrigin);
        q.shaderRGBA[0] = q.shaderRGBA[1] = q.shaderRGBA[2] = q.shaderRGBA[3] = 255;
        q.frameInfo[0].index  = 0;
        q.frameInfo[0].weight = 1.0f;
        q.actionWeight        = 1.0f;
        q.entityNumber        = ENTITYNUM_NONE;
        re.AddRefEntityToScene(&q, ENTITYNUM_NONE);
    }
}

// [bench framing + ZOOM] while the bench edits this gun, its preview is framed here, not by the Armory hero transform (that
// one is tuned for the hero box and one side of the gun only: turned over or on another screen shape it ran out of the box).
// The transform keeps only the ORIENTATION; the model is moved so that what should be seen - the whole gun, or with
// cl_custZoom 1 the words / the selected emblem - is centred in the box and fills it, at any box shape.
// [benchfix2] the Armory's big preview (the hero) is framed on the gun's right side, but the hip-view spots - and so the
// engraving and most emblems - are on its left: once the inspected gun (coop_loPrev) carries a design, the hero shows it
// turned half a turn about the screen's vertical axis through the gun's own centre, so the framing does not move. Only a
// big widget (the hero, the weapon viewer is an orbit and is left alone); the small cards keep their pose.
static void CL_Engrave_ShowDesignSide(refEntity_t *ent, const refdef_t *rd)
{
    const char *name, *key;
    vec3_t      mins, maxs, c, fwd, rgt, d;
    int         i;

    if (rd->width < cls.glconfig.vidWidth * 0.3f || !Cvar_VariableIntegerValue("cl_engrave")) {
        return;
    }
    name = TIKI_Name((dtiki_t *)ent->tiki);
    if (Q_stricmp(name, Cvar_VariableString("coop_loPrev"))) {
        return;
    }
    key = HZE_KeyForTiki(s_bt, name);
    if (!key[0] || (!CL_Engrave_Letters() && !Cvar_VariableString(va("cl_cust_%s", key))[0])) {
        return;
    }
    {
        // only when the design really sits on the far side (the engraving's spot faces away from the camera)
        hzeQuad_t q[HZE_MAX_QUADS];
        vec3_t    n = {0, 0, 0};
        int       nq = HZE_Build(s_bt, name, Cvar_VariableString(va("cl_cust_%s", key)), CL_Engrave_Letters(), q, HZE_MAX_QUADS);
        if (nq <= 0) {
            return;
        }
        for (i = 0; i < 3; i++) {
            VectorMA(n, q[0].n[i], ent->axis[i], n);
        }
        if (DotProduct(n, rd->viewaxis[0]) <= 0.0f) {
            return; // already facing the camera
        }
    }
    if (!HZE_Bounds(s_bt, key, mins, maxs)) {
        re.ModelBounds(ent->hModel, mins, maxs);
    }
    VectorCopy(ent->origin, c);
    for (i = 0; i < 3; i++) {
        VectorMA(c, 0.5f * (mins[i] + maxs[i]) * ent->scale, ent->axis[i], c);
    }
    VectorCopy(rd->viewaxis[0], fwd);
    VectorNegate(rd->viewaxis[1], rgt);
    for (i = 0; i < 3; i++) {
        float a = DotProduct(ent->axis[i], rgt), b = DotProduct(ent->axis[i], fwd);
        VectorMA(ent->axis[i], -2.0f * a, rgt, ent->axis[i]);
        VectorMA(ent->axis[i], -2.0f * b, fwd, ent->axis[i]);
    }
    // keep the centre where it was: origin = c - (centre offset in the new axes)
    VectorCopy(c, d);
    for (i = 0; i < 3; i++) {
        VectorMA(d, -0.5f * (mins[i] + maxs[i]) * ent->scale, ent->axis[i], d);
    }
    VectorCopy(d, ent->origin);
    VectorCopy(d, ent->oldorigin);
}

void CL_Engrave_ZoomEntity(refEntity_t *ent, const refdef_t *rd)
{
    hzeQuad_t   quads[HZE_MAX_QUADS], *q = NULL;
    const char *name, *key;
    int         nq, k, i;
    vec3_t      pts[8], mins, maxs, fwd, rgt, up, shift, c;
    float       tx, ty, need, depth, x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f, z0 = 1e9f, z1 = -1e9f;
    int         npts = 0;

    if (ent && ent->tiki && s_bt && !s_editKey[0]) {
        CL_Engrave_ShowDesignSide(ent, rd); // [benchfix2] the Armory hero shows the side the design is on
        return;
    }
    if (!ent || !ent->tiki || !s_bt || !s_editKey[0] || !Cvar_VariableString("cl_custEditKey")[0]) {
        return;
    }
    name = TIKI_Name((dtiki_t *)ent->tiki);
    key  = HZE_KeyForTiki(s_bt, name);
    if (Q_stricmp(key, s_editKey) || Q_stricmp(name, s_editTiki)) {
        return;
    }
    VectorCopy(rd->viewaxis[0], fwd);
    VectorNegate(rd->viewaxis[1], rgt);
    VectorCopy(rd->viewaxis[2], up);
    {
        // [benchfix] pitch from the drag's vertical axis (cl_custTilt, the widget's modeltiltcvar): +-60 degrees about the
        // screen's horizontal axis, so the gun shows its top or its belly but never turns over; ZOOM keeps its own face-on pose
        float tilt = hze_clamp((float)atof(Cvar_VariableString("cl_custTilt")), -60.0f, 60.0f);
        if (tilt != 0.0f && !Cvar_VariableIntegerValue("cl_custZoom")) {
            float c = cosf(DEG2RAD(tilt)), sn = sinf(DEG2RAD(tilt));
            for (i = 0; i < 3; i++) {
                float a = DotProduct(ent->axis[i], fwd), b = DotProduct(ent->axis[i], up);
                VectorMA(ent->axis[i], (c * a - sn * b) - a, fwd, ent->axis[i]);
                VectorMA(ent->axis[i], (sn * a + c * b) - b, up, ent->axis[i]);
            }
        }
    }
    if (Cvar_VariableIntegerValue("cl_custZoom")) {
        nq = HZE_Build(s_bt, name, Cvar_VariableString("cl_custEdit"), CL_Engrave_Letters() ? CL_Engrave_Letters() : 1, quads, HZE_MAX_QUADS);
        for (k = 0; k < nq && !q; k++) {
            if (s_editItem == 0 ? quads[k].kind != 2 : (quads[k].kind == 2 && quads[k].decal == s_edit.emb[s_editItem - 1].decal)) {
                q = &quads[k];
            }
        }
        if (!q && nq > 0) {
            q = &quads[0];
        }
    }
    if (q) {
        // zoomed in: turn the gun so the piece faces the camera squarely, its text level (the turn maps the surface's
        // along / up / out directions onto the view's right / up / back); the framing below re-centres it
        vec3_t su = {0, 0, 0}, sv = {0, 0, 0}, sn = {0, 0, 0}, ax[3];
        for (i = 0; i < 3; i++) {
            VectorMA(sn, q->n[i], ent->axis[i], sn);
            VectorMA(sv, q->v[i], ent->axis[i], sv);
        }
        VectorNormalize(sn);
        CrossProduct(sv, sn, su); // the unmirrored along direction (u x v = n), so the turn is a rotation, never a reflection
        VectorNormalize(su);
        CrossProduct(sn, su, sv);
        for (i = 0; i < 3; i++) {
            float a = DotProduct(ent->axis[i], su), b = DotProduct(ent->axis[i], sv), c2 = DotProduct(ent->axis[i], sn);
            VectorScale(rgt, a, ax[i]);
            VectorMA(ax[i], b, up, ax[i]);
            VectorMA(ax[i], -c2, fwd, ax[i]);
        }
        for (i = 0; i < 3; i++) {
            VectorCopy(ax[i], ent->axis[i]);
        }
        const hzeSpot_t *fs = hze_spot(s_bt, key, q->spot);
        if (Cvar_VariableIntegerValue("cl_custZoom") == 1 && fs && fs->fnu > 0) {
            // [benchfix] ZOOM 1: the whole face the piece can move on, so its place along the gun shows
            float a0 = fs->fu0, a1 = fs->fu0 + fs->fnu * fs->fcu, b0 = fs->fv0, b1 = fs->fv0 + fs->fnv * fs->fcv;
            for (k = 0; k < 4; k++) {
                float du = (k & 1) ? a1 : a0, dv = (k & 2) ? b1 : b0;
                VectorCopy(ent->origin, pts[npts]);
                for (i = 0; i < 3; i++) {
                    VectorMA(pts[npts], (fs->o[i] + fs->u[i] * du + fs->v[i] * dv) * ent->scale, ent->axis[i], pts[npts]);
                }
                npts++;
            }
        } else {
            // the piece and ~60 % of its width of gun around it (at least 5 units across)
            float hw = q->width * 0.8f, hh = q->width / q->aspect * 0.8f;
            if (hw < 2.5f) hw = 2.5f;
            if (hh < 1.0f) hh = 1.0f;
            for (k = 0; k < 4; k++) {
                VectorCopy(ent->origin, pts[npts]);
                for (i = 0; i < 3; i++) {
                    float off = q->o[i] + q->u[i] * ((k & 1) ? hw : -hw) + q->v[i] * ((k & 2) ? hh : -hh);
                    VectorMA(pts[npts], off * ent->scale, ent->axis[i], pts[npts]);
                }
                npts++;
            }
        }
    } else {
        if (!HZE_Bounds(s_bt, key, mins, maxs)) {
            re.ModelBounds(ent->hModel, mins, maxs); // no measured mesh bounds: the model's own (looser)
        }
        for (k = 0; k < 8; k++) {
            vec3_t m;
            m[0] = (k & 1) ? maxs[0] : mins[0];
            m[1] = (k & 2) ? maxs[1] : mins[1];
            m[2] = (k & 4) ? maxs[2] : mins[2];
            VectorCopy(ent->origin, pts[npts]);
            for (i = 0; i < 3; i++) {
                VectorMA(pts[npts], m[i] * ent->scale, ent->axis[i], pts[npts]);
            }
            npts++;
        }
    }
    for (k = 0; k < npts; k++) {
        vec3_t d;
        float  x, y, z;
        VectorSubtract(pts[k], rd->vieworg, d);
        x = DotProduct(d, rgt), y = DotProduct(d, up), z = DotProduct(d, fwd);
        if (x < x0) x0 = x;
        if (x > x1) x1 = x;
        if (y < y0) y0 = y;
        if (y > y1) y1 = y;
        if (z < z0) z0 = z;
        if (z > z1) z1 = z;
    }
    tx   = (float)tan(DEG2RAD(rd->fov_x * 0.5f));
    ty   = (float)tan(DEG2RAD(rd->fov_y * 0.5f));
    need = (x1 - x0) * 0.5f / tx;
    if ((y1 - y0) * 0.5f / ty > need) {
        need = (y1 - y0) * 0.5f / ty;
    }
    depth = need * (q ? 1.0f : 1.2f) + (z1 - z0) * 0.5f; // the near face of the box sits where the fit was measured
    // move the box centre onto the view axis at that depth
    VectorMA(rd->vieworg, 0.5f * (x0 + x1), rgt, c);
    VectorMA(c, 0.5f * (y0 + y1), up, c);
    VectorMA(c, 0.5f * (z0 + z1), fwd, c);
    VectorMA(rd->vieworg, depth, fwd, shift);
    VectorMA(shift, q ? 0.0f : 0.07f * depth * ty, up, shift); // a little high: the ZOOM / TURN OVER strip covers the box's foot
    VectorSubtract(shift, c, shift);
    VectorAdd(ent->origin, shift, ent->origin);
    VectorAdd(ent->oldorigin, shift, ent->oldorigin);
}

// ------------------------------------------------------------------------------------------------- the bench's state -> cvars
static const char *CL_Bench_SpotLabel(const char *s)
{
    static const char *const names[][2] = {
        {"stock_l",    "STOCK, LEFT SIDE"   },
        {"stock_r",    "STOCK, RIGHT SIDE"  },
        {"receiver_l", "RECEIVER, LEFT SIDE"},
        {"receiver_r", "RECEIVER, RIGHT SIDE"},
        {"grip",       "GRIP"               },
        {"butt",       "BUTT"               },
        {"top",        "TOP"                },
        {"engrave",    "BEST IN VIEW"       },
    };
    int i;
    if (!s || !s[0]) {
        return "BEST IN VIEW";
    }
    for (i = 0; i < (int)ARRAY_LEN(names); i++) {
        if (!Q_stricmp(s, names[i][0])) {
            return names[i][1];
        }
    }
    return s;
}

static hzeItem_t *CL_Bench_Item(void)
{
    return s_editItem == 0 ? &s_edit.text : &s_edit.emb[s_editItem - 1];
}

static void CL_Bench_Publish(void)
{
    char             buf[256];
    const hzeItem_t *it = CL_Bench_Item();
    int              e;

    HZE_WriteCust(s_bt, &s_edit, buf, sizeof(buf));
    Cvar_Set("cl_custEdit", buf);
    Cvar_Set("cl_custEditKey", s_editKey);
    Cvar_Set("cl_custNoGun", s_editKey[0] ? "0" : "1");
    Cvar_Set("cl_custHasGun", s_editKey[0] ? "1" : "0");
    Cvar_Set("cl_custModel", s_editTiki);
    Cvar_Set("cl_custItemTxt", s_editItem == 0 ? "ENGRAVING" : va("EMBLEM %d", s_editItem));
    for (e = 0; e < 3; e++) {
        Cvar_Set(va("cl_custItem%d", e), s_editItem == e ? "1" : "0");
    }
    if (s_editItem == 0) {
        Cvar_Set("cl_custEmbTxt", s_edit.notext ? "ENGRAVING HIDDEN ON THIS GUN" : "YOUR WORDS, KNIFE-CUT");
    } else if (it->decal < 0 || it->decal >= s_bt->numDecals) {
        Cvar_Set("cl_custEmbTxt", "NONE");
    } else {
        Cvar_Set("cl_custEmbTxt", s_bt->decals[it->decal].label);
    }
    Cvar_Set("cl_custEmbLbl", (s_editItem > 0 && it->decal >= 0 && it->decal < s_bt->numDecals) ? s_bt->decals[it->decal].name : "");
    Cvar_Set("cl_custSpotTxt", CL_Bench_SpotLabel(it->spot));
    Cvar_Set("cl_custNudgeTxt", va("MOVE %+.1f / %+.1f    TILT %+.0f    SIZE %d%%%s", it->du, it->dv, it->rot, (int)(it->scale * 100.0f + 0.5f),
                                   it->mirror ? "    MIRRORED" : ""));
    Cvar_Set("cl_custFinTxt", s_edit.nofinish ? "FINISH EMBLEM: OFF" : "FINISH EMBLEM: ON");
    Cvar_Set("cl_custState", s_editDirty ? "UNSAVED CHANGES" : "SAVED");
    Cvar_Set("cl_custDirty", s_editDirty ? "1" : "0");
    Cvar_Set("cl_custSaved", s_editDirty ? "0" : "1");
}

static void CL_Bench_Load_Gun(void)
{
    const char *tiki = Cvar_VariableString("coop_loPrev");
    const char *key;
    int         i;

    if (!s_bt) {
        CL_Bench_Load();
    }
    key = HZE_KeyForTiki(s_bt, tiki);
    Q_strncpyz(s_editKey, key, sizeof(s_editKey));
    Q_strncpyz(s_editTiki, tiki, sizeof(s_editTiki));
    HZE_ParseCust(s_bt, key[0] ? Cvar_VariableString(va("cl_cust_%s", key)) : "", &s_edit);
    for (i = s_edit.numEmb; i < HZE_MAX_PLAYER; i++) {
        HZE_ItemDefaults(&s_edit.emb[i], -1);
    }
    s_edit.numEmb = HZE_MAX_PLAYER;
    s_editItem    = 0;
    s_editDirty   = 0;
}

static void CL_Bench_CycleSpot(hzeItem_t *it, int dir)
{
    const char *list[16];
    int         n = 0, i, cur = -1;
    // "engrave" (best in view) first, then the named spots this gun has
    list[n++] = "engrave";
    for (i = 0; i < s_bt->numSpots && n < 16; i++) {
        if (!Q_stricmp(s_bt->spots[i].key, s_editKey) && Q_strncmp(s_bt->spots[i].name, "engrave", 7)) {
            list[n++] = s_bt->spots[i].name;
        }
    }
    for (i = 0; i < n; i++) {
        if (!Q_stricmp(list[i], it->spot[0] ? it->spot : "engrave")) {
            cur = i;
        }
    }
    cur = ((cur < 0 ? 0 : cur) + dir + n) % n;
    Q_strncpyz(it->spot, list[cur], sizeof(it->spot));
    it->du = it->dv = 0;
}

static void CL_Bench_CycleDecal(hzeItem_t *it, int dir)
{
    int n = s_bt->numDecals, k = it->decal, tries;
    if (n <= 0) {
        return;
    }
    for (tries = 0; tries <= n + 1; tries++) {
        k += dir;
        if (k >= n) {
            k = -1;
        } else if (k < -1) {
            k = n - 1;
        }
        if (k < 0 || !s_bt->decals[k].missing) {
            break;
        }
    }
    it->decal = k;
    if (k >= 0 && !it->spot[0]) {
        // a new emblem goes on the first free emblem-sized spot (never on top of the words or the other emblem)
        hzeQuad_t        placed[HZE_MAX_QUADS];
        hzeCust_t        other = s_edit;
        char             buf[256];
        const hzeSpot_t *sp;
        int              np;
        other.emb[s_editItem - 1].decal = -1;
        HZE_WriteCust(s_bt, &other, buf, sizeof(buf));
        np = HZE_Build(s_bt, s_editTiki, buf, CL_Engrave_Letters() ? CL_Engrave_Letters() : 1, placed, HZE_MAX_QUADS);
        sp = HZE_PickSpot(s_bt, s_editKey, NULL, 1, placed, np);
        if (!sp) {
            // every spot is covered: the biggest one that is not under the words (the player can still move it)
            int j, best = -1;
            for (j = 0; j < s_bt->numSpots; j++) {
                const hzeSpot_t *c3 = &s_bt->spots[j];
                if (Q_stricmp(c3->key, s_editKey) || !Q_strncmp(c3->name, "engrave", 7) || (np > 0 && placed[0].kind != 2 && HZE_Taken(c3, placed, 1))) {
                    continue;
                }
                if (best < 0 || c3->sq > s_bt->spots[best].sq) {
                    best = j;
                }
            }
            sp = best >= 0 ? &s_bt->spots[best] : NULL;
        }
        Q_strncpyz(it->spot, sp ? sp->name : "engrave", sizeof(it->spot));
    }
}

// the other side of the gun: the Armory's hero transform turned half a turn about the gun's own centre (yaw + 180, the
// sideways framing offset mirrored) - a plain spin turns it about the model origin and walks it out of the box
static void CL_Bench_Turn(int turned)
{
    float xf[7];
    if (sscanf(Cvar_VariableString("coop_loXfmHero"), "%f %f %f %f %f %f %f", &xf[0], &xf[1], &xf[2], &xf[3], &xf[4], &xf[5], &xf[6]) == 7) {
        if (turned) {
            xf[5] += 180.0f; // the framing is the bench's own (CL_Engrave_ZoomEntity), so only the orientation matters
        }
        Cvar_Set("cl_custXfm", va("%g %g %g %g %g %g %g", xf[0], xf[1], xf[2], xf[3], xf[4], xf[5], xf[6]));
    } else {
        Cvar_Set("cl_custXfm", Cvar_VariableString("coop_loXfmHero"));
    }
    Cvar_Set("cl_custTurned", turned ? "1" : "0");
}

// [benchfix] build this gun's quads with the edit and read back where the edited piece landed (the face clamp in
// HZE_Place), so the stored offset is always a reachable one
static void CL_Bench_SettleItem(hzeItem_t *it)
{
    hzeQuad_t quads[HZE_MAX_QUADS];
    char      buf[256];
    int       nq, k;

    HZE_WriteCust(s_bt, &s_edit, buf, sizeof(buf));
    nq = HZE_Build(s_bt, s_editTiki, buf, CL_Engrave_Letters() ? CL_Engrave_Letters() : 1, quads, HZE_MAX_QUADS);
    for (k = 0; k < nq; k++) {
        const hzeQuad_t *q = &quads[k];
        const hzeSpot_t *sp;
        float            d[3];
        if (s_editItem == 0 ? q->kind == 2 : (q->kind != 2 || q->decal != it->decal)) {
            continue;
        }
        sp = hze_spot(s_bt, s_editKey, q->spot);
        if (!sp) {
            return;
        }
        d[0] = q->o[0] - sp->o[0], d[1] = q->o[1] - sp->o[1], d[2] = q->o[2] - sp->o[2];
        it->du = d[0] * sp->u[0] + d[1] * sp->u[1] + d[2] * sp->u[2];
        it->dv = d[0] * sp->v[0] + d[1] * sp->v[1] + d[2] * sp->v[2];
        return;
    }
}

static void CL_Bench_f(void)
{
    const char *a = Cmd_Argv(1);
    hzeItem_t  *it;
    int         changed = 1;

    if (!s_bt) {
        CL_Bench_Load();
    }
    if (!Q_stricmp(a, "open") || (!s_editKey[0] && Q_stricmp(a, "close") && Q_stricmp(a, "done"))) {
        CL_Bench_Load_Gun();
        if (!Q_stricmp(a, "open")) {
            Cvar_Set("cl_custSpin", "0");
            Cvar_Set("cl_custTilt", "0");
            Cvar_Set("cl_custZoom", "0");
            CL_Bench_Turn(1); // open on the side the first-person engraving spots are on (the hip view sees the gun's left)
            CL_Bench_Publish();
            return;
        }
    }
    it = CL_Bench_Item();
    if (!Q_stricmp(a, "close")) {
        // leaving without SAVE drops the unsaved choices
        s_editKey[0] = 0;
        Cvar_Set("cl_custEditKey", "");
        Cvar_Set("cl_custEdit", "");
        return;
    } else if (!Q_stricmp(a, "save")) {
        char buf[256];
        if (!s_editKey[0]) {
            return;
        }
        HZE_WriteCust(s_bt, &s_edit, buf, sizeof(buf));
        Cvar_Get(va("cl_cust_%s", s_editKey), "", CVAR_ARCHIVE);
        Cvar_Set(va("cl_cust_%s", s_editKey), buf);
        s_editDirty = 0;
        changed     = 0;
        Com_DPrintf("^~^~^ CUSTOM saved cl_cust_%s \"%s\"\n", s_editKey, buf);
    } else if (!Q_stricmp(a, "esc")) {
        // QA: the ESC key's own menu path (UI_MenuEscape), for a cfg-only harness that never presses a real key
        void UI_MenuEscape(const char *name);
        UI_MenuEscape("main");
        return;
    } else if (!Q_stricmp(a, "done")) {
        // [benchfix2] SAVE, BACK and ESC all end here: keep the work (save), drop the edit state, and leave with
        // "popmenu 0" - never "popmenu 1", which restores every cvar the bench's widgets link to (the words field) to its
        // value from when the bench opened: that silently undid the typed words on every exit (bug, v1.10.68-72)
        if (s_editKey[0]) {
            char buf[256];
            HZE_WriteCust(s_bt, &s_edit, buf, sizeof(buf));
            Cvar_Get(va("cl_cust_%s", s_editKey), "", CVAR_ARCHIVE);
            Cvar_Set(va("cl_cust_%s", s_editKey), buf);
            Com_DPrintf("^~^~^ CUSTOM done: saved cl_cust_%s \"%s\"\n", s_editKey, buf);
        }
        Cvar_Get("cl_engraveText", "", CVAR_ARCHIVE); // the words are archived whatever created the cvar first
        s_editKey[0] = 0;
        s_editDirty  = 0;
        Cvar_Set("cl_custEditKey", "");
        Cvar_Set("cl_custEdit", "");
        Cvar_Set("cl_custZoom", "0");
        { void UI_PopMenu(qboolean restore_cvars); UI_PopMenu(qfalse); } // now, not queued: leave WITHOUT restoring linked cvars
        return;
    } else if (!Q_stricmp(a, "reset")) {
        HZE_ParseCust(s_bt, "", &s_edit);
        HZE_ItemDefaults(&s_edit.emb[0], -1);
        HZE_ItemDefaults(&s_edit.emb[1], -1);
        s_edit.numEmb = HZE_MAX_PLAYER;
    } else if (!Q_stricmp(a, "item")) {
        s_editItem = atoi(Cmd_Argv(2));
        if (s_editItem < 0 || s_editItem > HZE_MAX_PLAYER) {
            s_editItem = 0;
        }
        changed = 0;
    } else if (!Q_stricmp(a, "spot")) {
        CL_Bench_CycleSpot(it, atoi(Cmd_Argv(2)) < 0 ? -1 : 1);
    } else if (!Q_stricmp(a, "emblem")) {
        if (s_editItem > 0) {
            CL_Bench_CycleDecal(it, atoi(Cmd_Argv(2)) < 0 ? -1 : 1);
        }
    } else if (!Q_stricmp(a, "move")) {
        it->du += (float)atof(Cmd_Argv(2));
        it->dv += (float)atof(Cmd_Argv(3));
        CL_Bench_SettleItem(it); // [benchfix] store where the quad really lands: a press at the edge never banks movement
    } else if (!Q_stricmp(a, "rot")) {
        it->rot = hze_clamp(it->rot + (float)atof(Cmd_Argv(2)), -30.0f, 30.0f);
    } else if (!Q_stricmp(a, "scale")) {
        it->scale = hze_clamp(it->scale + (float)atof(Cmd_Argv(2)), 0.5f, 1.5f);
    } else if (!Q_stricmp(a, "mirror")) {
        it->mirror = !it->mirror;
    } else if (!Q_stricmp(a, "finish")) {
        s_edit.nofinish = !s_edit.nofinish;
    } else if (!Q_stricmp(a, "text")) {
        s_edit.notext = !s_edit.notext;
    } else if (!Q_stricmp(a, "turn")) {
        CL_Bench_Turn(!Cvar_VariableIntegerValue("cl_custTurned"));
        Cvar_Set("cl_custSpin", "0");
        changed = 0;
    } else if (!Q_stricmp(a, "typetest")) {
        // QA: type into the words field as a keyboard would (cl_ui.cpp); argument 2 = the text, 3 = 1 to clear it first
        void UI_HzmTypeIntoWidget(const char *widget, const char *text);
        if (atoi(Cmd_Argv(3))) {
            Cvar_Set("cl_engraveText", ""); // an empty field (the field shows its linked cvar)
        }
        UI_HzmTypeIntoWidget("words", Cmd_Argv(2));
        return;
    } else if (!Q_stricmp(a, "tilt")) {
        // [benchfix] the preview's pitch (the drag's vertical axis), +-60 so the gun never turns upside down
        Cvar_Set("cl_custTilt", va("%g", hze_clamp((float)atof(Cvar_VariableString("cl_custTilt")) + (float)atof(Cmd_Argv(2)), -60.0f, 60.0f)));
        changed = 0;
    } else if (!Q_stricmp(a, "spin")) {
        Cvar_Set("cl_custSpin", va("%g", (float)atof(Cvar_VariableString("cl_custSpin")) + (float)atof(Cmd_Argv(2))));
        changed = 0;
    } else if (!Q_stricmp(a, "zoom")) {
        // [benchfix] ZOOM cycles: the whole gun -> the face the piece sits on (where it is along it) -> the piece close up
        Cvar_Set("cl_custZoom", va("%d", (Cvar_VariableIntegerValue("cl_custZoom") + 1) % 3));
        changed = 0;
    } else if (!Q_stricmp(a, "center")) {
        it->du = it->dv = it->rot = 0;
        it->scale = 1.0f;
    } else {
        Com_Printf("hzmcust open|close|save|reset|item <0-2>|spot <+1|-1>|emblem <+1|-1>|move <du> <dv>|rot <deg>|scale <d>|mirror|finish|text|done|turn|zoom|tilt <deg>|spin <deg>|center\n");
        return;
    }
    if (changed) {
        s_editDirty = 1;
    }
    CL_Bench_Publish();
}

static void CL_Bench_Init(void)
{
    static int s_cmd;
    if (!s_cmd) {
        Cmd_AddCommand("hzmcust", CL_Bench_f);
        s_cmd = 1;
    }
    CL_Bench_Load();
}

// every renderer start (CL_StartHunkUsers), before the UI and the cgame register the shaders that sample the image
void CL_Engrave_RendererStarted(void)
{
    CL_Engrave_Upload(CL_Engrave_Text());
    s_engraveRenderer = 1;
    CL_Bench_Init(); // [Customize bench] tables + models for the UI preview, the hzmcust command
}

// every client frame: re-carve only when the words changed
void CL_Engrave_Frame(void)
{
    const char *t;

    if (s_engraveRenderer < 0 || !cls.rendererRegistered) {
        return;
    }
    if (cl_engraveText && strlen(cl_engraveText->string) > ENGRAVE_MAXLEN) {
        // the words field has no length limit of its own (uilib ignores SetMaxChars): keep the cvar - and with it the
        // field, which shows its linked cvar - at what will actually be cut
        char cut[ENGRAVE_MAXLEN + 1];
        Q_strncpyz(cut, cl_engraveText->string, sizeof(cut));
        Cvar_Set("cl_engraveText", cut);
    }
    t = CL_Engrave_Text();
    if (strcmp(t, s_engraveDone)) {
        CL_Engrave_Upload(t);
    }
}
