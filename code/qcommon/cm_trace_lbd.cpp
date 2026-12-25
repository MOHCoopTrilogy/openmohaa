/*
===========================================================================
Copyright (C) 2015 the OpenMoHAA team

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

#include "cm_local.h"
#include "../server/server.h"
#include "../client/client.h"
#include "tiki.h"

#define LOCATION_FAIL    -2
#define MAX_HITLOCATIONS 19

const char *szLocArray[] = {
    "Bip01 Head",
    "Bip01 Head",
    "Bip01 Neck",
    "Bip01 Spine2",
    "Bip01 Spine1",
    "Bip01 Spine",
    "Bip01 Pelvis",
    "Bip01 R UpperArm",
    "Bip01 L UpperArm",
    "Bip01 R Thigh",
    "Bip01 L Thigh",
    "Bip01 R Forearm",
    "Bip01 L Forearm",
    "Bip01 R Calf",
    "Bip01 L Calf",
    "Bip01 R Hand",
    "Bip01 L Hand",
    "Bip01 R Foot",
    "Bip01 L Foot"
};

float fLocRadius[] = {
    5.0, 5.5, 4.0, 9.0, 8.0, 9.0, 9.0, 7.0, 7.0, 8.0, 8.0, 5.5, 5.5, 7.5, 7.5, 6.0, 6.0, 6.0, 6.0,
};

vec3_t vLocOffset[] = {
    {2.5,  3.5,  0.0},
    {8.5,  1.0,  0.0},
    {3.5,  -1.0, 0.0},
    {5.0,  1.0,  3.0},
    {2.0,  1.0,  3.0},
    {1.0,  1.0,  3.0},
    {-3.0, 1.0,  4.0},
    {4.0,  0.0,  0.0},
    {4.0,  0.0,  0.0},
    {12.0, 0.0,  0.0},
    {12.0, 0.0,  0.0},
    {5.0,  1.0,  0.0},
    {5.0,  1.0,  0.0},
    {8.0,  0.0,  0.0},
    {8.0,  0.0,  0.0},
    {5.0,  1.0,  0.0},
    {5.0,  1.0,  0.0},
    {3.0,  2.0,  0.0},
    {3.0,  2.0,  0.0},
};

float fLocRadius_Secondary[] = {
    0.0, 5.5, 4.0, 9.0, 8.0, 9.0, 9.0, 6.0, 6.0, 8.0, 8.0, 5.0, 5.0, 6.5, 6.5, 0.0, 0.0, 5.0, 5.0,
};

vec3_t vLocOffset_Secondary[] = {
    {0.0,  0.0,  0.0 },
    {7.0,  -2.5, 0.0 },
    {2.0,  2.0,  0.0 },
    {5.0,  1.0,  -3.0},
    {2.0,  1.0,  -3.0},
    {1.0,  1.0,  -3.0},
    {-3.0, 1.0,  -4.0},
    {11.5, 0.0,  0.0 },
    {11.5, 0.0,  0.0 },
    {22.0, 0.0,  0.0 },
    {22.0, 0.0,  0.0 },
    {11.5, 0.0,  0.0 },
    {11.5, 0.0,  0.0 },
    {19.0, 0.0,  0.0 },
    {19.0, 0.0,  0.0 },
    {0.0,  0.0,  0.0 },
    {0.0,  0.0,  0.0 },
    {4.0,  9.0,  0.0 },
    {4.0,  9.0,  0.0 },
};

/*
==================
LineSegmentToSphereIntersect
==================
*/
static qboolean
LineSegmentToSphereIntersect(trace_t *pTrace, float fRadius, const vec3_t vCntr, const vec3_t vStart, const vec3_t vEnd)
{
    vec3_t vDiff, vDir;
    float  fDist;
    float  fLSqrd;
    float  fRSqrd;
    float  fDSqrd;
    float  fLength;
    float  fOfs;
    float  fAngSin;
    vec3_t vProject, vOfs;

    fRSqrd = fRadius * fRadius;

    VectorSubtract(vEnd, vStart, vDir);
    fLength = VectorNormalize(vDir);

    VectorSubtract(vCntr, vStart, vDiff);
    fDSqrd = DotProduct(vDiff, vDir);
    fDist  = VectorLengthSquared(vDiff);

    // HZM coop [bug-14128] a trace without length, from inside the sphere, got the fraction -r / 0 = minus infinity. That
    // is less than any other hit, so it was taken, and its end point (start + -inf * 0) was not a number. BulletAttack
    // makes such a trace when a round strikes the same man twice at one point (through a prop whose box he stands behind):
    // the damage became NaN and the man unkillable. A point inside the sphere is a hit at the start.
    if (!(fLength > 0.0001f)) {
        if (!(fDist <= fRSqrd)) {
            return qfalse;
        }
        pTrace->fraction = 0;
        return qtrue;
    }

    if (fDSqrd < 0 && fDist > fRSqrd) {
        return qfalse;
    }

    fLSqrd = fDist - fDSqrd * fDSqrd;
    // written this way round, a bone position that is not a number is no hit; a radius of 0 = no second sphere [bug-14128]
    if (!(fLSqrd <= fRSqrd) || !(fRadius > 0) || fDSqrd > fLength && fDSqrd - fLength > fRadius) {
        return qfalse;
    }

    vOfs[0] = vStart[0] + vDir[0] * fDSqrd;
    vOfs[1] = vStart[1] + vDir[1] * fDSqrd;
    vOfs[2] = vStart[2] + vDir[2] * fDSqrd;
    VectorSubtract(vCntr, vOfs, vProject);

    fOfs = VectorLength(vProject) / fRadius;

    if (fOfs >= -0.5) {
        if (fOfs <= 0.5) {
            fAngSin = fOfs * (-0.531387674508458 * fOfs - 2.11e-14) + 1.00086138065435;
        } else {
            fAngSin = fOfs
                        * (((((-1507.55394345521 * fOfs + 6580.58002318442) * fOfs - 11860.0735285953) * fOfs
                             + 11290.7510782536)
                                * fOfs
                            - 5986.89654545347)
                               * fOfs
                           + 1675.66417006387)
                    - 192.426950291139;
        }
    } else {
        fAngSin = fOfs
                * (((((-337.31875783205 * fOfs - 1237.54375255107) * fOfs - 1802.11467325687) * fOfs - 1303.19904613494)
                        * fOfs
                    - 471.347871690988)
                       * fOfs
                   - 70.0883838161826);
    }

    pTrace->fraction = (fDSqrd - fRadius * fAngSin) / fLength;
    return qtrue;
}

