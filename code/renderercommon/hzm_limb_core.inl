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

#define LIMB_MAX_CUTS 256

typedef struct {
    skelSurfaceGame_t *sf;
    int                mask;
    int                numTris;
    byte              *keep;      // [numTris]
    int                numKept;
    int                numDropped;
    int                numLoops;
    int               *loopStart; // [numLoops + 1]
    int               *loopVerts; // vertex indices, CCW as seen from the dropped side
    qboolean           built;
} limbCut_t;

static limbCut_t s_cuts[LIMB_MAX_CUTS];
static int       s_cutNext;

static void Limb_FreeCut(limbCut_t *c)
{
    if (c->keep) {
        ri.Free(c->keep);
    }
    if (c->loopStart) {
        ri.Free(c->loopStart);
    }
    if (c->loopVerts) {
        ri.Free(c->loopVerts);
    }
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

// xyz: the surface's skinned positions (stride 4) - only used to weld seam duplicates, so any pose works
static limbCut_t *Limb_Build(skelHeaderGame_t *skel, skelSurfaceGame_t *sf, int mask, const float *xyz)
{
    const limbSkd_t   *sk = Limb_SkdFor(skel);
    limbCut_t         *c;
    const skeletorVertex_t *v;
    int                nv = sf->numVerts, nt = sf->numTriangles;
    int                i, j, k;
    float             *C;
    int               *weld;
    byte              *drop;
    int               *edgeA, *edgeB, *edgeKV, *nextE;
    int                numEdges = 0;
    byte              *used;
    int                cap;

    // evict the slot (ring): a rebuild is deterministic and only costs a few ms
    c = &s_cuts[s_cutNext];
    s_cutNext = (s_cutNext + 1) % LIMB_MAX_CUTS;
    Limb_FreeCut(c);
    c->sf   = sf;
    c->mask = mask;
    c->built = qtrue;
    if (!sk || nv <= 0 || nt <= 0) {
        return c; // keep == NULL: draw unchanged
    }

    C    = (float *)ri.Malloc(nv * sizeof(float));
    weld = (int *)ri.Malloc(nv * sizeof(int));
    v    = sf->pVerts;
    for (i = 0; i < nv; i++) {
        C[i] = Limb_VertChain(v, sk, mask);
        v    = (const skeletorVertex_t *)((const byte *)v + sizeof(skeletorVertex_t)
                                       + sizeof(skeletorMorph_t) * v->numMorphs + sizeof(skelWeight_t) * v->numWeights);
    }
    // weld by position (n^2 over a surface is ~1-5k verts; built once per surface+mask)
    for (i = 0; i < nv; i++) {
        weld[i] = i;
        for (j = 0; j < i; j++) {
            if (weld[j] == j && fabs(xyz[i * 4] - xyz[j * 4]) < 0.01f && fabs(xyz[i * 4 + 1] - xyz[j * 4 + 1]) < 0.01f
                && fabs(xyz[i * 4 + 2] - xyz[j * 4 + 2]) < 0.01f) {
                weld[i] = j;
                break;
            }
        }
    }

    c->numTris = nt;
    c->keep    = (byte *)ri.Malloc(nt);
    drop       = c->keep;
    for (i = 0; i < nt; i++) {
        const skelIndex_t *t = &sf->pTriangles[i * 3];
        qboolean           d = (qboolean)(C[t[0]] > 0.5f || C[t[1]] > 0.5f || C[t[2]] > 0.5f);
        c->keep[i]           = d ? 0 : 1;
        if (d) {
            c->numDropped++;
        } else {
            c->numKept++;
        }
    }
    (void)drop;
    if (!c->numDropped || !c->numKept) { // untouched, or wholly on the limb (a glove/hand surface): no rim
        ri.Free(weld);
        ri.Free(C);
        return c;
    }

    // rim edges: a kept triangle's edge whose welded twin belongs to a dropped triangle. Only edges whose two
    // welded ends both touch a dropped triangle can qualify, which keeps the scan to the cut's own ring.
    {
        byte *nearV = (byte *)ri.Malloc(nv);
        memset(nearV, 0, nv);
        for (i = 0; i < nt; i++) {
            if (!c->keep[i]) {
                for (k = 0; k < 3; k++) {
                    nearV[weld[sf->pTriangles[i * 3 + k]]] = 1;
                }
            }
        }
        for (i = 0; i < nv; i++) {
            C[i] = nearV[weld[i]] ? 1.0f : 0.0f; // C is reused as the "nearV the cut" flag from here on
        }
        ri.Free(nearV);
    }
    cap    = c->numKept * 3;
    edgeA  = (int *)ri.Malloc((cap + 1) * sizeof(int) * 4); // never Malloc(0): Z_TagMalloc errors out
    edgeB  = edgeA + cap;
    edgeKV = edgeB + cap;
    nextE  = edgeKV + cap;
    for (i = 0; i < nt; i++) {
        const skelIndex_t *t = &sf->pTriangles[i * 3];
        if (!c->keep[i]) {
            continue;
        }
        for (k = 0; k < 3; k++) {
            int a = weld[t[k]], b = weld[t[(k + 1) % 3]];
            int hasDrop = 0, hasKeep = 0, m;
            if (C[t[k]] == 0.0f || C[t[(k + 1) % 3]] == 0.0f) {
                continue;
            }
            for (m = 0; m < nt && !(hasDrop && hasKeep); m++) {
                const skelIndex_t *u = &sf->pTriangles[m * 3];
                int                q;
                if (m == i) {
                    continue;
                }
                for (q = 0; q < 3; q++) {
                    if (weld[u[q]] == b && weld[u[(q + 1) % 3]] == a) {
                        if (c->keep[m]) {
                            hasKeep = 1;
                        } else {
                            hasDrop = 1;
                        }
                    }
                }
            }
            if (hasDrop && !hasKeep) {
                edgeA[numEdges]  = a;
                edgeB[numEdges]  = b;
                edgeKV[numEdges] = t[k]; // a real vertex at welded a
                numEdges++;
            }
        }
    }

    // chain into loops: the cap walks the rim reversed (b -> a) so it faces away from the kept skin
    c->loopStart = (int *)ri.Malloc((numEdges + 1) * sizeof(int));
    c->loopVerts = (int *)ri.Malloc((numEdges + 1) * sizeof(int));
    used         = (byte *)ri.Malloc(numEdges + 1);
    memset(used, 0, numEdges + 1);
    for (i = 0; i < numEdges; i++) {
        nextE[i] = -1;
        for (j = 0; j < numEdges; j++) {
            if (!used[j] && j != i && edgeA[j] == edgeB[i]) {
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
                used[e]                  = 1;
                c->loopVerts[nvLoop++]   = edgeKV[e];
                n++;
                e = nextE[e];
            }
            if (e == i && n >= 3) { // closed loop
                c->loopStart[nl++] = start;
            } else {
                nvLoop = start; // open chain (mesh seam / bad topology): no cap, never a stray fan
            }
        }
        c->loopStart[nl] = nvLoop;
        c->numLoops      = nl;
    }

    ri.Free(used);
    ri.Free(edgeA);
    ri.Free(weld);
    ri.Free(C);
    return c;
}

static limbCut_t *Limb_Find(skelSurfaceGame_t *sf, int mask)
{
    int i;
    for (i = 0; i < LIMB_MAX_CUTS; i++) {
        if (s_cuts[i].built && s_cuts[i].sf == sf && s_cuts[i].mask == mask
            && (!s_cuts[i].keep || s_cuts[i].numTris == sf->numTriangles)) {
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
    int        i, n = 0, l;

    if (!c) {
        c = Limb_Build(skel, sf, mask, tess.xyz[baseVertex]);
    }
    if (!c->keep) {
        if (capPass) {
            return 0;
        }
        for (i = 0; i < sf->numTriangles * 3; i++) {
            tess.indexes[baseIndex + i] = baseVertex + sf->pTriangles[i];
        }
        return sf->numTriangles * 3;
    }
    if (!capPass) {
        for (i = 0; i < sf->numTriangles; i++) {
            if (c->keep[i]) {
                tess.indexes[baseIndex + n]     = baseVertex + sf->pTriangles[i * 3];
                tess.indexes[baseIndex + n + 1] = baseVertex + sf->pTriangles[i * 3 + 1];
                tess.indexes[baseIndex + n + 2] = baseVertex + sf->pTriangles[i * 3 + 2];
                n += 3;
            }
        }
        return n;
    }

    // cap pass: per loop, copies of the rim vertices + an apex, appended after the skinned block
    for (l = 0; l < c->numLoops; l++) {
        int    s0 = c->loopStart[l], cnt = c->loopStart[l + 1] - s0;
        vec3_t cen, nrm, ax, ay;
        int    apex, first;
        float  maxr = 0.0f;

        if (tess.numVertexes + cnt + 1 >= SHADER_MAX_VERTEXES || baseIndex + n + cnt * 3 >= SHADER_MAX_INDEXES) {
            break;
        }
        VectorClear(cen);
        VectorClear(nrm);
        for (i = 0; i < cnt; i++) {
            const float *p = tess.xyz[baseVertex + c->loopVerts[s0 + i]];
            const float *q = tess.xyz[baseVertex + c->loopVerts[s0 + (i + 1) % cnt]];
            VectorAdd(cen, p, cen);
            nrm[0] += (p[1] - q[1]) * (p[2] + q[2]); // Newell
            nrm[1] += (p[2] - q[2]) * (p[0] + q[0]);
            nrm[2] += (p[0] - q[0]) * (p[1] + q[1]);
        }
        VectorScale(cen, 1.0f / cnt, cen);
        if (VectorNormalize(nrm) < 1e-6f) {
            continue;
        }
        PerpendicularVector(ax, nrm);
        CrossProduct(nrm, ax, ay);
        for (i = 0; i < cnt; i++) {
            vec3_t d;
            VectorSubtract(tess.xyz[baseVertex + c->loopVerts[s0 + i]], cen, d);
            maxr = MAX(maxr, VectorLength(d));
        }
        if (maxr < 0.01f) {
            continue;
        }
        first = tess.numVertexes;
        for (i = 0; i < cnt; i++) {
            int    vi = tess.numVertexes++;
            vec3_t d;
            VectorCopy(tess.xyz[baseVertex + c->loopVerts[s0 + i]], tess.xyz[vi]);
            tess.xyz[vi][3] = 1.0f;
            LIMB_SET_NORMAL(vi, nrm);
            VectorSubtract(tess.xyz[vi], cen, d);
            LIMB_SET_TC(vi, 0.5f + 0.5f * DotProduct(d, ax) / maxr, 0.5f + 0.5f * DotProduct(d, ay) / maxr);
        }
        apex = tess.numVertexes++;
        VectorCopy(cen, tess.xyz[apex]);
        tess.xyz[apex][3] = 1.0f;
        LIMB_SET_NORMAL(apex, nrm);
        LIMB_SET_TC(apex, 0.5f, 0.5f);
        for (i = 0; i < cnt; i++) {
            // rim edge a->b on the kept side; the cap runs b->a
            tess.indexes[baseIndex + n]     = first + (i + 1) % cnt;
            tess.indexes[baseIndex + n + 1] = first + i;
            tess.indexes[baseIndex + n + 2] = apex;
            n += 3;
        }
    }
    return n;
}
