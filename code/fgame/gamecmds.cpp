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

// gamecmds.cpp: Game commands
//

#include "gamecmds.h"
#include "glb_local.h"
#include "camera.h"
#include "viewthing.h"
#include "soundman.h"
#include "navigate.h"
#include "lodthing.h"
#include "player.h"
#include <scriptcompiler.h>
#include "playerbot.h"
#include "gamecvars.h" // HZM coop [eaanim101] developer
#include "consoleevent.h"
#include "g_bot.h"

typedef struct {
    const char *command;
    qboolean (*func)(gentity_t *ent);
    qboolean allclients;
} consolecmd_t;

typedef struct {
    const char       *prefix;
    SafePtr<Listener> master;
} commandmaster_t;


/*
=================
G_SurfScanCmd

HZM coop [user 2026-08-21] INVISIBLE BODY PARTS - the probe, not another guess.

Reported three times with a widening scope: first "guys with invisible torsos", then narrowed to
"an officer and their reinforcement specifically", then "an axis ai, not a reinforcement/officer,
just an actor from the mission itself, that has no body".

Two root causes have already been proposed and both were wrong. The first blamed stale surface bits
surviving entity recycling; Level::FreeEdict already memsets the whole gentity, so that was inert.
The second blamed Actor::setModel rebuilding the composite tiki and moving the surface index space,
which is real and worth fixing but cannot explain a plain mission actor that never has its model
rebuilt. Guessing a third time is not the way to close this, and this codebase has a precedent for
exactly that (see the DECAPSURF probe in sentient.cpp).

So: walk every live sentient and print any that has a NODRAW bit set, with the model, the surface
index, and the surface NAME at that index. When an invisible body is on screen, run this and the
answer is in one line - either the hidden surface is a body part (so something hid the wrong thing)
or the index is out of range / the name is empty (so the index space moved under the bits).

Usage: type `coop_surfscan` in the console while looking at one.
=================
*/
static qboolean G_SurfScanCmd(gentity_t *ent)
{
    gentity_t *e;
    int        i, si, ns, nfound = 0;

    gi.Printf("^~^~^ SURFSCAN begin\n");
    for (i = 0; i < globals.num_entities; i++) {
        Sentient *sent;
        e = &g_entities[i];
        if (!e->inuse || !e->entity || !e->tiki) {
            continue;
        }
        if (!e->entity->isSubclassOf(Sentient)) {
            continue;
        }
        sent = (Sentient *)e->entity;
        ns   = gi.TIKI_NumSurfaces(e->tiki);
        if (ns > MAX_MODEL_SURFACES) {
            ns = MAX_MODEL_SURFACES;
        }
        for (si = 0; si < MAX_MODEL_SURFACES; si++) {
            if (!(e->s.surfaces[si] & MDL_SURFACE_NODRAW)) {
                continue;
            }
            {
                const char *sn = (si < ns) ? gi.Surface_NumToName(e->tiki, si) : "<INDEX OUT OF RANGE>";
                gi.Printf(
                    "^~^~^ SURFSCAN ent=%d alive=%d name=%s tiki=%s nsurf=%d hidden[%d]=%s\n",
                    i,
                    sent->health > 0 ? 1 : 0,
                    sent->targetname.length() ? sent->targetname.c_str() : "<none>",
                    gi.TIKI_NameForNum(e->tiki),
                    ns,
                    si,
                    (sn && *sn) ? sn : "<EMPTY NAME>"
                );
                nfound++;
            }
        }
    }
    gi.Printf("^~^~^ SURFSCAN end, %d hidden surface(s) across all sentients\n", nfound);
    return qtrue;
}