/*
==================
CM_GetHitLocationInfo
==================
*/
const char *CM_GetHitLocationInfo(int i_iLocation, float *o_fRadius, vec3_t o_vOffset)
{
    if (i_iLocation < MAX_HITLOCATIONS) {
        *o_fRadius = fLocRadius[i_iLocation];
        VectorCopy(vLocOffset[i_iLocation], o_vOffset);
        return szLocArray[i_iLocation];
    } else {
        *o_fRadius = 8.0f;
        VectorClear(o_vOffset);
        return NULL;
    }
}

/*
==================
CM_GetHitLocationInfoSecondary
==================
*/
const char *CM_GetHitLocationInfoSecondary(int i_iLocation, float *o_fRadius, vec3_t o_vOffset)
{
    if (i_iLocation < MAX_HITLOCATIONS) {
        *o_fRadius = fLocRadius_Secondary[i_iLocation];
        VectorCopy(vLocOffset_Secondary[i_iLocation], o_vOffset);
        return szLocArray[i_iLocation];
    } else {
        *o_fRadius = 8.0f;
        VectorClear(o_vOffset);
        return NULL;
    }
}

/*
==================
CM_TraceDeepSimple
==================
*/
static qboolean CM_TraceDeepSimple(
    trace_t     *results,
    const vec3_t vStart,
    const vec3_t vEnd,
    int          iBrushMask,
    int          iEntContents,
    const vec3_t vEntMins,
    const vec3_t vEntMaxs,
    const vec3_t vEntAngles,
    vec3_t       vTransStart,
    vec3_t       vTransEnd
)
{
    vec3_t       vCntr;
    vec3_t       vTemp;
    vec3_t       vNewMins, vNewMaxs;
    vec3_t       vForward, vLeft, vUp;
    clipHandle_t clipHandle;

    vNewMins[0] = vEntMins[0] - 40.0;
    vNewMins[1] = vEntMins[1] - 40.0;
    vNewMins[2] = vEntMins[2] - 40.0;
    vNewMaxs[0] = vEntMaxs[0] + 40.0;
    vNewMaxs[1] = vEntMaxs[1] + 40.0;
    vNewMaxs[2] = vEntMaxs[2] + 40.0;

    clipHandle = CM_TempBoxModel(vNewMins, vNewMaxs, iEntContents);
    AngleVectorsLeft(vEntAngles, vForward, vLeft, vUp);

    VectorCopy(vTransStart, vTemp);
    vTransStart[0] = DotProduct(vTemp, vForward);
    vTransStart[1] = DotProduct(vTemp, vLeft);
    vTransStart[2] = DotProduct(vTemp, vUp);

    VectorCopy(vTransEnd, vTemp);
    vTransEnd[0] = DotProduct(vTemp, vForward);
    vTransEnd[1] = DotProduct(vTemp, vLeft);
    vTransEnd[2] = DotProduct(vTemp, vUp);

    // don't use mins and maxs
    VectorClear(vCntr);
    CM_BoxTrace(results, vTransStart, vTransEnd, vCntr, vCntr, clipHandle, iBrushMask, qfalse);

    if (results->fraction == 1.0 && !results->startsolid && !results->allsolid) {
        VectorCopy(vEnd, results->endpos);
        return qfalse;
    }

    return qtrue;
}

