/*
[goremirror, bug-13898] ONE HALF-FACE SHEET, TWO CHEEKS

The heads of the converted disc soldiers wear one half-face sheet on both sides (84-100 % of the right side's vertices
have the left side's texture coordinates), so a wound painted into the sheet showed on both cheeks. Such a man gets a
second painted copy of the sheet for the other side of his head (the twin, side 1), and his head is drawn in two parts,
each with its own copy. Everything else about him (body, stock heads, stock headgear) is drawn as before.

When: only when a mark lands on the HEAD of a sheet that is not known by name as stock skin or headgear, and the same
texel really is worn at the mirrored place of the other side (tested at the hit, no list of names).
Room: a twin only ever takes a FREE slot. When the table is full, a twin gives its slot back before anybody's wounds are
thrown away: its marks move to the main copy and show on both sides again (R_GoreDemoteTwin).

Included by both renderers' tr_gore.c after R_GoreApplyStamp.
*/

#define GORE_MIRROR_NEAR   2.2f // a mark this close to the middle reaches over the nose line: its rest is painted on the other copy
#define GORE_MIRROR_CENTRE 0.3f // on the line itself, where its place on the other copy cannot be worked out: the same mark on both
#define GORE_MIRROR_REACH  1.2f // [bug-13930] how far a mark reaches around its middle (units), for the question whose sheet it touches

static cvar_t      *r_goreMirrorFix;
static int          s_goreMirrorMiss, s_goreMirrorDemoted, s_goreMirrorMade;
static byte         s_goreTriSide[SHADER_MAX_INDEXES / 3 + 1];
static int          s_goreTriSides; // triangles of tess the table covers, 0 = nothing to split
static glIndex_t    s_goreSplitIdx[SHADER_MAX_INDEXES];

static goreInstance_t *R_GoreTwinOf(const goreInstance_t *inst)
{
    int i;

    if (!s_goreTwinCount || !inst || !inst->inuse || inst->side) {
        return NULL;
    }
    for (i = 0; i < GORE_MAX_INSTANCES; i++) {
        goreInstance_t *t = &s_goreInstances[i];

        if (t->inuse && t->side && t->entityNumber == inst->entityNumber && t->baseImage == inst->baseImage) {
            return t;
        }
    }
    return NULL;
}

// the marks only the twin has go to the main copy (they show on both sides from now on, none is lost)
static void R_GoreTwinToMain(const goreStampRec_t *stamps, int num, goreInstance_t *main)
{
    int i;

    for (i = 0; i < num; i++) {
        if (stamps[i].only == 2) {
            goreStampRec_t rec = stamps[i];

            rec.only = 0;
            R_GoreApplyStamp(main, &rec);
        }
    }
}

static goreInstance_t *R_GoreDemoteTwin(void)
{
    goreInstance_t *t = NULL;
    int             i, k;

    if (!s_goreTwinCount) {
        return NULL;
    }
    for (i = 0; i < GORE_MAX_INSTANCES; i++) {
        if (s_goreInstances[i].inuse && s_goreInstances[i].side && (!t || s_goreInstances[i].lastUseFrame < t->lastUseFrame)) {
            t = &s_goreInstances[i];
        }
    }
    if (!t) {
        return NULL;
    }
    for (k = 0; k < GORE_MAX_INSTANCES; k++) {
        goreInstance_t *m = &s_goreInstances[k];

        if (m->inuse && !m->side && m->entityNumber == t->entityNumber && m->baseImage == t->baseImage) {
            R_GoreTwinToMain(t->stamps, t->numStamps, m);
            break;
        }
    }
    s_goreMirrorDemoted++;
    if (r_goreDebug && r_goreDebug->integer) {
        ri.Printf(PRINT_ALL, "^~^~^ GORE MIRROR ent %d gives its second copy back, slots full (%d so far)\n", t->entityNumber, s_goreMirrorDemoted);
    }
    R_GoreFreeInstance(t);
    return t;
}

