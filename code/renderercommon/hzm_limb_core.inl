// HZM coop dismember C0 - shared core of tr_hzm_limb.cpp (gl1 + gl2). Included by each renderer's wrapper,
// which provides tr_local.h and the LIMB_* tess accessors. Not compiled on its own.

static cvar_t *r_coopLimbTest = NULL;

#define LIMB_NUM_CUTS 12 // 0-7 shoulder/elbow/hip/knee (s.surfaces[31]), 8-11 wrists/ankles (s.surfaces[30] bits 4-7)
#define LIMB_KEEP     0x40000000 // mask flag: draw ONLY cut (mask >> 16) & 0xf minus the low bits (a flying piece)
static const char *const s_cutRoots[LIMB_NUM_CUTS][2] = {
    {"Bip01 R UpperArm", "helper Relbow"},
    {"Bip01 R Forearm", NULL},
    {"Bip01 L UpperArm", "helper Lelbow"},
    {"Bip01 L Forearm", NULL},
    {"Bip01 R Thigh", NULL},
    {"Bip01 R Calf", NULL},
    {"Bip01 L Thigh", NULL},
    {"Bip01 L Calf", NULL},
    {"Bip01 R Hand", NULL},
    {"Bip01 L Hand", NULL},
    {"Bip01 R Foot", NULL},
    {"Bip01 L Foot", NULL},
};

// ------------------------------------------------------------------ per-skd bone chain masks (from the file)

#define LIMB_MAX_SKD   96
#define LIMB_MAX_BONES 256

typedef struct {
    skelHeaderGame_t *skel;
    int               numBones;
    unsigned short    chain[LIMB_MAX_BONES]; // cut bits whose chain contains this skd bone
    qboolean          ok;
} limbSkd_t;

static limbSkd_t s_skd[LIMB_MAX_SKD];
static int       s_skdNext;

static const limbSkd_t *Limb_SkdFor(skelHeaderGame_t *skel)
{
    int         i, b, c, k, len;
    limbSkd_t  *e;
    void       *buf = NULL;
    const byte *d;
    char        names[LIMB_MAX_BONES][32];
    char        parents[LIMB_MAX_BONES][32];
    int         parent[LIMB_MAX_BONES];
    skelcache_t *cache;

    for (i = 0; i < LIMB_MAX_SKD; i++) {
        if (s_skd[i].skel == skel && s_skd[i].numBones == skel->numBones) {
            return s_skd[i].ok ? &s_skd[i] : NULL;
        }
    }
    e = &s_skd[s_skdNext];
    s_skdNext = (s_skdNext + 1) % LIMB_MAX_SKD;
    memset(e, 0, sizeof(*e));
    e->skel     = skel;
    e->numBones = skel->numBones;

    cache = ri.TIKI_FindSkelByHeader(skel);
    if (!cache || skel->numBones <= 0 || skel->numBones > LIMB_MAX_BONES) {
        return NULL;
    }
    len = ri.FS_ReadFile(cache->path, &buf);
    if (len < 84 || !buf) {
        if (buf) {
            ri.FS_FreeFile(buf);
        }
        return NULL;
    }
    d = (const byte *)buf;
    if (memcmp(d, "SKMD", 4)) {
        ri.FS_FreeFile(buf);
        return NULL;
    }
    {
        int nb  = LittleLong(*(const int *)(d + 76));
        int ofs = LittleLong(*(const int *)(d + 80));
        if (nb != skel->numBones || ofs <= 0 || ofs >= len) {
            ri.FS_FreeFile(buf); // old SKB layout or a mismatch: no cuts on this skd (safe)
            return NULL;
        }
        for (b = 0; b < nb; b++) {
            int ofsEnd;
            if (ofs + 84 > len) {
                ri.FS_FreeFile(buf);
                return NULL;
            }
            Q_strncpyz(names[b], (const char *)(d + ofs), 32);
            Q_strncpyz(parents[b], (const char *)(d + ofs + 32), 32);
            ofsEnd = LittleLong(*(const int *)(d + ofs + 80));
            if (ofsEnd <= 0) {
                ri.FS_FreeFile(buf);
                return NULL;
            }
            ofs += ofsEnd;
        }
    }
    ri.FS_FreeFile(buf);

    e->numBones = skel->numBones;
    for (b = 0; b < e->numBones; b++) {
        parent[b] = -1;
        for (k = 0; k < e->numBones; k++) {
            if (!Q_stricmp(parents[b], names[k])) {
                parent[b] = k;
                break;
            }
        }
    }
    for (b = 0; b < e->numBones; b++) {
        int guard = 0;
        for (k = b; k >= 0 && guard < LIMB_MAX_BONES; k = parent[k], guard++) {
            for (c = 0; c < LIMB_NUM_CUTS; c++) {
                if (!Q_stricmp(names[k], s_cutRoots[c][0]) || (s_cutRoots[c][1] && !Q_stricmp(names[k], s_cutRoots[c][1]))
                    || (parent[k] < 0 && !Q_stricmp(parents[k], s_cutRoots[c][0]))) {
                    // (the last test: a part skd - hands, boots - holds only the fingers / toes, whose parent is the
                    // body skd's Bip01 R Hand; the walk ends there, so the root is matched by its name)
                    e->chain[b] |= (unsigned short)(1 << c);
                }
            }
        }
    }
    e->ok = qtrue;
    return e;
}