// HZM coop [user 2026-08-24] QUICK GRENADE. Registered as +/- console commands because the usercmd
// button field has no free bits left (bit 13 was documented as the last one). See Player::TickCoopNade.
// HZM [omahawater 2026-12-22] coop_entdump [x y z [r]]: every entity within r (600) of a point, one line each: what
// stands there (a soldier hangs in mid-air over Omaha's beach in every test session: which entity is it?)
static qboolean G_CoopEntDumpCmd(gentity_t *ent)
{
    float x = gi.Argc() > 1 ? (float)atof(gi.Argv(1)) : 0.0f;
    float y = gi.Argc() > 2 ? (float)atof(gi.Argv(2)) : 0.0f;
    float z = gi.Argc() > 3 ? (float)atof(gi.Argv(3)) : 0.0f;
    float r = gi.Argc() > 4 ? (float)atof(gi.Argv(4)) : 600.0f;
    int   i, n = 0;

    gi.Printf("^~^~^ ENTDUMP begin at %.0f %.0f %.0f r %.0f\n", x, y, z, r);
    for (i = 0; i < globals.num_entities; i++) {
        gentity_t *e = &g_entities[i];
        Entity    *o;
        float      dx, dy, dz;

        if (!e->inuse || !e->entity) {
            continue;
        }
        o  = e->entity;
        dx = o->origin[0] - x;
        dy = o->origin[1] - y;
        dz = o->origin[2] - z;
        if (dx * dx + dy * dy + dz * dz > r * r) {
            continue;
        }
        gi.Printf(
            "^~^~^ ENTDUMP ent=%d class=%s targetname=%s model=%s origin=%.0f %.0f %.0f angles=%.0f %.0f client=%d solid=%d nodraw=%d parent=%d health=%.0f\n",
            i,
            o->getClassname(),
            o->targetname.length() ? o->targetname.c_str() : "<none>",
            o->model.length() ? o->model.c_str() : "<none>",
            o->origin[0],
            o->origin[1],
            o->origin[2],
            o->angles[0],
            o->angles[1],
            e->client ? 1 : 0,
            (int)e->solid,
            (e->s.renderfx & RF_DONTDRAW) ? 1 : 0,
            e->s.parent,
            o->health
        );
        n++;
    }
    gi.Printf("^~^~^ ENTDUMP end, %d entities\n", n);
    return qtrue;
}

static qboolean G_CoopNadeDownCmd(gentity_t *ent)
{
    if (ent && ent->entity && ent->entity->isSubclassOf(Player)) {
        ((Player *)ent->entity)->CoopNadeDown();
    }
    return qtrue;
}

static qboolean G_CoopNadeUpCmd(gentity_t *ent)
{
    if (ent && ent->entity && ent->entity->isSubclassOf(Player)) {
        ((Player *)ent->entity)->CoopNadeUp();
    }
    return qtrue;
}

// HZM coop [user 2026-09-04] QUICK-DRAW SIDEARM. A '+'/'-' PAIR, exactly like G_CoopNadeDownCmd /
// G_CoopNadeUpCmd above - the trailing key/time arguments the engine appends to a '+' command are
// simply ignored, which is why these are plain function pointers and not Events.
//
// REGISTERING HERE IS ONLY HALF THE WIRE. Both names are ALSO registered in cgame's commands[]
// (cgame/cg_consolecmds.c), which forwards each half with cgi.SendClientCommand. Without that half
// the bind is listen-host-only: CL_ForwardCommandToServer drops '-' silently and answers '+' with
// "Unknown command" (client/cl_main.cpp:1056-1074), and the host only appears to work because
// Cmd_ExecuteString reaches SV_GameCommand first when com_sv_running is set. That is bug-2460 and
// docs/TRAPS.md T22; +coopnade was the scar and has been fixed the same way.
static qboolean G_CoopSidearmDownCmd(gentity_t *ent)
{
    if (ent && ent->entity && ent->entity->isSubclassOf(Player)) {
        ((Player *)ent->entity)->CoopQDrawDown();
    }
    return qtrue;
}

static qboolean G_CoopSidearmUpCmd(gentity_t *ent)
{
    if (ent && ent->entity && ent->entity->isSubclassOf(Player)) {
        ((Player *)ent->entity)->CoopQDrawUp();
    }
    return qtrue;
}

// HZM coop [user 2026-08-24] engagement-distance histogram - see weaputils.cpp CoopShotDistRecord.
extern void CoopShotDistDump(void);
extern void CoopShotDistReset(void);

