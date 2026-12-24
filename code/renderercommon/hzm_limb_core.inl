// HZM coop dismember C0 - shared core of tr_hzm_limb.cpp (gl1 + gl2). Included by each renderer's wrapper,
// which provides tr_local.h and the LIMB_* tess accessors. Not compiled on its own.

static cvar_t *r_coopLimbTest = NULL;

#define LIMB_NUM_CUTS 14 // 0-7 shoulder/elbow/hip/knee (s.surfaces[31]), 8-11 wrists/ankles (s.surfaces[30] bits 4-7),
                         // 12 the waist (C3: s.surfaces[30] bit 2 on a body), 13 the neck (s.surfaces[30] bit 3 on a body)
#define LIMB_CUTBITS  0x3fff
#define LIMB_WAIST    12
#define LIMB_NECK     13 // [C3 decap, user 2026-12-18 "heads look disfigured"] Bip01 Head and everything on it
#define LIMB_KEEP     0x40000000 // mask flag: draw ONLY cut (mask >> 16) & 0xf minus the low bits (a flying piece)
#define LIMB_JAW      0x10000000 // [gore109 coop_headDamage] the severed head's jaw is smashed (crater byte zone 63)
#define LIMB_JAW_ZONE 63
// [goreface, user 2026-12-22 "obliterates their face (you can see jawbone, brains, etc.)"] a head stage: one byte of
// s.surfaces[25..29], zones 57-62, read on a body and on a severed head. Those zones were never used and an older client
// skips them. The code is (zone - 57) * 4 + size: 0 = the face destroyed; else 1 + place * 3 + depth, place 0 jaw,
// 1 left cheek, 2 right cheek, 3 brow, 4 crown, 5 back of the skull; depth 0 skin torn, 1 bone showing, 2 broken open.
// code 19 = the face destroyed, mirrored: the skull is open on his right instead of his left (the server picks the side
// that was hit). 20-23 are free.
#define LIMB_FACE      0x08000000
#define LIMB_FACE_ZONE 57
#define LIMB_FACE_ZEND 62
#define LIMB_FACE_CODE(b) ((((b) & 63) - LIMB_FACE_ZONE) * 4 + (((b) >> 6) & 3))
#define LIMB_FACE_MIRR 253 // code 19: zone 61, size 3
#define LIMB_FACE_ALL(b)  ((b) == LIMB_FACE_ZONE || (b) == LIMB_FACE_MIRR)
#define LIMB_IS_FACE(b)   (((b) & 63) >= LIMB_FACE_ZONE && ((b) & 63) <= LIMB_FACE_ZEND)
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
    {"Bip01 Spine1", NULL}, // NOT Bip01 Spine: in these rigs the thighs hang off Bip01 Spine (wehrmacht_nohead.skd)
    {"Bip01 Head", NULL},   // the neck: every head .skd carries Bip01 Neck + Bip01 Head, the cut runs where they meet
};
// [C3] a part skd (the head, hands) has its own bones only; its root's parent names where it hangs on the body. Over
// the waist: any of these, or any arm / hand chain.
static const char *const s_waistParents[] = {"Bip01 Spine1", "Bip01 Spine2", "Bip01 Spine3", "Bip01 Neck",
                                             "Bip01 Head",  "Bip01 L Clavicle", "Bip01 R Clavicle", NULL};

// ------------------------------------------------------------------ per-skd bone chain masks (from the file)

#define LIMB_MAX_SKD   96
#define LIMB_MAX_BONES 256

typedef struct {
    skelHeaderGame_t *skel;
    int               numBones;
    unsigned short    chain[LIMB_MAX_BONES]; // cut bits whose chain contains this skd bone
    short             zb[14], zc[14];        // C2 craters: the zone bones / their child joints (-1 = not in this skd)
    short             jawBone;               // [gore109] the JAW_open morph target (a pseudo-bone of a head skd), -1 = none
    unsigned short    zmem[LIMB_MAX_BONES];  // C2 craters: zone bits whose limb this bone belongs to
    qboolean          ok;
} limbSkd_t;

static limbSkd_t s_skd[LIMB_MAX_SKD];
static int       s_skdNext;

