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

// tr_sphere_shade.cpp -- sphere shade

#include "tr_local.h"

// HZM coop [2026-12-15] HUE-PRESERVING CLAMP for entity vertex lighting (r_hzmHueClamp, default 0; or a map's coop_lightFix 1).
// Every light term is summed in 0..255 byte space and then clamped PER CHANNEL. A man close to a fire dlight
// (orange 1 0.5 0.18 at 7500 * radius / dist) sums to several times 255 in R and G and often B too, so the
// clamp turns orange into flat white: the white-hot / cream paratroopers in the t1l1 cabin at the hit and by the
// windmill wreck (cab13-cab24, wm2). Scaling all three channels by 255 / max keeps the light's own colour at the
// same peak brightness. 0 = the stock per-channel clamp.
static cvar_t *r_hzmHueClamp;
// HZM coop [2026-12-15] near-light floor (r_hzmLightNear, default 0 = stock; a map's coop_lightFix 1 = 64): a point light closer than this to
// a vertex (or to the model's lighting centre) acts as if it were this far. Stock is 1/d there, so a muzzle flash
// or a blast dlight a few units from a soldier lit him at many times 255: the white-hot man (t1l1 cabin, windmill).
static cvar_t *r_hzmLightNear;
// coop_lightFix: a coop_ cvar the server may stuff (SEC2 admits coop_*); cgame clears it on every level load, so it is
// map-scoped. It turns both fixes on until the user decides whether they become the default everywhere.
static cvar_t *coop_lightFix;
static qboolean HZM_MapLightFix( void )
{
    if ( !coop_lightFix ) {
        coop_lightFix = ri.Cvar_Get( "coop_lightFix", "0", 0 );
    }
    return coop_lightFix->integer ? qtrue : qfalse;
}
static float HZM_NearFloor( void )
{
    if ( !r_hzmLightNear ) {
        r_hzmLightNear = ri.Cvar_Get( "r_hzmLightNear", "0", CVAR_ARCHIVE );
    }
    if ( r_hzmLightNear->value > 0.0f ) {
        return r_hzmLightNear->value;
    }
    return HZM_MapLightFix() ? 64.0f : 0.0f;
}
// fDot / fDistSquared for a point light, with the floor: |v|^2 below f^2 becomes |v| * f
static float HZM_NearDist2( float fDistSquared )
{
    float f = HZM_NearFloor();
    if ( f > 0.0f && fDistSquared < f * f ) {
        return sqrt( fDistSquared ) * f + 0.001f;
    }
    return fDistSquared;
}

static void HZM_LightClamp( unsigned char *out, const float *in, const unsigned char *amb )
{
    float c[3], m;
    int   k;
    for ( k = 0; k < 3; k++ ) {
        c[k] = in[k] + ( amb ? (float)amb[k] : 0.0f );
        if ( c[k] < 0.0f ) c[k] = 0.0f;
    }
    if ( !r_hzmHueClamp ) r_hzmHueClamp = ri.Cvar_Get( "r_hzmHueClamp", "0", CVAR_ARCHIVE );
    m = c[0] > c[1] ? c[0] : c[1];
    if ( c[2] > m ) m = c[2];
    if ( ( r_hzmHueClamp->integer || HZM_MapLightFix() ) && m > 255.0f ) {
        float f = 255.0f / m;
        c[0] *= f; c[1] *= f; c[2] *= f;
    }
    for ( k = 0; k < 3; k++ ) {
        out[k] = (unsigned char)( c[k] > 255.0f ? 255 : (int)c[k] );
    }
}

typedef struct gatheredLight_s {
    spherel_t       *pLight;
    float            fIntensity;
    gatheredLight_s *pPrev;
    gatheredLight_s *pNext;
} gatheredLight_t;

// FIXME: unimplemlented (GL2)

vec3_t          spheredef[6];
suninfo_t       s_sun;
static vec3_t   ambientlight;
static qboolean bEntityOverbright;
static int      iEntityLightingMax;
static int      light_reference_count = 0;

const float one_half_root  = 0.70710678118654752440084436210485f;
const float one_third_root = 0.57735026918962576450914878050196f;

static vec3_t offsets[26] = {
    {1.0,             0.0,             0.0            },
    {-1.0,            0.0,             0.0            },
    {0.0,             1.0,             0.0            },
    {0.0,             -1.0,            0.0            },
    {0.0,             0.0,             1.0            },
    {0.0,             0.0,             -1.0           },
    {one_half_root,   one_half_root,   0.0            },
    {one_half_root,   -one_half_root,  0.0            },
    {-one_half_root,  one_half_root,   0.0            },
    {-one_half_root,  -one_half_root,  0.0            },
    {one_half_root,   0.0,             one_half_root  },
    {one_half_root,   0.0,             -one_half_root },
    {-one_half_root,  0.0,             one_half_root  },
    {-one_half_root,  0.0,             -one_half_root },
    {0.0,             one_half_root,   one_half_root  },
    {0.0,             one_half_root,   -one_half_root },
    {0.0,             -one_half_root,  one_half_root  },
    {0.0,             -one_half_root,  -one_half_root },
    {one_third_root,  one_third_root,  one_third_root },
    {one_third_root,  one_third_root,  -one_third_root},
    {one_third_root,  -one_third_root, one_third_root },
    {one_third_root,  -one_third_root, -one_third_root},
    {-one_third_root, one_third_root,  one_third_root },
    {-one_third_root, one_third_root,  -one_third_root},
    {-one_third_root, -one_third_root, one_third_root },
    {-one_third_root, -one_third_root, -one_third_root}
};

int compare_light_intensities(const void *p1, const void *p2)
{
    return *(int *)&((const reallightinfo_t *)p2)->fIntensity - *(int *)&((const reallightinfo_t *)p1)->fIntensity;
}

