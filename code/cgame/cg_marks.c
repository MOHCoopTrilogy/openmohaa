/*
===========================================================================
Copyright (C) 2024 the OpenMoHAA team

This file is part of OpenMoHAA source code.

OpenMoHAA source code is free software; you can redistribute it
and/or modify it under the terms of the GNU General Public License as
published by the Free Software Foundation; either version 2 of the License,
or (at your option) any later version.

OpenMoHAA source code is distributed in the hope that it will be
useful, but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with OpenMoHAA source code; if not, write to the Free Software
Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA  02110-1301  USA
===========================================================================
*/

// DESCRIPTION:
// wall marks

#include "cg_local.h"

/*
===================================================================

MARK POLYS

===================================================================
*/

#define MAX_MARK_FRAGMENTS 128
#define MAX_MARK_POINTS    384

static vec3_t   cg_vEntAngles;
static vec3_t   cg_vEntOrigin;
static vec3_t   cg_fEntAxis[3];
static qboolean cg_bEntAnglesSet;

static int      cg_iLastEntIndex;
static int      cg_iLastEntTime;
static qboolean cg_bLastEntValid;

markPoly_t *cg_freeMarkPolys; // single linked list
markObj_t   cg_activeMarkObjs;
markObj_t  *cg_freeMarkObjs;
treadMark_t cg_treadMarks[MAX_TREAD_MARKS];

markPoly_t *cg_markPolys;
int         cg_iNumMarkPolys;
markObj_t  *cg_markObjs;
int         cg_iNumFreeMarkObjs;
int         cg_iMinFreeMarkObjs;
qboolean    cg_bMarksInitialized;
cvar_t     *cg_treadmark_test;

vec3_t vec_upwards = {0, 0, 1};

typedef struct cg_impactmarkinfo_s {
    vec3_t axis[3];
    vec3_t origin;
    float  fSCenter;
    float  fTCenter;
    float  texCoordScaleS;
    float  texCoordScaleT;
    byte   colors[4];
    int    leafnum;
} cg_impactmarkinfo_t;

typedef struct cg_treadmarkinfo_s {
    treadMark_t *pTread;
    vec3_t       vDirection;
    vec3_t       vRight;
    float        fStartDist;
    float        fStartTex;
    float        fStartAlpha;
    float        fLeftStartDist;
    float        fRightStartDist;
    float        fRightCenterDist;
    float        fLeftTexScale;
    float        fRightTexScale;
    float        fCenterTexScale;
    float        fLeftAlphaScale;
    float        fRightAlphaScale;
    float        fCenterAlphaScale;
    float        fOOWidth;
    float        fOODoubleWidth;
    byte         colors[4];
    int          leafnum;
} cg_treadmarkinfo_t;

// HZM coop [standins r8c] set by CG_ImpactMark for a disc decal (cg_hzm_byofx.c): the next fragment search also
// marks triangle meshes - the own-disc Frontline / EA maps are built of them and renderer_opengl2's R_MarkFragments
// skips SF_TRIANGLES unless r_marksOnTriangleMeshes is set (bug-11748), so no disc bullet hole ever showed
static int s_byoTriMarks;

int CG_GetMarkFragments(
    int             numVerts,
    const vec3_t   *pVerts,
    const vec3_t    vProjection,
    const vec3_t   *pPointBuffer,
    markFragment_t *pFragmentBuffer,
    float           fRadiusSquared
)
{
    int             i, j;
    int             iNumEnts;
    int             iCurrPoints, iCurrFragments;
    int             iCurrMaxPoints, iCurrMaxFragments;
    int             iNewPoints, iNewFragments;
    clipHandle_t    cmodel;
    vec3_t          vProjectionDir;
    vec3_t          vMins, vMaxs;
    vec3_t          vTemp;
    vec3_t          vAngles, vOrigin;
    const vec3_t   *pCurrPoint;
    centity_t      *pEntList[64];
    entityState_t  *pEnt;
    markFragment_t *pCurrFragment;
    markFragment_t *pFragment;

    {
        cvar_t *pTri = NULL;
        if (s_byoTriMarks) {
            s_byoTriMarks = 0;
            pTri          = cgi.Cvar_Get("r_marksOnTriangleMeshes", "0", CVAR_ARCHIVE);
            if (pTri->integer) {
                pTri = NULL; // already on: nothing to raise or restore
            } else {
                cgi.Cvar_Set("r_marksOnTriangleMeshes", "1");
            }
        }
        iNewFragments = cgi.R_MarkFragments(
            numVerts,
            pVerts,
            vProjection,
            MAX_MARK_POINTS,
            (float *)pPointBuffer,
            MAX_MARK_FRAGMENTS,
            pFragmentBuffer,
            fRadiusSquared
        );
        if (pTri) {
            cgi.Cvar_Set("r_marksOnTriangleMeshes", "0");
        }
    }

    if (iNewFragments > MAX_MARK_FRAGMENTS) {
        return iNewFragments;
    }

    iNewPoints = 0;
    for (i = 0, pFragment = pFragmentBuffer; i < iNewFragments; i++, pFragment++) {
        iNewPoints += pFragment->numPoints;
    }

    if (iNewPoints >= MAX_MARK_POINTS) {
        return iNewFragments;
    }

    iCurrPoints       = iNewPoints;
    iCurrFragments    = iNewFragments;
    iCurrMaxPoints    = MAX_MARK_POINTS - iNewPoints;
    iCurrMaxFragments = MAX_MARK_FRAGMENTS - iNewFragments;
    pCurrPoint        = &pPointBuffer[iNewPoints];
    pCurrFragment     = &pFragmentBuffer[iNewFragments];

    VectorNormalize2(vProjection, vProjectionDir);
    ClearBounds(vMins, vMaxs);

    for (i = 0; i < numVerts; i++) {
        AddPointToBounds(pVerts[i], vMins, vMaxs);
        VectorAdd(pVerts[i], vProjection, vTemp);
        AddPointToBounds(vTemp, vMins, vMaxs);
        VectorMA(pVerts[i], -20.0f, vProjectionDir, vTemp);
        AddPointToBounds(vTemp, vMins, vMaxs);
    }

    iNumEnts = CG_GetBrushEntitiesInBounds(ARRAY_LEN(pEntList), pEntList, vMins, vMaxs);
    if (!iNumEnts) {
        return iNewFragments;
    }

    for (i = 0; i < iNumEnts; i++) {
        pEnt = &pEntList[i]->currentState;
        VectorCopy(pEntList[i]->lerpAngles, vAngles);
        VectorCopy(pEntList[i]->lerpOrigin, vOrigin);

        cmodel = cgi.CM_InlineModel(pEnt->modelindex);

        iNewFragments = cgi.R_MarkFragmentsForInlineModel(
            cmodel,
            vAngles,
            vOrigin,
            numVerts,
            pVerts,
            vProjection,
            iCurrMaxPoints,
            (float *)pCurrPoint,
            iCurrMaxFragments,
            pCurrFragment,
            fRadiusSquared
        );

        iCurrFragments += iNewFragments;
        if (iCurrFragments >= MAX_MARK_FRAGMENTS) {
            break;
        }

        iNewPoints = 0;
        for (j = 0, pFragment = pCurrFragment; j < iNewFragments; j++, pFragment++) {
            pFragment->firstPoint += iCurrPoints;
            pFragment->iIndex = -pEnt->number;
            iNewPoints += pFragment->numPoints;
        }

        iCurrPoints += iNewPoints;
        if (iCurrPoints >= MAX_MARK_POINTS) {
            break;
        }

        pCurrPoint += iNewPoints;
        iCurrMaxPoints -= iNewPoints;
        iCurrMaxFragments -= iNewFragments;
        pCurrFragment += iNewFragments;
    }

    return iCurrFragments;
}

static qboolean CG_GetMarkInlineModelOrientation(int iIndex)
{
    centity_t *pCEnt;

    if (iIndex == cg_iLastEntIndex && cg_iLastEntTime == cg.time) {
        return cg_bLastEntValid;
    }

    pCEnt = &cg_entities[-iIndex];
    if (pCEnt->currentValid && pCEnt->currentState.modelindex < cgs.numInlineModels) {
        VectorCopy(pCEnt->lerpAngles, cg_vEntAngles);
        VectorCopy(pCEnt->lerpOrigin, cg_vEntOrigin);
        cg_bLastEntValid = qtrue;

        if (cg_vEntAngles[0] || cg_vEntAngles[1] || cg_vEntAngles[2]) {
            AngleVectorsLeft(cg_vEntAngles, cg_fEntAxis[0], cg_fEntAxis[1], cg_fEntAxis[2]);
            cg_bEntAnglesSet = qtrue;
        } else if (cg_bEntAnglesSet) {
            AxisClear(cg_fEntAxis);
            cg_bEntAnglesSet = qfalse;
        }

        cg_iLastEntIndex = iIndex;
        cg_iLastEntTime  = cg.time;
        return cg_bLastEntValid;
    }

    cg_bLastEntValid = qfalse;
    VectorClear(cg_vEntAngles);
    VectorClear(cg_vEntOrigin);

    if (cg_bEntAnglesSet) {
        AxisClear(cg_fEntAxis);
        cg_bEntAnglesSet = qfalse;
    }

    return qfalse;
}

static void CG_FragmentPosToWorldPos(const vec3_t vFrom, vec3_t vTo)
{
    if (cg_bEntAnglesSet) {
        VectorMA(cg_vEntOrigin, vFrom[0], cg_fEntAxis[0], vTo);
        VectorMA(vTo, vFrom[1], cg_fEntAxis[1], vTo);
        VectorMA(vTo, vFrom[2], cg_fEntAxis[2], vTo);
    } else {
        vTo[0] = cg_vEntOrigin[0] + *vFrom;
        vTo[1] = cg_vEntOrigin[1] + vFrom[1];
        vTo[2] = cg_vEntOrigin[2] + vFrom[2];
    }
}

qboolean CG_UpdateMarkPosition(markObj_t *pMark)
{
    vec3_t v;
    vec3_t pt;
    int    iIndex;

    iIndex = pMark->markPolys->iIndex;
    if (!CG_GetMarkInlineModelOrientation(iIndex)) {
        return qfalse;
    }

    VectorCopy(pMark->markPolys->verts[0].xyz, v);

    if (cg_bEntAnglesSet) {
        VectorScale(cg_fEntAxis[0], v[0], pt);
        VectorMA(pt, v[1], cg_fEntAxis[1], pt);
        VectorMA(pt, v[2], cg_fEntAxis[2], pt);
        VectorAdd(pt, cg_vEntOrigin, pt);
    } else {
        VectorAdd(v, cg_vEntOrigin, pt);
    }

    pMark->leafnum = cgi.CM_PointLeafnum(pt);

    return qtrue;
}

void CG_AddFragmentToScene(int iIndex, qhandle_t hShader, int iNumVerts, polyVert_t *pVerts)
{
    if (!iIndex) {
        cgi.R_AddPolyToScene(hShader, iNumVerts, pVerts, 0);
        return;
    }

    if (iIndex > 0) {
        cgi.R_AddTerrainMarkToScene(iIndex, hShader, iNumVerts, pVerts, 0);
        return;
    }

    if (cg_bEntAnglesSet) {
        int         i;
        vec3_t      vTmp;
        polyVert_t *pCurrVert;

        for (i = 0; i < iNumVerts; i++) {
            pCurrVert = &pVerts[i];

            vTmp[0] = cg_fEntAxis[0][0] * pCurrVert->xyz[0];
            vTmp[1] = cg_fEntAxis[0][1] * pCurrVert->xyz[0];
            vTmp[2] = cg_fEntAxis[0][2] * pCurrVert->xyz[0];
            VectorMA(vTmp, pCurrVert->xyz[1], cg_fEntAxis[1], vTmp);
            VectorMA(vTmp, pCurrVert->xyz[2], cg_fEntAxis[2], vTmp);
            VectorAdd(vTmp, cg_vEntOrigin, pCurrVert->xyz);
        }
    } else {
        int         i;
        polyVert_t *pCurrVert;

        for (i = 0; i < iNumVerts; i++) {
            pCurrVert = &pVerts[i];
            VectorAdd(pCurrVert->xyz, cg_vEntOrigin, pCurrVert->xyz);
        }
    }

    cgi.R_AddPolyToScene(hShader, iNumVerts, pVerts, 0);
}

/*
===================
CG_InitMarkPolys

This is called at startup and for tournement restarts
===================
*/
void CG_InitMarks(void)
{
    int i;
    int iMaxMarks;

    iMaxMarks = cg_maxMarks->integer;
    if (iMaxMarks < 32) {
        iMaxMarks = 32;
    }

    cg_iMinFreeMarkObjs = iMaxMarks / 32;
    if (cg_iMinFreeMarkObjs < 8) {
        cg_iMinFreeMarkObjs = 8;
    }
    if (cg_iMinFreeMarkObjs > 32) {
        cg_iMinFreeMarkObjs = 32;
    }

    cg_iNumMarkPolys = 7 * iMaxMarks / 4;

    if (cg_markPolys) {
        cgi.Free(cg_markPolys);
    }

    cg_markPolys = (markPoly_t *)cgi.Malloc(sizeof(markPoly_t) * cg_iNumMarkPolys);

    if (!cg_markPolys) {
        cgi.Error(ERR_DROP, "CG_InitMarks: Could not allocate array for mark polys");
    }

    if (cg_markObjs) {
        cgi.Free(cg_markObjs);
    }

    cg_markObjs = (markObj_t *)cgi.Malloc(sizeof(markObj_t) * iMaxMarks);

    if (!cg_markObjs) {
        cgi.Error(ERR_DROP, "CG_InitMarks: Could not allocate array for mark objects");
    }

    memset(cg_markPolys, 0, sizeof(markPoly_t) * cg_iNumMarkPolys);

    cg_freeMarkPolys = cg_markPolys;
    for (i = 0; i < cg_iNumMarkPolys - 1; i++) {
        cg_markPolys[i].nextPoly = &cg_markPolys[i + 1];
    }
    cg_markPolys[i].nextPoly = NULL;

    cg_activeMarkObjs.nextMark = &cg_activeMarkObjs;
    cg_activeMarkObjs.prevMark = &cg_activeMarkObjs;
    memset(cg_markObjs, 0, sizeof(markObj_t) * iMaxMarks);
    cg_freeMarkObjs = cg_markObjs;

    for (i = 0; i < iMaxMarks - 1; i++) {
        cg_markObjs[i].nextMark = &cg_markObjs[i + 1];
    }
    cg_markObjs[i].nextMark = NULL;

    cg_iNumFreeMarkObjs  = iMaxMarks;
    cg_bMarksInitialized = qtrue;
}

/*
==================
CG_FreeMarkPoly
==================
*/
void CG_FreeMarkPoly(markPoly_t *le)
{
    if (!cg_bMarksInitialized) {
        return;
    }

    le->nextPoly     = cg_freeMarkPolys;
    cg_freeMarkPolys = le;
}

/*
==================
CG_FreeMarkObj
==================
*/
void CG_FreeMarkObj(markObj_t *pMark)
{
    markPoly_t *pPoly;
    markPoly_t *pNextPoly;

    assert(pMark != &cg_activeMarkObjs);

    for (pPoly = pMark->markPolys; pPoly; pPoly = pNextPoly) {
        pNextPoly = pPoly->nextPoly;
        CG_FreeMarkPoly(pPoly);
    }

    pMark->prevMark->nextMark = pMark->nextMark;
    pMark->nextMark->prevMark = pMark->prevMark;
    pMark->nextMark           = cg_freeMarkObjs;
    cg_freeMarkObjs           = pMark;
    cg_iNumFreeMarkObjs++;
}

/*
==================
CG_FreeBestMarkObj
==================
*/
void CG_FreeBestMarkObj(qboolean bAllowFade)
{
    markObj_t *pMark;

    for (pMark = cg_activeMarkObjs.prevMark; pMark != &cg_activeMarkObjs; pMark = pMark->prevMark) {
        if (pMark->lastVisTime < cg.time - 250) {
            CG_FreeMarkObj(pMark);
            return;
        }
    }

    if (!cg_iNumFreeMarkObjs || !bAllowFade) {
        CG_FreeMarkObj(cg_activeMarkObjs.prevMark);
        return;
    }

    for (pMark = cg_activeMarkObjs.prevMark; pMark != &cg_activeMarkObjs; pMark = pMark->prevMark) {
        if (!pMark->alphaFade || pMark->time > cg.time - 9000) {
            break;
        }
    }

    pMark->time = cg.time - 9000;
    pMark->alphaFade = qtrue;
}