static void Limb_SkdZones(limbSkd_t *e, char names[][32]);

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
            if (parent[k] < 0) {
                int w;
                for (w = 0; s_waistParents[w]; w++) {
                    if (!Q_stricmp(parents[k], s_waistParents[w])) {
                        e->chain[b] |= (unsigned short)(1 << LIMB_WAIST);
                    }
                }
            }
        }
        if (e->chain[b] & (1 | 2 | 4 | 8 | 256 | 512)) {
            e->chain[b] |= (unsigned short)(1 << LIMB_WAIST); // the arms and hands ride the torso
        }
    }
    Limb_SkdZones(e, names);
    e->jawBone = -1;
    // [gore109, run hd2: every mesh had jawBone -1] the face morphs are not bones: they are the skd's own morph-target
    // list (skelHeaderGame_t pMorphTargets, packed NUL-terminated names), and a vertex morph's morphIndex indexes it
    if (skel->pMorphTargets && skel->numMorphTargets > 0) {
        const char *mt = skel->pMorphTargets;
        for (b = 0; b < skel->numMorphTargets; b++) {
            if (!Q_stricmpn(mt, "JAW_open", 8)) {
                e->jawBone = (short)b;
                break;
            }
            mt += strlen(mt) + 1;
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
    unsigned short c;    // C2: a crater's derived vertex blends a third real vertex of the same triangle:
    float          u;    //     pos = a + t (b - a) + u (c - a); a limb split has u = 0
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
    // C2 craters (mask & LIMB_CHUNK)
    byte               chunk[5];   // the crater bytes it was built for (part of the cache key)
    float             *splitA;     // [numSplits] blood-band alpha of each split (NULL: 1, every split on the rim)
    int                numCEdges;
    int               *cEdge;      // [numCEdges * 3] split a, split b (<= -2: real vertex -2 - v), slot | 0x100 border
    struct {
        int    zb, full, face;           // zone bone (skd index, -1 empty), 1 = this surface is the bowl's floor
        int    zi, size;           // zone index (s_zbName), 0 small .. 2 large
        vec3_t c, o0;              // bone frame: the centre on the skin, the axis point
        float  r;
    } crz[5];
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
    if (c->splitA) ri.Free(c->splitA);
    if (c->cEdge) ri.Free(c->cEdge);
    memset(c, 0, sizeof(*c));
}

static void Limb_FaceFree(void);

void R_LimbShutdown(void)
{
    int i;
    Limb_FaceFree();
    for (i = 0; i < LIMB_MAX_CUTS; i++) {
        Limb_FreeCut(&s_cuts[i]);
    }
    memset(s_skd, 0, sizeof(s_skd));
    s_skdNext = 0;
}

int R_LimbHeadBone(skelHeaderGame_t *skel)
{
    const limbSkd_t *sk = skel ? Limb_SkdFor(skel) : NULL;

    return sk ? sk->zb[13] : -1;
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
    list[*n].c       = (unsigned short)a;
    list[*n].u       = 0.0f;
    return (*n)++;
}

// ------------------------------------------------------------------ C2 craters (s.surfaces[25..29])
//
// A crater is the C = 0.5 isoline of an ellipsoid field in a BONE frame - the same isoline rule as a limb cut, with
// C(v) = max(chain weight, 1 - q/2), q = ((x - cx) / ra)^2 + |(y, z) - (cy, cz)|^2 / r^2 in the zone bone's frame.
// Offline proof: H:/hzm_work/dismember/c2/crater_proto.py (closeup_set6/c2_offline_closeups_pass.png, 3 rigs).
// One byte per crater: bits 0-5 zone = 1 + bone * 4 + side (bone = s_zbName index; side 0..3 = +y, +z, -y, -z of
// the bone frame), bits 6-7 size (small / medium / large). Built once per (surface, mask, bytes):
//   - the PLAN (per skd + bytes): every surface skinned with this frame's bones; per crater the bone-frame centre on
//     the skin (a ray from the limb's real cross-section centre out along the side, first layer group), its radius
//     (scaled to the limb's thickness), the FLOOR surface (the one the ray hit: only it fans to a bowl apex) and the
//     GEAR set (small surfaces in front of the skin: belts, pouches - left whole, they span the wound);
//   - the surface: triangles near a crater refined (red-green, crack-free, <= LIMB_MAX_DERIVED new vertices), then
//     the shared isoline clip. A derived vertex blends up to 3 real vertices of ONE original triangle, so it skins
//     exactly in any pose (linear skinning), like a limb split.
// Cap pass: per crater rim edge a wall (rim -> a ring 0.3 r in, 28% toward the axis), and on the floor surface a fan
// to an apex 0.75 r deep. The crater frame follows the zone bone every frame.

#define LIMB_CHUNK       0x20000000 // mask flag: the entity carries crater bytes (s_chunk)
#define LIMB_NUM_CH      5
#define LIMB_NUM_ZB      14 // [gore109] 13 = Bip01 Head (the severed head only: coop_headDamage)
#define LIMB_MAX_DERIVED 2000
#define LIMB_MAX_PLAN    32

static byte s_chunk[LIMB_NUM_CH]; // the current entity's crater bytes, set by R_LimbMaskFor
// [dismember-79] the one .skd of the current entity that takes craters: its body mesh (the most vertices). A gear /
// pack .skd planned its own crater from its own ray (Heer mess kit: R 12.6 against the body's 10.9) and capped a red
// bowl in the kit, standing out past the body. Gear meshes stay whole.
static skelHeaderGame_t *s_chunkBody;
static const dtiki_t    *s_lastChunkTiki; // the tiki s_chunkBody was picked for (a severed head picks its head .skd)

static const byte *s_key = s_chunk; // the crater bytes the current MESH is cut by: the entity's, or the head stage's own
static byte        s_faceKey[LIMB_NUM_CH]; // the current entity's head stages, set by R_LimbMaskFor

// one more head stage of the current entity; a destroyed face stands for all of them
static void Limb_FaceKeyAdd(int b)
{
    int k;
    if (LIMB_FACE_ALL(b)) {
        if (!LIMB_FACE_ALL(s_faceKey[0])) {
            memset(s_faceKey, 0, sizeof(s_faceKey));
            s_faceKey[0] = (byte)b;
        }
        return;
    }
    for (k = 0; k < LIMB_NUM_CH && s_faceKey[k]; k++) {
        if (LIMB_FACE_ALL(s_faceKey[k]) || s_faceKey[k] == (byte)b) {
            return;
        }
    }
    if (k < LIMB_NUM_CH && LIMB_FACE_CODE(b) <= 18) {
        s_faceKey[k] = (byte)b;
    }
}
static qboolean    Limb_IsFaceMesh(const skelHeaderGame_t *skel);

static int Limb_ChunkMask(const skelHeaderGame_t *skel, int mask)
{
    s_key = s_chunk;
    if (mask & LIMB_FACE) {
        if (Limb_IsFaceMesh(skel)) {
            s_key = s_faceKey;
            return (mask | LIMB_CHUNK) & ~LIMB_JAW;
        }
        mask &= ~LIMB_FACE;
    }
    return (skel == s_chunkBody) ? mask : (mask & ~LIMB_CHUNK);
}

static const char *const s_zbName[LIMB_NUM_ZB] = {
    "Bip01 Pelvis", "Bip01 Spine", "Bip01 Spine1", "Bip01 Spine2", "Bip01 R UpperArm", "Bip01 R Forearm",
    "Bip01 L UpperArm", "Bip01 L Forearm", "Bip01 R Thigh", "Bip01 R Calf", "Bip01 L Thigh", "Bip01 L Calf", "Bip01 Neck",
    "Bip01 Head"};
static const char *const s_zbChild[LIMB_NUM_ZB] = {
    "Bip01 Spine", "Bip01 Spine1", "Bip01 Spine2", "Bip01 Neck", "Bip01 R Forearm", "Bip01 R Hand",
    "Bip01 L Forearm", "Bip01 L Hand", "Bip01 R Calf", "Bip01 R Foot", "Bip01 L Calf", "Bip01 L Foot", "Bip01 Head",
    "-"}; // the head has no child joint: its crater height comes from the head's own vertices (Limb_PlanFor)
// the bones whose vertices a crater on the zone bone may cut - a fixed table: the helper hierarchy is irregular
// (helper Relbow hangs under helper Lshoulder02 under helper Rshoulder), and "shares vertices" pulled the spine into
// the Frontline arm (offline v14). NULL row = the torso set.
static const char *const s_zbTorso[] = {"Bip01 Pelvis", "Bip01 Spine", "Bip01 Spine1", "Bip01 Spine2", "Bip01 Neck",
                                        "Bip01 R Clavicle", "Bip01 L Clavicle", "helper Rshoulder", "helper Lshoulder",
                                        "helper Rhip", "helper Rhip01", "helper Lhip", "helper Lhip01", NULL};
static const char *const s_zbLimb[LIMB_NUM_ZB][5] = {
    {NULL}, {NULL}, {NULL}, {NULL},
    {"Bip01 R UpperArm", "helper Rshoulder", "helper Lshoulder02", "helper Relbow", NULL},
    {"Bip01 R Forearm", "helper Relbow", NULL},
    {"Bip01 L UpperArm", "helper Lshoulder", "helper Lshoulder01", "helper Lelbow", NULL},
    {"Bip01 L Forearm", "helper Lelbow", NULL},
    {"Bip01 R Thigh", "helper Rknee", "helper Rhip", "helper Rhip01", NULL},
    {"Bip01 R Calf", "helper Rknee", "helper Rankle", NULL},
    {"Bip01 L Thigh", "helper Lknee", "helper Lhip", "helper Lhip01", NULL},
    {"Bip01 L Calf", "helper Lknee", "helper Lankle", NULL},
    {NULL},
    {"Bip01 Head", NULL}};
static const float s_chSize[3] = {7.0f, 10.0f, 14.0f}; // raw skeletor units
static const float s_chFrac[3] = {0.5f, 0.65f, 0.8f};  // ... capped at this fraction of the limb's own radius

typedef struct {
    float  M[3][3];
    vec3_t off;
    float  s;
    int    ok;
} limbBone_t;

static qboolean Limb_Bone(skelHeaderGame_t *skel, int b, limbBone_t *o)
{
    trRefEntity_t   *ent = backEnd.currentEntity;
    dtiki_t         *tiki;
    skelBoneCache_t *bc;
    int              ch, i, j;

    o->ok = 0;
    if (!ent || !ent->e.tiki || b < 0 || b >= skel->numBones) {
        return qfalse;
    }
    tiki = ent->e.tiki;
    ch   = ri.TIKI_GetLocalChannel(tiki, skel->pBones[b].channel);
    if (ch < 0) {
        return qfalse;
    }
    bc = &TIKI_Skel_Bones[ent->e.bonestart + ch];
    for (i = 0; i < 3; i++) {
        for (j = 0; j < 3; j++) {
            o->M[i][j] = bc->matrix[i][j];
        }
        o->off[i] = bc->offset[i];
    }
    o->s  = tiki->load_scale * (ent->e.scale > 0.0f ? ent->e.scale : 1.0f);
    o->ok = 1;
    return qtrue;
}

static void Limb_ToLocal(const limbBone_t *B, const float *p, float *loc)
{
    vec3_t q;
    int    i;
    for (i = 0; i < 3; i++) {
        q[i] = p[i] / B->s - B->off[i];
    }
    for (i = 0; i < 3; i++) {
        loc[i] = q[0] * B->M[i][0] + q[1] * B->M[i][1] + q[2] * B->M[i][2];
    }
}

static void Limb_ToModel(const limbBone_t *B, const float *loc, float *p)
{
    int j;
    for (j = 0; j < 3; j++) {
        p[j] = B->s * (loc[0] * B->M[0][j] + loc[1] * B->M[1][j] + loc[2] * B->M[2][j] + B->off[j]);
    }
}

static const skelWeight_t *Limb_Weights(const skeletorVertex_t *v)
{
    return (const skelWeight_t *)((const byte *)v + sizeof(skeletorVertex_t) + sizeof(skeletorMorph_t) * v->numMorphs);
}

static const skeletorVertex_t *Limb_NextVert(const skeletorVertex_t *v)
{
    return (const skeletorVertex_t *)((const byte *)v + sizeof(skeletorVertex_t) + sizeof(skeletorMorph_t) * v->numMorphs
                                      + sizeof(skelWeight_t) * v->numWeights);
}

// a vertex is on zone z's limb: a weight >= 0.05 on a member bone
static qboolean Limb_VertMember(const skeletorVertex_t *v, const limbSkd_t *sk, int z)
{
    const skelWeight_t *w = Limb_Weights(v);
    int                 k;
    for (k = 0; k < v->numWeights; k++, w++) {
        if (w->boneIndex >= 0 && w->boneIndex < sk->numBones && (sk->zmem[w->boneIndex] & (1 << z)) && w->boneWeight >= 0.05f) {
            return qtrue;
        }
    }
    return qfalse;
}

// Ericson 5.1.5 - closest point on triangle abc to p
static void Limb_ClosestOnTri(const float *p, const float *a, const float *b, const float *c, float *out)
{
    vec3_t ab, ac, ap, bp, cp;
    float  d1, d2, d3, d4, d5, d6, va, vb, vc, den, v, w;
    VectorSubtract(b, a, ab);
    VectorSubtract(c, a, ac);
    VectorSubtract(p, a, ap);
    d1 = DotProduct(ab, ap);
    d2 = DotProduct(ac, ap);
    if (d1 <= 0 && d2 <= 0) { VectorCopy(a, out); return; }
    VectorSubtract(p, b, bp);
    d3 = DotProduct(ab, bp);
    d4 = DotProduct(ac, bp);
    if (d3 >= 0 && d4 <= d3) { VectorCopy(b, out); return; }
    vc = d1 * d4 - d3 * d2;
    if (vc <= 0 && d1 >= 0 && d3 <= 0) { v = d1 / (d1 - d3); VectorMA(a, v, ab, out); return; }
    VectorSubtract(p, c, cp);
    d5 = DotProduct(ab, cp);
    d6 = DotProduct(ac, cp);
    if (d6 >= 0 && d5 <= d6) { VectorCopy(c, out); return; }
    vb = d5 * d2 - d1 * d6;
    if (vb <= 0 && d2 >= 0 && d6 <= 0) { w = d2 / (d2 - d6); VectorMA(a, w, ac, out); return; }
    va = d3 * d6 - d5 * d4;
    if (va <= 0 && (d4 - d3) >= 0 && (d5 - d6) >= 0) {
        vec3_t bc;
        w = (d4 - d3) / ((d4 - d3) + (d5 - d6));
        VectorSubtract(c, b, bc);
        VectorMA(b, w, bc, out);
        return;
    }
    den = 1.0f / (va + vb + vc);
    v   = vb * den;
    w   = vc * den;
    VectorMA(a, v, ab, out);
    VectorMA(out, w, ac, out);
}

typedef struct {
    int                zb, side, size, zi;
    vec3_t             c, o0; // bone frame: the centre on the skin, and the limb's cross-section centre (the axis point)
    float              ra, r;
    skelSurfaceGame_t *floorSf;
    unsigned int       gear[4]; // by surface index
} limbCrater_t;

typedef struct {
    skelHeaderGame_t *skel;
    int               numBones;
    byte              key[LIMB_NUM_CH];
    limbCrater_t      z[LIMB_NUM_CH]; // zb < 0: empty slot
} limbPlan_t;

static limbPlan_t s_plan[LIMB_MAX_PLAN];
static int        s_planNext;

static int Limb_SurfIndex(skelHeaderGame_t *skel, skelSurfaceGame_t *sf)
{
    skelSurfaceGame_t *s = skel->pSurfaces;
    int                i;
    for (i = 0; s && i < skel->numSurfaces; i++, s = s->pNext) {
        if (s == sf) {
            return i;
        }
    }
    return -1;
}

// [gore109] r_coopLimbDbg 1: head-damage trace (plan, jaw, mask), throttled
static cvar_t *r_coopLimbDbg = NULL;
static int     s_limbDbgT    = 0;
static int Limb_Dbg(void)
{
    if (!r_coopLimbDbg) {
        r_coopLimbDbg = ri.Cvar_Get("r_coopLimbDbg", "0", 0);
    }
    return r_coopLimbDbg->integer;
}

// ---- the head stage "face destroyed": the hole in the skin and the wound core behind it
//
// The core (hzm_headgore_mesh.inl: broken skull rim, brain, cheek and palate, both tooth rows, the hanging lower jaw) was
// made for one reference head. Every other head gets it FITTED: the distance from the head's middle to its skin is
// measured by direction on the head's own triangles, and each core vertex is moved in or out by the ratio to the
// reference - so the core lies the same depth under any skin and never comes through a cheek. The hole in the skin is three
// craters (the C2 clip: refined, torn, lipped) that follow the same fit. Bind data only: exact in every pose.
#include "hzm_headgore_mesh.inl"

#define FACE_MAX_FIT 16
typedef struct {
    const skelHeaderGame_t *skel;
    int                     numBones, numVerts;
    qboolean                face;
    float                   k[FACE_RT][FACE_RP];  // this head's skin distance / the reference's, smoothed
    float                   rad[FACE_RT][FACE_RP]; // this head's skin distance (0 = open: the neck)
    float                  *xyz, *nrm;            // the fitted core, head bone frame: FACE_NV as made, then FACE_NV mirrored
} limbFace_t;

static limbFace_t         s_face[FACE_MAX_FIT];
static int                s_faceNext;
static const float        s_faceMid[3] = {9.0f, 2.5f, 0.0f};
static const struct {
    float c[3], o0[3], ra, r;
} s_faceHole[3] = {
    {{9.2f, 12.0f, 0.8f}, {9.2f, 3.0f, 0.4f}, 6.4f, 5.6f}, // the face: brow to upper lip, one eye with it
    {{17.6f, 3.2f, 5.0f}, {10.0f, 1.0f, 0.5f}, 7.0f, 9.2f}, // the vault on that side: gone, the outline of the skull with it
    {{2.4f, 10.6f, 0.6f}, {4.0f, 2.5f, 0.3f}, 3.6f, 4.9f}, // the mouth and the chin
};

static float Limb_FaceAt(const float t[FACE_RT][FACE_RP], const float *p)
{
    float d[3], len, th, ph, ft, fp;
    int   t0, t1, p0, p1, i;

    for (i = 0; i < 3; i++) d[i] = p[i] - s_faceMid[i];
    len = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (len < 1e-4f) {
        return t[FACE_RT / 2][0];
    }
    d[0] /= len;
    th = acosf(d[0] < -1.0f ? -1.0f : (d[0] > 1.0f ? 1.0f : d[0])) / (float)M_PI * FACE_RT - 0.5f;
    ph = atan2f(d[2], d[1]) / (2.0f * (float)M_PI) * FACE_RP;
    if (ph < 0.0f) ph += FACE_RP;
    th = th < 0.0f ? 0.0f : (th > FACE_RT - 1.0f ? FACE_RT - 1.0f : th);
    t0 = (int)th;
    p0 = (int)ph;
    ft = th - t0;
    fp = ph - p0;
    t1 = t0 + 1 < FACE_RT ? t0 + 1 : t0;
    p0 %= FACE_RP;
    p1 = (p0 + 1) % FACE_RP;
    return (t[t0][p0] * (1 - fp) + t[t0][p1] * fp) * (1 - ft) + (t[t1][p0] * (1 - fp) + t[t1][p1] * fp) * ft;
}

static void Limb_FaceMove(const limbFace_t *f, const float *p, float *o)
{
    float k = Limb_FaceAt(f->k, p);
    int   i;
    for (i = 0; i < 3; i++) o[i] = s_faceMid[i] + (p[i] - s_faceMid[i]) * k;
}

static const limbFace_t *Limb_FaceFor(const skelHeaderGame_t *skel)
{
    const limbSkd_t   *sk;
    limbFace_t        *f;
    skelSurfaceGame_t *s;
    int                i, j, k, nv = 0, nMouth = 0, nBrow = 0, head, nT = 0, mx = 0;
    float             *P, *tri;

    for (i = 0, s = skel->pSurfaces; s && i < skel->numSurfaces; i++, s = s->pNext) {
        nv += s->numVerts;
        mx += s->numTriangles;
    }
    for (i = 0; i < FACE_MAX_FIT; i++) {
        if (s_face[i].skel == skel && s_face[i].numBones == skel->numBones && s_face[i].numVerts == nv) {
            return &s_face[i];
        }
    }
    f          = &s_face[s_faceNext];
    s_faceNext = (s_faceNext + 1) % FACE_MAX_FIT;
    if (f->xyz) ri.Free(f->xyz);
    if (f->nrm) ri.Free(f->nrm);
    memset(f, 0, sizeof(*f));
    f->skel     = skel;
    f->numBones = skel->numBones;
    f->numVerts = nv;
    sk          = Limb_SkdFor((skelHeaderGame_t *)skel);
    head        = sk ? sk->zb[13] : -1;
    if (head < 0 || mx <= 0) {
        return f; // no head bone: never a face
    }

    // the triangles that hang on the head bone, in its frame
    tri = (float *)ri.Malloc(mx * 9 * sizeof(float));
    for (i = 0, s = skel->pSurfaces; s && i < skel->numSurfaces; i++, s = s->pNext) {
        const skeletorVertex_t *v = s->pVerts;

        P = (float *)ri.Malloc((s->numVerts + 1) * 4 * sizeof(float));
        for (j = 0; j < s->numVerts; j++, v = Limb_NextVert(v)) {
            const skelWeight_t *w = Limb_Weights(v);

            P[j * 4 + 3] = 0.0f;
            for (k = 0; k < v->numWeights; k++, w++) {
                if (w->boneIndex == head && w->boneWeight >= 0.5f) {
                    VectorCopy(w->offset, &P[j * 4]);
                    P[j * 4 + 3] = 1.0f;
                    if (w->offset[1] > 8.0f && fabsf(w->offset[2]) < 5.0f) {
                        nMouth += w->offset[0] > 1.0f && w->offset[0] < 8.0f;
                        nBrow += w->offset[0] >= 8.0f && w->offset[0] < 14.0f;
                    }
                }
            }
        }
        for (j = 0; j < s->numTriangles; j++) {
            const skelIndex_t *t = &s->pTriangles[j * 3];
            if (P[t[0] * 4 + 3] > 0.0f && P[t[1] * 4 + 3] > 0.0f && P[t[2] * 4 + 3] > 0.0f) {
                for (k = 0; k < 3; k++) VectorCopy(&P[t[k] * 4], &tri[nT * 9 + k * 3]);
                nT++;
            }
        }
        ri.Free(P);
    }
    // a face has a mouth AND a nose and brow in front of the bone; a helmet, a cap or a hood has neither
    f->face = (qboolean)(nMouth >= 12 && nBrow >= 12 && nT >= 60);
    if (Limb_Dbg()) {
        ri.Printf(PRINT_ALL, "^~^~^ FACEFIT skel=%p verts=%d head tris=%d mouth=%d brow=%d jaw=%d -> face=%d\n", (const void *)skel, nv,
                  nT, nMouth, nBrow, sk->jawBone, f->face);
    }
    if (f->face) {
        float kk[FACE_RT][FACE_RP], lo = 9.0f, hi = 0.0f;
        int   a, b, pass;

        for (a = 0; a < FACE_RT; a++) {
            float th = (a + 0.5f) / FACE_RT * (float)M_PI;
            for (b = 0; b < FACE_RP; b++) {
                float  ph = (float)b / FACE_RP * 2.0f * (float)M_PI, best = 0.0f;
                vec3_t d;

                VectorSet(d, cosf(th), sinf(th) * cosf(ph), sinf(th) * sinf(ph));
                for (j = 0; j < nT; j++) {
                    const float *A = &tri[j * 9];
                    vec3_t       e1, e2, h, sv, q;
                    float        det, u, v, t;

                    VectorSubtract(A + 3, A, e1);
                    VectorSubtract(A + 6, A, e2);
                    CrossProduct(d, e2, h);
                    det = DotProduct(e1, h);
                    if (fabsf(det) < 1e-7f) continue;
                    det = 1.0f / det;
                    VectorSubtract(s_faceMid, A, sv);
                    u = det * DotProduct(sv, h);
                    if (u < -1e-4f || u > 1.0001f) continue;
                    CrossProduct(sv, e1, q);
                    v = det * DotProduct(d, q);
                    if (v < -1e-4f || u + v > 1.0001f) continue;
                    t = det * DotProduct(e2, q);
                    if (t > best) best = t;
                }
                f->rad[a][b] = best;
                kk[a][b]     = best > 1.0f ? best / (s_faceRef[a * FACE_RP + b] * 0.001f) : 1.0f;
                kk[a][b]     = kk[a][b] < 0.8f ? 0.8f : (kk[a][b] > 1.3f ? 1.3f : kk[a][b]);
                if (a >= FACE_RT * 7 / 10 && kk[a][b] > 1.0f) {
                    kk[a][b] = 1.0f; // down into the neck: never wider than the reference, or the throat comes through it
                }
            }
        }
        for (pass = 0; pass < 2; pass++) { // an ear is not where the reference's is: no spikes
            for (a = 0; a < FACE_RT; a++) {
                for (b = 0; b < FACE_RP; b++) {
                    int a0 = a ? a - 1 : a, a1 = a + 1 < FACE_RT ? a + 1 : a, b0 = (b + FACE_RP - 1) % FACE_RP, b1 = (b + 1) % FACE_RP;
                    f->k[a][b] = 0.4f * kk[a][b] + 0.15f * (kk[a0][b] + kk[a1][b] + kk[a][b0] + kk[a][b1]);
                }
            }
            memcpy(kk, f->k, sizeof(kk));
        }
        f->xyz = (float *)ri.Malloc(2 * FACE_NV * 3 * sizeof(float));
        f->nrm = (float *)ri.Malloc(2 * FACE_NV * 3 * sizeof(float));
        for (i = 0; i < 2 * FACE_NV; i++) {
            vec3_t p;
            float  kv;
            int    v = i % FACE_NV;
            for (k = 0; k < 3; k++) {
                // the mirrored half is fitted to this head's other side: a head need not be the same on both
                float m           = (i >= FACE_NV && k == 2) ? -1.0f : 1.0f;
                p[k]              = m * s_faceXyz[v * 3 + k] / 512.0f;
                f->nrm[i * 3 + k] = m * s_faceNrm[v * 3 + k] / 127.0f;
            }
            Limb_FaceMove(f, p, &f->xyz[i * 3]);
            kv = Limb_FaceAt(f->k, p);
            {
                // the jaws sit a lip's thickness behind the mouth: flush with where the lips were, the teeth stood out
                // of the profile like a stub
                float w = (p[1] - 6.5f) / 2.5f, u = (9.5f - p[0]) / 1.5f;
                w = w < 0.0f ? 0.0f : (w > 1.0f ? 1.0f : w);
                u = u < 0.0f ? 0.0f : (u > 1.0f ? 1.0f : u);
                f->xyz[i * 3 + 1] -= (p[0] > 3.5f ? 1.3f : 0.7f) * w * u;
            }
            lo = MIN(lo, kv);
            hi = MAX(hi, kv);
        }
        if (Limb_Dbg()) {
            ri.Printf(PRINT_ALL, "^~^~^ FACEFIT skel=%p fitted, scale %.2f..%.2f\n", (const void *)skel, lo, hi);
        }
    }
    ri.Free(tri);
    return f;
}

static void Limb_FaceFree(void)
{
    int i;
    for (i = 0; i < FACE_MAX_FIT; i++) {
        if (s_face[i].xyz) ri.Free(s_face[i].xyz);
        if (s_face[i].nrm) ri.Free(s_face[i].nrm);
    }
    memset(s_face, 0, sizeof(s_face));
    s_faceNext = 0;
}

static qboolean Limb_IsFaceMesh(const skelHeaderGame_t *skel)
{
    return Limb_FaceFor(skel)->face;
}

// ---- stages 1-3: a hole at the place that was hit and, behind it, that place's own relief (a polar grid measured from the
// skin inward: raw flesh, the bone with its cracks, or the broken skull and the brain). The grid follows the head's skin
// distance, so it lies the same depth under any skin. The jaw at depth 3 is the core's own hanging jaw.
static void Limb_RelFrame(int place, vec3_t c, vec3_t e1, vec3_t e2, float *side)
{
    int    t = place == 0 ? 0 : (place <= 2 ? 1 : place - 1), i;
    vec3_t u;
    float  d;

    *side = place == 2 ? -1.0f : 1.0f;
    VectorCopy(s_relDir[t], c);
    VectorSet(u, fabsf(c[0]) < 0.8f ? 1.0f : 0.0f, fabsf(c[0]) < 0.8f ? 0.0f : -1.0f, 0.0f);
    d = DotProduct(u, c);
    for (i = 0; i < 3; i++) e1[i] = u[i] - c[i] * d;
    VectorNormalize(e1);
    CrossProduct(c, e1, e2);
}

static float Limb_RelSkin(const limbFace_t *f, const float *dir, float side)
{
    vec3_t p;
    VectorSet(p, s_faceMid[0] + dir[0], s_faceMid[1] + dir[1], s_faceMid[2] + dir[2] * side);
    return Limb_FaceAt(f->rad, p);
}

static void Limb_FacePlan(limbPlan_t *p, const skelHeaderGame_t *skel, const limbSkd_t *sk)
{
    const limbFace_t *f = Limb_FaceFor(skel);
    int               k, i;

    for (k = 0; k < LIMB_NUM_CH && f->face; k++) {
        limbCrater_t *Z    = &p->z[k];
        qboolean      all  = (qboolean)LIMB_FACE_ALL(s_key[0]);
        int           code = all ? 0 : LIMB_FACE_CODE(s_key[k]), h = all ? k : 2;

        if (all ? k >= 3 : !s_key[k]) {
            break;
        }
        Z->zb      = sk->zb[13];
        Z->zi      = 14;
        Z->side    = 0;
        Z->size    = h;
        Z->floorSf = NULL; // no bowl: the core or the relief is what lies behind it
        if (all || code == 3) {
            float  kv, m = s_key[0] == LIMB_FACE_MIRR ? -1.0f : 1.0f;
            vec3_t hc, ho;

            VectorSet(hc, s_faceHole[h].c[0], s_faceHole[h].c[1], s_faceHole[h].c[2] * m);
            VectorSet(ho, s_faceHole[h].o0[0], s_faceHole[h].o0[1], s_faceHole[h].o0[2] * m);
            kv = Limb_FaceAt(f->k, hc);
            Limb_FaceMove(f, hc, Z->c);
            Limb_FaceMove(f, ho, Z->o0);
            Z->ra = s_faceHole[h].ra * kv;
            Z->r  = s_faceHole[h].r * kv;
        } else {
            vec3_t c, e1, e2;
            float  side, rc;

            Limb_RelFrame((code - 1) / 3, c, e1, e2, &side);
            rc = Limb_RelSkin(f, c, side);
            c[2] *= side;
            for (i = 0; i < 3; i++) {
                Z->c[i]  = s_faceMid[i] + c[i] * rc;
                Z->o0[i] = s_faceMid[i] + c[i] * rc * 0.3f;
            }
            Z->ra = Z->r = s_relR[(code - 1) % 3];
            Z->size = 2 + code;
        }
    }
}

// eyeballs, teeth and the mouth's inner box: under the skin AND inside the wound - gone with it
static qboolean Limb_FaceInner(const limbFace_t *f, const limbPlan_t *pl, const float *p)
{
    float    R = Limb_FaceAt(f->rad, p), q, x;
    vec3_t   d;
    int      k;
    qboolean all = (qboolean)LIMB_FACE_ALL(pl->key[0]);

    VectorSubtract(p, s_faceMid, d);
    if (d[1] < 1.5f || R < 1.0f || R - VectorLength(d) < 0.9f) {
        return qfalse;
    }
    for (k = 0; k < LIMB_NUM_CH; k++) {
        const limbCrater_t *Z = &pl->z[k];

        if (Z->zb < 0) {
            continue;
        }
        VectorSubtract(p, Z->c, d);
        x = d[0] / Z->ra;
        q = x * x + (d[1] * d[1] + d[2] * d[2]) / (Z->r * Z->r);
        if (q < (all && p[0] < 7.5f ? 1.9f : (Z->size == 2 ? 1.9f : 1.1f))) {
            return qtrue;
        }
    }
    return qfalse;
}

static const limbPlan_t *Limb_PlanFor(skelHeaderGame_t *skel, const limbSkd_t *sk)
{
    limbPlan_t        *p;
    limbBone_t        *bones;
    float            **P;
    int               *np, i, k, z, ns, b;
    skelSurfaceGame_t *s;
    float              area[128], amax;

    for (i = 0; i < LIMB_MAX_PLAN; i++) {
        if (s_plan[i].skel == skel && s_plan[i].numBones == skel->numBones && !memcmp(s_plan[i].key, s_key, LIMB_NUM_CH)) {
            return &s_plan[i];
        }
    }
    p          = &s_plan[s_planNext];
    s_planNext = (s_planNext + 1) % LIMB_MAX_PLAN;
    memset(p, 0, sizeof(*p));
    p->skel     = skel;
    p->numBones = skel->numBones;
    memcpy(p->key, s_key, LIMB_NUM_CH);
    for (k = 0; k < LIMB_NUM_CH; k++) {
        p->z[k].zb = -1;
    }
    if (s_key == s_faceKey) {
        Limb_FacePlan(p, skel, sk);
        return p;
    }
    ns = skel->numSurfaces;
    if (ns <= 0 || ns > 128) {
        return p;
    }

    // skin every surface of this skd with this frame's bones (no morphs: craters never reach a face)
    bones = (limbBone_t *)ri.Malloc(skel->numBones * sizeof(limbBone_t));
    for (b = 0; b < skel->numBones; b++) {
        Limb_Bone(skel, b, &bones[b]);
    }
    P  = (float **)ri.Malloc(ns * sizeof(float *));
    np = (int *)ri.Malloc(ns * sizeof(int));
    for (i = 0, s = skel->pSurfaces; i < ns && s; i++, s = s->pNext) {
        const skeletorVertex_t *v = s->pVerts;
        int                     j;
        np[i] = s->numVerts;
        P[i]  = (float *)ri.Malloc((s->numVerts + 1) * 3 * sizeof(float));
        for (j = 0; j < s->numVerts; j++, v = Limb_NextVert(v)) {
            const skelWeight_t *w = Limb_Weights(v);
            float              *o = &P[i][j * 3];
            int                 q;
            VectorClear(o);
            for (q = 0; q < v->numWeights; q++, w++) {
                const limbBone_t *B = (w->boneIndex >= 0 && w->boneIndex < skel->numBones) ? &bones[w->boneIndex] : NULL;
                int               a;
                if (!B || !B->ok) {
                    continue;
                }
                for (a = 0; a < 3; a++) {
                    o[a] += (w->offset[0] * B->M[0][a] + w->offset[1] * B->M[1][a] + w->offset[2] * B->M[2][a] + B->off[a])
                          * w->boneWeight;
                }
            }
            VectorScale(o, bones[0].ok ? bones[0].s : 1.0f, o);
        }
        area[i] = 0.0f;
        for (j = 0; j < s->numTriangles; j++) {
            const skelIndex_t *t = &s->pTriangles[j * 3];
            vec3_t             e1, e2, cr;
            VectorSubtract(&P[i][t[1] * 3], &P[i][t[0] * 3], e1);
            VectorSubtract(&P[i][t[2] * 3], &P[i][t[0] * 3], e2);
            CrossProduct(e1, e2, cr);
            area[i] += 0.5f * VectorLength(cr);
        }
    }

    for (k = 0; k < LIMB_NUM_CH; k++) {
        limbCrater_t     *Z  = &p->z[k];
        int               zone = s_key[k] & 63, side, size, zi, nx = 0, nh = 0;
        const limbBone_t *B;
        float             Lb = 20.0f, ac, R, Rm, hits[256], best;
        skelSurfaceGame_t *hitSf[256];
        vec3_t            u, xs;
        qboolean          torso;

        if (!zone || (zone - 1) / 4 >= LIMB_NUM_ZB) {
            continue;
        }
        zi   = (zone - 1) / 4;
        side = (zone - 1) % 4;
        if (zi == 13 && side == 2) {
            // [gore109 dismember-134] the head's side 2 runs out through the crown, where the rim pulls into tall
            // stretched shards at any crater size (QA gal43b at 0.85-1.05 R, gal43g at the plain limb size): a head
            // crater there opens the side of the skull instead
            side = 1;
        }
        if (Limb_Dbg()) {
            ri.Printf(PRINT_ALL, "^~^~^ HDDBG plan skel=%p byte=%d zi=%d side=%d zb=%d ok=%d\n", (void *)skel, s_key[k], zi, side,
                      sk->zb[zi < LIMB_NUM_ZB ? zi : 0], (sk->zb[zi] >= 0 && bones[sk->zb[zi]].ok) ? 1 : 0);
        }
        size = (s_key[k] >> 6) & 3;
        if (size > 2) size = 2;
        if (sk->zb[zi] < 0 || !bones[sk->zb[zi]].ok) {
            continue;
        }
        B     = &bones[sk->zb[zi]];
        torso = (zi < 4 || zi == 12) ? qtrue : qfalse;
        if (sk->zc[zi] >= 0 && bones[sk->zc[zi]].ok) {
            vec3_t cm, cl;
            VectorScale(bones[sk->zc[zi]].off, B->s, cm);
            Limb_ToLocal(B, cm, cl);
            if (cl[0] > 3.0f) {
                Lb = cl[0];
            }
        }
        ac = 0.5f * Lb;
        if (zi == 13) {
            // [gore109 coop_headDamage] the head bone runs up from the neck joint and has no child: the crater sits at
            // 55 % of the head's height (temple / eye level), measured on the skinned head itself
            float mx = 0.0f;
            for (i = 0, s = skel->pSurfaces; i < ns && s; i++, s = s->pNext) {
                const skeletorVertex_t *hv = s->pVerts;
                int                     j;
                for (j = 0; j < s->numVerts; j++, hv = Limb_NextVert(hv)) {
                    vec3_t lc;
                    if (!Limb_VertMember(hv, sk, zi)) continue;
                    Limb_ToLocal(B, &P[i][j * 3], lc);
                    if (lc[0] > mx) mx = lc[0];
                }
            }
            if (mx > 3.0f) {
                ac = 0.55f * mx;
            }
        }
        VectorSet(u, 0.0f, side == 0 ? 1.0f : (side == 2 ? -1.0f : 0.0f), side == 1 ? 1.0f : (side == 3 ? -1.0f : 0.0f));

        // the limb's real cross-section centre at ac (the retail arm's bone runs along the sleeve's inner side: a ray
        // from the bone axis exited in the armpit, offline v15). Torso: the bone axis.
        VectorClear(xs);
        VectorSet(Z->o0, ac, 0.0f, 0.0f);
        amax = 0.0f;
        for (i = 0, s = skel->pSurfaces; i < ns && s; i++, s = s->pNext) {
            const skeletorVertex_t *v   = s->pVerts;
            byte                   *mem = (byte *)ri.Malloc(s->numVerts + 1);
            int                     j, any = 0;
            for (j = 0; j < s->numVerts; j++, v = Limb_NextVert(v)) {
                mem[j] = Limb_VertMember(v, sk, zi);
                any |= mem[j];
            }
            if (any && area[i] > amax) {
                amax = area[i];
            }
            if (!torso) {
                for (j = 0; j < s->numTriangles; j++) {
                    const skelIndex_t *t = &s->pTriangles[j * 3];
                    int                e;
                    if (!(mem[t[0]] && mem[t[1]] && mem[t[2]])) {
                        continue;
                    }
                    for (e = 0; e < 3; e++) {
                        vec3_t la, lb;
                        Limb_ToLocal(B, &P[i][t[e] * 3], la);
                        Limb_ToLocal(B, &P[i][t[(e + 1) % 3] * 3], lb);
                        if ((la[0] - ac) * (lb[0] - ac) < 0.0f) {
                            float f = (ac - la[0]) / (lb[0] - la[0]), y = la[1] + f * (lb[1] - la[1]), zz = la[2] + f * (lb[2] - la[2]);
                            if (y * y + zz * zz < 144.0f) {
                                xs[1] += y;
                                xs[2] += zz;
                                nx++;
                            }
                        }
                    }
                }
            }
            ri.Free(mem);
        }
        if (nx >= 6) {
            Z->o0[1] = xs[1] / nx;
            Z->o0[2] = xs[2] / nx;
        }

        // the ray: Moller-Trumbore against every triangle with a member corner
        for (i = 0, s = skel->pSurfaces; i < ns && s; i++, s = s->pNext) {
            const skeletorVertex_t *v   = s->pVerts;
            byte                   *mem = (byte *)ri.Malloc(s->numVerts + 1);
            int                     j;
            for (j = 0; j < s->numVerts; j++, v = Limb_NextVert(v)) {
                mem[j] = Limb_VertMember(v, sk, zi);
            }
            for (j = 0; j < s->numTriangles && nh < 256; j++) {
                const skelIndex_t *t = &s->pTriangles[j * 3];
                vec3_t             A, Bv, Cv, e1, e2, h, sv, qv;
                float              a, f, uu, vv, tt;
                if (!(mem[t[0]] || mem[t[1]] || mem[t[2]])) {
                    continue;
                }
                Limb_ToLocal(B, &P[i][t[0] * 3], A);
                Limb_ToLocal(B, &P[i][t[1] * 3], Bv);
                Limb_ToLocal(B, &P[i][t[2] * 3], Cv);
                VectorSubtract(Bv, A, e1);
                VectorSubtract(Cv, A, e2);
                CrossProduct(u, e2, h);
                a = DotProduct(e1, h);
                if (fabs(a) < 1e-9f) continue;
                f = 1.0f / a;
                VectorSubtract(Z->o0, A, sv);
                uu = f * DotProduct(sv, h);
                if (uu < 0.0f || uu > 1.0f) continue;
                CrossProduct(sv, e1, qv);
                vv = f * DotProduct(u, qv);
                if (vv < 0.0f || uu + vv > 1.0f) continue;
                tt = f * DotProduct(e2, qv);
                if (tt > 0.5f) {
                    hits[nh]    = tt;
                    hitSf[nh++] = s;
                }
            }
            ri.Free(mem);
        }
        if (!nh) {
            continue;
        }
        for (i = 1; i < nh; i++) { // insertion sort, nearest first
            float              hv = hits[i];
            skelSurfaceGame_t *hs = hitSf[i];
            int                j  = i - 1;
            while (j >= 0 && hits[j] > hv) {
                hits[j + 1]  = hits[j];
                hitSf[j + 1] = hitSf[j];
                j--;
            }
            hits[j + 1]  = hv;
            hitSf[j + 1] = hs;
        }
        // layer groups split by gaps over 4 u; the first group reaching past rmin is the body there (a group closer in
        // is inner geometry - a sleeve's inside, a buckle); its outer face is the skin
        {
            // [dismember-79] the spine runs close under the back: there the skin is within 6 u of the bone axis and the
            // first group past 6 u was the mess kit - the crater was centred on the kit and capped out past the body
            float rmin = (torso && side != 2) ? 6.0f : 2.5f;
            int   g0 = 0, sel = -1;
            for (i = 1; i <= nh; i++) {
                if (i == nh || hits[i] - hits[i - 1] > 4.0f) {
                    if (hits[i - 1] >= rmin) {
                        sel = i - 1;
                        break;
                    }
                    g0 = i;
                }
            }
            (void)g0;
            if (sel < 0) {
                sel = nh - 1;
            }
            R          = hits[sel];
            Z->floorSf = hitSf[sel];
            // [dismember-79] gear the ray met clear outside the skin (a mess kit, a pack, a roll over the back crater):
            // left whole whatever its area - a big gear surface cut and capped stood out past the body as a red sheet
            for (i = sel + 1; i < nh; i++) {
                skelSurfaceGame_t *gs;
                int                gi2;
                if (hits[i] - R < 2.5f || hitSf[i] == Z->floorSf) {
                    continue;
                }
                for (gi2 = 0, gs = skel->pSurfaces; gi2 < ns && gs; gi2++, gs = gs->pNext) {
                    if (gs == hitSf[i] && gi2 < 128) {
                        Z->gear[gi2 >> 5] |= 1u << (gi2 & 31);
                    }
                }
            }
        }
        Rm   = R;
        best = s_chSize[size];
        if (best > s_chFrac[size] * Rm) best = s_chFrac[size] * Rm;
        if (best < 3.4f) best = 3.4f;
        if (best > s_chSize[size]) best = s_chSize[size];
        if (zi == 13) {
            // [gore109 coop_headDamage QA hd3] variant A read as a small dent on the crown: a head is only ~4.5 u in radius,
            // so the limb fraction capped it at ~3.6 u. A blown-open side takes most of that side of the skull
            // (QA gal42y: 1.2-1.4 R and a 5 u floor drove the back of the head (side 2) into tall stretched shards)
            best = (0.85f + 0.1f * size) * Rm;
            if (best < 3.4f) best = 3.4f;
            if (best > s_chSize[size]) best = s_chSize[size];
        }
        Z->r  = best;
        Z->ra = 1.3f * best;
        VectorMA(Z->o0, R, u, Z->c);
        if (ri.Cvar_VariableIntegerValue("r_coopChunkDbg")) { // dev: the plan of each crater, once per build
            char hb[256];
            int  hl = 0, hi;
            hb[0] = 0;
            for (hi = 0; hi < nh && hl < 220; hi++) {
                hl += Com_sprintf(hb + hl, sizeof(hb) - hl, " %.1f", hits[hi]);
            }
            ri.Printf(PRINT_ALL, "^~^~^ CRATERPLAN zone=%d bone=%d side=%d size=%d R=%.1f r=%.1f o0=(%.1f %.1f %.1f) hits:%s\n",
                      zone, zi, side, size, R, best, Z->o0[0], Z->o0[1], Z->o0[2], hb);
        }
        Z->zb   = sk->zb[zi];
        Z->zi   = zi;
        Z->side = side;
        Z->size = size;

        // gear: a SMALL surface (< 12% of the biggest on the limb) with crater-region vertices in front of the skin -
        // left whole, it spans the wound (a cut belt fanned into the bowl as red sheets, offline v7)
        // [dismember-79] and a surface of ANY size whose vertices in the crater field mostly stand 3 u or more outside
        // the skin (the Heer mess kit over the back crater was big enough to be cut and capped: a red sheet past it)
        for (i = 0, s = skel->pSurfaces; i < ns && s; i++, s = s->pNext) {
            int    j, nin = 0, nout = 0, small = area[i] < 0.12f * amax;
            vec3_t nl;
            if (s == Z->floorSf) {
                continue;
            }
            VectorSubtract(Z->c, Z->o0, nl);
            VectorNormalize(nl);
            for (j = 0; j < np[i]; j++) {
                vec3_t l, d;
                float  q, dep;
                Limb_ToLocal(B, &P[i][j * 3], l);
                VectorSubtract(l, Z->c, d);
                q = (d[0] / Z->ra) * (d[0] / Z->ra) + (d[1] * d[1] + d[2] * d[2]) / (Z->r * Z->r);
                if (q >= 2.0f) {
                    continue;
                }
                VectorSubtract(l, Z->o0, d);
                dep = DotProduct(d, nl);
                nin++;
                nout += dep > R + 3.0f;
                if (small && dep > R + 1.0f) {
                    nout = nin = 1 << 20;
                    break;
                }
            }
            if (nin >= 3 && 2 * nout > nin) {
                Z->gear[i >> 5] |= 1u << (i & 31);
            }
        }
    }

    for (i = 0; i < ns; i++) {
        if (P[i]) ri.Free(P[i]);
    }
    ri.Free(np);
    ri.Free(P);
    ri.Free(bones);
    return p;
}

// ---- derived vertices: up to 3 real sources of one original triangle
typedef struct {
    unsigned short v[3];
    float          w[3];
} limbCombo_t;

typedef struct {
    limbCombo_t *cb;
    int          n, max;
    // open-addressing map: (lo, hi, t) -> combo
    unsigned int *hkA, *hkB;
    int          *hv;
    int           hsize;
} limbCombos_t;

static int Limb_ComboBlend(limbCombos_t *L, int a, int b, float t)
{
    unsigned int lo = (unsigned int)MIN(a, b), hi = (unsigned int)MAX(a, b);
    unsigned int tq = (unsigned int)((a < b ? t : 1.0f - t) * 65535.0f + 0.5f);
    unsigned int kA = (lo << 16) ^ hi, kB = tq ^ (hi << 16), h = (kA * 2654435761u ^ kB * 40503u) & (L->hsize - 1);
    limbCombo_t  d;
    int          i, j, n = 0;
    float        ws[6];
    int          vs[6];

    while (L->hv[h] >= 0) {
        if (L->hkA[h] == kA && L->hkB[h] == kB) {
            return L->hv[h];
        }
        h = (h + 1) & (L->hsize - 1);
    }
    if (L->n >= L->max) {
        return -1;
    }
    for (i = 0; i < 3; i++) {
        const limbCombo_t *s = &L->cb[a];
        if (s->w[i] <= 0.0f) continue;
        vs[n] = s->v[i]; ws[n++] = (1.0f - t) * s->w[i];
    }
    for (i = 0; i < 3; i++) {
        const limbCombo_t *s = &L->cb[b];
        if (s->w[i] <= 0.0f) continue;
        for (j = 0; j < n; j++) {
            if (vs[j] == s->v[i]) { ws[j] += t * s->w[i]; break; }
        }
        if (j == n) { vs[n] = s->v[i]; ws[n++] = t * s->w[i]; }
    }
    while (n > 3) { // never within one original triangle; a seam-duplicate mix - keep the 3 strongest
        int lo2 = 0;
        for (j = 1; j < n; j++) if (ws[j] < ws[lo2]) lo2 = j;
        vs[lo2] = vs[n - 1]; ws[lo2] = ws[n - 1]; n--;
    }
    {
        float sum = 0.0f;
        for (j = 0; j < n; j++) sum += ws[j];
        memset(&d, 0, sizeof(d));
        for (j = 0; j < n; j++) { d.v[j] = (unsigned short)vs[j]; d.w[j] = ws[j] / sum; }
        for (; j < 3; j++) { d.v[j] = d.v[0]; d.w[j] = 0.0f; }
    }
    L->cb[L->n] = d;
    L->hkA[h]   = kA;
    L->hkB[h]   = kB;
    L->hv[h]    = L->n;
    return L->n++;
}

static void Limb_ComboPos(const limbCombo_t *c, const float *X, int stride, float *o)
{
    int i;
    VectorClear(o);
    for (i = 0; i < 3; i++) {
        if (c->w[i] > 0.0f) {
            VectorMA(o, c->w[i], &X[c->v[i] * stride], o);
        }
    }
}

// [C2 look] a ragged outline, never a circle: q scaled by exp(-A(angle)) round the centre - three lobes, a notch, a
// torn edge. Seeded by the zone byte, so one zone always tears the same way (frame to frame, and in every .skd).
static float Limb_CraterRag(const limbCrater_t *Z, float dx, float dy, float dz)
{
    float uy = Z->side == 0 ? 1.0f : (Z->side == 2 ? -1.0f : 0.0f), uz = Z->side == 1 ? 1.0f : (Z->side == 3 ? -1.0f : 0.0f);
    float t  = (dy * -uz + dz * uy) / Z->r, a = atan2f(t, dx), A;
    int   sd = 1 + Z->zi * 4 + Z->side + Z->size * 64;
    // [look pass 4, coordinator QA] low frequencies only: the 13x / 23x terms made starburst spikes
    A = 0.30f * sinf(2.0f * a + 6.283f * Limb_Hash(sd, 1)) + 0.22f * sinf(3.0f * a + 6.283f * Limb_Hash(sd, 2))
      + 0.12f * sinf(5.0f * a + 6.283f * Limb_Hash(sd, 3)) + 0.05f * sinf(7.0f * a + 6.283f * Limb_Hash(sd, 4));
    return expf(-A);
}

// q of a combo in crater k (Lz: the surface's real vertices in the zone bone's frame, non-members pushed 1e4 out)
static float Limb_ComboQ(const limbCombo_t *c, const float *Lz, const limbCrater_t *Z)
{
    vec3_t l;
    float  dx, dy, dz;
    Limb_ComboPos(c, Lz, 3, l);
    dx = (l[0] - Z->c[0]) / Z->ra;
    dy = l[1] - Z->c[1];
    dz = l[2] - Z->c[2];
    return (dx * dx + (dy * dy + dz * dz) / (Z->r * Z->r)) * Limb_CraterRag(Z, dx, dy, dz);
}

static void Limb_SkdZones(limbSkd_t *e, char names[][32])
{
    int z, b, m;
    for (z = 0; z < LIMB_NUM_ZB; z++) {
        e->zb[z] = e->zc[z] = -1;
        for (b = 0; b < e->numBones; b++) {
            if (!Q_stricmp(names[b], s_zbName[z])) e->zb[z] = (short)b;
            if (!Q_stricmp(names[b], s_zbChild[z])) e->zc[z] = (short)b;
        }
    }
    for (b = 0; b < e->numBones; b++) {
        e->zmem[b] = 0;
        for (z = 0; z < LIMB_NUM_ZB; z++) {
            const char *const *set = s_zbLimb[z][0] ? s_zbLimb[z] : s_zbTorso;
            for (m = 0; set[m]; m++) {
                if (!Q_stricmp(names[b], set[m])) {
                    e->zmem[b] |= (unsigned short)(1 << z);
                    break;
                }
            }
        }
    }
}

// chain the rim edges (capSplits indexes, body boundary exit -> enter) into closed loops (open chains = mesh borders:
// no cap, never a stray fan). Shared by the limb cut and the crater builder.
static void Limb_ChainLoops(limbCut_t *c, const int *edgeA, const int *edgeB, int *nextE, int numEdges)
{
    byte *used;
    int   i, j, nl = 0, nvLoop = 0;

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
    ri.Free(used);
}

// position of split / capSplit sp from the stride-4 skinned array X
static void Limb_SplitPos(const limbSplit_t *sp, const float *X, float *o)
{
    int k;
    for (k = 0; k < 3; k++) {
        o[k] = X[sp->a * 4 + k] + sp->t * (X[sp->b * 4 + k] - X[sp->a * 4 + k]) + sp->u * (X[sp->c * 4 + k] - X[sp->a * 4 + k]);
    }
}

// Craters on one body surface (with any limb cuts of the same mask): refine near each crater, clip on
// C = max(chain, crater) = 0.5, chain rims -> stump loops (as Limb_Build), crater rims -> crater edges.
static limbCut_t *Limb_BuildChunks(skelHeaderGame_t *skel, skelSurfaceGame_t *sf, int mask, const float *xyz,
                                   const limbSkd_t *sk, const limbPlan_t *pl, limbCut_t *c)
{
    int                     nv = sf->numVerts, nt = sf->numTriangles, si = Limb_SurfIndex(skel, sf);
    int                     i, j, k, z, nz = 0, zs[LIMB_NUM_CH];
    const skeletorVertex_t *v;
    float                  *Cc, *Lz[LIMB_NUM_CH], *C, *X;
    limbBone_t              B[LIMB_NUM_CH];
    limbCombos_t            L;
    int                    *T, nT, maxT, *T2;
    signed char            *lab;
    int                    *wid, *remap, nSplit, numEdges = 0, *edgeA, *edgeB, *nextE, ce = 0;
    unsigned int           *ekA;
    int                    *ekN, ekSize;

    // the craters this surface takes (a gear surface is left whole for that crater)
    for (k = 0; k < LIMB_NUM_CH; k++) {
        const limbCrater_t *Z = &pl->z[k];
        if (Z->zb < 0 || (si >= 0 && si < 128 && (Z->gear[si >> 5] & (1u << (si & 31))))) {
            continue;
        }
        if (!Limb_Bone(skel, Z->zb, &B[nz])) {
            continue;
        }
        zs[nz++] = k;
    }

    Cc = (float *)ri.Malloc(nv * sizeof(float));
    v  = sf->pVerts;
    for (i = 0; i < nv; i++, v = Limb_NextVert(v)) {
        if (mask & LIMB_KEEP) {
            // [gore109] the severed head: removed = off the head chain (as Limb_Build's KEEP rule)
            float ck = Limb_VertChain(v, sk, 1 << ((mask >> 16) & 0xf)), cm = Limb_VertChain(v, sk, mask & LIMB_CUTBITS);
            Cc[i] = 1.0f - ck + cm;
            Cc[i] = Cc[i] < 0.0f ? 0.0f : (Cc[i] > 1.0f ? 1.0f : Cc[i]);
        } else {
            Cc[i] = Limb_VertChain(v, sk, mask & LIMB_CUTBITS);
        }
    }
    for (z = 0; z < nz; z++) {
        const limbCrater_t *Z = &pl->z[zs[z]];
        int                 zi = 0;
        for (zi = 0; zi < LIMB_NUM_ZB; zi++) {
            if (sk->zb[zi] == Z->zb) break;
        }
        Lz[z] = (float *)ri.Malloc(nv * 3 * sizeof(float));
        v     = sf->pVerts;
        for (i = 0; i < nv; i++, v = Limb_NextVert(v)) {
            Limb_ToLocal(&B[z], &xyz[i * 4], &Lz[z][i * 3]);
            if (zi >= LIMB_NUM_ZB || !Limb_VertMember(v, sk, zi)) {
                Lz[z][i * 3 + 1] += 1e4f; // not on the zone's limb: far out of the field
            }
        }
    }

    // combos: the first nv are the real vertices
    memset(&L, 0, sizeof(L));
    L.max   = nv + LIMB_MAX_DERIVED + nt * 2 + 64;
    L.cb    = (limbCombo_t *)ri.Malloc(L.max * sizeof(limbCombo_t));
    L.hsize = 1;
    while (L.hsize < L.max * 2) L.hsize <<= 1;
    L.hkA = (unsigned int *)ri.Malloc(L.hsize * sizeof(unsigned int));
    L.hkB = (unsigned int *)ri.Malloc(L.hsize * sizeof(unsigned int));
    L.hv  = (int *)ri.Malloc(L.hsize * sizeof(int));
    for (i = 0; i < L.hsize; i++) L.hv[i] = -1;
    for (i = 0; i < nv; i++) {
        L.cb[i].v[0] = L.cb[i].v[1] = L.cb[i].v[2] = (unsigned short)i;
        L.cb[i].w[0] = 1.0f;
        L.cb[i].w[1] = L.cb[i].w[2] = 0.0f;
    }
    L.n  = nv;
    maxT = nt * 16 + 64;
    T    = (int *)ri.Malloc(maxT * 3 * sizeof(int));
    T2   = (int *)ri.Malloc(maxT * 3 * sizeof(int));
    nT   = nt;
    for (i = 0; i < nt * 3; i++) T[i] = sf->pTriangles[i];

    // refine (red-green, crack-free: mids are shared by edge) where a triangle is longer than 0.45 r and comes within
    // q < 2.2 of the crater at its CLOSEST point (a triangle bigger than the crater has no corner inside: Heer thigh)
    for (z = 0; z < nz; z++) {
        const limbCrater_t *Z = &pl->z[zs[z]];
        int                 lev;
        vec3_t              sc, csc;
        VectorSet(sc, 1.0f / Z->ra, 1.0f / Z->r, 1.0f / Z->r);
        for (i = 0; i < 3; i++) csc[i] = Z->c[i] * sc[i];
        for (lev = 0; lev < 5; lev++) {
            int   nT2 = 0, nred = 0;
            byte *red = (byte *)ri.Malloc(nT + 1);
            int  *mid = (int *)ri.Malloc(nT * 3 * sizeof(int));
            for (i = 0; i < nT; i++) {
                vec3_t lc[3], ls[3], cp, d;
                float  e = 0.0f, q;
                red[i] = 0;
                for (k = 0; k < 3; k++) {
                    int a;
                    Limb_ComboPos(&L.cb[T[i * 3 + k]], Lz[z], 3, lc[k]);
                    for (a = 0; a < 3; a++) ls[k][a] = lc[k][a] * sc[a];
                }
                if (fabs(lc[0][1]) > 5000.0f || fabs(lc[1][1]) > 5000.0f || fabs(lc[2][1]) > 5000.0f) {
                    continue;
                }
                for (k = 0; k < 3; k++) {
                    VectorSubtract(lc[k], lc[(k + 1) % 3], d);
                    e = MAX(e, VectorLength(d));
                }
                if (e <= 0.45f * Z->r) {
                    continue;
                }
                Limb_ClosestOnTri(csc, ls[0], ls[1], ls[2], cp);
                VectorSubtract(cp, csc, d);
                q = DotProduct(d, d);
                if (q < 2.2f) {
                    red[i] = 1;
                    nred++;
                }
            }
            if (!nred || L.n + nred * 3 > nv + LIMB_MAX_DERIVED || nT + nred * 4 > maxT / 2) {
                ri.Free(red);
                ri.Free(mid);
                break;
            }
            // mids of red triangles' edges (shared through the combo map), then green splits of neighbours
            for (i = 0; i < nT; i++) {
                for (k = 0; k < 3; k++) mid[i * 3 + k] = -1;
            }
            for (i = 0; i < nT; i++) {
                if (!red[i]) continue;
                for (k = 0; k < 3; k++) {
                    mid[i * 3 + k] = Limb_ComboBlend(&L, T[i * 3 + k], T[i * 3 + (k + 1) % 3], 0.5f);
                }
            }
            // a neighbour finds its edge's mid in the map (lookup only: blend returns the existing combo)
            for (i = 0; i < nT; i++) {
                int a = T[i * 3], b = T[i * 3 + 1], cc = T[i * 3 + 2], ab, bc, ca, nm;
                if (red[i]) {
                    ab = mid[i * 3];
                    bc = mid[i * 3 + 1];
                    ca = mid[i * 3 + 2];
                } else {
                    // probe without inserting: a mid exists only if a red neighbour made it
                    int pr[3], e2;
                    for (e2 = 0; e2 < 3; e2++) {
                        int          p0 = T[i * 3 + e2], p1 = T[i * 3 + (e2 + 1) % 3];
                        unsigned int lo = (unsigned int)MIN(p0, p1), hi = (unsigned int)MAX(p0, p1);
                        unsigned int kA = (lo << 16) ^ hi, kB = 32768u ^ (hi << 16);
                        unsigned int h  = (kA * 2654435761u ^ kB * 40503u) & (L.hsize - 1);
                        pr[e2] = -1;
                        while (L.hv[h] >= 0) {
                            if (L.hkA[h] == kA && L.hkB[h] == kB) {
                                pr[e2] = L.hv[h];
                                break;
                            }
                            h = (h + 1) & (L.hsize - 1);
                        }
                    }
                    ab = pr[0];
                    bc = pr[1];
                    ca = pr[2];
                }
                nm = (ab >= 0) + (bc >= 0) + (ca >= 0);
                if (nT2 + 4 > maxT) {
                    nm = 0; ab = bc = ca = -1; // out of room: keep it whole (never happens under the caps)
                }
#define LT(x, y, w) (T2[nT2 * 3] = (x), T2[nT2 * 3 + 1] = (y), T2[nT2 * 3 + 2] = (w), nT2++)
                if (nm == 3) {
                    LT(a, ab, ca); LT(ab, b, bc); LT(ca, bc, cc); LT(ab, bc, ca);
                } else if (nm == 2) {
                    if (ab >= 0 && bc >= 0) { LT(a, ab, cc); LT(ab, bc, cc); LT(ab, b, bc); }
                    else if (bc >= 0 && ca >= 0) { LT(a, b, bc); LT(a, bc, ca); LT(ca, bc, cc); }
                    else { LT(a, ab, ca); LT(ab, b, cc); LT(ab, cc, ca); }
                } else if (nm == 1) {
                    if (ab >= 0) { LT(a, ab, cc); LT(ab, b, cc); }
                    else if (bc >= 0) { LT(a, b, bc); LT(a, bc, cc); }
                    else { LT(a, b, ca); LT(ca, b, cc); }
                } else {
                    LT(a, b, cc);
                }
#undef LT
            }
            {
                int *tmp = T;
                T        = T2;
                T2       = tmp;
                nT       = nT2;
            }
            ri.Free(red);
            ri.Free(mid);
        }
    }

    if (mask & LIMB_FACE) {
        const limbFace_t *f = Limb_FaceFor(skel);
        for (i = 0; i < nv && nz; i++) {
            if (Lz[0][i * 3 + 1] < 5000.0f && Limb_FaceInner(f, pl, &Lz[0][i * 3])) {
                Cc[i] = 3.0f; // (below: a crater point, not a stump)
            }
        }
    }

    // the field on every combo (grows during the clip), its label (-1 chain, else the crater slot)
    C   = (float *)ri.Malloc(L.max * sizeof(float));
    lab = (signed char *)ri.Malloc(L.max);
    X   = (float *)ri.Malloc(L.max * 4 * sizeof(float)); // positions (weld + band)
    for (i = 0; i < L.n; i++) {
        float cc2 = 0.0f;
        int inner = 0;
        for (k = 0; k < 3; k++) {
            if (L.cb[i].w[k] > 0.0f && Cc[L.cb[i].v[k]] > 2.0f) {
                inner = 1;
            }
            cc2 += L.cb[i].w[k] * Cc[L.cb[i].v[k]];
        }
        C[i]   = inner ? 1.0f : cc2;
        lab[i] = inner ? 0 : -1;
        for (z = 0; z < nz; z++) {
            float q = Limb_ComboQ(&L.cb[i], Lz[z], &pl->z[zs[z]]), f = 1.0f - 0.5f * q;
            if (f > C[i]) {
                C[i]   = f > 1.0f ? 1.0f : f;
                lab[i] = (signed char)zs[z];
            }
        }
        Limb_ComboPos(&L.cb[i], xyz, 4, &X[i * 4]);
    }
    {
        int nIn = 0;
        for (i = 0; i < nT * 3; i++) nIn += C[T[i]] > 0.5f;
        if (!nIn) {
            goto done; // c->cut stays qfalse: the surface draws whole
        }
    }
    c->cut = qtrue;
    memcpy(c->chunk, s_key, LIMB_NUM_CH);

    // welded ids by position (seam duplicates share one): rim vertices, borders
    wid = (int *)ri.Malloc(L.max * sizeof(int));
    for (i = 0; i < L.max; i++) wid[i] = i;
    for (i = 0; i < L.n; i++) {
        for (j = 0; j < i; j++) {
            if (wid[j] == j && fabs(X[i * 4] - X[j * 4]) < 0.02f && fabs(X[i * 4 + 1] - X[j * 4 + 1]) < 0.02f
                && fabs(X[i * 4 + 2] - X[j * 4 + 2]) < 0.02f) {
                wid[i] = j;
                break;
            }
        }
    }
    // edge use counts over welded ids: a count of 1 = the surface's own border
    ekSize = 1;
    while (ekSize < nT * 6) ekSize <<= 1;
    ekA = (unsigned int *)ri.Malloc(ekSize * 2 * sizeof(unsigned int));
    ekN = (int *)ri.Malloc(ekSize * sizeof(int));
    memset(ekN, 0, ekSize * sizeof(int));
    for (i = 0; i < nT; i++) {
        for (k = 0; k < 3; k++) {
            unsigned int lo = (unsigned int)MIN(wid[T[i * 3 + k]], wid[T[i * 3 + (k + 1) % 3]]);
            unsigned int hi = (unsigned int)MAX(wid[T[i * 3 + k]], wid[T[i * 3 + (k + 1) % 3]]);
            unsigned int h  = (lo * 2654435761u ^ hi * 40503u) & (ekSize - 1);
            while (ekN[h] && (ekA[h * 2] != lo || ekA[h * 2 + 1] != hi)) h = (h + 1) & (ekSize - 1);
            ekA[h * 2]     = lo;
            ekA[h * 2 + 1] = hi;
            ekN[h]++;
        }
    }

    // clip: keep the outside, clip straddlers at C = 0.5; rim edges (exit -> enter) by label; a crater's border edges
    // inside the hole (the hole runs off the surface's edge - a collar) are crater rim too (uncapped = see-through)
    {
        int *kept   = (int *)ri.Malloc((nT * 2 + 4) * 3 * sizeof(int));
        int  nk     = 0, maxE = nT * 3 + 4;
        int *cA     = (int *)ri.Malloc(maxE * 3 * sizeof(int)); // crater edges: a, b, slot (combo ids)
        int *rA     = (int *)ri.Malloc(maxE * sizeof(int));     // chain rim edges (combo ids)
        int *rB     = (int *)ri.Malloc(maxE * sizeof(int));
        int  nr     = 0;

        for (i = 0; i < nT; i++) {
            int in[3], cnt = 0, poly[4], np = 0, sExit = -1, sEnter = -1, best = -1;
            for (k = 0; k < 3; k++) {
                in[k] = C[T[i * 3 + k]] > 0.5f;
                cnt += in[k];
                if (in[k] && (best < 0 || C[T[i * 3 + k]] > C[T[i * 3 + best]])) best = k;
            }
            // border edges inside the hole
            for (k = 0; k < 3 && cnt; k++) {
                int          p0 = T[i * 3 + k], p1 = T[i * 3 + (k + 1) % 3];
                unsigned int lo = (unsigned int)MIN(wid[p0], wid[p1]), hi = (unsigned int)MAX(wid[p0], wid[p1]);
                unsigned int h  = (lo * 2654435761u ^ hi * 40503u) & (ekSize - 1);
                int          use = 0, l2;
                if (!in[k] && !in[(k + 1) % 3]) continue;
                while (ekN[h]) {
                    if (ekA[h * 2] == lo && ekA[h * 2 + 1] == hi) { use = ekN[h]; break; }
                    h = (h + 1) & (ekSize - 1);
                }
                l2 = in[k] ? lab[p0] : lab[p1];
                if (use != 1 || l2 < 0 || ce >= maxE) continue;
                if (in[k] && in[(k + 1) % 3]) {
                    cA[ce * 3] = p0; cA[ce * 3 + 1] = p1; cA[ce * 3 + 2] = l2 | 0x100; ce++;
                } else {
                    float t  = (0.5f - C[p0]) / (C[p1] - C[p0]);
                    int   sv = Limb_ComboBlend(&L, p0, p1, t);
                    if (sv < 0) continue;
                    C[sv] = 0.5f; lab[sv] = (signed char)l2; Limb_ComboPos(&L.cb[sv], xyz, 4, &X[sv * 4]); wid[sv] = sv;
                    cA[ce * 3] = in[k] ? p0 : sv; cA[ce * 3 + 1] = in[k] ? sv : p1; cA[ce * 3 + 2] = l2 | 0x100; ce++;
                }
            }
            if (cnt == 3) continue;
            if (cnt == 0) {
                kept[nk * 3] = T[i * 3]; kept[nk * 3 + 1] = T[i * 3 + 1]; kept[nk * 3 + 2] = T[i * 3 + 2]; nk++;
                continue;
            }
            for (k = 0; k < 3; k++) {
                int p0 = T[i * 3 + k], p1 = T[i * 3 + (k + 1) % 3];
                if (!in[k]) poly[np++] = p0;
                if (in[k] != in[(k + 1) % 3]) {
                    int   o = in[k] ? p1 : p0, n2 = in[k] ? p0 : p1; // out, in
                    float t = (0.5f - C[o]) / (C[n2] - C[o]);
                    int   sv = Limb_ComboBlend(&L, o, n2, t);
                    if (sv < 0) { np = 0; break; }
                    C[sv]   = 0.5f;
                    lab[sv] = lab[T[i * 3 + best]];
                    Limb_ComboPos(&L.cb[sv], xyz, 4, &X[sv * 4]);
                    wid[sv] = sv;
                    poly[np++] = sv;
                    if (in[k]) sEnter = sv; else sExit = sv;
                }
            }
            for (k = 1; k + 1 < np; k++) {
                kept[nk * 3] = poly[0]; kept[nk * 3 + 1] = poly[k]; kept[nk * 3 + 2] = poly[k + 1]; nk++;
            }
            if (sExit >= 0 && sEnter >= 0 && sExit != sEnter) {
                int l2 = lab[T[i * 3 + best]];
                if (l2 < 0) {
                    rA[nr] = sExit; rB[nr++] = sEnter;
                } else if (ce < maxE) {
                    cA[ce * 3] = sExit; cA[ce * 3 + 1] = sEnter; cA[ce * 3 + 2] = l2; ce++;
                }
            }
        }

        // weld the clip's new vertices too (a rim vertex shared by two triangles across a UV seam)
        for (i = 0; i < L.n; i++) {
            if (wid[i] != i) continue;
            for (j = 0; j < i; j++) {
                if (wid[j] == j && fabs(X[i * 4] - X[j * 4]) < 0.02f && fabs(X[i * 4 + 1] - X[j * 4 + 1]) < 0.02f
                    && fabs(X[i * 4 + 2] - X[j * 4 + 2]) < 0.02f) {
                    wid[i] = j;
                    break;
                }
            }
        }

        // derived combos -> splits (only the used ones)
        remap = (int *)ri.Malloc(L.n * sizeof(int));
        for (i = 0; i < L.n; i++) remap[i] = -1;
        nSplit = 0;
#define USE(x) do { if ((x) >= nv && remap[(x)] < 0) remap[(x)] = nSplit++; } while (0)
        for (i = 0; i < nk * 3; i++) USE(kept[i]);
        for (i = 0; i < ce; i++) { USE(cA[i * 3]); USE(cA[i * 3 + 1]); }
        for (i = 0; i < nr; i++) { USE(rA[i]); USE(rB[i]); }
#undef USE
        c->splits    = (limbSplit_t *)ri.Malloc((nSplit + 1) * sizeof(limbSplit_t));
        c->numSplits = nSplit;
        for (i = nv; i < L.n; i++) {
            limbSplit_t       *sp;
            const limbCombo_t *cb = &L.cb[i];
            if (remap[i] < 0) continue;
            sp      = &c->splits[remap[i]];
            sp->a   = cb->v[0];
            sp->b   = cb->v[1];
            sp->c   = cb->v[2];
            sp->t   = cb->w[1];
            sp->u   = cb->w[2];
            sp->cap = -1;
        }
        c->idx    = (int *)ri.Malloc((nk * 3 + 1) * sizeof(int));
        c->numIdx = nk * 3;
        for (i = 0; i < nk * 3; i++) {
            c->idx[i] = kept[i] < nv ? kept[i] : nv + remap[kept[i]];
        }

        // chain rims -> capSplits by welded id -> loops (the stump cap, unchanged)
        c->capSplits = (limbSplit_t *)ri.Malloc((nr * 2 + 1) * sizeof(limbSplit_t));
        edgeA        = (int *)ri.Malloc((nr + 1) * 3 * sizeof(int));
        edgeB        = edgeA + nr + 1;
        nextE        = edgeB + nr + 1;
        {
            int *capOf = (int *)ri.Malloc(L.n * sizeof(int));
            for (i = 0; i < L.n; i++) capOf[i] = -1;
            for (i = 0; i < nr; i++) {
                int e2, ends[2];
                ends[0] = rA[i];
                ends[1] = rB[i];
                for (e2 = 0; e2 < 2; e2++) {
                    int w = wid[ends[e2]];
                    if (capOf[w] < 0) {
                        capOf[w]                          = c->numCapSplits;
                        c->capSplits[c->numCapSplits]     = c->splits[remap[ends[e2]]];
                        c->capSplits[c->numCapSplits].cap = -2;
                        c->numCapSplits++;
                    }
                    c->splits[remap[ends[e2]]].cap = capOf[w];
                }
                edgeA[numEdges]   = capOf[wid[rA[i]]];
                edgeB[numEdges++] = capOf[wid[rB[i]]];
            }
            ri.Free(capOf);
        }
        Limb_ChainLoops(c, edgeA, edgeB, nextE, numEdges);
        ri.Free(edgeA);

        // crater edges + each crater's frame data (the cap pass rebuilds the frame from the bone every frame)
        c->numCEdges = ce;
        c->cEdge     = (int *)ri.Malloc((ce + 1) * 3 * sizeof(int));
        for (i = 0; i < ce; i++) {
            c->cEdge[i * 3]     = remap[cA[i * 3]] >= 0 ? remap[cA[i * 3]] : -1;
            c->cEdge[i * 3 + 1] = remap[cA[i * 3 + 1]] >= 0 ? remap[cA[i * 3 + 1]] : -1;
            c->cEdge[i * 3 + 2] = cA[i * 3 + 2];
            if (cA[i * 3] < nv || cA[i * 3 + 1] < nv) {
                // a border edge whose end is a REAL vertex: store it as a degenerate split-free index (-2 - v)
                if (cA[i * 3] < nv) c->cEdge[i * 3] = -2 - cA[i * 3];
                if (cA[i * 3 + 1] < nv) c->cEdge[i * 3 + 1] = -2 - cA[i * 3 + 1];
            }
        }
        for (k = 0; k < LIMB_NUM_CH; k++) {
            const limbCrater_t *Z = &pl->z[k];
            c->crz[k].zb   = Z->zb;
            c->crz[k].face = ((mask & LIMB_FACE) && Z->zi == 14) ? 1 : 0;
            c->crz[k].full = (Z->zb >= 0 && Z->floorSf == sf) ? 1 : 0;
            VectorCopy(Z->c, c->crz[k].c);
            VectorCopy(Z->o0, c->crz[k].o0);
            c->crz[k].r = Z->r;
            c->crz[k].zi   = Z->zi;
            c->crz[k].size = Z->size;
        }

        // rim scratch, the blood band (real vertices AND splits: a refined interior vertex is not on the rim)
        c->rimP    = (float *)ri.Malloc((c->numCapSplits + 1) * 3 * sizeof(float));
        c->inLoop  = (byte *)ri.Malloc(c->numCapSplits + 1);
        c->loopGeo = (float *)ri.Malloc((c->numLoops + 1) * 7 * sizeof(float));
        memset(c->inLoop, 0, c->numCapSplits + 1);
        for (i = 0; i < (c->numLoops ? c->loopStart[c->numLoops] : 0); i++) {
            c->inLoop[c->loopVerts[i]] = 1;
        }
        {
            int    nRim = 0;
            float *rim  = (float *)ri.Malloc((nr * 2 + ce * 2 + 1) * 3 * sizeof(float));
            for (i = 0; i < nr; i++) { VectorCopy(&X[rA[i] * 4], &rim[nRim * 3]); nRim++; }
            for (i = 0; i < ce; i++) {
                VectorCopy(&X[cA[i * 3] * 4], &rim[nRim * 3]); nRim++;
                VectorCopy(&X[cA[i * 3 + 1] * 4], &rim[nRim * 3]); nRim++;
            }
            c->bandA  = (float *)ri.Malloc(nv * sizeof(float));
            c->splitA = (float *)ri.Malloc((nSplit + 1) * sizeof(float));
            for (i = 0; i < L.n; i++) {
                float d2 = 1e18f, Rb, a = 0.0f;
                if (i < nv || remap[i] >= 0) {
                    for (j = 0; j < nRim; j++) {
                        vec3_t d;
                        VectorSubtract(&rim[j * 3], &X[i * 4], d);
                        d2 = MIN(d2, DotProduct(d, d));
                    }
                    Rb = 3.0f + 4.0f * Limb_Hash(wid[i], 7);
                    if (C[i] >= 0.5f && i >= nv) {
                        a = 1.0f; // on the rim
                    } else if (d2 < Rb * Rb && C[i] <= 0.5f) {
                        float f = 1.0f - sqrtf(d2) / Rb;
                        a       = f * (0.45f + 0.55f * f) * (0.7f + 0.3f * Limb_Hash(wid[i], 9));
                    }
                }
                if (i < nv) c->bandA[i] = a;
                else if (remap[i] >= 0) c->splitA[remap[i]] = a;
            }
            ri.Free(rim);
            if (mask & LIMB_KEEP) {
                // [gore109] the severed head: the neck's soak collar and the face spatter of Limb_Build, wider here -
                // a head blown open is bloodier all over than a clean decap
                for (i = 0; i < nv; i++) {
                    if (C[i] > 0.5f) continue;
                    if (Cc[i] > 0.02f) {
                        float a2 = 0.35f + 1.2f * Cc[i];
                        c->bandA[i] = MAX(c->bandA[i], a2 > 0.95f ? 0.95f : a2);
                    }
                    if (Limb_Hash(wid[i], 13) > 0.78f) {
                        c->bandA[i] = MAX(c->bandA[i], 0.5f + 0.3f * Limb_Hash(wid[i], 15));
                    }
                }
            }
        }
        c->bandIdx = (int *)ri.Malloc((c->numIdx + 1) * sizeof(int));
        for (i = 0; i + 2 < c->numIdx; i += 3) {
            int k2, keep = 0;
            for (k2 = 0; k2 < 3; k2++) {
                int x = c->idx[i + k2];
                if (x >= nv ? c->splitA[x - nv] > 0.0f : c->bandA[x] > 0.0f) keep = 1;
            }
            if (keep) {
                c->bandIdx[c->numBand++] = c->idx[i];
                c->bandIdx[c->numBand++] = c->idx[i + 1];
                c->bandIdx[c->numBand++] = c->idx[i + 2];
            }
        }
        ri.Free(remap);
        ri.Free(rA);
        ri.Free(rB);
        ri.Free(cA);
        ri.Free(kept);
    }
    ri.Free(ekA);
    ri.Free(ekN);
    ri.Free(wid);

done:
    ri.Free(X);
    ri.Free(lab);
    ri.Free(C);
    ri.Free(T2);
    ri.Free(T);
    ri.Free(L.hv);
    ri.Free(L.hkB);
    ri.Free(L.hkA);
    ri.Free(L.cb);
    for (z = 0; z < nz; z++) ri.Free(Lz[z]);
    ri.Free(Cc);
    return c;
}

// xyz: the surface's skinned positions (stride 4) - only used to weld seam duplicates, so any pose works
// [gore109 coop_headDamage] THE SMASHED JAW. The face's own JAW_open morph says which vertices are the jaw and which
// way it opens; the severed head's jaw is pushed far past it (the chin ~3 u down) and swung sideways about the skull,
// more at the chin than at the cheek - a broken hinge, hanging wrong. Applied to this pass's skinned vertices in place,
// every pass alike (body, cap, blood, shadow), so all of them agree. Per surface, built once.
typedef struct {
    skelSurfaceGame_t *sf;
    int                n;       // jaw vertices
    int               *vi;      // their indexes
    float             *d;       // their displacement in the first weight's bone frame (raw skeletor units)
    int               *bone;    // that bone
} limbJaw_t;
#define LIMB_MAX_JAW 16
static limbJaw_t s_jaw[LIMB_MAX_JAW];
static int       s_jawNext;

static const limbJaw_t *Limb_JawFor(skelHeaderGame_t *skel, skelSurfaceGame_t *sf)
{
    const limbSkd_t        *sk = Limb_SkdFor(skel);
    const skeletorVertex_t *v;
    limbJaw_t              *J;
    float                   mx = 0.0f, *off;
    vec3_t                  mean = {0, 0, 0}, lat, xa = {1, 0, 0};
    int                     i, k, nv = sf->numVerts, cnt = 0;

    for (i = 0; i < LIMB_MAX_JAW; i++) {
        if (s_jaw[i].sf == sf) {
            return &s_jaw[i];
        }
    }
    J = &s_jaw[s_jawNext];
    s_jawNext = (s_jawNext + 1) % LIMB_MAX_JAW;
    if (J->vi) ri.Free(J->vi);
    if (J->d) ri.Free(J->d);
    if (J->bone) ri.Free(J->bone);
    memset(J, 0, sizeof(*J));
    J->sf = sf;
    if (Limb_Dbg()) {
        ri.Printf(PRINT_ALL, "^~^~^ HDDBG jawfor sf=%p sk=%p jawBone=%d nv=%d\n", (void *)sf, (void *)sk, sk ? sk->jawBone : -9, nv);
    }
    if (!sk || sk->jawBone < 0 || nv <= 0) {
        return J;
    }
    off = (float *)ri.Malloc((nv + 1) * 3 * sizeof(float));
    J->vi   = (int *)ri.Malloc((nv + 1) * sizeof(int));
    J->bone = (int *)ri.Malloc((nv + 1) * sizeof(int));
    for (i = 0, v = sf->pVerts; i < nv; i++, v = Limb_NextVert(v)) {
        const skeletorMorph_t *m = (const skeletorMorph_t *)((const byte *)v + sizeof(skeletorVertex_t));
        for (k = 0; k < v->numMorphs; k++, m++) {
            if (m->morphIndex == sk->jawBone) {
                float l = VectorLength(m->offset);
                if (l > 1e-5f) {
                    VectorCopy(m->offset, &off[cnt * 3]);
                    J->vi[cnt]   = i;
                    J->bone[cnt] = v->numWeights > 0 ? Limb_Weights(v)->boneIndex : -1;
                    VectorAdd(mean, m->offset, mean);
                    if (l > mx) mx = l;
                    cnt++;
                }
                break;
            }
        }
    }
    if (Limb_Dbg()) {
        ri.Printf(PRINT_ALL, "^~^~^ HDDBG jaw sf=%p nv=%d jawBone=%d cnt=%d mx=%.3f\n", (void *)sf, nv, sk->jawBone, cnt, mx);
    }
    if (cnt < 4 || mx <= 0.0f) {
        ri.Free(off);
        J->n = 0;
        return J;
    }
    VectorNormalize(mean);
    CrossProduct(xa, mean, lat); // sideways: across the head bone's up axis and the way the jaw opens
    if (VectorNormalize(lat) < 0.01f) {
        VectorSet(lat, 0, 0, 1);
    }
    J->d = (float *)ri.Malloc(cnt * 3 * sizeof(float));
    for (i = 0; i < cnt; i++) {
        float j = VectorLength(&off[i * 3]) / mx; // 1 at the chin, falling off up the cheek
        // down / open: the morph direction, scaled so the chin moves 3 u (whatever the morph's own scale)
        VectorScale(&off[i * 3], 3.0f / mx, &J->d[i * 3]);
        // sideways: the chin 1.8 u to one side, the cheek much less (j^2): the hinge broke on one side
        VectorMA(&J->d[i * 3], 1.8f * j * j, lat, &J->d[i * 3]);
    }
    J->n = cnt;
    ri.Free(off);
    return J;
}

static void Limb_JawDisplace(skelHeaderGame_t *skel, skelSurfaceGame_t *sf, unsigned int baseVertex)
{
    const limbJaw_t *J = Limb_JawFor(skel, sf);
    limbBone_t       B;
    int              i, lastBone = -2, a, ok = 0;
    float            sc;
    for (i = 0; J && i < J->n; i++) {
        float *p;
        if (J->bone[i] != lastBone) {
            lastBone = J->bone[i];
            ok       = lastBone >= 0 && Limb_Bone(skel, lastBone, &B);
        }
        if (!ok) continue;
        sc = B.s;
        p  = tess.xyz[baseVertex + J->vi[i]];
        for (a = 0; a < 3; a++) {
            p[a] += (J->d[i * 3] * B.M[0][a] + J->d[i * 3 + 1] * B.M[1][a] + J->d[i * 3 + 2] * B.M[2][a]) * sc;
        }
    }
}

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
    int                     neckCut = 0, keepNeck = 0;

    c = &s_cuts[s_cutNext]; // ring eviction: a rebuild is deterministic and costs a few ms
    s_cutNext = (s_cutNext + 1) % LIMB_MAX_CUTS;
    Limb_FreeCut(c);
    c->sf      = sf;
    c->mask    = mask;
    c->numTris = nt;
    c->built   = qtrue;
    memcpy(c->chunk, s_key, LIMB_NUM_CH);
    if (!sk || nv <= 0 || nt <= 0 || nv > 65535) {
        return c;
    }
    if ((mask & LIMB_CHUNK) && (!(mask & LIMB_KEEP) || ((mask >> 16) & 0xf) == LIMB_NECK)) {
        return Limb_BuildChunks(skel, sf, mask, xyz, sk, Limb_PlanFor(skel, sk), c);
    }

    C = (float *)ri.Malloc(nv * sizeof(float));
    v = sf->pVerts;
    for (i = 0; i < nv; i++) {
        if (mask & LIMB_KEEP) {
            // the piece: "removed" = off the kept chain, or on a part already gone below it. Same isoline rule, so
            // the root rim and any lower rim are cut and capped exactly like a stump.
            float ck = Limb_VertChain(v, sk, 1 << ((mask >> 16) & 0xf)), cm = Limb_VertChain(v, sk, mask & LIMB_CUTBITS);
            C[i] = 1.0f - ck + cm;
            C[i] = C[i] < 0.0f ? 0.0f : (C[i] > 1.0f ? 1.0f : C[i]);
        } else {
            C[i] = Limb_VertChain(v, sk, mask);
        }
        if (C[i] > 0.5f) nIn++; else nOut++;
        v = (const skeletorVertex_t *)((const byte *)v + sizeof(skeletorVertex_t)
                                       + sizeof(skeletorMorph_t) * v->numMorphs + sizeof(skelWeight_t) * v->numWeights);
    }
    if (!nIn && (mask & LIMB_KEEP) && ((mask >> 16) & 0xf) == LIMB_NECK) {
        // [C3 decap, QA gal31c] a head surface wholly on the severed head (the disc rigs' faces, a stock head's second
        // shell) has no rim, so the soak never reached it and the face lay there clean. Draw it whole and put the head's
        // blood blotches over it - the same rule as the cut surfaces below, keyed by position so seam twins match.
        ri.Free(C);
        c->cut     = qtrue;
        c->numIdx  = nt * 3;
        c->idx     = (int *)ri.Malloc(c->numIdx * sizeof(int));
        c->bandA   = (float *)ri.Malloc(nv * sizeof(float));
        c->bandIdx = (int *)ri.Malloc((c->numIdx + 1) * sizeof(int));
        for (i = 0; i < c->numIdx; i++) {
            c->idx[i] = sf->pTriangles[i];
        }
        for (i = 0; i < nv; i++) {
            int key = (int)floorf(xyz[i * 4] * 2.0f) * 73 + (int)floorf(xyz[i * 4 + 1] * 2.0f) * 151 + (int)floorf(xyz[i * 4 + 2] * 2.0f) * 283;
            // [user 2026-12-18 "Leave some face"] spatter, not a coat: the skin shows between the drops
            c->bandA[i] = Limb_Hash(key, 13) > 0.8f ? 0.45f + 0.3f * Limb_Hash(key, 15) : 0.0f; // (a helmet gets spattered too)
        }
        for (i = 0; i + 2 < c->numIdx; i += 3) {
            if (c->bandA[c->idx[i]] > 0.0f || c->bandA[c->idx[i + 1]] > 0.0f || c->bandA[c->idx[i + 2]] > 0.0f) {
                c->bandIdx[c->numBand++] = c->idx[i];
                c->bandIdx[c->numBand++] = c->idx[i + 1];
                c->bandIdx[c->numBand++] = c->idx[i + 2];
            }
        }
        return c;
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
    // [C3 decap] the neck cut soaks differently (Limb_Build's blood band below): on the body stump and on the head
    keepNeck = (mask & LIMB_KEEP) && ((mask >> 16) & 0xf) == LIMB_NECK;
    neckCut  = keepNeck || (!(mask & LIMB_KEEP) && (mask & (1 << LIMB_NECK)));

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
    // [user 2026-12-18 "Leave some face"] the severed head keeps its face: heavy at the neck and the jaw, heavier down
    // one side, streaks up the cheek, and the eyes / nose / brow mostly skin with spatter. The wet side is one half of
    // the head across the neck->crown axis (which half is fixed by the model, not the hit - it only has to be one side).
    vec3_t hRc = {0, 0, 0}, hUp = {0, 0, 1}, hSide = {1, 0, 0};
    if (keepNeck && c->numLoops) {
        vec3_t hc = {0, 0, 0}, ref = {0, 0, 1};
        int    nr = 0, nh = 0;
        for (j = 0; j < c->numCapSplits; j++) {
            const limbSplit_t *sp = &c->capSplits[j];
            int                k;
            if (!c->inLoop[j]) continue;
            for (k = 0; k < 3; k++) hRc[k] += xyz[sp->a * 4 + k] + sp->t * (xyz[sp->b * 4 + k] - xyz[sp->a * 4 + k]);
            nr++;
        }
        for (i = 0; i < nv; i++) {
            if (C[i] > 0.5f) continue;
            hc[0] += xyz[i * 4]; hc[1] += xyz[i * 4 + 1]; hc[2] += xyz[i * 4 + 2];
            nh++;
        }
        if (nr && nh) {
            VectorScale(hRc, 1.0f / nr, hRc);
            VectorScale(hc, 1.0f / nh, hc);
            VectorSubtract(hc, hRc, hUp);
            if (VectorNormalize(hUp) < 0.01f) VectorSet(hUp, 0, 0, 1);
            if (fabs(hUp[2]) > 0.9f) VectorSet(ref, 1, 0, 0);
            CrossProduct(hUp, ref, hSide);
            VectorNormalize(hSide);
        }
    }
    for (i = 0; i < nv; i++) {
        float d2 = 1e18f, R;
        int   wet = 0;
        c->bandA[i] = 0.0f;
        if (C[i] > 0.5f) {
            continue;
        }
        if (!c->numLoops) {
            // [C3 decap, QA gal33c] a head surface with no closed rim (the disc faces): the head's blotches still land
            if (keepNeck && Limb_Hash(weld[i], 13) > 0.8f) {
                c->bandA[i] = 0.45f + 0.3f * Limb_Hash(weld[i], 15);
            }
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
        if (neckCut) {
            // [C3 decap] the neck: blood runs a long way - up over the jaw and the face on the head, down the collar
            // on the body - in streaks (vertex columns that run long) with dry gaps between them
            float st = Limb_Hash(weld[i], 11);
            R = st > 0.55f ? 9.0f + 9.0f * st : 4.0f + 4.0f * Limb_Hash(weld[i], 7);
            if (keepNeck) {
                // the head: a solid collar of blood over the jaw line, a few streaks up the face, the wet side further
                vec3_t dv;
                dv[0] = xyz[i * 4] - hRc[0]; dv[1] = xyz[i * 4 + 1] - hRc[1]; dv[2] = xyz[i * 4 + 2] - hRc[2];
                wet = DotProduct(dv, hSide) > 0.0f;
                R   = st > 0.75f ? 6.0f + 8.0f * st : 3.5f + 2.5f * Limb_Hash(weld[i], 7);
                if (wet) {
                    R *= 1.45f;
                }
            }
        }
        if (d2 < R * R) {
            float a = 1.0f - sqrtf(d2) / R;
            c->bandA[i] = a * (0.45f + 0.55f * a) * (0.7f + 0.3f * Limb_Hash(weld[i], 9));
            if (neckCut) {
                c->bandA[i] = 0.35f + 0.65f * c->bandA[i]; // never a faint tint: wet red as far as it runs
            }
        }
        if (keepNeck && (mask & LIMB_JAW) && c->bandA[i] < 0.8f) {
            // [gore109] the smashed jaw: the mouth and chin soaked through, the cheek above in drops
            const limbJaw_t *J = Limb_JawFor(skel, sf);
            int              q;
            for (q = 0; J && q < J->n; q++) {
                if (J->vi[q] == i) {
                    float dj = VectorLength(&J->d[q * 3]) / 3.0f;
                    if (dj > 0.45f || Limb_Hash(weld[i], 17) > 0.55f) {
                        c->bandA[i] = MAX(c->bandA[i], 0.55f + 0.4f * (dj > 1.0f ? 1.0f : dj));
                    }
                    break;
                }
            }
        }
        if (neckCut && keepNeck && c->bandA[i] < 0.55f && Limb_Hash(weld[i], 13) > (wet ? 0.72f : 0.88f)) {
            // [C3 decap] the severed head: spatter over the face, away from the neck too (the blast / the fall) -
            // drops with skin between them, denser on the wet side
            c->bandA[i] = 0.5f + 0.3f * Limb_Hash(weld[i], 15);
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
        if (s_cuts[i].built && s_cuts[i].sf == sf && s_cuts[i].mask == mask && s_cuts[i].numTris == sf->numTriangles
            && (!(mask & LIMB_CHUNK) || !memcmp(s_cuts[i].chunk, s_key, LIMB_NUM_CH))) {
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
        if (k == LIMB_WAIST) {
            // [C3] the torso: the arms / hands cut off the body before the split are left off it (game.dll
            // CoopLimbThrow: s.surfaces[31] bits 0-3 arm cuts, bits 4-5 hand cuts)
            minus = (ent->e.surfaces[31] & 0x0f) | (((ent->e.surfaces[31] >> 4) & 3) << 8);
        }
        memset(s_chunk, 0, LIMB_NUM_CH);
        if (k == LIMB_NECK) {
            // [gore109 coop_headDamage] the severed head's damage, set by game.dll CoopLimbGib: crater bytes on the head
            // (zone 13) in s.surfaces[25..29], zone 63 = the smashed jaw. The craters go on the head .skd.
            int j, any = 0, jaw = 0, face = 0;
            memset(s_faceKey, 0, sizeof(s_faceKey));
            for (j = 0; j < LIMB_NUM_CH; j++) {
                int b = ent->e.surfaces[25 + j];
                if ((b & 63) == LIMB_JAW_ZONE) {
                    jaw = 1;
                } else if (LIMB_IS_FACE(b)) {
                    face = 1;
                    Limb_FaceKeyAdd(b);
                } else if (b) {
                    s_chunk[j] = (byte)b;
                    any        = 1;
                }
            }
            if (any) {
                static const dtiki_t *headTiki;
                if (1) { // every frame (a few meshes): a body drawn in between re-points s_chunkBody at its own mesh
                    int m;
                    headTiki    = ent->e.tiki;
                    s_chunkBody = NULL;
                    for (m = 0; m < headTiki->numMeshes; m++) {
                        skelHeaderGame_t *sh = ri.TIKI_GetSkel(headTiki->mesh[m]);
                        const limbSkd_t  *hs = sh ? Limb_SkdFor(sh) : NULL;
                        if (hs && hs->jawBone >= 0 && hs->zb[13] >= 0) {
                            s_chunkBody = sh; // the head .skd: the one with the face morphs
                            break;
                        }
                    }
                }
                s_lastChunkTiki = NULL; // the body-mesh pick below must run again for the next body
            }
            if (Limb_Dbg() && (any || jaw) && ri.Milliseconds() - s_limbDbgT > 2000) {
                int m;
                s_limbDbgT = ri.Milliseconds();
                ri.Printf(PRINT_ALL, "^~^~^ HDDBG mask ent=%d b=%d %d any=%d jaw=%d chunkBody=%p meshes=%d\n", ent->e.entityNumber,
                          ent->e.surfaces[25], ent->e.surfaces[26], any, jaw, (void *)s_chunkBody, ent->e.tiki->numMeshes);
                for (m = 0; m < ent->e.tiki->numMeshes; m++) {
                    skelHeaderGame_t *sh = ri.TIKI_GetSkel(ent->e.tiki->mesh[m]);
                    const limbSkd_t  *hs = sh ? Limb_SkdFor(sh) : NULL;
                    ri.Printf(PRINT_ALL, "^~^~^ HDDBG  mesh %d skel=%p bones=%d jawBone=%d zbHead=%d\n", m, (void *)sh,
                              sh ? sh->numBones : -1, hs ? hs->jawBone : -9, hs ? hs->zb[13] : -9);
                }
            }
            return LIMB_KEEP | (k << 16) | minus | (any && s_chunkBody ? LIMB_CHUNK : 0) | (jaw ? LIMB_JAW : 0)
                 | (face ? LIMB_FACE : 0);
        }
        return LIMB_KEEP | (k << 16) | minus;
    }
    mask = ent->e.surfaces[31] | (((ent->e.surfaces[30] >> 4) & 0xf) << 8) | ((ent->e.surfaces[30] & 0x04) ? (1 << LIMB_WAIST) : 0)
         | ((ent->e.surfaces[30] & 0x08) ? (1 << LIMB_NECK) : 0)
         | (r_coopLimbTest->integer & LIMB_CUTBITS);
    mask &= LIMB_CUTBITS;
    {
        // C2 craters: s.surfaces[25..29], one byte each (game.dll Sentient::CoopChunkAdd)
        static cvar_t *r_coopChunkTest = NULL;
        int            k, any = 0, face = 0, tv[LIMB_NUM_CH] = {0, 0, 0, 0, 0};
        if (!r_coopChunkTest) {
            r_coopChunkTest = ri.Cvar_Get("r_coopChunkTest", "", CVAR_CHEAT); // dev: "b0 b1 .." crater bytes on everyone
        }
        if (r_coopChunkTest->string[0]) {
            sscanf(r_coopChunkTest->string, "%d %d %d %d %d", &tv[0], &tv[1], &tv[2], &tv[3], &tv[4]);
        }
        for (k = 0; k < LIMB_NUM_CH; k++) {
            s_chunk[k] = (byte)(ent->e.surfaces[25 + k] ? ent->e.surfaces[25 + k] : (tv[k] & 0xff));
            if (LIMB_IS_FACE(s_chunk[k])) {
                if (!face) {
                    memset(s_faceKey, 0, sizeof(s_faceKey));
                }
                face = 1; // a head stage: the head mesh's, not the body's
                Limb_FaceKeyAdd(s_chunk[k]);
                s_chunk[k] = 0;
            }
            any |= s_chunk[k];
        }
        if (face) {
            mask |= LIMB_FACE;
        }
        if (any) {
            mask |= LIMB_CHUNK;
            if (s_lastChunkTiki != ent->e.tiki) {
                int m, best = -1;
                const dtiki_t *bodyTiki = ent->e.tiki;
                s_lastChunkTiki = ent->e.tiki;
                s_chunkBody = NULL;
                for (m = 0; m < bodyTiki->numMeshes; m++) {
                    skelHeaderGame_t  *sh = ri.TIKI_GetSkel(bodyTiki->mesh[m]);
                    skelSurfaceGame_t *ss;
                    int                j, nv = 0;
                    if (!sh) {
                        continue;
                    }
                    for (j = 0, ss = sh->pSurfaces; j < sh->numSurfaces && ss; j++, ss = ss->pNext) {
                        nv += ss->numVerts;
                    }
                    if (nv > best) {
                        best        = nv;
                        s_chunkBody = sh;
                    }
                }
            }
        }
    }
    return mask;
}

static shader_t *s_capShader, *s_bloodShader, *s_coreShader;

// front end, once per mesh: the shader of the wound core this mesh carries, NULL if it carries none
shader_t *R_LimbCoreShader(skelHeaderGame_t *skel, int mask)
{
    shader_t *s;

    if (!(mask & LIMB_FACE) || (!(mask & LIMB_KEEP) && (mask & (1 << LIMB_NECK)))) {
        return NULL; // no head stage, or the head is off this body
    }
    if (!Limb_IsFaceMesh(skel)) {
        return NULL;
    }
    s            = LIMB_FIND_SHADER("coop_headgore");
    s_coreShader = (s && !s->defaultShader) ? s : NULL;
    return s_coreShader;
}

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
    if (s == s_coreShader) return LIMB_PASS_CORE;
    return LIMB_PASS_BODY;
}

qboolean R_LimbIsCapPass(const shader_t *s)
{
    return (qboolean)(R_LimbPassOf(s) != LIMB_PASS_BODY); // any extra pass: not body UVs (no gore ray test)
}

qboolean R_LimbSurfaceHasCap(skelHeaderGame_t *skel, skelSurfaceGame_t *sf, int mask)
{
    limbCut_t *c;
    mask = Limb_ChunkMask(skel, mask);
    c    = Limb_Find(sf, mask);
    Limb_SkdFor(skel); // front end: the .skd read happens here, never on the backend
    // not built yet: say yes so the first frame's cap pass builds it (an empty cap pass emits nothing)
    // [C3 decap] or a soak with no rim (the severed head's blotches): the blood pass must still be queued
    return (qboolean)(!c || c->numLoops > 0 || c->numCEdges > 0 || c->numBand > 0);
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
            const float       *pc = tess.xyz[baseVertex + sp->c];
            P[0] = pa[0] + sp->t * (pb[0] - pa[0]) + sp->u * (pc[0] - pa[0]);
            P[1] = pa[1] + sp->t * (pb[1] - pa[1]) + sp->u * (pc[1] - pa[1]);
            P[2] = pa[2] + sp->t * (pb[2] - pa[2]) + sp->u * (pc[2] - pa[2]);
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

// coop_limbcap.tga is two squares stacked: the stump layout above (v 0..0.5), the crater strip below
static void Limb_CapVert(int vi, const vec3_t p, vec3_t n, float u, float v)
{
    VectorCopy(p, tess.xyz[vi]);
    tess.xyz[vi][3] = 1.0f;
    LIMB_SET_NORMAL(vi, n);
    LIMB_SET_TC(vi, u, 0.5f * v);
}

// crater strip (lower square): u wraps round the crater, v runs down the wound - frayed soaked cloth (0 .. 0.1), raw
// fat and flesh (.. 0.32), dark wet meat darkening to the floor (.. 0.9), then a bone band (0.93 .. 0.99) for ribs
// sh: the depth shade, a MULTIPLY (coop_limbcap's third stage, white on every stump vertex): 1 at the lip, dark at the floor
static void Limb_CapVertC(int vi, const vec3_t p, const vec3_t n, float u, float v, float sh)
{
    VectorCopy(p, tess.xyz[vi]);
    tess.xyz[vi][3] = 1.0f;
    { vec3_t nc; VectorCopy(n, nc); LIMB_SET_NORMAL(vi, nc); }
    LIMB_SET_TC(vi, u, 0.504f + 0.492f * v);
    LIMB_SET_SHADE(vi, sh < 0.0f ? 0.0f : (sh > 1.0f ? 1.0f : sh));
}

// [look pass 4] the wall NEAREST the eye is the one you look down past - its inside faces away from you and sits in the
// hole's own shadow; the far wall faces you. 0 .. 1: how much p is on the near side, times how obliquely the eye looks
// in (straight down into the hole, both walls read alike). LIMB_VIEW_ORIGIN (backEnd.or / .ori viewOrigin): the eye in this entity's model space.
static float Limb_NearWall(const vec3_t cz, const vec3_t nrm, const vec3_t p)
{
    vec3_t e, w;
    float  le, lw, lat;
    VectorSubtract(LIMB_VIEW_ORIGIN, cz, e);
    VectorSubtract(p, cz, w);
    VectorMA(w, -DotProduct(w, nrm), nrm, w);
    le = VectorLength(e);
    VectorMA(e, -DotProduct(e, nrm), nrm, e);
    lat = VectorLength(e);
    lw  = VectorLength(w);
    if (le < 0.01f || lat < 0.01f || lw < 0.01f) return 0.0f;
    lw = DotProduct(w, e) / (lw * lat);
    return lw > 0.0f ? lw * (lat / le) : 0.0f;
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


typedef struct {
    int    ok;
    vec3_t cz, axp, nrm, bx; // centre on the skin, axis point, outward normal, along the bone (model space)
    float  rz;
} limbCrFrame_t;

static void Limb_CraterFrames(const limbCut_t *c, skelHeaderGame_t *skel, limbCrFrame_t *F)
{
    int k;
    for (k = 0; k < LIMB_NUM_CH; k++) {
        limbBone_t B;
        vec3_t     p1, o1;
        F[k].ok = 0;
        if (c->crz[k].zb < 0 || !Limb_Bone(skel, c->crz[k].zb, &B)) continue;
        Limb_ToModel(&B, c->crz[k].c, F[k].cz);
        Limb_ToModel(&B, c->crz[k].o0, F[k].axp);
        VectorSubtract(F[k].cz, F[k].axp, F[k].nrm);
        if (VectorNormalize(F[k].nrm) < 1e-4f) continue;
        VectorCopy(c->crz[k].o0, o1);
        o1[0] += 1.0f;
        Limb_ToModel(&B, o1, p1);
        VectorSubtract(p1, F[k].axp, F[k].bx);
        VectorMA(F[k].bx, -DotProduct(F[k].bx, F[k].nrm), F[k].nrm, F[k].bx);
        if (VectorNormalize(F[k].bx) < 1e-4f) PerpendicularVector(F[k].bx, F[k].nrm);
        F[k].rz = c->crz[k].r * B.s;
        F[k].ok = 1;
    }
}

// the torn cloth lip: every crater-edge split pulled in toward the centre and down into the hole, by a per-split
// amount - the uniform's own triangles curl over the edge (its own texture), frayed, not ruled
static void Limb_CraterLip(const limbCrFrame_t *F, int split, int k, float *P)
{
    vec3_t w;
    float  h = Limb_Hash(split, 53 + k), h2 = Limb_Hash(split, 59 + k);
    VectorSubtract(P, F->cz, w);
    VectorMA(w, -DotProduct(w, F->nrm), F->nrm, w);
    VectorMA(P, -(0.08f + 0.22f * h), w, P);
    VectorMA(P, -(0.06f + 0.22f * h2) * F->rz, F->nrm, P);
}

static int s_crSplitSlot[8192];

// which crater each split is a rim point of (-1 none)
static void Limb_CraterSplitSlots(const limbCut_t *c)
{
    int i, j;
    for (i = 0; i < c->numSplits && i < 8192; i++) s_crSplitSlot[i] = -1;
    for (i = 0; i < c->numCEdges; i++) {
        for (j = 0; j < 2; j++) {
            int e = c->cEdge[i * 3 + j];
            if (e >= 0 && e < 8192) s_crSplitSlot[e] = c->cEdge[i * 3 + 2] & 0xff;
        }
    }
}

// C2: the crater caps of one surface. Per crater (its frame rebuilt from the zone bone this frame): every rim edge
// gets a wall down to a ring 0.3 r in and 28% toward the axis - each ring point from ITS OWN rim point, so the wall
// never comes forward of the rim where the body curves away (offline v11) - and on the FLOOR surface the ring fans to
// one apex 0.75 r deep (every layer fanned made crossing sheets: an open jacket front, offline v12). A non-floor
// layer's own border inside the hole gets no wall (offline v14).
static int Limb_CraterCaps(limbCut_t *c, skelHeaderGame_t *skel, unsigned int baseVertex, unsigned int baseIndex)
{
    int           n = 0, k, i;
    limbCrFrame_t F[LIMB_NUM_CH];

    Limb_CraterFrames(c, skel, F);
    for (k = 0; k < LIMB_NUM_CH; k++) {
        const limbCrFrame_t *f = &F[k];
        vec3_t               ax, ay, d, apexP;
        float                rz, depth, rhoM = 0.0f;
        int                  cnt = 0, full = c->crz[k].full, nM = 0, ribs, face = c->crz[k].face;

        if (!f->ok) continue;
        for (i = 0; i < c->numCEdges; i++) {
            if ((c->cEdge[i * 3 + 2] & 0xff) == k && (full || !(c->cEdge[i * 3 + 2] & 0x100))) cnt++;
        }
        if (!cnt) continue;
        // [look pass 4] ribs off: guessed bars read as a ladder laid over the hole (QA x3); bone hints are texture-only now
        ribs = 0 && full && c->crz[k].size >= 1 && (c->crz[k].zi == 2 || c->crz[k].zi == 3);
        if (tess.numVertexes + cnt * 7 + (ribs ? 3 * 18 : 0) >= SHADER_MAX_VERTEXES
            || baseIndex + n + cnt * 15 + (ribs ? 3 * 90 : 0) >= SHADER_MAX_INDEXES) continue;
        rz    = f->rz;
        depth = (1.15f + 0.15f * c->crz[k].size) * rz; // the floor: a chunk gone, deep for a large one
        VectorCopy(f->bx, ax);
        CrossProduct(f->nrm, ax, ay);
        VectorMA(f->cz, -depth, f->nrm, apexP);
        Limb_CraterSplitSlots(c);
        for (i = 0; i < c->numCEdges; i++) {
            int    e0 = c->cEdge[i * 3], e1 = c->cEdge[i * 3 + 1], sl = c->cEdge[i * 3 + 2], v0, j;
            vec3_t P[2], Fr[2], M[2], nn;
            float  uu[2];
            if ((sl & 0xff) != k || ((sl & 0x100) && !full)) continue;
            for (j = 0; j < 2; j++) {
                int    e = j ? e1 : e0;
                vec3_t la, w;
                float  h = Limb_Hash(e, 61 + k);
                if (e >= 0) {
                    Limb_SplitPos(&c->splits[e], tess.xyz[baseVertex], P[j]);
                    Limb_CraterLip(f, e, k, P[j]); // the same lip the body drew
                } else {
                    VectorCopy(tess.xyz[baseVertex + (-2 - e)], P[j]);
                }
                VectorSubtract(P[j], f->axp, la);
                VectorMA(la, -DotProduct(la, f->nrm), f->nrm, la); // lateral from the axis: inward never overshoots
                VectorSubtract(P[j], f->cz, w);
                VectorMA(w, -DotProduct(w, f->nrm), f->nrm, w);
                uu[j] = atan2f(DotProduct(w, ay), DotProduct(w, ax)) * (3.0f / 6.2832f);
                VectorMA(P[j], -(0.10f + 0.06f * h), la, Fr[j]);           // raw flesh ring under the cloth
                VectorMA(Fr[j], -(0.22f + 0.08f * h) * rz, f->nrm, Fr[j]);
                VectorMA(P[j], -(0.26f + 0.08f * h), la, M[j]);            // the meat wall
                VectorMA(M[j], -(0.75f + 0.15f * h) * rz, f->nrm, M[j]);
                if (face) {
                    // [goreface] the skin's edge hangs down to the core behind it: short, and the dark gap between showed
                    VectorMA(P[j], -(0.16f + 0.08f * h), la, M[j]);
                    VectorMA(M[j], -(1.0f + 0.15f * h) * MIN(rz, 4.5f * f->rz / c->crz[k].r), f->nrm, M[j]);
                }
                if (full) {
                    VectorSubtract(M[j], apexP, w);
                    VectorMA(w, -DotProduct(w, f->nrm), f->nrm, w);
                    rhoM += VectorLength(w);
                    nM++;
                }
            }
            if (uu[1] - uu[0] > 1.5f) uu[1] -= 3.0f; // one edge never spans the wrap
            if (uu[0] - uu[1] > 1.5f) uu[1] += 3.0f;
            v0 = tess.numVertexes;
            for (j = 0; j < 2; j++) { // lip: catches the light, facing up and out
                VectorSubtract(P[j], f->cz, d);
                VectorMA(d, -DotProduct(d, f->nrm), f->nrm, d);
                VectorNormalize(d);
                VectorMA(f->nrm, 0.5f, d, nn);
                VectorNormalize(nn);
                Limb_CapVertC(tess.numVertexes++, P[j], nn, uu[j], 0.0f, 1.0f);
            }
            for (j = 0; j < 2; j++) { // flesh ring: the wall turns in
                VectorSubtract(Fr[j], f->cz, d);
                VectorMA(d, -DotProduct(d, f->nrm), f->nrm, d);
                VectorNormalize(d);
                VectorMA(f->nrm, -0.9f, d, nn);
                VectorNormalize(nn);
                Limb_CapVertC(tess.numVertexes++, Fr[j], nn, uu[j], 0.3f, 0.82f * (1.0f - 0.35f * Limb_NearWall(f->cz, f->nrm, Fr[j])));
            }
            tess.indexes[baseIndex + n++] = v0 + 1; // body boundary runs e0 -> e1: the cap reversed (as the stump's)
            tess.indexes[baseIndex + n++] = v0;
            tess.indexes[baseIndex + n++] = v0 + 2;
            tess.indexes[baseIndex + n++] = v0 + 1;
            tess.indexes[baseIndex + n++] = v0 + 2;
            tess.indexes[baseIndex + n++] = v0 + 3;
            if (face) {
                for (j = 0; j < 2; j++) {
                    VectorSubtract(M[j], f->cz, d);
                    VectorMA(d, -DotProduct(d, f->nrm), f->nrm, d);
                    VectorNormalize(d);
                    VectorMA(f->nrm, -0.6f, d, nn);
                    VectorNormalize(nn);
                    Limb_CapVertC(tess.numVertexes++, M[j], nn, uu[j], 0.55f, 0.55f);
                }
                tess.indexes[baseIndex + n++] = v0 + 3;
                tess.indexes[baseIndex + n++] = v0 + 2;
                tess.indexes[baseIndex + n++] = v0 + 4;
                tess.indexes[baseIndex + n++] = v0 + 3;
                tess.indexes[baseIndex + n++] = v0 + 4;
                tess.indexes[baseIndex + n++] = v0 + 5;
            }
            if (full) {
                for (j = 0; j < 2; j++) {
                    VectorSubtract(M[j], f->cz, d);
                    VectorMA(d, -DotProduct(d, f->nrm), f->nrm, d);
                    VectorNormalize(d);
                    VectorMA(f->nrm, -0.6f, d, nn);
                    VectorNormalize(nn);
                    Limb_CapVertC(tess.numVertexes++, M[j], nn, uu[j], 0.62f, 0.5f * (1.0f - 0.6f * Limb_NearWall(f->cz, f->nrm, M[j])));
                }
                Limb_CapVertC(tess.numVertexes++, apexP, f->nrm, 0.5f * (uu[0] + uu[1]), 0.9f, 0.26f);
                tess.indexes[baseIndex + n++] = v0 + 3;
                tess.indexes[baseIndex + n++] = v0 + 2;
                tess.indexes[baseIndex + n++] = v0 + 4;
                tess.indexes[baseIndex + n++] = v0 + 3;
                tess.indexes[baseIndex + n++] = v0 + 4;
                tess.indexes[baseIndex + n++] = v0 + 5;
                tess.indexes[baseIndex + n++] = v0 + 5;
                tess.indexes[baseIndex + n++] = v0 + 4;
                tess.indexes[baseIndex + n++] = v0 + 6;
            }
        }
        // ribs: three pale ridges across a chest crater's floor, around the body (perpendicular to the spine),
        // following the bowl (a cone from the apex to the meat wall) a touch proud of it - embedded, never floating
        if (ribs && nM) {
            int r;
            rhoM /= nM;
            for (r = 0; r < 2; r++) { // QA: three read as a ladder laid over the hole
                float  xo = (r - 0.5f) * 0.36f * rhoM + (Limb_Hash(r, 71 + k) - 0.5f) * 0.1f * rhoM;
                float  rr = 0.055f * rz, half = 0.5f * rhoM;
                int    p, b0 = tess.numVertexes;
                if (rr < 0.3f) rr = 0.3f;
                if (fabsf(xo) > 0.8f * rhoM) continue;
                for (p = 0; p < 6; p++) { // 6 stations along the rib, 3 verts round each
                    float  s = -half + 2.0f * half * p / 5.0f, rho = sqrtf(s * s + xo * xo), dd, a;
                    vec3_t cp;
                    int    q;
                    dd = depth - (depth - (0.75f + 0.07f) * rz) * (rho / rhoM < 1.0f ? rho / rhoM : 1.0f);
                    dd += 0.015f * rz; // the centre sunk: only the top of the rib shows, a ridge in the meat
                    VectorMA(f->cz, -dd, f->nrm, cp);
                    VectorMA(cp, xo, ax, cp);
                    VectorMA(cp, s, ay, cp);
                    for (q = 0; q < 3; q++) {
                        vec3_t rd, pp;
                        a = q * 2.0944f;
                        VectorScale(f->nrm, cosf(a), rd);
                        VectorMA(rd, sinf(a), ax, rd);
                        VectorMA(cp, rr * (0.85f + 0.3f * Limb_Hash(p * 3 + q, 73 + r)), rd, pp);
                        Limb_CapVertC(tess.numVertexes++, pp, rd, (float)p / 5.0f, q == 0 ? 0.94f : 0.98f, 0.45f);
                    }
                }
                for (p = 0; p < 5; p++) {
                    int q;
                    for (q = 0; q < 3; q++) {
                        int a0 = b0 + p * 3 + q, a1 = b0 + p * 3 + (q + 1) % 3, c0 = a0 + 3, c1 = a1 + 3;
                        tess.indexes[baseIndex + n++] = a0;
                        tess.indexes[baseIndex + n++] = c0;
                        tess.indexes[baseIndex + n++] = a1;
                        tess.indexes[baseIndex + n++] = a1;
                        tess.indexes[baseIndex + n++] = c0;
                        tess.indexes[baseIndex + n++] = c1;
                    }
                }
            }
        }
    }
    return n;
}

// one relief of a head stage: rigid on the head bone, REL_NT triangles
static int Limb_RelEmit(const limbFace_t *f, const limbBone_t *B, int place, int depth, unsigned int baseIndex)
{
    int                   t = place == 0 ? 0 : (place <= 2 ? 1 : place - 1), i, j, k, v, n = 0, first = tess.numVertexes;
    const unsigned short *D  = &s_relDepth[(t * 3 + depth) * REL_NV];
    const signed char    *Nr = &s_relNrm[(t * 3 + depth) * REL_NV * 3];
    const float          *cell = s_relCell[t][depth];
    vec3_t                c, e1, e2;
    float                 side, rc, ext = s_relR[depth] * REL_OVER;

    if (first + REL_NV >= SHADER_MAX_VERTEXES || baseIndex + REL_NT * 3 >= SHADER_MAX_INDEXES) {
        return 0;
    }
    Limb_RelFrame(place, c, e1, e2, &side);
    rc = Limb_RelSkin(f, c, side);
    for (v = 0; v < REL_NV; v++) {
        int    ring = v ? (v - 1) / REL_NS + 1 : 0, sp = v ? (v - 1) % REL_NS : 0;
        float  rho = ring ? ext * (0.12f + 0.88f * (ring - 1) / (REL_NR - 1)) : 0.0f;
        float  an  = 2.0f * (float)M_PI * (sp + ((ring & 1) ? 0.5f : 0.0f)) / REL_NS, x = cosf(an), y = sinf(an);
        float  a = rho / rc, R, q, dep = D[v] * 0.001f;
        vec3_t d, m, p, n0, nw;

        for (i = 0; i < 3; i++) d[i] = cosf(a) * c[i] + sinf(a) * (x * e1[i] + y * e2[i]);
        // the shallowest skin round about: an eye socket or a nostril beside the hole never shows it through
        R = Limb_RelSkin(f, d, side);
        for (k = 0; k < 4; k++) {
            const float *e = k < 2 ? e1 : e2;
            VectorMA(d, (k & 1) ? -0.06f : 0.06f, e, m);
            q = Limb_RelSkin(f, m, side);
            R = MIN(R, q);
        }
        R = MAX(R, rc * 0.6f);
        if (rho > 1.15f * s_relR[depth]) {
            dep += 0.15f * (rho - 1.15f * s_relR[depth]); // past the hole it sinks away under the skin
        }
        for (i = 0; i < 3; i++) p[i] = s_faceMid[i] + d[i] * (i == 2 ? side : 1.0f) * (R - dep);
        VectorSet(n0, Nr[v * 3] / 127.0f, Nr[v * 3 + 1] / 127.0f, Nr[v * 3 + 2] / 127.0f * side);
        for (j = 0; j < 3; j++) {
            nw[j] = n0[0] * B->M[0][j] + n0[1] * B->M[1][j] + n0[2] * B->M[2][j];
        }
        VectorNormalize(nw);
        Limb_ToModel(B, p, m);
        VectorCopy(m, tess.xyz[first + v]);
        tess.xyz[first + v][3] = 1.0f;
        LIMB_SET_NORMAL(first + v, nw);
        LIMB_SET_TC(first + v, cell[0] + cell[2] * (0.5f + 0.4925f * x * rho / ext), cell[1] + cell[2] * (0.5f + 0.4925f * y * rho / ext));
    }
#define RT(A, B2, C2)                                                                                                   \
    {                                                                                                                  \
        tess.indexes[baseIndex + n++] = first + (side > 0.0f ? (C2) : (A));                                            \
        tess.indexes[baseIndex + n++] = first + (B2);                                                                  \
        tess.indexes[baseIndex + n++] = first + (side > 0.0f ? (A) : (C2));                                            \
    }
    for (j = 0; j < REL_NS; j++) RT(0, 1 + j, 1 + (j + 1) % REL_NS);
    for (i = 1; i < REL_NR; i++) {
        int a = 1 + (i - 1) * REL_NS, b = a + REL_NS;
        for (j = 0; j < REL_NS; j++) {
            int j1 = (j + 1) % REL_NS;
            if (i & 1) {
                RT(a + j, b + j, b + j1);
                RT(a + j, b + j1, a + j1);
            } else {
                RT(a + j, b + j, a + j1);
                RT(a + j1, b + j, b + j1);
            }
        }
    }
#undef RT
    tess.numVertexes += REL_NV;
    return n;
}

// what lies in the wounds of this head: rigid on the head bone, one draw a head. The destroyed face = the whole core
// (FACE_NT triangles); else a relief for every place that was hit, and the core's lower part for a broken jaw.
static int Limb_FaceCore(skelHeaderGame_t *skel, unsigned int baseIndex)
{
    const limbFace_t *f  = Limb_FaceFor(skel);
    const limbSkd_t  *sk = Limb_SkdFor(skel);
    limbBone_t        B;
    int               i, j, k, n = 0, first;

    if (!f->face || !sk || !Limb_Bone(skel, sk->zb[13], &B)) {
        return 0;
    }
    for (k = 0; k < LIMB_NUM_CH && s_faceKey[k]; k++) {
        int code = LIMB_FACE_CODE(s_faceKey[k]), mir = s_faceKey[k] == LIMB_FACE_MIRR ? FACE_NV * 3 : 0;

        if (mir) code = 0;
        if (code != 0 && code != 3) {
            n += Limb_RelEmit(f, &B, (code - 1) / 3, (code - 1) % 3, baseIndex + n);
            continue;
        }
        first = tess.numVertexes;
        if (first + FACE_NV >= SHADER_MAX_VERTEXES || baseIndex + n + FACE_NT * 3 >= SHADER_MAX_INDEXES) {
            break;
        }
        for (i = 0; i < FACE_NV; i++) {
            const float *q = &f->nrm[mir + i * 3];
            vec3_t       nw, p;

            for (j = 0; j < 3; j++) {
                nw[j] = q[0] * B.M[0][j] + q[1] * B.M[1][j] + q[2] * B.M[2][j];
            }
            VectorNormalize(nw);
            Limb_ToModel(&B, &f->xyz[mir + i * 3], p);
            VectorCopy(p, tess.xyz[first + i]);
            tess.xyz[first + i][3] = 1.0f;
            LIMB_SET_NORMAL(first + i, nw);
            LIMB_SET_TC(first + i, s_faceTc[i * 2] / 8192.0f, s_faceTc[i * 2 + 1] / 8192.0f);
        }
        for (i = 0; i < FACE_NT; i++) {
            const unsigned short *t = &s_faceTri[i * 3];

            if (code == 3 && (s_faceXyz[t[0] * 3] > 6.8f * 512 || s_faceXyz[t[1] * 3] > 6.8f * 512 || s_faceXyz[t[2] * 3] > 6.8f * 512)) {
                continue; // the broken jaw: nothing above the palate
            }
            for (j = 0; j < 3; j++) tess.indexes[baseIndex + n++] = first + t[mir ? 2 - j : j]; // mirrored: turned round
        }
        tess.numVertexes += FACE_NV;
    }
    return n;
}

int R_LimbEmit(skelHeaderGame_t *skel, skelSurfaceGame_t *sf, int mask, int pass, unsigned int baseVertex,
               unsigned int baseIndex)
{
    limbCut_t *c;
    int        i, n = 0, l, nv = sf->numVerts;

    if (pass == LIMB_PASS_CORE) {
        return Limb_FaceCore(skel, baseIndex);
    }
    if ((mask & LIMB_JAW) && !((mask & LIMB_FACE) && Limb_IsFaceMesh(skel))) {
        Limb_JawDisplace(skel, sf, baseVertex);
    }
    mask = Limb_ChunkMask(skel, mask);
    c    = Limb_Find(sf, mask);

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
            if (c->splits[i].u > 0.0f) {
                LIMB_BARY_VERT(first + i, baseVertex + c->splits[i].a, baseVertex + c->splits[i].b,
                               baseVertex + c->splits[i].c, c->splits[i].t, c->splits[i].u);
            } else {
                LIMB_LERP_VERT(first + i, baseVertex + c->splits[i].a, baseVertex + c->splits[i].b, c->splits[i].t);
            }
            if (sc >= 0 && c->inLoop[sc]) {
                VectorCopy(&c->rimP[sc * 3], tess.xyz[first + i]);
            }
        }
        if (c->numCEdges) {
            limbCrFrame_t F[LIMB_NUM_CH];
            Limb_CraterFrames(c, skel, F);
            Limb_CraterSplitSlots(c);
            for (i = 0; i < c->numSplits && i < 8192; i++) {
                int k = s_crSplitSlot[i];
                if (k >= 0 && k < LIMB_NUM_CH && F[k].ok) {
                    Limb_CraterLip(&F[k], i, k, tess.xyz[first + i]);
                }
            }
        }
        tess.numVertexes += c->numSplits;
        if (pass == LIMB_PASS_BLOOD) {
            for (i = 0; i < nv; i++) {
                LIMB_SET_BLOOD(baseVertex + i, c->bandA[i]);
            }
            for (i = 0; i < c->numSplits; i++) {
                LIMB_SET_BLOOD(first + i, c->splitA ? c->splitA[i] : 1.0f);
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
    if (c->numCEdges) {
        n += Limb_CraterCaps(c, skel, baseVertex, baseIndex + n);
    }
    return n;
}