// ------------------------------------------------------------------ per (surface, mask) cut
//
// The cut runs along the C = 0.5 isoline (C = the vertex's weight on the cut chain), exactly like
// tools/segment_split.py: a triangle with no corner over 0.5 is kept whole, one with every corner over is
// dropped, and a straddling one is clipped - the body-side polygon gets NEW vertices on its two crossing edges.
// A new vertex is lerp(a, b, t) with C(a) + t (C(b) - C(a)) = 0.5. Skinning is linear in the per-bone
// (weight, weight*offset) pairs, so lerping the two SKINNED positions every frame is exact in any pose: no new
// skin data, nothing to re-weight. The rim is then the chain of those new vertices - one clean loop per tube.

#define LIMB_MAX_CUTS 256

typedef struct {
    unsigned short a, b; // real vertex indices of the crossing edge
    float          t;    // position along a->b (jittered per welded edge: a ragged, not a ruled, rim)
    int            cap;  // body split: its cap split (same welded edge, same t); cap split: -1
} limbSplit_t;

typedef struct {
    skelSurfaceGame_t *sf;
    int                mask;
    int                numTris; // sf->numTriangles at build (stale-pointer belt)
    qboolean           built;
    qboolean           cut;       // qfalse: draw the surface unchanged
    int                numIdx;    // body index list: < nv = a real vertex, >= nv = split (idx - nv)
    int               *idx;
    int                numSplits; // body splits (per REAL edge, so UV seams keep their own UVs)
    limbSplit_t       *splits;
    int                numCapSplits; // cap splits (per WELDED edge: one rim vertex per position)
    limbSplit_t       *capSplits;
    int                numLoops;
    int               *loopStart; // [numLoops + 1]
    int               *loopVerts; // capSplits indices, in body-boundary order (the cap fans them reversed)
    // stump look (per frame scratch + build-time constants)
    float             *rimP;      // [numCapSplits * 3] rim positions this frame (lerp + jitter + cloth pull)
    byte              *inLoop;    // [numCapSplits] on a closed rim loop
    float             *loopGeo;   // [numLoops * 7] centre xyz, normal xyz, radius
    float             *bandA;     // [nv] blood-band alpha of each real vertex (0 = outside the band)
    int                numBand;   // blood band index list, same convention as idx
    int               *bandIdx;
} limbCut_t;

static limbCut_t s_cuts[LIMB_MAX_CUTS];
static int       s_cutNext;

static void Limb_FreeCut(limbCut_t *c)
{
    if (c->idx) ri.Free(c->idx);
    if (c->splits) ri.Free(c->splits);
    if (c->capSplits) ri.Free(c->capSplits);
    if (c->loopStart) ri.Free(c->loopStart);
    if (c->loopVerts) ri.Free(c->loopVerts);
    if (c->rimP) ri.Free(c->rimP);
    if (c->inLoop) ri.Free(c->inLoop);
    if (c->loopGeo) ri.Free(c->loopGeo);
    if (c->bandA) ri.Free(c->bandA);
    if (c->bandIdx) ri.Free(c->bandIdx);
    memset(c, 0, sizeof(*c));
}

void R_LimbShutdown(void)
{
    int i;
    for (i = 0; i < LIMB_MAX_CUTS; i++) {
        Limb_FreeCut(&s_cuts[i]);
    }
    memset(s_skd, 0, sizeof(s_skd));
    s_skdNext = 0;
}

static float Limb_VertChain(const skeletorVertex_t *v, const limbSkd_t *sk, int mask)
{
    const skelWeight_t *w = (const skelWeight_t *)((const byte *)v + sizeof(skeletorVertex_t)
                                                   + sizeof(skeletorMorph_t) * v->numMorphs);
    float c = 0.0f;
    int   k;
    for (k = 0; k < v->numWeights; k++, w++) {
        if (w->boneIndex >= 0 && w->boneIndex < sk->numBones && (sk->chain[w->boneIndex] & mask)) {
            c += w->boneWeight;
        }
    }
    return c;
}

// deterministic 0..1 noise from two integer keys (welded ids: seam duplicates get the same value)
static float Limb_Hash(int a, int b)
{
    unsigned int h = (unsigned int)a * 73856093u ^ (unsigned int)b * 19349663u ^ 0x9e3779b9u;
    h ^= h >> 13;
    h *= 0x5bd1e995u;
    h ^= h >> 15;
    return (float)(h & 0xffff) / 65535.0f;
}

// split index for edge (a,b) in list; adds it when missing. key0/key1 = the ids the edge is matched by.
static int Limb_SplitFor(limbSplit_t *list, int *keys, int *n, int key0, int key1, int a, int b, const float *C)
{
    int   i, lo = MIN(key0, key1), hi = MAX(key0, key1);
    for (i = 0; i < *n; i++) {
        if (keys[i * 2] == lo && keys[i * 2 + 1] == hi) {
            return i;
        }
    }
    keys[*n * 2]     = lo;
    keys[*n * 2 + 1] = hi;
    list[*n].a       = (unsigned short)a;
    list[*n].b       = (unsigned short)b;
    list[*n].t       = (0.5f - C[a]) / (C[b] - C[a]);
    list[*n].cap     = -1;
    return (*n)++;
}