/*
===================
CG_AllocMark

Will allways succeed, even if it requires freeing an old active mark
===================
*/
markObj_t *CG_AllocMark(int iNumPolys)
{
    int         iPolyCount;
    markPoly_t *pPoly;
    markObj_t  *pMark;

    if (!cg_bMarksInitialized) {
        return NULL;
    }

    if (iNumPolys < 1) {
        return NULL;
    }

    if (iNumPolys > cg_iNumMarkPolys) {
        // Added in OPM
        //  Make sure to not over allocate polys
        return NULL;
    }

    if (cg_iNumFreeMarkObjs <= cg_iMinFreeMarkObjs) {
        CG_FreeBestMarkObj(1);
    }

    pMark           = cg_freeMarkObjs;
    cg_freeMarkObjs = cg_freeMarkObjs->nextMark;

    memset(pMark, 0, sizeof(markObj_t));
    pMark->lastVisTime = cg.time;

    for (iPolyCount = 0; iPolyCount < iNumPolys; iPolyCount++) {
        while (!cg_freeMarkPolys) {
            CG_FreeBestMarkObj(qfalse);
        }

        pPoly            = cg_freeMarkPolys;
        cg_freeMarkPolys = pPoly->nextPoly;

        memset(pPoly, 0, sizeof(*pPoly));
        pPoly->nextPoly  = pMark->markPolys;
        pMark->markPolys = pPoly;
    }

    // link into the active list
    pMark->nextMark                      = cg_activeMarkObjs.nextMark;
    pMark->prevMark                      = &cg_activeMarkObjs;
    cg_activeMarkObjs.nextMark->prevMark = pMark;
    cg_activeMarkObjs.nextMark           = pMark;

    cg_iNumFreeMarkObjs--;
    assert(cg_iNumFreeMarkObjs >= 0);

    return pMark;
}

int CG_ImpactMark_GetLeafCallback(markFragment_t *mf, void *pCustom)
{
    return ((cg_impactmarkinfo_t *)pCustom)->leafnum;
}

qboolean CG_ImpactMark_PerPolyCallback(const vec3_t *markPoints, markFragment_t *mf, polyVert_t *verts, void *pCustom)
{
    int                  j;
    polyVert_t          *v;
    cg_impactmarkinfo_t *pInfo;

    pInfo = (cg_impactmarkinfo_t *)pCustom;

    if (mf->iIndex >= 0) {
        for (j = 0; j < mf->numPoints; j++) {
            vec3_t delta;

            v = &verts[j];
            VectorCopy(markPoints[j + mf->firstPoint], v->xyz);
            VectorSubtract(v->xyz, pInfo->origin, delta);
            v->st[0]       = pInfo->fSCenter + DotProduct(delta, pInfo->axis[1]) * pInfo->texCoordScaleS;
            v->st[1]       = pInfo->fTCenter + DotProduct(delta, pInfo->axis[2]) * pInfo->texCoordScaleT;
            v->modulate[0] = pInfo->colors[0];
            v->modulate[1] = pInfo->colors[1];
            v->modulate[2] = pInfo->colors[2];
            v->modulate[3] = pInfo->colors[3];
        }
    } else {
        if (!CG_GetMarkInlineModelOrientation(mf->iIndex)) {
            return qfalse;
        }

        for (j = 0; j < mf->numPoints; j++) {
            vec3_t vWorldPos;
            vec3_t delta;

            v = &verts[j];
            VectorCopy(markPoints[j + mf->firstPoint], v->xyz);

            CG_FragmentPosToWorldPos(v->xyz, vWorldPos);
            VectorSubtract(vWorldPos, pInfo->origin, delta);
            v->st[0]       = pInfo->fSCenter + DotProduct(delta, pInfo->axis[1]) * pInfo->texCoordScaleS;
            v->st[1]       = pInfo->fTCenter + DotProduct(delta, pInfo->axis[2]) * pInfo->texCoordScaleT;
            v->modulate[0] = pInfo->colors[0];
            v->modulate[1] = pInfo->colors[1];
            v->modulate[2] = pInfo->colors[2];
            v->modulate[3] = pInfo->colors[3];
        }
    }

    return qtrue;
}

/*
=================
CG_ImpactMark

origin should be a point within a unit of the plane
dir should be the plane normal

temporary marks will not be stored or randomly oriented, but immediately
passed to the renderer.
=================
*/

static int CG_IsWallBloodShader(int shader); // HZM coop wall blood (defined with CG_AddMarks)
static int s_poolDbg; // [gore109 pools] the handover frame: log the laid vs the drawn pool's fragments
static int CG_IsWallBloodRunShader(int shader); // HZM coop running wall blood (defined with CG_AddMarks)

// HZM coop wall blood (QA 2026-11-29, bug-11753): keep only the fragments of a wall-blood mark that lie on the wall - drop
// every world fragment whose face is more than ~45 degrees off the mark's normal (the 32 u projection smeared the part of a
// spatter that reaches a floor or ledge into long streaks there) and duplicate fragments (a multiply stain laid twice on one
// plane squares its darkening into a hard-edged block). Shared by CG_ImpactMark and the growing runs. Returns the count kept.
static int CG_WallBloodFilterFragments(vec3_t *markPoints, markFragment_t *markFragments, int numFragments, const vec3_t normal)
{
    int i;
    int keep = 0;
    for (i = 0; i < numFragments; i++) {
        markFragment_t *f = &markFragments[i];
        qboolean        ok = qtrue;
        if (f->iIndex >= 0 && f->numPoints >= 3) {
            vec3_t e1, e2, n;
            VectorSubtract(markPoints[f->firstPoint + 1], markPoints[f->firstPoint], e1);
            VectorSubtract(markPoints[f->firstPoint + 2], markPoints[f->firstPoint], e2);
            CrossProduct(e1, e2, n);
            if (VectorNormalize(n) > 0.001f && fabs(DotProduct(n, normal)) < 0.7f) {
                ok = qfalse;
            }
        }
        // a multiply stain laid twice on the same plane squares its darkening into a hard-edged block (QA: a black
        // rectangle where a wall has two coplanar faces, or the same face came back twice): keep one fragment per
        // plane + area - same face normal, same plane distance and the same centre within 1 u = a duplicate
        if (ok && f->numPoints >= 3) {
            vec3_t c0, n0;
            int    k, m;
            VectorClear(c0);
            for (m = 0; m < f->numPoints; m++) {
                VectorAdd(c0, markPoints[f->firstPoint + m], c0);
            }
            VectorScale(c0, 1.0f / f->numPoints, c0);
            for (k = 0; k < keep && ok; k++) {
                markFragment_t *g = &markFragments[k];
                vec3_t          c1;
                if (g->iIndex != f->iIndex || g->numPoints != f->numPoints) {
                    continue;
                }
                VectorClear(c1);
                for (m = 0; m < g->numPoints; m++) {
                    VectorAdd(c1, markPoints[g->firstPoint + m], c1);
                }
                VectorScale(c1, 1.0f / g->numPoints, c1);
                VectorSubtract(c1, c0, n0);
                if (VectorLength(n0) < 1.0f) {
                    ok = qfalse;
                }
            }
        }
        if (ok) {
            markFragments[keep++] = *f;
        }
    }
    return keep;
}


// HZM coop - the mod's blood marks (see CG_ImpactMark): wall blood + the blood decal shaders the game and the gore tikis lay
static int CG_IsModBloodShader(int shader)
{
    static int         s_h[5], s_reg = 0;
    static const char *names[5] = {"coop_bloodsplat", "coop_bloodpool", "coop_artery_splat", "bloodsplat", "coop_limbbloodpool"};
    int                i;
    if (!s_reg) {
        s_reg = 1;
        for (i = 0; i < 5; i++) {
            s_h[i] = cgi.R_RegisterShader(names[i]);
        }
    }
    for (i = 0; i < 5; i++) {
        if (s_h[i] > 0 && shader == s_h[i]) {
            return 1;
        }
    }
    return CG_IsWallBloodShader(shader) || CG_IsWallBloodRunShader(shader);
}

void CG_ImpactMark(
    qhandle_t    markShader,
    const vec3_t origin,
    const vec3_t dir,
    float        orientation,
    float        fSScale,
    float        fTScale,
    float        red,
    float        green,
    float        blue,
    float        alpha,
    qboolean     alphaFade,
    qboolean     temporary,
    qboolean     dolighting,
    qboolean     fadein,
    float        fSCenter,
    float        fTCenter
)
{
    int                 i;
    int                 numFragments;
    float               fSScale2, fTScale2;
    float               fSScale3, fTScale3;
    vec3_t              originalPoints[4];
    vec3_t              markPoints[MAX_MARK_POINTS];
    vec3_t              projection;
    markFragment_t      markFragments[MAX_MARK_FRAGMENTS], *mf;
    vec3_t              v;
    float               fRadiusSquared;
    cg_impactmarkinfo_t info;
    qhandle_t           hStockMark = markShader; // [fidsmall] for CG_HzmByoMarkLog

    if (!cg_bMarksInitialized) {
        return;
    }

    // HZM coop [standins r8] a converted disc map draws the disc's own bullet hole / blood decal (cg_hzm_byofx.c)
    {
        float     fByoSize;
        qhandle_t hStock = markShader;

        markShader = CG_HzmByoDecal(markShader, &fByoSize);
        if (!markShader) {
            return;
        }
        s_byoTriMarks = markShader != hStock; // [r8c] a disc decal: its fragment search marks triangle meshes too
        fSScale *= fByoSize;
        fTScale *= fByoSize;
        if (CG_HzmByoDecalLife(markShader)) {
            alphaFade = qtrue; // the disc decal's own life (cg_hzm_byofx.c): fade out and free it
        }
        if (markShader != hStock && CG_HzmByoDecalUnlit(markShader)) {
            dolighting = qfalse; // [fidsmall] a markshader "unlit" decal keeps its texture's own colour
        }
    }

    if (!cg_addMarks->integer && markShader != cgs.media.shadowMarkShader
        && markShader != cgs.media.footShadowMarkShader) {
        return;
    }

    if (fSScale == 0.0) {
        fSScale = 1.0;
    }
    if (fTScale == 0.0) {
        fTScale = 1.0;
    }

    fRadiusSquared      = fSScale * fSScale + fTScale * fTScale;
    info.texCoordScaleS = 0.5 / fSScale;
    info.texCoordScaleT = 0.5 / fTScale;

    if (fSCenter < 0.0f || fSCenter > 1.0f) {
        fSCenter = 0.5f;
    }

    if (fTCenter < 0.0f || fTCenter > 1.0f) {
        fTCenter = 0.5f;
    }

    fSScale2 = (fSCenter + fSCenter) * fSScale;
    fTScale2 = (fTCenter + fTCenter) * fTScale;
    fSScale3 = (1.0 - fSCenter) * fSScale + (1.0 - fSCenter) * fSScale;
    fTScale3 = (1.0 - fTCenter) * fTScale + (1.0 - fTCenter) * fTScale;

    // create the texture axis

    if (orientation) {
        VectorNormalize2(dir, info.axis[0]);
        PerpendicularVector(info.axis[1], info.axis[0]);
        RotatePointAroundVector(info.axis[2], info.axis[0], info.axis[1], orientation);
        CrossProduct(info.axis[0], info.axis[2], info.axis[1]);
    } else {
        vec3_t angles;
        vec3_t tmp;

        VectorNormalize2(dir, info.axis[0]);
        VectorCopy(dir, tmp);
        vectoangles(tmp, angles);
        AnglesToAxis(angles, info.axis);
        VectorScale(info.axis[2], -1, info.axis[2]);
    }

    // create the full polygon
    for (i = 0; i < 3; i++) {
        originalPoints[0][i] = origin[i] - fSScale2 * info.axis[1][i] - fTScale2 * info.axis[2][i];
        originalPoints[1][i] = origin[i] + fSScale3 * info.axis[1][i] - fTScale2 * info.axis[2][i];
        originalPoints[2][i] = origin[i] + fSScale3 * info.axis[1][i] + fTScale3 * info.axis[2][i];
        originalPoints[3][i] = origin[i] - fSScale2 * info.axis[1][i] + fTScale3 * info.axis[2][i];
    }

    // get the fragments
    VectorScale(dir, -32, projection);

    // HZM coop [user 2026-11-29: "keep blood on Frontline"] EVERY mod blood mark (wall blood, floor splats, the death pool,
    // blood trails, drip and artery splats, the headshot splat) also lands on triangle-soup surfaces: the own-disc
    // Frontline / EA maps are built of them and renderer_opengl2's R_MarkFragments skips SF_TRIANGLES unless
    // r_marksOnTriangleMeshes is set (bug-11748). Raised for this one blood mark only, so bullet holes, scorches and
    // every other mark keep the renderer's per-map behaviour. renderer_opengl1 has no triangle-mesh marks at all.
    {
        cvar_t *pTriMarks = NULL;
        if (CG_IsModBloodShader(markShader)) {
            pTriMarks = cgi.Cvar_Get("r_marksOnTriangleMeshes", "0", CVAR_ARCHIVE);
            if (pTriMarks->integer) {
                pTriMarks = NULL; // already on: nothing to raise or restore
            } else {
                cgi.Cvar_Set("r_marksOnTriangleMeshes", "1");
            }
        }
        if (CG_IsWallBloodShader(markShader) && pTriMarks) {
            // [C3 wall blood, QA gal35d] the WALL first, without the triangle meshes: with them on, the bushes and rock
            // models in front of a wall filled the fragment budget, every one of them failed the facing filter below,
            // and the spatter was dropped whole (the "invisible on dark rock" marks - the runs, which never raised it,
            // drew). Only a wall that yields nothing (a converted disc map's soup) takes the triangle-mesh pass.
            int nRaw, nWall, nTri = -1;
            cgi.Cvar_Set("r_marksOnTriangleMeshes", "0");
            numFragments = CG_GetMarkFragments(4, originalPoints, projection, markPoints, markFragments, fRadiusSquared);
            nRaw         = numFragments;
            numFragments = CG_WallBloodFilterFragments(markPoints, markFragments, numFragments, info.axis[0]);
            nWall        = numFragments;
            if (!numFragments) {
                cgi.Cvar_Set("r_marksOnTriangleMeshes", "1");
                numFragments = CG_GetMarkFragments(4, originalPoints, projection, markPoints, markFragments, fRadiusSquared);
                nTri         = numFragments;
            }
            if (cgi.Cvar_Get("coop_goreDebug", "0", 0)->integer) {
                cgi.Printf("^~^~^ WBFRAG at (%.0f %.0f %.0f) n=(%.2f %.2f %.2f) r=%.0f raw=%d wall=%d tri=%d\n", origin[0],
                           origin[1], origin[2], dir[0], dir[1], dir[2], fSScale, nRaw, nWall, nTri);
            }
        } else {
            numFragments = CG_GetMarkFragments(4, originalPoints, projection, markPoints, markFragments, fRadiusSquared);
        }
        if (pTriMarks) {
            cgi.Cvar_Set("r_marksOnTriangleMeshes", "0");
        }
    }
    CG_HzmByoMarkLog(hStockMark, markShader, numFragments, origin); // [fidsmall, bug-11905] cg_hzmByoFx 3
    if (s_poolDbg) {
        int q, pts = 0, mx = 0, ter = 0;
        for (q = 0; q < numFragments; q++) {
            pts += markFragments[q].numPoints;
            mx = markFragments[q].numPoints > mx ? markFragments[q].numPoints : mx;
            ter += markFragments[q].iIndex > 0;
        }
        cgi.Printf("^~^~^ POOLMARK tmp=%d r=%.1f a=%d frags=%d ter=%d pts=%d max=%d free=%d\n", (int)temporary, fSScale,
                   (int)(alpha * 255.0f), numFragments, ter, pts, mx, cg_iNumFreeMarkObjs);
    }

    if (dolighting) {
        vec3_t vLight;
        cgi.R_GetLightingForDecal(vLight, dir, origin);

        info.colors[0] = (int)(red * vLight[0]);
        info.colors[1] = (int)(green * vLight[1]);
        info.colors[2] = (int)(blue * vLight[2]);
    } else {
        info.colors[0] = (int)(red * 255.0f);
        info.colors[1] = (int)(green * 255.0f);
        info.colors[2] = (int)(blue * 255.0f);
    }

    if (fadein) {
        info.colors[3] = 0;
    } else {
        info.colors[3] = (int)(alpha * 255.0);
    }

    if (CG_IsWallBloodShader(markShader) && cgi.Cvar_Get("coop_goreDebug", "0", 0)->integer) {
        int q;
        if (cgi.Cvar_Get("coop_wbWhite", "0", 0)->integer) { // DEBUG: the wall spatter drawn full white
            info.colors[0] = info.colors[1] = info.colors[2] = info.colors[3] = 255;
        }
        cgi.Printf("^~^~^ WBFRAG col=(%d %d %d %d) shader=%d\n", info.colors[0], info.colors[1], info.colors[2], info.colors[3], markShader);
        for (q = 0; q < numFragments; q++) {
            vec3_t *pt = &markPoints[markFragments[q].firstPoint];
            cgi.Printf("^~^~^ WBFRAG  frag %d idx=%d np=%d p0=(%.1f %.1f %.1f)\n", q, markFragments[q].iIndex,
                       markFragments[q].numPoints, (*pt)[0], (*pt)[1], (*pt)[2]);
        }
    }
    info.fSCenter = fSCenter;
    info.fTCenter = fTCenter;
    VectorCopy(origin, info.origin);
    VectorAdd(origin, dir, v);
    info.leafnum = cgi.CM_PointLeafnum(v);

    // HZM coop [QA 2026-11-29] WALL BLOOD - no grazing projection. The mark is projected 32 u along -dir onto every
    // surface in its box, so the part of a spatter that reaches a floor or ledge at right angles to the wall was
    // stretched into long smears there (Frontline wood: the lower half of a splash smeared across the floor). Blood on
    // the wall does not land on the floor below it: drop every world fragment whose face is more than ~45 degrees off.
    if (CG_IsWallBloodShader(markShader)) {
        numFragments = CG_WallBloodFilterFragments(markPoints, markFragments, numFragments, info.axis[0]);
        if (cgi.Cvar_Get("coop_goreDebug", "0", 0)->integer) {
            cgi.Printf("^~^~^ WBFRAG kept=%d temporary=%d\n", numFragments, (int)temporary);
        }
        if (!numFragments) {
            return;
        }
    }

    if (temporary) {
        // [gore109 pools] a clipped fragment can have up to 64 points: it was cut to its first 8 (a temporary mark drew
        // smaller and paler than the same mark laid for good - the spreading pool jumped when it was laid). A convex
        // fan, sent in pieces of at most 8 points.
        polyVert_t verts[64], piece[8];

        for (i = 0, mf = markFragments; i < numFragments; i++, mf++) {
            if (mf->numPoints > 64) {
                mf->numPoints = 64;
            }

            if (CG_ImpactMark_PerPolyCallback(markPoints, mf, verts, (void *)&info)) {
                if (mf->numPoints <= 8) {
                    CG_AddFragmentToScene(mf->iIndex, markShader, mf->numPoints, verts);
                } else {
                    int s, n;
                    for (s = 1; s + 1 < mf->numPoints; s += 6) {
                        n = mf->numPoints - s;
                        n = n > 7 ? 7 : n;
                        piece[0] = verts[0];
                        memcpy(&piece[1], &verts[s], n * sizeof(polyVert_t));
                        CG_AddFragmentToScene(mf->iIndex, markShader, n + 1, piece);
                    }
                }
            }
        }
    } else {
        CG_AssembleFinalMarks(
            markPoints,
            markFragments,
            numFragments,
            &CG_ImpactMark_PerPolyCallback,
            &CG_ImpactMark_GetLeafCallback,
            (void *)&info,
            info.origin,
            sqrt(fRadiusSquared),
            markShader,
            fadein,
            alphaFade
        );
    }
}

