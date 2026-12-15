/*
===========================================================================
Copyright (C) 2023 the OpenMoHAA team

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

// tr_sky_portal.cpp: sky portal

#include "tr_local.h"

/*
=================
R_Sky_Init

=================
*/
void R_Sky_Init()
{
    tr.viewParms.isPortalSky = qfalse;
    tr.portalsky.numSurfs    = 0;
}

/*
=================
R_Sky_Reset

=================
*/
void R_Sky_Reset()
{
    if (tr.viewParms.isPortalSky) {
        return;
    }

    tr.portalsky.mins[0]  = 8192.0;
    tr.portalsky.mins[1]  = 8192.0;
    tr.portalsky.mins[2]  = 8192.0;
    tr.portalsky.maxs[0]  = -8192.0;
    tr.portalsky.maxs[1]  = -8192.0;
    tr.portalsky.maxs[2]  = -8192.0;
    tr.portalsky.cntNode  = 0;
    tr.portalsky.numSurfs = 0;
}

/*
=================
R_Sky_AddSurf

=================
*/
void R_Sky_AddSurf(msurface_t *surf)
{
    if (tr.viewParms.isPortalSky) {
        static int last_sky_warning = 0;

        if (tr.refdef.time - 1000 > last_sky_warning) {
            ri.Printf(3, "WARNING: sky being drawn in a sky portal!  Bad!  Bad!\n");
            last_sky_warning = tr.refdef.time;
        }

        return;
    }

    // HZM [user 08-02]: REVERTED an SF_FACE-only filter that briefly lived here.
    // It was added as belt-and-braces while chasing the t3l1/t3l2 crash, on the theory that a
    // wrongly-typed surface was reaching SurfIsOffscreen2. That theory was WRONG - the real cause
    // was a 16-vs-32-bit index type mismatch in SurfIsOffscreen2 itself (renderergl2 typedefs
    // glIndex_t as unsigned short; the loop read it through an `unsigned*`). That is fixed at the
    // source in tr_main.c, and the bounds guard there remains as the safety net.
    // The filter was not merely redundant, it was HARMFUL: SF_GRID and SF_TRIANGLES are perfectly
    // valid sky surfaces (a curved or mesh sky brush), and dropping them left holes in the 3D
    // skybox - reported as the sky looking pixelated/broken. gl1, which renders this correctly,
    // does no type filtering here at all. Collect everything, exactly like gl1.
    if (tr.portalsky.numSurfs < 32) {
        tr.portalsky.skySurfs[tr.portalsky.numSurfs++] = surf;
    }

    if (tr.portalsky.cntNode) {
        int i;

        for (i = 0; i < 3; i++) {
            if (tr.portalsky.mins[i] >= tr.portalsky.cntNode->mins[i]) {
                tr.portalsky.mins[i] = tr.portalsky.cntNode->mins[i];
            }

            if (tr.portalsky.maxs[i] >= tr.portalsky.cntNode->maxs[i]) {
                tr.portalsky.maxs[i] = tr.portalsky.cntNode->maxs[i];
            }
        }
    }
}

/*
=================
R_HZM_ForcePortalSky

HZM coop [t1l1 black sky, user 2026-12-14 "sometimes when I angle the camera up the sky turns pitch black"]: the portal sky is
drawn only when a world sky surface is in vis and on screen. By t1l1's barn, looking up to the west, the BSP's vis holds none,
so the 3D sky (its moon, clouds and the sky-room C-47s) vanished and the view cleared to the farplane colour. With
r_hzmForcePortalSky 1 the main view renders the sky room anyway; the world then draws over it as usual. Default 0 = stock on
every map; RE_LoadWorldMap resets it to 0, and the mod's t1l1 script sets it at landing (stufftext).
=================
*/
qboolean R_HZM_ForcePortalSky(void)
{
    static cvar_t *force = NULL;

    if (!force) {
        force = ri.Cvar_Get("r_hzmForcePortalSky", "0", 0);   // not archived
    }
    return force->integer != 0;
}