static void RB_OptimizeLights()
{
    static int iCubeBuildInfo[24][9] = {
        {0, 1, 2, 1,  1,  0, 6,  10, 18},
        {0, 1, 2, 1,  -1, 0, 6,  11, 19},
        {0, 1, 2, -1, 1,  0, 7,  10, 20},
        {0, 1, 2, -1, -1, 0, 7,  11, 21},
        {0, 1, 2, -1, -1, 1, 8,  12, 22},
        {0, 1, 2, -1, 1,  1, 8,  13, 23},
        {0, 1, 2, 1,  -1, 1, 9,  12, 24},
        {0, 1, 2, 1,  1,  1, 9,  13, 25},
        {1, 0, 2, 1,  1,  2, 6,  14, 18},
        {1, 0, 2, 1,  -1, 2, 6,  15, 19},
        {1, 0, 2, -1, -1, 3, 7,  16, 20},
        {1, 0, 2, -1, 1,  3, 7,  17, 21},
        {1, 0, 2, -1, 1,  2, 8,  14, 22},
        {1, 0, 2, -1, -1, 2, 8,  15, 23},
        {1, 0, 2, 1,  -1, 3, 9,  16, 24},
        {1, 0, 2, 1,  1,  3, 9,  17, 25},
        {2, 1, 0, 1,  1,  4, 14, 10, 18},
        {2, 1, 0, -1, -1, 5, 15, 11, 19},
        {2, 1, 0, -1, 1,  4, 16, 10, 20},
        {2, 1, 0, 1,  -1, 5, 17, 11, 21},
        {2, 1, 0, 1,  -1, 4, 14, 12, 22},
        {2, 1, 0, -1, 1,  5, 15, 13, 23},
        {2, 1, 0, -1, -1, 4, 16, 12, 24},
        {2, 1, 0, 1,  1,  5, 17, 13, 25}
    };
    int    i, j;
    int    nCubeMapLights;
    float  fMaxIntensity;
    vec3_t cubecolor[26];
    vec3_t colorout;
    float(*cube)[3][4];
    reallightinfo_t *pLight;

    nCubeMapLights = 0;

    // FIXME: re-enable when cubemap light is fixed
#if 0
    if (backEnd.currentSphere->numRealLights > 2) {
        qsort(
            backEnd.currentSphere->light,
            backEnd.currentSphere->numRealLights,
            sizeof(reallightinfo_t),
            compare_light_intensities
        );

        for (i = 0; i < backEnd.currentSphere->numRealLights && i < r_entlight_maxcalc->integer; i++) {
            pLight = &backEnd.currentSphere->light[i];

            if (pLight->fIntensity < r_entlight_cubelevel->value
                || pLight->fIntensity * r_entlight_cubefraction->value > pLight->fIntensity) {
                break;
            }
        }

        nCubeMapLights = backEnd.currentSphere->numRealLights - i;
        if (nCubeMapLights <= 1) {
            nCubeMapLights = 0;
        }
    }
#endif

    backEnd.currentSphere->bUsesCubeMap = nCubeMapLights > 0;
    if (backEnd.currentSphere->bUsesCubeMap) {
        for (i = 0; i < 26; i++) {
            float  fDot;
            vec3_t v;

            colorout[0] = backEnd.currentSphere->ambient.level[0];
            colorout[1] = backEnd.currentSphere->ambient.level[1];
            colorout[2] = backEnd.currentSphere->ambient.level[2];

            for (j = backEnd.currentSphere->numRealLights - nCubeMapLights; j < backEnd.currentSphere->numRealLights;
                 j++) {
                pLight = &backEnd.currentSphere->light[j];

                switch (pLight->eType) {
                case LIGHT_SPOT:
                    {
                        fDot = DotProduct(pLight->vDirection, offsets[i]);
                        if (fDot > 0) {
                            float fProjSquared;
                            float fDistSquared;

                            VectorSubtract(pLight->vOrigin, backEnd.currentSphere->origin, v);
                            fProjSquared  = Square(DotProduct(v, pLight->vDirection));
                            fDistSquared  = VectorLengthSquared(v);
                            fMaxIntensity = (pLight->fSpotConst - fDistSquared / fProjSquared) * pLight->fSpotScale;
                            if (fMaxIntensity > 0) {
                                fDot /= fDistSquared;
                                if (fMaxIntensity < 1) {
                                    fDot *= fMaxIntensity;
                                }

                                VectorMA(colorout, fDot, pLight->color, colorout);
                            }
                        }
                    }
                    break;
                case LIGHT_SPOT_FAST:
                    fDot = DotProduct(pLight->vDirection, offsets[i]);
                    if (fDot > 0) {
                        float fDistSquared;

                        VectorSubtract(pLight->vOrigin, backEnd.currentSphere->origin, v);
                        fDistSquared = VectorLengthSquared(v);

                        fDot /= fDistSquared;
                        VectorMA(colorout, fDot, pLight->color, colorout);
                    }
                    break;
                case LIGHT_DIRECTIONAL:
                    fDot = DotProduct(pLight->vDirection, offsets[i]);
                    if (fDot > 0) {
                        VectorMA(colorout, fDot, pLight->color, colorout);
                    }
                    break;
                case LIGHT_POINT:
                    VectorSubtract(pLight->vOrigin, backEnd.currentSphere->origin, v);
                    fDot = DotProduct(v, offsets[i]);
                    if (fDot > 0) {
                        fDot /= HZM_NearDist2(VectorLengthSquared(v));
                        VectorMA(colorout, fDot, pLight->color, colorout);
                    }
                    break;
                default:
                    assert(!"unhandled light type");
                    break;
                }
            }

            {   // HZM coop [2026-12-15] hue-preserving clamp, as HZM_LightClamp (r_hzmHueClamp)
                float mx = Q_max(colorout[0], Q_max(colorout[1], colorout[2]));
                if (!r_hzmHueClamp) r_hzmHueClamp = ri.Cvar_Get("r_hzmHueClamp", "0", CVAR_ARCHIVE);
                if ((r_hzmHueClamp->integer || HZM_MapLightFix()) && mx > 255) { VectorScale(colorout, 255.0f / mx, colorout); }
            }
            cubecolor[i][0] = Q_min(colorout[0], 255);
            cubecolor[i][1] = Q_min(colorout[1], 255);
            cubecolor[i][2] = Q_min(colorout[2], 255);
        }

        cube = backEnd.currentSphere->cubemap;

        for (i = 0; i < 24; i++) {
            for (j = 0; j < 3; j++) {
                vec4_t f;

                f[0] = cubecolor[iCubeBuildInfo[i][5]][j];
                f[1] = cubecolor[iCubeBuildInfo[i][6]][j];
                f[2] = cubecolor[iCubeBuildInfo[i][7]][j];
                f[3] = cubecolor[iCubeBuildInfo[i][8]][j];

                cube[i][j][0] = f[0];
                cube[i][j][1] = (f[1] - f[0]) * iCubeBuildInfo[i][3];
                cube[i][j][2] = (f[2] - f[0]) * iCubeBuildInfo[i][4];
                cube[i][j][3] = (f[0] - f[1] - f[2] + f[3]) * iCubeBuildInfo[i][3] * iCubeBuildInfo[i][4];
            }
        }

        backEnd.currentSphere->numRealLights -= nCubeMapLights;
    }

    for (i = 0; i < backEnd.currentSphere->numRealLights; i++) {
        float  fDistParallel;
        float  fDistPerp;
        float  fDistSquared;
        float  fRadiusSquared;
        float  fSlope;
        vec3_t v;

        pLight = &backEnd.currentSphere->light[i];

        switch (pLight->eType) {
        case LIGHT_SPOT:
            VectorSubtract(pLight->vOrigin, backEnd.currentSphere->origin, v);
            fDistSquared   = VectorLengthSquared(v);
            fSlope         = DotProduct(v, pLight->vDirection);
            fDistPerp      = sqrt(fDistSquared - Square(fSlope));
            fRadiusSquared = Square(backEnd.currentSphere->radius);
            fDistParallel  = fDistPerp + fSlope * (pLight->fSpotSlope * 0.9f);
            if (Square(fDistParallel) >= fRadiusSquared + Square(pLight->fSpotSlope * 0.9f) * fRadiusSquared) {
                pLight->eType = LIGHT_SPOT_FAST;
            }
            break;
        case LIGHT_POINT:
            if ((pLight->fDist - backEnd.currentSphere->radius) * r_entlight_errbound->value * pLight->fDist
                > backEnd.currentSphere->radius * pLight->fIntensity) {
                pLight->eType = LIGHT_DIRECTIONAL;

                VectorScale(pLight->color, 1.0f / pLight->fDist, pLight->color);
                VectorNormalize2(pLight->vOrigin, pLight->vDirection);
            }
            break;
        default:
            break;
        }
    }
}

/*
===============
RB_UnpackTessNormals

HZM gl2 re-port (bug-gl2-modellight): gl2 packs tess.normal as int16
(R_VaoPackNormal) where gl1 keeps float vec4s - unpack the batch once so the
gl1-ported light loops below can walk float normals with the same 4-float
stride the gl1 code was written for.
===============
*/
static vec4_t unpackedTessNormals[SHADER_MAX_VERTEXES];
static float *RB_UnpackTessNormals()
{
    int i;

    for (i = 0; i < tess.numVertexes; i++) {
        R_VaoUnpackNormal(unpackedTessNormals[i], tess.normal[i]);
        unpackedTessNormals[i][3] = 0;
    }

    return (float *)unpackedTessNormals;
}