void CG_AssembleFinalMarks(
    vec3_t         *markPoints,
    markFragment_t *markFragments,
    int             numFragments,
    qboolean (*PerPolyCallback)(const vec3_t *markPoints, markFragment_t *mf, polyVert_t *verts, void *pCustom),
    int (*GetLeafCallback)(markFragment_t *mf, void *pCustom),
    void     *pCustom,
    vec3_t    pos,
    float     radius,
    qhandle_t markShader,
    qboolean  fadein,
    qboolean  alphaFade
)
{
    markObj_t      *pMark;
    markPoly_t     *pPoly;
    int             iGroup, iFirstNewGroup;
    int             numFragsForMark;
    int             i;
    markFragment_t *mf;
    const qboolean  bFan = CG_IsModBloodShader(markShader) ? qtrue : qfalse;

    iFirstNewGroup = 0;
    do {
        i               = iFirstNewGroup;
        mf              = &markFragments[iFirstNewGroup];
        iGroup          = mf->iIndex;
        numFragsForMark = 0;

        for (; i < numFragments; i++, mf++) {
            // [gore109 pools] a mod blood mark keeps a clipped fragment of more than 8 points whole, as a fan of
            // pieces (CG_AssembleFinalPiece): cut to its first 8 the laid pool lost a slice and changed tone at the
            // handover from the spreading draw (gal42o pool_corpse_1_1, area -11% in one frame)
            int nPolys = 1;
            if (bFan && mf->numPoints > 8) {
                nPolys = (mf->numPoints - 2 + 5) / 6;
            }
            if (iGroup < 0 && mf->iIndex == iGroup) {
                numFragsForMark += nPolys;
            } else if (iGroup >= 0 && mf->iIndex >= 0) {
                numFragsForMark += nPolys;
            }
        }

        pMark = CG_AllocMark(numFragsForMark);
        if (!pMark) {
            break;
        }

        pMark->time       = cg.time;
        pMark->alphaFade  = alphaFade;
        pMark->markShader = markShader;
        pMark->fadein     = fadein;
        pMark->killTime   = 0;
        VectorCopy(pos, pMark->pos);
        pMark->radius = radius;

        i              = iFirstNewGroup;
        mf             = &markFragments[iFirstNewGroup];
        iFirstNewGroup = 0;

        if (mf->iIndex < 0) {
            centity_t *cent;
            vec3_t pos;

            cent = &cg_entities[-mf->iIndex];

            VectorSubtract(pMark->pos, cent->lerpOrigin, pos);

            if (cent->lerpAngles[0] || cent->lerpAngles[1] || cent->lerpAngles[2]) {
                vec3_t axis[3];

                // Fixed in OPM
                //  Make the position completely local to the entity
                AngleVectorsLeft(cent->lerpAngles, axis[0], axis[1], axis[2]);
                MatrixTransformVectorRight(axis, pos, pMark->pos);
            } else {
                VectorCopy(pos, pMark->pos);
            }
        }

        pPoly = pMark->markPolys;
        for (; i < numFragments; i++, mf++) {
            if (iGroup < 0 && mf->iIndex != iGroup) {
                if (!iFirstNewGroup) {
                    iFirstNewGroup = i;
                }
            } else if (iGroup >= 0 && mf->iIndex < 0) {
                if (!iFirstNewGroup) {
                    iFirstNewGroup = i;
                }
            } else if (bFan && mf->numPoints > 8) {
                polyVert_t fan[64];
                int        s, n;
                if (mf->numPoints > 64) {
                    mf->numPoints = 64;
                }
                if (PerPolyCallback(markPoints, mf, fan, pCustom)) {
                    for (s = 1; s + 1 < mf->numPoints && pPoly; s += 6) {
                        n = mf->numPoints - s;
                        n = n > 7 ? 7 : n;
                        pPoly->verts[0] = fan[0];
                        memcpy(&pPoly->verts[1], &fan[s], n * sizeof(polyVert_t));
                        pPoly->numVerts = n + 1;
                        pPoly->iIndex   = mf->iIndex;
                        pPoly           = pPoly->nextPoly;
                    }
                }
            } else {
                if (mf->numPoints > 8) {
                    mf->numPoints = 8;
                }

                if (PerPolyCallback(markPoints, mf, pPoly->verts, pCustom)) {
                    pPoly->numVerts = mf->numPoints;
                    pPoly->iIndex   = mf->iIndex;
                    pPoly           = pPoly->nextPoly;
                }
            }
        }

        pMark->leafnum = GetLeafCallback(mf, pCustom);
    } while (iFirstNewGroup);
}

static int CG_IsScorchShader(int shader);
static int s_hzmScorchVar[4];   // [smoke&fire Phase 1] coop_scorch_a..d (0 = not in the paks)
static int CG_IsCharShader(int shader);
static int s_hzmCharVar[4];     // [smoke&fire 6c stage 4] coop_char_a..d: burnt ground under a spread / map fire

void CG_ImpactMarkSimple(
    qhandle_t    markShader,
    const vec3_t origin,
    const vec3_t dir,
    float        orientation,
    float        fRadius,
    float        red,
    float        green,
    float        blue,
    float        alpha,
    qboolean     alphaFade,
    qboolean     temporary,
    qboolean     dolighting,
    qboolean     fadein
)
{
    // [smoke&fire Phase 1] blast scorch variation (user 2026-11-24: "perfectly lined on the ground", a neat identical
    // stamp): one of four ragged variants, random rotation, size 0.8-1.25x and +-8 % colour per blast. The tik's
    // decalradius still sets the class size (grenade small, shell large). cg_hzmScorchVar 0 = the single fx_1025 scorch.
    static cvar_t *pVar = NULL;
    if (!pVar) {
        pVar = cgi.Cvar_Get("cg_hzmScorchVar", "0", 0);
    }
    if (pVar->integer && CG_IsScorchShader(markShader)) {
        static int reg = 0;
        int        n = 0, k;
        if (!reg) {
            reg = 1;
            for (k = 0; k < 4; k++) {
                s_hzmScorchVar[k] = cgi.R_RegisterShader(va("coop_scorch_%c", 'a' + k));
            }
        }
        for (k = 0; k < 4; k++) {
            n += s_hzmScorchVar[k] > 0;
        }
        if (n == 4) {
            float c = 0.92f + 0.16f * random();
            markShader  = s_hzmScorchVar[rand() & 3];
            orientation = 360.0f * random();
            fRadius *= 0.8f + 0.45f * random();
            red *= c;
            green *= c;
            blue *= c;
        }
    }
    // [smoke&fire 6c stage 4] BURNT GROUND (coop_char*, a fire's decal drop - coop_fs_char*.tik): always one of the four
    // procedural variants (gen_char.py), any rotation, 0.85-1.2x size, +-6 % tone; it fades in over the mark fade time
    if (CG_IsCharShader(markShader)) {
        float c = 0.94f + 0.12f * random();
        if (s_hzmCharVar[0] > 0 && s_hzmCharVar[1] > 0 && s_hzmCharVar[2] > 0 && s_hzmCharVar[3] > 0) {
            markShader = s_hzmCharVar[rand() & 3];
        }
        orientation = 360.0f * random();
        fRadius *= 0.85f + 0.35f * random();
        red *= c;
        green *= c;
        blue *= c;
        fadein = qtrue;
        alphaFade = qtrue;
    }
    if (cg_bMarksInitialized) {
        CG_ImpactMark(
            markShader,
            origin,
            dir,
            orientation,
            fRadius,
            fRadius,
            red,
            green,
            blue,
            alpha,
            alphaFade,
            temporary,
            dolighting,
            fadein,
            0.5f,
            0.5f
        );
    }
}

/*
===============
CG_AddMarks
===============
*/
#define MARK_TOTAL_TIME 10000
#define MARK_FADE_TIME  1000

// HZM fx_1025: SCORCH marks (shader coop_scorch, one under every blast). They live coop_scorchTime seconds (default 90, retail
// marks 10), at most coop_scorchMax (default 14) are kept - the OLDEST ones over the cap fade out over 2 s - and a fresh scorch
// fades IN so a grenade does not pop a black patch. Everything else about marks is unchanged.
static int CG_IsScorchShader(int shader)
{
    static int s_h = -1, s_reg = 0;
    int        k;
    if (!s_reg) {
        s_reg = 1;
        s_h = cgi.R_RegisterShader("coop_scorch");
    }
    if (s_h > 0 && shader == s_h) {
        return 1;
    }
    for (k = 0; k < 4; k++) {   // the Phase 1 variants share the scorch lifetime / cap / fade-in rules
        if (s_hzmScorchVar[k] > 0 && shader == s_hzmScorchVar[k]) {
            return 1;
        }
    }
    return 0;
}

// [smoke&fire 6c stage 4] burnt-ground marks: their own life (coop_charTime, default 300 s) and cap (coop_charMax, 24; the
// oldest over the cap fade out over 2 s), so a burnt field outlasts the 90 s blast scorches without crowding them out
static int CG_IsCharShader(int shader)
{
    static int s_c = -1, s_reg = 0;
    int        k;
    if (!s_reg) {
        s_reg = 1;
        s_c   = cgi.R_RegisterShader("coop_char");
        for (k = 0; k < 4; k++) {
            s_hzmCharVar[k] = cgi.R_RegisterShader(va("coop_char_%c", 'a' + k));
        }
    }
    if (shader <= 0) {
        return 0;
    }
    if (shader == s_c) {
        return 1;
    }
    for (k = 0; k < 4; k++) {
        if (s_hzmCharVar[k] > 0 && shader == s_hzmCharVar[k]) {
            return 1;
        }
    }
    return 0;
}

// HZM coop [user 2026-11-29] WALL BLOOD marks (shaders coop_wallblood_*, game.dll Sentient::CoopWallBloodFx): the scorch
// recipe above - they live coop_wallBloodTime seconds (default 60, retail marks 10) and at most coop_wallBloodMax (default
// 32) are kept, the OLDEST over the cap fading out over 2 s. No fade-in: blood lands at once.
static int CG_IsWallBloodShader(int shader)
{
    static int s_h[16], s_reg = 0;
    static const char *types[4] = {"mist", "streak", "splash", "drip"};
    int i;
    if (!s_reg) {
        s_reg = 1;
        for (i = 0; i < 16; i++) {
            s_h[i] = cgi.R_RegisterShader(va("coop_wallblood_%s%d", types[i / 4], (i % 4) + 1));
        }
    }
    for (i = 0; i < 16; i++) {
        if (s_h[i] > 0 && shader == s_h[i]) {
            return 1;
        }
    }
    return 0;
}

// ---- HZM coop [user 2026-11-30] RUNNING WALL BLOOD -----------------------------------------------------------------------
// "blood seems to work on walls, if we could have it sometimes run down the wall too that would be dope". game.dll
// (Sentient::CoopWallBloodFx) gives some heavy splashes / streaks on a vertical wall a RUN COUNT (Decal surfaces[3], 1-3) and
// a SEED (surfaces[4]); nothing else goes on the wire. Every client grows the same runs from them: the seed picks lengths,
// timing and texture variants, and the walk down the wall is a world trace, the same on every client.
//   where   - the bottom of the spatter texture's heaviest drops (cg_wallblood_runs.h, written by gen_wallblood.py from the
//             same draw as the textures), mapped through the decal's own axes / radius / stretch exactly as CG_ImpactMark
//   how far - 10-60 u by seed and drop size, then walked down the wall in 2 u steps: it stops above a ledge or floor (a
//             trace 1 u off the wall along the run is blocked) and where the wall face ends (doorway, corner, recess: a
//             trace into the wall under the run's centre or either edge misses, turns, or lands off the plane)
//   drawn   - the TRAIL (coop_wallblood_run<n>: a narrow quad from the drop down to the final length, its texture mapped over
//             that final length and revealed from the top, so what has run stays put and only the tip moves) and the BEAD
//             (coop_wallblood_bead<n>) riding the tip on the trail's wobbling centre line. While growing both are drawn as
//             temporary polys each frame (no mark-pool churn, no multiply stacking); when a run stops they are laid once as
//             ordinary marks that carry the spatter's time, so they live, fade and are capped with it (coop_wallBloodTime /
//             coop_wallBloodMax). The same multiply stain as the spatter: the wall's light carries, dark in shadow.
//   speed   - eases out over ~2-6 s (longer runs take longer), with a slight stutter; it starts 0.15-1 s after the hit.
// Off with com_blood 0, coop_wallBlood 0, coop_wallBloodRun 0 or cg_addMarks 0 (a growing run is dropped at once).
#include "cg_wallblood_runs.h"

#define WB_MAX_RUNS    12
#define WB_KILLED_RING 32

typedef struct {
    int    active;
    int    parentTime; // cg.time the spatter was laid (its marks' time): the run lives, fades and is culled with it
    int    startTime;  // cg.time it starts to flow
    int    dur;        // ms to its full length
    vec3_t top;        // where it leaves the drop, 0.2 u off the wall plane
    vec3_t n, down, side;
    float  len;        // final length (u)
    float  quadW;      // trail quad width; the trail itself is wb_runWidth of it
    float  stall;      // phase of the speed stutter
    int    var, bead;
    byte   col[3];     // [C3] the floor blood's dark red, lit at the drop (the runs match the rest of the blood)
} wbRun_t;

static wbRun_t      s_wbRuns[WB_MAX_RUNS];
static int          s_wbKilled[WB_KILLED_RING]; // times of spatters the cap culled: their runs go with them
static int          s_wbKilledNext;
static unsigned int s_wbRand;

static int CG_IsWallBloodRunShader(int shader)
{
    static int s_h[WB_RUN_VARIANTS + WB_BEAD_VARIANTS], s_reg = 0;
    int        i;
    if (!s_reg) {
        s_reg = 1;
        for (i = 0; i < WB_RUN_VARIANTS; i++) {
            s_h[i] = cgi.R_RegisterShader(va("coop_wallblood_run%d", i + 1));
        }
        for (i = 0; i < WB_BEAD_VARIANTS; i++) {
            s_h[WB_RUN_VARIANTS + i] = cgi.R_RegisterShader(va("coop_wallblood_bead%d", i + 1));
        }
    }
    for (i = 0; i < WB_RUN_VARIANTS + WB_BEAD_VARIANTS; i++) {
        if (s_h[i] > 0 && shader == s_h[i]) {
            return 1;
        }
    }
    return 0;
}