// xyz: the surface's skinned positions (stride 4) - only used to weld seam duplicates, so any pose works
static limbCut_t *Limb_Build(skelHeaderGame_t *skel, skelSurfaceGame_t *sf, int mask, const float *xyz)
{
    const limbSkd_t        *sk = Limb_SkdFor(skel);
    limbCut_t              *c;
    const skeletorVertex_t *v;
    int                     nv = sf->numVerts, nt = sf->numTriangles;
    int                     i, j, k, nIn = 0, nOut = 0;
    float                  *C;
    int                    *weld, *bKeys, *cKeys, *edgeA, *edgeB, *nextE;
    int                     numEdges = 0;
    byte                   *used;

    c = &s_cuts[s_cutNext]; // ring eviction: a rebuild is deterministic and costs a few ms
    s_cutNext = (s_cutNext + 1) % LIMB_MAX_CUTS;
    Limb_FreeCut(c);
    c->sf      = sf;
    c->mask    = mask;
    c->numTris = nt;
    c->built   = qtrue;
    if (!sk || nv <= 0 || nt <= 0 || nv > 65535) {
        return c;
    }

    C = (float *)ri.Malloc(nv * sizeof(float));
    v = sf->pVerts;
    for (i = 0; i < nv; i++) {
        if (mask & LIMB_KEEP) {
            // the piece: "removed" = off the kept chain, or on a part already gone below it. Same isoline rule, so
            // the root rim and any lower rim are cut and capped exactly like a stump.
            float ck = Limb_VertChain(v, sk, 1 << ((mask >> 16) & 0xf)), cm = Limb_VertChain(v, sk, mask & 0xfff);
            C[i] = 1.0f - ck + cm;
            C[i] = C[i] < 0.0f ? 0.0f : (C[i] > 1.0f ? 1.0f : C[i]);
        } else {
            C[i] = Limb_VertChain(v, sk, mask);
        }
        if (C[i] > 0.5f) nIn++; else nOut++;
        v = (const skeletorVertex_t *)((const byte *)v + sizeof(skeletorVertex_t)
                                       + sizeof(skeletorMorph_t) * v->numMorphs + sizeof(skelWeight_t) * v->numWeights);
    }
    if (!nIn) {
        ri.Free(C);
        return c; // untouched by this cut
    }
    c->cut = qtrue;
    if (!nOut) {
        ri.Free(C);
        return c; // wholly on the limb (a glove/hand surface): numIdx 0, the surface stops drawing
    }

    weld = (int *)ri.Malloc(nv * sizeof(int));
    for (i = 0; i < nv; i++) { // n^2 weld, once per (surface, cut)
        weld[i] = i;
        for (j = 0; j < i; j++) {
            if (weld[j] == j && fabs(xyz[i * 4] - xyz[j * 4]) < 0.01f && fabs(xyz[i * 4 + 1] - xyz[j * 4 + 1]) < 0.01f
                && fabs(xyz[i * 4 + 2] - xyz[j * 4 + 2]) < 0.01f) {
                weld[i] = j;
                break;
            }
        }
    }

    // worst case: every triangle becomes a quad (6 indexes), 2 splits each
    c->idx       = (int *)ri.Malloc(nt * 6 * sizeof(int));
    c->splits    = (limbSplit_t *)ri.Malloc(nt * 2 * sizeof(limbSplit_t));
    c->capSplits = (limbSplit_t *)ri.Malloc(nt * 2 * sizeof(limbSplit_t));
    bKeys        = (int *)ri.Malloc(nt * 4 * sizeof(int));
    cKeys        = (int *)ri.Malloc(nt * 4 * sizeof(int));
    edgeA        = (int *)ri.Malloc(nt * 3 * sizeof(int));
    edgeB        = edgeA + nt;
    nextE        = edgeB + nt;

    for (i = 0; i < nt; i++) {
        const skelIndex_t *t = &sf->pTriangles[i * 3];
        int                in[3], cnt = 0, poly[4], np = 0, sExitC = -1, sEnterC = -1;
        for (k = 0; k < 3; k++) {
            in[k] = C[t[k]] > 0.5f;
            cnt += in[k];
        }
        if (cnt == 3) {
            continue;
        }
        if (cnt == 0) {
            for (k = 0; k < 3; k++) c->idx[c->numIdx++] = t[k];
            continue;
        }
        // walk the winding: keep the outside corners, insert a split on every crossing edge
        for (k = 0; k < 3; k++) {
            int p = t[k], q = t[(k + 1) % 3];
            if (!in[k]) {
                poly[np++] = p;
            }
            if (in[k] != in[(k + 1) % 3]) {
                int sb = Limb_SplitFor(c->splits, bKeys, &c->numSplits, p, q, in[k] ? q : p, in[k] ? p : q, C);
                int sc = Limb_SplitFor(c->capSplits, cKeys, &c->numCapSplits, weld[p], weld[q], in[k] ? q : p,
                                       in[k] ? p : q, C);
                if (c->capSplits[sc].cap == -1) { // first sight of this welded edge: jitter its t once
                    float t = c->capSplits[sc].t + 0.42f * (Limb_Hash(MIN(weld[p], weld[q]), MAX(weld[p], weld[q])) - 0.5f);
                    c->capSplits[sc].t   = t < 0.06f ? 0.06f : (t > 0.94f ? 0.94f : t);
                    c->capSplits[sc].cap = -2;
                }
                c->splits[sb].t   = c->capSplits[sc].t; // same edge, same t: the body rim and the cap rim coincide
                c->splits[sb].cap = sc;
                poly[np++] = nv + sb;
                if (in[k]) sEnterC = sc; else sExitC = sc;
            }
        }
        for (k = 1; k + 1 < np; k++) { // fan the 3- or 4-gon (convex: a triangle with a corner cut off)
            c->idx[c->numIdx++] = poly[0];
            c->idx[c->numIdx++] = poly[k];
            c->idx[c->numIdx++] = poly[k + 1];
        }
        if (sExitC >= 0 && sEnterC >= 0 && sExitC != sEnterC) {
            edgeA[numEdges]   = sExitC; // body boundary runs exit -> enter
            edgeB[numEdges++] = sEnterC;
        }
    }

    // chain the rim edges into closed loops (open chains = mesh borders: no cap, never a stray fan)
    c->loopStart = (int *)ri.Malloc((numEdges + 1) * sizeof(int));
    c->loopVerts = (int *)ri.Malloc((numEdges + 1) * sizeof(int));
    used         = (byte *)ri.Malloc(numEdges + 1);
    memset(used, 0, numEdges + 1);
    for (i = 0; i < numEdges; i++) {
        nextE[i] = -1;
        for (j = 0; j < numEdges; j++) {
            if (j != i && edgeA[j] == edgeB[i]) {
                nextE[i] = j;
                break;
            }
        }
    }
    {
        int nl = 0, nvLoop = 0;
        for (i = 0; i < numEdges; i++) {
            int e = i, n = 0, start = nvLoop;
            if (used[i]) {
                continue;
            }
            while (e >= 0 && !used[e] && n < numEdges) {
                used[e]                = 1;
                c->loopVerts[nvLoop++] = edgeA[e];
                n++;
                e = nextE[e];
            }
            if (e == i && n >= 3) {
                c->loopStart[nl++] = start;
            } else {
                nvLoop = start;
            }
        }
        c->loopStart[nl] = nvLoop;
        c->numLoops      = nl;
    }

    // stump-look scratch, and the blood band: kept vertices within ~5u (noisy) of the rim, alpha falling off
    c->rimP    = (float *)ri.Malloc((c->numCapSplits + 1) * 3 * sizeof(float));
    c->inLoop  = (byte *)ri.Malloc(c->numCapSplits + 1);
    c->loopGeo = (float *)ri.Malloc((c->numLoops + 1) * 7 * sizeof(float));
    memset(c->inLoop, 0, c->numCapSplits + 1);
    for (i = 0; i < (c->numLoops ? c->loopStart[c->numLoops] : 0); i++) {
        c->inLoop[c->loopVerts[i]] = 1;
    }
    c->bandA   = (float *)ri.Malloc(nv * sizeof(float));
    c->bandIdx = (int *)ri.Malloc((c->numIdx + 1) * sizeof(int));
    for (i = 0; i < nv; i++) {
        float d2 = 1e18f, R;
        c->bandA[i] = 0.0f;
        if (C[i] > 0.5f || !c->numLoops) {
            continue;
        }
        for (j = 0; j < c->numCapSplits; j++) {
            const limbSplit_t *sp = &c->capSplits[j];
            float               dx, dy, dz;
            if (!c->inLoop[j]) continue;
            dx = xyz[sp->a * 4] + sp->t * (xyz[sp->b * 4] - xyz[sp->a * 4]) - xyz[i * 4];
            dy = xyz[sp->a * 4 + 1] + sp->t * (xyz[sp->b * 4 + 1] - xyz[sp->a * 4 + 1]) - xyz[i * 4 + 1];
            dz = xyz[sp->a * 4 + 2] + sp->t * (xyz[sp->b * 4 + 2] - xyz[sp->a * 4 + 2]) - xyz[i * 4 + 2];
            d2 = MIN(d2, dx * dx + dy * dy + dz * dz);
        }
        R = 3.0f + 4.0f * Limb_Hash(weld[i], 7); // soaked further down some folds than others
        if (d2 < R * R) {
            float a = 1.0f - sqrtf(d2) / R;
            c->bandA[i] = a * (0.45f + 0.55f * a) * (0.7f + 0.3f * Limb_Hash(weld[i], 9));
        }
    }
    for (i = 0; i + 2 < c->numIdx; i += 3) {
        int k2, keep = 0;
        for (k2 = 0; k2 < 3; k2++) {
            int x = c->idx[i + k2];
            if (x >= nv || c->bandA[x] > 0.0f) keep = 1;
        }
        if (keep) {
            c->bandIdx[c->numBand++] = c->idx[i];
            c->bandIdx[c->numBand++] = c->idx[i + 1];
            c->bandIdx[c->numBand++] = c->idx[i + 2];
        }
    }

    ri.Free(used);
    ri.Free(edgeA);
    ri.Free(cKeys);
    ri.Free(bKeys);
    ri.Free(weld);
    ri.Free(C);
    return c;
}