static goreInstance_t *R_GoreMakeTwin(goreInstance_t *inst)
{
    goreInstance_t *t;
    int             i;

    s_goreMakeSide = 1;
    t              = R_GoreAcquireInstance(inst->entityNumber, inst->baseImage);
    s_goreMakeSide = 0;
    if (!t) {
        return NULL;
    }
    for (i = 0; i < inst->numStamps; i++) {
        int k = inst->numStamps < GORE_MAX_STAMPS ? i : (inst->stampHead + i) % GORE_MAX_STAMPS; // oldest first

        if (inst->stamps[k].only != 1) {
            R_GoreApplyStamp(t, &inst->stamps[k]);
        }
    }
    s_goreMirrorMade++;
    return t;
}

// every mark goes through here: to the one copy there is, to both, or to the side that was hit
static void R_GoreApplySided(goreInstance_t *inst, goreStampRec_t *rec)
{
    goreMirror_t    m    = s_goreMirror;
    goreInstance_t *twin = R_GoreTwinOf(inst);
    int             i, active = 0;

    s_goreMirror.on = qfalse;
    rec->only       = 0;
    if (m.on && (m.reflect || fabs(m.lat) >= GORE_MIRROR_CENTRE)) {
        if (!twin) {
            twin = R_GoreMakeTwin(inst);
            if (r_goreDebug && r_goreDebug->integer) {
                for (i = 0; i < GORE_MAX_INSTANCES; i++) {
                    active += s_goreInstances[i].inuse ? 1 : 0;
                }
                if (twin) {
                    ri.Printf(PRINT_ALL, "^~^~^ GORE MIRROR ent %d: second copy of %s %dx%d (%d of %d slots, %d second copies, made %d)\n",
                        inst->entityNumber, inst->baseImage->imgName, twin->width, twin->height, active, GORE_MAX_INSTANCES, s_goreTwinCount,
                        s_goreMirrorMade);
                }
            }
            if (!twin) {
                s_goreMirrorMiss++;
                if (r_goreDebug && r_goreDebug->integer) {
                    ri.Printf(PRINT_ALL, "^~^~^ GORE MIRROR ent %d: no room for a second copy, the mark shows on both sides (%d so far, %d of %d slots)\n",
                        inst->entityNumber, s_goreMirrorMiss, active, GORE_MAX_INSTANCES);
                }
            }
        }
        if (twin) {
            goreStampRec_t rest = *rec;

            rec->only = m.side ? 2 : 1;
            R_GoreApplyStamp(m.side ? twin : inst, rec);
            if (m.reflect && fabs(m.lat) < GORE_MIRROR_NEAR) {
                rest.u    = m.ru;
                rest.v    = m.rv;
                rest.only = 3;
                R_GoreApplyStamp(m.side ? inst : twin, &rest);
            }
            return;
        }
    }
    R_GoreApplyStamp(inst, rec);
    if (twin) {
        R_GoreApplyStamp(twin, rec);
    }
}

static float R_GoreLateral(const float *p)
{
    vec3_t d;

    VectorSubtract(p, s_goreHead, d);
    return DotProduct(d, s_goreHead + 8);
}