static float CG_WbRand(void)
{
    s_wbRand = s_wbRand * 1103515245u + 12345u;
    return (float)((s_wbRand >> 8) & 0xffff) / 65535.0f;
}

static float CG_WbTable(const float *tab, float t)
{
    float f;
    int   i;
    if (t <= 0.0f) {
        return tab[0];
    }
    if (t >= 1.0f) {
        return tab[WB_RUN_SAMPLES - 1];
    }
    f = t * (WB_RUN_SAMPLES - 1);
    i = (int)f;
    f -= i;
    return tab[i] + (tab[i + 1] - tab[i]) * f;
}

static void CG_WbKilledPush(int time)
{
    if (s_wbKilled[(s_wbKilledNext + WB_KILLED_RING - 1) % WB_KILLED_RING] == time) {
        return;
    }
    s_wbKilled[s_wbKilledNext] = time;
    s_wbKilledNext             = (s_wbKilledNext + 1) % WB_KILLED_RING;
}

static qboolean CG_WbParentKilled(int time)
{
    int i;
    for (i = 0; i < WB_KILLED_RING; i++) {
        if (s_wbKilled[i] && s_wbKilled[i] == time) {
            return qtrue;
        }
    }
    return qfalse;
}

static qboolean CG_WbGatesOpen(void)
{
    static cvar_t *pBlood = NULL, *pOn = NULL, *pRun = NULL;
    if (!pBlood) {
        pBlood = cgi.Cvar_Get("com_blood", "1", 0);
        pOn    = cgi.Cvar_Get("coop_wallBlood", "1", CVAR_ARCHIVE);
        pRun   = cgi.Cvar_Get("coop_wallBloodRun", "0.3", CVAR_ARCHIVE);
    }
    return (qboolean)(cg_addMarks->integer && pBlood->integer && pOn->integer && pRun->value > 0.0f);
}

// is p on the wall: a world trace into it from 4 u out lands on the same plane (within 2 u), facing the same way
static qboolean CG_WbOnWall(const vec3_t p, const vec3_t n, float dist)
{
    vec3_t  a, b;
    trace_t tr;
    VectorMA(p, 4.0f, n, a);
    VectorMA(p, -8.0f, n, b);
    CG_Trace(&tr, a, vec3_origin, vec3_origin, b, ENTITYNUM_NONE, CONTENTS_SOLID, qfalse, qfalse, "CG_WbOnWall");
    if (tr.startsolid || tr.allsolid || tr.fraction >= 1.0f) {
        return qfalse;
    }
    if (DotProduct(tr.plane.normal, n) < 0.95f || fabs(DotProduct(tr.endpos, n) - dist) > 2.0f) {
        return qfalse;
    }
    if (tr.surfaceFlags & (SURF_SKY | SURF_NOMARKS | SURF_NOIMPACT)) {
        return qfalse;
    }
    return qtrue;
}

// one quad on a run's wall: corners org + side * (-hw..hw) + down * (t0..t1); texture s = 0.5 + side / (2 hw),
// t = tBase + down * tScale. Temporary = drawn this frame only; else ordinary marks that carry the spatter's time.
static void CG_WbQuad(
    const wbRun_t *r, qhandle_t shader, const vec3_t org, float hw, float t0, float t1, float tBase, float tScale,
    qboolean temporary
)
{
    vec3_t              pts[4], proj, v;
    vec3_t              markPoints[MAX_MARK_POINTS];
    markFragment_t      markFragments[MAX_MARK_FRAGMENTS];
    cg_impactmarkinfo_t info;
    polyVert_t          verts[8];
    int                 i, num, keep;

    if (hw <= 0.05f || t1 - t0 <= 0.05f) {
        return;
    }
    for (i = 0; i < 3; i++) {
        pts[0][i] = org[i] - hw * r->side[i] + t0 * r->down[i];
        pts[1][i] = org[i] + hw * r->side[i] + t0 * r->down[i];
        pts[2][i] = org[i] + hw * r->side[i] + t1 * r->down[i];
        pts[3][i] = org[i] - hw * r->side[i] + t1 * r->down[i];
    }
    VectorScale(r->n, -32.0f, proj);
    num = CG_GetMarkFragments(4, pts, proj, markPoints, markFragments, hw * hw + t1 * t1 + t0 * t0);
    num = CG_WallBloodFilterFragments(markPoints, markFragments, num, r->n);
    keep = 0;
    for (i = 0; i < num; i++) {
        if (markFragments[i].iIndex >= 0) { // the world only: a run never rides a door or a moving brush
            markFragments[keep++] = markFragments[i];
        }
    }
    if (!keep) {
        return;
    }

    VectorCopy(r->n, info.axis[0]);
    VectorCopy(r->side, info.axis[1]);
    VectorCopy(r->down, info.axis[2]);
    VectorCopy(org, info.origin);
    info.fSCenter       = 0.5f;
    info.fTCenter       = tBase;
    info.texCoordScaleS = 0.5f / hw;
    info.texCoordScaleT = tScale;
    info.colors[0] = r->col[0];
    info.colors[1] = r->col[1];
    info.colors[2] = r->col[2];
    info.colors[3] = 255;
    VectorAdd(org, r->n, v);
    info.leafnum = cgi.CM_PointLeafnum(v);

    if (temporary) {
        for (i = 0; i < keep; i++) {
            if (markFragments[i].numPoints > 8) {
                markFragments[i].numPoints = 8;
            }
            if (CG_ImpactMark_PerPolyCallback(markPoints, &markFragments[i], verts, (void *)&info)) {
                CG_AddFragmentToScene(markFragments[i].iIndex, shader, markFragments[i].numPoints, verts);
            }
        }
    } else {
        markObj_t *pMark;
        float      rad = sqrt(hw * hw + (t1 - t0) * (t1 - t0) * 0.25f);
        vec3_t     mid;
        VectorMA(org, (t0 + t1) * 0.5f, r->down, mid);
        CG_AssembleFinalMarks(
            markPoints,
            markFragments,
            keep,
            &CG_ImpactMark_PerPolyCallback,
            &CG_ImpactMark_GetLeafCallback,
            (void *)&info,
            mid,
            rad,
            shader,
            qfalse,
            qtrue
        );
        // the new marks (linked in at the head, stamped cg.time) take the spatter's time: same lifetime, same fade, culled
        // with it. Matched by time + shader, not by the old head: CG_AllocMark may free the old head to make room.
        for (pMark = cg_activeMarkObjs.nextMark; pMark != &cg_activeMarkObjs; pMark = pMark->nextMark) {
            if (pMark->time != cg.time || pMark->markShader != shader) {
                break;
            }
            pMark->time = r->parentTime;
        }
    }
}

// the run drawn down to length l: the trail revealed to l, the bead on the trail's centre line at the tip
static void CG_WbDraw(const wbRun_t *r, float l, qboolean temporary)
{
    static qhandle_t s_hRun[WB_RUN_VARIANTS], s_hBead[WB_BEAD_VARIANTS];
    float            tt, tw, bq, grow;
    vec3_t           c;

    if (!s_hRun[0]) {
        int i;
        for (i = 0; i < WB_RUN_VARIANTS; i++) {
            s_hRun[i] = cgi.R_RegisterShader(va("coop_wallblood_run%d", i + 1));
        }
        for (i = 0; i < WB_BEAD_VARIANTS; i++) {
            s_hBead[i] = cgi.R_RegisterShader(va("coop_wallblood_bead%d", i + 1));
        }
    }
    CG_WbQuad(r, s_hRun[r->var], r->top, r->quadW * 0.5f, 0.0f, l, 0.0f, 1.0f / r->len, temporary);

    tt   = l / r->len;
    // the trail's width at the tip (not its swollen top: QA r2 drew a black blob under the drop as the run left it)
    tw   = CG_WbTable(wb_runWidth[r->var], tt < 0.25f ? 0.25f : tt) * r->quadW;
    grow = 0.35f + 0.65f * (l < 5.0f ? l / 5.0f : 1.0f);       // a bead gathers as it leaves the drop: no pop
    bq   = tw * 1.45f / 0.6f * grow;                           // bead texture: the drop is 0.6 of the quad wide
    VectorMA(r->top, l + 0.1f * bq, r->down, c);
    VectorMA(c, (CG_WbTable(wb_runCenter[r->var], tt) - 0.5f) * r->quadW, r->side, c);
    CG_WbQuad(r, s_hBead[r->bead], c, bq * 0.5f, -bq * 0.5f, bq * 0.5f, 0.5f, 1.0f / bq, temporary);
}

// game.dll asked for `count` runs off this spatter (CG_Decal: a coop_wallblood_* decal with surfaces[3] > 0)
void CG_WallBloodRunsStart(
    const char *decalName, const vec3_t origin, const vec3_t dir, float orientation, float radius, float aspect, int count,
    int seed, int number
)
{
    static const char *types[4] = {"mist", "streak", "splash", "drip"};
    static cvar_t     *pDbg     = NULL;
    vec3_t             axis[3], n, down, side, a, b;
    trace_t            tr;
    float              dist;
    int                tex = -1, k, i, j;

    if (!pDbg) {
        pDbg = cgi.Cvar_Get("coop_goreDebug", "0", 0);
    }
    if (count <= 0 || !decalName || !CG_WbGatesOpen()) {
        return;
    }
    for (i = 0; i < 4 && tex < 0; i++) {
        int l = strlen(types[i]);
        if (!Q_stricmpn(decalName + 15, types[i], l) && decalName[15 + l] >= '1' && decalName[15 + l] <= '4') {
            tex = i * 4 + (decalName[15 + l] - '1');
        }
    }
    if (tex < 0) {
        return;
    }
    VectorNormalize2(dir, n);
    if (fabs(n[2]) >= 0.3f) {
        return; // runs on walls only
    }
    // the decal's axes exactly as CG_ImpactMark builds them (orientation is never 0 for wall blood)
    VectorCopy(n, axis[0]);
    PerpendicularVector(axis[1], axis[0]);
    RotatePointAroundVector(axis[2], axis[0], axis[1], orientation);
    CrossProduct(axis[0], axis[2], axis[1]);
    VectorSet(down, 0, 0, -1);
    VectorMA(down, -DotProduct(down, n), n, down);
    VectorNormalize(down);
    CrossProduct(n, down, side); // = CG_ImpactMark's axis[1] for axis[2] = down: R_MarkFragments needs that winding (the reverse clips everything away)

    // the wall plane, from the world (the decal origin sits 0.2 u off the trace that laid it)
    VectorMA(origin, 4.0f, n, a);
    VectorMA(origin, -8.0f, n, b);
    CG_Trace(&tr, a, vec3_origin, vec3_origin, b, ENTITYNUM_NONE, CONTENTS_SOLID, qfalse, qfalse, "CG_WallBloodRuns");
    if (tr.startsolid || tr.allsolid || tr.fraction >= 1.0f || DotProduct(tr.plane.normal, n) < 0.95f) {
        return;
    }
    dist = DotProduct(tr.endpos, n);

    s_wbRand = (unsigned int)seed * 2654435761u ^ (unsigned int)((int)origin[0] * 73856093)
             ^ (unsigned int)((int)origin[1] * 19349663) ^ (unsigned int)((int)origin[2] * 83492791) ^ (unsigned int)number;
    CG_WbRand();

    for (k = 0; k < count && k < 3; k++) {
        const float *an = wb_anchor[tex][k];
        wbRun_t     *r  = NULL;
        vec3_t       p, prev, nx, e1, e2;
        float        rw, tw, target, walked, step = 2.0f, edge;
        float        rl = CG_WbRand(), rv = CG_WbRand(), rb = CG_WbRand(), rd = CG_WbRand(), rs = CG_WbRand();

        if (an[2] <= 0.0f) {
            break;
        }
        for (j = 0; j < WB_MAX_RUNS; j++) {
            if (!s_wbRuns[j].active) {
                r = &s_wbRuns[j];
                break;
            }
        }
        if (!r) {
            break;
        }
        // the drop's centre on the wall (texture s along axis[1] over 2 radius, t along axis[2] over 2 radius * stretch)
        VectorMA(origin, (an[0] - 0.5f) * 2.0f * radius, axis[1], p);
        VectorMA(p, (an[1] - 0.5f) * 2.0f * radius * aspect, axis[2], p);
        rw = an[2] * 2.0f * radius;                                 // its radius in units
        VectorMA(p, 0.3f * rw, down, p);                           // the run leaves from its lower part (its fade-in hidden in it)
        VectorMA(p, dist + 0.2f - DotProduct(p, n), n, p);         // on the plane, as the spatter is
        tw = rw * 0.5f;
        tw = tw < 0.9f ? 0.9f : (tw > 2.2f ? 2.2f : tw);           // trail width (QA r2: 0.75 rw read as a paint stroke)
        target = 10.0f + 50.0f * (float)pow(rl, 1.4) * (rw / 3.0f < 0.45f ? 0.45f : (rw / 3.0f > 1.0f ? 1.0f : rw / 3.0f));
        edge   = tw / 0.36f * 0.32f;                               // centre + wobble + half width, from the trail's centre

        if (!CG_WbOnWall(p, n, dist)) {
            continue;
        }
        // walk down the wall
        VectorCopy(p, prev);
        for (walked = 0.0f; walked < target + tw * 1.5f; walked += step) {
            VectorMA(p, walked + step, down, nx);
            VectorMA(prev, 1.0f, n, e1);
            VectorMA(nx, 1.0f, n, e2);
            CG_Trace(&tr, e1, vec3_origin, vec3_origin, e2, ENTITYNUM_NONE, CONTENTS_SOLID, qfalse, qfalse, "CG_WbWalk");
            if (tr.fraction < 1.0f || tr.startsolid) {
                break; // a ledge, a sill, the floor
            }
            if (!CG_WbOnWall(nx, n, dist)) {
                break;
            }
            VectorMA(nx, edge, side, e1);
            VectorMA(nx, -edge, side, e2);
            if (!CG_WbOnWall(e1, n, dist) || !CG_WbOnWall(e2, n, dist)) {
                break; // the wall face ends under one edge: a corner, a doorway, a recess
            }
            VectorCopy(nx, prev);
        }
        // stop with the bead clear of whatever stopped it
        r->len = walked - tw * 1.1f;
        if (r->len > target) {
            r->len = target;
        }
        if (pDbg->integer) {
            cgi.Printf(
                "^~^~^ WALLBLOOD-RUN %s k=%d drop=%.1f target=%.0f walked=%.0f len=%.0f at (%.0f %.0f %.0f)\n",
                decalName, k, rw, target, walked, r->len, p[0], p[1], p[2]
            );
        }
        if (r->len < 5.0f) {
            continue;
        }
        memset(r, 0, sizeof(*r));
        r->len = walked - tw * 1.1f;
        if (r->len > target) {
            r->len = target;
        }
        r->active     = 1;
        {
            vec3_t vL, vAir;
            VectorMA(p, 24.0f, n, vAir); // in the open air in front of the wall (the grid inside the rock is black)
            cgi.R_GetLightingForDecal(vL, n, vAir);
            {
                vec3_t vL2;
                int    k2;
                vAir[2] -= 40.0f; // no darker than the floor at the foot of the wall (as the spatter, cg_ents.c)
                cgi.R_GetLightingForDecal(vL2, n, vAir);
                for (k2 = 0; k2 < 3; k2++) {
                    vL[k2] = vL2[k2] > vL[k2] ? vL2[k2] : vL[k2];
                }
            }
            r->col[0] = (byte)Com_Clamp(0, 255, 0.21f * vL[0]);
            r->col[1] = (byte)Com_Clamp(0, 255, 0.014f * vL[1]);
            r->col[2] = (byte)Com_Clamp(0, 255, 0.009f * vL[2]);
        }
        r->parentTime = cg.time;
        r->startTime  = cg.time + 150 + k * 250 + (int)(rd * 350.0f);
        r->dur        = (int)((1500.0f + r->len * 70.0f) * (0.8f + 0.4f * rs)); // QA r3: 900 + 45 L read as a flick
        r->quadW      = tw / 0.36f;
        r->stall      = rs * 6.28f;
        r->var        = (int)(rv * 3.999f);
        r->bead       = (int)(rb * 1.999f);
        VectorCopy(p, r->top);
        VectorCopy(n, r->n);
        VectorCopy(down, r->down);
        VectorCopy(side, r->side);
    }
}

// every frame (CG_AddMarks): grow the runs, lay the ones that stopped

