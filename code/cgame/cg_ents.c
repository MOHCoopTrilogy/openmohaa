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

// cg_ents.c -- present snapshot entities, happens every single frame

#include "cg_local.h"
#include "cg_radar.h"

/*
==========================================================================

FUNCTIONS CALLED EACH FRAME

==========================================================================
*/

/*
======================
CG_SetEntitySoundPosition
======================
*/
void CG_SetEntitySoundPosition(centity_t *cent)
{
    vec3_t origin;

    if (cent->currentState.solid == SOLID_BMODEL) {
        float *v;
        vec3_t vel;

        v = cgs.inlineModelMidpoints[cent->currentState.modelindex];
        VectorAdd(cent->lerpOrigin, v, origin);

        vel[0] = 0.0;
        vel[1] = 0.0;
        vel[2] = 0.0;

        cgi.S_UpdateEntity(cent->currentState.number, origin, vel, qfalse);
    } else {
        // HZM coop - demo editor: under the free camera the recorded player's gear is heard where it is
        if (cent && cg.snap && cent->currentState.parent == cg.snap->ps.clientNum && !CG_DemoCamActive()) {
            vec3_t origin;
            vec3_t velocity;

            origin[0] = 0;
            origin[1] = 0;
            origin[2] = 0;

            velocity[0] = 0;
            velocity[1] = 0;
            velocity[2] = 0;

            cgi.S_UpdateEntity(cent->currentState.number, origin, velocity, qtrue);
        } else {
            CG_GetOrigin(cent, origin);
            cgi.S_UpdateEntity(cent->currentState.number, origin, cent->currentState.pos.trDelta, qfalse);
        }
    }
}

/*
==================
CG_EntityEffects

Add continuous entity effects, like local entity emission and lighting
==================
*/
void CG_EntityEffects(centity_t *cent)
{
    // initialize with the client colors
    cent->color[0] = cent->client_color[0];
    cent->color[1] = cent->client_color[1];
    cent->color[2] = cent->client_color[2];
    cent->color[3] = cent->client_color[3];

    if (cent->currentState.constantLight != 0xffffff) {
        int      style;
        unsigned cl;
        float    i, r, g, b;

        cl    = cent->currentState.constantLight;
        style = (cl & 255);
        r     = (float)style / 255.0f;
        g     = (float)((cl >> 8) & 255) / 255.0f;
        b     = (float)((cl >> 16) & 255) / 255.0f;
        i     = ((cl >> 24) & 255) * CONSTANTLIGHT_RADIUS_SCALE;
        // HZM coop [standins r8] a converted disc map lights its own projectile with the disc's light (cg_hzm_byofx.c)
        {
            dtiki_t *pByoTiki = cgi.R_Model_GetHandle(cgs.model_draw[cent->currentState.modelindex]);
            float    byoRgb[3], byoRadius;

            if (pByoTiki && CG_HzmByoEntLight(pByoTiki->name, byoRgb, &byoRadius)) {
                r = byoRgb[0];
                g = byoRgb[1];
                b = byoRgb[2];
                i = byoRadius;
            }
        }
        if (cent->currentState.renderfx & RF_LIGHTSTYLE_DLIGHT) {
            float color[4];

            CG_LightStyleColor(style, cg.time, color, qfalse);
            r = color[0];
            g = color[1];
            b = color[2];
            i *= color[3];
        }
        if (i) {
            int flags;

            flags = 0;
            if (cent->currentState.renderfx & RF_LENSFLARE) {
                flags |= lensflare;
            } else if (cent->currentState.renderfx & RF_VIEWLENSFLARE) {
                flags |= viewlensflare;
            }
            if (cent->currentState.renderfx & RF_ADDITIVE_DLIGHT) {
                flags |= additive;
            }
            cgi.R_AddLightToScene(cent->lerpOrigin, i, r, g, b, flags);
        }
        if (r < cent->color[0]) {
            cent->color[0] = r;
        }
        if (g < cent->color[1]) {
            cent->color[1] = g;
        }
        if (b < cent->color[2]) {
            cent->color[2] = b;
        }
    }
}

