/*
 * HZM coop [dismember-66] the DRAWN terrain height, read straight from the map's terrain lump.
 *
 * Collision skips some terrain squares (cm_terrain.c: eMode 0, both halves of the square split by the LOD tree), and
 * mappers put a nodraw clip slab underneath them (m5l1a: ~20 u below the drawn rubble bank). Anything resting on the
 * slab - a corpse, a severed limb, a blood pool - sits under the terrain the player sees: corpses drew as a black smudge
 * (light grid sampled under the ground), pieces vanished, pools landed on an invisible face.
 *
 * This header is shared by cgame (C) and fgame (C++). Each side loads the lump once per map through its own
 * FS_ReadFile; the query is the full-detail heightmap surface (9x9 per 512 u patch, two triangles per 64 u square,
 * the same diagonal as cm_terrain.c), which is what the renderer draws up close.
 */
#ifndef HZM_TERHEIGHT_H
#define HZM_TERHEIGHT_H

#include <string.h>
#include <stdlib.h>

#define HZM_TER_PATCH_BYTES 388 /* sizeof(cTerraPatch_t) in the BSP */
#define HZM_TER_NONE        -99999.0f

typedef struct {
    float         x0, y0, z0;
    unsigned char hm[81];
} hzmTerPatch_t;

typedef struct {
    char           map[64];
    int            num;
    hzmTerPatch_t *p;
} hzmTerHeight_t;

/* parse the terrain lump out of a whole .bsp image; returns patches loaded */
static int HZM_TerHeight_Parse(hzmTerHeight_t *t, const unsigned char *bsp, long len)
{
    int ver, ofs, lenL, k, n;
    int lump = 22; /* LUMP_TERRAIN */

    t->num = 0;
    if (t->p) {
        free(t->p);
        t->p = NULL;
    }
    if (!bsp || len < 12 + 8 * 30) {
        return 0;
    }
    memcpy(&ver, bsp + 4, 4);
    if (ver <= 18) {
        lump++; /* Q_GetLumpByVersion: pre-19 maps keep LUMP_FOGS */
    }
    memcpy(&ofs, bsp + 12 + 8 * lump, 4);
    memcpy(&lenL, bsp + 12 + 8 * lump + 4, 4);
    if (ofs <= 0 || lenL <= 0 || ofs + lenL > len) {
        return 0;
    }
    n = lenL / HZM_TER_PATCH_BYTES;
    if (n <= 0) {
        return 0;
    }
    t->p = (hzmTerPatch_t *)malloc(sizeof(hzmTerPatch_t) * n);
    if (!t->p) {
        return 0;
    }
    for (k = 0; k < n; k++) {
        const unsigned char *b = bsp + ofs + k * HZM_TER_PATCH_BYTES;
        signed char          x = (signed char)b[36], y = (signed char)b[37];
        short                base;
        memcpy(&base, b + 38, 2);
        t->p[k].x0 = (float)((int)x * 64);
        t->p[k].y0 = (float)((int)y * 64);
        t->p[k].z0 = (float)base;
        memcpy(t->p[k].hm, b + 304, 81);
    }
    t->num = n;
    return n;
}

/* the highest drawn terrain surface at (x, y), or HZM_TER_NONE off the terrain */
static float HZM_TerHeight_At(const hzmTerHeight_t *t, float x, float y)
{
    int   k;
    float best = HZM_TER_NONE;

    for (k = 0; k < t->num; k++) {
        const hzmTerPatch_t *p = &t->p[k];
        float                fx = x - p->x0, fy = y - p->y0, h1, h2, h3, h4, h;
        int                  i, j;

        if (fx < 0 || fy < 0 || fx > 512.0f || fy > 512.0f) {
            continue;
        }
        i = (int)(fx / 64.0f);
        j = (int)(fy / 64.0f);
        if (i > 7) i = 7;
        if (j > 7) j = 7;
        fx = (fx - i * 64.0f) / 64.0f;
        fy = (fy - j * 64.0f) / 64.0f;
        /* corners as cm_terrain.c: v1 (i,j) v2 (i+1,j) v3 (i+1,j+1) v4 (i,j+1); heightmap[i][j] = hm[j*9+i] */
        h1 = p->z0 + 2.0f * p->hm[j * 9 + i];
        h2 = p->z0 + 2.0f * p->hm[j * 9 + i + 1];
        h3 = p->z0 + 2.0f * p->hm[(j + 1) * 9 + i + 1];
        h4 = p->z0 + 2.0f * p->hm[(j + 1) * 9 + i];
        if ((i + j) & 1) { /* diagonal v2-v4 */
            if (fx + fy <= 1.0f) {
                h = h1 + (h2 - h1) * fx + (h4 - h1) * fy;
            } else {
                h = h3 + (h4 - h3) * (1.0f - fx) + (h2 - h3) * (1.0f - fy);
            }
        } else { /* diagonal v1-v3 */
            if (fx >= fy) {
                h = h1 + (h2 - h1) * fx + (h3 - h2) * fy;
            } else {
                h = h1 + (h4 - h1) * fy + (h3 - h4) * fx;
            }
        }
        if (h > best) {
            best = h;
        }
    }
    return best;
}

#endif