// HZM coop [gore109 pools, user playtest 2026-12-19 "when blood spreads it kinda just pops instead of actually acting
// like a liquid that spreads"] A pool used to be laid as ~10 server decals 0.5 s apart, each a bigger ring: every ring
// was a visible step. game.dll now sends ONE pool decal (surfaces[3] = grow time in 0.1 s, [4] seed, [5] the downhill
// direction byte, [6] the slope in 1/100 of n.z below 1) and the pool spreads here, every frame: a few lobes, each
// starting a little later and growing fast-then-slow (it soaks out), so the edge creeps out unevenly; on a slope the
// last lobe runs downhill as a tongue. Drawn as temporary marks while it grows, laid once as marks at full size.
#define POOL_MAX   10
#define POOL_LOBES 4
typedef struct {
    int       active, start, dur;
    qhandle_t shader;
    vec3_t    org, dir, down;
    float     col[4];
    float     off[POOL_LOBES][2]; // lobe centre at full size, in the floor plane (axes s1 / s2)
    float     rad[POOL_LOBES], asp[POOL_LOBES], rot[POOL_LOBES], delay[POOL_LOBES];
    vec3_t    s1, s2;
    float     reach;
} cgPool_t;
static cgPool_t s_pools[POOL_MAX];

static float CG_PoolRand(unsigned int *s)
{
    *s = *s * 1103515245u + 12345u;
    return (float)((*s >> 8) & 0xffff) / 65535.0f;
}

// the decal roll that lines its t axis up with <want> on the floor (game.dll CoopDecalDegAlong, the same axes as
// CG_ImpactMark builds)
static float CG_PoolDegAlong(const vec3_t n, const vec3_t want0)
{
    vec3_t want, perp, rot, c;
    float  deg;
    VectorMA(want0, -DotProduct(want0, n), n, want);
    if (VectorNormalize(want) < 0.2f) {
        return 0.01f;
    }
    PerpendicularVector(perp, n);
    CrossProduct(perp, want, c);
    deg = RAD2DEG(atan2(DotProduct(c, n), DotProduct(perp, want)));
    RotatePointAroundVector(rot, n, perp, deg);
    if (DotProduct(rot, want) < 0.9f) {
        deg = -deg;
    }
    if (deg < 0.0f) {
        deg += 360.0f;
    }
    return deg < 0.01f ? 0.01f : deg;
}

static void CG_PoolDraw(cgPool_t *p, float u, qboolean temporary)
{
    int kk, k;
    // [gore109 pools] the drawn pool goes in the order the laid one renders: CG_AllocMark links each new mark at the head
    // of the active list, so the laid layers draw newest first. The blend is not order-free (the pool texture's own
    // tone shows on the top layer): drawn forward, the spreading pool read darker and ringed, then turned to the laid
    // pool's solid red in one frame at the handover (gal42s poolb_1_0, red area +26%)
    for (kk = 0; kk < POOL_LOBES; kk++) {
        float  uk, e, r;
        k  = temporary ? POOL_LOBES - 1 - kk : kk;
        uk = (u - p->delay[k]) / (1.0f - p->delay[k]);
        vec3_t c;
        if (p->rad[k] <= 0.0f || uk <= 0.0f) {
            continue;
        }
        uk = uk > 1.0f ? 1.0f : uk;
        e  = 1.0f - (float)pow(1.0f - uk, 2.4f); // fast off the wound, slowing as it soaks out
        r  = p->rad[k] * (0.12f + 0.88f * e);
        VectorMA(p->org, p->off[k][0] * (0.25f + 0.75f * e), p->s1, c);
        VectorMA(c, p->off[k][1] * (0.25f + 0.75f * e), p->s2, c);
        {
            // [gore109 pools, coordinator QA pba_sheet] stacked: the old pool was 8 overlapping rings, so its blob alpha
            // added up to a solid deep red; one layer a lobe read thin, brown and mottled over the ground. The main lobe
            // is 3 layers, the spills 2, each inner one smaller: a solid wet centre, a soft edge (9 marks, the old 8).
            static const float layer[3] = {1.0f, 0.80f, 0.58f};
            int                nl = k == 0 ? 3 : 2, qq, q;
            for (qq = 0; qq < nl; qq++) {
                q = temporary ? nl - 1 - qq : qq;
                CG_ImpactMark(p->shader, c, p->dir, p->rot[k] + 47.0f * q, r * layer[q], r * layer[q] * p->asp[k], p->col[0],
                              p->col[1], p->col[2], p->col[3], qfalse, temporary, qtrue, qfalse, 0.5f, 0.5f);
            }
        }
    }
}

void CG_PoolGrowStart(qhandle_t shader, const vec3_t origin, const vec3_t dir, float orientation, float radius, float aspect,
                      const float *color, float alpha, int dur10, int seed, int downByte, int slope100)
{
    cgPool_t    *p = NULL;
    unsigned int s = (unsigned int)seed * 2654435761u + 1u;
    int          i, k, oldest = -1;
    float        slope = slope100 / 100.0f, a;

    for (i = 0; i < POOL_MAX; i++) {
        if (!s_pools[i].active) {
            p = &s_pools[i];
            break;
        }
        if (oldest < 0 || s_pools[i].start < s_pools[oldest].start) {
            oldest = i;
        }
    }
    if (!p) {
        p = &s_pools[oldest];
        CG_PoolDraw(p, 1.0f, qfalse); // the budget: the oldest spreading pool is laid at full size now
    }
    memset(p, 0, sizeof(*p));
    p->active = 1;
    p->start  = cg.time;
    p->dur    = dur10 * 100;
    p->shader = shader;
    VectorCopy(origin, p->org);
    VectorNormalize2(dir, p->dir);
    p->col[0] = color[0];
    p->col[1] = color[1];
    p->col[2] = color[2];
    p->col[3] = alpha;
    PerpendicularVector(p->s1, p->dir);
    CrossProduct(p->dir, p->s1, p->s2);
    ByteToDir(downByte, p->down);
    VectorMA(p->down, -DotProduct(p->down, p->dir), p->dir, p->down);
    if (VectorNormalize(p->down) < 0.1f) {
        slope = 0.0f;
    }
    // lobe 0: the main pool, as the server would have laid it (its own roll and aspect)
    p->rad[0]   = radius * 0.82f;
    p->asp[0]   = aspect;
    p->rot[0]   = orientation;
    p->delay[0] = 0.0f;
    // lobes 1-2: spill-overs to the sides, a little later
    for (k = 1; k < 3; k++) {
        a            = (float)(k * 2.4 + CG_PoolRand(&s) * 2.0f);
        p->off[k][0] = (float)cos(a) * radius * (0.40f + 0.18f * CG_PoolRand(&s)); // [QA pba] out from under the body
        p->off[k][1] = (float)sin(a) * radius * (0.40f + 0.18f * CG_PoolRand(&s)); // [QA pba] out from under the body
        p->rad[k]    = radius * (0.42f + 0.14f * CG_PoolRand(&s));
        p->asp[k]    = 0.7f + 0.6f * CG_PoolRand(&s);
        p->rot[k]    = 1.0f + 358.0f * CG_PoolRand(&s);
        p->delay[k]  = 0.08f + 0.22f * CG_PoolRand(&s);
    }
    // lobe 3: downhill on a slope (a tongue along the fall line, longer the steeper), else one more spill-over
    if (slope > 0.015f) {
        float run = radius * (0.35f + (slope > 0.3f ? 0.3f : slope) * 3.0f);
        p->off[3][0] = DotProduct(p->down, p->s1) * run;
        p->off[3][1] = DotProduct(p->down, p->s2) * run;
        p->rad[3]    = radius * 0.5f;
        p->asp[3]    = 1.3f + (slope > 0.3f ? 0.3f : slope) * 2.0f;
        p->rot[3]    = CG_PoolDegAlong(p->dir, p->down);
        p->delay[3]  = 0.15f;
    } else {
        a            = (float)(CG_PoolRand(&s) * 6.283f);
        p->off[3][0] = (float)cos(a) * radius * 0.3f;
        p->off[3][1] = (float)sin(a) * radius * 0.3f;
        p->rad[3]    = radius * (0.38f + 0.12f * CG_PoolRand(&s));
        p->asp[3]    = 0.75f + 0.5f * CG_PoolRand(&s);
        p->rot[3]    = 1.0f + 358.0f * CG_PoolRand(&s);
        p->delay[3]  = 0.25f + 0.2f * CG_PoolRand(&s);
    }
    p->reach = radius * 1.6f;
}

static void CG_PoolGrowUpdate(void)
{
    int i;
    for (i = 0; i < POOL_MAX; i++) {
        cgPool_t *p = &s_pools[i];
        float     u;
        if (!p->active) {
            continue;
        }
        if (cg.time < p->start || cg.time - p->start > 120000) {
            p->active = 0; // a new map (time went back)
            continue;
        }
        u = (float)(cg.time - p->start) / (float)(p->dur > 0 ? p->dur : 1);
        if (u >= 1.0f) {
            s_poolDbg = cgi.Cvar_Get("coop_goreDebug", "0", 0)->integer ? 1 : 0;
            CG_PoolDraw(p, 1.0f, qfalse); // full size: laid once, persistent like the old rings
            CG_PoolDraw(p, 1.0f, qtrue);  // and drawn this frame too: the marks just laid show from the next one
            s_poolDbg = 0;
            p->active = 0;
            continue;
        }
        if (CG_FrustumCullSphere(p->org, p->reach)) {
            continue;
        }
        CG_PoolDraw(p, u, qtrue);
    }
}

static void CG_WallBloodRunsUpdate(void)
{
    cvar_t *pTri = NULL;
    int     i;

    if (!CG_WbGatesOpen()) {
        for (i = 0; i < WB_MAX_RUNS; i++) {
            s_wbRuns[i].active = 0;
        }
        return;
    }
    for (i = 0; i < WB_MAX_RUNS; i++) {
        wbRun_t *r = &s_wbRuns[i];
        float    u, e, l;
        vec3_t   mid;

        if (!r->active) {
            continue;
        }
        if (r->parentTime > cg.time || cg.time - r->parentTime > 20000 || CG_WbParentKilled(r->parentTime)) {
            r->active = 0; // a new map (time went back), stale, or its spatter was culled by coop_wallBloodMax
            continue;
        }
        if (cg.time < r->startTime) {
            continue;
        }
        if (!pTri) {
            // the disc maps' walls are triangle soups: raise the renderer's triangle-mesh marks around ours (bug-11748)
            pTri = cgi.Cvar_Get("r_marksOnTriangleMeshes", "0", CVAR_ARCHIVE);
            if (pTri->integer) {
                pTri = (cvar_t *)-1;
            } else {
                cgi.Cvar_Set("r_marksOnTriangleMeshes", "1");
            }
        }
        u = (float)(cg.time - r->startTime) / (float)r->dur;
        if (u >= 1.0f) {
            CG_WbDraw(r, r->len, qfalse); // stopped: laid once as marks that live with the spatter
            r->active = 0;
            continue;
        }
        e = 1.0f - (float)pow(1.0f - u, 1.5f);                     // off the drop at 1.5x, slowing to a stop
        e += 0.025f * (float)sin(u * 18.85f + r->stall) * u * (1.0f - u); // a slight stutter
        e = e < 0.0f ? 0.0f : (e > 1.0f ? 1.0f : e);
        l = r->len * e;
        VectorMA(r->top, r->len * 0.5f, r->down, mid);
        if (CG_FrustumCullSphere(mid, r->len * 0.5f + r->quadW)) {
            continue;
        }
        CG_WbDraw(r, l, qtrue);
    }
    if (pTri && pTri != (cvar_t *)-1) {
        cgi.Cvar_Set("r_marksOnTriangleMeshes", "0");
    }
}