/*
=================
R_Sky_Render

=================
*/
void R_Sky_Render()
{
    int         i;
    viewParms_t newParms, oldParms;
    mnode_t    *leaf;
    qboolean    force;

    // HZM coop: the main view only (not a sky view, a planar reflection or a world-less 2D scene)
    force = (qboolean)(R_HZM_ForcePortalSky() && tr.refdef.sky_portal && !tr.viewParms.isPortalSky
                       && !(tr.refdef.rdflags & RDF_NOWORLDMODEL) && !(tr.viewParms.flags & VPF_HZMPLANAR));

    if (!tr.portalsky.numSurfs && !force) {
        return;
    }

    if (!tr.refdef.sky_portal) {
        return;
    }

    if (tr.skyRendered) {
        // already rendered
        return;
    }

    if (tr.viewParms.isPortalSky) {
        return;
    }

    for (i = 0; i < tr.portalsky.numSurfs; i++) {
        if (!SurfIsOffscreen2(
                (const srfBspSurface_t*)tr.portalsky.skySurfs[i]->data,
                tr.portalsky.skySurfs[i]->shader,
                ENTITYNUM_WORLD
            )) {
            break;
        }
    }

    if (i == tr.portalsky.numSurfs && !force) {
        return;
    }

    oldParms = tr.viewParms;
    newParms = tr.viewParms;

    if (r_skyportal->integer) {
        if (sscanf(
                r_skyportal_origin->string,
                "%f %f %f",
                &newParms.or.origin[0],
                &newParms.or.origin[1],
                &newParms.or.origin[2]
            )
            != 3) {
            ri.Printf(PRINT_WARNING, "WARNING: Invalid sky portal origin: %s\n", r_skyportal_origin->string);
            return;
        }
    } else {
        VectorCopy(tr.refdef.sky_origin, newParms.or.origin);
        MatrixMultiply(newParms.or.axis, tr.refdef.sky_axis, newParms.or.axis);
    }

    VectorCopy(newParms.or.origin, newParms.pvsOrigin);
    newParms.isPortalSky       = qtrue;
    newParms.farplane_distance = tr.refdef.skybox_farplane;
    newParms.renderTerrain     = tr.refdef.render_terrain;

    if (oldParms.farplane_bias == 0.0 || oldParms.farplane_distance == 0.0) {
        newParms.farplane_bias = 0.0;
    } else {
        newParms.farplane_bias = newParms.farplane_distance / oldParms.farplane_distance * oldParms.farplane_bias;
    }

    leaf = R_PointInLeaf(newParms.pvsOrigin);
    if (leaf) {
        R_RenderView(&newParms);
    }

    tr.viewParms = oldParms;

    tr.portalsky.numSurfs = 0;
    // HZM [sh_drop 2026-12-07] a planar reflection view (VPF_HZMPLANAR, rendered BEFORE the main view) keeps its mirrored
    // sky but does not take the scene's once-only latch on the maps in r_hzmSkyKeepMaps, so the main view draws its own
    // 3D sky (see R_HZM_SkyKeepMap)
    if (!(oldParms.flags & VPF_HZMPLANAR) || !R_HZM_SkyKeepMap()) {
        tr.skyRendered = qtrue;
    }

    // HZM gl2 re-port (bug-gl2-portalsky): re-derive the outer view's rotation,
    // projection and frustum after the nested portal-sky R_RenderView trashed
    // them, the way gl2's own R_RenderView establishes them. gl1 calls its
    // no-arg R_SetupFrustum() here, but gl2's real R_SetupFrustum takes
    // parameters - the stale no-arg call this replaced would have linked
    // against it via C linkage and passed garbage arguments once this code
    // became reachable.
    R_RotateForViewer();
    R_SetupProjection(&tr.viewParms, r_zproj->value, tr.viewParms.zFar, qtrue);
}

/*
=================
R_Sky_ChangeFrustum

=================
*/
void R_Sky_ChangeFrustum()
{
    cplane_t *frust;
    int       i;
    vec3_t    bounds[2];
    vec3_t    origin;
    cplane_t  abouts[4];

    VectorCopy(tr.portalsky.mins, bounds[0]);
    VectorCopy(tr.portalsky.maxs, bounds[1]);
    VectorCopy(tr.viewParms.or.origin, origin);

    VectorCopy(tr.viewParms.or.axis[2], abouts[0].normal);
    VectorNegate(tr.viewParms.or.axis[2], abouts[1].normal);
    VectorCopy(tr.viewParms.or.axis[1], abouts[2].normal);
    VectorNegate(tr.viewParms.or.axis[1], abouts[3].normal);

    for (i = 0; i < 4; i++) {
        cplane_t out;
        int      i1;
        float    leastfov = 99999;

        frust = &tr.viewParms.frustum[i];

        abouts[i].dist = DotProduct(tr.viewParms.or.origin, abouts[i].normal);
        CrossProduct(frust->normal, abouts[i].normal, out.normal);

        for (i1 = 0; i1 < 8; i1++) {
            vec3_t point;
            vec_t  distFromFrustum;
            float  angle;
            int    i2;

            for (i2 = 0; i2 < 3; i2++) {
                point[i2] = bounds[i1 % 3][i2];
            }

            VectorSubtract(point, origin, point);
            distFromFrustum = DotProduct(point, frust->normal);
            if (distFromFrustum <= 0) {
                break;
            }

            angle = atan2(DotProduct(point, out.normal), distFromFrustum);
            if (angle >= 0) {
                angle = RAD2DEG(angle);
                if (leastfov > angle) {
                    leastfov = angle;
                }
            }
        }

        if (leastfov > 0 && leastfov < 180) {
            RotatePointAroundVector(frust->normal, abouts[i].normal, frust->normal, leastfov);
            VectorNormalize(frust->normal);

            frust->type = PLANE_NON_AXIAL;
            frust->dist = DotProduct(origin, frust->normal);
            SetPlaneSignbits(frust);
        }
    }
}