/*
==================
CG_General
==================
*/
// HZM coop [user 2026-09-04] IS THIS LOOP SOUND SOMEBODY ELSE'S LOCAL SOUND?
//
// loopSoundFlags 1 is LOOPSOUND_FLAG_NO_PAN, which S_OPENAL_AddLoopingSound routes to the
// CHANNEL_FLAG_LOCAL_LISTENER branch (snd_openal_new.cpp:2367, :2508-2520): pan hard-centred, and
// the distance clamp in the else-branch skipped entirely. That is exactly right for the sound of
// your OWN body - a heartbeat, laboured breathing, the shellshock wash - and exactly wrong for
// anyone else's, because loopSound travels in entityState to every client that can see the entity.
// So without this test every player renders every other player's private body sounds at full
// volume, dead centre, at any distance.
//
// They do not merge, either: duplicate loop sounds only share one channel when bCombine is set, and
// bCombine is `VectorCompare(vVelocity, vec_zero) == 0` (:2196) evaluated on a velocity that both
// callers pass as vec3_origin - so it is false for every one of these. Four men glued in the same
// Higgins boat therefore means four heartbeats stacked in each man's head, not one.
//
// NARROW ON PURPOSE - PLAYERS ONLY. Entity::LoopSound (entity.cpp:3348) sets the same flag for any
// entity whose alias sits on CHAN_LOCAL, and those are world objects everybody is meant to hear;
// keying on the flag alone would silence them. `number < cgs.maxclients` is the established "is a
// client entity" test in this codebase (cg_ragdoll.c:2036, :2878).
qboolean CG_LoopSoundIsForeignLocal(const entityState_t *s1)
{
    if (!s1 || !(s1->loopSoundFlags & 1)) {
        return qfalse;
    }
    if (s1->number >= cgs.maxclients) {
        return qfalse; // a world object on CHAN_LOCAL - everyone hears it
    }
    return (s1->number != cg.snap->ps.clientNum) ? qtrue : qfalse;
}

void CG_General(centity_t *cent)
{
    refEntity_t    ent;
    entityState_t *s1;
    int            i;
    vec3_t         vMins, vMaxs, vTmp;

    s1 = &cent->currentState;

    // add loop sound - never another player's private 2D one (CG_LoopSoundIsForeignLocal)
    if (s1->loopSound && !CG_LoopSoundIsForeignLocal(s1)) {
        cgi.S_AddLoopingSound(
            cent->lerpOrigin,
            vec3_origin,
            cgs.sound_precache[s1->loopSound],
            s1->loopSoundVolume,
            s1->loopSoundMinDist,
            s1->loopSoundMaxDist,
            s1->loopSoundPitch,
            s1->loopSoundFlags
        );
    }
    if (cent->tikiLoopSound) {
        cgi.S_AddLoopingSound(
            cent->lerpOrigin,
            vec3_origin,
            cent->tikiLoopSound,
            cent->tikiLoopSoundVolume,
            cent->tikiLoopSoundMinDist,
            cent->tikiLoopSoundMaxDist,
            cent->tikiLoopSoundPitch,
            cent->tikiLoopSoundFlags
        );
    }

    if (s1->renderfx & RF_SKYORIGIN) {
        AnglesToAxis(cent->lerpAngles, cg.sky_axis);
        VectorCopy(cent->lerpOrigin, cg.sky_origin);
    }

    // if set to invisible, skip
    if (!s1->modelindex) {
        return;
    }

    if (s1->renderfx & RF_DONTDRAW) {
        return;
    }

    memset(&ent, 0, sizeof(ent));

    // set frame

    ent.wasframe = s1->wasframe;

    VectorCopy(cent->lerpOrigin, ent.origin);
    VectorCopy(cent->lerpOrigin, ent.oldorigin);

    // set skin
    IntegerToBoundingBox(s1->solid, vMins, vMaxs);
    VectorMA(ent.origin, 0.5f, ent.lightingOrigin, ent.lightingOrigin);
    VectorSubtract(vMins, vMaxs, vTmp);
    ent.radius = VectorLength(vTmp) * 0.5;

    ent.skinNum = s1->skinNum;

    ent.hModel = cgs.model_draw[s1->modelindex];

    // set surfaces
    memcpy(ent.surfaces, s1->surfaces, MAX_MODEL_SURFACES);

    // Modulation based off the color
    for (i = 0; i < 3; i++) {
        ent.shaderRGBA[i] = cent->color[i] * 255;
    }

    // take the alpha from the entity if less than 1, else grab it from the client commands version
    if (s1->alpha < 1) {
        ent.shaderRGBA[3] = s1->alpha * 255;
    } else {
        ent.shaderRGBA[3] = cent->color[3] * 255;
    }

    // convert angles to axis
    AnglesToAxis(cent->lerpAngles, ent.axis);

    // Interpolated state variables
    if (cent->interpolate) {
        ent.scale = s1->scale + cg.frameInterpolation * (cent->nextState.scale - cent->currentState.scale);
    } else {
        ent.scale = s1->scale;
    }
    // set the entity number
    ent.entityNumber = s1->number;

    // copy shader specific data
    ent.shader_data[0] = s1->tag_num;
    ent.shader_data[1] = s1->skinNum;
    ent.renderfx |= s1->renderfx;

    // HZM: a solid brush-model entity (script_object gates/doors/pieces promoted out of the BSP; they are ET_GENERAL)
    // must not be a gl2 sun/depth-shadow caster: the stock static version cast none, and its alpha-tested fence
    // leaves threw thin dark wedge streaks on the snow. Tiki models/players take other paths and keep their shadows.
    if (s1->solid == SOLID_BMODEL) {
        ent.renderfx |= RF_NOSHADOW;
    }

    ent.tiki            = cgi.R_Model_GetHandle(cgs.model_draw[s1->modelindex]);
    ent.frameInfo[0]    = s1->frameInfo[0];
    ent.actionWeight    = 1.0;

    // HZM coop [dismember-72] a severed limb piece (s.surfaces[30] bit 0 = KEEP) is ET_GENERAL - the game sets its
    // model with gi.setmodel, which never promotes it to ET_MODELANIM - so it is drawn HERE, and the dismember-51
    // lighting point and the dismember-66 drawn-terrain lift, written into CG_ModelAnim, never ran for it (probe
    // cu65/cu66: no piece ever reached CG_ModelAnim). Apply both here.
    if (s1->surfaces[30] & 0x01) {
        static cvar_t *pDbg = NULL;
        static int     s_seen[MAX_GENTITIES];
        float          lift = 0;
        qboolean       bLit = qfalse;

        if (s1->origin2[0] != 0 || s1->origin2[1] != 0 || s1->origin2[2] != 0) {
            VectorCopy(s1->origin2, ent.lightingOrigin);
            ent.renderfx |= RF_LIGHTING_ORIGIN;
            bLit = qtrue;
        }
        lift = CG_DrawnTerrainLift(s1, ent.origin);
        if (lift > 0) {
            ent.origin[2] += lift;
            ent.oldorigin[2] += lift;
            ent.lightingOrigin[2] += lift;
        }
        if (!pDbg) {
            pDbg = cgi.Cvar_Get("cg_hzmPieceDbg", "0", 0);
        }
        if (pDbg->integer && s_seen[s1->number] != 1 + cg.time / 3000) {
            s_seen[s1->number] = 1 + cg.time / 3000;
            cgi.Printf("PIECEGEN ent=%d s30=%x lit=%d o2=(%.0f %.0f %.0f) lift=%.1f org=(%.0f %.0f %.0f)\n", s1->number,
                       s1->surfaces[30], bLit, s1->origin2[0], s1->origin2[1], s1->origin2[2], lift, ent.origin[0],
                       ent.origin[1], ent.origin[2]);
        }
    }

    // add to refresh list
    cgi.R_AddRefEntityToScene(&ent, ENTITYNUM_NONE);

    if (ent.tiki) {
        // update any emitter's...
        CG_UpdateEntityEmitters(s1->number, &ent, cent);
    }
}