void CG_AddMarks(void)
{
    int         j;
    int         t;
    int         fade;
    markObj_t  *pMark;
    markObj_t  *pNext;
    markPoly_t *pPoly;
    polyVert_t *pVert;
    polyVert_t  tmpVerts[8];
    int         viewleafnum;

    if (!cg_bMarksInitialized) {
        return;
    }

    if (!cg_addMarks->integer) {
        return;
    }

    int scorchSeen = 0, scorchMax, scorchTotal, lastScorchTime = -1;
    int charSeen = 0, charMax, charTotal, lastCharTime = -1, markTotal;
    {
        static cvar_t *pMax = NULL, *pTime = NULL, *pCMax = NULL, *pCTime = NULL;
        if (!pMax) {
            pMax  = cgi.Cvar_Get("coop_scorchMax", "14", CVAR_ARCHIVE);
            pTime = cgi.Cvar_Get("coop_scorchTime", "90", CVAR_ARCHIVE);
            pCMax  = cgi.Cvar_Get("coop_charMax", "24", CVAR_ARCHIVE);
            pCTime = cgi.Cvar_Get("coop_charTime", "300", CVAR_ARCHIVE);
        }
        scorchMax   = pMax->integer < 1 ? 1 : pMax->integer;
        scorchTotal = (int)(pTime->value * 1000.0f);
        if (scorchTotal < 5000) { scorchTotal = 5000; }
        charMax   = pCMax->integer < 1 ? 1 : pCMax->integer;
        charTotal = (int)(pCTime->value * 1000.0f);
        if (charTotal < 5000) { charTotal = 5000; }
    }
    int wbSeen = 0, wbMax, wbTotal, lastWbTime = -1;
    {
        static cvar_t *pWbMax = NULL, *pWbTime = NULL;
        if (!pWbMax) {
            pWbMax  = cgi.Cvar_Get("coop_wallBloodMax", "32", CVAR_ARCHIVE);
            pWbTime = cgi.Cvar_Get("coop_wallBloodTime", "60", CVAR_ARCHIVE);
        }
        wbMax   = pWbMax->integer < 1 ? 1 : pWbMax->integer;
        wbTotal = (int)(pWbTime->value * 1000.0f);
        if (wbTotal < 5000) { wbTotal = 5000; }
    }
    // [dismember-69] profiling aid: cg_hzmTerMarkStress N lays N persistent blood pools on the ground in front of the view
    {
        static cvar_t *pStress = NULL;
        if (!pStress) {
            pStress = cgi.Cvar_Get("cg_hzmTerMarkStress", "0", CVAR_TEMP);
        }
        if (pStress->integer > 0) {
            qhandle_t hPool = cgi.R_RegisterShader("coop_limbbloodpool");
            int       k, laid = 0, nMiss[3] = {0, 0, 0};
            for (k = 0; k < pStress->integer * 4 && laid < pStress->integer; k++) {
                trace_t tr;
                vec3_t  a, b, fwd;
                float   d = 80.0f + random() * 620.0f, sd = crandom() * d * 0.7f;
                VectorCopy(cg.refdef.viewaxis[0], fwd);
                fwd[2] = 0;
                VectorNormalize(fwd);
                a[0] = cg.refdef.vieworg[0] + fwd[0] * d - fwd[1] * sd;
                a[1] = cg.refdef.vieworg[1] + fwd[1] * d + fwd[0] * sd;
                a[2] = cg.refdef.vieworg[2];
                VectorCopy(a, b);
                b[2] -= 16384;
                CG_Trace(&tr, a, vec3_origin, vec3_origin, b, ENTITYNUM_NONE, CONTENTS_SOLID, qfalse, qfalse, "TerMarkStress");
                if (tr.fraction >= 1.0f || tr.allsolid || tr.plane.normal[2] < 0.5f) {
                    nMiss[tr.allsolid ? 0 : (tr.fraction >= 1.0f ? 1 : 2)]++;
                    continue;
                }
                CG_ImpactMarkSimple(hPool, tr.endpos, tr.plane.normal, random() * 360, 20 + random() * 20, 0.19f, 0.012f,
                                    0.008f, 1, qfalse, qfalse, qfalse, qfalse);
                laid++;
            }
            cgi.Printf("TERMARKSTRESS laid %d (allsolid %d nohit %d steep %d) from %.0f %.0f %.0f\n", laid, nMiss[0], nMiss[1], nMiss[2],
                       cg.refdef.vieworg[0], cg.refdef.vieworg[1], cg.refdef.vieworg[2]);
            cgi.Cvar_Set("cg_hzmTerMarkStress", "0");
        }
    }
    // [dismember-69] live terrain decals are capped, oldest out (the list runs newest first): on gl2 every terrain
    // mark fragment is re-heighted to the LOD mesh each frame it is drawn, so their count is what the frame pays for
    int terSeen = 0, terMax, lastTerTime = -1;
    vec3_t lastTerPos = {0, 0, 0};
    {
        static cvar_t *pTerMax = NULL;
        if (!pTerMax) {
            pTerMax = cgi.Cvar_Get("coop_terrainMarkMax", "128", CVAR_ARCHIVE);
        }
        terMax = pTerMax->integer < 8 ? 8 : pTerMax->integer;
    }
    viewleafnum = cgi.CM_PointLeafnum(cg.refdef.vieworg);
    for (pMark = cg_activeMarkObjs.nextMark; pMark != &cg_activeMarkObjs; pMark = pNext) {
        // grab next now, so if the local entity is freed we
        // still have it
        pNext = pMark->nextMark;
        if (CG_IsWallBloodShader(pMark->markShader) && (cg.time / 1000) != ((cg.time - cg.frametime) / 1000)
            && cgi.Cvar_Get("coop_wbWhite", "0", 0)->integer) {
            cgi.Printf("^~^~^ WBMARK t=%d kill=%d pvs=%d cull=%d pos=(%.0f %.0f %.0f) r=%.0f polys=%d mod=(%d %d %d %d) idx=%d\n",
                       pMark->time, pMark->killTime, (int)cgi.CM_LeafInPVS(viewleafnum, pMark->leafnum),
                       (int)CG_FrustumCullSphere(pMark->pos, pMark->radius), pMark->pos[0], pMark->pos[1], pMark->pos[2],
                       pMark->radius, pMark->markPolys ? pMark->markPolys->numVerts : -1,
                       pMark->markPolys ? pMark->markPolys->verts[0].modulate[0] : -1,
                       pMark->markPolys ? pMark->markPolys->verts[0].modulate[1] : -1,
                       pMark->markPolys ? pMark->markPolys->verts[0].modulate[2] : -1,
                       pMark->markPolys ? pMark->markPolys->verts[0].modulate[3] : -1,
                       pMark->markPolys ? pMark->markPolys->iIndex : -99);
        }

        // see if it is time to completely remove it
        {
            int total = MARK_TOTAL_TIME;
            int byoLife = CG_HzmByoDecalLife(pMark->markShader);
            if (CG_IsCharShader(pMark->markShader)) {
                total = charTotal;
                if (pMark->time != lastCharTime) {
                    lastCharTime = pMark->time;
                    charSeen++;
                }
                if (charSeen > charMax && !pMark->killTime) {
                    pMark->killTime = cg.time;
                }
                if (pMark->killTime && cg.time > pMark->killTime + 2000) {
                    CG_FreeMarkObj(pMark);
                    continue;
                }
            } else if (byoLife) {
                total = byoLife;
            } else if (CG_IsScorchShader(pMark->markShader)) {
                total = scorchTotal;
                if (pMark->time != lastScorchTime) {   // one decal can be several mark objects (one per surface fragment group): count decals
                    lastScorchTime = pMark->time;
                    scorchSeen++;
                }
                if (scorchSeen > scorchMax && !pMark->killTime) {
                    pMark->killTime = cg.time;
                }
                if (pMark->killTime && cg.time > pMark->killTime + 2000) {
                    CG_FreeMarkObj(pMark);
                    continue;
                }
            }
            if (CG_IsWallBloodShader(pMark->markShader)) {
                total = wbTotal;
                if (pMark->time != lastWbTime) {   // one decal can be several mark objects: count decals
                    lastWbTime = pMark->time;
                    wbSeen++;
                }
                if (wbSeen > wbMax && !pMark->killTime) {
                    pMark->killTime = cg.time;
                }
                if (pMark->killTime) {
                    CG_WbKilledPush(pMark->time); // its runs (and any still growing) go with it
                }
                if (pMark->killTime && cg.time > pMark->killTime + 2000) {
                    CG_FreeMarkObj(pMark);
                    continue;
                }
            }
            if (CG_IsWallBloodRunShader(pMark->markShader)) {
                // a run carries its spatter's time: the same lifetime; not counted toward coop_wallBloodMax on its own,
                // but culled when its spatter is (the spatter is older in the list, so this lands a frame later)
                total = wbTotal;
                if (!pMark->killTime && CG_WbParentKilled(pMark->time)) {
                    pMark->killTime = cg.time;
                }
                if (pMark->killTime && cg.time > pMark->killTime + 2000) {
                    CG_FreeMarkObj(pMark);
                    continue;
                }
            }
            if (pMark->markPolys && pMark->markPolys->iIndex > 0) {
                // one decal can be several mark objects (one per fragment group): count decals. Same-frame decals
                // (a blast's lobes, a burst) share the time, so a neighbour only joins the group when it overlaps
                if (pMark->time != lastTerTime || Distance(pMark->pos, lastTerPos) > pMark->radius * 2.0f + 8.0f) {
                    lastTerTime = pMark->time;
                    VectorCopy(pMark->pos, lastTerPos);
                    terSeen++;
                }
                if (terSeen > terMax && !pMark->killTime) {
                    pMark->killTime = cg.time;
                }
                if (pMark->killTime && cg.time > pMark->killTime + 2000) {
                    CG_FreeMarkObj(pMark);
                    continue;
                }
            }
            if (pMark->alphaFade && cg.time > pMark->time + total) {
                CG_FreeMarkObj(pMark);
                continue;
            }
        }

        if (pMark->markPolys->iIndex < 0 && !CG_UpdateMarkPosition(pMark)) {
            if (pMark->lastVisTime < cg.time - 3000) {
                CG_FreeMarkObj(pMark);
            }
            continue;
        }

        if (!cgi.CM_LeafInPVS(viewleafnum, pMark->leafnum)) {
            continue;
        }

        if (pMark->markPolys->iIndex < 0) {
            vec3_t vWorldPos;
            CG_FragmentPosToWorldPos(pMark->pos, vWorldPos);
            if (CG_FrustumCullSphere(vWorldPos, pMark->radius)) {
                continue;
            }
        } else {
            if (CG_FrustumCullSphere(pMark->pos, pMark->radius)) {
                continue;
            }
        }

        pMark->lastVisTime = cg.time;
        if (pMark->fadein) {
            fade = 255 * (cg.time - pMark->time) / MARK_FADE_TIME;
            if (fade > 255) {
                fade          = 255;
                pMark->fadein = 0;
            }

            for (pPoly = pMark->markPolys; pPoly; pPoly = pPoly->nextPoly) {
                for (j = 0; j < pPoly->numVerts; j++) {
                    pPoly->verts[j].modulate[3] = fade;
                }
            }
        }

        if (pMark->killTime) {
            fade = 255 - 255 * (cg.time - pMark->killTime) / 2000;
            if (fade < 0) { fade = 0; }
            for (pPoly = pMark->markPolys; pPoly; pPoly = pPoly->nextPoly) {
                for (j = 0; j < pPoly->numVerts; j++) {
                    pPoly->verts[j].modulate[3] = fade;
                }
            }
        } else if (pMark->alphaFade) {
            int byoLife = CG_HzmByoDecalLife(pMark->markShader);
            markTotal = CG_IsCharShader(pMark->markShader)       ? charTotal
                      : byoLife                                    ? byoLife
                      : CG_IsScorchShader(pMark->markShader)      ? scorchTotal
                      : CG_IsWallBloodShader(pMark->markShader) || CG_IsWallBloodRunShader(pMark->markShader) ? wbTotal
                                                                   : MARK_TOTAL_TIME;
            t = pMark->time + markTotal - cg.time;
            if (t < MARK_FADE_TIME) {
                fade = 255 * t / MARK_FADE_TIME;
                for (pPoly = pMark->markPolys; pPoly; pPoly = pPoly->nextPoly) {
                    for (j = 0; j < pPoly->numVerts; j++) {
                        pPoly->verts[j].modulate[3] = fade;
                    }
                }
            }
        }

        // [C3, user 2026-12-18] wall blood is alpha-blended in the floor blood's colour now (scripts/coop_wallblood.shader):
        // the fade is alpha alone. (The multiply stain it replaced copied alpha into rgb here every frame - under the new
        // blend that drew the marks and runs WHITE: QA gal31w.)

        for (pPoly = pMark->markPolys; pPoly; pPoly = pPoly->nextPoly) {
            if (pPoly->iIndex < 0) {
                memcpy(tmpVerts, pPoly->verts, 24 * pPoly->numVerts);
                pVert = tmpVerts;
            } else {
                pVert = pPoly->verts;
            }

            CG_AddFragmentToScene(pPoly->iIndex, pMark->markShader, pPoly->numVerts, pVert);
        }
    }

    CG_WallBloodRunsUpdate();
    CG_PoolGrowUpdate(); // [gore109 pools]
    CG_AddTreadMarks();
}

qboolean CG_CheckMakeMarkOnEntity(int iEntIndex)
{
    if (iEntIndex == ENTITYNUM_WORLD) {
        return qtrue;
    }

    if (iEntIndex == ENTITYNUM_NONE) {
        return qfalse;
    }

    if (cg_entities[iEntIndex].currentState.solid != SOLID_BMODEL) {
        return qfalse;
    }

    if (cg_entities[iEntIndex].currentState.modelindex < 0
        || cg_entities[iEntIndex].currentState.modelindex > cgi.CM_NumInlineModels()) {
        return qfalse;
    }

    return qtrue;
}

void CG_InitTestTreadMark()
{
    cg_treadmark_test = cgi.Cvar_Get("cg_treadmark_test", "0", 0);
}

int CG_StartTreadMark(int iReference, qhandle_t treadShader, const vec3_t vStartPos, float fWidth, float fAlpha)
{
    int          i;
    int          iTreadNum;
    treadMark_t *pTread;

    if (!cg_bMarksInitialized) {
        return -1;
    }

    if (!cg_addMarks->integer) {
        return -1;
    }

    iTreadNum = -1;
    for (i = 0; i < MAX_TREAD_MARKS; i++) {
        if (!cg_treadMarks[i].iState) {
            iTreadNum = i;
            pTread    = &cg_treadMarks[i];
            break;
        }
    }

    if (iTreadNum == -1) {
        return -1;
    }

    memset(pTread, 0, sizeof(*pTread));
    pTread->iState           = 1;
    pTread->iReferenceNumber = iReference;
    pTread->iLastTime        = cg.time;
    pTread->hTreadShader     = treadShader;
    pTread->fWidth           = fWidth * 0.5;
    VectorCopy(vStartPos, pTread->vMidPos);
    VectorCopy(vStartPos, pTread->vEndPos);

    if (fAlpha < 0.0) {
        pTread->fMidAlpha = 255.0;
    } else {
        pTread->fMidAlpha = fAlpha * 255.0;
    }

    pTread->fEndAlpha = pTread->fMidAlpha;
    return iTreadNum;
}

qboolean
CG_MakeTreadMarkDecal_PerPolyCallback(const vec3_t *markPoints, markFragment_t *mf, polyVert_t *verts, void *pCustom)
{
    int                 j;
    float               fDist;
    float               fSideDist;
    float               fSideAlpha;
    float               fCenterAlpha;
    float               fFrac;
    float               fTex, fAlpha;
    polyVert_t         *v;
    cg_treadmarkinfo_t *pInfo;

    pInfo = (cg_treadmarkinfo_t *)pCustom;

    if (mf->iIndex < 0) {
        vec3_t vWorldPos;

        if (!CG_GetMarkInlineModelOrientation(mf->iIndex)) {
            return qfalse;
        }

        for (j = 0; j < mf->numPoints; j++) {
            v = &verts[j];
            VectorCopy(markPoints[mf->firstPoint + j], v->xyz);
            v->modulate[0] = pInfo->colors[0];
            v->modulate[1] = pInfo->colors[1];
            v->modulate[2] = pInfo->colors[2];
            v->modulate[3] = pInfo->colors[3];

            CG_FragmentPosToWorldPos(v->xyz, vWorldPos);
            fSideDist = DotProduct(pInfo->vRight, vWorldPos) - pInfo->fRightCenterDist;
            v->st[0]  = (fSideDist + pInfo->pTread->fWidth) * pInfo->fOODoubleWidth;

            fSideAlpha = fSideDist * pInfo->fOOWidth;
            fDist      = DotProduct(vWorldPos, pInfo->vDirection);
            if (fSideAlpha < 0) {
                fSideAlpha = -fSideAlpha;
                v->st[1]   = pInfo->fStartTex + ((fDist - pInfo->fLeftStartDist) * pInfo->fLeftTexScale * fSideAlpha)
                         + ((fDist - pInfo->fStartDist) * pInfo->fCenterTexScale * (1.0 - fSideAlpha));
                v->modulate[3] = pInfo->fStartAlpha
                               + (1.0 - fSideAlpha)
                                     * ((fDist - pInfo->fStartDist) * pInfo->fCenterTexScale * pInfo->fCenterAlphaScale)
                               + (fDist - pInfo->fLeftStartDist) * pInfo->fLeftAlphaScale * fSideAlpha;
            } else {
                v->st[1] = pInfo->fStartTex + ((fDist - pInfo->fRightStartDist) * pInfo->fRightTexScale * fSideAlpha)
                         + ((fDist - pInfo->fStartDist) * pInfo->fCenterTexScale * (1.0 - fSideAlpha));
                v->modulate[3] = pInfo->fStartAlpha
                               + (1.0 - fSideAlpha)
                                     * ((fDist - pInfo->fStartDist) * pInfo->fCenterTexScale * pInfo->fCenterAlphaScale)
                               + (fDist - pInfo->fRightStartDist) * pInfo->fRightAlphaScale * fSideAlpha;
            }
        }
    } else {
        for (j = 0; j < mf->numPoints; j++) {
            v = &verts[j];
            VectorCopy(markPoints[mf->firstPoint + j], v->xyz);
            v->modulate[0] = pInfo->colors[0];
            v->modulate[1] = pInfo->colors[1];
            v->modulate[2] = pInfo->colors[2];
            v->modulate[3] = pInfo->colors[3];

            fSideDist = DotProduct(pInfo->vRight, v->xyz) - pInfo->fRightCenterDist;
            v->st[0]  = (fSideDist + pInfo->pTread->fWidth) * pInfo->fOODoubleWidth;

            fSideAlpha = fSideDist * pInfo->fOOWidth;
            fDist      = DotProduct(v->xyz, pInfo->vDirection);
            if (fSideAlpha < 0) {
                fSideAlpha = -fSideAlpha;
                fTex       = (fDist - pInfo->fLeftStartDist) * pInfo->fLeftTexScale;
                fAlpha     = (fDist - pInfo->fLeftStartDist) * pInfo->fLeftAlphaScale;
            } else {
                fTex   = (fDist - pInfo->fRightStartDist) * pInfo->fRightTexScale;
                fAlpha = (fDist - pInfo->fRightStartDist) * pInfo->fRightAlphaScale;
            }

            v->st[1] = pInfo->fStartTex + (fTex * fSideAlpha)
                     + (fDist - pInfo->fStartDist) * pInfo->fCenterTexScale * (1.0 - fSideAlpha);
            v->modulate[3] = pInfo->fStartAlpha
                           + ((1.0 - fSideAlpha) * ((fDist - pInfo->fStartDist) * pInfo->fCenterAlphaScale))
                           + (fAlpha * fSideAlpha);
        }
    }

    return qtrue;
}

int CG_MakeTreadMarkDecal_GetLeafCallback(markFragment_t *mf, void *pCustom)
{
    return ((cg_treadmarkinfo_t *)pCustom)->leafnum;
}

