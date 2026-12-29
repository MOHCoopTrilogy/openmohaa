/*
===========================================================================
Copyright (C) 2008-2024 the OpenMoHAA team
Copyright (C) 1999-2005 Id Software, Inc.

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
// cg_servercmds.c -- text commands sent by the server

#include "cg_local.h"
#include "../fgame/bg_voteoptions.h"
#include "cg_servercmds_filter.h"
qboolean CG_CoopFeedIntercept(const char *msg); // HZM coop [user 2026-10-05] event feed (cg_coopfeed.c)
qboolean CG_CoopJoinCardIntercept(const char *msg); // HZM coop [joincard 2026-11-08] join card (cg_coopjoincard.c)
qboolean CG_CoopDebriefIntercept(const char *msg); // HZM coop [user 2026-11-03] end-of-mission debrief (cg_coopdebrief.c)
qboolean CG_CoopFeedRouteUntagged(const char *msg); // HZM coop [bug-4005] every untagged yellow / bold print in a coop session

/*
================
IsWeaponAllowed

Returns true if the weapon is allowed
================
*/
static const char *IsWeaponAllowed(int dmFlags, int flags)
{
    return (dmFlags & flags) ? "0" : "1";
}

/*
================
QueryLandminesAllowed2

Returns true if landmines is allowed by the map or by a dm flag
================
*/
static qboolean QueryLandminesAllowed2(const char *mapname, int dmflags)
{
    if (dmflags & DF_WEAPON_NO_LANDMINE) {
        return qfalse;
    }

    if (dmflags & DF_WEAPON_LANDMINE_ALWAYS) {
        return qtrue;
    }

    if (!Q_stricmpn(mapname, "obj/obj_", 8u)) {
        return qfalse;
    }
    if (!Q_stricmpn(mapname, "dm/mohdm", 8u)) {
        return qfalse;
    }
    if (!Q_stricmp(mapname, "DM/MP_Bahnhof_DM")) {
        return qfalse;
    }
    if (!Q_stricmp(mapname, "obj/MP_Ardennes_TOW")) {
        return qfalse;
    }
    if (!Q_stricmp(mapname, "DM/MP_Bazaar_DM")) {
        return qfalse;
    }
    if (!Q_stricmp(mapname, "obj/MP_Berlin_TOW")) {
        return qfalse;
    }
    if (!Q_stricmp(mapname, "DM/MP_Brest_DM")) {
        return qfalse;
    }
    if (!Q_stricmp(mapname, "obj/MP_Druckkammern_TOW")) {
        return qfalse;
    }
    if (!Q_stricmp(mapname, "DM/MP_Gewitter_DM")) {
        return qfalse;
    }
    if (!Q_stricmp(mapname, "obj/MP_Flughafen_TOW")) {
        return qfalse;
    }
    if (!Q_stricmp(mapname, "DM/MP_Holland_DM")) {
        return qfalse;
    }
    if (!Q_stricmp(mapname, "DM/MP_Malta_DM")) {
        return qfalse;
    }
    if (!Q_stricmp(mapname, "DM/MP_Stadt_DM")) {
        return qfalse;
    }
    if (!Q_stricmp(mapname, "DM/MP_Unterseite_DM")) {
        return qfalse;
    }
    if (!Q_stricmp(mapname, "DM/MP_Verschneit_DM")) {
        return qfalse;
    }
    if (!Q_stricmp(mapname, "lib/mp_ship_lib")) {
        return qfalse;
    }
    if (!Q_stricmp(mapname, "DM/MP_Verschneit_DM")) {
        return qfalse;
    }
    if (!Q_stricmp(mapname, "lib/mp_ship_lib")) {
        return qfalse;
    }
    return qtrue;
}