static limbCut_t *Limb_Find(skelSurfaceGame_t *sf, int mask)
{
    int i;
    for (i = 0; i < LIMB_MAX_CUTS; i++) {
        if (s_cuts[i].built && s_cuts[i].sf == sf && s_cuts[i].mask == mask && s_cuts[i].numTris == sf->numTriangles) {
            return &s_cuts[i];
        }
    }
    return NULL;
}

// ------------------------------------------------------------------ API

// C1: the cut mask is the entity's s.surfaces[31] (set by game.dll, Sentient::CoopLimbCut), OR the dev cvar.
// r_coopLimbs 0 is the client kill switch: bodies draw whole.
static cvar_t *r_coopLimbs = NULL;

int R_LimbMaskFor(const trRefEntity_t *ent)
{
    int mask;
    if (!r_coopLimbTest) {
        r_coopLimbTest = ri.Cvar_Get("r_coopLimbTest", "0", CVAR_CHEAT);
        r_coopLimbs    = ri.Cvar_Get("r_coopLimbs", "1", CVAR_ARCHIVE);
    }
    if (!r_coopLimbs->integer || !ent->e.tiki || !ent->e.tiki->a || !ent->e.tiki->a->bIsCharacter) {
        return 0;
    }
    if (ent->e.renderfx & (RF_FIRST_PERSON | RF_DEPTHHACK)) {
        return 0;
    }
    if (ent->e.surfaces[30] & 0x01) {
        // C2 KEEP: a flying piece (game.dll CoopLimbGib) - the same model, only the cut's own chain drawn, capped at
        // its root. s.surfaces[30]: bit 0 KEEP, bits 4-7 which cut, bit 2 its next joint already gone, bit 3 its
        // hand/foot gone. (Was 0x80 | cut in bits 0-3 - but a BODY keeps its wrist/ankle cuts in bits 4-7, so a
        // living soldier losing his left foot (cut 11 = 0x80) drew as nothing but that foot: dismember-28.)
        int k = (ent->e.surfaces[30] >> 4) & 0xf, side, minus = 0;

        if (k >= LIMB_NUM_CUTS) {
            return 0;
        }
        side = k < 8 ? k / 2 : k - 8;
        if ((ent->e.surfaces[30] & 0x04) && k < 8 && !(k & 1)) {
            minus |= 1 << (2 * side + 1);
        }
        if ((ent->e.surfaces[30] & 0x08) && k < 8) {
            minus |= 1 << (8 + side);
        }
        return LIMB_KEEP | (k << 16) | minus;
    }
    mask = ent->e.surfaces[31] | (((ent->e.surfaces[30] >> 4) & 0xf) << 8) | (r_coopLimbTest->integer & 0xfff);
    return mask & 0xfff;
}