/*
==================
CG_Speaker

Speaker entities can automatically play sounds
==================
*/
void CG_Speaker(centity_t *cent)
{
    if (!cent->currentState.clientNum) // FIXME: use something other than clientNum...
    {
        return; // not auto triggering
    }

    if (cg.time < cent->miscTime) {
        return;
    }

    // FIXME
    //cgi.S_StartSound (NULL, cent->currentState.number, CHAN_ITEM, cgs.sound_precache[cent->currentState.eventParm] );

    //	ent->s.frame = ent->wait * 10;
    //	ent->s.clientNum = ent->random * 10;
    cent->miscTime = cg.time + cent->currentState.wasframe * 100 + cent->currentState.clientNum * 100 * crandom();
}

/*
===============
CG_Mover
===============
*/
void CG_Mover(centity_t *cent)
{
    refEntity_t    ent;
    entityState_t *s1;

    s1 = &cent->currentState;

    // create the render entity
    memset(&ent, 0, sizeof(ent));
    VectorCopy(cent->lerpOrigin, ent.origin);
    VectorCopy(cent->lerpOrigin, ent.oldorigin);
    AnglesToAxis(cent->lerpAngles, ent.axis);

    ent.renderfx &= ~RF_SHADOW;

    // flicker between two skins (FIXME?)
    ent.skinNum = (cg.time >> 6) & 1;

    // get the model, either as a bmodel or a modelindex
    if (s1->solid == SOLID_BMODEL) {
        ent.hModel = cgs.inlineDrawModel[s1->modelindex];
    } else {
        ent.hModel = cgs.model_draw[s1->modelindex];
    }

    // add to refresh list
    cgi.R_AddRefEntityToScene(&ent, ENTITYNUM_NONE);
}