static void RB_Light_CubeMap(unsigned char *colors)
{
    int              i, j;
    float           *normal;
    float           *xyz;
    unsigned char   *color;
    vec3_t           colorout;
    reallightinfo_t *pLight;

    color  = colors;
    // HZM gl2 re-port (bug-gl2-modellight): int16-packed in gl2, unpack first
    normal = RB_UnpackTessNormals();
    xyz    = (float *)tess.xyz;

    for (i = 0; i < tess.numVertexes; i++, xyz += 4, normal += 4, color += 4) {
        unsigned int components[3];

        if (normal[1] == -1) {
            components[0] = 1;
            components[1] = 0;
            components[2] = 2;
        } else if (normal[1] == 1 && !normal[0] && !normal[2]) {
            components[0] = 1;
            components[1] = 0;
            components[2] = 2;
        } else if (Q_fabs(normal[0]) >= Q_fabs(normal[2])) {
            components[0] = 0;
            components[1] = 1;
            components[2] = 2;
        } else {
            components[0] = 2;
            components[1] = 1;
            components[2] = 0;
        }

        unsigned int cubeIndex =
            (normal[2] < 0 ? 1 : 0) | (normal[1] < 0 ? 2 : 0) | (normal[0] < 0 ? 4 : 0) | (components[0] << 3);
        float newnorms[3];
        float mapping[3];
        float(*cube)[3][4];

        newnorms[0] = normal[components[0]];
        newnorms[1] = normal[components[1]];
        newnorms[2] = normal[components[2]];

        mapping[0] = 1.f / newnorms[0] * newnorms[1];
        mapping[1] = 1.f / newnorms[0] * newnorms[2];
        mapping[2] = mapping[0] * mapping[1];

        cube = &backEnd.currentSphere->cubemap[cubeIndex];
        colorout[0] =
            (*cube)[0][0] + (*cube)[0][1] * mapping[0] + (*cube)[0][2] * mapping[1] + (*cube)[0][3] * mapping[2];
        colorout[1] =
            (*cube)[1][0] + (*cube)[1][1] * mapping[0] + (*cube)[1][2] * mapping[1] + (*cube)[1][3] * mapping[2];
        colorout[2] =
            (*cube)[2][0] + (*cube)[2][1] * mapping[0] + (*cube)[2][2] * mapping[1] + (*cube)[2][3] * mapping[2];

        for (j = 0; j < backEnd.currentSphere->numRealLights; j++) {
            float  fDistSquared;
            float  fProjSquared;
            float  fMaxIntensity;
            float  fDot;
            vec3_t v;

            pLight = &backEnd.currentSphere->light[j];

            switch (pLight->eType) {
            case LIGHT_DIRECTIONAL:
                fDot = DotProduct(pLight->vDirection, normal);
                if (fDot > 0) {
                    VectorMA(colorout, fDot, pLight->color, colorout);
                }
                break;
            case LIGHT_SPOT:
                fDot = DotProduct(pLight->vDirection, normal);
                if (fDot > 0) {
                    VectorSubtract(pLight->vOrigin, xyz, v);

                    fProjSquared  = DotProduct(v, pLight->vDirection) * DotProduct(v, pLight->vDirection);
                    fDistSquared  = VectorLengthSquared(v);
                    fMaxIntensity = (pLight->fSpotConst - fDistSquared / fProjSquared) * pLight->fSpotScale;
                    if (fMaxIntensity > 0) {
                        fDot /= fDistSquared;
                        if (fMaxIntensity < 1) {
                            fDot *= fMaxIntensity;
                        }

                        VectorMA(colorout, fDot, pLight->color, colorout);
                    }
                }
                break;
            case LIGHT_SPOT_FAST:
                fDot = DotProduct(pLight->vDirection, normal);
                if (fDot > 0) {
                    VectorSubtract(pLight->vOrigin, xyz, v);
                    fDistSquared = VectorLengthSquared(v);
                    VectorMA(colorout, fDot / fDistSquared, pLight->color, colorout);
                }
                break;
            case LIGHT_POINT:
                VectorSubtract(pLight->vOrigin, xyz, v);
                fDot = DotProduct(v, normal);
                if (fDot > 0) {
                    fDistSquared = VectorLengthSquared(v);
                    VectorMA(colorout, fDot / HZM_NearDist2(fDistSquared), pLight->color, colorout);
                }
                break;
            }
        }

        HZM_LightClamp( color, colorout, NULL );
        color[3] = 0xff;
    }
}

void RB_Light_Real(unsigned char *colors)
{
    int              i, j;
    float           *normal;
    float           *xyz;
    unsigned char   *color;
    vec3_t           v;
    vec3_t           colorout;
    float            fDot;
    reallightinfo_t *pLight;

    color = colors;
    if (backEnd.currentSphere->bUsesCubeMap) {
        RB_Light_CubeMap(colors);
        return;
    }

    if (!backEnd.currentSphere->numRealLights) {
        for (i = 0; i < tess.numVertexes; i++, color += 4) {
            color[0] = backEnd.currentSphere->ambient.level[0];
            color[1] = backEnd.currentSphere->ambient.level[1];
            color[2] = backEnd.currentSphere->ambient.level[2];
            color[3] = backEnd.currentSphere->ambient.level[3];
        }
        return;
    }

    if (backEnd.currentSphere->numRealLights != 1) {
        // HZM gl2 re-port (bug-gl2-modellight): int16-packed in gl2, unpack first
        normal = RB_UnpackTessNormals();
        xyz    = (float *)tess.xyz;

        for (i = 0; i < tess.numVertexes; i++, xyz += 4, normal += 4, color += 4) {
            colorout[0] = colorout[1] = colorout[2] = 0;

            for (j = 0; j < backEnd.currentSphere->numRealLights; j++) {
                float fDistSquared;
                float fProjSquared;
                float fMaxIntensity;

                pLight = &backEnd.currentSphere->light[j];

                switch (pLight->eType) {
                case LIGHT_DIRECTIONAL:
                    fDot = DotProduct(pLight->vDirection, normal);
                    if (fDot > 0) {
                        VectorMA(colorout, fDot, pLight->color, colorout);
                    }
                    break;
                case LIGHT_SPOT:
                    fDot = DotProduct(pLight->vDirection, normal);
                    if (fDot > 0) {
                        VectorSubtract(pLight->vOrigin, xyz, v);

                        fProjSquared  = Square(DotProduct(v, pLight->vDirection));
                        fDistSquared  = VectorLengthSquared(v);
                        fMaxIntensity = (pLight->fSpotConst - fDistSquared / fProjSquared) * pLight->fSpotScale;
                        if (fMaxIntensity > 0) {
                            fDot /= fDistSquared;
                            if (fMaxIntensity < 1) {
                                fDot *= fMaxIntensity;
                            }

                            VectorMA(colorout, fDot, pLight->color, colorout);
                        }
                    }
                    break;
                case LIGHT_SPOT_FAST:
                    fDot = DotProduct(pLight->vDirection, normal);
                    if (fDot > 0) {
                        VectorSubtract(pLight->vOrigin, xyz, v);
                        fDistSquared = VectorLengthSquared(v);
                        VectorMA(colorout, fDot / fDistSquared, pLight->color, colorout);
                    }
                    break;
                case LIGHT_POINT:
                    VectorSubtract(pLight->vOrigin, xyz, v);
                    fDot = DotProduct(v, normal);
                    if (fDot > 0) {
                        fDistSquared = VectorLengthSquared(v);
                        VectorMA(colorout, fDot / HZM_NearDist2(fDistSquared), pLight->color, colorout);
                    }
                    break;
                }
            }

            HZM_LightClamp( color, colorout, backEnd.currentSphere->ambient.level );
            color[3] = 0xff;
        }
    } else {
        // HZM gl2 re-port (bug-gl2-modellight): int16-packed in gl2, unpack first
        normal = RB_UnpackTessNormals();
        xyz    = (float *)tess.xyz;

        pLight = &backEnd.currentSphere->light[0];

        switch (backEnd.currentSphere->light[0].eType) {
        case LIGHT_DIRECTIONAL:
            for (i = 0; i < tess.numVertexes; i++, xyz += 4, normal += 4, color += 4) {
                fDot = DotProduct(pLight->vDirection, normal);
                if (fDot > 0) {
                    VectorScale(pLight->color, fDot, colorout);

                    HZM_LightClamp( color, colorout, backEnd.currentSphere->ambient.level );
                    color[3] = 0xff;
                } else {
                    color[0] = backEnd.currentSphere->ambient.level[0];
                    color[1] = backEnd.currentSphere->ambient.level[1];
                    color[2] = backEnd.currentSphere->ambient.level[2];
                    color[3] = backEnd.currentSphere->ambient.level[3];
                }
            }
            break;
        case LIGHT_SPOT:
            for (i = 0; i < tess.numVertexes; i++, xyz += 4, normal += 4, color += 4) {
                float fDistSquared;
                float fProjSquared;
                float fMaxIntensity;

                color[0] = backEnd.currentSphere->ambient.level[0];
                color[1] = backEnd.currentSphere->ambient.level[1];
                color[2] = backEnd.currentSphere->ambient.level[2];
                color[3] = backEnd.currentSphere->ambient.level[3];

                fDot = DotProduct(pLight->vDirection, normal);
                if (fDot > 0) {
                    VectorSubtract(pLight->vOrigin, xyz, v);

                    fProjSquared  = Square(DotProduct(v, pLight->vDirection));
                    fDistSquared  = VectorLengthSquared(v);
                    fMaxIntensity = (pLight->fSpotConst - fDistSquared / fProjSquared) * pLight->fSpotScale;
                    if (fMaxIntensity > 0) {
                        fDot /= fDistSquared;
                        if (fMaxIntensity < 1) {
                            fDot *= fMaxIntensity;
                        }

                        VectorScale(pLight->color, fDot, colorout);

                        HZM_LightClamp( color, colorout, backEnd.currentSphere->ambient.level );
                        color[3] = 0xff;
                    }
                }
            }
            break;
        case LIGHT_SPOT_FAST:
            for (i = 0; i < tess.numVertexes; i++, xyz += 4, normal += 4, color += 4) {
                color[0] = backEnd.currentSphere->ambient.level[0];
                color[1] = backEnd.currentSphere->ambient.level[1];
                color[2] = backEnd.currentSphere->ambient.level[2];
                color[3] = backEnd.currentSphere->ambient.level[3];

                fDot = DotProduct(pLight->vDirection, normal);
                if (fDot > 0) {
                    float fDistSquared;

                    VectorSubtract(pLight->vOrigin, xyz, v);
                    fDistSquared = VectorLengthSquared(v);
                    VectorScale(pLight->color, fDot / fDistSquared, colorout);

                    HZM_LightClamp( color, colorout, backEnd.currentSphere->ambient.level );
                    color[3] = 0xff;
                }
            }
            break;
        case LIGHT_POINT:
            for (i = 0; i < tess.numVertexes; i++, xyz += 4, normal += 4, color += 4) {
                VectorSubtract(pLight->vOrigin, xyz, v);
                fDot = DotProduct(v, normal);
                if (fDot > 0) {
                    float fDistSquared;

                    fDistSquared = VectorLengthSquared(v);
                    VectorScale(pLight->color, fDot / HZM_NearDist2(fDistSquared), colorout);

                    HZM_LightClamp( color, colorout, backEnd.currentSphere->ambient.level );
                    color[3] = 0xff;
                } else {
                    color[0] = backEnd.currentSphere->ambient.level[0];
                    color[1] = backEnd.currentSphere->ambient.level[1];
                    color[2] = backEnd.currentSphere->ambient.level[2];
                    color[3] = backEnd.currentSphere->ambient.level[3];
                }
            }
            break;
        }
    }
}

