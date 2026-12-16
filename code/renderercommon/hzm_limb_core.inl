// HZM coop dismember C0 - shared core of tr_hzm_limb.cpp (gl1 + gl2). Included by each renderer's wrapper,
// which provides tr_local.h and the LIMB_* tess accessors. Not compiled on its own.

static cvar_t *r_coopLimbTest = NULL;

#define LIMB_NUM_CUTS 8
static const char *const s_cutRoots[LIMB_NUM_CUTS][2] = {
    {"Bip01 R UpperArm", "helper Relbow"},
    {"Bip01 R Forearm", NULL},
    {"Bip01 L UpperArm", "helper Lelbow"},
    {"Bip01 L Forearm", NULL},
    {"Bip01 R Thigh", NULL},
    {"Bip01 R Calf", NULL},
    {"Bip01 L Thigh", NULL},
    {"Bip01 L Calf", NULL},
};

// ------------------------------------------------------------------ per-skd bone chain masks (from the file)

#define LIMB_MAX_SKD   96
#define LIMB_MAX_BONES 256

typedef struct {
    skelHeaderGame_t *skel;
    int               numBones;
    byte              chain[LIMB_MAX_BONES]; // cut bits whose chain contains this skd bone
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
                if (!Q_stricmp(names[k], s_cutRoots[c][0]) || (s_cutRoots[c][1] && !Q_stricmp(names[k], s_cutRoots[c][1]))) {
                    e->chain[b] |= (byte)(1 << c);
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
    float          t;    // position along a->b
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
        C[i] = Limb_VertChain(v, sk, mask);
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

int R_LimbMaskFor(const trRefEntity_t *ent)
{
    if (!r_coopLimbTest) {
        r_coopLimbTest = ri.Cvar_Get("r_coopLimbTest", "0", CVAR_CHEAT);
    }
    if (!r_coopLimbTest->integer || !ent->e.tiki || !ent->e.tiki->a || !ent->e.tiki->a->bIsCharacter) {
        return 0;
    }
    if (ent->e.renderfx & (RF_FIRST_PERSON | RF_DEPTHHACK)) {
        return 0;
    }
    return r_coopLimbTest->integer & 0xff;
}

static shader_t *s_capShader;

shader_t *R_LimbCapShader(void)
{
    shader_t *s = LIMB_FIND_SHADER("coop_limbcap");
    s_capShader = (s && !s->defaultShader) ? s : NULL; // front end sets it; the backend only compares
    return s_capShader;
}

qboolean R_LimbIsCapPass(const shader_t *s)
{
    return (qboolean)(s && s == s_capShader);
}

qboolean R_LimbSurfaceHasCap(skelHeaderGame_t *skel, skelSurfaceGame_t *sf, int mask)
{
    limbCut_t *c = Limb_Find(sf, mask);
    Limb_SkdFor(skel); // front end: the .skd read happens here, never on the backend
    // not built yet: say yes so the first frame's cap pass builds it (an empty cap pass emits nothing)
    return (qboolean)(!c || c->numLoops > 0);
}

int R_LimbEmit(skelHeaderGame_t *skel, skelSurfaceGame_t *sf, int mask, qboolean capPass, unsigned int baseVertex,
               unsigned int baseIndex)
{
    limbCut_t *c = Limb_Find(sf, mask);
    int        i, n = 0, l, nv = sf->numVerts;

    if (!c) {
        c = Limb_Build(skel, sf, mask, tess.xyz[baseVertex]);
    }
    if (!c->cut) {
        if (capPass) {
            return 0;
        }
        for (i = 0; i < sf->numTriangles * 3; i++) {
            tess.indexes[baseIndex + i] = baseVertex + sf->pTriangles[i];
        }
        return sf->numTriangles * 3;
    }
    if (!capPass) {
        unsigned int first = tess.numVertexes;
        if (first + c->numSplits >= SHADER_MAX_VERTEXES || baseIndex + c->numIdx >= SHADER_MAX_INDEXES) {
            return 0;
        }
        for (i = 0; i < c->numSplits; i++) {
            LIMB_LERP_VERT(first + i, baseVertex + c->splits[i].a, baseVertex + c->splits[i].b, c->splits[i].t);
        }
        tess.numVertexes += c->numSplits;
        for (i = 0; i < c->numIdx; i++) {
            int x = c->idx[i];
            tess.indexes[baseIndex + i] = x < nv ? baseVertex + x : first + (x - nv);
        }
        return c->numIdx;
    }

    // cap pass: per loop, the rim (lerped positions) + a centroid apex, with radial UVs
    for (l = 0; l < c->numLoops; l++) {
        int    s0 = c->loopStart[l], cnt = c->loopStart[l + 1] - s0;
        vec3_t cen, nrm, ax, ay;
        int    apex, first;
        float  maxr = 0.0f;
        vec3_t P[256];

        if (cnt > 256 || tess.numVertexes + cnt + 1 >= SHADER_MAX_VERTEXES || baseIndex + n + cnt * 3 >= SHADER_MAX_INDEXES) {
            continue;
        }
        VectorClear(cen);
        for (i = 0; i < cnt; i++) {
            const limbSplit_t *sp = &c->capSplits[c->loopVerts[s0 + i]];
            const float       *pa = tess.xyz[baseVertex + sp->a], *pb = tess.xyz[baseVertex + sp->b];
            P[i][0] = pa[0] + sp->t * (pb[0] - pa[0]);
            P[i][1] = pa[1] + sp->t * (pb[1] - pa[1]);
            P[i][2] = pa[2] + sp->t * (pb[2] - pa[2]);
            VectorAdd(cen, P[i], cen);
        }
        VectorScale(cen, 1.0f / cnt, cen);
        VectorClear(nrm);
        for (i = 0; i < cnt; i++) { // Newell, in cap (reversed) order
            const float *p = P[(i + 1) % cnt], *q = P[i];
            nrm[0] += (p[1] - q[1]) * (p[2] + q[2]);
            nrm[1] += (p[2] - q[2]) * (p[0] + q[0]);
            nrm[2] += (p[0] - q[0]) * (p[1] + q[1]);
        }
        if (VectorNormalize(nrm) < 1e-6f) {
            continue;
        }
        PerpendicularVector(ax, nrm);
        CrossProduct(nrm, ax, ay);
        for (i = 0; i < cnt; i++) {
            vec3_t d;
            VectorSubtract(P[i], cen, d);
            maxr = MAX(maxr, VectorLength(d));
        }
        if (maxr < 0.01f) {
            continue;
        }
        first = tess.numVertexes;
        for (i = 0; i < cnt; i++) {
            int    vi = tess.numVertexes++;
            vec3_t d;
            VectorCopy(P[i], tess.xyz[vi]);
            tess.xyz[vi][3] = 1.0f;
            LIMB_SET_NORMAL(vi, nrm);
            VectorSubtract(P[i], cen, d);
            LIMB_SET_TC(vi, 0.5f + 0.5f * DotProduct(d, ax) / maxr, 0.5f + 0.5f * DotProduct(d, ay) / maxr);
        }
        apex = tess.numVertexes++;
        VectorMA(cen, -0.22f * maxr, nrm, cen); // sink the centre into the stump: a wet hollow, not a flat lid
        VectorCopy(cen, tess.xyz[apex]);
        tess.xyz[apex][3] = 1.0f;
        LIMB_SET_NORMAL(apex, nrm);
        LIMB_SET_TC(apex, 0.5f, 0.5f);
        for (i = 0; i < cnt; i++) {
            tess.indexes[baseIndex + n]     = first + (i + 1) % cnt; // the body boundary runs i -> i+1: cap reversed
            tess.indexes[baseIndex + n + 1] = first + i;
            tess.indexes[baseIndex + n + 2] = apex;
            n += 3;
        }
    }
    return n;
}