/*
==================
CM_TraceDeepSimple2
==================
*/
// HZM coop [flfull] the hit-shape scale of the location being traced (1 = MOHAA's; SV_TraceDeep sets it)
static float s_hzmFlHitCur = 1.0f;

static qboolean CM_TraceDeepSimple2(
    trace_t             *results,
    const orientation_t *orPosition,
    vec3_t               vOffset,
    float                fRad,
    const char          *pszTagName,
    int                  iLocation,
    const vec3_t         vTransStart,
    const vec3_t         vTransEnd
)
{
    vec3_t vCntr;

    VectorCopy(orPosition->origin, vCntr);

    if (vOffset[0] != 0.0) {
        VectorMA(vCntr, vOffset[0], orPosition->axis[0], vCntr);
    }
    if (vOffset[1] != 0.0) {
        VectorMA(vCntr, vOffset[1], orPosition->axis[1], vCntr);
    }
    if (vOffset[2] != 0.0) {
        VectorMA(vCntr, vOffset[2], orPosition->axis[2], vCntr);
    }

    if (LineSegmentToSphereIntersect(results, fRad, vCntr, vTransStart, vTransEnd)) {
        return qtrue;
    }

    // get the secondary location if any
    if (!CM_GetHitLocationInfoSecondary(iLocation, &fRad, vOffset)) {
        return qfalse;
    }
    fRad *= s_hzmFlHitCur;

    VectorCopy(orPosition->origin, vCntr);

    if (vOffset[0] != 0.0) {
        VectorMA(vCntr, vOffset[0], orPosition->axis[0], vCntr);
    }
    if (vOffset[1] != 0.0) {
        VectorMA(vCntr, vOffset[1], orPosition->axis[1], vCntr);
    }
    if (vOffset[2] != 0.0) {
        VectorMA(vCntr, vOffset[2], orPosition->axis[2], vCntr);
    }

    if (LineSegmentToSphereIntersect(results, fRad, vCntr, vTransStart, vTransEnd)) {
        return qtrue;
    }

    return qfalse;
}

/*
==================
CM_TraceDeepFail
==================
*/
static void CM_TraceDeepFail(trace_t *results, const vec3_t vEnd)
{
    results->fraction   = 1.0;
    results->allsolid   = qfalse;
    results->startsolid = qfalse;
    VectorCopy(vEnd, results->endpos);
    results->entityNum = ENTITYNUM_NONE;
    results->location  = LOCATION_FAIL;
    results->ent       = NULL;
}

/*
==================
CM_TraceDeepSuccess
==================
*/
static void CM_TraceDeepSuccess(
    trace_t *results, const vec3_t vStart, const vec3_t vEnd, int iEntNum, int iEntContents, int iLocation
)
{
    results->endpos[0]  = vStart[0] + results->fraction * (vEnd[0] - vStart[0]);
    results->endpos[1]  = vStart[1] + results->fraction * (vEnd[1] - vStart[1]);
    results->endpos[2]  = vStart[2] + results->fraction * (vEnd[2] - vStart[2]);
    results->allsolid   = qfalse;
    results->startsolid = qfalse;
    results->contents   = iEntContents;
    results->entityNum  = iEntNum;
    results->location   = iLocation;
    results->ent        = NULL;
}

