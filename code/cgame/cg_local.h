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

// DESCRIPTION:
// The entire cgame module is unloaded and reloaded on each level change,
// so there is NO persistant data between levels on the client side.
// If you absolutely need something stored, it can either be kept
// by the server in the server stored userinfos, or stashed in a cvar.

#pragma once

#include "q_shared.h"
#include "tr_types.h"
#include "../fgame/bg_public.h"
#include "cm_public.h"
#include "cg_public.h"

#ifdef __cplusplus
class MemArchiver;

extern "C" {
#endif

    typedef struct {
        int   anim;
        int   frame;
        int   oldanim;
        int   oldframe;
        int   starttime;
        float framelerp;
    } lerpstate_t;

    typedef struct {
        lerpstate_t base;

        // crossblend variables
        lerpstate_t crossblend;
        int         crossblend_totaltime;
        float       crossblend_lerp;

        // global variables
        int      numframes;
        int      time_per_frame;
        qboolean driven;

        // non-driven variables
        int next_evaluate_time;

        // driven variables
        int    last_driven_time;
        vec3_t last_origin;
        vec3_t frame_delta;      // normalized frame delta
        float  frame_distance;   // float distance till next frame
        float  current_distance; // current distance traveled

        // command variables
        qboolean has_commands;
        int      last_cmd_frame;
        int      last_cmd_anim;
        int      last_cmd_time;
    } animstate_t;

    //=================================================

#define CF_UPDATESWIPE        0x0000001
#define CF_COMMANDS_PROCESSED 0x0000002

    // centity_t have a direct corespondence with gentity_t in the game, but
    // not all of the gentity_t will be communicated to the client
    typedef struct centity_s {
        entityState_t currentState; // from cg.frame
        entityState_t nextState;    // from cg.nextFrame, if available
        qboolean      teleported;   // true if the entity was just teleported
        qboolean      interpolate;  // true if next is valid to interpolate to
        qboolean      currentValid; // true if cg.frame holds this entity

        int miscTime;
        int snapShotTime;

        int    errorTime; // decay the error from this time
        vec3_t errorOrigin;
        vec3_t errorAngles;

        qboolean extrapolated; // false if origin / angles is an interpolation
        vec3_t   rawOrigin;
        vec3_t   rawAngles;

        vec3_t beamEnd;

        // exact interpolated position of entity on this frame
        vec3_t lerpOrigin;
        vec3_t lerpAngles;

        sfxHandle_t tikiLoopSound;
        float       tikiLoopSoundVolume;
        float       tikiLoopSoundMinDist;
        float       tikiLoopSoundMaxDist;
        float       tikiLoopSoundPitch;
        int         tikiLoopSoundFlags;

        float color[4];
        float client_color[4]; // the color set by client commands
        int   clientFlags;

        int splash_last_spawn_time;
        int splash_still_count;

        quat_t   bone_quat[NUM_BONE_CONTROLLERS];
        float    animLastTimes[MAX_FRAMEINFOS];
        int      animLast[MAX_FRAMEINFOS];
        int      animLastWeight;
        int      usageIndexLast;
        qboolean bFootOnGround_Right;
        qboolean bFootOnGround_Left;
        int      iNextLandTime;
    } centity_t;

    //======================================================================

    // local entities are created as a result of events or predicted actions,
    // and live independantly from all server transmitted entities

#define MAX_VERTS_ON_POLY 8
#define MAX_MARK_POLYS    64
#define MAX_TREAD_MARKS   16

    typedef struct markPoly_s {
        struct markPoly_s* nextPoly;
        int numVerts;
        polyVert_t verts[MAX_VERTS_ON_POLY];
        int iIndex;
    } markPoly_t;

    typedef struct markObj_s {
        struct markObj_s* prevMark;
        struct markObj_s* nextMark;
        int time;
        int lastVisTime;
        int leafnum;
        vec3_t pos;
        float radius;
        int markShader;
        int alphaFade;
        int fadein;
        int killTime; // HZM fx_1025: scorch marks over the cap get a kill time and fade out from it (0 = not culled)
        markPoly_t* markPolys;
    } markObj_t;

#define MAX_CUSTOM_SOUNDS 32

    typedef struct {
        int  team;
        char name[64];
        char finOff[28]; // [bug-14037] guns whose finish emblem this player took off (hex, HZE_FinishGunIndex order)
    } clientInfo_t;

    typedef struct cobjective_s {
        char text[MAX_STRING_CHARS];
        int  flags;
        vec3_t   loc;    // HZM coop - top compass bar: configstring "loc" (STALE on set_objective_pos maps)
        qboolean hasLoc; // HZM coop - top compass bar: loc parsed and non-zero
    } cobjective_t;

    // HZM coop [user 2026-09-13] top compass bar: a raw copy of every radar packet, taken in
    // CG_ReadNonPVSClient BEFORE the stock validity test that drops teammates whose last-seen state was not solid
    typedef struct {
        int      time;      // cg.time of the newest packet, 0 = never
        float    origin[2]; // world XY (CL_ReadNonPVSClient already added the local origin)
        float    yaw;
        qboolean clamped;   // the delta sat on the com_radar_range rim: direction only, no distance
    } compassMate_t;

#define MAX_RAIN_SHADERS 16

    typedef struct crain_s {
        float density;
        float speed;
        int   speed_vary;
        int   slant;
        float length;
        float min_dist;
        float width;
        char  shader[MAX_RAIN_SHADERS][MAX_STRING_CHARS];
        char  currentShader[MAX_STRING_CHARS];
        int   numshaders;
    } crain_t;

    //======================================================================

    // all cg.stepTime, cg.duckTime, cg.landTime, etc are set to cg.time when the action
    // occurs, and they will have visible effects for #define STEP_TIME or whatever msec after

    typedef struct {
        int clientFrame; // incremented each frame
        int clientNum;

        qboolean demoPlayback;
        qboolean levelShot; // taking a level menu screenshot

        // there are only one or two snapshot_t that are relevent at a time
        int         latestSnapshotNum;  // the number of snapshots the client system has received
        int         latestSnapshotTime; // the time from latestSnapshotNum, so we don't need to read the snapshot yet
        snapshot_t *snap;               // cg.snap->serverTime <= cg.time
        snapshot_t *nextSnap;           // cg.nextSnap->serverTime > cg.time, or NULL
        snapshot_t  activeSnapshots[2];

        float
            frameInterpolation; // (float)( cg.time - cg.frame->serverTime ) / (cg.nextFrame->serverTime - cg.frame->serverTime)

        qboolean thisFrameTeleport;
        qboolean nextFrameTeleport;
        qboolean nextFrameCameraCut;

        int frametime; // cg.time - cg.oldTime

        int time; // this is the time value that the client
        // is rendering at.

        int physicsTime; // either cg.snap->time or cg.nextSnap->time

        qboolean renderingThirdPerson; // during deaths, chasecams, etc

        // prediction state
        qboolean      hyperspace; // true if prediction has hit a trigger_teleport
        playerState_t predicted_player_state;
        qboolean      validPPS; // clear until the first call to CG_PredictPlayerState
        int           predictedErrorTime;
        vec3_t        predictedError;

        // input state sent to server
        int iWeaponCommand;
        int iWeaponCommandSend;

        // auto rotating items
        vec3_t autoAngles;
        vec3_t autoAxis[3];
        vec3_t autoAnglesSlow;
        vec3_t autoAxisSlow[3];
        vec3_t autoAnglesFast;
        vec3_t autoAxisFast[3];

        // view rendering
        refdef_t refdef;
        vec3_t   playerHeadPos;     // position of the players head
        vec3_t   refdefViewAngles;  // will be converted to refdef.viewaxis
        vec3_t   currentViewPos;    // current position of the camera
        vec3_t   currentViewAngles; // current angles of the camera

        float    fRefFovXSin;
        float    fRefFovXCos;
        float    fRefFovYSin;
        float    fRefFovYCos;
        float    fCurrentViewHeight;
        float    fCurrentViewBobPhase;
        float    fCurrentViewBobAmp;

        // player model
        dtiki_t  *pLastPlayerWorldModel;
        dtiki_t  *pPlayerFPSModel;
        qhandle_t hPlayerFPSModelHandle;
        qboolean  bFPSModelLastFrame;
        qboolean  bFPSOnGround;
        dtiki_t  *pAlliedPlayerModel;
        qhandle_t hAlliedPlayerModelHandle;
        dtiki_t  *pAxisPlayerModel;
        qhandle_t hAxisPlayerModelHandle;
        qboolean  serverAlliedModelValid;
        qboolean  serverAxisModelValid;

        // view eyes
        vec3_t vOffsetViewAngles;
        vec3_t vLastHeadAngles;
        vec3_t vLastViewAngles;
        vec3_t vEyeOffsetMax;
        float  fEyeOffsetFrac;

        float  SoundOrg[3];  // position from where sound should be played
        vec3_t SoundAxis[3]; // axis from where sound should be played

        vec3_t camera_origin; // lerped camera_origin
        vec3_t camera_angles; // lerped camera_angles
        float  camera_fov;    // lerped camera_fov

        // zoom key
        float zoomSensitivity;

        // information screen text during loading
        qboolean bIntermissionDisplay;

        // scoreboard
        int      scoresRequestTime;
        qboolean showScores;
        char     scoresMenuName[MAX_STRING_TOKENS];
        int      iInstaMessageMenu;

        // centerprinting
        int  centerPrintTime;
        int  centerPrintCharWidth;
        int  centerPrintY;
        char centerPrint[1024];
        int  centerPrintLines;

        // gameplay
        int matchStartTime;

        // development tool
        refEntity_t testModelEntity;
        char        testModelName[MAX_QPATH];
        qboolean    testGun;

        // farplane parameters
        float    farplane_distance;
        float    farplane_bias;
        vec3_t   farplane_color;
        qboolean farplane_cull;
        float    skyboxFarplane;
        qboolean renderTerrain;
        float    farclipOverride;
        vec3_t   farplaneColorOverride;

        // portal sky parameters
        qboolean sky_portal;
        float    sky_alpha;
        vec3_t   sky_origin;
        vec3_t   sky_axis[3]; // rotation vectors
        float    skyboxSpeed;

        // weapon viewkick recoil
        float viewkick[2];
        float viewkickRecenter;
        float viewkickMinDecay;
        float viewkickMaxDecay;

        // objectives
        cobjective_t Objectives[20];
        float        ObjectivesAlphaTime;
        float        ObjectivesBaseAlpha;
        float        ObjectivesDesiredAlpha;
        float        ObjectivesCurrentAlpha;
        int          ObjectivesCurrentIndex;

        // misc
        crain_t      rain;
		clientInfo_t clientinfo[MAX_CLIENTS];
		radarClient_t radars[MAX_CLIENTS];
		qhandle_t radarShaders[5]; // HZM coop [squad commands] 2-4: squadmate stars (live / down / dead) on the round compass
		compassMate_t compassMates[MAX_CLIENTS]; // HZM coop - top compass bar: raw radar capture (cg_radar.cpp)
    } cg_t;

    typedef struct {
        qhandle_t     backTileShader;
        qhandle_t     lagometerShader;
        qhandle_t     shadowMarkShader;
        qhandle_t     footShadowMarkShader;
        qhandle_t     wakeMarkShader;
        qhandle_t     pausedShader;
        qhandle_t     levelExitShader;
        qhandle_t     zoomOverlayShader;
        qhandle_t     kar98TopOverlayShader;
        qhandle_t     kar98BottomOverlayShader;
        qhandle_t     binocularsOverlayShader;
        fontheader_t *hudDrawFont;
        fontheader_t *attackerFont;
        fontheader_t *objectiveFont;
        qboolean      hudFontsLoaded; // HZM coop [bug-14051] set by CG_PrepRefresh; CG_Draw2D draws nothing before that
        qhandle_t     objectivesBackShader;
        qhandle_t     checkedBoxShader;
        qhandle_t     uncheckedBoxShader;
    } media_t;

    // The client game static (cgs) structure hold everything
    // loaded or calculated from the gamestate.  It will NOT
    // be cleared when a tournement restart is done, allowing
    // all clients to begin playing instantly
    typedef struct {
        gameState_t gameState;    // gamestate from server
        glconfig_t  glconfig;     // rendering configuration
        float       screenXScale; // derived from glconfig
        float       screenYScale;
        float       screenXBias;
        vec2_t      uiHiResScale;

        int serverCommandSequence; // reliable command stream counter
        int processedSnapshotNum;  // the number of snapshots cgame has requested

        qboolean localServer;    // detected on startup by checking sv_running
        int      levelStartTime; // time that game was started

        // parsed from serverinfo
        int        matchEndTime;
        int        serverLagTime;
        gametype_t gametype;
        int        dmflags;
        int        teamflags;
        int        fraglimit;
        int        timelimit;
        int        maxclients;
        // HZM MP - HARDCORE modifier (user 2026-09-14). Parsed from the serverinfo key g_mpHardcore
        // (registered CVAR_SERVERINFO in fgame/gamecvars.cpp; set 1/0 only by the MP hardcore script on
        // an MP server). 0 in every coop session, so gating the crosshair/stamina hides on it is
        // structurally coop-safe; CG_MpHardcoreActive() adds a coop_isCoopSession backstop as well.
        int        mpHardcore;
        // HZM MP - host "realism" toggles bitmask (MPREALISM_* in q_shared.h). Parsed from the serverinfo
        // key g_mpRealismOff (registered CVAR_SERVERINFO|CVAR_ROM in fgame/gamecvars.cpp; set 1/0 only by
        // the MP realism script on an MP server). 0 in every coop session, so forcing first person /
        // dropping the ADS view on its bits is structurally coop-safe; CG_MpRealismOffActive() adds a
        // coop_isCoopSession backstop as well. A listen host reads THIS serverinfo copy, never cgi.Cvar_Get.
        int        mpRealismOff;
        // HZM coop - HARDCORE host rule (user 2026-09-25). Serverinfo key g_coopHardcore (fgame/gamecvars.cpp,
        // CVAR_SERVERINFO|CVAR_ROM), written 0/1 only by coop hardcore.scr and zeroed on every map by the server.
        int        coopHardcore;
        int        cinematic;
        int        mapChecksum;
        qboolean   useMapChecksum;
        char       mapname[MAX_QPATH];

        //
        // vote
        //
        int voteTime;
        int numVotesYes;
        int numVotesNo;
        int numUndecidedVotes;
        qboolean voteRefreshed;
        char voteString[1024];

        //
        // locally derived information from gamestate
        //
        qhandle_t   model_draw[MAX_MODELS];
        sfxHandle_t sound_precache[MAX_SOUNDS];
        int         numInlineModels;
        qhandle_t   inlineDrawModel[MAX_MODELS];
        vec3_t      inlineModelMidpoints[MAX_MODELS];

        media_t media;
    } cgs_t;

    //==============================================================================

    extern cvar_t *paused;
    extern cvar_t *developer;

    extern cgs_t              cgs;
    extern cg_t               cg;
    extern clientGameImport_t cgi;
    extern target_game_e      cg_target_game;
    extern int                cg_protocol;
    extern centity_t          cg_entities[MAX_GENTITIES];
    extern markPoly_t         *cg_markPolys;

    extern cvar_t *cg_animSpeed;
    extern cvar_t *cg_debugAnim;
    extern cvar_t *cg_debugAnimWatch;
    extern cvar_t *cg_errorDecay;
    extern cvar_t *cg_nopredict;
    extern cvar_t *cg_showmiss;
    extern cvar_t *cg_addMarks;
    extern cvar_t *cg_maxMarks;
    extern cvar_t *cg_viewsize;
    extern cvar_t *cg_3rd_person;
    extern cvar_t *cg_drawviewmodel;
    extern cvar_t *cg_synchronousClients;
    extern cvar_t *cg_stereoSeparation;
    extern cvar_t *cg_stats;
    extern cvar_t *cg_lagometer;
    extern cvar_t *r_lerpmodels;
    extern cvar_t *cg_cameraheight;
    extern cvar_t *cg_cameradist;
    extern cvar_t *cg_camerasideoffset; // HZM coop - third-person right-shoulder offset
    extern cvar_t *cg_cameraverticaldisplacement;
    extern cvar_t *cg_camerascale;
    extern cvar_t *cg_shadows;
    extern cvar_t *cg_hidetempmodels;
    extern cvar_t *cg_traceinfo;
    extern cvar_t *cg_debugFootsteps;
    extern cvar_t *cg_smoothClients;
    extern cvar_t *cg_smoothClientsTime;
    extern cvar_t *pmove_fixed;
    extern cvar_t *pmove_msec;
    extern cvar_t *cg_pmove_msec;
    extern cvar_t *dm_playermodel;
    extern cvar_t *dm_playergermanmodel;
    extern cvar_t *cg_forceModel;
    extern cvar_t *cg_animationviewmodel;
    extern cvar_t *cg_hitmessages;
    extern cvar_t *cg_acidtrip;
    extern cvar_t *cg_hud;
    extern cvar_t *cg_huddraw_force;
    extern cvar_t *cg_drawsvlag;
    extern cvar_t *cg_crosshair;
    extern cvar_t *cg_crosshair_friend;
    extern cvar_t *ui_crosshair;
    extern cvar_t *vm_offset_max;
    extern cvar_t *vm_offset_speed;
    extern cvar_t *vm_sway_front;
    extern cvar_t *vm_sway_side;
    extern cvar_t *vm_sway_up;
    extern cvar_t *vm_offset_air_front;
    extern cvar_t *vm_offset_air_side;
    extern cvar_t *vm_offset_air_up;
    extern cvar_t *vm_offset_crouch_front;
    extern cvar_t *vm_offset_crouch_side;
    extern cvar_t *vm_offset_crouch_up;
    extern cvar_t *vm_offset_rocketcrouch_front;
    extern cvar_t *vm_offset_rocketcrouch_side;
    extern cvar_t *vm_offset_rocketcrouch_up;
    extern cvar_t *vm_offset_shotguncrouch_front;
    extern cvar_t *vm_offset_shotguncrouch_side;
    extern cvar_t *vm_offset_shotguncrouch_up;
    extern cvar_t *vm_offset_vel_base;
    extern cvar_t *vm_offset_vel_front;
    extern cvar_t *vm_offset_vel_side;
    extern cvar_t *vm_offset_vel_up;
    extern cvar_t *vm_offset_upvel;
    extern cvar_t *vm_lean_lower;
    extern cvar_t *voiceChat;
    extern cvar_t *cg_shadowscount;
    extern cvar_t *cg_shadowdebug;
    extern cvar_t *ui_timemessage;

    //
    // Added in OPM
    //
    extern cvar_t *cg_fov;
    extern cvar_t *cg_cheats;
    extern cvar_t *cg_adsZoom; // HZM coop - ADS view-fov multiplier (RMB held)
    extern cvar_t *cg_adsGunZoom; // HZM coop - how much the view weapon zooms with the world in ADS (0..1)
    extern cvar_t *cg_adsPitch; // HZM coop - ADS iron-sight pitch (deg) to align rear aperture with front sight
    extern cvar_t *cg_adsYaw; // HZM coop - ADS iron-sight yaw (deg) to angle the gun left/right
    extern cvar_t *cg_adsRoll; // HZM coop - ADS iron-sight roll (deg) to un-tilt the gun (standing)
    extern cvar_t *cg_adsCrouchPitch; // HZM coop - ADS extra pitch while crouched
    extern cvar_t *cg_adsCrouchYaw; // HZM coop - ADS extra yaw while crouched
    extern cvar_t *cg_adsCrouchRoll; // HZM coop - ADS extra roll while crouched
    extern cvar_t *cg_adsShiftX; // HZM coop - ADS standing horizontal screen shift (hands+gun)
    extern cvar_t *cg_adsShiftY; // HZM coop - ADS standing vertical screen shift (hands+gun)
    extern cvar_t *cg_adsCrouchShiftX; // HZM coop - ADS extra horizontal screen shift while crouched
    extern cvar_t *cg_adsCrouchShiftY; // HZM coop - ADS extra vertical screen shift while crouched
    extern cvar_t *cg_adsTune; // HZM coop - ADS tuning workbench (reticle + readout + live-dial held gun)
    extern cvar_t *cg_adsMode; // HZM coop - ADS workbench active param (0 pitch / 1 yaw / 2 shift / 3 roll)
    // HZM coop - baked per-gun ADS sight tune (standing values + crouch EXTRA added on top). The table
    // (s_adsGunTune) lives in cg_modelanim.c; cg_modelanim applies pitch/yaw/roll, cg_view the screen shift.
    typedef struct {
        const char *name;
        float sPitch, sYaw, sRoll, sShiftX, sShiftY;   // standing (absolute)
        float cPitch, cYaw, cRoll, cShiftX, cShiftY;   // crouch EXTRA (added on top of standing)
    } adsGunTune_t;
    // [user 2026-08-17] "<Base Gun> (<Finish>)" -> "<Base Gun>". Used by both the ADS tune
// lookup and the first-person prefix so a skin inherits its base gun's behaviour.
qboolean CoopStripSkinSuffix(const char *in, char *out, int outSize);

const adsGunTune_t *CG_FindAdsTune(const char *wpn);
    // HZM coop [discguns] data-driven sight rows of the bring-your-own-disc gun variants (cg_modelanim.c)
    const void  *CG_AdsByoSight(const char *tiki, const char *name, qboolean scopeHeld);
    const char  *CG_AdsByoAlias(const char *tiki, const char *name);
    qboolean     CG_AdsByoFpModel(refEntity_t *model); // [flgerguns 2026-12-22] fpmodel rows
    qboolean     CG_AdsByoTwin(const char *a, const char *b);
    qboolean     CG_AdsByoIsScope(const void *s);
    const char  *CG_AdsByoBaseName(const char *name);
    extern cvar_t *cg_adsUp;      // HZM coop - ADS weapon raise (units)
    extern cvar_t *cg_adsForward; // HZM coop - ADS weapon forward/back (units)
    extern cvar_t *cg_adsRight;   // HZM coop - ADS weapon right/left (units)

    //
    // cg_main.c
    //
    qboolean    CG_UseLargeLightmaps(const char* mapName);
    void        CG_ProcessConfigString(int num, qboolean modelOnly);
    const char *CG_ConfigString(int index);
    void        CG_AddToTeamChat(const char *str);
    void        CG_NewClientinfo(int clientNum);
    sfxHandle_t CG_CustomSound(int entityNum, const char *soundName);
    int         CG_CrosshairPlayer(void);
    int         CG_LastAttacker(void);
    void        CG_Init(clientGameImport_t *imported, int serverMessageNum, int serverCommandSequence, int clientNum);
    void        CG_Shutdown(void);

    // HZM coop [bug-3903] progression follows the player - cg_coopsync.c
    void CG_CoopSync_Init(void);
    void CG_CoopSync_Command(void);
    void CG_CoopSync_Shutdown(void);
    void CG_CoopSync_Frame(void);
    void        CG_ServerRestarted(void);
    void        CG_ParseFogInfo(const char *str);

    //
    // cg_modelanim.cpp
    //
    void CG_ProcessPlayerModel();
    void CG_ServerModelLoaded(const char* name, qhandle_t handle);
    void CG_ServerModelUnloaded(qhandle_t handle);
    // HZM coop - ragdoll Phase 0 (cg_ragdoll.c)
    void CG_RagdollTransition(centity_t *cent);
    void CG_RagdollFrame(void);
    // post-death impacts: dir NULL/zero = radial (explosion), else the inward impact normal
    void CG_RagdollImpulse(const vec3_t pos, const vec3_t dir, float force, float radius, int limpMs);
    void CG_ModelAnim(centity_t *cent, qboolean bDoShaderTime);
    float CG_DrawnTerrainLift(const entityState_t *s1, const vec3_t origin); // HZM [dismember-66/72]
    // HZM [omahawater 2026-12-22] the Omaha swell as real height, and the ride on it (cg_view.c)
    qboolean CG_HzmSwellOn(qboolean *ride);
    float    CG_HzmSwellEta(float x, float y);
    qboolean CG_HzmSwellLiftPoint(vec3_t p); // a still-water surface point onto the drawn surface; qtrue = it is one
    qboolean CG_HzmSwellOver(const vec3_t p); // over the drawn sea (qfalse when no swell is drawn)
    const void *CG_HzmSwellSheet(float *K);  // the hzmSwellSheet_t (hzm_swell.h) and the height scale; valid while CG_HzmSwellOn
    // HZM [omahawater 2026-12-22] hulls and light things in the swell, drawn only (cg_hzmfloat.c)
    int      CG_HzmFloatPose(centity_t *cent, refEntity_t *model);
    float    CG_HzmBodySurge(float x, float y, float d);
    qboolean CG_HzmInHull(const vec3_t p);
    void     CG_HzmSurfStrikes(void);
    float    CG_HzmSwellRide(int num, const vec3_t feet, qboolean can, float headZ);
    extern float cg_hzmOwnLift;
    // HZM coop [user 2026-09-04] true for another player's 2D "local" loop sound, which
    // this client must not emit. Defined in cg_ents.c.
    qboolean CG_LoopSoundIsForeignLocal(const entityState_t *s1);
    void CG_AttachEntity(
        refEntity_t *entity, refEntity_t *parent, dtiki_t *tiki, int tagnum, qboolean use_angles, vec3_t attach_offset
    );

    //
    // cg_commands.cpp
    //
    void     CG_Event(centity_t *cent);
    void     CG_UpdateEntityEmitters(int entnum, refEntity_t *ent, centity_t *cent);
    void     CG_RemoveClientEntity(int number, dtiki_t *tiki, centity_t *cent);
    void     CG_UpdateTestEmitter(void);
    void     CG_InitializeCommandManager(void);
    void     CG_ProcessInitCommands(dtiki_t *tiki, refEntity_t *ent);
    void     CG_ProcessCacheInitCommands(dtiki_t *tiki);
    void     CG_EndTiki(dtiki_t *tiki);
    qboolean CG_Command_ProcessFile(const char *filename, qboolean quiet, dtiki_t *curTiki);
    void     CG_RestartCommandManager();
    void     CG_CleanUpTempModels();
    qboolean CG_ProcessEntityCommands(int frame, int anim, int entnum, refEntity_t *ent, centity_t *cent);
    void     CG_ClientCommands(refEntity_t *ent, centity_t *cent, int slot);
    float    RandomizeRange(float start, float end);

    //
    // cg_tempmodels.cpp
    //
    extern cvar_t *cg_showtempmodels;
    extern cvar_t *cg_max_tempmodels;
    extern cvar_t *cg_reserve_tempmodels;
    extern cvar_t *cg_detail;
    extern cvar_t *cg_effectdetail;
    extern cvar_t *cg_effect_physicsrate;

    void CG_AddTempModels(void);
    void CG_ResetTempModels(void);

    void CG_Splash(centity_t *cent);

    void CG_EventList_f(void);
    void CG_EventHelp_f(void);
    void CG_DumpEventHelp_f(void);
    void CG_PendingEvents_f(void);
    void CG_ClassList_f(void);
    void CG_ClassTree_f(void);
    void CG_ClassEvents_f(void);
    void CG_DumpClassEvents_f(void);
    void CG_DumpAllClasses_f(void);

    void L_InitEvents(void);
    void L_ShutdownEvents(void);

    //
    // cg_view.c
    //
    void CG_TestModel_f(void);
    void CG_TestGun_f(void);
    void CG_TestModelNextFrame_f(void);
    void CG_TestModelPrevFrame_f(void);
    void CG_TestModelNextSkin_f(void);
    void CG_TestModelPrevSkin_f(void);

    void CG_ZoomDown_f(void);
    void CG_ZoomUp_f(void);

    void  CG_EyePosition(vec3_t *o_vPos);
    void  CG_EyeOffset(vec3_t *o_vOfs);
    void  CG_EyeAngles(vec3_t *o_vAngles);
    float CG_SensitivityScale();
    void  CG_AddLightShow();
    qboolean CG_FrustumCullSphere(const vec3_t vPos, float fRadius);
    void  CG_OffsetFirstPersonView(refEntity_t *pREnt, qboolean bUseWorldPosition);
    qboolean CG_VMAimedCycleActive(void); // HZM coop - the client-only aimed per-shot cycle clip is playing
    qboolean CG_AimingDownSights(void); // HZM coop - RMB-held iron-sight ADS gate (zoom + 3rd->1st person)
    qboolean CG_CoopHardcoreActive(void); // HZM coop - Hardcore host rule active (serverinfo g_coopHardcore + coop session)
    // HZM coop [user 2026-10-18] HD hold-progress family (cg_hdprogress.c)
    enum { HD_FAM_TRACK, HD_FAM_REVIVE, HD_FAM_HEAL, HD_FAM_PLACE, HD_FAM_USE, HD_FAM_OBJECTIVE, HD_FAM_COUNT };
    qhandle_t CG_HdRampShader(void);
    int   CG_HdFamilyFromShader(const char *name);
    void  CG_HdFamilyColor(int fam, float alpha, vec4_t out);
    void  CG_HdRing(float cx, float cy, float r, float th, float rem, const vec4_t fill, float trackA, float haloA);
    void  CG_HdHoldRing(float frac, int fam, float alpha, int track, int fill);
    void  CG_HdHoldReset(int i);
    void  CG_HdHudElement(int i, float alpha, int fam);
    void  CG_DrawCoopBleed(void); // HZM coop [user 2026-10-05] bleed-out ring + teammate medic icons (cg_coopbleed.c)
    // HZM coop [squad commands 2026-11-15] cg_coopsquad.c: +coopsquad hold/tap, the send marker, the compass stars
    void  CG_CoopSquadDown_f(void);
    void  CG_CoopSquadUp_f(void);
    void  CG_CoopSquad_f(void);
    void  CG_DrawCoopSquad(qboolean draw);
    void  CG_CoopSquadReset(void);
    int   CG_CoopSquadStarCount(void);
    qboolean CG_CoopSquadStar(int i, float *x, float *y, int *state);
    void  CG_CoopSquadStarShape(float cx, float cy, float rad, float lo, float hi, float grow);
    void  CG_CoopSquadRadar(void);
    void  CG_CoopSquadAddScene(void); // the placement marker's ground ring (scene phase, cg_view.c)
    qhandle_t CG_CoopSquadStateIcon(void); // the squad's state icon for the item row and the wheel (0 = no squad)
    void  CG_CoopBleedPostFx(float *pHealthFrac, float *pSuppress); // HZM coop - bleed-out drives the low-health/tunnel post-FX
    qboolean CG_CoopAimPoint(float *pX, float *pY); // HZM coop - the crosshair's real screen point this frame (cg_drawtools.cpp)
    qboolean CG_MpRealismOffActive(int iBit); // HZM MP - host realism toggle active for this bit (MP only; 0 in coop)
    qboolean CG_CoopCoverForce3P(void);    // HZM coop cover v3 - cover wants 3P this frame (camera + own-model draw)
    qboolean CG_AdsForceFirstPerson(void); // HZM coop - staged 3P ADS: "render FIRST person this frame" (camera + own-model draw MUST both use this)
    void  CG_AdsFactorAdvance(void); // HZM coop - advance the ONE ADS ease; called once per frame from CG_DrawActiveFrame BEFORE any consumer
    // HZM coop [ironsights 2026-09-28] clean first-person rig (before any feel layer) for the per-frame
    // sight solve, and the weapon fov the renderer is using this frame (published by CG_CalcFov).
    qboolean CG_AdsCleanRig(vec3_t org, vec3_t axis[3]);
    // HZM coop [ironsights 2026-09-28] rig-level sight solve: owns this gun / per-frame smoothing / weights
    qboolean CG_AdsRigSolveOwns(void);
    float    CG_VmHandFix(void); // HZM coop [weaponview 2026-10-04] cg_vmHandFix
    float    CG_VMAimWeight(void); // HZM coop [weaponview 2026-10-04] displayed weight of aim-pose view clips (0..1)
    float    CG_VMCurWeight(void); // HZM coop [weaponview 2026-10-04] displayed weight of the newest view clip
    qboolean CG_VMAdsTagRight(void); // HZM coop [adsbolt] an _ads clip leads: keep the view weapon on tag_weapon_right
    qboolean CG_VMAdsBoltSolo(void); // HZM coop [ads rifles] an aimed bolt clip alone on screen: both tags hold the gun
    qboolean CG_VMScopedReloadAdsClip(void); // [scopes1025] a scoped per-weapon reload _ads row is the newest view clip
    qboolean CG_VMScopeHoldClip(void);
    void     CG_ScopeOcularGun(const refEntity_t *gun);
    void     CG_ScopeBoltStart(float fLen);              // [scopehold] a bolt cycle starts at the eye: schedule its jolts (clip length, s)
    void     CG_HzmScopeEyeHide(refEntity_t *gun);       // [scopehold] hide the eyecup surfaces that cover the glass at the eye // [scopehold] lens centre / radius from the held rifle's final transform       // [scopehold] the held scoped aim pose stands in for a bolt / reload
    qboolean CG_VMAdsBoltClip(void); // HZM coop [ads rifles] the view model's newest clip is an aimed bolt clip
    qboolean CG_VMAmmoPropEarly(dtiki_t *tiki); // HZM coop [adsprop] ammo prop attached before the reload clip leads
    extern int g_iCoopVmTagSnap;     // HZM coop [adsbolt] cg.time of an ADS-release swap to the hip clip
    qboolean CG_AdsSightSameMesh(const char *a, const char *b); // HZM coop [adsbolt] same iron-sight geometry
    void     CG_AdsRigAdvance(void);
    float    CG_AdsAnimGate(void);   // 1 = aim pose (idle/charge/fire/rechamber), eases to 0 for reload/switch/ladder
    float    CG_AdsRigWeight(void);  // applied rig-correction weight = eased ADS blend * animation gate
    extern float cg_fAdsWeaponFov;
    float CG_AdsPoseFactor(void);    // HZM coop - 0 = hip, 1 = full sight alignment. The only ADS ease; rotation, shift and zoom all read it
    float CG_AdsCrouchBlend(void);   // HZM coop - 0 = standing, 1 = crouched, eased (PMF_DUCKED is binary and the crouch tune is up to 43 deg)
    void  CG_FeelStressAdvance(void); // HZM coop - advance the shared feel-context scalar; once per frame, before consumers
    float CoopWFeelStress(void);      // HZM coop - 0 = calm, 1 = maximally rattled. THE stress input; do not add a second one
    float CG_GetSuppression(void);    // HZM coop - under-fire intensity 0..1 (one frame stale before CG_CalcFov)
    int      CG_CoopReloadVar(void); // HZM coop [stress reload] the running reload's variant: 0 calm, 1 stress, 2 mishap
    qboolean CG_CoopReloadFromEmpty(void); // HZM coop [heavy lane] the reload in progress started on an empty gun
    float CG_CoopBrace(void);         // HZM coop - 0..1 gun-brace envelope (mirrored from the server)
    qboolean CG_CoopBraceAvail(void); // HZM coop - a mount is offered (prompt only, never effects)
    float CG_CoopBraceKick(void);     // HZM coop - mount-settle impulse 1..0
    float CG_CoopBraceViewKickScale(void); // HZM coop [mg-recoil] 0..1 scale on the TIK camera viewkick while mounted
    float CoopGunHeft(void);          // HZM coop - 0..1 per-gun weight from the weapon class
    float CG_CoopDroopAngle(void);    // HZM coop - eased muzzle-droop degrees (applied at the grip)
    void  CG_CoopLagAngles(float *pYaw, float *pPitch); // HZM coop - rotational weapon lag, degrees at the grip
    float CG_CoopInspectRoll(void);   // HZM coop - idle-inspect roll moved off the body onto the gun (degrees at the grip)
    void  CG_NoteLocalFire(void);           // HZM coop - the local player pulled the trigger this frame
    void  CG_NoteFleshImpact(const vec3_t pos); // HZM coop - a bullet hit a body here (any shooter)
    float CG_GunBlood(void);                // HZM coop - 0..1 blood on the view weapon; rain washes it off
    qboolean CG_GetStamina(float *outFrac); // HZM coop - sprint pool 0..1; FIRST PERSON ONLY (mirror only advances there)
    float    CG_GetLandingSeverity(void);   // HZM coop - 0..1 shared landing latch (cg_view.c); 0 = no recent landing
    float CG_AdsShoulderFrac(void); // HZM coop - shoulder-stage camera envelope 0..1 (2D ADS effects follow the camera ease)
    // [v1.10.46] weapon / ability wheel (cg_consolecmds.c)
    qboolean CG_WheelCaptureKey(int key, qboolean down);
    qboolean CG_CoopDebriefKey(int key, qboolean down); // HZM coop [bug-15106] cg_coopdebrief.c: page turns
    void     CG_DrawWheel(void);
    qboolean CG_WheelShown(void); // [emotes] the wheel is up: no crosshair over its centre label
    void     CG_PadAimAssist(void); // [v1.10.47] controller aim friction
    void     CG_WheelInv_f(void);
    qboolean CG_LootArtLookup(const char *name, const char **tex, const char **shortName, float *vw, float *vh);
    void     CG_WheelDown_f(void);
    void     CG_WheelUp_f(void);
    void     CG_WheelPadDown_f(void);
    void     CG_WheelPadUp_f(void);
    qboolean CG_AdsShoulderWheelActive(void); // HZM coop - wheel steals ADS-stage events this frame (FALSE for scoped rifles)
    // HZM coop [user 2026-09-01] lens splash - raised by anything that throws water at the eye
    void  CG_CoopLensSplash(float amt);
    void  CG_HZMWaterHit(const vec3_t pos, int kind);   // [2026-11-13] water extras: rings on the water (cg_view.c)
    float CG_CoopLensSplashLevel(float dt);
    // HZM coop - demo editor (cg_demoedit.c)
    qboolean CG_DemoCamActive(void);
    int      CG_DemoCamView(void);
    int      CG_DemoHudMode(void);
    qboolean CG_DemoShowIcons(void); // [bug-14726] markers at a character (always outside a demo)
    qboolean CG_DemoShowNames(void); // [bug-14726] player names
    qboolean CG_DemoEdDraw2D(void);
    void     CG_DemoEdDraw2DTail(void);
    void     CG_DemoEdNeutralLens(void);
    void     CG_DemoEdLetterbox(void);
    qboolean CG_DemoEdOverlayOn(int n);
    qboolean CG_DemoEdHudSlotHidden(int i);
    void     CG_DemoFxOutline(const centity_t *cent, refEntity_t *model); // HZM coop [demo-fx] cg_demofx.c
    void     CG_DemoFxDraw2D(void);
    // HZM coop [demo-pip] picture-in-picture (cg_demopip.c)
    int      CG_DemoPipSlot(void);
    qboolean CG_DemoPhotoOn(void); // [v1.10.59] photo mode is taking its tiles
    qboolean CG_DemoPipBody(const centity_t *cent, const refEntity_t *model, refEntity_t *out);
    void     CG_DemoPipDraw2D(void);
    void     CG_DemoEdCs_f(void);
    void     CG_DemoEdReset_f(void);
    void     CG_DemoEdResetSnapshots(int snapNum, int cmdSeq);
    qboolean CG_FreecamCaptureActive(void); // HZM coop - free-cam orbit owns the mouse this frame (crosshair hides: camera != aim)
    void  CG_HudFadeTouch(void); // HZM coop - HUD fade: mark HUD-relevant activity (objective updates, suppression, ...)
    void  CG_AddSuppression(float amount); // HZM coop - bump the under-fire suppression FX (near-miss zings / hits)
    void  CG_AddHeat(float amount); // HZM coop - bump the heat-haze shimmer FX (nearby explosions)
    void  CG_HzmBlastShake(const vec3_t org, float mag, float radius, float dur); // HZM smoke&fire Phase 2: distance-scaled camera shake (tik cmd blastshake)
    void  CG_HazeSpotAdd(const vec3_t origin, float radius, float strength); // HZM fx_1025: register a localized heat-shimmer spot this frame (tik cmds hazeburst/hazespot)
    void  CG_CoopNoteOtherShot(const vec3_t org); // HZM coop - a shot was fired at this barrel position: the nearest OTHER player's gun plays its fire clip locally
    qboolean CG_CoopMuzzleHazePoint(float *u, float *v, float *r); // HZM coop [haze-muzzle] projected barrel UV + radius, this frame only
    void  CG_AddMuzzleHeat(float amount); // HZM coop - bump the LOCALIZED gun-muzzle heat shimmer (gunfire)
    void  CG_AddCoopDynamicLight(const vec3_t org, float r, float g, float b, float radius, int life_ms); // HZM coop - push a transient dlight (muzzle/explosion)
    void  CG_AddCoopDynamicLights(void); // HZM coop - per-frame: re-add the live transient dlights
    void  CG_UpdateEnvReverb(void); // HZM coop - per-frame: auto reverb from indoor/outdoor up-trace
    void  CG_CoopHeadlights(void); // HZM coop [2026-09-25] per-frame: vehicle headlight manager (Phase H), after the dlights
    void  CG_CoopHeadlightsModel(centity_t *cent, refEntity_t *model); // HZM coop [2026-09-25] headlights: CG_ModelAnim hook

    //
    // cg_hzmspot.c - HZM coop [2026-09-26] Phase S: the SHARED spot / flare facility (headlights now, searchlights
    // later). Managers request; CG_HZM_FlushSpots emits once per frame after every manager (cg_view.c).
    //
#define HZM_SPOTREQ_NOSHADOW 1 // never takes an r_hzmDlightShadows slot
#define HZM_SPOTREQ_FOGGED   2 // the world pass fogs the pool (additive -> toward black)
#define HZM_SPOTREQ_FADEOUT  4 // the manager is fading this one out: rides above cg_hzmSpotMax (at most 2)
    typedef struct {
        vec3_t origin;   // the apex (lamp)
        vec3_t axis;     // unit
        float  range;    // the light radius: attenuation reaches 0 here
        float  innerDeg; // full strength inside this half-angle
        float  outerDeg; // 0 outside this half-angle (< 89)
        vec3_t color;    // already faded by the manager
        int    flags;    // HZM_SPOTREQ_*
        int    owner;    // entity carrying the lamp (the soldier/prop pass skips it), -1 = none
        float  priority; // lower = first (the headlights use the distance to the eye)
    } hzmSpotReq_t;
    typedef struct {
        int    id;         // HZM_FlareIdPack(entnum, lamp)
        vec3_t origin;     // the lamp
        vec3_t axis;       // unit, the way the lamp faces
        float  brightness; // 0..1, the manager's day/dark gate folded in
        int    cls;        // HZM_FLARE_CLASS_HEADLIGHT / _SEARCHLIGHT
    } hzmFlareReq_t;
    qboolean CG_HZM_RendererIsGl2(void);    // cl_renderer names a gl2 build ("opengl2", "opengl2flip")
    // HZM coop [bug-3462] modern scope view (cg_hzmscope.c)
    int      CG_HzmScopeWeaponOptic(const char *wpn);
    qboolean CG_HzmScopeIronVariant(const char *wpn);   // [armory 1.10.115] iron sights under a scoped rifle's name
    qboolean CG_HzmScopeWorldFov(float camFov, float *outFov);
    qboolean CG_HzmScopeActive(void);
    qboolean CG_HzmScopeHeld(void);
    void     CG_HzmScopeDrawReticle(void);   // [scopes1025]       // [scopes1025] live lens: scoped rifle held (hip included)
    qboolean CG_HzmScopePipActive(void);  // [scopes1025] scope shown as a picture-in-picture lens
    qboolean CG_HzmScopeRaiseOwns(void);  // [scopes1025] rifle stays drawn and is raised to the eye (ADS pose)
    float    CG_HzmScopeSensScale(void);  // [scopes1025] lens / wide mouse sensitivity ratio (1 outside PiP)
    float    CG_HzmScopeScale(void);      // [scopes1025] coop_scopeScale, clamped
    void     CG_HzmScopeSetOcular(float x, float y, float glassR);  // [scopes1025] projected eyepiece centre, screen-height units from the centre, +y down
    qboolean CG_HzmScopeOwnsAds(void);
    float    CG_HzmScopeHipFov(void);
    qboolean CG_HzmScopeDraw2D(void);
    qboolean CG_HzmScopeCorner(float x, float y, float w, float h, int slot);   // [bug-10403] the demo corner view, scoped
    void     CG_HzmScopeCornerFov(int slot); // HZM coop [v1.10.61] the scoped corner's fov (demo_pipScopeFov)
    // HZM coop [2026-09-27] realistic lightning (cg_hzmlightning.c)
    void CG_HzmLt_Init(void);
    void CG_HzmLt_ConfigString(const char *str);
    void CG_HzmLt_Frame(void);
    void CG_HzmLt_FogFilter(void);
    qboolean CG_HZM_ProtocolOk(void);       // + r_hzmSpotProtocol == this cgame's HZM_SPOT_PROTOCOL
    int      CG_HZM_RendererProtocol(void); // what the loaded renderer published (0 = none)
    qboolean CG_HZM_SpotsAvailable(void);   // + r_hzmSpot resolved on, not Omaha
    qboolean CG_HZM_FlaresAvailable(void);  // + r_hzmFlares resolved on, r_flares, not Omaha
    qboolean CG_HZM_SpotRequest(const hzmSpotReq_t *req);
    qboolean CG_HZM_FlareRequest(const hzmFlareReq_t *req);
    void     CG_HZM_FlushSpots(void);       // once per frame, after every manager
    void     CG_HZM_LastCounts(int *spots, int *flares); // what the last flush emitted
    qboolean CG_GetBreathState(float *outFrac, qboolean *outCooldown); // HZM coop - hold-breath HUD info
    qboolean CG_IsBreathSteady(void); // HZM coop - true while breath is ACTIVELY steadying this frame
    qboolean CG_GetFreeAim(float *outYaw, float *outPitch); // HZM coop - free-aim deadzone offset (degrees)
    void  CG_DrawActiveFrame(int serverTime, int frameTime, stereoFrame_t stereoView, qboolean demoPlayback);

    //
    // cg_viewmodelanim.c
    //
    int  CG_GetVMAnimPrefixIndex();
    void CG_ViewModelAnimation(refEntity_t *pModel);
    void CG_CalcViewModelMovement(float fViewBobPhase, float fViewBobAmp, vec_t *vVelocity, vec_t *vMovement);

    //
    // cg_drawtools.c
    //
    void CG_AdjustFrom640(float *x, float *y, float *w, float *h);
    void CG_TileClear(void);
    void CG_DrawOverlayTopBottom(qhandle_t handleTop, qhandle_t handleBottom, float fAlpha);
    void CG_DrawOverlayMiddle(qhandle_t handle, float fAlpha);
    void CG_DrawOverlayFullScreen(qhandle_t handle, float fAlpha);
    void CG_DrawZoomOverlay();
    void CG_HudDrawShader(int iInfo);
    void CG_HudDrawFont(int iInfo);
    void CG_RefreshHudDrawElements();
    void CG_HudDrawElements();
    void CG_InitializeObjectives();
    void CG_DrawObjectives();
    void CG_Draw2D(void);
    void CG_CoopJoinCardHudEarly(void); // HZM coop [jcinstant 2026-11-22] cg_drawtools.cpp
    void CG_CoopJoinCardPreHide(void);  // HZM coop [jcinstant 2026-11-22] cg_drawtools.cpp
    void CG_CompassBarInit(void);             // HZM coop - top compass bar: register prefs, zero the session flag + band
    void CG_CompassBarShutdown(void);         // HZM coop - top compass bar: zero the session flag + band
    void CG_CompassBarObjectiveChanged(void); // HZM coop - top compass bar: CS_CURRENT_OBJECTIVE changed (HUD fade wake)

    //
    // cg_draw.c
    //
    void CG_AddLagometerFrameInfo(void);
    void CG_AddLagometerSnapshotInfo(snapshot_t *snap);
    void CG_CenterPrint(const char *str, int y, int charWidth);
    void CG_DrawHead(float x, float y, float w, float h, int clientNum, vec3_t headAngles);
    void CG_DrawActive(stereoFrame_t stereoView);
    void CG_DrawFlagModel(float x, float y, float w, float h, int team);

    //
    // cg_predict.c
    //
    void CG_BuildSolidList(void);
    int CG_GetBrushEntitiesInBounds(int iMaxEnts, centity_t** pEntList, const vec3_t vMins, const vec3_t vMaxs);
    int  CG_PointContents(const vec3_t point, int passEntityNum);
    void CG_ClipMoveToEntities(
        const vec3_t start,
        const vec3_t mins,
        const vec3_t maxs,
        const vec3_t end,
        int          skipNumber,
        int          mask,
        trace_t     *tr,
        qboolean     cylinder
    );
    void CG_Trace(
        trace_t     *result,
        const vec3_t start,
        const vec3_t mins,
        const vec3_t maxs,
        const vec3_t end,
        int          skipNumber,
        int          mask,
        qboolean     cylinder,
        qboolean     cliptoentities,
        const char  *description
    );
    void CG_PredictPlayerState(void);

    //
    // cg_ents.c
    //
    void BG_EvaluateTrajectory(const trajectory_t *tr, int atTime, const vec3_t base, vec3_t result);
    void CG_SetEntitySoundPosition(centity_t *cent);
    void CG_AddPacketEntities(void);
    void CG_Beam(centity_t *cent);
    void CG_AdjustPositionForMover(const vec3_t in, int moverNum, int fromTime, int toTime, vec3_t out);

    void CG_PositionEntityOnTag(refEntity_t *entity, const refEntity_t *parent, qhandle_t parentModel, char *tagName);
    void
    CG_PositionRotatedEntityOnTag(refEntity_t *entity, const refEntity_t *parent, qhandle_t parentModel, char *tagName);
    void CG_GetOrigin(centity_t *cent, vec3_t origin);
    void CG_EntityEffects(centity_t *cent);

    //
    // cg_marks.c
    //
    void CG_InitMarks(void);

    // cg_footprints.c - HZM coop footprints in snow / mud / soft dirt
    void CG_InitFootprints(void);
    // HZM coop [sndhooks101] per-map alias override (cg_commands.cpp)
    void CG_CoopAliasOverrideReset(void);
    void CG_CoopAliasOverridePass(qboolean bOn);
    int  CG_CoopAliasOverrideCount(void);
    // cg_hzm_byofx.c - HZM coop [standins r8] per-map disc effect overrides (fx/byo/<map>.fxmap)
    void      CG_HzmByoFxInit(void);
    int       CG_HzmByoFlash(const char *tikiName, const void *tiki, int entnum, int firstPerson, const char **models, int numModels,
                             const char **outModel, float *outScale, float *outAlpha);
    int       CG_HzmByoDlight(const char *tikiName, int firstPerson, float *rgb, float *radius, float *lifeSeconds);
    qhandle_t CG_HzmByoDecal(qhandle_t shader, float *sizeMult);
    int       CG_HzmByoFxLight(const char *tikiName, const void *tiki, float *rgb, float *radius, float *lifeSeconds);
    int       CG_HzmByoEntLight(const char *tikiName, float *rgb, float *radius);
    int       CG_HzmByoDecalLife(qhandle_t shader);
    int       CG_HzmByoDecalUnlit(qhandle_t shader); // [fidsmall] markshader ... unlit
    void      CG_HzmByoSetHitShader(int shaderNum); // [collide6] markshader key for the next CG_ImpactMark
    void      CG_HzmByoHoleLog(
             const char *stage, int shaderNum, int surfaceFlags, int contents, int entityNum, const float *endpos, const char *hole,
             float radius
         ); // [fidsmall] cg_hzmByoFx 3: the shader each bullet hole hit
    void CG_HzmByoMarkLog(qhandle_t stock, qhandle_t drawn, int numFragments, const float *origin);
    const char *CG_HzmByoSfxModel(const char *model); // [discfx] sfx <stock-model> <disc-model>
    const char *CG_HzmByoServerModel(const char *model); // [night blast] model <stock-model> <model>
    int         CG_HzmByoHitSfxNum(void);             // [discfx] hitsfx <hit-shader-prefix> <disc-model|->
    const char *CG_HzmByoHitSfxModel(int n);
    void        CG_HzmByoHitSfxSetSlot(int n, int slot);
    int         CG_HzmByoHitSfx(int shaderNum);
    int         CG_HzmByoMuzzleSfx(void); // [discfx] muzzlesfx <disc-model>
    const char *CG_HzmByoHitSnd(int shaderNum); // [flrest102] hitsnd <hit-shader-prefix> <sound-alias>
    int       CG_HzmByoGunLightsOwned(void);
    int       CG_HzmByoBlastLightsOwned(void);
    void        CG_HzmByoFxSetEffect(const char *model, const void *key);
    const char *CG_HzmByoFxEffectName(void);
    const void *CG_HzmByoFxEffectKey(void);
    void CG_AddFootprints(void);
    void CG_FootprintFill_f(void);
    void CG_FootprintStep(const char *szTagName, centity_t *ent, refEntity_t *pREnt, int iRunning, const trace_t *trace);
    void CG_AddMarks(void);
    void CG_PoolGrowStart(qhandle_t shader, const vec3_t origin, const vec3_t dir, float orientation, float radius,
                          float aspect, const float *color, float alpha, int dur10, int seed, int downByte, int slope100);
    void CG_WallBloodRunsStart(
        const char *decalName, const vec3_t origin, const vec3_t dir, float orientation, float radius, float aspect,
        int count, int seed, int number
    ); // HZM coop running wall blood (cg_marks.c)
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
    );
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
    );
    void CG_AssembleFinalMarks(
        vec3_t           *markPoints,
        markFragment_t   *markFragments,
        int              numFragments,
        qboolean         (*PerPolyCallback)(const vec3_t* markPoints, markFragment_t* mf, polyVert_t* verts, void* pCustom),
        int              (*GetLeafCallback)(markFragment_t* mf, void* pCustom),
        void             *pCustom,
        vec3_t           pos,
        float            radius,
        qhandle_t        markShader,
        qboolean         fadein,
        qboolean         alphaFade
    );
    qboolean CG_CheckMakeMarkOnEntity(int iEntIndex);
    void CG_InitTestTreadMark();
    void CG_AddTreadMarks();
    int  CG_PermanentMark(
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
     );

    int CG_PermanentTreadMarkDecal(
        treadMark_t    *pTread,
        qboolean        bStartSegment,
        qboolean        dolighting,
        markFragment_t *pMarkFragments,
        void           *pVoidPolyVerts
    );

    int CG_PermanentUpdateTreadMark(
        treadMark_t *pTread, float fAlpha, float fMinSegment, float fMaxSegment, float fMaxOffset, float fTexScale
    );

    //
    // cg_snapshot.c
    //
    void CG_ProcessSnapshots(void);

    //
    // cg_consolecmds.c
    //
    qboolean CG_ConsoleCommand(void);
    void     CG_InitConsoleCommands(void);
    void     CG_AddTestModel(void);
    void     CG_Mapinfo_f();
    void     CG_PushMenuTeamSelect_f(void);
    void     CG_PushMenuWeaponSelect_f(void);
    void     CG_UseWeaponClass_f(void);
    void     CG_NextWeapon_f(void);
    void     CG_PrevWeapon_f(void);
    void     CG_UseLastWeapon_f(void);
    void     CG_HolsterWeapon_f(void);
    void     CG_DropWeapon_f(void);
    void     CG_ToggleItem_f(void);
    int      CG_WeaponCommandButtonBits(void);
    void     CG_ScoresDown_f(void);
    void     CG_ScoresUp_f(void);
    void     CG_ToggleScores_f(void);       // [HZM escmenu]
    void     CG_HideScores_f(void);         // [HZM escmenu]
    void     CG_HzmScoresLatchFrame(void);  // [HZM escmenu]

    //
    // cg_servercmds.c
    //
    void CG_ExecuteNewServerCommands(int latestSequence, qboolean differentServer);
    void CG_ParseServerinfo(void);

    //
    // cg_playerstate.c
    //
    void CG_TransitionPlayerState(playerState_t *ps, playerState_t *ops);

    //
    // cg_player.cpp
    //
    void CG_ResetPlayerEntity(centity_t *cent);
    void CG_Player(centity_t *cent);

    //
    // cg_sound.cpp
    //
    void CG_ProcessSound(server_sound_t *sound);

    //
    // cg_beam.cpp
    //
    void CG_AddBeams(void);
    void CG_MultiBeamBegin(void);
    void CG_MultiBeamAddPoints(
        vec3_t start, vec3_t end, int numsegments, int flags, float minoffset, float maxoffset, qboolean addstartpoint
    );
    void CG_MultiBeamEnd(
        float scale, int renderfx, const char *beamshadername, byte modulate[4], int flags, int owner, float life
    );
    void CG_CreateBeam(
        const vec3_t  start,
        const vec3_t  dir,
        int           owner,
        qhandle_t     hModel,
        float         alpha,
        float         scale,
        int           flags,
        float         length,
        int           life,
        qboolean      create,
        const vec3_t  endpointvec,
        int           min_offset,
        int           max_offset,
        int           overlap,
        int           subdivisions,
        int           delay,
        const char    *beamshader,
        float         modulate[4],
        int           numspherebeams,
        float         sphereradius,
        int           toggledelay,
        float         endalpha,
        int           renderfx,
        const char    *name
    );

    void CG_KillBeams(int entity_number);
    void CG_Rope(centity_t *cent);
    void CG_RestartBeams(int timedelta);

    //
    // cg_nature.cpp
    //
    void CG_Emitter(centity_t *cent);
    void CG_Rain(centity_t *cent);
    void CG_RainGlobal(void); // HZM coop - brush-less, sky-gated dynamic rain/snow (any map, dry interiors)

    //
    // cg_testemitter.cpp
    void CG_UpdateTestEmitter(void);
    void CG_SortEffectCommands();
    void CG_TriggerTestEmitter_f(void);
    void CG_DumpEmitter_f(void);
    void CG_LoadEmitter_f(void);
    void CG_PrevEmitterCommand_f(void);
    void CG_NextEmitterCommand_f(void);
    void CG_NewEmitterCommand_f(void);
    void CG_DeleteEmitterCommand_f(void);
    void CG_InitTestEmitter(void);
    void CG_TestEmitter_f(void);
    void CG_DumpEmitter_f(void);

    //
    // cg_beam.cpp
    void RemoveBeamList(int owner);
    void CG_MultiBeam(centity_t *cent);

    //
    // cg_lightstyles.cpp
    void CG_SetLightStyle(int num, const char *s);