/*
================
CG_MpRealismOffActive

HZM MP - is the host "realism" toggle for iBit (MPREALISM_* in q_shared.h) active on THIS server? True only
when the serverinfo bit is set (cgs.mpRealismOff, parsed below) AND this is not a coop session. The bitmask
is set only by the MP realism script on an MP server, so cgs.mpRealismOff is 0 in every coop session and the
fast path returns at once; the coop_isCoopSession backstop (same flag the compass bar reads, set 1 by coop's
player.scr, reset to 0 on CG_Init/Shutdown) is belt-and-braces so a stray serverinfo value can never touch the
coop view. A listen host reads the serverinfo cgs copy here, never cgi.Cvar_Get("g_mpRealismOff").
================
*/
qboolean CG_MpRealismOffActive(int iBit)
{
    static cvar_t *pSess = NULL;
    if (!(cgs.mpRealismOff & iBit)) {
        return qfalse;
    }
    if (!pSess) {
        pSess = cgi.Cvar_Get("coop_isCoopSession", "0", 0);
    }
    if (pSess && pSess->integer) {
        return qfalse; // coop session - never touch the coop view whatever the flag says
    }
    return qtrue;
}

/*
================
CG_ParseServerinfo

This is called explicitly when the gamestate is first received,
and whenever the server updates any serverinfo flagged cvars
================
*/
void CG_ParseServerinfo(void)
{
    const char *info;
    const char *mapname;
    char        map[MAX_QPATH];
    char       *spawnpos;
    const char *version;
    const char *mapChecksumStr;

    info           = CG_ConfigString(CS_SERVERINFO);
    cgs.gametype   = atoi(Info_ValueForKey(info, "g_gametype"));
    cgs.dmflags    = atoi(Info_ValueForKey(info, "dmflags"));
    cgs.teamflags  = atoi(Info_ValueForKey(info, "teamflags"));
    cgs.fraglimit  = atoi(Info_ValueForKey(info, "fraglimit"));
    cgs.timelimit  = atoi(Info_ValueForKey(info, "timelimit"));
    cgs.maxclients = atoi(Info_ValueForKey(info, "sv_maxclients"));
    // HZM MP - HARDCORE modifier flag (user 2026-09-14). Set 1/0 only by the MP hardcore script on an MP
    // server, so it is absent/0 in coop. Read by CG_MpHardcoreActive (cg_drawtools.cpp) to hide the
    // crosshair + health/stamina chrome. No new server->client shape: it rides the ordinary serverinfo.
    cgs.mpHardcore = atoi(Info_ValueForKey(info, "g_mpHardcore"));
    // HZM MP - host "realism" toggles bitmask (MPREALISM_* in q_shared.h). Set 1/0 only by the MP realism
    // script on an MP server, so it is absent/0 in coop. Read by CG_MpRealismOffActive (below) to force
    // first person / drop the ADS view. No new server->client shape: it rides the ordinary serverinfo.
    cgs.mpRealismOff = atoi(Info_ValueForKey(info, "g_mpRealismOff"));
    cgs.coopHardcore = atoi(Info_ValueForKey(info, "g_coopHardcore")); // HZM coop - Hardcore host rule
    // HZM [flpolish] this map's step height for prediction - the server's Pmove uses the same (bg_public.h)
    {
        float step = (float)atof(Info_ValueForKey(info, "sv_stepSize"));
        pm_hzmStepSize = step > 0 ? step : STEPSIZE;
        // ...and its capsule step rule (bg_public.h pm_hzmCapsuleStep; serverinfo sv_capsuleStep)
        pm_hzmCapsuleStep = atoi(Info_ValueForKey(info, "sv_capsuleStep")) ? 1 : 0;
    }

    version = Info_ValueForKey(info, "version");
    if (strstr(version, "Spearhead")) {
        cgi.Cvar_Set("g_servertype", "1");
    } else {
        cgi.Cvar_Set("g_servertype", "2");
    }

    cgi.Cvar_Set("cg_gametype", Info_ValueForKey(info, "g_gametype"));
    cgi.Cvar_Set("cg_fraglimit", Info_ValueForKey(info, "fraglimit"));
    cgi.Cvar_Set("cg_timelimit", Info_ValueForKey(info, "timelimit"));
    cgi.Cvar_Set("cg_maxclients", Info_ValueForKey(info, "sv_gametype"));
    cgi.Cvar_Set("cg_allowvote", Info_ValueForKey(info, "g_allowvote"));
    cgi.Cvar_Set("cg_obj_alliedtext1", Info_ValueForKey(info, "g_obj_alliedtext1"));
    cgi.Cvar_Set("cg_obj_alliedtext2", Info_ValueForKey(info, "g_obj_alliedtext2"));
    cgi.Cvar_Set("cg_obj_alliedtext3", Info_ValueForKey(info, "g_obj_alliedtext3"));
    cgi.Cvar_Set("cg_obj_alliedtext4", Info_ValueForKey(info, "g_obj_alliedtext4"));
    cgi.Cvar_Set("cg_obj_alliedtext5", Info_ValueForKey(info, "g_obj_alliedtext5"));
    cgi.Cvar_Set("cg_obj_axistext1", Info_ValueForKey(info, "g_obj_axistext1"));
    cgi.Cvar_Set("cg_obj_axistext2", Info_ValueForKey(info, "g_obj_axistext2"));
    cgi.Cvar_Set("cg_obj_axistext3", Info_ValueForKey(info, "g_obj_axistext3"));
    cgi.Cvar_Set("cg_obj_axistext4", Info_ValueForKey(info, "g_obj_axistext4"));
    cgi.Cvar_Set("cg_obj_axistext5", Info_ValueForKey(info, "g_obj_axistext5"));
    cgi.Cvar_Set("cg_scoreboardpic", Info_ValueForKey(info, "g_scoreboardpic"));
    cgi.Cvar_Set("cg_scoreboardpicover", Info_ValueForKey(info, "g_scoreboardpicover"));
    mapChecksumStr = Info_ValueForKey(info, "sv_mapChecksum");
    if (mapChecksumStr && mapChecksumStr[0]) {
        cgs.mapChecksum    = atoi(mapChecksumStr);
        cgs.useMapChecksum = qtrue;
    } else {
        cgs.mapChecksum    = 0;
        cgs.useMapChecksum = qfalse;
    }

    mapname = Info_ValueForKey(info, "mapname");

    cgi.Cvar_Set("cg_weapon_rifle", IsWeaponAllowed(cgs.dmflags, DF_WEAPON_NO_RIFLE));
    cgi.Cvar_Set("cg_weapon_sniper", IsWeaponAllowed(cgs.dmflags, DF_WEAPON_NO_SNIPER));
    cgi.Cvar_Set("cg_weapon_mg", IsWeaponAllowed(cgs.dmflags, DF_WEAPON_NO_MG));
    cgi.Cvar_Set("cg_weapon_smg", IsWeaponAllowed(cgs.dmflags, DF_WEAPON_NO_SMG));
    cgi.Cvar_Set("cg_weapon_rocket", IsWeaponAllowed(cgs.dmflags, DF_WEAPON_NO_ROCKET));
    cgi.Cvar_Set("cg_weapon_shotgun", IsWeaponAllowed(cgs.dmflags, DF_WEAPON_NO_SHOTGUN));
    cgi.Cvar_Set("cg_weapon_landmine", QueryLandminesAllowed2(mapname, cgs.dmflags) ? "1" : "0");

    spawnpos = strchr(mapname, '$');
    if (spawnpos) {
        Q_strncpyz(map, mapname, spawnpos - mapname + 1);
    } else {
        Q_strncpyz(map, mapname, sizeof(map));
    }

    if (CG_UseLargeLightmaps(mapname)) {
        Com_sprintf(cgs.mapname, sizeof(cgs.mapname), "maps/%s.bsp", map);
    } else {
        Com_sprintf(cgs.mapname, sizeof(cgs.mapname), "maps/%s_sml.bsp", map);
    }

    // hide/show huds
    if (cgs.gametype) {
        cgi.Cmd_Execute(EXEC_NOW, "ui_addhud hud_timelimit\n");
        if (cgs.fraglimit) {
            cgi.Cmd_Execute(EXEC_NOW, "ui_addhud hud_fraglimit\n");
            cgi.Cmd_Execute(EXEC_NOW, "ui_removehud hud_score\n");
        } else {
            cgi.Cmd_Execute(EXEC_NOW, "ui_addhud hud_score\n");
            cgi.Cmd_Execute(EXEC_NOW, "ui_removehud hud_fraglimit\n");
        }
    } else {
        cgi.Cmd_Execute(EXEC_NOW, "ui_removehud hud_timelimit\n");
        cgi.Cmd_Execute(EXEC_NOW, "ui_removehud hud_fraglimit\n");
        cgi.Cmd_Execute(EXEC_NOW, "ui_removehud hud_score\n");
    }
}