/*
==================
SV_TraceDeep_DebugDraw
==================
*/
void SV_TraceDeep_DebugDraw(gentity_t *touch, orientation_t& orTag, int iLocation, qboolean bHit)
{
    int           i;
    float         fRad;
    vec3_t        vOffset;
    vec3_t        vCntr;
    orientation_t orEnt;
    orientation_t orPosition;
    const char   *pszLocationName;

    if (!sv_deeptracedebug->integer) {
        return;
    }

    VectorCopy(touch->s.origin, orEnt.origin);
    AngleVectors(touch->s.angles, orEnt.axis[0], orEnt.axis[1], orEnt.axis[2]);
    VectorInverse(orEnt.axis[1]);

    pszLocationName = CM_GetHitLocationInfo(iLocation, &fRad, vOffset);

    if (bHit) {
        Com_Printf("Hit %i '%s'\n", iLocation, pszLocationName);
    }

    // get the orientation
    VectorCopy(orEnt.origin, orPosition.origin);

    for (i = 0; i < 3; i++) {
        VectorMA(orPosition.origin, orEnt.origin[i], orEnt.axis[i], orPosition.origin);
    }
    MatrixMultiply(orTag.axis, orEnt.axis, orPosition.axis);

    VectorCopy(orPosition.origin, vCntr);

    if (vOffset[0] != 0.0) {
        VectorMA(vCntr, vOffset[0], orPosition.axis[0], vCntr);
    }
    if (vOffset[1] != 0.0) {
        VectorMA(vCntr, vOffset[1], orPosition.axis[1], vCntr);
    }
    if (vOffset[2] != 0.0) {
        VectorMA(vCntr, vOffset[2], orPosition.axis[2], vCntr);
    }

    if (bHit) {
        ge->DebugCircle(vCntr, fRad, 1.0, 0.5, 0.0, 1.0, qfalse);
    } else {
        ge->DebugCircle(vCntr, fRad, 0.0, 0.5, 1.0, 1.0, qfalse);
    }

    // get the secondary location if any
    if (!CM_GetHitLocationInfoSecondary(iLocation, &fRad, vOffset)) {
        return;
    }

    VectorCopy(orPosition.origin, vCntr);

    if (vOffset[0] != 0.0) {
        VectorMA(vCntr, vOffset[0], orPosition.axis[0], vCntr);
    }
    if (vOffset[1] != 0.0) {
        VectorMA(vCntr, vOffset[1], orPosition.axis[1], vCntr);
    }
    if (vOffset[2] != 0.0) {
        VectorMA(vCntr, vOffset[2], orPosition.axis[2], vCntr);
    }

    if (bHit) {
        ge->DebugCircle(vCntr, fRad, 1.0, 0.0, 0.5, 1.0, qfalse);
    } else {
        ge->DebugCircle(vCntr, fRad, 0.5, 0.0, 1.0, 1.0, qfalse);
    }
}

/*
==================
SV_TraceDeep
==================
*/
// HZM coop [flfull 2026-12-06] Frontline disc soldiers' hit shapes (FL FIDELITY AN212, user 2026-12-06): the disc's
// soldier*.cls boxes mapped onto MOHAA's 19 hit locations as one radius scale per location (the converter's
// volume match, written by the map script into sv_hzmFlHitK as 19 floats for the skill). Only a body whose tiki is
// a converted disc model (models/human/fl_) takes it; sv_hzmFlHitK "" = MOHAA's spheres for everyone.
// [flfull r8] some disc characters name a second collision triple (soldier_medium / soldier_easyLarge /
// soldier_mediumLarge - the bigger men): the map script puts that set's 19 floats in sv_hzmFlHitK2 and the
// tiki-name keys of those men ("chr_9719a637 ...", space separated) in sv_hzmFlHitKL.
#define HZM_FLHIT_MAXKEYS 32
typedef struct {
    cvar_t  *cv;
    float    k[MAX_HITLOCATIONS];
    int      mod;
    qboolean on;
} hzmFlHitSet_t;

