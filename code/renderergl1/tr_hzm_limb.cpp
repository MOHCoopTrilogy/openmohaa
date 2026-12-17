/*
HZM coop - LIMB SEGMENTS, phase C0 (docs/proposals/dismember_2026-12-15/REPORT.md, "segment-on-cut").

Renderer-only. A cut is one of 8 bits (the planned s.surfaces[31] layout):
  bit0 R shoulder  bit1 R elbow  bit2 L shoulder  bit3 L elbow
  bit4 R hip       bit5 R knee   bit6 L hip       bit7 L knee
C0 drives the mask from the dev cvar r_coopLimbTest (every character, never the view model); C1 will read it
from the entity instead. With the mask 0 nothing here runs and RB_SkelMesh is byte-identical to before.

Per (surface, mask), built once and cached:
  - chain weight C(v) = sum of the vertex's weights on bones inside a cut chain (the root bone named below and
    all its descendants, names read from the .skd itself - no per-model art, no engine/exe change);
  - a triangle is dropped when any corner has C > 0.5 (the body side of the cut);
  - rim loops = welded edges between a kept and a dropped triangle, oriented from the kept side.
The body pass draws only the kept triangles at full LOD. A second draw surface (the same skel surface added
again with the coop_limbcap shader, the RF_CUSTOMSHADERPASS trick) draws one fan per rim loop from copies of
the rim vertices plus a centroid apex, with radial UVs (apex = 0.5,0.5; rim on the r=0.5 circle).
*/

#include "tr_local.h"
#include "tiki.h"
#include "../renderergl2/tr_hzm_limb.h"

#define LIMB_FIND_SHADER(n)    R_FindShader((n), LIGHTMAP_NONE, qtrue, qtrue, qtrue, qtrue)
#define LIMB_SET_NORMAL(vi, n) (VectorCopy((n), tess.normal[(vi)]), tess.normal[(vi)][3] = 0.0f, \
                                tess.vertexColors[(vi)][0] = tess.vertexColors[(vi)][1] = \
                                tess.vertexColors[(vi)][2] = tess.vertexColors[(vi)][3] = 255)
#define LIMB_SET_TC(vi, u, v)  (tess.texCoords[(vi)][0][0] = (u), tess.texCoords[(vi)][0][1] = (v), \
                                tess.texCoords[(vi)][1][0] = (u), tess.texCoords[(vi)][1][1] = (v))

#define LIMB_VIEW_ORIGIN       backEnd.ori.viewOrigin // the eye in the current entity's model space
// depth shade of a crater cap vertex: a grey MULTIPLY colour (coop_limbcap stage 3)
#define LIMB_SET_SHADE(vi, s)  (tess.vertexColors[(vi)][0] = tess.vertexColors[(vi)][1] = tess.vertexColors[(vi)][2] = (byte)((s) * 255.0f), \
                                tess.vertexColors[(vi)][3] = 255)
// a split vertex: lerp of two skinned vertices (exact - see hzm_limb_core.inl)
// blood soak: a MULTIPLY colour, white (no change) far from the cut -> dark wet red at the rim
#define LIMB_SET_BLOOD(vi, a)  (tess.vertexColors[(vi)][0] = (byte)((1.0f - (a) * 0.62f) * 255.0f), \
                                tess.vertexColors[(vi)][1] = (byte)((1.0f - (a) * 0.93f) * 255.0f), \
                                tess.vertexColors[(vi)][2] = (byte)((1.0f - (a) * 0.94f) * 255.0f), \
                                tess.vertexColors[(vi)][3] = 255)
static inline void LIMB_LERP_VERT(int d, int a, int b, float t)
{
    int k;
    for (k = 0; k < 4; k++) {
        tess.xyz[d][k]          = tess.xyz[a][k] + t * (tess.xyz[b][k] - tess.xyz[a][k]);
        tess.normal[d][k]       = tess.normal[a][k] + t * (tess.normal[b][k] - tess.normal[a][k]);
        tess.vertexColors[d][k] = tess.vertexColors[a][k];
    }
    for (k = 0; k < 2; k++) {
        tess.texCoords[d][0][k] = tess.texCoords[a][0][k] + t * (tess.texCoords[b][0][k] - tess.texCoords[a][0][k]);
        tess.texCoords[d][1][k] = tess.texCoords[a][1][k] + t * (tess.texCoords[b][1][k] - tess.texCoords[a][1][k]);
    }
}


// C2: a crater's derived vertex - three skinned vertices of one triangle, weights (1 - t - u, t, u)
static inline void LIMB_BARY_VERT(int d, int a, int b, int c, float t, float u)
{
    int   k;
    float s = 1.0f - t - u;
    for (k = 0; k < 4; k++) {
        tess.xyz[d][k]          = s * tess.xyz[a][k] + t * tess.xyz[b][k] + u * tess.xyz[c][k];
        tess.normal[d][k]       = s * tess.normal[a][k] + t * tess.normal[b][k] + u * tess.normal[c][k];
        tess.vertexColors[d][k] = tess.vertexColors[a][k];
    }
    for (k = 0; k < 2; k++) {
        tess.texCoords[d][0][k] = s * tess.texCoords[a][0][k] + t * tess.texCoords[b][0][k] + u * tess.texCoords[c][0][k];
        tess.texCoords[d][1][k] = s * tess.texCoords[a][1][k] + t * tess.texCoords[b][1][k] + u * tess.texCoords[c][1][k];
    }
}

#include "../renderercommon/hzm_limb_core.inl"