#ifdef __cplusplus
    qboolean CG_LightStyleColor(int style, int realtime, vec4_t color, qboolean clamp = qfalse);
#else
qboolean CG_LightStyleColor(int style, int realtime, vec4_t color, qboolean clamp);
#endif
    void CG_ClearLightStyles(void);
    int  CG_RegisterLightStyle(const char *name);

    //
    // cg_scoreboard.cpp
    void CG_GetScoreBoardColor(float *fR, float *fG, float *fB, float *fA);
    void CG_GetScoreBoardFontColor(float *fR, float *fG, float *fB, float *fA);
    void CG_GetScoreBoardPosition(float *fX, float *fY, float *fW, float *fH);
    int  CG_GetScoreBoardDrawHeader();
    //const char* CG_GetColumnName(int iColumnNum, int* iColumnWidth);
    void CG_PrepScoreBoardInfo();
    void CG_ParseScores();
    void CG_InitScoresAPI(clientGameExport_t *cge);

    //
    // cg_specialfx.cpp
    void CG_Footstep(const char *szTagName, centity_t *ent, refEntity_t *pREnt, int iRunning, int iEquipment);
    void CG_MeleeImpact(vec3_t vStart, vec3_t vEnd);
    void CG_LandingSound(centity_t *ent, refEntity_t *pREnt, float volume, int iEquipment);
    void CG_BodyFallSound(centity_t *ent, refEntity_t *pREnt, float volume);
    void CG_InitializeSpecialEffectsManager();
    void CG_AddPendingEffects();

    //
    // cg_swipe.cpp
    void CG_ClearSwipes(void);

    //
    // cg_ui.cpp
    void CG_MessageMode_f(void);
    void CG_MessageMode_All_f(void);
    void CG_MessageMode_Team_f(void);
    void CG_MessageMode_Private_f(void);
    void CG_MessageSingleAll_f(void);
    void CG_MessageSingleTeam_f(void);
    void CG_MessageSingleClient_f(void);
    void CG_InstaMessageMain_f(void);
    void CG_InstaMessageGroupA_f(void);
    void CG_InstaMessageGroupB_f(void);
    void CG_InstaMessageGroupC_f(void);
    void CG_InstaMessageGroupD_f(void);
    void CG_InstaMessageGroupE_f(void);
    void CG_HudPrint_f(void);

    qboolean CG_CheckCaptureKey(int key, qboolean down, unsigned int time);

    //
    // cg_vehicle.cpp
    void CG_Vehicle(centity_t *cent);

    //
    // cg_volumetricsmoke.cpp
    void CG_ResetVSSSources(void);
#ifdef __cplusplus
    void CG_ArchiveVSSGlobals(MemArchiver& archiver);
#endif
    void CG_AddVSSSources(void);

    extern cvar_t *vss_draw;
    extern cvar_t *vss_physics_fps;
    extern cvar_t *vss_repulsion_fps;
    extern cvar_t *vss_maxcount;
    extern cvar_t *vss_color;
    extern cvar_t *vss_showsources;
    extern cvar_t *vss_wind_x;
    extern cvar_t *vss_wind_y;
    extern cvar_t *vss_wind_z;
    extern cvar_t *vss_wind_strength;
    extern cvar_t *vss_movement_dampen;
    extern cvar_t *vss_maxvisible;
    extern cvar_t *vss_gridsize;
    extern cvar_t *vss_default_r;
    extern cvar_t *vss_default_g;
    extern cvar_t *vss_default_b;
    extern cvar_t *vss_lighting_fps;

int CG_HzmSprRemap(int hModel);   // [smoke&fire] cg_tempmodels.cpp

#ifdef __cplusplus
}
#endif