/*
===============
CG_Beam
===============
*/
void CG_Beam(centity_t *cent)
{
    entityState_t *s1;
    vec3_t         vz = {0, 0, 0}, origin = {0, 0, 0};
    float          modulate[4];
    int            i;

    s1 = &cent->currentState;

    for (i = 0; i < 4; i++) {
        modulate[i] = cent->color[i];
    }

    if (s1->beam_entnum != ENTITYNUM_NONE) {
        refEntity_t *parent;
        parent = cgi.R_GetRenderEntity(s1->beam_entnum);

        if (!parent) {
            cgi.DPrintf("CG_Beam: Could not find parent entity\n");
            return;
        }

        VectorAdd(s1->origin, parent->origin, origin);
    } else {
        VectorCopy(s1->origin, origin);
    }

    CG_CreateBeam(
        origin,                                   // start
        vz,                                       // dir ( auto calculated by using origin2-origin )
        s1->number,                               // owner number
        cgs.model_draw[s1->modelindex],           //hModel
        s1->alpha,                                // alpha
        s1->scale,                                // scale
        s1->skinNum,                              // flags
        0,                                        // length ( auto calculated )
        PKT_TO_BEAM_PARM(s1->surfaces[0]) * 1000, // life
        qfalse,                                   // don't always create the beam, just update it
        s1->origin2,                              // endpoint
        s1->bone_angles[0][0],                    // min offset
        s1->bone_angles[0][1],                    // max offset
        PKT_TO_BEAM_PARM(s1->surfaces[3]),        // overlap
        s1->surfaces[4],                          // subdivisions
        PKT_TO_BEAM_PARM(s1->surfaces[5]) * 1000, // delay
        CG_ConfigString(CS_IMAGES + s1->tag_num), // index for shader configstring
        modulate,                                 // modulate color
        s1->surfaces[6],                          // num sphere beams
        PKT_TO_BEAM_PARM(s1->surfaces[7]),        // sphere radius
        PKT_TO_BEAM_PARM(s1->surfaces[8]),        // toggle delay
        PKT_TO_BEAM_PARM(s1->surfaces[9]),        // end alpha
        s1->renderfx,
        ""
    );
}

void CG_Decal(centity_t *cent)