/*
================
CG_ConfigStringModified

================
*/
static void CG_ConfigStringModified(int num, qboolean modelOnly)
{
    // get the gamestate from the client system, which will have the
    // new configstring already integrated
    cgi.GetGameState(&cgs.gameState);

    CG_ProcessConfigString(num, modelOnly);
}

/*
================
CG_ParseStats

================
*/
static void CG_ParseStats()
{
    cgi.Cvar_Set("ui_NumObjectives", cgi.Argv(1));
    cgi.Cvar_Set("ui_NumComplete", cgi.Argv(2));
    cgi.Cvar_Set("ui_NumShotsFired", cgi.Argv(3));
    cgi.Cvar_Set("ui_NumHits", cgi.Argv(4));
    cgi.Cvar_Set("ui_Accuracy", cgi.Argv(5));
    cgi.Cvar_Set("ui_PreferredWeapon", cgi.Argv(6));
    cgi.Cvar_Set("ui_NumHitsTaken", cgi.Argv(7));
    cgi.Cvar_Set("ui_NumObjectsDestroyed", cgi.Argv(8));
    cgi.Cvar_Set("ui_NumEnemysKilled", cgi.Argv(9));
    cgi.Cvar_Set("ui_HeadShots", cgi.Argv(10));
    cgi.Cvar_Set("ui_TorsoShots", cgi.Argv(11));
    cgi.Cvar_Set("ui_LeftLegShots", cgi.Argv(12));
    cgi.Cvar_Set("ui_RightLegShots", cgi.Argv(13));
    cgi.Cvar_Set("ui_GroinShots", cgi.Argv(14));
    cgi.Cvar_Set("ui_LeftArmShots", cgi.Argv(15));
    cgi.Cvar_Set("ui_RightArmShots", cgi.Argv(16));
    cgi.Cvar_Set("ui_GunneryEvaluation", cgi.Argv(17));
    cgi.Cvar_Set("ui_gotmedal", cgi.Argv(18));
    cgi.Cvar_Set("ui_success", cgi.Argv(19));
    cgi.Cvar_Set("ui_failed", cgi.Argv(20));
}