// HZM fl-linear-eng [nij31 NB57] the disc rig's directional light, characters only (see R_Sphere_InitLights)
static struct {
    qboolean exists, hasGrid;
    vec3_t   color, direction, grid;
} s_hzmCharSun;

qboolean R_HZM_DiscMap(void)
{
    return R_HZM_IsDiscMap();
}

// HZM fl-linear-eng [nij31 NB57] a disc map whose converter split the light rig (hzm_charsun_* keys): its characters are
// lit per vertex by the rig's ambient + directional, so the gl2 per-pixel char light stays off there
qboolean R_HZM_CharSunActive(void)
{
    return (qboolean)(s_hzmCharSun.exists && R_HZM_IsDiscMap());
}

static void RB_Sphere_Light_Sun()
{
    int      curleaf;
    qboolean hitSun;
    vec3_t   end;
    mnode_t *leaf;
    trace_t  trace;

    // HZM fl-linear-eng [nij31 NB57] disc maps: the rig's directional, unoccluded, outside lighting volumes only
    if (s_hzmCharSun.exists && R_HZM_DiscMap()) {
        vec3_t g, sunnormal;
        reallightinfo_t *pL;
        if (s_hzmCharSun.hasGrid) {
            R_GetLightingGridValueSingle(tr.world, backEnd.currentSphere->traceOrigin, g);
            if (r_charLightDebug && r_charLightDebug->integer && !(tr.frameCount & 63)) {
                ri.Printf(PRINT_ALL, "CHARSUN ent at %.0f %.0f %.0f grid %.1f %.1f %.1f\n",
                    backEnd.currentSphere->traceOrigin[0], backEnd.currentSphere->traceOrigin[1],
                    backEnd.currentSphere->traceOrigin[2], g[0], g[1], g[2]);
            }
            if (fabs(g[0] - s_hzmCharSun.grid[0]) > 0.5f || fabs(g[1] - s_hzmCharSun.grid[1]) > 0.5f
                || fabs(g[2] - s_hzmCharSun.grid[2]) > 0.5f) {
                return;
            }
        }
        if (backEnd.currentSphere->numRealLights >= MAX_REAL_LIGHTS) {
            return;
        }
        MatrixTransformVectorRight(backEnd.currentEntity->e.axis, s_hzmCharSun.direction, sunnormal);
        pL = &backEnd.currentSphere->light[backEnd.currentSphere->numRealLights];
        VectorScale(s_hzmCharSun.color, r_entlight_scale->value, pL->color);
        VectorCopy(sunnormal, pL->vDirection);
        pL->eType      = LIGHT_DIRECTIONAL;
        pL->fIntensity = pL->color[0] * 0.299f + pL->color[1] * 0.587f + pL->color[2] * 0.114f;
        backEnd.currentSphere->numRealLights++;
        return;
    }

    if (!s_sun.exists) {
        return;
    }

    if (tr.world->vis && backEnd.currentSphere->leaves[0] && tr.sSunLight.leaf == (struct mnode_s *)-1) {
        vec3_t transpos;
        vec3_t temppos;

        for (curleaf = 0; curleaf < 8; curleaf++) {
            leaf = backEnd.currentSphere->leaves[curleaf];
            if (!leaf) {
                break;
            }

            if (leaf->numlights && leaf->lights[0] == &tr.sSunLight) {
                break;
            }
        }

        if (!leaf || (leaf->lights && leaf->lights[0] != &tr.sSunLight)) {
            if (r_light_sun_line->integer) {
                VectorMA(backEnd.currentSphere->worldOrigin, 16384.0, s_sun.direction, end);

                VectorCopy(backEnd.currentEntity->e.origin, temppos);
                MatrixTransformVectorRight(backEnd.currentEntity->e.axis, temppos, transpos);

                GL_State(GLS_POLYMODE_LINE | GLS_DEPTHMASK_TRUE);

                // FIXME: unimplemented
#if 0
                qglPushMatrix();

                qglLoadMatrixf(backEnd.or.modelMatrix);
                // Clear the depth range
                qglDepthRange(0.0, 0.0);

                qglDisable(GL_TEXTURE_2D);

                qglBegin(GL_LINES);
                qglColor3f(0.0, 0.0, 0.0);
                qglVertex3fv(backEnd.currentSphere->origin);
                qglColor3f(0.5, 0.5, 0.5);
                qglVertex3fv(transpos);
                qglEnd();

                qglEnable(GL_TEXTURE_2D);

                // Bring the depth range back
                qglDepthRange(0.0, 1.0);

                qglPopMatrix();
#endif
            }

            return;
        }
    }

    VectorMA(backEnd.currentSphere->traceOrigin, 16384.0, s_sun.direction, end);
    ri.CM_BoxTrace(
        &trace, backEnd.currentSphere->traceOrigin, end, vec3_origin, vec3_origin, 0, CONTENTS_SOLID | CONTENTS_FENCE, 0
    );

    hitSun = (trace.surfaceFlags >> 2) & 1;
    if (r_light_sun_line->integer) {
        vec3_t transpos;
        vec3_t temppos;

        VectorSubtract(trace.endpos, backEnd.currentEntity->e.origin, temppos);
        MatrixTransformVectorRight(backEnd.currentEntity->e.axis, temppos, transpos);

        GL_State(GLS_POLYMODE_LINE | GLS_DEPTHMASK_TRUE);

        // FIXME: unimplemented
#if 0
        qglPushMatrix();

        qglLoadMatrixf(backEnd.or.modelMatrix);
        // Clear the depth range
        qglDepthRange(0.0, 0.0);

        qglDisable(GL_TEXTURE_2D);

        qglBegin(GL_LINES);

        if (hitSun) {
            qglColor3f(1.0, 1.0, 0.0);
        } else {
            qglColor3f(0.0, 0.0, 0.0);
        }

        qglVertex3fv(backEnd.currentSphere->origin);
        qglColor3f(0.5, 0.5, 0.5);
        qglVertex3fv(transpos);
        qglEnd();

        qglEnable(GL_TEXTURE_2D);

        // Bring the depth range back
        qglDepthRange(0.0, 1.0);

        qglPopMatrix();
#endif
    }

    if (hitSun) {
        vec3_t           sunnormal;
        sphereor_t      *pSphere;
        reallightinfo_t *pLight;

        pSphere = backEnd.currentSphere;

        MatrixTransformVectorRight(backEnd.currentEntity->e.axis, s_sun.direction, sunnormal);

        pLight = &pSphere->light[pSphere->numRealLights];
        VectorScale(s_sun.color, r_entlight_scale->value, pLight->color);
        //VectorScale(s_sun.color, r_entlight_scale->value * tr.overbrightMult, pLight->color);

        VectorCopy(sunnormal, pLight->vDirection);
        pLight->eType      = LIGHT_DIRECTIONAL;
        pLight->fIntensity = pLight->color[0] * 0.299f + pLight->color[1] * 0.587f + pLight->color[2] * 0.114f;

        pSphere->numRealLights++;
    }
}