{
    qhandle_t      shader;
    vec3_t         dir;
    entityState_t *s1;

    s1 = &cent->currentState;

    {
        const char *decalName = CG_ConfigString(CS_IMAGES + s1->tag_num);
        // HZM coop - a "coop_bloodpool" decal (the death blood pool) is PERSISTENT: pass alphaFade=qfalse so
        // the mark system doesn't fade it out after ~10s (it lasts until recycled). All other decals fade.
        qboolean bPersist = (qboolean)(decalName && strstr(decalName, "bloodpool") != NULL);

        // HZM coop [user 2026-11-29] WALL BLOOD - lay a coop_wallblood_* decal ONCE. A Decal edict lives one server
        // frame but CG_AddCEntity runs every client frame it is in the snapshot, so every decal is impact-marked 2-3
        // times (fps-dependent stacking - seen as two GOREPOOL-CL prints per decal). The other decals keep that
        // behaviour (their look was tuned with it); the wall spatter is drawn at the texture's own opacity, and the
        // coop_wallBloodMax count stays one per hit.
        qboolean bWallBlood = (qboolean)(decalName && !Q_stricmpn(decalName, "coop_wallblood_", 15));
        if (bWallBlood) {
            static vec3_t s_wbOrg[MAX_GENTITIES];
            static int    s_wbTime[MAX_GENTITIES];
            int           n = s1->number;

            if (n >= 0 && n < MAX_GENTITIES) {
                if (VectorCompare(s_wbOrg[n], s1->origin) && cg.time >= s_wbTime[n] && cg.time - s_wbTime[n] < 1000) {
                    return;
                }
                VectorCopy(s1->origin, s_wbOrg[n]);
                s_wbTime[n] = cg.time;
            }
        }
        // HZM coop (bug-776) - entityState.scale is *100-packed into 10 bits on the wire, so any radius
        // above 10.23 arrives clamped to 10.23 (this is why the 31-58u blood pool always rendered as an
        // ordinary splat-sized blob). The server (Decal::setRadius) side-channels the exact radius as whole
        // units in surfaces[1] (8-bit netfield); prefer it when set. 0 = old server / tiny decal -> scale.
        float fRadius = (s1->surfaces[1] > 0) ? (float)s1->surfaces[1] : s1->scale;

        // HZM coop (bug-776) - client-side gore evidence, same cvar as the server GOREPOOL prints. Decal
        // entities are rare (blood trails/pools only), so this is quiet in normal play even when enabled.
        {
            static cvar_t *pGoreDbg = NULL;
            if (!pGoreDbg) {
                pGoreDbg = cgi.Cvar_Get("coop_goreDebug", "0", 0);
            }
            if (pGoreDbg->integer) {
                cgi.Printf(
                    "^~^~^ GOREPOOL-CL decal '%s' shader=%d wireScale=%.2f surf1=%d r=%.0f persist=%d at (%.0f %.0f %.0f)\n",
                    decalName ? decalName : "(null)",
                    (int)cgi.R_RegisterShader(decalName),
                    s1->scale,
                    s1->surfaces[1],
                    fRadius,
                    bPersist,
                    s1->origin[0],
                    s1->origin[1],
                    s1->origin[2]
                );
            }
        }

        shader = cgi.R_RegisterShader(decalName);
        ByteToDir(s1->surfaces[0], dir);
        // HZM coop [user 2026-11-29] WALL BLOOD on every map, the own-disc Frontline / EA missions included: their walls
        // are triangle soups (MST_TRIANGLE_SOUP -> SF_TRIANGLES), which renderer_opengl2's R_MarkFragments skips unless
        // r_marksOnTriangleMeshes is set (QA 2026-11-29: no mark of any kind showed on coop_fl_1_1). Raised for this
        // one mark only, so bullet holes and the other blood keep their per-map behaviour. renderer_opengl1 has no
        // triangle-mesh marks at all.
        cvar_t *pTriMarks = NULL;
        // wall blood is stretched along its t axis (the bullet's line on the wall): surfaces[2] = aspect * 32
        float fAspect = (s1->surfaces[2] > 0) /* [dismember-67] the pools and floor blood too */ ? (float)s1->surfaces[2] / 32.0f : 1.0f;
        if (0) { // [C3 wall blood] CG_ImpactMark now tries the wall without triangle meshes first, then with them
            pTriMarks = cgi.Cvar_Get("r_marksOnTriangleMeshes", "0", CVAR_ARCHIVE);
            if (pTriMarks->integer) {
                pTriMarks = NULL; // already on: nothing to raise or restore
            } else {
                cgi.Cvar_Set("r_marksOnTriangleMeshes", "1");
            }
        }
        // [C3, user 2026-12-18 "I want the blood to match all of the other blood we have made"] wall blood is the floor
        // blood now: the same alpha-blended shapes in the same dark wet red, lit like the floor marks (scripts/
        // coop_wallblood.shader). The multiply stain it was vanished on dark rock (g09w) and read browner than the pools.
        // (QA rev 2's lit wall blood glowed on the disc maps: that was a bright red colour; 0.21 0.014 0.009 at full
        // light is still a dark red.)
        // The light is taken 24 u out in front of the wall: at the mark itself the grid blends in cells inside the rock,
        // which are black, and the mark came out black on black (g09w). The floor marks sit in open air already.
        float wbCol[3] = {cent->color[0], cent->color[1], cent->color[2]};
        if (bWallBlood) {
            vec3_t vAir, vL;
            int    k;
            VectorMA(s1->origin, 24.0f, dir, vAir);
            cgi.R_GetLightingForDecal(vL, dir, vAir);
            {
                // and no darker than the floor at the foot of the wall: the pool beside it is lit there (QA gal39w)
                vec3_t vFloor, vL2;
                VectorCopy(vAir, vFloor);
                vFloor[2] -= 40.0f;
                cgi.R_GetLightingForDecal(vL2, dir, vFloor);
                for (k = 0; k < 3; k++) {
                    vL[k] = vL2[k] > vL[k] ? vL2[k] : vL[k];
                }
            }
            wbCol[0] = 0.21f * vL[0] / 255.0f;
            wbCol[1] = 0.014f * vL[1] / 255.0f;
            wbCol[2] = 0.009f * vL[2] / 255.0f;
            for (k = 0; k < 3; k++) {
                wbCol[k] = wbCol[k] > 1.0f ? 1.0f : wbCol[k];
            }
        }
        if (bPersist && s1->surfaces[3] > 0) {
            // [gore109 pools] a spreading pool: once per decal (it is in 2-3 snapshots), grown in cg_marks.c
            static vec3_t s_plOrg[MAX_GENTITIES];
            static int    s_plTime[MAX_GENTITIES];
            int           n = s1->number;
            if (n >= 0 && n < MAX_GENTITIES) {
                if (VectorCompare(s_plOrg[n], s1->origin) && cg.time >= s_plTime[n] && cg.time - s_plTime[n] < 1000) {
                    return;
                }
                VectorCopy(s1->origin, s_plOrg[n]);
                s_plTime[n] = cg.time;
            }
            CG_PoolGrowStart(shader, s1->origin, dir, s1->angles[2], fRadius, fAspect, wbCol, cent->color[3], s1->surfaces[3],
                             s1->surfaces[4], s1->surfaces[5], s1->surfaces[6]);
            return;
        }
        CG_ImpactMark(
            shader,
            s1->origin,
            dir,
            s1->angles[2],
            fRadius,
            fRadius * fAspect,
            wbCol[0],
            wbCol[1],
            wbCol[2],
            cent->color[3],
            bPersist ? qfalse : qtrue,
            qfalse,
            bWallBlood ? qfalse : qtrue, // wall blood: lit above, from the open air in front of the wall
            qfalse,
            0.5f,
            0.5f
        );
        if (pTriMarks) {
            cgi.Cvar_Set("r_marksOnTriangleMeshes", "0");
        }
        // HZM coop [user 2026-11-30] RUNNING WALL BLOOD: game.dll asked for surfaces[3] runs off this spatter, seeded by
        // surfaces[4] (0 from an older server = none); cg_marks.c grows them down the wall
        if (bWallBlood && s1->surfaces[3] > 0) {
            CG_WallBloodRunsStart(
                decalName, s1->origin, dir, s1->angles[2], fRadius, fAspect, s1->surfaces[3], s1->surfaces[4], s1->number
            );
        }
    }
}