/*
Is the texel (u,v) of this hit, or one its mark reaches, also worn at the mirrored place of the other side of the head? tri = the hit triangle's first
index, at = the hit on the surface (model space). [bug-13930] The mark reaches further than its middle: the chin and mouth
patch of the European Assault heads is a surface with texels of its own, but a mark on its edge paints the shared cheek too,
so nine points are asked, in every surface of this man drawn so far (tess holds one entity only).
*/
static void R_GoreMirrorTest(goreMirror_t *m, const image_t *image, int tri, const float *at, float u, float v)
{
    vec3_t mir, e1, e2;
    float  lat, g11, g12, g22, z1, z2, det, pu[9], pv[9], texels;
    int    i, k;

    Com_Memset(m, 0, sizeof(*m));
    if (!r_goreMirrorFix) {
        r_goreMirrorFix = ri.Cvar_Get("r_goreMirrorFix", "1", 0);
    }
    if (!r_goreMirrorFix->integer || !R_GoreHeadPoint(at) || R_GoreDiffuseIsSkin(image) || R_GoreDiffuseIsHeadgear(image)) {
        return;
    }
    lat = R_GoreLateral(at);
    VectorMA(at, -2.0f * lat, s_goreHead + 8, mir);
    texels = R_GoreTriTexels(image, tess.indexes[tri], tess.indexes[tri + 1], tess.indexes[tri + 2]);
    for (k = 0; k < 9; k++) { // the middle first, then a ring around it
        float a = (float)k * 0.785398f, reach = k ? GORE_MIRROR_REACH * texels : 0.0f;

        pu[k] = u + (float)cos(a) * reach / (float)image->uploadWidth;
        pv[k] = v + (float)sin(a) * reach / (float)image->uploadHeight;
    }
    for (i = 0; i + 2 < tess.numIndexes && !m->on; i += 3) {
        int          i0 = tess.indexes[i], i1 = tess.indexes[i + 1], i2 = tess.indexes[i + 2];
        const float *v0 = tess.xyz[i0], *v1 = tess.xyz[i1], *v2 = tess.xyz[i2];
        const float *t0 = GORE_TC(i0), *t1 = GORE_TC(i1), *t2 = GORE_TC(i2);
        float        d, b, c;
        vec3_t       q;

        if (i == tri || (R_GoreLateral(v0) + R_GoreLateral(v1) + R_GoreLateral(v2)) * lat > 0) {
            continue;
        }
        d = (t1[0] - t0[0]) * (t2[1] - t0[1]) - (t2[0] - t0[0]) * (t1[1] - t0[1]);
        if (fabs(d) < 1e-9f) {
            continue;
        }
        VectorSubtract(v1, v0, e1);
        VectorSubtract(v2, v0, e2);
        for (k = 0; k < 9; k++) {
            b = ((pu[k] - t0[0]) * (t2[1] - t0[1]) - (t2[0] - t0[0]) * (pv[k] - t0[1])) / d;
            c = ((t1[0] - t0[0]) * (pv[k] - t0[1]) - (pu[k] - t0[0]) * (t1[1] - t0[1])) / d;
            if (b < -0.1f || c < -0.1f || b + c > 1.1f) {
                continue;
            }
            VectorMA(v0, b, e1, q);
            VectorMA(q, c, e2, q);
            if (Distance(q, mir) < (k ? 3.0f + GORE_MIRROR_REACH : 3.0f)) {
                m->on = qtrue;
                break;
            }
        }
    }
    if (!m->on) {
        return;
    }
    m->lat  = lat;
    m->side = lat > 0 ? 1 : 0;

    // where the mark's middle would lie on the other copy: across the nose line by the same way (only used close to it)
    {
        int          i0 = tess.indexes[tri], i1 = tess.indexes[tri + 1], i2 = tess.indexes[tri + 2];
        const float *t0 = GORE_TC(i0), *t1 = GORE_TC(i1), *t2 = GORE_TC(i2);

        VectorSubtract(tess.xyz[i1], tess.xyz[i0], e1);
        VectorSubtract(tess.xyz[i2], tess.xyz[i0], e2);
        g11 = DotProduct(e1, e1);
        g12 = DotProduct(e1, e2);
        g22 = DotProduct(e2, e2);
        z1  = DotProduct(e1, s_goreHead + 8);
        z2  = DotProduct(e2, s_goreHead + 8);
        det = g11 * g22 - g12 * g12;
        if (det > 1e-9f) {
            float a = (z1 * g22 - z2 * g12) / det, b = (g11 * z2 - g12 * z1) / det;
            float pp = a * z1 + b * z2; // squared length of the side axis laid into the triangle

            if (pp > 0.15f) {
                float s = -2.0f * lat / pp;

                m->ru      = u + s * (a * (t1[0] - t0[0]) + b * (t2[0] - t0[0]));
                m->rv      = v + s * (a * (t1[1] - t0[1]) + b * (t2[1] - t0[1]));
                m->reflect = qtrue;
            }
        }
    }
}

// does this man have a second copy at all (RB_SkelMesh asks before it looks up the head bone)
qboolean R_GoreHasTwin(int entityNumber)
{
    int i;

    if (!s_goreTwinCount || entityNumber < 0 || entityNumber >= GORE_MAX_ENTNUM || !s_goreEntityHas[entityNumber]) {
        return qfalse;
    }
    for (i = 0; i < GORE_MAX_INSTANCES; i++) {
        if (s_goreInstances[i].inuse && s_goreInstances[i].side && s_goreInstances[i].entityNumber == entityNumber) {
            return qtrue;
        }
    }
    return qfalse;
}