static qboolean RB_Sphere_CalculateSphereOrigin()
{
    vec3_t        *axis;
    vec3_t         sphereOrigin;
    trRefEntity_t *refent;
    trRefEntity_t *newref;

    axis = backEnd.currentEntity->e.axis;
    if (!backEnd.currentEntity->e.tiki) {
        return qfalse;
    }

    backEnd.currentSphere->radius = backEnd.currentEntity->e.radius;
    VectorCopy(backEnd.currentEntity->e.lightingOrigin, backEnd.currentSphere->worldOrigin);

    VectorSubtract(backEnd.currentSphere->worldOrigin, backEnd.currentEntity->e.origin, sphereOrigin);
    MatrixTransformVectorRight(axis, sphereOrigin, backEnd.currentSphere->origin);

    for (refent = backEnd.currentEntity;; refent = newref) {
        // HZM gl2 (bug-1131): parentEntity is refdef-relative or ENTITYNUM_NONE; bounds-guard
        // so an unexpected value can never chase uninitialized refdef slots.
        if (refent->e.parentEntity == ENTITYNUM_NONE || refent->e.parentEntity < 0
            || refent->e.parentEntity >= backEnd.refdef.num_entities) {
            break;
        }

        newref = &backEnd.refdef.entities[refent->e.parentEntity];
        if (refent == newref) {
            break;
        }
    }

    VectorCopy(refent->e.lightingOrigin, backEnd.currentSphere->traceOrigin);

    return qtrue;
}

static bool RB_Sphere_SetupGlobals()
{
    int i;

    if ((backEnd.refdef.rdflags & RDF_NOWORLDMODEL) && !(backEnd.refdef.rdflags & RDF_HUD)) {
        backEnd.currentSphere->TessFunction = &RB_Light_Fullbright;
        return false;
    }

    if (backEnd.refdef.rdflags & RDF_HUD) {
        if (!backEnd.refdef.vieworg[0] && !backEnd.refdef.vieworg[1] && !backEnd.refdef.vieworg[2]) {
            backEnd.currentSphere->TessFunction = &RB_Light_Fullbright;
            return false;
        }

        VectorCopy(backEnd.refdef.vieworg, backEnd.currentSphere->worldOrigin);
        VectorClear(backEnd.currentSphere->origin);
        backEnd.currentSphere->radius = 2.0;
    } else if (!RB_Sphere_CalculateSphereOrigin()) {
        backEnd.currentSphere->TessFunction = &RB_CalcLightGridColor;

        // HZM gl2 re-port (bug-gl2-modellight): gl1 gates this on the grid
        // cache flag (gl1 tr_sphere_shade.cpp:770), not ioq3's ambient-light
        // lightingCalculated flag
        if (!backEnd.currentEntity->bLightGridCalculated) {
            RB_SetupEntityGridLighting();
        }

        return false;
    }

    light_reference_count++;
    for (i = 0; i < 8; i++) {
        backEnd.currentSphere->leaves[i] = 0;
    }

    R_SphereInLeafs(
        backEnd.currentSphere->worldOrigin, backEnd.currentSphere->radius, backEnd.currentSphere->leaves, 8
    );

    backEnd.currentSphere->TessFunction = &RB_Light_Real;
    return true;
}

static bool RB_Sphere_ResetPointColors()
{
    // HZM gl2 re-port (bug-gl2-modellight): re-aligned with gl1
    // RB_Sphere_ResetPointColors (gl1 tr_sphere_shade.cpp:790-815) - the
    // sphere ambient level comes from gl1's SINGLE combined grid color, and
    // it is that same offset vector (not the directed sample) that gets
    // scaled into the ambient level.
    vec3_t light_offset, amb;

    R_GetLightingGridValueSingle(tr.world, backEnd.currentSphere->worldOrigin, light_offset);
    light_offset[0] = ambientlight[0] + light_offset[0] * 0.18;
    light_offset[1] = ambientlight[1] + light_offset[1] * 0.18;
    light_offset[2] = ambientlight[2] + light_offset[2] * 0.18;
    if (tr.refdef.rdflags & RDF_FULLBRIGHT) {
        float fMin = tr.identityLight * 20.0;

        if (fMin <= light_offset[0] || fMin <= light_offset[1] || fMin <= light_offset[2]) {
            light_offset[0] += fMin;
            light_offset[1] += fMin;
            light_offset[2] += fMin;
        }
    }

    VectorScale(light_offset, tr.overbrightMult * r_entlight_scale->value, amb);
    backEnd.currentSphere->ambient.level[0] = Q_min(amb[0], 0xff);
    backEnd.currentSphere->ambient.level[1] = Q_min(amb[1], 0xff);
    backEnd.currentSphere->ambient.level[2] = Q_min(amb[2], 0xff);
    backEnd.currentSphere->ambient.level[3] = 0xff;

    return true;
}

/*
===============
RB_Sphere_LampFade

HZM gl2 [user 2026-09-09, bug-2556] THE POP, and it is not what it looks like.

The user: "go under a light, it just kinda flashes bright and then when I leave it gets dark, it all
seems instant". The lamps are NOT unlit - the pool is baked into the lightmap and the player model is
already lit by the same 313 static lights every frame. What is instant is ADMISSION: `falloff >= 5.0`
takes a lamp at FULL weight the frame it crosses the threshold and drops it whole the next. One step,
no taper.

So taper it. t is 0 at the admission boundary and 1 by r_entLightFade, smoothstepped, and the light's
colour and intensity are scaled by it. Consequences worth stating because they are what make this
safe:
  * total emitted light is unchanged or LOWER - a lamp can only ever contribute LESS than it does
    today, so this cannot double-light the bake the way an added dlight would;
  * the light still ENTERS at the same distance, so slot pressure against MAX_REAL_LIGHTS is
    byte-identical and nothing that fits today can be crowded out;
  * r_entLightFade 5 or below disables it (t == 1 always), restoring current behaviour exactly.

Default 15 puts full strength at 0.577 x reach - deliberately the same saturation point gl2's own
world dlight attenuation uses (lightall_fp.glsl:262-274), so the entity and world falloffs agree.
===============
*/
static float RB_Sphere_LampFade(float falloff)
{
	float t, hi;

	hi = r_entLightFade ? r_entLightFade->value : 0.0f;
	if (hi <= 5.0f) {
		return 1.0f;   // disabled - today's hard gate, unchanged
	}

	t = (falloff - 5.0f) / (hi - 5.0f);
	if (t <= 0.0f) {
		return 0.0f;
	}
	if (t >= 1.0f) {
		return 1.0f;
	}
	return t * t * (3.0f - 2.0f * t);
}

static void RB_Sphere_DrawDebugLine(const spherel_t *thislight, float falloff, const vec3_t origin)
{
    int    i;
    vec3_t newColor;
    vec3_t fakeLine, fakeLine2;

    if (!r_light_lines->integer) {
        return;
    }

    // FIXME: unimplemented
#if 0
    qglPushMatrix();

    qglLoadMatrixf(backEnd.or.modelMatrix);
    // Clear the depth range
    qglDepthRange(0.0, 0.0);

    qglDisable(GL_TEXTURE_2D);

    if (r_light_lines->integer == 2) {
        newColor[0] = thislight->color[0] * (falloff * r_entlight_scale->value / 255.0);
        newColor[1] = thislight->color[1] * (falloff * r_entlight_scale->value / 255.0);
        newColor[2] = thislight->color[2] * (falloff * r_entlight_scale->value / 255.0);

        if (newColor[0] > 1 || newColor[1] > 1 || newColor[2] > 1) {
            NormalizeColor(newColor, newColor);
        }
    } else if (thislight->spot_light) {
        newColor[0] = 1.0;
        newColor[1] = 0.7;
        newColor[2] = 0.7;
    } else {
        newColor[0] = 1.0;
        newColor[1] = 1.0;
        newColor[2] = 1.0;
    }

    qglColor3f(newColor[0], newColor[1], newColor[2]);

    qglBegin(GL_LINES);
    qglVertex3fv(origin);
    qglVertex3fv(backEnd.currentSphere->origin);

    for (i = 0; i < 5; i += 2) {
        VectorMA(origin, 16.0, spheredef[i], fakeLine);
        VectorMA(origin, -16.0, spheredef[i], fakeLine2);

        qglVertex3fv(fakeLine);
        qglVertex3fv(fakeLine2);
    }

    if (thislight->spot_light) {
        qglColor3f(0.7, 1.0, 0.7);

        MatrixTransformVectorRight(backEnd.currentEntity->e.axis, thislight->spot_dir, fakeLine);
        VectorMA(origin, 32.0, fakeLine, fakeLine);

        qglVertex3fv(origin);
        qglVertex3fv(fakeLine);
    }

    qglEnd();
    qglEnable(GL_TEXTURE_2D);
    // Restore depth
    qglDepthRange(0.0, 1.0);
    qglPopMatrix();
#endif
}