void CG_MakeTreadMarkDecal(treadMark_t *pTread, qboolean bStartSegment, qboolean bTemporary)
{
    int                i;
    int                numFragments;
    vec3_t             originalPoints[4];
    vec3_t             markPoints[MAX_MARK_POLYVERTS];
    vec3_t             projection;
    markFragment_t     markFragments[MAX_MARK_FRAGMENTS];
    markFragment_t    *mf;
    cg_treadmarkinfo_t info;
    float              fEndAlpha, fEndTex;
    float              fDist;
    vec3_t             vStartCenter;
    vec3_t             vEndCenter;
    vec3_t             vDelta;
    vec3_t             origin;
    float              fRadiusSquared;

    if (bStartSegment) {
        VectorCopy(pTread->vStartVerts[1], originalPoints[0]);
        VectorCopy(pTread->vStartVerts[0], originalPoints[1]);
        VectorCopy(pTread->vMidVerts[0], originalPoints[2]);
        VectorCopy(pTread->vMidVerts[1], originalPoints[3]);

        info.fStartAlpha = pTread->fStartAlpha;
        fEndAlpha        = pTread->fMidAlpha;
        info.fStartTex   = pTread->fStartTexCoord;
        fEndTex          = pTread->fMidTexCoord;

        // Calculate the start center
        VectorAdd(originalPoints[1], originalPoints[0], vStartCenter);
        VectorScale(vStartCenter, 0.5, vStartCenter);
        VectorCopy(pTread->vMidPos, vEndCenter);
        VectorCopy(pTread->vStartDir, info.vDirection);
    } else {
        VectorCopy(pTread->vMidVerts[1], originalPoints[0]);
        VectorCopy(pTread->vMidVerts[0], originalPoints[1]);
        VectorCopy(pTread->vEndVerts[0], originalPoints[2]);
        VectorCopy(pTread->vEndVerts[1], originalPoints[3]);

        info.fStartAlpha = pTread->fMidAlpha;
        fEndAlpha        = pTread->fEndAlpha;
        info.fStartTex   = pTread->fMidTexCoord;
        fEndTex          = pTread->fEndTexCoord;

        VectorCopy(pTread->vMidPos, vStartCenter);
        VectorCopy(pTread->vEndPos, vEndCenter);

        // Calculate the direction
        VectorSubtract(vEndCenter, vStartCenter, info.vDirection);
        VectorNormalizeFast(info.vDirection);
    }

    CrossProduct(vec_upwards, info.vDirection, info.vRight);
    info.fRightCenterDist = DotProduct(vEndCenter, info.vRight);
    info.fOODoubleWidth   = 0.5 / pTread->fWidth;
    info.fOOWidth         = info.fOODoubleWidth * 2;
    info.fStartDist       = DotProduct(info.vDirection, vStartCenter);
    info.fRightStartDist  = DotProduct(info.vDirection, originalPoints[1]);
    info.fLeftStartDist   = DotProduct(info.vDirection, originalPoints[0]);

    //
    // Center
    //

    VectorSubtract(vEndCenter, vStartCenter, vDelta);
    fDist = VectorLength(vDelta);

    fRadiusSquared = (Square(fDist) + Square(pTread->fWidth)) * 0.25;

    info.fCenterTexScale   = (fEndTex - info.fStartTex) / fDist;
    info.fCenterAlphaScale = (fEndAlpha - info.fStartAlpha) / fDist;

    //
    // Right
    //

    VectorSubtract(originalPoints[2], originalPoints[1], vDelta);
    fDist = VectorLength(vDelta);

    info.fRightTexScale   = (fEndTex - info.fStartTex) / fDist;
    info.fRightAlphaScale = (fEndAlpha - info.fStartAlpha) / fDist;

    //
    // Left
    //

    VectorSubtract(originalPoints[3], originalPoints[1], vDelta);
    fDist = VectorLength(vDelta);

    info.fLeftTexScale   = (fEndTex - info.fStartTex) / fDist;
    info.fLeftAlphaScale = (fEndAlpha - info.fStartAlpha) / fDist;

    VectorSet(projection, 0, 0, -32);
    info.colors[0] = info.colors[1] = info.colors[2] = info.colors[3] = -1;

    numFragments = CG_GetMarkFragments(4, originalPoints, projection, markPoints, markFragments, fRadiusSquared);
    VectorAdd(vStartCenter, vEndCenter, origin);
    VectorScale(origin, 0.5, origin);
    info.leafnum = cgi.CM_PointLeafnum(origin);
    info.pTread  = pTread;

    if (bTemporary) {
        for (i = 0; i < numFragments; i++) {
            polyVert_t verts[8];

            mf = &markFragments[i];
            if (mf->numPoints > 8) {
                mf->numPoints = 8;
            }
            if (CG_MakeTreadMarkDecal_PerPolyCallback(markPoints, mf, verts, &info)) {
                CG_AddFragmentToScene(mf->iIndex, pTread->hTreadShader, mf->numPoints, verts);
            }
        }
    } else {
        CG_AssembleFinalMarks(
            markPoints,
            markFragments,
            numFragments,
            &CG_MakeTreadMarkDecal_PerPolyCallback,
            &CG_MakeTreadMarkDecal_GetLeafCallback,
            &info,
            origin,
            sqrt(fRadiusSquared),
            pTread->hTreadShader,
            qfalse,
            qfalse
        );
    }
}

int CG_UpdateTreadMark(int iReference, const vec3_t vNewPos, float fAlpha)
{
    int          i;
    int          iTreadNum;
    float        fDist;
    float        fSplitLength;
    float        fNewLength;
    float        fTmp;
    qboolean     bDoSegmentation;
    vec3_t       vDelta, vDeltaNorm;
    vec3_t       vDir, vMidDir;
    vec3_t       vRight;
    treadMark_t *pTread;

    iTreadNum = -1;

    for (i = 0; i < MAX_TREAD_MARKS; i++) {
        if (cg_treadMarks[i].iReferenceNumber == iReference) {
            iTreadNum = i;
            pTread    = &cg_treadMarks[i];
        }
    }

    if (iTreadNum == -1 || !pTread->iState) {
        return -1;
    }

    pTread->iLastTime = cg.time;

    if (VectorCompare(pTread->vEndPos, vNewPos)) {
        if (fAlpha >= 0) {
            pTread->fEndAlpha = fAlpha * 255.0;
        }
        return 0;
    }

    VectorSubtract(vNewPos, pTread->vMidPos, vDelta);
    fDist = VectorNormalize2(vDelta, vDeltaNorm);
    if (pTread->iState == 1) {
        fSplitLength    = 0;
        bDoSegmentation = qfalse;
    } else {
        VectorAdd(vDeltaNorm, pTread->vStartDir, vMidDir);
        VectorScale(vMidDir, 0.5, vMidDir);
        VectorNormalizeFast(vMidDir);

        fTmp         = DotProduct(vMidDir, vDeltaNorm);
        fSplitLength = pTread->fWidth / fTmp;

        if (fTmp < -0.5) {
            fTmp = fTmp
                 * (fTmp
                        * (fTmp
                               * (fTmp * (fTmp * (fTmp * -337.31875783205 + -1237.54375255107) + -1802.11467325687)
                                  + -1303.19904613494)
                           + -471.347871690988)
                    + -70.0883838161826);
        } else if (fTmp > 0.5) {
            fTmp = fTmp
                     * (fTmp
                            * (fTmp
                                   * (fTmp * (fTmp * (fTmp * -1507.55394345521 + 6580.58002318442) + -11860.0735285953)
                                      + 11290.7510782536)
                               + -5986.89654545347)
                        + 1675.66417006387)
                 + -192.426950291139;
        } else {
            fTmp = fTmp * (fTmp * -0.531387674508458 + -2.11e-14) + 1.00086138065435;
        }

        fNewLength = fSplitLength * fTmp;
        if (fNewLength + 24 > fDist) {
            bDoSegmentation = qfalse;
        } else if (fSplitLength < -1) {
            fSplitLength    = -fSplitLength;
            bDoSegmentation = qtrue;
        } else if (fDist > 256) {
            bDoSegmentation = qtrue;
        } else {
            CrossProduct(vec_upwards, pTread->vStartDir, vRight);
            VectorNormalizeFast(vRight);
            bDoSegmentation = fabs(DotProduct(vRight, vDelta)) > 16;
        }
    }

    if (pTread->iState == 2 && bDoSegmentation) {
        VectorCopy(pTread->vMidVerts[0], pTread->vStartVerts[0]);
        VectorCopy(pTread->vMidVerts[1], pTread->vStartVerts[1]);
        pTread->fMidTexCoord = pTread->fEndTexCoord;
        pTread->fMidAlpha    = pTread->fEndAlpha;
        VectorCopy(vNewPos, pTread->vEndPos);

        if (fAlpha >= 0) {
            pTread->fEndAlpha = fAlpha * 255.0;
        }

        pTread->iState = 3;
    } else if (pTread->iState == 0 || pTread->iState == 1) {
        VectorCopy(vNewPos, pTread->vEndPos);

        if (fAlpha >= 0) {
            pTread->fEndAlpha = fAlpha * 255.0;
        }

        CrossProduct(vec_upwards, vDeltaNorm, vDir);
        VectorMA(pTread->vMidPos, pTread->fWidth, vDir, pTread->vMidVerts[0]);
        VectorMA(pTread->vMidPos, 0.0 - pTread->fWidth, vDir, pTread->vMidVerts[1]);
        VectorMA(pTread->vEndPos, pTread->fWidth, vDir, pTread->vEndVerts[0]);
        VectorMA(pTread->vEndPos, 0.0 - pTread->fWidth, vDir, pTread->vEndVerts[1]);

        pTread->fEndTexCoord = fDist / 32.0;

        if (pTread->iState == 1 && fDist > 8) {
            VectorCopy(vDelta, pTread->vStartDir);
            pTread->iState = 2;
        }
        return 0;
    } else {
        if (bDoSegmentation) {
            CG_MakeTreadMarkDecal(pTread, qtrue, qfalse);

            VectorCopy(pTread->vMidVerts[0], pTread->vStartVerts[0]);
            VectorCopy(pTread->vMidVerts[1], pTread->vStartVerts[1]);
            VectorSubtract(pTread->vEndPos, pTread->vMidPos, pTread->vStartDir);
            VectorNormalizeFast(pTread->vStartDir);
            VectorCopy(pTread->vEndPos, pTread->vMidPos);
            pTread->fMidTexCoord = pTread->fEndTexCoord;
            pTread->fMidAlpha    = pTread->fEndAlpha;

            if (pTread->fStartTexCoord >= 1.0) {
                pTread->fMidTexCoord -= (int)pTread->fStartTexCoord;
                pTread->fStartTexCoord -= (int)pTread->fStartTexCoord;
            }
        }

        VectorCopy(vNewPos, pTread->vEndPos);
        pTread->fEndTexCoord = pTread->fMidTexCoord + fDist / 32.0;

        if (fAlpha >= 0) {
            pTread->fEndAlpha = fAlpha * 255.0;
        }
    }

    CrossProduct(vec_upwards, vMidDir, vRight);
    VectorNormalizeFast(vRight);
    VectorMA(pTread->vMidPos, fSplitLength, vRight, pTread->vMidVerts[0]);
    VectorMA(pTread->vMidPos, 0.0 - fSplitLength, vRight, pTread->vMidVerts[1]);
    CrossProduct(vec_upwards, vDeltaNorm, vRight);
    VectorNormalizeFast(vRight);
    VectorMA(pTread->vEndPos, pTread->fWidth, vRight, pTread->vEndVerts[0]);
    VectorMA(pTread->vEndPos, 0.0 - pTread->fWidth, vRight, pTread->vEndVerts[1]);

    return 0;
}

void CG_AddTreadMarks()
{
    treadMark_t *pTread;
    trace_t      trace;
    vec3_t       vPos, vEnd;
    int          i;

    if (cg_treadmark_test->integer) {
        VectorCopy(cg.predicted_player_state.origin, vPos);
        VectorCopy(vPos, vEnd);
        vPos[2] += 32.0f;
        vEnd[2] -= 128.0f;

        CG_Trace(
            &trace,
            vPos,
            vec3_origin,
            vec3_origin,
            vEnd,
            cg.snap->ps.clientNum,
            MASK_SHOT,
            qfalse,
            qtrue,
            "CG_AddTreadMarks test"
        );

        if (trace.fraction < 1.0 && CG_UpdateTreadMark(1, trace.endpos, 1.0) == -1) {
            qhandle_t shader = cgi.R_RegisterShader("testtread");

            CG_StartTreadMark(1, shader, trace.endpos, cg_treadmark_test->integer, 1.0);
        }
    }

    for (i = 0; i < MAX_TREAD_MARKS; i++) {
        pTread = &cg_treadMarks[i];

        if (!pTread->iState) {
            continue;
        }

        if (cg.time - pTread->iLastTime > 500) {
            if (pTread->iState == 3) {
                CG_MakeTreadMarkDecal(pTread, qtrue, qfalse);
            }
            CG_MakeTreadMarkDecal(pTread, qfalse, qfalse);
            pTread->iState = 0;
        } else {
            if (pTread->iState == 3) {
                CG_MakeTreadMarkDecal(pTread, qtrue, qtrue);
            }
            CG_MakeTreadMarkDecal(pTread, qfalse, qtrue);
        }
    }
}

int CG_PermanentMark(
    vec3_t          origin,
    vec3_t          dir,
    float           orientation,
    float           fSScale,
    float           fTScale,
    float           red,
    float           green,
    float           blue,
    float           alpha,
    qboolean        dolighting,
    float           fSCenter,
    float           fTCenter,
    markFragment_t *pMarkFragments,
    void           *pVoidPolyVerts
)
{
    byte            colors[4];
    int             i, j;
    int             numFragments;
    float           fSScale2, fTScale2;
    float           fSScale3, fTScale3;
    float           texCoordScaleS, texCoordScaleT;
    vec3_t          originalPoints[4];
    vec3_t          markPoints[MAX_MARK_POLYVERTS];
    vec3_t          projection;
    vec3_t          vLight;
    vec3_t          vTmp;
    vec3_t          axis[3];
    markFragment_t *mf;
    polyVert_t     *pPolyVerts;
    polyVert_t     *v;
    clipHandle_t    cmodel;
    trace_t         trace;
    float           fRadiusSquared;

    pPolyVerts = (polyVert_t *)pVoidPolyVerts;

    VectorMA(origin, -2048, dir, vTmp);
    VectorAdd(origin, dir, origin);
    CG_Trace(
        &trace, origin, vec3_origin, vec3_origin, vTmp, ENTITYNUM_NONE, MASK_MARK, qfalse, qtrue, "CG_PermanentMark"
    );

    if (trace.fraction == 1) {
        return 0;
    }

    VectorCopy(trace.endpos, origin);
    VectorCopy(trace.plane.normal, dir);

    if (!fSScale) {
        fSScale = 1.0;
    }
    if (!fTScale) {
        fTScale = 1.0;
    }
    texCoordScaleT = 0.5 / fTScale;
    texCoordScaleS = 0.5 / fSScale;
    if (fSCenter < 0.0 || fSCenter > 1.0) {
        fSCenter = 0.5;
    }
    if (fTCenter < 0.0 || fTCenter > 1.0) {
        fTCenter = 0.5;
    }
    fRadiusSquared = fSScale * fSScale;
    fRadiusSquared = fTScale * fTScale + fRadiusSquared;
    fSScale2       = (fSScale * (1.0 - fSCenter)) * 2;
    fTScale2       = (fTScale * (1.0 - fTCenter)) * 2;
    fSScale3       = fSCenter * 2 * fSScale;
    fTScale3       = fTCenter * 2 * fTScale;

    VectorNormalize2(dir, axis[0]);
    PerpendicularVector(axis[1], axis[0]);
    RotatePointAroundVector(axis[2], axis[0], axis[1], orientation);
    CrossProduct(axis[0], axis[2], axis[1]);

    // create the full polygon
    for (i = 0; i < 3; i++) {
        originalPoints[0][i] = origin[i] - fSScale3 * axis[1][i] - fTScale3 * axis[2][i];
        originalPoints[1][i] = origin[i] + fSScale2 * axis[1][i] - fTScale3 * axis[2][i];
        originalPoints[2][i] = origin[i] + fSScale2 * axis[1][i] + fTScale2 * axis[2][i];
        originalPoints[3][i] = origin[i] - fSScale3 * axis[1][i] + fTScale2 * axis[2][i];
    }

    VectorScale(dir, -32, projection);
    numFragments = CG_GetMarkFragments(
        ARRAY_LEN(originalPoints), originalPoints, projection, markPoints, pMarkFragments, fRadiusSquared
    );

    if (!dolighting) {
        colors[0] = (int)(red * 255.0f);
        colors[1] = (int)(green * 255.0f);
        colors[2] = (int)(blue * 255.0f);
    }

    colors[3] = (int)(alpha * 255.0f);

    for (i = 0, mf = pMarkFragments; i < numFragments; i++, mf++) {
        vec3_t vWorldPos;
        vec3_t delta;

        if (mf->numPoints > 8) {
            mf->numPoints = 8;
        }

        if (mf->iIndex >= 0) {
            for (j = 0; j < mf->numPoints; j++) {
                v = &pPolyVerts[mf->firstPoint + j];
                VectorCopy(markPoints[mf->firstPoint + j], v->xyz);

                if (dolighting) {
                    cgi.R_GetLightingForDecal(vLight, dir, v->xyz);

                    colors[0] = (int)(red * vLight[0]);
                    colors[1] = (int)(green * vLight[1]);
                    colors[2] = (int)(blue * vLight[2]);
                }

                v->modulate[0] = colors[0];
                v->modulate[1] = colors[1];
                v->modulate[2] = colors[2];
                v->modulate[3] = colors[3];

                VectorSubtract(v->xyz, origin, delta);
                v->st[0] = fSCenter + DotProduct(delta, axis[1]) * texCoordScaleS;
                v->st[1] = fTCenter + DotProduct(delta, axis[2]) * texCoordScaleT;
            }
        } else if (CG_GetMarkInlineModelOrientation(mf->iIndex)) {
            for (j = 0; j < mf->numPoints; j++) {
                v = &pPolyVerts[mf->firstPoint + j];
                VectorCopy(markPoints[mf->firstPoint + j], v->xyz);

                if (dolighting) {
                    CG_FragmentPosToWorldPos(v->xyz, vWorldPos);
                    cgi.R_GetLightingForDecal(vLight, dir, v->xyz);

                    colors[0] = (int)(red * vLight[0]);
                    colors[1] = (int)(green * vLight[1]);
                    colors[2] = (int)(blue * vLight[2]);
                }

                v->modulate[0] = colors[0];
                v->modulate[1] = colors[1];
                v->modulate[2] = colors[2];
                v->modulate[3] = colors[3];

                VectorSubtract(v->xyz, origin, delta);
                v->st[0] = fSCenter + DotProduct(delta, axis[1]) * texCoordScaleS;
                v->st[1] = fTCenter + DotProduct(delta, axis[2]) * texCoordScaleT;
            }

            mf->iIndex = -cgi.CM_InlineModel(cg_entities[-mf->iIndex].currentState.modelindex);
        } else {
            mf->numPoints = 0;
        }
    }

    return numFragments;
}