static hzmFlHitSet_t s_hzmFlHitSet[2] = {
    {NULL, {0}, -1, qfalse},
    {NULL, {0}, -1, qfalse}
};
static cvar_t *sv_hzmFlHitKL;
static int     s_hzmFlHitKLMod = -1;
static char    s_hzmFlHitKeys[HZM_FLHIT_MAXKEYS][32];
static int     s_hzmFlHitNumKeys;

static void SV_HzmFlHitParse(hzmFlHitSet_t *set, const char *name)
{
    const char *p;
    char       *e;
    int         i;

    if (!set->cv) {
        set->cv = Cvar_Get(name, "", 0);
    }
    if (set->cv->modificationCount == set->mod) {
        return;
    }
    set->mod = set->cv->modificationCount;
    set->on  = qfalse;
    p        = set->cv->string;
    for (i = 0; i < MAX_HITLOCATIONS; i++) {
        float k = (float)strtod(p, &e);
        if (e == p) {
            break;
        }
        if (k < 0.25f) {
            k = 0.25f;
        } else if (k > 3.0f) {
            k = 3.0f;
        }
        set->k[i] = k;
        p         = e;
    }
    if (i == MAX_HITLOCATIONS) {
        set->on = qtrue;
    }
    if (developer && developer->integer) {
        Com_Printf("^~^~^ HZMFLHITK %s %s (%d values) head %.3f\n", name, set->on ? "on" : "off", i, set->k[0]);
    }
}

// the scale set for this body, or NULL for MOHAA's spheres
static const float *SV_HzmFlHitScale(const dtiki_t *tiki)
{
    int i;

    SV_HzmFlHitParse(&s_hzmFlHitSet[0], "sv_hzmFlHitK");
    SV_HzmFlHitParse(&s_hzmFlHitSet[1], "sv_hzmFlHitK2");
    if (!sv_hzmFlHitKL) {
        sv_hzmFlHitKL = Cvar_Get("sv_hzmFlHitKL", "", 0);
    }
    if (sv_hzmFlHitKL->modificationCount != s_hzmFlHitKLMod) {
        const char *p = sv_hzmFlHitKL->string;

        s_hzmFlHitKLMod   = sv_hzmFlHitKL->modificationCount;
        s_hzmFlHitNumKeys = 0;
        while (*p && s_hzmFlHitNumKeys < HZM_FLHIT_MAXKEYS) {
            int n = 0;
            while (*p == ' ') {
                p++;
            }
            while (*p && *p != ' ' && n < 31) {
                s_hzmFlHitKeys[s_hzmFlHitNumKeys][n++] = *p++;
            }
            while (*p && *p != ' ') {
                p++;
            }
            if (n) {
                s_hzmFlHitKeys[s_hzmFlHitNumKeys++][n] = 0;
            }
        }
        if (developer && developer->integer) {
            Com_Printf("^~^~^ HZMFLHITK keys %d\n", s_hzmFlHitNumKeys);
        }
    }
    if (!tiki || !tiki->name) {
        return NULL;
    }
    // a body's tiki is often a generated one that names its attachments first
    // ("weapon|mauser kar 98k|models/human/fl_1_3_chr_86907091.tik"): the disc model's path anywhere in it
    if (!strstr(tiki->name, "models/human/fl_")) {
        return NULL;
    }
    if (s_hzmFlHitSet[1].on) {
        for (i = 0; i < s_hzmFlHitNumKeys; i++) {
            if (strstr(tiki->name, s_hzmFlHitKeys[i])) {
                return s_hzmFlHitSet[1].k;
            }
        }
    }
    return s_hzmFlHitSet[0].on ? s_hzmFlHitSet[0].k : NULL;
}