static qboolean G_CoopShotDistCmd(gentity_t *ent)
{
    if (gi.Argc() > 1 && !Q_stricmp(gi.Argv(1), "reset")) {
        CoopShotDistReset();
    } else {
        CoopShotDistDump();
    }
    return qtrue;
}

// HZM coop [eaanim101 2026-12-04] coop_scrthreads [top]: the live script-thread count (ScriptMaster::CoopThreadCounts),
// for the thread-leak checks of the test harnesses. Read only; developer 1 only.
static qboolean G_CoopScrThreadsCmd(gentity_t *ent)
{
    if (!developer->integer) {
        return qtrue;
    }
    Director.CoopThreadCounts(gi.Argc() > 1 ? atoi(gi.Argv(1)) : 12);
    return qtrue;
}

// HZM coop [bug-15106] coopdebrief <1|2>, sent by cgame (cg_coopdebrief.c DB_Report): 1 = this player is turning the
// challenge pages of the end-of-mission debrief, 2 = "Continue". The script reads self.coop_dbInput (debrief2.scr::db2_gate).
static qboolean G_CoopDebriefCmd(gentity_t *ent)
{
    int n = gi.Argc() > 1 ? atoi(gi.Argv(1)) : 0;

    if ((n == 1 || n == 2) && ent && ent->entity && ent->entity->isSubclassOf(Player)) {
        ent->entity->Vars()->SetVariable("coop_dbInput", n);
    }
    return qtrue;
}

consolecmd_t G_ConsoleCmds[] = {
    {"coopdebrief",     G_CoopDebriefCmd,     qtrue },
    {"coop_scrthreads", G_CoopScrThreadsCmd,  qtrue },
    {"coop_shotdump",   G_CoopShotDistCmd,    qtrue },
    {"+coopnade",      G_CoopNadeDownCmd,    qtrue },
    {"-coopnade",      G_CoopNadeUpCmd,      qtrue },
    // allclients MUST be qtrue on BOTH rows or G_ProcessClientCommand skips them entirely once
    // game.maxclients > 1 (gamecmds.cpp), i.e. on every server that is not solo.
    {"+coopsidearm",   G_CoopSidearmDownCmd, qtrue },
    {"-coopsidearm",   G_CoopSidearmUpCmd,   qtrue },
    {"coop_surfscan",   G_SurfScanCmd,        qtrue },
    {"coop_entdump",    G_CoopEntDumpCmd,     qtrue },
    //   command name       function             available in multiplayer?
    {"say",             G_SayCmd,             qtrue },
    {"eventlist",       G_EventListCmd,       qfalse},
    {"pendingevents",   G_PendingEventsCmd,   qfalse},
    {"eventhelp",       G_EventHelpCmd,       qfalse},
    {"dumpevents",      G_DumpEventsCmd,      qfalse},
    {"classevents",     G_ClassEventsCmd,     qfalse},
    {"dumpclassevents", G_DumpClassEventsCmd, qfalse},
    {"dumpallclasses",  G_DumpAllClassesCmd,  qtrue },
    {"classlist",       G_ClassListCmd,       qfalse},
    {"classtree",       G_ClassTreeCmd,       qfalse},
    {"cam",             G_CameraCmd,          qfalse},
    {"snd",             G_SoundCmd,           qfalse},
    {"showvar",         G_ShowVarCmd,         qfalse},
    {"levelvars",       G_LevelVarsCmd,       qfalse},
    {"gamevars",        G_GameVarsCmd,        qfalse},
    {"script",          G_ScriptCmd,          qfalse},
    // Added in 2.0
    {"reloadmap",       G_ReloadMap,          qfalse},
    // Added in OPM
    //====
    {"compilescript",   G_CompileScript,      qfalse},
    {"addbot",          G_AddBotCommand,      qfalse},
    {"removebot",       G_RemoveBotCommand,   qfalse},
#ifdef _DEBUG
    {"bot",             G_BotCommand,         qfalse},
#endif
    //====
    {NULL,              NULL,                 qfalse}
};

Container<commandmaster_t> commandMasters;