/*
===============
CG_Portal
===============
*/
void CG_Portal(centity_t *cent) {}

/*
================
BG_EvaluateTrajectory
================
*/
void BG_EvaluateTrajectory(const trajectory_t *tr, int atTime, const vec3_t base, vec3_t result)
{
    float deltaTime;

    if (atTime > cg_smoothClientsTime->integer + tr->trTime) {
        atTime = cg_smoothClientsTime->integer + tr->trTime;
    }

    deltaTime = (float)(atTime - tr->trTime) / 1000.0;

    result[0] = tr->trDelta[0] * deltaTime + base[0];
    result[1] = tr->trDelta[1] * deltaTime + base[1];
    result[2] = tr->trDelta[2] * deltaTime + base[2];
}

/*
===============
CG_CalcEntityLerpPositions

===============
*/
void CG_CalcEntityLerpPositions(centity_t *cent)
{
    int   i;
    float f;

    f = cg.frameInterpolation;

    if (cent->currentState.eType == ET_PLAYER) {
        if (cent->currentState.number == cg.snap->ps.clientNum) {
            // if the player, take position from prediction
            VectorCopy(cg.predicted_player_state.origin, cent->lerpOrigin);
            for (i = 0; i < 3; i++) {
                cent->lerpAngles[i] = LerpAngle(cent->currentState.angles[i], cent->nextState.angles[i], f);
            }

            return;
        }
    }

    if (cent->currentState.eType != ET_PLAYER || !cg_smoothClients->integer) {
        float quat[4];
        float mat[3][3];

        if (!cent->interpolate) {
            VectorCopy(cent->currentState.angles, cent->lerpAngles);
            VectorCopy(cent->currentState.origin, cent->lerpOrigin);
            return;
        }

        for (i = 0; i < 3; i++) {
            cent->lerpOrigin[i] =
                cent->currentState.origin[i] + f * (cent->nextState.origin[i] - cent->currentState.origin[i]);
        }

        if (!memcmp(cent->currentState.angles, cent->nextState.angles, sizeof(vec3_t))) {
            VectorCopy(cent->currentState.angles, cent->lerpAngles);
        } else {
            // use spherical interpolation using quaternions so that bound objects
            // rotate properly without gimble lock.
            SlerpQuaternion(cent->currentState.quat, cent->nextState.quat, f, quat);
            QuatToMat(quat, mat);
            MatrixToEulerAngles(mat, cent->lerpAngles);
        }
    } else if (cent->interpolate) {
        float quat[4];
        float mat[3][3];

        // if the entity has a valid next state, interpolate a value between the frames
        // unless it is a mover with a known start and stop
        vec3_t current, next;

        // this will linearize a sine or parabolic curve, but it is important
        // to not extrapolate player positions if more recent data is available
        BG_EvaluateTrajectory(&cent->currentState.pos, cg.snap->serverTime, cent->currentState.origin, current);
        BG_EvaluateTrajectory(&cent->nextState.pos, cg.nextSnap->serverTime, cent->nextState.origin, next);

        cent->lerpOrigin[0] = current[0] + f * (next[0] - current[0]);
        cent->lerpOrigin[1] = current[1] + f * (next[1] - current[1]);
        cent->lerpOrigin[2] = current[2] + f * (next[2] - current[2]);

        if (!memcmp(cent->currentState.angles, cent->nextState.angles, sizeof(vec3_t))) {
            VectorCopy(cent->currentState.angles, cent->lerpAngles);
        } else {
            // use spherical interpolation using quaternions so that bound objects
            // rotate properly without gimble lock.
            SlerpQuaternion(cent->currentState.quat, cent->nextState.quat, f, quat);
            QuatToMat(quat, mat);
            MatrixToEulerAngles(mat, cent->lerpAngles);
        }
    } else {
        // just use the current frame and evaluate as best we can
        BG_EvaluateTrajectory(&cent->currentState.pos, cg.time, cent->currentState.origin, cent->lerpOrigin);
        VectorCopy(cent->currentState.angles, cent->lerpAngles);
    }
}