void SV_TraceDeep(trace_t *results, const vec3_t vStart, const vec3_t vEnd, int iBrushMask, gentity_t *touch)
{
    int           iLocation, iBoneNum;
    float         fRad;
    vec3_t        vOffset;
    orientation_t orPosition;
    const char   *pszTagName;
    dtiki_t      *tiki;
    vec3_t        vTransStart, vTransEnd;

    // subtract the origin
    const float *pFlHit;

    VectorSubtract(vStart, touch->s.origin, vTransStart);
    VectorSubtract(vEnd, touch->s.origin, vTransEnd);

    // check if something was not hit first
    if (!CM_TraceDeepSimple(
            results,
            vStart,
            vEnd,
            iBrushMask,
            touch->r.contents,
            touch->r.mins,
            touch->r.maxs,
            touch->s.angles,
            vTransStart,
            vTransEnd
        )) {
        return;
    }

    tiki = touch->tiki;
    pFlHit = SV_HzmFlHitScale(tiki);

    // trace through each locations
    for (iLocation = 0; iLocation < MAX_HITLOCATIONS; iLocation++) {
        pszTagName = CM_GetHitLocationInfo(iLocation, &fRad, vOffset);
        iBoneNum   = tiki->GetBoneNumFromName(pszTagName);
        s_hzmFlHitCur = pFlHit ? pFlHit[iLocation] : 1.0f;
        fRad *= s_hzmFlHitCur;

        if (iBoneNum == -1) {
            continue;
        }

        // retrieve the orientation from the game dll
        orPosition = ge->TIKI_Orientation(touch, iBoneNum);

        // check if the tag was hit
        if (CM_TraceDeepSimple2(results, &orPosition, vOffset, fRad, pszTagName, iLocation, vTransStart, vTransEnd)) {
            SV_TraceDeep_DebugDraw(touch, orPosition, iLocation, qtrue);

            // set the location
            CM_TraceDeepSuccess(results, vStart, vEnd, touch->s.number, touch->r.contents, iLocation);
            return;
        }

        SV_TraceDeep_DebugDraw(touch, orPosition, iLocation, qfalse);
    }

    // fail
    CM_TraceDeepFail(results, vEnd);
}

/*
==================
CL_CheckWeights
==================
*/
qboolean CL_CheckWeights(refEntity_t *ent)
{
    int i;

    if (!ent->tiki) {
        return qtrue;
    }

    for (i = 0; i < MAX_FRAMEINFOS; i++) {
        if (ent->frameInfo[i].weight > 0.0f) {
            return qtrue;
        }
    }

    return qfalse;
}

#ifdef CLIENT

/*
==================
CL_TraceDeep
==================
*/
qboolean CL_TraceDeep(
    trace_t     *results,
    const vec3_t vStart,
    const vec3_t vEnd,
    int          iBrushMask,
    int          iEntNum,
    int          iEntContents,
    const vec3_t vEntMins,
    const vec3_t vEntMaxs,
    const vec3_t vEntOrigin,
    const vec3_t vEntAngles,
    refEntity_t *model
)
{
    int           iLocation, iBoneNum;
    float         fRad;
    vec3_t        vOffset;
    orientation_t orPosition;
    const char   *pszTagName;
    dtiki_t      *tiki;
    vec3_t        vTransStart, vTransEnd;

    // subtract the origin
    s_hzmFlHitCur = 1.0f; // HZM coop [flfull] the client trace keeps MOHAA's spheres
    VectorSubtract(vStart, vEntOrigin, vTransStart);
    VectorSubtract(vEnd, vEntOrigin, vTransEnd);

    // check if something was not hit first
    if (!CM_TraceDeepSimple(
            results, vStart, vEnd, iBrushMask, iEntContents, vEntMins, vEntMaxs, vEntAngles, vTransStart, vTransEnd
        )) {
        return qfalse;
    }

    tiki = model->tiki;

    // trace through each locations
    for (iLocation = 0; iLocation < MAX_HITLOCATIONS; iLocation++) {
        pszTagName = CM_GetHitLocationInfo(iLocation, &fRad, vOffset);
        iBoneNum   = tiki->GetBoneNumFromName(pszTagName);

        if (iBoneNum == -1) {
            continue;
        }

        // retrieve the orientation from the game dll
        orPosition = re.TIKI_Orientation(model, iBoneNum);

        // check if the tag was hit
        if (CM_TraceDeepSimple2(results, &orPosition, vOffset, fRad, pszTagName, iLocation, vTransStart, vTransEnd)) {
            // set the location
            CM_TraceDeepSuccess(results, vStart, vEnd, iEntNum, iEntContents, iLocation);
            return qtrue;
        }
    }

    // fail
    CM_TraceDeepFail(results, vEnd);
    return qfalse;
}

#endif