/*
=================
R_HZM_SkyKeepMap

HZM [sh_drop 2026-12-07] maps whose main view keeps its own 3D skybox when a planar reflection view (water / window
pane, R_RenderView before the main one in RE_RenderScene) ran first in the same scene. r_hzmSkyKeepMaps: space/comma separated world base names, "*" = all,
"" = none (retail: the reflection takes the frame's one sky render and the main view has none).
=================
*/
/*
=================
R_HZM_SkyFogPortalScale

HZM [sh_drop 2026-12-07] r_hzmSkyFogPortalMaps: space/comma separated "world=scale" (scale = the map's $world
skybox_speed). On a listed world a portal-sky view's geometry is distance-fogged with the main view's fog x scale: the
sky camera sits at skyorigin + scale * vieworg, so a sky-room point is scale x as far as the world point it stands for.
Default "t1l1=0.01203 t1l1_sml=0.01203" (maps/t1l1.scr); "" = none (retail: a 3D skybox is never fogged).
=================
*/
float R_HZM_SkyFogPortalScale()
{
    static cvar_t *maps = NULL;
    static int     cachedMod = -1, cachedFrame = -1;
    static float   cached = 0.0f;
    const char    *p;
    char           tok[MAX_QPATH];
    int            n;

    if (!maps) {
        maps = ri.Cvar_Get("r_hzmSkyFogPortalMaps", "t1l1=0.01203 t1l1_sml=0.01203", 0);   // not archived (TRAPS T7)
    }
    if (cachedMod == maps->modificationCount && cachedFrame == tr.frameCount) {
        return cached;
    }
    cachedMod   = maps->modificationCount;
    cachedFrame = tr.frameCount;
    cached      = 0.0f;
    if (!tr.world || !maps->string[0]) {
        return cached;
    }
    p = maps->string;
    while (*p) {
        const char *eq;
        while (*p == ' ' || *p == ',') {
            p++;
        }
        n = 0;
        while (*p && *p != ' ' && *p != ',' && n < MAX_QPATH - 1) {
            tok[n++] = *p++;
        }
        tok[n] = 0;
        eq = strchr(tok, '=');
        if (!eq) {
            continue;
        }
        tok[eq - tok] = 0;
        if (!Q_stricmp(tok, tr.world->baseName)) {
            static cvar_t *live = NULL;
            cached = (float)atof(eq + 1);
            if (cached < 0.0f) {
                cached = 0.0f;
            }
            // [sh_drop item 6] a listed world fogs at the LIVE skybox_speed when cgame publishes it (the room and
            // its speed can change mid-map: t1l1's barn crash); 0 / unset (older cgame) keeps the list value
            if (!live) {
                live = ri.Cvar_Get("r_hzmSkyboxSpeedLive", "0", 0);
            }
            if (cached > 0.0f && live->value > 0.0f) {
                cached = live->value;
            }
            return cached;
        }
    }
    return cached;
}

qboolean R_HZM_SkyKeepMap()
{
    static cvar_t *maps = NULL;
    const char    *p;
    char           tok[MAX_QPATH];
    int            n;

    if (!maps) {
        maps = ri.Cvar_Get("r_hzmSkyKeepMaps", "t1l1 t1l1_sml", 0);   // not archived: the default ships (TRAPS T7)
    }
    if (!tr.world || !maps->string[0]) {
        return qfalse;
    }
    p = maps->string;
    while (*p) {
        while (*p == ' ' || *p == ',') {
            p++;
        }
        n = 0;
        while (*p && *p != ' ' && *p != ',' && n < MAX_QPATH - 1) {
            tok[n++] = *p++;
        }
        tok[n] = 0;
        if (n && (!strcmp(tok, "*") || !Q_stricmp(tok, tr.world->baseName))) {
            return qtrue;
        }
    }
    return qfalse;
}