static void RB_Sphere_AddSpotLight(const spherel_t *thislight)
{
    vec3_t lightorigin;
    vec3_t newlight;
    vec3_t lightline;
    vec3_t newdir;
    float  falloff;
    float  dot;
    float  radiusByDistance;
    float  radiusAtDist;
    float  sampleRadius;
    vec3_t pointAtDist;

    radiusByDistance = thislight->spot_radiusbydistance;
    if (radiusByDistance < 0) {
        vec3_t proj;
        vec3_t delta;
        float  distfromcentroid;

        dot =
            -(DotProduct(backEnd.currentSphere->worldOrigin, thislight->spot_dir)
              - DotProduct(thislight->origin, thislight->spot_dir));
        VectorMA(thislight->origin, dot, thislight->spot_dir, proj);
        VectorSubtract(proj, thislight->origin, delta);

        distfromcentroid = VectorLengthSquared(delta);
        if (distfromcentroid > radiusByDistance * radiusByDistance) {
            VectorScale(delta, -radiusByDistance / sqrt(distfromcentroid), delta);
        }

        VectorSubtract(thislight->origin, backEnd.currentEntity->e.origin, lightorigin);
        VectorAdd(lightorigin, delta, lightorigin);
    } else {
        VectorSubtract(thislight->origin, backEnd.currentEntity->e.origin, lightorigin);
    }

    MatrixTransformVectorRight(backEnd.currentEntity->e.axis, lightorigin, lightline);
    VectorSubtract(lightline, backEnd.currentSphere->origin, newlight);

    falloff = thislight->intensity * 7500.0 / VectorLengthSquared(newlight);
    if (falloff >= 5.0) {
        reallightinfo_t *pLight;
        float            fMinDist;
        float            fRadByDistSquared;

        MatrixTransformVectorRight(backEnd.currentEntity->e.axis, thislight->spot_dir, newdir);
        dot = -DotProduct(newlight, newdir);
        if (dot > 0) {
            fMinDist = sqrt(
                Square(newlight[0] + newdir[0] * dot) + Square(newlight[1] + newdir[1] * dot)
                + Square(newlight[2] + newdir[2] * dot)
            );

            if (fMinDist < radiusByDistance * dot && backEnd.currentSphere->numRealLights < MAX_REAL_LIGHTS) {
                pLight = &backEnd.currentSphere->light[backEnd.currentSphere->numRealLights];

                pLight->eType = LIGHT_SPOT;
                VectorScale(thislight->color, thislight->intensity * 7500.0 * tr.overbrightMult, pLight->color);
                pLight->fDist = VectorLength(newlight);
                pLight->fIntensity =
                    (thislight->color[0] * 0.299f + thislight->color[1] * 0.587f + thislight->color[2] * 0.114f)
                    * (thislight->intensity * 7500.0 * tr.overbrightMult);

                sampleRadius = pLight->fDist - backEnd.currentSphere->radius;
                if (sampleRadius > 0) {
                    pLight->fIntensity /= (sampleRadius * sampleRadius);
                }

                // HZM gl2 [bug-2556] fade the lamp in over the outer band of its reach instead of
                // admitting it whole at the threshold. See RB_Sphere_LampFade.
                {
                    float fLampT = RB_Sphere_LampFade(falloff);
                    VectorScale(pLight->color, fLampT, pLight->color);
                    pLight->fIntensity *= fLampT;
                }

                VectorCopy(lightline, pLight->vOrigin);
                VectorNegate(newdir, pLight->vDirection);
                fRadByDistSquared  = radiusByDistance * radiusByDistance;
                pLight->fSpotConst = fRadByDistSquared + 1.0;
                pLight->fSpotScale = 1.0 / (fRadByDistSquared * 0.19);
                pLight->fSpotSlope = radiusByDistance;

                backEnd.currentSphere->numRealLights++;
            }

            RB_Sphere_DrawDebugLine(thislight, falloff, lightline);
        }
    }
}

static void RB_Sphere_AddLight(const spherel_t *thislight)
{
    vec3_t lightorigin;
    vec3_t newlight;
    vec3_t lightline;
    float  intensity;
    float  falloff;

    if (thislight->intensity > 0 && (backEnd.currentEntity->e.renderfx & RF_INVISIBLE)) {
        return;
    }

    if (thislight->intensity < 0 && !(backEnd.currentEntity->e.renderfx & RF_INVISIBLE)) {
        return;
    }

    if (thislight->needs_trace) {
        trace_t trace;
        ri.CM_BoxTrace(
            &trace,
            backEnd.currentSphere->traceOrigin,
            thislight->origin,
            vec3_origin,
            vec3_origin,
            0,
            CONTENTS_SOLID,
            0
        );

        if (trace.fraction < 1) {
            return;
        }
    }

    if (!thislight->spot_light) {
        reallightinfo_t *pLight;
        float            fDist;
        float            fRadius;

        VectorSubtract(thislight->origin, backEnd.currentEntity->e.origin, lightorigin);
        MatrixTransformVectorRight(backEnd.currentEntity->e.axis, lightorigin, lightline);
        VectorSubtract(lightline, backEnd.currentSphere->origin, newlight);

        intensity = fabs(thislight->intensity) * 7500.0;
        falloff   = 1.f / VectorLengthSquared(newlight) * intensity;
        if (falloff >= 5.0) {
            RB_Sphere_DrawDebugLine(thislight, falloff, lightline);

            if (backEnd.currentSphere->numRealLights < MAX_REAL_LIGHTS) {
                pLight = &backEnd.currentSphere->light[backEnd.currentSphere->numRealLights];

                fDist = VectorLength(newlight);
                VectorScale(
                    thislight->color, falloff * tr.overbrightMult * r_entlight_scale->value * fDist * ( fDist < HZM_NearFloor() ? fDist / HZM_NearFloor() : 1.0f ), pLight->color
                );

                VectorCopy(lightline, pLight->vOrigin);
                pLight->fDist      = fDist;
                pLight->eType      = LIGHT_POINT;
                pLight->fIntensity = pLight->color[0] * 0.299f + pLight->color[1] * 0.587f + pLight->color[2] * 0.114f;

                fRadius = fDist - backEnd.currentSphere->radius;
                if (fRadius > 0) {
                    pLight->fIntensity /= fRadius;
                }

                // HZM gl2 [bug-2556] the same distance taper as the spot branch above. Both gates
                // are hard in stock gl2; only the spot's LATERAL edge was ever soft.
                {
                    float fLampT = RB_Sphere_LampFade(falloff);
                    VectorScale(pLight->color, fLampT, pLight->color);
                    pLight->fIntensity *= fLampT;
                }

                backEnd.currentSphere->numRealLights++;
            }
        }
    } else {
        RB_Sphere_AddSpotLight(thislight);
    }
}

static void RB_Sphere_BuildStaticLights()
{
    int      i;
    int      curleaf;
    mnode_t *leaf;

    if (tr.world->vis) {
        int cntarea;

        for (curleaf = 0; curleaf < 8; curleaf++) {
            leaf = backEnd.currentSphere->leaves[curleaf];
            if (!leaf) {
                break;
            }

            cntarea = leaf->numlights;

            if (cntarea) {
                for (i = (leaf->lights[0] == &tr.sSunLight ? 1 : 0); i < cntarea; i++) {
                    spherel_t *pLight = leaf->lights[i];
                    byte       mask   = backEnd.refdef.areamask[pLight->leaf->area >> 3];

                    if (!(mask & (1 << (pLight->leaf->area & 7))) && pLight->reference_count != light_reference_count) {
                        RB_Sphere_AddLight(pLight);
                        pLight->reference_count = light_reference_count;
                    }
                }
            }
        }
    } else {
        for (i = 0; i < tr.numSLights; i++) {
            RB_Sphere_AddLight(&tr.sLights[i]);
        }
    }
}