void G_InitConsoleCommands(void)
{
    consolecmd_t *cmds;

    //
    // the game server will interpret these commands, which will be automatically
    // forwarded to the server after they are not recognized locally
    //
    gi.AddCommand("give", NULL);
    gi.AddCommand("god", NULL);
    gi.AddCommand("notarget", NULL);
    gi.AddCommand("noclip", NULL);
    gi.AddCommand("kill", NULL);
    gi.AddCommand("script", NULL);
    gi.AddCommand("ready", NULL);
    gi.AddCommand("notready", NULL);
    gi.AddCommand("invprev", NULL);
    gi.AddCommand("invnext", NULL);
    gi.AddCommand("weapprev", NULL);
    gi.AddCommand("weapnext", NULL);
    gi.AddCommand("reload", NULL);
    gi.AddCommand("gameversion", NULL);
    gi.AddCommand("fov", NULL);
    gi.AddCommand("holster", NULL);
    gi.AddCommand("safeholster", NULL);
    gi.AddCommand("safezoom", NULL);
    gi.AddCommand("zoomoff", NULL);
    gi.AddCommand("join_team", NULL);
    gi.AddCommand("spectator", NULL);
    gi.AddCommand("primarydmweapon", NULL);
    gi.AddCommand("secondarydmweapon", NULL);
    gi.AddCommand("dmmessage", NULL);

    for (cmds = G_ConsoleCmds; cmds->command != NULL; cmds++) {
        gi.AddCommand(cmds->command, NULL);
    }
}

qboolean G_ConsoleCommand(void)
{
    gentity_t    *ent;
    qboolean      result;
    consolecmd_t *cmds;
    const char   *cmd;

    result = qfalse;
    try {
        ent = &g_entities[0];

        cmd = gi.Argv(0);

        for (cmds = G_ConsoleCmds; cmds->command != NULL; cmds++) {
            if (!Q_stricmp(cmd, cmds->command)) {
                return cmds->func(ent);
            }
        }

        if (cl_running->integer) {
            // Don't execute the command in multiplayer
            // otherwise, the command will be executed "by" the first client
            result = G_ProcessClientCommand(ent);
        }
    } catch (const char *error) {
        G_ExitWithError(error);
    }

    return result;
}

// HZM coop [bug-3903] progression sync upload (g_coopsync.cpp). Checked BEFORE G_ProcessClientCommand,
// which refuses every command until the Player entity exists - and the upload arrives before that.
qboolean G_CoopSync_Command(gentity_t *ent);

void G_ClientCommand(gentity_t *ent)
{
    try {
        if (ent && G_CoopSync_Command(ent)) {
            return;
        }
        if (ent && !G_ProcessClientCommand(ent)) {
            // anything that doesn't match a command will be a chat
            //G_Say( ent, false, true );
        }
    }

    catch (const char *error) {
        G_ExitWithError(error);
    }
}

qboolean G_ProcessClientCommand(gentity_t *ent)
{
    const char   *cmd;
    consolecmd_t *cmds;
    int           i;
    int           n;
    Player       *player;
    qboolean      allowDev;

    if (!ent || !ent->client || !ent->entity) {
        // not fully in game yet
        return qfalse;
    }

    // Added in 2.1
    //  Prevent players from messing with the server with developer commands
    allowDev = g_gametype->integer == GT_SINGLE_PLAYER;

    cmd = gi.Argv(0);

    player                = (Player *)ent->entity;
    player->m_lastcommand = cmd;

    for (cmds = G_ConsoleCmds; cmds->command != NULL; cmds++) {
        // if we have multiple clients and this command isn't allowed by multiple clients, skip it
        if ((game.maxclients > 1) && (!cmds->allclients)) {
            continue;
        }

        if (!Q_stricmp(cmd, cmds->command)) {
            return cmds->func(ent);
        }
    }

    if (Event::Exists(cmd)) {
        ConsoleEvent ev(cmd);
        ev.SetConsoleEdict(ent);

        n = gi.Argc();

        for (i = 1; i < n; i++) {
            ev.AddToken(gi.Argv(i));
        }

        if (!Q_stricmpn(cmd, "lod_", 4)) {
            if (!allowDev) {
                return false;
            }
            return LODModel.ProcessEvent(ev);
        } else if (!Q_stricmpn(cmd, "view", 4)) {
            if (!allowDev) {
                return false;
            }
            return Viewmodel.ProcessEvent(ev);
        } else {
            //
            // Added in OPM
            //
            Listener *master = G_FindMaster(cmd);
            if (master) {
                return master->ProcessEvent(ev);
            }
        }

        if (ent->entity->CheckEventFlags(&ev)) {
            return ent->entity->ProcessEvent(ev);
        }
    }

    return qfalse;
}