static shader_t *s_capShader, *s_bloodShader;

shader_t *R_LimbCapShader(void)
{
    shader_t *s = LIMB_FIND_SHADER("coop_limbcap");
    s_capShader = (s && !s->defaultShader) ? s : NULL; // front end sets it; the backend only compares
    return s_capShader;
}

shader_t *R_LimbBloodShader(void)
{
    shader_t *s = LIMB_FIND_SHADER("coop_limbblood");
    s_bloodShader = (s && !s->defaultShader) ? s : NULL;
    return s_bloodShader;
}

int R_LimbPassOf(const shader_t *s)
{
    if (!s) return LIMB_PASS_BODY;
    if (s == s_capShader) return LIMB_PASS_CAP;
    if (s == s_bloodShader) return LIMB_PASS_BLOOD;
    return LIMB_PASS_BODY;
}

qboolean R_LimbIsCapPass(const shader_t *s)
{
    return (qboolean)(R_LimbPassOf(s) != LIMB_PASS_BODY); // any extra pass: not body UVs (no gore ray test)
}

qboolean R_LimbSurfaceHasCap(skelHeaderGame_t *skel, skelSurfaceGame_t *sf, int mask)
{
    limbCut_t *c = Limb_Find(sf, mask);
    Limb_SkdFor(skel); // front end: the .skd read happens here, never on the backend
    // not built yet: say yes so the first frame's cap pass builds it (an empty cap pass emits nothing)
    return (qboolean)(!c || c->numLoops > 0);
}