void RB_Sphere_BuildDLights()
{
    int              i;
    float            length;
    vec3_t           lightorigin;
    vec3_t           delta;
    float            scale;
    float            fRadius;
    sphereor_t      *pSphere;
    reallightinfo_t *pLight;

    pSphere                             = backEnd.currentSphere;
    backEnd.currentSphere->TessFunction = RB_Light_Real;

    for (i = 0; i < backEnd.refdef.num_dlights && pSphere->numRealLights < MAX_REAL_LIGHTS; i++) {
        VectorSubtract(backEnd.refdef.dlights[i].origin, pSphere->worldOrigin, delta);
        length = VectorLength(delta);

        fRadius = backEnd.refdef.dlights[i].radius + pSphere->radius;
        if (fRadius < length) {
            continue;
        }

        // HZM gl2 [2026-09-26] Phase S1 SPOT CONE (tr_hzm_spot_rb.c RB_HZM_SpotSphereLight): judged once at this sphere
        // (attenuation x the sphere-dilated cone - nothing behind the lamp, a soft edge as he walks in) and emitted as a
        // DIRECTIONAL light toward the lamp, which per vertex cannot saturate the way a point light does at close range
        // (vet F13) and which r_charLighting's fold takes as is. The vehicle carrying the lamp is skipped. Every other
        // light continues below exactly as before.
        if (backEnd.refdef.dlights[i].hzmSpot == HZM_SPOT_READY) {
            if (RB_HZM_SpotSphereLight(
                    &backEnd.refdef.dlights[i], pSphere, backEnd.currentEntity, &pSphere->light[pSphere->numRealLights]
                )) {
                backEnd.currentSphere->numRealLights++;
            }
            continue;
        }

        VectorSubtract(backEnd.refdef.dlights[i].origin, backEnd.currentEntity->e.origin, lightorigin);
        scale  = r_entlight_scale->value * tr.overbrightMult * 7500.0 * backEnd.refdef.dlights[i].radius / length;
        // HZM gl2 [2026-09-25] Phase R3 EDGEFADE: the sphere is lit while it overlaps the light (the cull above) and
        // this term never falls to 0 at that edge, so a soldier POPS into a moving headlight. A light flagged
        // hzm_dlight_edgefade (the cgame headlights - no shipped light sets it) fades to 0 at radius + sphere radius.
        if (backEnd.refdef.dlights[i].type & hzm_dlight_edgefade) {
            scale *= R_HZM_DlightEdgeWindow(length, fRadius);
            if (scale <= 0.0f) {
                continue;   // do not spend a MAX_REAL_LIGHTS slot on a light that contributes nothing
            }
        }
        pLight = &pSphere->light[pSphere->numRealLights];
        pLight->color[0] = scale * backEnd.refdef.dlights[i].color[0];
        pLight->color[1] = scale * backEnd.refdef.dlights[i].color[1];
        pLight->color[2] = scale * backEnd.refdef.dlights[i].color[2];
        MatrixTransformVectorRight(backEnd.currentEntity->e.axis, lightorigin, pLight->vOrigin);

        pLight->eType      = LIGHT_POINT;
        pLight->fDist      = length;
        pLight->fIntensity = pLight->color[0] * 0.299f + pLight->color[1] * 0.587f + pLight->color[2] * 0.114f;

        if (pLight->fDist - backEnd.currentSphere->radius >= 0.f) {
            pLight->fIntensity /= pLight->fDist - backEnd.currentSphere->radius;
        }

        backEnd.currentSphere->numRealLights++;
    }
}

void RB_Sphere_SetupEntity()
{
    if (r_light_nolight->integer || !tr.world) {   // [HZM menus3d] no world (menu scene): nothing to light from -> fullbright
        backEnd.currentSphere->TessFunction = &RB_Light_Fullbright;
    } else if (RB_Sphere_SetupGlobals() && RB_Sphere_ResetPointColors()) {
        backEnd.currentSphere->numRealLights = 0;
        RB_Sphere_Light_Sun();
        RB_Sphere_BuildStaticLights();
        RB_Sphere_BuildDLights();
        backEnd.pc.c_characterlights += backEnd.currentSphere->numRealLights;
        RB_OptimizeLights();
    }
}

void RB_Grid_SetupEntity()
{
    trRefEntity_t *refent;
    trRefEntity_t *newref;

    for (refent = backEnd.currentEntity;; refent = newref) {
        // HZM gl2 (bug-1131): parentEntity is refdef-relative or ENTITYNUM_NONE; bounds-guard
        // so an unexpected value can never chase uninitialized refdef slots.
        if (refent->e.parentEntity == ENTITYNUM_NONE || refent->e.parentEntity < 0
            || refent->e.parentEntity >= backEnd.refdef.num_entities) {
            break;
        }

        newref = &backEnd.refdef.entities[refent->e.parentEntity];
        if (refent == newref) {
            break;
        }
    }

    VectorCopy(refent->e.lightingOrigin, backEnd.currentSphere->traceOrigin);
    RB_SetupEntityGridLighting();
}

void RB_Grid_SetupStaticModel()
{
    RB_SetupStaticModelGridLighting(&tr.refdef, backEnd.currentStaticModel, backEnd.currentStaticModel->origin);
}

void RB_Light_Fullbright(unsigned char *colors)
{
    int i;

    for (i = 0; i < tess.numVertexes; i++) {
        colors[i * 4]     = 0xFF;
        colors[i * 4 + 1] = 0xFF;
        colors[i * 4 + 2] = 0xFF;
        colors[i * 4 + 3] = 0xFF;
    }
}

void R_Sphere_InitLights()
{
    const char *ents;
    const char *ret;
    qboolean    bFlareDirSet;
    qboolean    bIsWorld;
    qboolean    bWorldProcessed;

    ents            = ri.CM_EntityString();
    bFlareDirSet    = qfalse;
    bIsWorld        = qfalse;
    bWorldProcessed = qfalse;

    s_sun.szFlareName[0] = 0;
    s_sun.exists         = qfalse;
    Com_Memset(&s_hzmCharSun, 0, sizeof(s_hzmCharSun));   // HZM fl-linear-eng [nij31 NB57] per map
    // HZM bug-3014/bug-3101: s_sun is a static that outlives the map. suncolor alone sets exists, so a
    // map with suncolor but no sundirection used to keep the PREVIOUS map's direction (and the
    // sun bridge in RE_LoadWorldMap copied it into tr.sunDirection). Reset per map to the same
    // fallback RE_LoadWorldMap gives tr.sunDirection (0.45 0.3 0.9, normalised).
    VectorSet(s_sun.direction, 0.45f, 0.3f, 0.9f);
    VectorNormalize(s_sun.direction);
    VectorCopy(s_sun.direction, s_sun.flaredirection);

    for (int i = 0; i < MAX_SPHERE_LIGHTS; i++) {
        backEnd.spheres[i].TessFunction = &RB_Light_Real;
    }

    VectorClear(ambientlight);
    backEnd.spareSphere.TessFunction = &RB_Light_Real;
    backEnd.currentSphere            = &backEnd.spareSphere;
    bEntityOverbright                = qfalse;
    iEntityLightingMax               = tr.identityLightByte;
    s_sun.color[0] = s_sun.color[1] = s_sun.color[2] = tr.overbrightMult * 70;

    while (ents) {
        ret = COM_Parse((char **)&ents);
        if (*ret == '{' || *ret == '}') {
            continue;
        }

        if (!bWorldProcessed && !strcmp(ret, "classname")) {
            //
            // Added in 2.0
            //  Make sure that the world's properties are not overridden
            //  by some random entities
            //
            if (!strcmp(COM_Parse((char **)&ents), "worldspawn")) {
                bIsWorld = qtrue;
            } else {
                bWorldProcessed = qtrue;
            }

            continue;
        }

        if (!strcmp(ret, "suncolor") || !strcmp(ret, "sunlight")) {
            if (bWorldProcessed) {
                ri.Printf(PRINT_WARNING, "Multiple suncolors defined in map\n");
                continue;
            }

            sscanf(COM_Parse((char **)&ents), "%f %f %f", &s_sun.color[0], &s_sun.color[1], &s_sun.color[2]);
            s_sun.color[0] *= tr.overbrightMult;
            s_sun.color[1] *= tr.overbrightMult;
            s_sun.color[2] *= tr.overbrightMult;
            s_sun.exists = qtrue;
        } else if (!strcmp(ret, "sundirection")) {
            vec3_t dir;

            if (bWorldProcessed) {
                ri.Printf(PRINT_WARNING, "Multiple sundirections defined in map\n");
                continue;
            }

            sscanf(COM_Parse((char **)&ents), "%f %f %f", &dir[0], &dir[1], &dir[2]);
            AngleVectorsLeft(dir, s_sun.direction, 0, 0);

            s_sun.exists = qtrue;
            if (!bFlareDirSet) {
                s_sun.flaredirection[0] = s_sun.direction[0];
                s_sun.flaredirection[1] = s_sun.direction[1];
                s_sun.flaredirection[2] = s_sun.direction[2];
            }
        } else if (!strcmp(ret, "sunflaredirection")) {
            vec3_t dir;

            if (bWorldProcessed) {
                continue;
            }

            sscanf(COM_Parse((char **)&ents), "%f %f %f", &dir[0], &dir[1], &dir[2]);
            AngleVectorsLeft(dir, s_sun.flaredirection, 0, 0);
            bFlareDirSet = qtrue;
        } else if (!strcmp(ret, "hzm_charsun_color")) {   // HZM fl-linear-eng [nij31 NB57]
            if (bWorldProcessed) {
                continue;
            }
            sscanf(COM_Parse((char **)&ents), "%f %f %f", &s_hzmCharSun.color[0], &s_hzmCharSun.color[1], &s_hzmCharSun.color[2]);
            VectorScale(s_hzmCharSun.color, tr.overbrightMult, s_hzmCharSun.color);
            s_hzmCharSun.exists = qtrue;
        } else if (!strcmp(ret, "hzm_charsun_dir")) {
            vec3_t dir;
            if (bWorldProcessed) {
                continue;
            }
            sscanf(COM_Parse((char **)&ents), "%f %f %f", &dir[0], &dir[1], &dir[2]);
            AngleVectorsLeft(dir, s_hzmCharSun.direction, 0, 0);
        } else if (!strcmp(ret, "hzm_charsun_grid")) {
            if (bWorldProcessed) {
                continue;
            }
            sscanf(COM_Parse((char **)&ents), "%f %f %f", &s_hzmCharSun.grid[0], &s_hzmCharSun.grid[1], &s_hzmCharSun.grid[2]);
            s_hzmCharSun.hasGrid = qtrue;
        } else if (!strcmp(ret, "sunflarename")) {
            if (bWorldProcessed) {
                continue;
            }

            Q_strncpyz(s_sun.szFlareName, COM_Parse((char **)&ents), sizeof(s_sun.szFlareName));
        } else if (!strcmp(ret, "ambientlight")) {
            if (bWorldProcessed) {
                ri.Printf(PRINT_WARNING, "Multiple ambientlights defined in map\n");
                continue;
            }
            sscanf(COM_Parse((char **)&ents), "%f %f %f", &ambientlight[0], &ambientlight[1], &ambientlight[2]);
        } else if (!strcmp(ret, "overbright")) {
            if (bWorldProcessed) {
                continue;
            }

            ret = COM_Parse((char **)&ents);
            if (strcmp(ret, "world") || strcmp(ret, "none")) {
                bEntityOverbright  = qtrue;
                iEntityLightingMax = 0xFF;
            }
        } else {
            COM_Parse((char **)&ents);
        }
    }

    if (s_sun.exists && !s_sun.szFlareName[0]) {
        Q_strncpyz(s_sun.szFlareName, "sun", sizeof(s_sun.szFlareName));
    }
}