/*
==================
G_CreateMaster
==================
*/
void G_CreateMaster(const char *prefix, Listener *master)
{
    commandmaster_t commandMaster;

    int i;

    for (i = 1; i <= commandMasters.NumObjects(); i++) {
        const commandmaster_t& commandMaster = commandMasters.ObjectAt(i);
        if (!str::icmp(commandMaster.prefix, prefix)) {
            return;
        }
    }

    commandMaster.prefix = prefix;
    commandMaster.master = master;
    commandMasters.AddObject(commandMaster);
}

/*
==================
G_MasterMatches
==================
*/
bool G_MasterMatches(const commandmaster_t& commandMaster, const char *command)
{
    const char *s1, *s2;

    s2 = commandMaster.prefix;
    for (s1 = command; *s1 && *s2; s1++, s2++) {
        if (tolower(*s1) != tolower(*s2)) {
            return false;
        }
    }

    return *s1 == '_';
}

/*
==================
G_FindMaster
==================
*/
Listener *G_FindMaster(const char *command)
{
    int i;

    for (i = 1; i <= commandMasters.NumObjects(); i++) {
        const commandmaster_t& commandMaster = commandMasters.ObjectAt(i);
        if (G_MasterMatches(commandMaster, command)) {
            return commandMaster.master;
        }
    }

    return NULL;
}

/*
==================
Cmd_Say_f
==================
*/
void G_Say(gentity_t *ent, qboolean team, qboolean arg0)
{
    int         j;
    gentity_t  *other;
    const char *p;
    char        text[2048];

    if (gi.Argc() < 2 && !arg0) {
        return;
    }

    if (!ent->entity) {
        // just in case we're not joined yet.
        team = false;
    }

    if (!DM_FLAG(DF_MODELTEAMS | DF_SKINTEAMS)) {
        team = false;
    }

    if (team) {
        Com_sprintf(text, sizeof(text), "(%s): ", ent->client->pers.netname);
    } else {
        Com_sprintf(text, sizeof(text), "%s: ", ent->client->pers.netname);
    }

    if (arg0) {
        strcat(text, gi.Argv(0));
        strcat(text, " ");
        strcat(text, gi.Args());
    } else {
        p = gi.Args();

        if (*p == '"') {
            p++;
            strcat(text, p);
            text[strlen(text) - 1] = 0;
        } else {
            strcat(text, p);
        }
    }

    // don't let text be too long for malicious reasons
    if (strlen(text) > 150) {
        text[150] = 0;
    }

    strcat(text, "\n");

    if (dedicated->integer) {
        gi.SendServerCommand(0, "print \"%s\"", text);
    }

    for (j = 0; j < game.maxclients; j++) {
        other = &g_entities[j];
        if (!other->inuse || !other->client || !other->entity) {
            continue;
        }

        gi.SendServerCommand(0, "print \"%s\"", text);
    }
}

qboolean G_CameraCmd(gentity_t *ent)
{
    Event      *ev;
    const char *cmd;
    int         i;
    int         n;

    n = gi.Argc();
    if (!n) {
        gi.Printf("Usage: cam [command] [arg 1]...[arg n]\n");
        return qtrue;
    }

    cmd = gi.Argv(1);
    if (Event::Exists(cmd)) {
        ev = new Event(cmd);

        for (i = 2; i < n; i++) {
            ev->AddToken(gi.Argv(i));
        }

        CameraMan.ProcessEvent(ev);
    } else {
        gi.Printf("Unknown camera command '%s'.\n", cmd);
    }

    return qtrue;
}