/*
================
CG_Stopwatch_f

================
*/
static void CG_Stopwatch_f()
{
    if (cgi.Argc() < 3) {
        Com_Error(ERR_DROP, "stopwatch didn't have 2 parameters");
    }

    if (cg_protocol >= PROTOCOL_MOHTA_MIN) {
        cgi.stopWatch->iStartTime = atoi(cgi.Argv(1));

        if (cgi.Argc() > 3) {
            cgi.stopWatch->eType = atoi(cgi.Argv(3));
        } else {
            // Normal stop watch
            cgi.stopWatch->eType = SWT_NORMAL;
        }
    } else {
        // The base game has it wrong
        cgi.stopWatch->iStartTime = 1000 * atoi(cgi.Argv(1));
    }

    cgi.stopWatch->iEndTime = cgi.stopWatch->iStartTime + 1000 * atoi(cgi.Argv(2));
}

/*
================
CG_ServerLag_f

================
*/
static void CG_ServerLag_f()
{
    cgs.serverLagTime = cg.time;
}

/*
=================
CG_CoopNoteServerVolume

HZM coop [user 2026-09-13, bug-2573] remember the player's own Master volume before the server first changes it.

tinnitus.scr, xp.scr, dbno.scr, medkit.scr, player.scr and mp.scr all stuff s_volume directly - a fade down for a
blast or a promotion, then "s_volume <coop_tinnitusBaseVol>". s_volume is CVAR_ARCHIVE and it is the player's Master
slider, and the server can never read the client's value back, so leaving a map partway through one of those fades -
disconnect, map change, crash - left Master wherever the fade had got to, in memory and in the config.

So the first time a server statement sets it, the value it is about to replace is saved (coop_duckSaveVolume,
archived, -1 = nothing saved), and every server write records what it set (coop_duckSrvVolume).
CL_HZM_ResetTransientAudio (cl_main.cpp) puts the saved value back when the player leaves - unless s_volume no longer
matches what the server last wrote, which means the player moved the slider since, and that choice stands. In play
nothing changes: the scripts still drive s_volume exactly as before. Same pattern as coop_duckSave* (bug-2551).

Runs BEFORE the statement is stuffed, so s_volume still holds the value from before the write.
=================
*/
static void CG_CoopNoteServerVolume(const char *cmd)
{
    const char *s = cmd;
    const char *v;
    char        value[32];
    int         n;
    float       f;

    while (s && *s) {
        while (*s == ' ' || *s == '\t' || *s == ';' || *s == '\r' || *s == '\n') {
            s++;
        }
        // set / seta / sets / setu s_volume <v> is the same write as s_volume <v>
        if (!Q_stricmpn(s, "set", 3)) {
            v = s + 3;
            if (*v == 'a' || *v == 'A' || *v == 's' || *v == 'S' || *v == 'u' || *v == 'U') {
                v++;
            }
            if (*v == ' ' || *v == '\t') {
                s = v;
                while (*s == ' ' || *s == '\t') {
                    s++;
                }
            }
        }
        if (!Q_stricmpn(s, "s_volume", 8) && (s[8] == ' ' || s[8] == '\t' || s[8] == '"')) {
            v = s + 8;
            while (*v == ' ' || *v == '\t' || *v == '"') {
                v++;
            }
            for (n = 0; n < (int)sizeof(value) - 1 && v[n] && v[n] != '"' && v[n] != ';' && v[n] != ' '
                        && v[n] != '\t' && v[n] != '\r' && v[n] != '\n';
                 n++) {
                value[n] = v[n];
            }
            value[n] = 0;
            if (n > 0) {
                if (cgi.Cvar_Get("coop_duckSaveVolume", "-1", CVAR_ARCHIVE)->value < 0.0f) {
                    cgi.Cvar_Set("coop_duckSaveVolume", va("%g", cgi.Cvar_Get("s_volume", "0.9", CVAR_ARCHIVE)->value));
                }
                // the sound system clamps s_volume to 0..1 (S_OPENAL_Update), so record what will really be there
                f = atof(value);
                if (f < 0.0f) {
                    f = 0.0f;
                } else if (f > 1.0f) {
                    f = 1.0f;
                }
                cgi.Cvar_Get("coop_duckSrvVolume", "-1", CVAR_ARCHIVE);
                cgi.Cvar_Set("coop_duckSrvVolume", va("%g", f));
            }
        }
        // on to the next statement
        while (*s && *s != ';' && *s != '\n') {
            s++;
        }
    }
}