static qboolean R_CheckAddLightToList(spherel_t *pLight, const vec3_t vPos, float *pfFalloff)
{
    vec3_t vDelta;

    if (pLight->intensity < 0) {
        return qfalse;
    }

    VectorSubtract(pLight->origin, vPos, vDelta);
    *pfFalloff = pLight->intensity * 7500.0 / VectorLengthSquared(vDelta);

    return *pfFalloff >= 5.0;
}

static void R_InsertLightIntoList(spherel_t *pLight, float fIntensity, gatheredLight_t **pLightsList)
{
    gatheredLight_t *pCurrLight;
    gatheredLight_t *pLastLight;

    if (pLightsList[0]->pPrev->fIntensity >= fIntensity) {
        return;
    }

    if (fIntensity > pLightsList[0]->fIntensity) {
        pLightsList[0]             = pLightsList[0]->pPrev;
        pLightsList[0]->pLight     = pLight;
        pLightsList[0]->fIntensity = fIntensity;
        return;
    }

    pCurrLight = pLightsList[0]->pNext;
    if (!pCurrLight) {
        return;
    }

    while (pCurrLight->fIntensity >= fIntensity) {
        pCurrLight = pCurrLight->pNext;
        if (!pCurrLight) {
            return;
        }
    }

    pLastLight                   = pLightsList[0]->pPrev->pPrev;
    pCurrLight->pPrev->pNext     = pLightsList[0]->pPrev;
    pLightsList[0]->pPrev->pPrev = pCurrLight->pPrev;
    pLightsList[0]->pPrev->pNext = pCurrLight;
    pCurrLight->pPrev            = pLightsList[0]->pPrev;
    pLastLight->pNext            = pLightsList[0];
    pLightsList[0]->pPrev        = pLastLight;
    pCurrLight                   = pCurrLight->pPrev;
    pCurrLight->fIntensity       = fIntensity;
    pCurrLight->pLight           = pLight;
}

#define MAX_GATHERED_LIGHTS 8

int R_GatherLightSources(const vec3_t vPos, vec3_t *pvLightPos, vec3_t *pvLightIntensity, int iMaxLights)
{
    int              i, j;
    int              iLightCount;
    vec3_t           vEnd;
    vec3_t           vDelta;
    spherel_t       *pCurrLight;
    gatheredLight_t  lights[MAX_GATHERED_LIGHTS];
    gatheredLight_t *pLightsHead;
    gatheredLight_t *pLightsCurr;
    float            fFalloff;
    trace_t          trace;
    mnode_t         *leaf;

    fFalloff = 0;
    leaf     = NULL;

    if (iMaxLights <= 0 || !r_drawspherelights->integer) {
        return 0;
    }

    memset(lights, 0, sizeof(lights));

    for (j = 0; j < MAX_GATHERED_LIGHTS - 2; j++) {
        lights[j + 1].pNext = &lights[j + 2];
        lights[j + 1].pPrev = &lights[j];
    }

    lights[0].pNext                       = &lights[1];
    lights[0].pPrev                       = &lights[MAX_GATHERED_LIGHTS - 1];
    lights[MAX_GATHERED_LIGHTS - 1].pNext = &lights[0];
    lights[MAX_GATHERED_LIGHTS - 1].pPrev = &lights[MAX_GATHERED_LIGHTS - 2];
    pLightsHead                           = &lights[0];

    if (tr.world->vis) {
        leaf = R_PointInLeaf(vPos);
        if (leaf->area == -1 || !leaf->numlights) {
            leaf = NULL;
        }
    }

    if (leaf) {
        if (leaf->numlights) {
            light_reference_count++;

            for (i = (leaf->lights[0] == &tr.sSunLight ? 1 : 0); i < leaf->numlights; i++) {
                pCurrLight = leaf->lights[i];
                if (pCurrLight->leaf != (mnode_t *)-1) {
                    byte mask = backEnd.refdef.areamask[pCurrLight->leaf->area >> 3];

                    if (!(mask & (1 << (pCurrLight->leaf->area & 7)))
                        && pCurrLight->reference_count != light_reference_count) {
                        if (R_CheckAddLightToList(pCurrLight, vPos, &fFalloff)) {
                            R_InsertLightIntoList(pCurrLight, fFalloff, &pLightsHead);
                        }

                        pCurrLight->reference_count = light_reference_count;
                    }
                }
            }
        }
    } else {
        for (i = 0; i < tr.numSLights; i++) {
            pCurrLight = &tr.sLights[i];

            if (R_CheckAddLightToList(pCurrLight, vPos, &fFalloff)) {
                R_InsertLightIntoList(pCurrLight, fFalloff, &pLightsHead);
            }
        }
    }

    iLightCount = 0;

    if (s_sun.exists) {
        if (leaf && leaf->lights[0] == &tr.sSunLight) {
            VectorMA(vPos, 16384.0, s_sun.direction, vEnd);
            ri.CM_BoxTrace(&trace, vPos, vEnd, vec3_origin, vec3_origin, 0, CONTENTS_SOLID, 0);

            if (trace.surfaceFlags & SURF_SKY) {
                VectorMA(vPos, 16384.0, s_sun.direction, pvLightPos[0]);
                pvLightIntensity[0][0] = s_sun.color[0] * (1.0 / 510.0);
                pvLightIntensity[0][1] = s_sun.color[1] * (1.0 / 510.0);
                pvLightIntensity[0][2] = s_sun.color[2] * (1.0 / 510.0);
                iLightCount            = 1;
            }
        }
    }

    pLightsCurr = pLightsHead;

    for (; iLightCount < iMaxLights && iLightCount < MAX_GATHERED_LIGHTS && pLightsCurr->pLight;
         iLightCount++, pLightsCurr = pLightsCurr->pNext) {
        VectorCopy(pLightsCurr->pLight->origin, pvLightPos[iLightCount]);
        vDelta[0] = pLightsCurr->fIntensity / 200.0 * pLightsCurr->pLight->color[0];
        vDelta[1] = pLightsCurr->fIntensity / 200.0 * pLightsCurr->pLight->color[1];
        vDelta[2] = pLightsCurr->fIntensity / 200.0 * pLightsCurr->pLight->color[2];

        if (vDelta[0] > 1.0 || vDelta[1] > 1.0 || vDelta[2] > 1.0) {
            NormalizeColor(vDelta, vDelta);
        }

        VectorCopy(vDelta, pvLightIntensity[iLightCount]);
        pLightsCurr = pLightsCurr->pNext;
        if (pLightsCurr == pLightsHead) {
            break;
        }
    }

    return iLightCount;
}