qboolean G_SoundCmd(gentity_t *ent)
{
    Event      *ev;
    const char *cmd;
    int         i;
    int         n;

    n = gi.Argc();
    if (!n) {
        gi.Printf("Usage: snd [command] [arg 1]...[arg n]\n");
        return qtrue;
    }

    cmd = gi.Argv(1);
    if (Event::Exists(cmd)) {
        ev = new Event(cmd);

        for (i = 2; i < n; i++) {
            ev->AddToken(gi.Argv(i));
        }

        SoundMan.ProcessEvent(ev);
    } else {
        gi.Printf("Unknown sound command '%s'.\n", cmd);
    }

    return qtrue;
}

qboolean G_SayCmd(gentity_t *ent)
{
    G_Say(ent, false, false);

    return qtrue;
}

qboolean G_EventListCmd(gentity_t *ent)
{
    const char *mask;

    mask = NULL;
    if (gi.Argc() > 1) {
        mask = gi.Argv(1);
    }

    Event::ListCommands(mask);

    return qtrue;
}

qboolean G_PendingEventsCmd(gentity_t *ent)
{
    const char *mask;

    mask = NULL;
    if (gi.Argc() > 1) {
        mask = gi.Argv(1);
    }

    Event::PendingEvents(mask);

    return qtrue;
}

qboolean G_EventHelpCmd(gentity_t *ent)
{
    const char *mask;

    mask = NULL;
    if (gi.Argc() > 1) {
        mask = gi.Argv(1);
    }

    Event::ListDocumentation(mask, false);

    return qtrue;
}

qboolean G_DumpEventsCmd(gentity_t *ent)
{
    const char *mask;

    mask = NULL;
    if (gi.Argc() > 1) {
        mask = gi.Argv(1);
    }

    Event::ListDocumentation(mask, true);

    return qtrue;
}

qboolean G_ClassEventsCmd(gentity_t *ent)
{
    const char *className;

    className = NULL;
    if (gi.Argc() < 2) {
        gi.Printf("Usage: classevents [className]\n");
        className = gi.Argv(1);
    } else {
        className = gi.Argv(1);
        ClassEvents(className, qfalse);
    }
    return qtrue;
}

qboolean G_DumpClassEventsCmd(gentity_t *ent)
{
    const char *className;

    className = NULL;
    if (gi.Argc() < 2) {
        gi.Printf("Usage: dumpclassevents [className]\n");
        className = gi.Argv(1);
    } else {
        className = gi.Argv(1);
        ClassEvents(className, qtrue);
    }
    return qtrue;
}

qboolean G_DumpAllClassesCmd(gentity_t *ent)
{
    DumpAllClasses();
    return qtrue;
}

qboolean G_ClassListCmd(gentity_t *ent)
{
    listAllClasses();

    return qtrue;
}

qboolean G_ClassTreeCmd(gentity_t *ent)
{
    if (gi.Argc() > 1) {
        listInheritanceOrder(gi.Argv(1));
    } else {
        gi.SendServerCommand(ent - g_entities, "print \"Syntax: classtree [classname].\n\"");
    }

    return qtrue;
}

qboolean G_ShowVarCmd(gentity_t *ent)
{
    return qtrue;
}

void PrintVariableList(ScriptVariableList *list) {}

qboolean G_LevelVarsCmd(gentity_t *ent)
{
    gi.Printf("Level Variables\n");
    PrintVariableList(level.vars);

    return qtrue;
}

qboolean G_GameVarsCmd(gentity_t *ent)
{
    gi.Printf("Game Variables\n");
    PrintVariableList(game.vars);

    return qtrue;
}