// RB_SkelMesh tail: note which triangles of the surface just written belong to the other side of the head
void R_GoreSideSurface(int entityNumber, int baseIndex, const float *head)
{
    const image_t *diffuse;
    qboolean       any = qfalse;
    int            i, n;

    if (!s_goreTwinCount || !head || !r_goreUV || !r_goreUV->integer || (backEnd.refdef.rdflags & RDF_NOWORLDMODEL)) {
        return;
    }
    diffuse = R_GoreShaderDiffuse(tess.shader);
    for (i = 0; i < GORE_MAX_INSTANCES; i++) {
        if (s_goreInstances[i].inuse && s_goreInstances[i].side && s_goreInstances[i].entityNumber == entityNumber
            && s_goreInstances[i].baseImage == diffuse) {
            break;
        }
    }
    if (i == GORE_MAX_INSTANCES) {
        return;
    }
    s_goreHead = head;
    n          = tess.numIndexes / 3;
    if (s_goreTriSides < baseIndex / 3) {
        Com_Memset(s_goreTriSide + s_goreTriSides, 0, baseIndex / 3 - s_goreTriSides);
    }
    for (i = baseIndex / 3; i < n; i++) {
        const float *v0 = tess.xyz[tess.indexes[i * 3]], *v1 = tess.xyz[tess.indexes[i * 3 + 1]], *v2 = tess.xyz[tess.indexes[i * 3 + 2]];
        vec3_t       mid;

        mid[0]           = (v0[0] + v1[0] + v2[0]) * (1.0f / 3.0f);
        mid[1]           = (v0[1] + v1[1] + v2[1]) * (1.0f / 3.0f);
        mid[2]           = (v0[2] + v1[2] + v2[2]) * (1.0f / 3.0f);
        s_goreTriSide[i] = (R_GoreHeadPoint(mid) && R_GoreLateral(mid) > 0) ? 1 : 0;
        any              = (qboolean)(any || s_goreTriSide[i]);
    }
    if (any || s_goreTriSides) {
        s_goreTriSides = n;
    }
}

// RB_BeginSurface: a new batch, nothing noted yet
void R_GoreSplitReset(void)
{
    s_goreTriSides = 0;
    s_goreDrawSide = 0;
}

// RB_EndSurface, in place of the stage iterator: qfalse = nothing to split, draw as always
qboolean R_GoreSplitDraw(void)
{
    int i, n = tess.numIndexes / 3, sides = s_goreTriSides, n0 = 0, n1 = 0, total = tess.numIndexes;

    s_goreTriSides = 0;
    if (!sides || !s_goreTwinCount || tess.shader->numDeforms) {
        return qfalse;
    }
    for (i = 0; i < n; i++) {
        if (i >= sides || !s_goreTriSide[i]) {
            n0 += 3;
        }
    }
    if (n0 == n * 3) {
        return qfalse;
    }
    n1 = n0;
    n0 = 0;
    for (i = 0; i < n; i++) {
        int *w = (i < sides && s_goreTriSide[i]) ? &n1 : &n0;

        s_goreSplitIdx[*w]     = tess.indexes[i * 3];
        s_goreSplitIdx[*w + 1] = tess.indexes[i * 3 + 1];
        s_goreSplitIdx[*w + 2] = tess.indexes[i * 3 + 2];
        *w += 3;
    }
    if (n0) {
        Com_Memcpy(tess.indexes, s_goreSplitIdx, n0 * sizeof(glIndex_t));
        tess.numIndexes = n0;
        tess.currentStageIteratorFunc();
    }
    Com_Memcpy(tess.indexes, s_goreSplitIdx + n0, (n1 - n0) * sizeof(glIndex_t));
    tess.numIndexes = n1 - n0;
    s_goreDrawSide  = 1;
    tess.currentStageIteratorFunc();
    s_goreDrawSide = 0;
    Com_Memcpy(tess.indexes, s_goreSplitIdx, n1 * sizeof(glIndex_t));
    tess.numIndexes = total;
    return qtrue;
}