/*
===============
CG_AddCEntity

===============
*/
void CG_AddCEntity(centity_t *cent)
{
    // event-only entities will have been dealt with already
    if (cent->currentState.eType >= ET_EVENTS) {
        return;
    }

    // calculate the current origin
    CG_CalcEntityLerpPositions(cent);

    // add automatic effects
    CG_EntityEffects(cent);

    CG_SetEntitySoundPosition(cent);

    switch (cent->currentState.eType) {
    default:
        cgi.Error(ERR_DROP, "Bad entity type: %i\n", cent->currentState.eType);
        break;
        // intentional fallthrough
    case ET_MODELANIM_SKEL:
    case ET_MODELANIM:
        CG_Splash(cent);
        CG_ModelAnim(cent, qfalse);
        break;
    case ET_VEHICLE:
        CG_Vehicle(cent);
        CG_Splash(cent);
        CG_ModelAnim(cent, qtrue);
        break;
    case ET_PLAYER:
        CG_Player(cent);
		CG_Splash(cent);
		CG_ModelAnim(cent, qfalse);
        CG_UpdateRadarClient(cent);
        break;
    case ET_ITEM:
        CG_ModelAnim(cent, qfalse);
        break;
    case ET_GENERAL:
        CG_General(cent);
        break;
    case ET_MOVER:
        CG_Mover(cent);
        break;
    case ET_BEAM:
        CG_Beam(cent);
        break;
    case ET_MULTIBEAM: // skip
        break;
    case ET_PORTAL:
        CG_Portal(cent);
        break;
    case ET_RAIN:
        CG_Rain(cent);
        break;
    case ET_DECAL:
        CG_Decal(cent);
        break;
    case ET_EMITTER:
        CG_Emitter(cent);
        break;
    case ET_ROPE: // skip
        CG_Rope(cent);
        break;
    case ET_EXEC_COMMANDS:
        CG_ModelAnim(cent, qfalse);
        break;
    }
}