qboolean G_ScriptCmd(gentity_t *ent)
{
    const char   *script;
    const char   *name;
    Entity       *scriptEnt;
    ConsoleEvent *event;
    int           numArgs;
    int           i;

    numArgs = gi.Argc();

    if (numArgs <= 1) {
        gi.Printf("Usage: script [filename]\n");
        return qtrue;
    }

    if (!sv_cheats->integer) {
        gi.Printf("command not available\n");
        return qtrue;
    }

    script = gi.Argv(1);
    if (*script == '*') {
        scriptEnt = static_cast<Entity *>(G_GetEntity(atoi(script + 1)));
    } else {
        scriptEnt = static_cast<Entity *>(G_FindTarget(0, script));
    }

    if (!scriptEnt) {
        gi.Printf("Could not find entity %s\n", script);
        return qtrue;
    }

    name = gi.Argv(2);
    if (!Event::Exists(name)) {
        gi.Printf("Unknown command '%s'.\n", name);
        return qtrue;
    }

    event = new ConsoleEvent(name);
    event->SetConsoleEdict(ent);

    for (i = 3; i < numArgs; i++) {
        event->AddToken(gi.Argv(i));
    }

    return scriptEnt->ProcessEvent(event);
}

qboolean G_ReloadMap(gentity_t *ent)
{
    char name[256];

    Com_sprintf(name, sizeof(name), "gamemap \"%s\"\n", level.mapname.c_str());
    gi.SendConsoleCommand(name);

    return qtrue;
}

qboolean G_CompileScript(gentity_t *ent)
{
    if (gi.Argc() <= 2) {
        gi.Printf("Usage: compilescript [filename] [output file]\n");
        return qfalse;
    }

    CompileAssemble(gi.Argv(1), gi.Argv(2));
    return qtrue;
}

qboolean G_AddBotCommand(gentity_t *ent)
{
    unsigned int numbots;
    unsigned int totalnumbots;
    int          clientNum = -1;

    if (gi.Argc() <= 1) {
        gi.Printf("Usage: addbot [numbots] [optional botname]\n");
        return qfalse;
    }

    numbots = atoi(gi.Argv(1));

    if (numbots > game.maxclients) {
        gi.Printf("addbot must be between 1-%d\n", game.maxclients);
        return qfalse;
    }

    totalnumbots = Q_min(numbots + sv_numbots->integer, game.maxclients);

    gi.cvar_set("sv_numbots", va("%d", totalnumbots));
    return qtrue;
}

qboolean G_RemoveBotCommand(gentity_t *ent)
{
    unsigned int numbots;
    unsigned int totalnumbots;

    if (gi.Argc() <= 1) {
        gi.Printf("Usage: removebot [numbots]\n");
        return qfalse;
    }

    numbots      = atoi(gi.Argv(1));
    totalnumbots = sv_numbots->integer - Q_min(numbots, sv_numbots->integer);

    gi.cvar_set("sv_numbots", va("%d", totalnumbots));
    return qtrue;
}

#ifdef _DEBUG

qboolean G_BotCommand(gentity_t *ent)
{
    const char    *command;
    BotController *bot;

    if (botManager.getControllerManager().getControllers().NumObjects() < 1) {
        gi.Printf("No bot spawned.\n");
        return qfalse;
    }

    if (gi.Argc() <= 1) {
        gi.Printf("Usage: bot [cmd] (arg1) (arg2) (arg3) ...\n");
        return qfalse;
    }

    bot = botManager.getControllerManager().getControllers().ObjectAt(1);

    command = gi.Argv(1);

    if (!Q_stricmp(command, "movehere")) {
        bot->GetMovement().MoveTo(ent->entity->origin);
    } else if (!Q_stricmp(command, "moveherenear")) {
        float rad = 256.0f;

        if (gi.Argc() > 2) {
            rad = atof(gi.Argv(2));
        }

        bot->GetMovement().MoveNear(ent->entity->origin, rad);
    } else if (!Q_stricmp(command, "avoidhere")) {
        float rad = 256.0f;

        if (gi.Argc() > 2) {
            rad = atof(gi.Argv(2));
        }

        bot->GetMovement().AvoidPath(ent->entity->origin, rad);
    } else if (!Q_stricmp(command, "telehere")) {
        bot->getControlledEntity()->setOrigin(ent->s.origin);
    }

    return qtrue;
}

#endif