// This frame's rim: per closed loop, lerp the welded crossing edges at their (jittered) t, then roughen it - an
// axial wobble and, on some vertices, the cloth edge pulled in over the stump. Body and cap read the same
// positions, so the two sides stay watertight. Also leaves each loop's centre / normal / radius in loopGeo.
static void Limb_RimCompute(limbCut_t *c, unsigned int baseVertex)
{
    int l, i;
    for (l = 0; l < c->numLoops; l++) {
        int    s0 = c->loopStart[l], cnt = c->loopStart[l + 1] - s0;
        float *G = &c->loopGeo[l * 7];
        vec3_t cen, nrm;
        float  maxr = 0.0f;

        VectorClear(cen);
        for (i = 0; i < cnt; i++) {
            int                sc = c->loopVerts[s0 + i];
            const limbSplit_t *sp = &c->capSplits[sc];
            const float       *pa = tess.xyz[baseVertex + sp->a], *pb = tess.xyz[baseVertex + sp->b];
            float             *P  = &c->rimP[sc * 3];
            P[0] = pa[0] + sp->t * (pb[0] - pa[0]);
            P[1] = pa[1] + sp->t * (pb[1] - pa[1]);
            P[2] = pa[2] + sp->t * (pb[2] - pa[2]);
            VectorAdd(cen, P, cen);
        }
        VectorScale(cen, 1.0f / cnt, cen);
        VectorClear(nrm);
        for (i = 0; i < cnt; i++) { // Newell, in cap (reversed) order: points out of the stump
            const float *p = &c->rimP[c->loopVerts[s0 + (i + 1) % cnt] * 3], *q = &c->rimP[c->loopVerts[s0 + i] * 3];
            nrm[0] += (p[1] - q[1]) * (p[2] + q[2]);
            nrm[1] += (p[2] - q[2]) * (p[0] + q[0]);
            nrm[2] += (p[0] - q[0]) * (p[1] + q[1]);
        }
        if (VectorNormalize(nrm) < 1e-6f) {
            VectorSet(nrm, 0, 0, 1);
        }
        for (i = 0; i < cnt; i++) {
            vec3_t d;
            VectorSubtract(&c->rimP[c->loopVerts[s0 + i] * 3], cen, d);
            maxr = MAX(maxr, VectorLength(d));
        }
        for (i = 0; i < cnt; i++) {
            int    sc = c->loopVerts[s0 + i];
            float *P  = &c->rimP[sc * 3];
            float  h1 = Limb_Hash(sc, 11), h2 = Limb_Hash(sc, 23);
            float  pull = h1 > 0.55f ? 0.10f + 0.30f * (h1 - 0.55f) / 0.45f : 0.0f; // cloth tucked in over the meat
            vec3_t d;
            VectorSubtract(cen, P, d);
            VectorMA(P, pull, d, P);
            VectorMA(P, (h2 - 0.5f) * 0.30f * maxr, nrm, P); // torn, not sawn: the edge wanders along the limb
        }
        VectorCopy(cen, G);
        VectorCopy(nrm, G + 3);
        G[6] = maxr;
    }
}

static void Limb_CapVert(int vi, const vec3_t p, vec3_t n, float u, float v)
{
    VectorCopy(p, tess.xyz[vi]);
    tess.xyz[vi][3] = 1.0f;
    LIMB_SET_NORMAL(vi, n);
    LIMB_SET_TC(vi, u, v);
}

// cap texture layout (coop_limbcap.tga): the radial stump in the r <= 0.5 disc; the bone-shaft strip in the top-left
// corner square [0.01, 0.13]; the marrow end in the top-right corner (centre 0.93, 0.07). The corners are outside
// the disc, so the radial UVs never reach them.
#define LIMB_CAP_RING   0.58f // inner ring at this fraction of the rim radius
#define LIMB_BONE_SIDES 6

// The cloth below a fresh cut takes the gore tier 4 wound (tr_gore.c): its stamp carries a gravity-aligned trickle,
// so blood runs DOWN the uniform from the stump. Fed as two synthetic bullet segments into the same pending queue the
// cgame's real impacts use, ending on band vertices right at the rim (the stamp lands on the kept side), once per new
// cut per entity. No new system: R_GoreSkelSurfaceCheck finds the triangle, R_GoreCommitPending paints it.
static int s_limbSeenMask[MAX_GENTITIES], s_limbSeenFrame[MAX_GENTITIES], s_limbPrevMask[MAX_GENTITIES];

static void Limb_WoundRuns(limbCut_t *c, int nv, unsigned int baseVertex, int mask)
{
    trRefEntity_t *ent = backEnd.currentEntity;
    int            en, i, k, cnt = 0, pick[2], got = 0;

    if (!ent || ent == &tr.worldEntity || !c->bandA || !c->numLoops) {
        return;
    }
    en = ent->e.entityNumber;
    if (en < 0 || en >= MAX_GENTITIES) {
        return;
    }
    if (s_limbSeenFrame[en] != tr.frameCount) {
        s_limbPrevMask[en]  = (s_limbSeenFrame[en] == tr.frameCount - 1 || s_limbSeenMask[en]) ? s_limbSeenMask[en] : 0;
        s_limbSeenMask[en]  = mask;
        s_limbSeenFrame[en] = tr.frameCount;
    }
    if (!(mask & ~s_limbPrevMask[en])) {
        return; // not new on this entity
    }
    for (i = 0; i < nv; i++) {
        cnt += c->bandA[i] > 0.55f;
    }
    if (!cnt) {
        return;
    }
    pick[0] = cnt / 3;
    pick[1] = (2 * cnt) / 3;
    for (i = 0, k = 0; i < nv && got < 2; i++) {
        if (c->bandA[i] <= 0.55f) {
            continue;
        }
        if (k == pick[got]) {
            const float *p = tess.xyz[baseVertex + i];
            const float *G = c->loopGeo;
            float        best = 1e9f, d, dn;
            vec3_t       r, ls, le, ws, we;
            int          l, a;

            for (l = 0; l < c->numLoops; l++) { // the nearest rim loop gives the outward direction
                d = Distance(p, &c->loopGeo[l * 7]);
                if (d < best) {
                    best = d;
                    G    = &c->loopGeo[l * 7];
                }
            }
            VectorSubtract(p, G, r);
            dn = DotProduct(r, &G[3]);
            VectorMA(r, -dn, &G[3], r);
            if (VectorNormalize(r) > 0.01f) {
                VectorMA(p, 10.0f, r, ls);
                VectorMA(p, -0.5f, r, le);
                VectorCopy(ent->e.origin, ws);
                VectorCopy(ent->e.origin, we);
                for (a = 0; a < 3; a++) {
                    VectorMA(ws, ls[a], ent->e.axis[a], ws);
                    VectorMA(we, le[a], ent->e.axis[a], we);
                }
                RE_GoreImpact(ws, we);
            }
            got++;
        }
        k++;
    }
}