/*
===============
CG_AddPacketEntities

===============
*/
void CG_AddPacketEntities(void)
{
    int        num;
    centity_t *cent;
    int        child, parent;
    qboolean   processed[MAX_GENTITIES]; // HZM 07-20 (bug-935): was MAX_ENTITIES (the RENDERER per-frame cap = 1023!) but indexed by GENTITY numbers up to 2047 - stack /GS overrun on any visible entity >= 1023 after the 2048-entity op
    int        i;

    // the auto-rotating items will all have the same axis
    cg.autoAngles[0] = 0;
    cg.autoAngles[1] = (cg.time & 2047) * 360 / 2048.0;
    cg.autoAngles[2] = 0;

    cg.autoAnglesSlow[0] = 0;
    cg.autoAnglesSlow[1] = (cg.time & 4095) * 360 / 4096.0f;
    cg.autoAnglesSlow[2] = 0;

    cg.autoAnglesFast[0] = 0;
    cg.autoAnglesFast[1] = (cg.time & 1023) * 360 / 1024.0f;
    cg.autoAnglesFast[2] = 0;

    AnglesToAxis(cg.autoAngles, cg.autoAxis);
    AnglesToAxis(cg.autoAnglesSlow, cg.autoAxisSlow);
    AnglesToAxis(cg.autoAnglesFast, cg.autoAxisFast);

    for (i = 0; i < MAX_GENTITIES; i++) { // HZM bug-935: match the processed[] size
        processed[i] = qtrue;
    }

    for (num = 0; num < cg.snap->numEntities; ++num) {
        processed[cg.snap->entities[num].number] = qfalse;
    }

    // add each entity sent over by the server
    for (num = 0; num < cg.snap->numEntities; num++) {
        child = cg.snap->entities[num].number;
        cent  = &cg_entities[child];
        // add the parent first
        // so attachments are consistent
        for (parent = cent->currentState.parent; parent != ENTITYNUM_NONE && !processed[parent];
             parent = cg_entities[parent].currentState.parent) {
            processed[parent] = qtrue;
            CG_AddCEntity(&cg_entities[parent]);
        }

        if (!processed[child]) {
            // now add the children if not processed
            processed[child] = qtrue;
            CG_AddCEntity(cent);
        }
    }

    // Add in the multibeams at the end
    for (num = 0; num < cg.snap->numEntities; num++) {
        cent = &cg_entities[cg.snap->entities[num].number];
        if (cent->currentState.eType == ET_MULTIBEAM) {
            CG_MultiBeam(cent);
        }
    }

    /* HZM coop [user 2026-08-22, bug-2049] SIXTH PATH. The gun kept vanishing with NOTHING logged
       after four probes had been added for it - not the surface hides, not RF_DONTDRAW /
       bCoopHideDraw, not CG_ModelAnim's parent-miss (measured at zero under developer 2), not
       snapshot overflow (limits matched, warning never fired).
       Everything below CG_ModelAnim was instrumented; the gap was ABOVE it. This loop only ever
       walks cg.snap->entities, and the dispatch is a switch on eType - so if the local player's
       entity is absent from the snapshot for a frame, or its eType is not one of the four cases
       that call CG_ModelAnim, the viewmodel is simply never submitted and no probe downstream can
       possibly see it. Edge-triggered, so a normal session prints nothing. */
    {
        static cvar_t *s_pGV     = NULL;
        static int     s_iLastOK = -1;
        int            iSeen = 0, iType = -1, i;

        if (!s_pGV) { s_pGV = cgi.Cvar_Get("coop_gunVisTrace", "0", CVAR_ARCHIVE); }
        if (s_pGV->integer && cg.snap) {
            for (i = 0; i < cg.snap->numEntities; i++) {
                if (cg.snap->entities[i].number == cg.snap->ps.clientNum) {
                    iSeen = 1;
                    iType = cg.snap->entities[i].eType;
                    break;
                }
            }
            if (s_iLastOK != iSeen) {
                s_iLastOK = iSeen;
                cgi.Printf("^~^~^ GUNVIS t=%d %s eType=%d nEnts=%d clientNum=%d\n",
                           cg.time, iSeen ? "SELF-IN-SNAP" : "SELF-MISSING-FROM-SNAP",
                           iType, cg.snap->numEntities, cg.snap->ps.clientNum);
            }
        }
    }

    // HZM coop - global dynamic precipitation (brush-less, sky-gated). No-op unless coop_dynRainGlobal is set
    // by the weather script + rain density is > 0. Renders once per frame around the player.
    CG_RainGlobal();
}

void CG_GetOrigin(centity_t *cent, vec3_t origin)
{
    if (cent->currentState.parent == ENTITYNUM_NONE) {
        VectorCopy(cent->lerpOrigin, origin);
    } else {
        int i;
        orientation_t or ;
        refEntity_t *parent;

        // HZM coop [bug-14058] the client closed here (0xc0000005): CG_General puts an entity into the scene also when its
        // model is not known yet - the snapshot can come before the configstring with the model's name while many
        // commands wait (a new player's first promotion) - and something attached to it asked for a tag of no model.
        // Without a parent that has a model the entity is heard where it is itself (it used to stay uninitialised).
        VectorCopy(cent->lerpOrigin, origin);

        parent = cgi.R_GetRenderEntity(cent->currentState.parent);

        if (!parent) {
            return;
        }

        if (!parent->tiki) {
            static int s_told = 0;

            if (s_told < 16) {
                const entityState_t *ps = &cg_entities[cent->currentState.parent].currentState;

                s_told++;
                cgi.Printf(
                    "^~^~^ NOMODEL ent=%d type=%d model=%d \"%s\" on parent=%d type=%d solid=%d model=%d \"%s\" handle=%d\n",
                    cent->currentState.number, cent->currentState.eType, cent->currentState.modelindex,
                    CG_ConfigString(CS_MODELS + cent->currentState.modelindex), ps->number, ps->eType, ps->solid,
                    ps->modelindex, ps->solid == SOLID_BMODEL ? "brush" : CG_ConfigString(CS_MODELS + ps->modelindex),
                    parent->hModel);
            }
            return;
        }

        or = cgi.TIKI_Orientation(parent, cent->currentState.tag_num);

        VectorCopy(parent->origin, origin);

        for (i = 0; i < 3; i++) {
            VectorMA(origin, or.origin[i], parent->axis[i], origin);
        }
    }
}