int CG_PermanentTreadMarkDecal(
    treadMark_t    *pTread,
    qboolean        bStartSegment,
    qboolean        dolighting,
    markFragment_t *pMarkFragments,
    void           *pVoidPolyVerts
)
{
    byte            colors[4];
    int             i, j;
    int             numFragments;
    vec3_t          originalPoints[4];
    vec3_t          markPoints[MAX_MARK_POLYVERTS];
    vec3_t          projection;
    vec3_t          vLight;
    markFragment_t *mf;
    polyVert_t     *pPolyVerts;
    polyVert_t     *v;
    clipHandle_t    cmodel;
    float           fStartAlpha, fEndAlpha;
    float           fStartTex, fEndTex;
    float           fRightCenterDist;
    float           fOOWidth, fOODoubleWidth;
    float           fDist, fSideDist;
    float           fFrac;
    float           fStartDist, fRightStartDist, fLeftStartDist;
    float           fCenterTexScale, fRightTexScale, fLeftTexScale;
    float           fCenterAlphaScale, fRightAlphaScale, fLeftAlphaScale;
    float           fSideAlpha, fCenterAlpha;
    vec3_t          vStartCenter, vEndCenter;
    vec3_t          vDirection;
    vec3_t          vRight;
    vec3_t          vDelta;
    float           fRadiusSquared;

    pPolyVerts = (polyVert_t *)pVoidPolyVerts;

    if (bStartSegment) {
        VectorCopy(pTread->vStartVerts[1], originalPoints[0]);
        VectorCopy(pTread->vStartVerts[0], originalPoints[1]);
        VectorCopy(pTread->vMidVerts[0], originalPoints[2]);
        VectorCopy(pTread->vMidVerts[1], originalPoints[3]);

        fStartAlpha = pTread->fStartAlpha;
        fEndAlpha   = pTread->fMidAlpha;
        fStartTex   = pTread->fStartTexCoord;
        fEndTex     = pTread->fMidTexCoord;

        // Calculate the start center
        vStartCenter[0] = (originalPoints[1][0] + originalPoints[0][0]) * 0.5;
        vStartCenter[1] = (originalPoints[1][1] + originalPoints[0][1]) * 0.5;
        vStartCenter[2] = (originalPoints[1][2] + originalPoints[0][2]) * 0.5;
        VectorCopy(pTread->vMidPos, vEndCenter);
        VectorCopy(pTread->vStartDir, vDirection);
    } else {
        VectorCopy(pTread->vMidVerts[1], originalPoints[0]);
        VectorCopy(pTread->vMidVerts[0], originalPoints[1]);
        VectorCopy(pTread->vEndVerts[0], originalPoints[2]);
        VectorCopy(pTread->vEndVerts[1], originalPoints[3]);

        fStartAlpha = pTread->fMidAlpha;
        fEndAlpha   = pTread->fEndAlpha;
        fStartTex   = pTread->fMidTexCoord;
        fEndTex     = pTread->fEndTexCoord;

        VectorCopy(pTread->vMidPos, vStartCenter);
        VectorCopy(pTread->vEndPos, vEndCenter);

        // Calculate the direction
        VectorSubtract(vEndCenter, vStartCenter, vDirection);
        VectorNormalizeFast(vDirection);
    }

    CrossProduct(vec_upwards, vDirection, vRight);
    fRightCenterDist = DotProduct(vEndCenter, vRight);
    fOOWidth         = 1.0 / pTread->fWidth;
    fOODoubleWidth   = 1.0 / (pTread->fWidth * 2);
    fStartDist       = DotProduct(vDirection, vStartCenter);
    fRightStartDist  = DotProduct(vDirection, originalPoints[1]);
    fLeftStartDist   = DotProduct(vDirection, originalPoints[1]);

    //
    // Calculate center
    //
    VectorSubtract(vEndCenter, vStartCenter, vDelta);
    fDist             = VectorLength(vDelta);
    fCenterTexScale   = (fEndTex - fStartTex) / fDist;
    fCenterAlphaScale = (fEndAlpha - fStartAlpha) / fDist;
    fSideDist         = fDist;

    //
    // Calculate right
    //
    VectorSubtract(originalPoints[2], originalPoints[1], vDelta);
    fDist            = VectorLength(vDelta);
    fRightTexScale   = (fEndTex - fStartTex) / fDist;
    fRightAlphaScale = (fEndAlpha - fStartAlpha) / fDist;

    //
    // Calculate left
    //
    VectorSubtract(originalPoints[3], originalPoints[0], vDelta);
    fDist           = VectorLength(vDelta);
    fLeftTexScale   = (fEndTex - fStartTex) / fDist;
    fLeftAlphaScale = (fEndAlpha - fStartAlpha) / fDist;

    VectorSet(projection, 0, 0, -32);
    colors[0] = colors[1] = colors[2] = colors[3] = 0xff;

    numFragments = CG_GetMarkFragments(
        4, originalPoints, projection, markPoints, pMarkFragments, (Square(pTread->fWidth) + Square(fSideDist)) * 0.25
    );

    for (i = 0; i < numFragments; i++) {
        vec3_t vWorldPos;

        mf = &pMarkFragments[i];

        if (mf->numPoints > 8) {
            mf->numPoints = 8;
        }

        if (mf->iIndex >= 0) {
            for (j = 0; j < mf->numPoints; j++) {
                v = &pPolyVerts[mf->firstPoint + j];
                VectorCopy(markPoints[mf->firstPoint + j], v->xyz);

                if (dolighting) {
                    cgi.R_GetLightingForDecal(vLight, projection, v->xyz);

                    colors[0] = vLight[0];
                    colors[1] = vLight[1];
                    colors[2] = vLight[2];
                }

                fSideDist  = DotProduct(v->xyz, vRight) - fRightCenterDist;
                fSideAlpha = fSideDist * fOOWidth;
                v->st[0]   = (fSideDist + pTread->fWidth) * fOODoubleWidth;

                if (fSideAlpha < 0) {
                    fSideAlpha = -fSideAlpha;
                    v->st[1] =
                        fStartTex + ((DotProduct(v->xyz, vDirection) - fLeftStartDist) * fLeftTexScale * fSideAlpha);
                } else {
                    v->st[1] =
                        fStartTex + ((DotProduct(v->xyz, vDirection) - fRightStartDist) * fRightTexScale * fSideAlpha);
                }

                v->st[1] += (DotProduct(v->xyz, vDirection) - fStartDist) * fCenterTexScale * (1.0 - fSideAlpha);
            }
        } else if (CG_GetMarkInlineModelOrientation(mf->iIndex)) {
            for (j = 0; j < mf->numPoints; j++) {
                v = &pPolyVerts[mf->firstPoint + j];
                VectorCopy(markPoints[mf->firstPoint + j], v->xyz);

                if (dolighting) {
                    cgi.R_GetLightingForDecal(vLight, projection, v->xyz);

                    colors[0] = vLight[0];
                    colors[1] = vLight[1];
                    colors[2] = vLight[2];
                }

                v->modulate[0] = colors[0];
                v->modulate[1] = colors[1];
                v->modulate[2] = colors[2];
                v->modulate[3] = colors[3];

                CG_FragmentPosToWorldPos(v->xyz, vWorldPos);

                fSideDist  = DotProduct(vWorldPos, vRight) - fRightCenterDist;
                fSideAlpha = fSideDist * fOOWidth;
                v->st[0]   = (fSideDist + pTread->fWidth) * fOODoubleWidth;

                if (fSideAlpha < 0) {
                    fSideAlpha = -fSideAlpha;
                    v->st[1] =
                        fStartTex + ((DotProduct(vWorldPos, vDirection) - fLeftStartDist) * fLeftTexScale * fSideAlpha);
                } else {
                    v->st[1] = fStartTex
                             + ((DotProduct(vWorldPos, vDirection) - fRightStartDist) * fRightTexScale * fSideAlpha);
                }

                v->st[1] += (DotProduct(vWorldPos, vDirection) - fStartDist) * fCenterTexScale * (1.0 - fSideAlpha);
            }

            mf->iIndex = -cgi.CM_InlineModel(cg_entities[-mf->iIndex].currentState.modelindex);
        } else {
            mf->numPoints = 0;
        }
    }

    return numFragments;
}

int CG_PermanentUpdateTreadMark(
    treadMark_t *pTread, float fAlpha, float fMinSegment, float fMaxSegment, float fMaxOffset, float fTexScale
)
{
    trace_t  trace;
    float    fDist;
    float    fSplitLength;
    float    fNewLength;
    float    fTmp;
    qboolean bDoSegmentation;
    vec3_t   vPos;
    vec3_t   vEnd;
    vec3_t   vNewPos;
    vec3_t   vDelta, vDeltaNorm;
    vec3_t   vDir, vMidDir;
    vec3_t   vRight;

    VectorCopy(cg.predicted_player_state.origin, vPos);
    VectorCopy(cg.predicted_player_state.origin, vEnd);

    vPos[2] += 32;
    vEnd[2] -= 256;

    CG_Trace(
        &trace,
        vPos,
        vec3_origin,
        vec3_origin,
        vEnd,
        cg.snap->ps.clientNum,
        MASK_TREADMARK,
        qfalse,
        qtrue,
        "CG_PermanentUpdateTreadMark"
    );

    VectorCopy(trace.endpos, vNewPos);

    if (cg.time - pTread->iLastTime > 500) {
        VectorClear(pTread->vStartDir);
        VectorClear(pTread->vStartVerts[0]);
        VectorClear(pTread->vStartVerts[1]);
        pTread->fStartTexCoord = 0;
        pTread->fStartAlpha    = 0;

        VectorClear(pTread->vMidPos);
        VectorClear(pTread->vMidVerts[0]);
        VectorClear(pTread->vMidVerts[1]);
        pTread->fMidTexCoord = 0;
        pTread->fMidAlpha    = 0;

        VectorClear(pTread->vEndPos);
        VectorClear(pTread->vEndVerts[0]);
        VectorClear(pTread->vEndVerts[1]);
        pTread->fEndTexCoord = 0;
        pTread->fEndAlpha    = 0;

        pTread->iState           = 1;
        pTread->iReferenceNumber = 0;
        pTread->iLastTime        = cg.time;
        VectorCopy(vNewPos, pTread->vMidPos);
        VectorCopy(vNewPos, pTread->vEndPos);

        if (fAlpha < 0) {
            pTread->fMidAlpha = 255.0;
        } else {
            pTread->fMidAlpha = fAlpha * 255.0;
        }
        pTread->fEndAlpha = pTread->fMidAlpha;

        return 0;
    }

    if (VectorCompare(pTread->vEndPos, vNewPos)) {
        if (fAlpha < 0) {
            return -1;
        }

        fTmp              = pTread->fEndAlpha;
        pTread->fEndAlpha = fAlpha * 255;

        //if (fabs(fTmp - pTread->fEndAlpha > 0.05)) {
        // Fixed in OPM
        //  Looks like this was accidental
        if (fabs(fTmp - pTread->fEndAlpha) > 0.05) {
            return -1;
        }

        return 0;
    }

    VectorSubtract(vNewPos, pTread->vMidPos, vDelta);
    fDist = VectorNormalize2(vDelta, vDeltaNorm);

    if (pTread->iState == 1) {
        fSplitLength    = 0.0;
        bDoSegmentation = qfalse;
    } else {
        VectorAdd(vDeltaNorm, pTread->vStartDir, vMidDir);
        VectorScale(vMidDir, 0.5, vMidDir);
        VectorNormalizeFast(vMidDir);

        fTmp         = DotProduct(vMidDir, vDeltaNorm);
        fSplitLength = pTread->fWidth / fTmp;

        if (fTmp < -0.5) {
            fNewLength =
                fTmp
                * (fTmp
                       * (fTmp
                              * (fTmp * (fTmp * (fTmp * -337.31875783205 + -1237.54375255107) + -1802.11467325687)
                                 + -1303.19904613494)
                          + -471.347871690988)
                   + -70.0883838161826);
        } else if (fTmp > 0.5) {
            fNewLength =
                fTmp
                    * (fTmp
                           * (fTmp
                                  * (fTmp * (fTmp * (fTmp * -1507.55394345521 + 6580.58002318442) + -11860.0735285953)
                                     + 11290.7510782536)
                              + -5986.89654545347)
                       + 1675.66417006387)
                + -192.426950291139;
        } else {
            fNewLength = fTmp * (fTmp * -0.531387674508458 + -2.11e-14) + 1.00086138065435;
        }

        fNewLength *= fSplitLength;
        if (fNewLength + fMinSegment > fDist) {
            bDoSegmentation = qfalse;
        } else if (fSplitLength < -1) {
            fSplitLength    = -fSplitLength;
            bDoSegmentation = qtrue;
        } else if (fDist > fMaxSegment) {
            bDoSegmentation = qtrue;
        } else {
            CrossProduct(vec_upwards, pTread->vStartDir, vRight);
            VectorNormalizeFast(vRight);

            if (fabs(DotProduct(vRight, vDelta)) > fMaxOffset) {
                bDoSegmentation = qtrue;
            } else {
                bDoSegmentation = qfalse;
            }
        }
    }

    if (pTread->iState == 2 && bDoSegmentation) {
        VectorCopy(pTread->vStartVerts[0], pTread->vMidVerts[0]);
        VectorCopy(pTread->vStartVerts[1], pTread->vMidVerts[1]);
        pTread->fMidTexCoord = pTread->fEndTexCoord;
        pTread->fMidAlpha    = pTread->fEndAlpha;
        VectorCopy(vNewPos, pTread->vEndPos);

        if (fAlpha >= 0) {
            pTread->fEndAlpha = fAlpha * 255.0;
        }

        pTread->iState = 3;

        return 0;
    } else if (pTread->iState == 1 || pTread->iState == 2) {
        VectorCopy(vNewPos, pTread->vEndPos);

        if (fAlpha >= 0.0) {
            pTread->fEndAlpha = fAlpha * 255.0;
        }

        CrossProduct(vec_upwards, vDeltaNorm, vDir);
        VectorMA(pTread->vMidPos, pTread->fWidth, vDir, pTread->vMidVerts[0]);
        VectorMA(pTread->vMidPos, -pTread->fWidth, vDir, pTread->vMidVerts[1]);
        VectorMA(pTread->vEndPos, pTread->fWidth, vDir, pTread->vEndVerts[0]);
        VectorMA(pTread->vEndPos, -pTread->fWidth, vDir, pTread->vEndVerts[1]);

        pTread->fEndTexCoord = fDist * fTexScale;

        if (pTread->iState == 1 && fDist > 8.0) {
            VectorCopy(vDelta, pTread->vStartDir);
            pTread->iState = 2;
        }

        return 0;
    } else if (bDoSegmentation) {
        if (!pTread->iReferenceNumber) {
            pTread->iReferenceNumber = 1;
            return 1;
        }

        pTread->iReferenceNumber = 0;
        VectorCopy(pTread->vStartVerts[0], pTread->vMidVerts[0]);
        VectorCopy(pTread->vStartVerts[1], pTread->vMidVerts[1]);
        VectorSubtract(pTread->vEndPos, pTread->vMidPos, pTread->vStartDir);
        VectorNormalizeFast(pTread->vStartDir);

        VectorCopy(pTread->vEndPos, pTread->vMidPos);
        pTread->fMidTexCoord = pTread->fEndTexCoord;
        pTread->fMidAlpha    = pTread->fEndAlpha;

        if (pTread->fStartTexCoord >= 1.0) {
            pTread->fStartTexCoord = pTread->fStartTexCoord - floor(pTread->fStartTexCoord);
            pTread->fMidTexCoord   = pTread->fMidTexCoord - floor(pTread->fStartTexCoord);
        }

        VectorCopy(vNewPos, pTread->vEndPos);
        pTread->fEndTexCoord = fDist * fTexScale + pTread->fMidTexCoord;
        if (fAlpha >= 0) {
            pTread->fEndAlpha = fAlpha * 255.0;
        }
    }

    CrossProduct(vec_upwards, vMidDir, vRight);
    VectorNormalizeFast(vRight);
    VectorMA(pTread->vMidPos, fSplitLength, vRight, pTread->vMidVerts[0]);
    VectorMA(pTread->vMidPos, -fSplitLength, vRight, pTread->vMidVerts[1]);
    CrossProduct(vec_upwards, vDeltaNorm, vRight);
    VectorNormalizeFast(vRight);
    VectorMA(pTread->vEndPos, pTread->fWidth, vRight, pTread->vEndVerts[0]);
    VectorMA(pTread->vEndPos, -pTread->fWidth, vRight, pTread->vEndVerts[1]);

    return 0;
}