/*
=================
CG_ServerCommand

The string has been tokenized and can be retrieved with
Cmd_Argc() / Cmd_Argv()
=================
*/
void CG_QDMotion_StuffFastPath(const char *cmd); // cg_qdrawmotion.c
static void CG_ServerCommand(qboolean modelOnly)
{
    const char *cmd;

    cmd = cgi.Argv(0);

    if (!cmd[0]) {
        // server claimed the command
        return;
    }

    // HZM 2026-08-05 - client-side reception coverage (sweep detector rank 6): the server-side
    // covtrace cannot see this channel at all. One line per received server command.
    {
        static cvar_t *cg_covtrace = NULL;
        if (!cg_covtrace) {
            cg_covtrace = cgi.Cvar_Get("coop_covtrace", "0", 0);
        }
        if (cg_covtrace->integer) {
            cgi.Printf("^~^~^ COVC CMD %s\n", cmd);
        }
    }

    if (!strcmp(cmd, "cs")) {
        CG_ConfigStringModified(cgi.getConfigStringIdNormalized(atoi(cgi.Argv(1))), modelOnly);
        return;
    }

    if (modelOnly) {
        return;
    }

    if (!strcmp(cmd, "print") || !strcmp(cmd, "hudprint")) {
        // HZM coop [user 2026-10-05] HUD declutter: a ~f-tagged coop print belongs to the event feed
        // (cg_coopfeed.c), which echoes it to the console itself - never to the old message box.
        if (CG_CoopFeedIntercept(cgi.Argv(1))) {
            return;
        }
        // HZM coop [user 2026-11-03] ~d-tagged lines carry the end-of-mission debrief (cg_coopdebrief.c), never printed
        if (CG_CoopJoinCardIntercept(cgi.Argv(1))) { // HZM coop [joincard] ~j-tagged lines carry the join card, never printed
            return;
        }
        if (CG_CoopDebriefIntercept(cgi.Argv(1))) {
            return;
        }
        // [bug-4005] nothing is left on the old top-left box unless it is rule-critical (mission failed)
        if (CG_CoopFeedRouteUntagged(cgi.Argv(1))) {
            return;
        }
        cgi.Printf("%s", cgi.Argv(1));
        if (!strcmp(cmd, "hudprint")) {
            CG_HudPrint_f();
        }
        return;
    } else if (!strcmp(cmd, "printdeathmsg")) {
        const char *s1, *s2, *attackerName, *victimName, *type;
        const char *result1, *result2;
        int         hudColor;

        result1      = NULL;
        result2      = NULL;
        s1           = cgi.Argv(1);
        s2           = cgi.Argv(2);
        attackerName = cgi.Argv(3);
        victimName   = cgi.Argv(4);
        type         = cgi.Argv(5);

        if (*type == tolower(*type)) {
            hudColor = 4;
        } else {
            hudColor = 5;
        }

        if (*s1 != 'x') {
            result1 = cgi.LV_ConvertString(s1);
        }
        if (*s2 != 'x') {
            result2 = cgi.LV_ConvertString(s2);
        }
        if (tolower(*type) == 's') {
            cgi.Printf("%c%s %s\n", hudColor, victimName, result1);
        } else if (tolower(*type) == 'p') {
            if (*s2 == 'x') {
                cgi.Printf("%c%s %s %s\n", hudColor, victimName, result1, attackerName);
            } else {
                cgi.Printf("%c%s %s %s%s\n", hudColor, victimName, result1, attackerName, result2);
            }
        } else if (tolower(*type) == 'w') {
            cgi.Printf("%c%s %s\n", hudColor, victimName, result1);
        } else {
            cgi.Printf("%s", cgi.Argv(1));
        }
        return;
    }

    if (!strcmp(cmd, "stufftext")) {
        char *cmd = cgi.Argv(1);
        if (!CG_IsStatementAllowed(cmd)) {
            // Added in OPM
            //  Don't execute filtered commands
            // HZM 2026-08-05 - detector rank 6: a silently dropped stufftext is the bug-597/758
            // class. Under covtrace, every drop is a visible machine line.
            {
                static cvar_t *cg_covtrace2 = NULL;
                if (!cg_covtrace2) {
                    cg_covtrace2 = cgi.Cvar_Get("coop_covtrace", "0", 0);
                }
                if (cg_covtrace2->integer) {
                    cgi.Printf("^~^~^ COVC DROP %.80s\n", cmd);
                }
            }
            return;
        }

        // HZM coop [bug-2573] note the player's own Master volume before a server write replaces it
        CG_CoopNoteServerVolume(cmd);
        CG_QDMotion_StuffFastPath(cmd); // HZM coop [quick-draw motion 2026-10-05] the draw state never waits in the cbuf
        // HZM coop [bug-14937] the picker the game sends by itself is told apart from one the player opens (CG_HzmSkipAutoPicker)
        if (!strcmp(cmd, "wait 250;pushmenu_teamselect")) {
            cmd = "wait 250;pushmenu_teamselect auto";
        }
        // HZM coop [SEC2] security layer 2: hand the text to the exe tagged SERVER origin, so every line
        // it becomes (what a vstr or exec expands it into, what a wait defers) is filtered again when it
        // runs. Only an exe that stamps the new API version provides the import; on an older exe fall
        // back to the untagged path (layer 1 above still applies).
        if (cgi.apiversion >= CGAME_IMPORT_API_VERSION_STUFFSERVER && cgi.Cmd_StuffServer) {
            cgi.Cmd_StuffServer(cmd);
        } else {
            cgi.Cmd_Stuff(cmd);
            cgi.Cmd_Stuff("\n");
        }
        return;
    }

    if (!strcmp(cmd, "scores")) {
        CG_ParseScores();
        return;
    }

    if (!strcmp(cmd, "stats")) {
        CG_ParseStats();
        return;
    }

    if (!strcmp(cmd, "hzmwinv")) { // [v1.10.46] weapon wheel inventory feed
        CG_WheelInv_f();
        return;
    }

    if (!strcmp(cmd, "stopwatch")) {
        CG_Stopwatch_f();
        return;
    }

    if (!strcmp(cmd, "svlag")) {
        CG_ServerLag_f();
        return;
    }

    if (!strcmp(cmd, "voteresult")) {
        cmd = cgi.Argv(1);
        if (*cmd) {
            strcmp(cmd, "passed");
        }
    }

    if (!strcmp(cmd, "vo0")) {
        CG_VoteOptions_StartReadFromServer(cgi.Argv(1));
        return;
    }

    if (!strcmp(cmd, "vo1")) {
        CG_VoteOptions_ContinueReadFromServer(cgi.Argv(1));
        return;
    }

    if (!strcmp(cmd, "vo2")) {
        CG_VoteOptions_FinishReadFromServer(cgi.Argv(1));
        return;
    }

    // HZM coop [bug-3903] a progression record the server saved for us (cg_coopsync.c)
    if (!strcmp(cmd, "coopsave")) {
        CG_CoopSync_Command();
        return;
    }

    cgi.Printf("Unknown client game command: %s\n", cmd);
}

/*
====================
CG_ExecuteNewServerCommands

Execute all of the server commands that were received along
with this this snapshot.
====================
*/
void CG_ExecuteNewServerCommands(int latestSequence, qboolean differentServer)
{
    int lastServerCommandSequence;

    lastServerCommandSequence = cgs.serverCommandSequence;

    while (cgs.serverCommandSequence < latestSequence) {
        if (cgi.GetServerCommand(++cgs.serverCommandSequence, differentServer)) {
            CG_ServerCommand(qtrue);
        }
    }

    cgs.serverCommandSequence = lastServerCommandSequence;
    while (cgs.serverCommandSequence < latestSequence) {
        if (cgi.GetServerCommand(++cgs.serverCommandSequence, differentServer)) {
            CG_ServerCommand(qfalse);
        }
    }
}