int R_LimbEmit(skelHeaderGame_t *skel, skelSurfaceGame_t *sf, int mask, int pass, unsigned int baseVertex,
               unsigned int baseIndex)
{
    limbCut_t *c = Limb_Find(sf, mask);
    int        i, n = 0, l, nv = sf->numVerts;

    if (!c) {
        c = Limb_Build(skel, sf, mask, tess.xyz[baseVertex]);
    }
    if (!c->cut) {
        if (pass != LIMB_PASS_BODY) {
            return 0;
        }
        for (i = 0; i < sf->numTriangles * 3; i++) {
            tess.indexes[baseIndex + i] = baseVertex + sf->pTriangles[i];
        }
        return sf->numTriangles * 3;
    }
    if (pass == LIMB_PASS_BLOOD && (!c->bandA || !c->numBand)) {
        return 0; // a surface wholly on the limb (glove) or with no closed rim: nothing soaks
    }
    if (c->numLoops) {
        Limb_RimCompute(c, baseVertex);
        if (pass == LIMB_PASS_BODY) {
            if (!(mask & LIMB_KEEP)) {
                Limb_WoundRuns(c, nv, baseVertex, mask);
            }
        }
    }

    if (pass == LIMB_PASS_BODY || pass == LIMB_PASS_BLOOD) {
        unsigned int first = tess.numVertexes;
        const int   *list  = pass == LIMB_PASS_BODY ? c->idx : c->bandIdx;
        int          cntI  = pass == LIMB_PASS_BODY ? c->numIdx : c->numBand;
        if (first + c->numSplits >= SHADER_MAX_VERTEXES || baseIndex + cntI >= SHADER_MAX_INDEXES) {
            return 0;
        }
        for (i = 0; i < c->numSplits; i++) {
            int sc = c->splits[i].cap;
            LIMB_LERP_VERT(first + i, baseVertex + c->splits[i].a, baseVertex + c->splits[i].b, c->splits[i].t);
            if (sc >= 0 && c->inLoop[sc]) {
                VectorCopy(&c->rimP[sc * 3], tess.xyz[first + i]);
            }
        }
        tess.numVertexes += c->numSplits;
        if (pass == LIMB_PASS_BLOOD) {
            for (i = 0; i < nv; i++) {
                LIMB_SET_BLOOD(baseVertex + i, c->bandA[i]);
            }
            for (i = 0; i < c->numSplits; i++) {
                LIMB_SET_BLOOD(first + i, 1.0f);
            }
        }
        for (i = 0; i < cntI; i++) {
            int x = list[i];
            tess.indexes[baseIndex + i] = x < nv ? baseVertex + x : first + (x - nv);
        }
        return cntI;
    }

    // cap pass, per loop: rim -> a sunken, uneven inner ring -> a deep centre; then a short bone stub along the
    // stump's axis (its end a marrow disc). Generic geometry, one shared texture: no per-model art.
    for (l = 0; l < c->numLoops; l++) {
        int          s0 = c->loopStart[l], cnt = c->loopStart[l + 1] - s0;
        const float *G  = &c->loopGeo[l * 7];
        vec3_t       cen, nrm, ax, ay, p, d;
        float        maxr = G[6], rb, h;
        int          rim, ring, apex, bone, top;
        int          needV = cnt * 2 + 1 + (LIMB_BONE_SIDES + 1) * 2 + LIMB_BONE_SIDES + 1;
        int          needI = cnt * 9 + LIMB_BONE_SIDES * 9;

        if (cnt > 256 || maxr < 0.01f || tess.numVertexes + needV >= SHADER_MAX_VERTEXES
            || baseIndex + n + needI >= SHADER_MAX_INDEXES) {
            continue;
        }
        VectorCopy(G, cen);
        VectorCopy(G + 3, nrm);
        PerpendicularVector(ax, nrm);
        CrossProduct(nrm, ax, ay);

        rim = tess.numVertexes;
        for (i = 0; i < cnt; i++) {
            const float *P = &c->rimP[c->loopVerts[s0 + i] * 3];
            float        r;
            VectorSubtract(P, cen, d);
            r = VectorLength(d);
            Limb_CapVert(tess.numVertexes++, P, nrm, 0.5f + 0.5f * DotProduct(d, ax) / maxr,
                         0.5f + 0.5f * DotProduct(d, ay) / maxr);
            (void)r;
        }
        ring = tess.numVertexes;
        for (i = 0; i < cnt; i++) {
            const float *P = &c->rimP[c->loopVerts[s0 + i] * 3];
            float        f = LIMB_CAP_RING * (0.85f + 0.3f * Limb_Hash(c->loopVerts[s0 + i], 31));
            vec3_t       n2;
            VectorSubtract(P, cen, d);
            VectorMA(cen, f, d, p);
            VectorMA(p, -(0.08f + 0.16f * Limb_Hash(c->loopVerts[s0 + i], 37)) * maxr, nrm, p); // lumpy, wet meat
            VectorMA(nrm, 0.35f, d, n2); // tilt the ring's normals outward a little: the rim catches light
            VectorNormalize(n2);
            Limb_CapVert(tess.numVertexes++, p, n2, 0.5f + 0.5f * f * DotProduct(d, ax) / maxr,
                         0.5f + 0.5f * f * DotProduct(d, ay) / maxr);
        }
        apex = tess.numVertexes++;
        VectorMA(cen, -0.30f * maxr, nrm, p);
        Limb_CapVert(apex, p, nrm, 0.5f, 0.5f);
        for (i = 0; i < cnt; i++) {
            int i1 = (i + 1) % cnt;
            tess.indexes[baseIndex + n++] = rim + i1; // the body boundary runs i -> i+1: cap reversed
            tess.indexes[baseIndex + n++] = rim + i;
            tess.indexes[baseIndex + n++] = ring + i;
            tess.indexes[baseIndex + n++] = rim + i1;
            tess.indexes[baseIndex + n++] = ring + i;
            tess.indexes[baseIndex + n++] = ring + i1;
            tess.indexes[baseIndex + n++] = ring + i1;
            tess.indexes[baseIndex + n++] = ring + i;
            tess.indexes[baseIndex + n++] = apex;
        }

        // bone stub: a hexagonal shaft from inside the stump to a little past the meat, off-centre a touch
        h  = Limb_Hash(c->loopVerts[s0], 41);
        rb = maxr * 0.16f;
        if (rb < 0.45f) rb = 0.45f;
        if (rb > 1.5f) rb = 1.5f;
        {
            vec3_t b0, b1;
            VectorMA(cen, (h - 0.5f) * 0.25f * maxr, ax, b0);
            VectorMA(b0, -0.35f * maxr, nrm, b0);
            VectorMA(b0, (0.40f + 0.15f * h) * maxr, nrm, b1); // ~0.05-0.2 r proud of the rim plane
            bone = tess.numVertexes;
            for (i = 0; i <= LIMB_BONE_SIDES; i++) { // 7 per ring: the last duplicates the first for the UV wrap
                float  ang = (float)i * (2.0f * (float)M_PI / LIMB_BONE_SIDES);
                vec3_t rd;
                VectorScale(ax, cosf(ang), rd);
                VectorMA(rd, sinf(ang), ay, rd);
                VectorMA(b0, rb, rd, p);
                Limb_CapVert(tess.numVertexes++, p, rd, 0.01f + 0.12f * i / LIMB_BONE_SIDES, 0.13f);
                VectorMA(b1, rb * (0.9f + 0.2f * Limb_Hash(i, 43)), rd, p); // a jagged break, not a lathe
                VectorMA(p, (Limb_Hash(i, 47) - 0.5f) * 0.5f * rb, nrm, p);
                Limb_CapVert(tess.numVertexes++, p, rd, 0.01f + 0.12f * i / LIMB_BONE_SIDES, 0.01f);
            }
            for (i = 0; i < LIMB_BONE_SIDES; i++) {
                int a0 = bone + i * 2, a1 = a0 + 1, b0i = a0 + 2, b1i = a0 + 3;
                tess.indexes[baseIndex + n++] = a0;
                tess.indexes[baseIndex + n++] = b0i;
                tess.indexes[baseIndex + n++] = a1;
                tess.indexes[baseIndex + n++] = a1;
                tess.indexes[baseIndex + n++] = b0i;
                tess.indexes[baseIndex + n++] = b1i;
            }
            top = tess.numVertexes;
            Limb_CapVert(tess.numVertexes++, b1, nrm, 0.93f, 0.07f);
            for (i = 0; i < LIMB_BONE_SIDES; i++) {
                float ang = (float)i * (2.0f * (float)M_PI / LIMB_BONE_SIDES);
                VectorCopy(tess.xyz[bone + i * 2 + 1], p);
                Limb_CapVert(tess.numVertexes++, p, nrm, 0.93f + 0.055f * cosf(ang), 0.07f + 0.055f * sinf(ang));
            }
            for (i = 0; i < LIMB_BONE_SIDES; i++) {
                tess.indexes[baseIndex + n++] = top;
                tess.indexes[baseIndex + n++] = top + 1 + i;
                tess.indexes[baseIndex + n++] = top + 1 + (i + 1) % LIMB_BONE_SIDES;
            }
        }
    }
    return n;
}
