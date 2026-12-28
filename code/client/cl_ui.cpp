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

#include "client.h"

#include "../server/server.h"
#include "../renderercommon/tr_public.h"
#include "../qcommon/tiki.h"
#include "../qcommon/localization.h"
#include "../qcommon/q_version.h"

#include "cl_ui.h"
#include "cl_uigamespy.h"

#include <ctime>

static bool UI_HzmEscBoard(Menu *pMenu); // [HZM escmenu] defined before UI_MenuEscape

typedef struct {
    float             fadetime;
    float             starttime;
    float             endtime;
    float             alpha_start;
    float             alpha_end;
    UIReggedMaterial *material;
} intro_stage_t;

static qboolean             ui_hud;
static class UIFont        *globalFont;
static UIFloatingConsole   *fakk_console;
static UIFloatingDMConsole *dm_console;
static UIFloatingConsole   *developer_console;
static FakkMiniconsole     *mini_console;
static UIGMBox             *gmbox;
static UIDMBox             *dmbox;
static View3D              *view3d;
static Menu                *mainmenu;
static Menu                *hud_weapons;
static Menu                *hud_items;
static Menu                *hud_health;
static Menu                *hud_ammo;
static Menu                *hud_compass;
static Menu                *hud_boss;
static Menu                *crosshairhud;
static Menu                *missionLog;
qboolean                    server_loading;
static qboolean             server_loading_waiting;
static str                 *s_intermediateconsole;
static int                  ui_lastWeapHudState_Owned;
static int                  ui_lastWeapHudState_Equipped = 0xFFFF;
static int                  ui_weapHudTime;
static int                  ui_itemHudTime;
Menu                       *ui_pLoadingMenu;
static Menu                *ui_pConnectingMenu;

static_media_t ui_static_materials;
cvar_t        *cl_greenfps;
cvar_t        *ui_GunneryEvaluation;
cvar_t        *ui_GroinShots;
cvar_t        *ui_RightArmShots;
cvar_t        *ui_LeftArmShots;
cvar_t        *ui_RightLegShots;
cvar_t        *ui_LeftLegShots;
cvar_t        *ui_TorsoShots;
cvar_t        *ui_HeadShots;
cvar_t        *ui_NumEnemysKilled;
cvar_t        *ui_NumObjectsDestroyed;
cvar_t        *ui_NumHitsTaken;
cvar_t        *ui_PreferredWeapon;
cvar_t        *ui_Accuracy;
cvar_t        *ui_NumObjectives;
cvar_t        *ui_NumComplete;
cvar_t        *ui_NumHits;
cvar_t        *ui_NumShotsFired;
cvar_t        *ui_gotmedal;
cvar_t        *ui_success;
cvar_t        *ui_failed;
cvar_t        *ui_returnmenu;
cvar_t        *ui_skip_eamovie;
cvar_t        *ui_skip_titlescreen;
cvar_t        *ui_skip_legalscreen;
cvar_t        *ui_titlescreen_fadein;
cvar_t        *ui_titlescreen_fadeout;
cvar_t        *ui_titlescreen_stay;
cvar_t        *ui_legalscreen_fadein;
cvar_t        *ui_legalscreen_fadeout;
cvar_t        *ui_legalscreen_stay;
cvar_t        *ui_drawcoords;
cvar_t        *ui_minicon;
cvar_t        *ui_gmbox;
cvar_t        *ui_consoleposition;
cvar_t        *ui_inventoryfile;
cvar_t        *ui_console;
cvar_t        *ui_newvidmode;
cvar_t        *ui_crosshair;
cvar_t        *ui_compass;
cvar_t        *ui_weaponsbar;
cvar_t        *ui_weaponsbartime;
cvar_t        *ui_itemsbar;
cvar_t        *ui_health_start;
cvar_t        *ui_health_end;
cvar_t        *ui_gmboxspam;
cvar_t        *ui_debugload;
static cvar_t *cl_loadProbe; // HZM coop [user 2026-09-26] loading-screen probe (UI_LoadProbe_*, above UI_TestUpdateScreen)
static cvar_t *cl_memorial;          // HZM coop [user 2026-09-27] launch memorial - see UI_MemorialStart
static cvar_t *cl_memorialSkip;
static cvar_t *cl_memorialSkipAfter;
static cvar_t *cl_memorialTimes;
static void    UI_MemorialDraw(void); // defined with the memorial, above CL_FinishedIntro
#define HZM_MEMORIAL_STAGE_IN   20 // cls.startStage values of the launch memorial (after the retail 1-10)
#define HZM_MEMORIAL_STAGE_HOLD 21
#define HZM_MEMORIAL_STAGE_OUT  22
static cvar_t *ui_loadHints;    // HZM coop [user 2026-09-26] loading-screen hints (UI_LoadHints_*): -1 auto, 0 off, 1 on
static cvar_t *ui_loadHintSecs; // seconds per hint (3-60)
static cvar_t *ui_loadRedrawMs; // HZM [2026-09-27] min ms between loading-screen redraws from UI_LoadResource (16-1000)
static cvar_t *ui_loadHintNav;
// HZM coop [user 2026-09-28] LOADING-SCREEN ART POOL (UI_LoadArt_*): -1 auto, 0 off, 1 on
static cvar_t *ui_loadArt;  // HZM [user 2026-09-27] LEFT/RIGHT page the loading hints (UI_LoadHints_Nav): -1 auto, 0 off, 1 on
static qboolean s_uiNoLoadDraw; // HZM bug-3015: TRUE while the renderer (re)registers or the UI realigns - no loading draw
static void    UI_LoadHints_SetWidgets(qboolean enable); // defined with UI_LoadHints_*, used by UI_ServerLoaded
cvar_t        *sound_overlay;
cvar_t        *ui_compass_scale;
cvar_t        *coop_compassBarLive; // HZM coop - top compass bar band height (px) published by cgame, 0 = not live

static intro_stage_t intro_stage;
static char          server_mapname[64];
static UIListCtrl   *scoreboardlist;
static Menu         *scoreboard_menu;
static float         scoreboard_x;
static float         scoreboard_y;
static float         scoreboard_w;
static float         scoreboard_h;
static qboolean      scoreboard_header;
cvar_t              *cl_playintro;
cvar_t              *cl_movieaudio;
static unsigned int  startCountLow;
static unsigned int  startCountHigh;
static unsigned int  loadCountLow;
static unsigned int  loadCountHigh;
static unsigned int  loadCount;
static unsigned int  lastTime   = 0;
static unsigned int  updateTime = 0;
static unsigned int  loadNumber;
static unsigned int  totalLoadTime;
static unsigned int  currentLoadTime;
unsigned char        UIListCtrlItem[8];

static const float maxWidthRes  = 1920;
static const float maxHeightRes = 1080;

inventory_t              client_inv;
bind_t                   client_bind;
static str               scoreboard_menuname;
static str               ui_sCurrentLoadingMenu;
static Container<Menu *> hudList;

const UColor UWhiteChatMessageColor(0.75, 0.75, 0.75);
const UColor URedChatMessageColor(1.0, 0.25, 0.25);
const UColor UGreenChatMessageColor(0.0, 1.0, 0.25, 1.0);

void UI_MultiplayerMenuWidgetsUpdate(void);
void UI_MultiplayerMainMenuWidgetsUpdate(void);
void UI_MainMenuWidgetsUpdate(void);

static UIRect2D getDefaultGMBoxRectangle(void);
static UIRect2D getDefaultDMBoxRectangle(void);

class ConsoleHider : public Listener
{
public:
    CLASS_PROTOTYPE(ConsoleHider);

    void HideConsole(Event *ev);
    void DeadConsole(Event *ev);
};

CLASS_DECLARATION(Listener, ConsoleHider, NULL) {
    {&UIFloatingWindow::W_ClosePressed, &ConsoleHider::HideConsole},
    {&W_Destroyed,                      &ConsoleHider::DeadConsole},
    {NULL,                              NULL                      }
};

void ConsoleHider::HideConsole(Event *ev)
{
    UI_CloseConsole();
}

void ConsoleHider::DeadConsole(Event *ev)
{
    if (fakk_console && !fakk_console->IsDying()) {
        delete fakk_console;
        fakk_console = NULL;
    }
}

static ConsoleHider s_consolehider;

/*
====================
ConsoleCommandHandler
====================
*/
static void ConsoleCommandHandler(const char *txt)
{
    Cbuf_AddText(txt);
}

/*
====================
getDefaultConsoleRectangle
====================
*/
static UIRect2D getDefaultConsoleRectangle(void)
{
    float    f[4];
    int      i;
    UIRect2D rect;

    if (sscanf(ui_consoleposition->string, "%f %f %f %f", &f[0], &f[1], &f[2], &f[3]) == 4) {
        for (i = 0; i < 4; i++) {
            f[i] = floor(f[i]);
        }

        rect.pos.x       = f[0] - uid.vidWidth;
        rect.pos.y       = f[1] - uid.vidHeight;
        rect.size.width  = f[2] + 50.0;
        rect.size.height = f[3] + 50.0;
    } else {
        rect.pos.x       = 25.0;
        rect.pos.y       = 25.0;
        rect.size.width  = (uid.vidWidth - 50);
        rect.size.height = (uid.vidHeight / 2);
    }

    return rect;
}

class DMConsoleHider : public Listener
{
public:
    CLASS_PROTOTYPE(DMConsoleHider);

    void HideDMConsole(Event *ev);
    void DeadDMConsole(Event *ev);
};

CLASS_DECLARATION(Listener, DMConsoleHider, NULL) {
    {&UIFloatingWindow::W_ClosePressed, &DMConsoleHider::HideDMConsole},
    {&W_Deactivated,                    &DMConsoleHider::HideDMConsole},
    {&W_Destroyed,                      &DMConsoleHider::DeadDMConsole},
    {NULL,                              NULL                          }
};

void DMConsoleHider::HideDMConsole(Event *ev)
{
    UI_CloseDMConsole();
}

void DMConsoleHider::DeadDMConsole(Event *ev)
{
    if (dm_console && !dm_console->IsDying()) {
        delete dm_console;
        dm_console = NULL;
    }
}

static DMConsoleHider s_dmconsolehider;

/*
====================
GetClientState
====================
*/
static void GetClientState(uiClientState_t *state)
{
    state->connectPacketCount = clc.connectPacketCount;
    state->connState          = clc.state;
    Q_strncpyz(state->servername, clc.servername, sizeof(state->servername));
    Q_strncpyz(state->updateInfoString, cls.updateInfoString, sizeof(state->updateInfoString));
    Q_strncpyz(state->messageString, clc.serverMessage, sizeof(state->messageString));
    state->clientNum = cl.snap.ps.clientNum;
}

/*
====================
LAN_LoadCachedServers
====================
*/
void LAN_LoadCachedServers(void)
{
    int          size;
    fileHandle_t fileIn;
    cls.numglobalservers = cls.nummplayerservers = cls.numfavoriteservers = 0;
    cls.numGlobalServerAddresses                                          = 0;
    if (FS_SV_FOpenFileRead("servercache.dat", &fileIn)) {
        FS_Read(&cls.numglobalservers, sizeof(int), fileIn);
        FS_Read(&cls.nummplayerservers, sizeof(int), fileIn);
        FS_Read(&cls.numfavoriteservers, sizeof(int), fileIn);
        FS_Read(&size, sizeof(int), fileIn);
        if (size == sizeof(cls.globalServers) + sizeof(cls.favoriteServers) + sizeof(cls.mplayerServers)) {
            FS_Read(&cls.globalServers, sizeof(cls.globalServers), fileIn);
            FS_Read(&cls.mplayerServers, sizeof(cls.mplayerServers), fileIn);
            FS_Read(&cls.favoriteServers, sizeof(cls.favoriteServers), fileIn);
        } else {
            cls.numglobalservers = cls.nummplayerservers = cls.numfavoriteservers = 0;
            cls.numGlobalServerAddresses                                          = 0;
        }
        FS_FCloseFile(fileIn);
    }
}

/*
====================
LAN_SaveServersToCache
====================
*/
void LAN_SaveServersToCache(void)
{
    int          size;
    fileHandle_t fileOut = FS_SV_FOpenFileWrite("servercache.dat");
    FS_Write(&cls.numglobalservers, sizeof(int), fileOut);
    FS_Write(&cls.nummplayerservers, sizeof(int), fileOut);
    FS_Write(&cls.numfavoriteservers, sizeof(int), fileOut);
    size = sizeof(cls.globalServers) + sizeof(cls.favoriteServers) + sizeof(cls.mplayerServers);
    FS_Write(&size, sizeof(int), fileOut);
    FS_Write(&cls.globalServers, sizeof(cls.globalServers), fileOut);
    FS_Write(&cls.mplayerServers, sizeof(cls.mplayerServers), fileOut);
    FS_Write(&cls.favoriteServers, sizeof(cls.favoriteServers), fileOut);
    FS_FCloseFile(fileOut);
}

/*
====================
LAN_ResetPings
====================
*/
static void LAN_ResetPings(int source)
{
    int           count, i;
    serverInfo_t *servers = NULL;
    count                 = 0;

    switch (source) {
    case AS_LOCAL:
        servers = &cls.localServers[0];
        count   = MAX_OTHER_SERVERS;
        break;
    case AS_MPLAYER:
        servers = &cls.mplayerServers[0];
        count   = MAX_OTHER_SERVERS;
        break;
    case AS_GLOBAL:
        servers = &cls.globalServers[0];
        count   = MAX_GLOBAL_SERVERS;
        break;
    case AS_FAVORITES:
        servers = &cls.favoriteServers[0];
        count   = MAX_OTHER_SERVERS;
        break;
    }
    if (servers) {
        for (i = 0; i < count; i++) {
            servers[i].ping = -1;
        }
    }
}

/*
====================
LAN_AddServer
====================
*/
static int LAN_AddServer(int source, const char *name, const char *address)
{
    int           max, *count, i;
    netadr_t      adr;
    serverInfo_t *servers = NULL;
    max                   = MAX_OTHER_SERVERS;
    count                 = NULL;

    switch (source) {
    case AS_LOCAL:
        count   = &cls.numlocalservers;
        servers = &cls.localServers[0];
        break;
    case AS_MPLAYER:
        count   = &cls.nummplayerservers;
        servers = &cls.mplayerServers[0];
        break;
    case AS_GLOBAL:
        max     = MAX_GLOBAL_SERVERS;
        count   = &cls.numglobalservers;
        servers = &cls.globalServers[0];
        break;
    case AS_FAVORITES:
        count   = &cls.numfavoriteservers;
        servers = &cls.favoriteServers[0];
        break;
    }
    if (servers && *count < max) {
        NET_StringToAdr(address, &adr, NA_IP);
        for (i = 0; i < *count; i++) {
            if (NET_CompareAdr(servers[i].adr, adr)) {
                break;
            }
        }
        if (i >= *count) {
            servers[*count].adr = adr;
            Q_strncpyz(servers[*count].hostName, name, sizeof(servers[*count].hostName));
            servers[*count].visible = qtrue;
            (*count)++;
            return 1;
        }
        return 0;
    }
    return -1;
}

/*
====================
LAN_RemoveServer
====================
*/
static void LAN_RemoveServer(int source, const char *addr)
{
    int          *count, i;
    serverInfo_t *servers = NULL;
    count                 = NULL;
    switch (source) {
    case AS_LOCAL:
        count   = &cls.numlocalservers;
        servers = &cls.localServers[0];
        break;
    case AS_MPLAYER:
        count   = &cls.nummplayerservers;
        servers = &cls.mplayerServers[0];
        break;
    case AS_GLOBAL:
        count   = &cls.numglobalservers;
        servers = &cls.globalServers[0];
        break;
    case AS_FAVORITES:
        count   = &cls.numfavoriteservers;
        servers = &cls.favoriteServers[0];
        break;
    }
    if (servers) {
        netadr_t comp;
        NET_StringToAdr(addr, &comp, NA_IP);
        for (i = 0; i < *count; i++) {
            if (NET_CompareAdr(comp, servers[i].adr)) {
                int j = i;
                while (j < *count - 1) {
                    Com_Memcpy(&servers[j], &servers[j + 1], sizeof(servers[j]));
                    j++;
                }
                (*count)--;
                break;
            }
        }
    }
}

/*
====================
LAN_GetServerCount
====================
*/
static int LAN_GetServerCount(int source)
{
    switch (source) {
    case AS_LOCAL:
        return cls.numlocalservers;
        break;
    case AS_MPLAYER:
        return cls.nummplayerservers;
        break;
    case AS_GLOBAL:
        return cls.numglobalservers;
        break;
    case AS_FAVORITES:
        return cls.numfavoriteservers;
        break;
    }
    return 0;
}

/*
====================
LAN_GetLocalServerAddressString
====================
*/
static void LAN_GetServerAddressString(int source, int n, char *buf, int buflen)
{
    switch (source) {
    case AS_LOCAL:
        if (n >= 0 && n < MAX_OTHER_SERVERS) {
            Q_strncpyz(buf, NET_AdrToString(cls.localServers[n].adr), buflen);
            return;
        }
        break;
    case AS_MPLAYER:
        if (n >= 0 && n < MAX_OTHER_SERVERS) {
            Q_strncpyz(buf, NET_AdrToString(cls.mplayerServers[n].adr), buflen);
            return;
        }
        break;
    case AS_GLOBAL:
        if (n >= 0 && n < MAX_GLOBAL_SERVERS) {
            Q_strncpyz(buf, NET_AdrToString(cls.globalServers[n].adr), buflen);
            return;
        }
        break;
    case AS_FAVORITES:
        if (n >= 0 && n < MAX_OTHER_SERVERS) {
            Q_strncpyz(buf, NET_AdrToString(cls.favoriteServers[n].adr), buflen);
            return;
        }
        break;
    }
    buf[0] = '\0';
}

/*
====================
LAN_GetServerInfo
====================
*/
static void LAN_GetServerInfo(int source, int n, char *buf, int buflen)
{
    char          info[MAX_STRING_CHARS];
    serverInfo_t *server = NULL;
    info[0]              = '\0';
    switch (source) {
    case AS_LOCAL:
        if (n >= 0 && n < MAX_OTHER_SERVERS) {
            server = &cls.localServers[n];
        }
        break;
    case AS_MPLAYER:
        if (n >= 0 && n < MAX_OTHER_SERVERS) {
            server = &cls.mplayerServers[n];
        }
        break;
    case AS_GLOBAL:
        if (n >= 0 && n < MAX_GLOBAL_SERVERS) {
            server = &cls.globalServers[n];
        }
        break;
    case AS_FAVORITES:
        if (n >= 0 && n < MAX_OTHER_SERVERS) {
            server = &cls.favoriteServers[n];
        }
        break;
    }
    if (server && buf) {
        buf[0] = '\0';
        Info_SetValueForKey(info, "hostname", server->hostName);
        Info_SetValueForKey(info, "mapname", server->mapName);
        Info_SetValueForKey(info, "clients", va("%i", server->clients));
        Info_SetValueForKey(info, "sv_maxclients", va("%i", server->maxClients));
        Info_SetValueForKey(info, "ping", va("%i", server->ping));
        Info_SetValueForKey(info, "minping", va("%i", server->minPing));
        Info_SetValueForKey(info, "maxping", va("%i", server->maxPing));
        Info_SetValueForKey(info, "game", server->game);
        Info_SetValueForKey(info, "gametype", va("%i", server->gameType));
        Info_SetValueForKey(info, "nettype", va("%i", server->netType));
        Info_SetValueForKey(info, "addr", NET_AdrToString(server->adr));
        Q_strncpyz(buf, info, buflen);
    } else {
        if (buf) {
            buf[0] = '\0';
        }
    }
}

/*
====================
LAN_GetServerPing
====================
*/
static int LAN_GetServerPing(int source, int n)
{
    serverInfo_t *server = NULL;
    switch (source) {
    case AS_LOCAL:
        if (n >= 0 && n < MAX_OTHER_SERVERS) {
            server = &cls.localServers[n];
        }
        break;
    case AS_MPLAYER:
        if (n >= 0 && n < MAX_OTHER_SERVERS) {
            server = &cls.mplayerServers[n];
        }
        break;
    case AS_GLOBAL:
        if (n >= 0 && n < MAX_GLOBAL_SERVERS) {
            server = &cls.globalServers[n];
        }
        break;
    case AS_FAVORITES:
        if (n >= 0 && n < MAX_OTHER_SERVERS) {
            server = &cls.favoriteServers[n];
        }
        break;
    }
    if (server) {
        return server->ping;
    }
    return -1;
}

/*
====================
LAN_GetServerPtr
====================
*/
static serverInfo_t *LAN_GetServerPtr(int source, int n)
{
    switch (source) {
    case AS_LOCAL:
        if (n >= 0 && n < MAX_OTHER_SERVERS) {
            return &cls.localServers[n];
        }
        break;
    case AS_MPLAYER:
        if (n >= 0 && n < MAX_OTHER_SERVERS) {
            return &cls.mplayerServers[n];
        }
        break;
    case AS_GLOBAL:
        if (n >= 0 && n < MAX_GLOBAL_SERVERS) {
            return &cls.globalServers[n];
        }
        break;
    case AS_FAVORITES:
        if (n >= 0 && n < MAX_OTHER_SERVERS) {
            return &cls.favoriteServers[n];
        }
        break;
    }
    return NULL;
}

/*
====================
LAN_CompareServers
====================
*/
static int LAN_CompareServers(int source, int sortKey, int sortDir, int s1, int s2)
{
    int           res;
    serverInfo_t *server1, *server2;

    server1 = LAN_GetServerPtr(source, s1);
    server2 = LAN_GetServerPtr(source, s2);
    if (!server1 || !server2) {
        return 0;
    }

    res = 0;
    switch (sortKey) {
    case SORT_HOST:
        res = Q_stricmp(server1->hostName, server2->hostName);
        break;

    case SORT_MAP:
        res = Q_stricmp(server1->mapName, server2->mapName);
        break;
    case SORT_CLIENTS:
        if (server1->clients < server2->clients) {
            res = -1;
        } else if (server1->clients > server2->clients) {
            res = 1;
        } else {
            res = 0;
        }
        break;
    case SORT_GAME:
        if (server1->gameType < server2->gameType) {
            res = -1;
        } else if (server1->gameType > server2->gameType) {
            res = 1;
        } else {
            res = 0;
        }
        break;
    case SORT_PING:
        if (server1->ping < server2->ping) {
            res = -1;
        } else if (server1->ping > server2->ping) {
            res = 1;
        } else {
            res = 0;
        }
        break;
    }

    if (sortDir) {
        if (res < 0) {
            return 1;
        }
        if (res > 0) {
            return -1;
        }
        return 0;
    }
    return res;
}

/*
====================
LAN_GetPingQueueCount
====================
*/
static int LAN_GetPingQueueCount(void)
{
    return (CL_GetPingQueueCount());
}

/*
====================
LAN_ClearPing
====================
*/
static void LAN_ClearPing(int n)
{
    CL_ClearPing(n);
}

/*
====================
LAN_GetPing
====================
*/
static void LAN_GetPing(int n, char *buf, int buflen, int *pingtime)
{
    CL_GetPing(n, buf, buflen, pingtime);
}

/*
====================
LAN_GetPingInfo
====================
*/
static void LAN_GetPingInfo(int n, char *buf, int buflen)
{
    CL_GetPingInfo(n, buf, buflen);
}

/*
====================
LAN_MarkServerVisible
====================
*/
static void LAN_MarkServerVisible(int source, int n, qboolean visible)
{
    if (n == -1) {
        int           count  = MAX_OTHER_SERVERS;
        serverInfo_t *server = NULL;
        switch (source) {
        case AS_LOCAL:
            server = &cls.localServers[0];
            break;
        case AS_MPLAYER:
            server = &cls.mplayerServers[0];
            break;
        case AS_GLOBAL:
            server = &cls.globalServers[0];
            count  = MAX_GLOBAL_SERVERS;
            break;
        case AS_FAVORITES:
            server = &cls.favoriteServers[0];
            break;
        }
        if (server) {
            for (n = 0; n < count; n++) {
                server[n].visible = visible;
            }
        }

    } else {
        switch (source) {
        case AS_LOCAL:
            if (n >= 0 && n < MAX_OTHER_SERVERS) {
                cls.localServers[n].visible = visible;
            }
            break;
        case AS_MPLAYER:
            if (n >= 0 && n < MAX_OTHER_SERVERS) {
                cls.mplayerServers[n].visible = visible;
            }
            break;
        case AS_GLOBAL:
            if (n >= 0 && n < MAX_GLOBAL_SERVERS) {
                cls.globalServers[n].visible = visible;
            }
            break;
        case AS_FAVORITES:
            if (n >= 0 && n < MAX_OTHER_SERVERS) {
                cls.favoriteServers[n].visible = visible;
            }
            break;
        }
    }
}

/*
=======================
LAN_ServerIsVisible
=======================
*/
static int LAN_ServerIsVisible(int source, int n)
{
    switch (source) {
    case AS_LOCAL:
        if (n >= 0 && n < MAX_OTHER_SERVERS) {
            return cls.localServers[n].visible;
        }
        break;
    case AS_MPLAYER:
        if (n >= 0 && n < MAX_OTHER_SERVERS) {
            return cls.mplayerServers[n].visible;
        }
        break;
    case AS_GLOBAL:
        if (n >= 0 && n < MAX_GLOBAL_SERVERS) {
            return cls.globalServers[n].visible;
        }
        break;
    case AS_FAVORITES:
        if (n >= 0 && n < MAX_OTHER_SERVERS) {
            return cls.favoriteServers[n].visible;
        }
        break;
    }
    return qfalse;
}

/*
=======================
LAN_UpdateVisiblePings
=======================
*/
qboolean LAN_UpdateVisiblePings(int source)
{
    return CL_UpdateVisiblePings_f(source);
}

/*
====================
LAN_GetServerStatus
====================
*/
int LAN_GetServerStatus(const char *serverAddress, char *serverStatus, int maxLen)
{
    return CL_ServerStatus(serverAddress, serverStatus, maxLen);
}

/*
====================
CL_GetGlConfig
====================
*/
static void CL_GetGlconfig(glconfig_t *config)
{
    *config = cls.glconfig;
}

/*
====================
CL_GetClipboardData
====================
*/
static void CL_GetClipboardData(char *buf, int buflen)
{
    char *cbd;

    cbd = Sys_GetClipboardData();

    if (!cbd) {
        *buf = 0;
        return;
    }

    Q_strncpyz(buf, cbd, buflen);

    Z_Free(cbd);
}

/*
====================
Key_KeynumToStringBuf
====================
*/
static void Key_KeynumToStringBuf(int keynum, char *buf, int buflen)
{
    Q_strncpyz(buf, Key_KeynumToString(keynum), buflen);
}

/*
====================
Key_GetBindingBuf
====================
*/
static void Key_GetBindingBuf(int keynum, char *buf, int buflen)
{
    const char *value;

    value = Key_GetBinding(keynum);
    if (value) {
        Q_strncpyz(buf, value, buflen);
    } else {
        *buf = 0;
    }
}

/*
====================
GetConfigString
====================
*/
static int GetConfigString(int index, char *buf, int size)
{
    int offset;

    if (index < 0 || index >= MAX_CONFIGSTRINGS) {
        return qfalse;
    }

    offset = cl.gameState.stringOffsets[index];
    if (!offset) {
        if (size) {
            buf[0] = 0;
        }
        return qfalse;
    }

    Q_strncpyz(buf, cl.gameState.stringData + offset, size);

    return qtrue;
}

/*
====================
FloatAsInt
====================
*/
static int FloatAsInt(float f)
{
    int temp;

    *(float *)&temp = f;

    return temp;
}

qboolean UI_usesUniqueCDKey(void)
{
    return qfalse;
}

/*
====================
getDefaultConsoleRectangle
====================
*/
static UIRect2D getDefaultDMConsoleRectangle(void)
{
    float    f[4];
    int      i;
    UIRect2D rect;

    if (sscanf(ui_consoleposition->string, "%f %f %f %f", &f[0], &f[1], &f[2], &f[3]) == 4) {
        for (i = 0; i < 4; i++) {
            f[i] = floor(f[i]);
        }

        rect.pos.x       = f[0] - uid.vidWidth;
        rect.pos.y       = f[1] - uid.vidHeight;
        rect.size.width  = f[2] + 50.0;
        rect.size.height = f[3] + 50.0;
    } else {
        rect.pos.x       = 0;
        rect.pos.y       = uid.vidHeight * 0.58;
        rect.size.width  = uid.vidWidth;
        rect.size.height = uid.vidHeight * 0.415;
    }

    return rect;
}

/*
====================
getDefaultConsoleRectangle
====================
*/
static UIRect2D getQuickMessageDMConsoleRectangle(void)
{
    float    f[4];
    int      i;
    UIRect2D rect;

    if (sscanf(ui_consoleposition->string, "%f %f %f %f", &f[0], &f[1], &f[2], &f[3]) == 4) {
        for (i = 0; i < 4; i++) {
            f[i] = floor(f[i]);
        }

        rect.pos.x       = f[0] - uid.vidWidth;
        rect.pos.y       = f[1] - uid.vidHeight;
        rect.size.width  = f[2] + 50.0;
        rect.size.height = f[3] + 50.0;
    } else {
        rect.pos.x      = 0;
        rect.pos.y      = uid.vidHeight * 0.66;
        rect.size.width = uid.vidWidth;
        // Fixed in 2.0
        //  Was 38.0 in 1.11 and below
        //  This prevents characters to be seen from the DM console
        //  in the quick message console
        rect.size.height = 36.0 * uid.scaleRes[1];
    }

    return rect;
}

/*
====================
UI_DMMessageModesMatch
====================
*/
static qboolean UI_DMMessageModesMatch(int iMode)
{
    qboolean bQuickMessage = qfalse;

    if (iMode && (iMode != 300 || dm_console->GetQuickMessageMode())) {
        if (iMode < 0) {
            bQuickMessage = qtrue;
            iMode         = -iMode;
        }

        if (dm_console->GetQuickMessageMode() == bQuickMessage) {
            return dm_console->GetMessageMode() == iMode;
        } else {
            return qfalse;
        }
    } else {
        return qtrue;
    }
}

/*
====================
UI_SetDMConsoleMode
====================
*/
static void UI_SetDMConsoleMode(int iMode)
{
    qboolean bQuickMessage;

    if (UI_DMMessageModesMatch(iMode)) {
        return;
    }

    bQuickMessage = qfalse;

    if (iMode < 0) {
        bQuickMessage = qtrue;
        iMode         = -iMode;
    }

    if (iMode == 300) {
        iMode = dm_console->GetMessageMode();
    }

    if (dm_console->GetQuickMessageMode()) {
        if (!bQuickMessage) {
            dm_console->setFrame(getDefaultDMConsoleRectangle());
            dm_console->SetQuickMessageMode(qfalse);
        }
    } else {
        if (bQuickMessage) {
            dm_console->setFrame(getQuickMessageDMConsoleRectangle());
            dm_console->SetQuickMessageMode(bQuickMessage);
        }
    }

    dm_console->SetMessageMode(iMode);

    if (bQuickMessage) {
        if (iMode == 100) {
            dm_console->setTitle(Sys_LV_CL_ConvertString("Quick Chat (Press Enter to send) : Messaging to All"));
        } else if (iMode == 200) {
            dm_console->setTitle(Sys_LV_CL_ConvertString("Quick Chat (Press Enter to send) : Messaging to Team"));
        } else {
            dm_console->setTitle(
                va("%s %i", Sys_LV_CL_ConvertString("Quick Chat (Press Enter to send) : Messaging to Client"), iMode)
            );
        }
    } else {
        if (iMode == 100) {
            dm_console->setTitle(Sys_LV_CL_ConvertString(
                "Chat Window (Enter to send/close) (all|team|private to change mode) : Messaging to All"
            ));
        } else if (iMode == 200) {
            dm_console->setTitle(Sys_LV_CL_ConvertString(
                "Chat Window (Enter to send/close) (all|team|private to change mode) : Messaging to Team"
            ));
        } else {
            dm_console->setTitle(
                va("%s %i",
                   Sys_LV_CL_ConvertString(
                       "Chat Window (Enter to send/close) (all|team|private to change mode) : Messaging to Client"
                   ),
                   iMode)
            );
        }
    }
}

static void DMConsoleCommandHandler(const char *txt)
{
    int  iMode;
    char szStringOut[1024];

    iMode = 0;

    if (dm_console->GetMessageMode() != 100) {
        if (dm_console->GetMessageMode() == 200) {
            iMode = -1;
        } else {
            iMode = dm_console->GetMessageMode();
        }
    }

    Com_sprintf(szStringOut, sizeof(szStringOut), "dmmessage %i %s\n", iMode, txt);
    CL_AddReliableCommand(szStringOut, qfalse);
}

/*
====================
getScreenWidth
====================
*/
static float getScreenWidth()
{
    if (uid.bHighResScaling) {
        return maxWidthRes;
    } else {
        return uid.vidWidth;
    }
}

/*
====================
getNewConsole
====================
*/
UIFloatingConsole *getNewConsole()
{
    const char *consoleName = va("%s console version %s", PRODUCT_NAME, PRODUCT_VERSION);

    UIFloatingConsole *console = new UIFloatingConsole;
    console->Create(NULL, getDefaultConsoleRectangle(), consoleName, UWindowColor, UHudColor);
    console->setConsoleHandler(ConsoleCommandHandler);
    console->setConsoleBackground(UBlack, 0.8f);
    console->setShow(false);
    console->Connect(&s_consolehider, UIFloatingWindow::W_ClosePressed, UIFloatingWindow::W_ClosePressed);
    console->Connect(&s_consolehider, W_Destroyed, W_Destroyed);

    return console;
}

/*
====================
getNewDMConsole
====================
*/
UIFloatingDMConsole *getNewDMConsole()
{
    UIFloatingDMConsole *console = new UIFloatingDMConsole;
    Event               *event;

    console->Create(
        NULL,
        getDefaultDMConsoleRectangle(),
        "Chat Window (Enter to send/close) (all|team|private to change message mode) : Messaging to All",
        UWindowColor,
        UHudColor
    );

    console->setConsoleHandler(DMConsoleCommandHandler);
    console->setConsoleBackground(UBlack, 0.8f);
    console->setShow(false);
    console->Connect(&s_dmconsolehider, UIFloatingWindow::W_ClosePressed, UIFloatingWindow::W_ClosePressed);
    console->Connect(&s_dmconsolehider, W_Destroyed, W_Destroyed);

    event = new Event(EV_Widget_Disable);
    console->PassEventToWidget("closebutton", event);

    event = new Event(EV_Widget_Disable);
    console->PassEventToWidget("minimizebutton", event);

    return console;
}

/*
====================
UI_CompassBarTop

HZM coop [user 2026-09-13] top compass bar. cgame publishes the bar's band height in real pixels in
coop_compassBarLive while the bar is live (coop session, player pref on), else 0. The kill feed / chat
box moves down by exactly that much and the round hud_compass ring is hidden. Clamped because any
server may stuff a coop_* cvar; cgame rewrites a wrong value on its next frame.
====================
*/
static float UI_CompassBarTop(void)
{
    int live;

    if (!coop_compassBarLive) {
        return 0.0f;
    }
    live = coop_compassBarLive->integer;
    if (live <= 0) {
        return 0.0f;
    }
    if (live > uid.vidHeight / 8) {
        live = uid.vidHeight / 8;
    }
    return (float)live;
}

/*
====================
getDefaultGMBoxRectangle
====================
*/
static UIRect2D getDefaultGMBoxRectangle(void)
{
    UIRect2D dmRect = getDefaultDMBoxRectangle();
    float    height = uid.vidHeight * ui_compass_scale->value * 0.25f;
    float    y      = dmRect.size.height + dmRect.pos.y;

    if (height < y) {
        height = y;
    }

    return UIRect2D(20.0f, height, (getScreenWidth() - 20) * uid.scaleRes[0], 128.0f * uid.scaleRes[1]);
}

/*
====================
getDefaultDMBoxRectangle
====================
*/
static UIRect2D getDefaultDMBoxRectangle(void)
{
    float width;
    float screenWidth = getScreenWidth();

    width = screenWidth * uid.scaleRes[0] * ui_compass_scale->value * 0.2f;

    // HZM coop [user 2026-09-13] top compass bar: y was a hard 0. UI_CompassBarTop is 0 unless the bar is live,
    // so this is the stock rectangle; gmbox and UI_GetObjectivesTop follow the shift through their max().
    return UIRect2D(width, UI_CompassBarTop(), (screenWidth - (width + 192.0f)) * uid.scaleRes[0], 120.0f * uid.scaleRes[1]);
}

/*
====================
UI_GetObjectivesTop
====================
*/
float UI_GetObjectivesTop(void)
{
    return getDefaultGMBoxRectangle().pos.y;
}

/*
====================
UI_GetObjectivesTop
====================
*/
void UI_GetHighResolutionScale(vec2_t scale)
{
    if (uid.bHighResScaling) {
        scale[0] = uid.scaleRes[0];
        scale[1] = uid.scaleRes[1];
    } else {
        scale[0] = scale[1] = 1.0;
    }
}

/*
====================
UI_ShowHudList
====================
*/
void UI_ShowHudList(void)
{
    for (int i = 1; i <= hudList.NumObjects(); i++) {
        hudList.ObjectAt(i)->ForceShow();
    }
}

/*
====================
UI_HideHudList
====================
*/
void UI_HideHudList(void)
{
    for (int i = 1; i <= hudList.NumObjects(); i++) {
        hudList.ObjectAt(i)->ForceHide();
    }
}

/*
====================
UI_DisplayHudList
====================
*/
void UI_DisplayHudList(void)
{
    for (int i = 1; i <= hudList.NumObjects(); i++) {
        Menu     *pMenu   = hudList.ObjectAt(i);
        UIWidget *pWidget = pMenu->GetContainerWidget();

        pMenu->ForceShow();
        pWidget->Display(uWinMan.getFrame(), 1.0);
    }
}

/*
====================
UI_PrintConsole
====================
*/
void UI_PrintConsole(const char *msg)
{
    const UColor *pColor = NULL;
    const char   *pszString;
    char          szBlah[1024];
    qboolean      bPrintedDMBox = qfalse;

    pszString = msg;

    if (*pszString > 0 && (unsigned char)*pszString < MESSAGE_MAX) {
        qboolean bNormalMessage = qfalse;
        qboolean bDMMessage     = qfalse;
        qboolean bBold          = qfalse;
        qboolean bDeathMessage  = qfalse;

        switch (*pszString) {
        case MESSAGE_YELLOW:
            bNormalMessage = qtrue;
            pColor         = &UHudColor;
            break;
        case MESSAGE_CHAT_WHITE:
            bDMMessage = qtrue;
            pColor     = &UWhiteChatMessageColor;
            break;
        case MESSAGE_WHITE:
            bBold  = qtrue;
            pColor = &UWhite;
            break;
        case MESSAGE_CHAT_RED:
            bDeathMessage = MESSAGE_CHAT_RED;
            pColor        = &URedChatMessageColor;
            break;
        case MESSAGE_CHAT_GREEN:
            bDeathMessage = MESSAGE_CHAT_GREEN;
            pColor        = &UGreenChatMessageColor;
            break;
        }

        pszString++;

        //
        // print to the deathmatch console
        //
        if (dm_console && !bNormalMessage) {
            if (bDMMessage) {
                dm_console->AddDMMessageText(pszString, pColor);
            } else {
                dm_console->AddText(pszString, pColor);
            }
        }

        //
        // print to the deathmatch message box
        //
        if (dmbox) {
            // Changed in OPM
            //  Avoid touching/copying buffers
            /*
            if (bDMMessage) {
                *szString = MESSAGE_CHAT_WHITE;
                dmbox->Print(szString);
            } else if (bDeathMessage) {
                *szString = bDeathMessage;
                dmbox->Print(szString);
            }
            */

            // HZM coop [v1.10.57] demo overlay toggles: the kill feed (1) and the chat (2) each on their own
            if ((bDMMessage && CL_DemoEd_OverlayOn(1)) || (bDeathMessage && !bDMMessage && CL_DemoEd_OverlayOn(0))) {
                dmbox->Print(msg);
                bPrintedDMBox = qtrue;
            } else if (bDMMessage || bDeathMessage) {
                bPrintedDMBox = qtrue; // hidden, not moved to the game message box
            }
        }

        //
        // print to the game message box
        //
        if (gmbox && !bPrintedDMBox) {
            if (bBold) {
                // Changed in OPM
                //  Avoid touching/copying buffers
                //*szString = MESSAGE_WHITE;
                //gmbox->Print(szString);

                gmbox->Print(msg);
                uii.Snd_PlaySound("objective_text");
            } else {
                gmbox->Print(pszString);
            }

            if (!ui_gmboxspam->integer) {
                return;
            }

            if (!bDMMessage) {
                Q_strncpyz(szBlah, "Game Message: ", sizeof(szBlah));
                Q_strcat(szBlah, sizeof(szBlah), pszString);
                pszString = szBlah;
            }
        }
    }

    if (*pszString == '\a') {
        pszString++;
        if (mini_console) {
            mini_console->Print(pszString);
            return;
        }
    }

    if (fakk_console) {
        if (s_intermediateconsole) {
            fakk_console->AddText(*s_intermediateconsole, NULL);
            delete s_intermediateconsole;
            s_intermediateconsole = NULL;
        }

        fakk_console->AddText(pszString, pColor);

        if (mini_console) {
            mini_console->Print(pszString);
        }
    } else {
        if (!s_intermediateconsole) {
            s_intermediateconsole = new str;
        }

        *s_intermediateconsole = msg;
    }
}

/*
====================
UI_PrintDeveloperConsole
====================
*/
void UI_PrintDeveloperConsole(const char *msg)
{
    if (!developer_console) {
        return;
    }

    developer_console->AddText(msg, NULL);
}

/*
====================
UI_UpdateContinueGame
====================
*/
void UI_UpdateContinueGame(void)
{
    cvar_t     *var;
    const char *name;
    const char *archive_name;
    int         length;
    Event      *event;

    var  = Cvar_Get("g_lastsave", "", 0);
    name = var->string;

    if (*name) {
        archive_name = Com_GetArchiveFileName(name, "sav");
        length       = FS_ReadFileEx(archive_name, NULL, qtrue);

        if (length != -1) {
            event = new Event(EV_Widget_Enable);
            menuManager.PassEventToWidget("continue game", event);

            event = new Event(EV_Widget_Disable);
            menuManager.PassEventToWidget("new game", event);
            return;
        }

        Cvar_Set("g_lastsave", "");
    }

    event = new Event(EV_Widget_Disable);
    menuManager.PassEventToWidget("continue game", event);

    event = new Event(EV_Widget_Enable);
    menuManager.PassEventToWidget("new game", event);
}

// HZM coop [bug-11617] a menu by this name is loaded (the mod's coop_byojoin, else the caller falls back to stock)
qboolean UI_MenuExists(const char *name)
{
    return menuManager.FindMenu(name) ? qtrue : qfalse;
}

/*
====================
UI_MenuActive
====================
*/
qboolean UI_MenuActive(void)
{
    return menuManager.CurrentMenu() != NULL;
}

qboolean CL_UIBindActive(void)
{
    return UI_BindActive() ? qtrue : qfalse;
}

/*
====================
CL_PadCursorOnAdjustWidget

[HZM padnav-fix] sdl_input.c asks: is the menu cursor on a slider / check box? (then the left stick navigates focus)
====================
*/
qboolean CL_PadCursorOnAdjustWidget(void)
{
    return uWinMan.PadCursorOnAdjustWidget() ? qtrue : qfalse;
}

/*
====================
UI_FocusMenuIfExists
====================
*/
void UI_FocusMenuIfExists(void)
{
    Menu *currentMenu;
    int   r_mode;

    currentMenu = menuManager.CurrentMenu();
    r_mode      = Cvar_VariableValue("r_mode");

    if (currentMenu) {
        IN_MouseOn();

        if (view3d->IsActive()) {
            uWinMan.DeactivateCurrentControl();
        }

        currentMenu->ActivateMenu();

        if (ui_newvidmode->integer == -1) {
            Cvar_Get("ui_newvidmode", va("%d", r_mode), CVAR_RESETSTRING);
            Cvar_SetValue("ui_newvidmode", r_mode);
        }
    } else {
        UI_ActivateView3D();
        IN_MouseOff();
        Cvar_SetValue("ui_newvidmode", -1);
    }
}

/*
====================
UI_OpenConsole
====================
*/
void UI_OpenConsole(void)
{
    if (!fakk_console) {
        return;
    }

    fakk_console->setShow(true);
    uWinMan.ActivateControl(fakk_console);
    IN_MouseOn();
}

/*
====================
UI_OpenConsole
====================
*/
qboolean UI_ConsoleIsVisible(void)
{
    return fakk_console && fakk_console->IsVisible();
}

/*
====================
UI_ConsoleIsOpen
====================
*/
qboolean UI_ConsoleIsOpen(void)
{
    return fakk_console && fakk_console->IsVisible() && fakk_console->IsActive();
}

/*
====================
UI_CloseConsole
====================
*/
void UI_CloseConsole(void)
{
    if (fakk_console && fakk_console->getShow()) {
        fakk_console->setShow(false);
    }
    UI_FocusMenuIfExists();
}

/*
====================
UI_ToggleConsole
====================
*/
void UI_ToggleConsole(void)
{
    if (!fakk_console) {
        return;
    }

    if (fakk_console->IsVisible()) {
        UI_CloseConsole();
    } else {
        UI_OpenConsole();
    }
}

/*
====================
UI_OpenDMConsole
====================
*/
void UI_OpenDMConsole(int iMode)
{
    if (!dm_console) {
        return;
    }

    UI_SetDMConsoleMode(iMode);
    dm_console->setShow(true);
    uWinMan.ActivateControl(dm_console);
    IN_MouseOff();
}

/*
====================
UI_CloseDMConsole
====================
*/
void UI_CloseDMConsole(void)
{
    if (dm_console && dm_console->getShow()) {
        dm_console->setShow(false);
    }
    UI_FocusMenuIfExists();
}

/*
====================
UI_ToggleDMConsole
====================
*/
void UI_ToggleDMConsole(int iMode)
{
    if (!dm_console) {
        return;
    }

    if (dm_console->IsVisible()) {
        if (UI_DMMessageModesMatch(iMode)) {
            UI_CloseDMConsole();
        } else {
            UI_OpenDMConsole(iMode);
        }
    } else {
        UI_OpenDMConsole(iMode);
    }
}

/*
====================
UI_OpenDeveloperConsole
====================
*/
void UI_OpenDeveloperConsole(void)
{
    if (!developer_console) {
        return;
    }

    developer_console->setShow(true);
    uWinMan.ActivateControl(developer_console);
    IN_MouseOn();
}

/*
====================
UI_CloseDeveloperConsole
====================
*/
void UI_CloseDeveloperConsole(void)
{
    if (developer_console && developer_console->getShow()) {
        developer_console->setShow(false);
    }
    UI_FocusMenuIfExists();
}

/*
====================
UI_ToggleDeveloperConsole_f
====================
*/
void UI_ToggleDeveloperConsole_f(void)
{
    if (!developer_console) {
        return;
    }

    if (developer_console->IsThisOrChildActive()) {
        UI_CloseDeveloperConsole();
    } else {
        UI_OpenDeveloperConsole();
    }
}

/*
====================
UI_KeyEvent
====================
*/
void UI_KeyEvent(int key, unsigned int time)
{
    uWinMan.KeyEvent(key, time);
}

/*
====================
UI_CharEvent
====================
*/
void UI_CharEvent(int ch)
{
    uWinMan.CharEvent(ch);
}

/*
====================
UI_ClearBackground
====================
*/
void UI_ClearBackground(void)
{
    re.Set2DWindow(0, 0, uid.vidWidth, uid.vidHeight, 0, uid.vidWidth, uid.vidHeight, 0, -1, 1);
    re.Scissor(0, 0, uid.vidWidth, uid.vidHeight);
    re.SetColor(g_color_table[0]);
    re.DrawBox(0, 0, uid.vidWidth, uid.vidHeight);
    re.SetColor(NULL);
}

/*
====================
UI_ActivateView3D
====================
*/
void UI_ActivateView3D(void)
{
    if (!view3d) {
        return;
    }

    view3d->setShow(true);
    uWinMan.ActivateControl(view3d);
}

/*
====================
UI_DrawIntro
====================
*/
void UI_DrawIntro(void)
{
    if (clc.state == CA_CINEMATIC) {
        view3d->setShow(true);
        return;
    }

    view3d->setShow(false);
    UI_ClearBackground();

    if (cls.startStage >= HZM_MEMORIAL_STAGE_IN) {
        UI_MemorialDraw(); // HZM launch memorial
        return;
    }

    if (cls.startStage < 3 || cls.startStage >= 12) {
        return;
    }

    if (intro_stage.material->GetMaterial()) {
        float  swidth;
        float  sheight;
        vec4_t color;

        VectorSet4(color, 1, 1, 1, 1);
        if (intro_stage.fadetime) {
            float frac;

            frac     = Q_clamp_float((cls.realtime - intro_stage.starttime) / intro_stage.fadetime, 0, 1);
            color[0] = color[1] = color[2] =
                intro_stage.alpha_start + frac * (intro_stage.alpha_end - intro_stage.alpha_start);
        }

        swidth  = view3d->getFrame().getMaxX();
        sheight = view3d->getFrame().getMaxY();

        re.SetColor(color);

        re.DrawStretchPic(0.0, 0.0, swidth, sheight, 0.0, 0.0, 1.0, 1.0, intro_stage.material->GetMaterial());
        re.SetColor(NULL);
    }

    if (cls.realtime >= intro_stage.endtime) {
        CL_FinishedStartStage();
    }
}

/*
====================
UI_MenuUp
====================
*/
qboolean UI_MenuUp()
{
    return menuManager.CurrentMenu() != NULL;
}

/*
====================
UI_FullscreenMenuUp
====================
*/
qboolean UI_FullscreenMenuUp()
{
    Menu *currentMenu = menuManager.CurrentMenu();

    if (currentMenu) {
        return currentMenu->isFullscreen();
    }

    return qfalse;
}

/*
====================
UI_Update

Updates the UI.
====================
*/
/*
====================
UI_ApplyHudFadeAlpha

HZM coop - HUD fade: apply the cgame-computed chrome alpha (published in ui_hudAlpha by
CG_UpdateHudFade, activity-driven) to the fading panels. The COMPASS is exempt by user
design (always fully visible); weapon bar/items/boss manage their own show timers.
====================
*/
static void UI_SetMenuWidgetsAlpha(Menu *pMenu, float a)
{
    int i;

    if (!pMenu) {
        return;
    }
    // a Menu is a FLAT list of sibling widgets (GetContainerWidget() returns only item #1,
    // NOT a parent of the rest - bug-253), so the fade must touch every item; each widget's
    // own children then inherit through Display()'s parent_alpha chain. Uses the post-Motion
    // MULTIPLIER, not m_alpha - urc 'fadein' widgets (hud_items) rewrite m_alpha every frame
    // once their intro fade finished and stomped the first implementation (bug-255).
    for (i = 1; i <= pMenu->m_itemlist.NumObjects(); i++) {
        pMenu->m_itemlist.ObjectAt(i)->SetHudFadeMul(a);
    }
}

static void UI_ApplyHudFadeAlpha(void)
{
    static cvar_t *pHudAlpha = NULL;
    float          fHudA;

    if (!pHudAlpha) {
        pHudAlpha = Cvar_Get("ui_hudAlpha", "1", 0);
    }
    fHudA = pHudAlpha->value;
    if (fHudA < 0.0f) {
        fHudA = 0.0f;
    } else if (fHudA > 1.0f) {
        fHudA = 1.0f;
    }

    {   // HZM coop - Hardcore host rule: a health-only alpha the cgame publishes (ui_hudHealthAlpha, default 1 = no
        // effect). The health bar takes the lower of the two, so the calm fade still works when it is 1.
        static cvar_t *pHealthA = NULL;
        float          fHealthA = fHudA;
        if (!pHealthA) {
            pHealthA = Cvar_Get("ui_hudHealthAlpha", "1", 0);
        }
        if (pHealthA->value < fHealthA) {
            fHealthA = (pHealthA->value < 0.0f) ? 0.0f : pHealthA->value;
        }
        UI_SetMenuWidgetsAlpha(hud_health, fHealthA);
    }
    UI_SetMenuWidgetsAlpha(hud_ammo, fHudA);
    UI_SetMenuWidgetsAlpha(hud_weapons, fHudA);
    UI_SetMenuWidgetsAlpha(hud_items, fHudA); // "available mission gadgets" icons

    // ui_addhud panels (hud_score, coop_objectives, ...) fade too - EXCEPT interaction
    // prompts, which must stay readable the moment they appear regardless of calm.
    for (int i = 1; i <= hudList.NumObjects(); i++) {
        Menu *pM = hudList.ObjectAt(i);
        if (!pM || !pM->m_name.icmp("coop_jeepEnter")) {
            continue;
        }
        UI_SetMenuWidgetsAlpha(pM, fHudA);
    }
}

// HZM coop [srvperf 2026-10-04] "update available" line on the main menu.
// updater.ps1 writes the newest release version it has SEEN (plain text, e.g. "1.10.13") to
// <fs_homepath>/maintt/coop_latest_seen.txt - a LOCAL file: the game makes no network call for this. It is read once,
// then compared against coop_modVersion (set by the mod's ui/coop_version.cfg via autoexec) whenever that cvar
// changes; coop_updateNotice is the text ui/main.urc's updateNotice label shows ("" draws nothing). Comparing against
// the RUNNING mod (not the updater's installed manifest) keeps a dev deploy newer than the release quiet. Each half is
// inert alone: an older exe never opens the file, an older updater never writes it, an older mod has no label.
static int UI_HzmVerCmp(const char *a, const char *b)
{
    for (int i = 0; i < 4; i++) {
        int va = 0, vb = 0;

        while (*a && (*a < '0' || *a > '9')) {
            a++;
        }
        while (*b && (*b < '0' || *b > '9')) {
            b++;
        }
        while (*a >= '0' && *a <= '9') {
            va = va * 10 + (*a++ - '0');
            if (va > 99999) {
                va = 99999;
            }
        }
        while (*b >= '0' && *b <= '9') {
            vb = vb * 10 + (*b++ - '0');
            if (vb > 99999) {
                vb = 99999;
            }
        }
        if (va != vb) {
            return va > vb ? 1 : -1;
        }
    }
    return 0;
}

static void UI_HzmUpdateNotice(void)
{
    static qboolean read    = qfalse;
    static int      lastMod  = -1;
    static int      lastAuto = -1;
    static char     latest[16];
    static cvar_t  *modVer;
    static cvar_t  *autoUpd;

    if (!read) {
        void *buf = NULL;
        int   len;

        read      = qtrue;
        latest[0] = 0;
        modVer    = Cvar_Get("coop_modVersion", "", 0);
        Cvar_Get("coop_updateNotice", "", 0);
        // [user 2026-12-22] Coop Options > Automatic Updates. updater.ps1 reads the saved value before the game starts
        autoUpd   = Cvar_Get("coop_autoUpdate", "1", CVAR_ARCHIVE);
        len = FS_ReadFileEx("coop_latest_seen.txt", &buf, qtrue);
        if (len > 0 && buf) {
            // digits and dots only, leading digit, at most 15 chars - anything else leaves the notice off
            const char *s = (const char *)buf;
            int         n = 0;

            while (n < len && n < (int)sizeof(latest) - 1 && ((s[n] >= '0' && s[n] <= '9') || s[n] == '.')) {
                latest[n] = s[n];
                n++;
            }
            latest[n] = 0;
            if (!(latest[0] >= '0' && latest[0] <= '9') || (n < len && s[n] != '\r' && s[n] != '\n' && s[n] != ' ')) {
                latest[0] = 0;
            }
        }
        if (buf) {
            FS_FreeFile(buf);
        }
    }

    if (!latest[0] || !modVer || (modVer->modificationCount == lastMod && autoUpd->modificationCount == lastAuto)) {
        return;
    }
    lastMod  = modVer->modificationCount;
    lastAuto = autoUpd->modificationCount;
    if (modVer->string[0] && UI_HzmVerCmp(latest, modVer->string) > 0) {
        Cvar_Set(
            "coop_updateNotice",
            va(autoUpd->integer ? "Update v%s available - restart from the desktop shortcut"
                                : "Update v%s available - Automatic updates are off (Options, then Gameplay and its SETUP key)",
               latest)
        );
    } else {
        Cvar_Set("coop_updateNotice", "");
    }
}

void UI_Update(void)
{
    Menu    *currentMenu;
    UIRect2D frame;

    re.SetRenderTime(cls.realtime);
    CL_FillUIDef();
    CL_UINextMouseButtons(&uid.mouseX, &uid.mouseY, &uid.mouseFlags); // HZM coop [bug-14774] clicks made inside a long frame
    uWinMan.ServiceEvents();
    UI_HzmUpdateNotice(); // HZM coop - "update available" line (local file, see above)
    {   // HZM [v1.10.40] user: "when you enter a lobby you have to hit esc first because the main menu cursor is always on the
        // screen" - on every path into a map (host, join, between missions) a menu from before the load was still on the stack:
        // nothing drawn, but the GUI mouse stayed on and ate the input until ESC popped it. On the edge into CA_ACTIVE (the
        // load is over, before any server stufftext runs) whatever is left is closed and the mouse goes back to the game.
        // [v1.10.41b] the edge test never fired: the load cinematic keeps server_loading set past CA_ACTIVE, and
        // UI_FinishLoadingScreen_f closes the menus WITHOUT IN_MouseOff. Now a watchdog: in a live game, a GUI mouse
        // with no menu, console, DM console, inventory or bind capture open is released (and logged once per map).
        static int s_hzmLogged = 0;
        if (clc.state != CA_ACTIVE) {
            s_hzmLogged = 0;
        } else if (!server_loading && in_guimouse && !menuManager.CurrentMenu() && !UI_ConsoleIsVisible()
                   && !(dm_console && dm_console->IsVisible()) && !(developer_console && developer_console->IsVisible())
                   && !UI_HzmInventoryOpen() && !UI_BindActive()) {
            if (!s_hzmLogged) {
                Com_Printf("^~^~^ UIACTIVE GUI mouse on with nothing open in game - released\n");
                s_hzmLogged = 1;
            }
            UI_ActivateView3D();
            IN_MouseOff();
        }
    }

    // HZM coop [user 2026-09-13] top compass bar: when cgame changes the band, re-apply the gmbox and DM box
    // frames the way UI_ResolutionChange does, so the bar toggles live without a vid_restart. Nothing runs
    // while the band stays 0.
    {
        static float lastCompassBarTop = 0.0f;
        float        compassBarTop     = UI_CompassBarTop();

        if (compassBarTop != lastCompassBarTop) {
            lastCompassBarTop = compassBarTop;
            if (gmbox) {
                frame = getDefaultGMBoxRectangle();
                gmbox->setFrame(frame);
            }
            if (dmbox) {
                frame = getDefaultDMBoxRectangle();
                dmbox->setFrame(frame);
            }
        }
    }

    //
    // draw the base HUD when in-game
    //
    if (cls.no_menus && clc.state == CA_ACTIVE) {
        view3d->setShow(true);
        frame = uWinMan.getFrame();
        view3d->Display(frame, 1.0);

        if (ui_hud && !view3d->LetterboxActive() && CL_DemoEd_HudMode() == 0) {
            UI_ApplyHudFadeAlpha(); // HZM coop - HUD fade (m_alpha rides into the Displays below)

            // draw the health hud
            if (hud_health) {
                hud_health->ForceShow();
                frame = uWinMan.getFrame();
                hud_health->GetContainerWidget()->Display(frame, 1.0);
            }

            // draw the ammo hud
            if (hud_ammo) {
                hud_ammo->ForceShow();
                frame = uWinMan.getFrame();
                hud_ammo->GetContainerWidget()->Display(frame, 1.0);
            }

            // draw the compass hud (HZM coop [user 2026-09-13]: not while the top compass bar replaces it)
            if (hud_compass && !UI_CompassBarTop()) {
                hud_compass->ForceShow();
                frame = uWinMan.getFrame();
                hud_compass->GetContainerWidget()->Display(frame, 1.0);
            }
        }

        return;
    }

    if (fakk_console) {
        if (ui_minicon->integer) {
            // toggle the mini-console
            if (mini_console) {
                mini_console->setRealShow(fakk_console->getShow() ^ 1);
            }
        } else if (mini_console) {
            mini_console->setRealShow(false);
        }
    }

    // HZM coop - demo editor HUD modes (KP Minus): 1 = player names only, 2 = nothing. The ui_addhud
    // panels and the weapon / item bars are hidden on the change and given back when it returns to 0.
    {
        static int s_iDemoHud = 0;
        int        iDemoHud   = CL_DemoEd_HudMode();
        if (iDemoHud != s_iDemoHud) {
            if (iDemoHud) {
                UI_HideHudList();
                if (hud_weapons) {
                    hud_weapons->ForceHide();
                }
                if (hud_items) {
                    hud_items->ForceHide();
                }
            } else if (ui_hud) {
                UI_ShowHudList();
            }
            s_iDemoHud = iDemoHud;
        }
    }

    if (gmbox) {
        gmbox->setRealShow(CL_DemoEd_HudMode() == 0);
    }

    if (dmbox) {
        dmbox->setRealShow(CL_DemoEd_HudMode() == 0);
    }

    currentMenu = menuManager.CurrentMenu();

    if (currentMenu == menuManager.FindMenu("main")) {
        UI_MainMenuWidgetsUpdate();
    } else if (currentMenu
               && !str::cmp(currentMenu->m_name, "dm_main")) {
        // HZM coop (bug-720): match by NAME (not FindMenu pointer - duplicate-named menus made the pointer
        // compare fail) and also drive the coop ESC menu's vote row.
        UI_MultiplayerMainMenuWidgetsUpdate();
    }

    // don't care about the intro
    if (!CL_FinishedIntro()) {
        UI_DrawIntro();
    } else if (!server_loading && (clc.state == CA_CONNECTING || clc.state == CA_CHALLENGING) && ui_pConnectingMenu) {
        view3d->setShow(false);
        UI_ClearBackground();

        if (UI_BindActive()) {
            Menu *bindMenu = menuManager.FindMenu("controls");

            if (bindMenu) {
                Event *event = new Event(EV_UIFakkBindList_StopBind);
                bindMenu->PassEventToWidget("bindlist", event);
            } else {
                uWinMan.SetBindActive(NULL);
            }
        }

        if (clc.connectStartTime >= cls.realtime - 1000 * cl_connect_timeout->integer) {
            if (currentMenu != ui_pConnectingMenu) {
                UI_ForceMenuOff(true);
                UI_DeactiveFloatingWindows();
                UI_ForceMenu("connecting");
                uWinMan.showCursor(true);
            }
        } else {
            Com_Printf("\nConnect to server timed out\n");
            UI_ForceMenuOff(true);
            Cbuf_AddText("disconnect;pushmenu servertimeout");
        }
    } else {
        if (currentMenu && currentMenu->isFullscreen() && (!server_loading || !ui_pLoadingMenu)) {
            if (com_sv_running->integer && clc.state == CA_ACTIVE) {
                Com_FakePause();
            }

            view3d->setShow(false);
        } else if (!server_loading) {
            if (clc.state <= CA_PRIMED) {
                view3d->setShow(false);
                UI_ClearBackground();
            } else if (clc.state == CA_ACTIVE || clc.state == CA_CINEMATIC) {
                // [HZM escmenu] single player: the in-game ESC board pauses the mission like the stock fullscreen main
                // menu did, but leaves the (frozen) game view on screen behind its dim. MP / coop never pause here.
                if (com_sv_running->integer && clc.state == CA_ACTIVE && cg_gametype && !cg_gametype->integer
                    && UI_HzmEscBoard(currentMenu)) {
                    Com_FakePause();
                } else {
                    Com_FakeUnpause();
                }
                view3d->setShow(true);
            } else {
                UI_ClearBackground();
                view3d->setShow(false);
            }
        } else {
            view3d->setShow(false);
            UI_ClearBackground();

            if (UI_BindActive()) {
                Menu *bindMenu = menuManager.FindMenu("controls");

                if (bindMenu) {
                    Event *event = new Event(EV_UIFakkBindList_StopBind);
                    bindMenu->PassEventToWidget("bindlist", event);
                }
            } else {
                uWinMan.SetBindActive(NULL);
            }

            if (ui_pLoadingMenu) {
                if (currentMenu != ui_pLoadingMenu) {
                    UI_ForceMenuOff(true);
                    UI_DeactiveFloatingWindows();
                    UI_ForceMenu(ui_sCurrentLoadingMenu);
                    uWinMan.showCursor(false);
                }

                if (!developer->integer && UI_ConsoleIsVisible()) {
                    UI_CloseConsole();
                }
            } else if (ui_static_materials.loading) {
                ui_static_materials.loading->GetMaterial();
            }
        }
    }

    // Hide the HUD when necessary
    if (!ui_hud || clc.state != CA_ACTIVE || view3d->LetterboxActive() || (currentMenu && currentMenu->isFullscreen())
        || server_loading || ((cl.snap.ps.pm_flags & PMF_NO_HUD) || (cl.snap.ps.pm_flags & PMF_INTERMISSION))
        || CL_DemoEd_HudMode() != 0) { // HZM coop - clean HUD / demo HUD modes: the weapon bar a kit re-issue pops up stays hidden too
        if (crosshairhud) {
            crosshairhud->ForceHide();
        }
        if (hud_weapons) {
            hud_weapons->ForceHide();
            ui_weapHudTime = 0;
        }
        if (hud_items) {
            hud_items->ForceHide();
            ui_itemHudTime = 0;
        }
        if (hud_health) {
            hud_health->ForceHide();
        }
        if (hud_ammo) {
            hud_ammo->ForceHide();
        }
        if (hud_compass) {
            hud_compass->ForceHide();
        }
        if (hud_boss) {
            hud_boss->ForceHide();
        }

        UI_HideHudList();
    } else {
        if (crosshairhud) {
            if (ui_crosshair->integer && cl.snap.ps.stats[STAT_CROSSHAIR]) {
                crosshairhud->ForceShow();
            } else {
                crosshairhud->ForceHide();
            }
        }

        //
        // show and highlight all weapons that the player holds
        //

        //
        // try to show the weapons bar
        //
        if (hud_weapons) {
            if (ui_weaponsbar->integer && !(cl.snap.ps.pm_flags & PMF_NO_WEAPONBAR)) {
                int iEquippedDiff = 0;
                int iOwnedDiff    = 0;

                if (ui_weaponsbar->integer == 2) {
                    ui_weapHudTime = cls.realtime + ui_weaponsbartime->value;
                } else if (ui_weaponsbar->integer != 3 && ui_itemHudTime && hud_items->isVisible()) {
                    ui_weapHudTime = 0;
                }

                if (ui_lastWeapHudState_Owned != cl.snap.ps.stats[STAT_WEAPONS]
                    || ui_lastWeapHudState_Equipped != cl.snap.ps.stats[STAT_EQUIPPED_WEAPON]) {
                    iOwnedDiff    = cl.snap.ps.stats[STAT_WEAPONS] ^ ui_lastWeapHudState_Owned & 0x3F;
                    iEquippedDiff = (ui_lastWeapHudState_Equipped ^ cl.snap.ps.stats[STAT_EQUIPPED_WEAPON]) & 0x3F;

                    // if we have different equipment, reset the weapons hud time
                    if (iOwnedDiff || iEquippedDiff) {
                        ui_weapHudTime = cls.realtime + ui_weaponsbartime->integer;
                    }
                }

                //
                // show weapons that the player holds
                //
                if (iOwnedDiff) {
                    if (iOwnedDiff & 1) {
                        if (cl.snap.ps.stats[STAT_WEAPONS] & 1) {
                            Event *event = new Event(EV_Widget_Disable);
                            hud_weapons->PassEventToWidget("pistol_empty", event);
                        } else {
                            Event *event = new Event(EV_Widget_Enable);
                            hud_weapons->PassEventToWidget("pistol_empty", event);
                        }
                    }
                    if (iOwnedDiff & 2) {
                        if (cl.snap.ps.stats[STAT_WEAPONS] & 2) {
                            Event *event = new Event(EV_Widget_Disable);
                            hud_weapons->PassEventToWidget("rifle_empty", event);
                        } else {
                            Event *event = new Event(EV_Widget_Enable);
                            hud_weapons->PassEventToWidget("rifle_empty", event);
                        }
                    }
                    if (iOwnedDiff & 4) {
                        if (cl.snap.ps.stats[STAT_WEAPONS] & 4) {
                            Event *event = new Event(EV_Widget_Disable);
                            hud_weapons->PassEventToWidget("smg_empty", event);
                        } else {
                            Event *event = new Event(EV_Widget_Enable);
                            hud_weapons->PassEventToWidget("smg_empty", event);
                        }
                    }
                    if (iOwnedDiff & 8) {
                        if (cl.snap.ps.stats[STAT_WEAPONS] & 8) {
                            Event *event = new Event(EV_Widget_Disable);
                            hud_weapons->PassEventToWidget("mg_empty", event);
                        } else {
                            Event *event = new Event(EV_Widget_Enable);
                            hud_weapons->PassEventToWidget("mg_empty", event);
                        }
                    }
                    if (iOwnedDiff & 16) {
                        if (cl.snap.ps.stats[STAT_WEAPONS] & 16) {
                            Event *event = new Event(EV_Widget_Disable);
                            hud_weapons->PassEventToWidget("grenade_empty", event);
                        } else {
                            Event *event = new Event(EV_Widget_Enable);
                            hud_weapons->PassEventToWidget("grenade_empty", event);
                        }
                    }
                    if (iOwnedDiff & 32) {
                        if (cl.snap.ps.stats[STAT_WEAPONS] & 32) {
                            Event *event = new Event(EV_Widget_Disable);
                            hud_weapons->PassEventToWidget("heavy_empty", event);
                        } else {
                            Event *event = new Event(EV_Widget_Enable);
                            hud_weapons->PassEventToWidget("heavy_empty", event);
                        }
                    }
                    ui_lastWeapHudState_Owned =
                        cl.snap.ps.stats[STAT_WEAPONS] & 0x3F | ui_lastWeapHudState_Owned & ~0x3F;
                }
                //
                // highlight currently equipped weapons
                //
                if (iEquippedDiff) {
                    if (iEquippedDiff & 1) {
                        if (cl.snap.ps.stats[STAT_EQUIPPED_WEAPON] & 1) {
                            Event *event = new Event(EV_Widget_Enable);
                            hud_weapons->PassEventToWidget("pistol_equipped", event);
                        } else {
                            Event *event = new Event(EV_Widget_Disable);
                            hud_weapons->PassEventToWidget("pistol_equipped", event);
                        }
                    }
                    if (iEquippedDiff & 2) {
                        if (cl.snap.ps.stats[STAT_EQUIPPED_WEAPON] & 2) {
                            Event *event = new Event(EV_Widget_Enable);
                            hud_weapons->PassEventToWidget("rifle_equipped", event);
                        } else {
                            Event *event = new Event(EV_Widget_Disable);
                            hud_weapons->PassEventToWidget("rifle_equipped", event);
                        }
                    }
                    if (iEquippedDiff & 4) {
                        if (cl.snap.ps.stats[STAT_EQUIPPED_WEAPON] & 4) {
                            Event *event = new Event(EV_Widget_Enable);
                            hud_weapons->PassEventToWidget("smg_equipped", event);
                        } else {
                            Event *event = new Event(EV_Widget_Disable);
                            hud_weapons->PassEventToWidget("smg_equipped", event);
                        }
                    }
                    if (iEquippedDiff & 8) {
                        if (cl.snap.ps.stats[STAT_EQUIPPED_WEAPON] & 8) {
                            Event *event = new Event(EV_Widget_Enable);
                            hud_weapons->PassEventToWidget("mg_equipped", event);
                        } else {
                            Event *event = new Event(EV_Widget_Disable);
                            hud_weapons->PassEventToWidget("mg_equipped", event);
                        }
                    }
                    if (iEquippedDiff & 16) {
                        if (cl.snap.ps.stats[STAT_EQUIPPED_WEAPON] & 16) {
                            Event *event = new Event(EV_Widget_Enable);
                            hud_weapons->PassEventToWidget("grenade_equipped", event);
                        } else {
                            Event *event = new Event(EV_Widget_Disable);
                            hud_weapons->PassEventToWidget("grenade_equipped", event);
                        }
                    }
                    if (iEquippedDiff & 32) {
                        if (cl.snap.ps.stats[STAT_EQUIPPED_WEAPON] & 32) {
                            Event *event = new Event(EV_Widget_Enable);
                            hud_weapons->PassEventToWidget("heavy_equipped", event);
                        } else {
                            Event *event = new Event(EV_Widget_Disable);
                            hud_weapons->PassEventToWidget("heavy_equipped", event);
                        }
                    }
                    ui_lastWeapHudState_Equipped =
                        cl.snap.ps.stats[STAT_EQUIPPED_WEAPON] & 0x3F | ui_lastWeapHudState_Equipped & ~0x3F;
                }

                if (!ui_weapHudTime) {
                    if (hud_weapons->isVisible()) {
                        hud_weapons->ProcessEvent(EV_HideMenu);
                    }
                } else if (ui_weapHudTime < cls.realtime || ui_itemHudTime > ui_weapHudTime) {
                    ui_weapHudTime = 0;

                    if (hud_weapons->isVisible()) {
                        hud_weapons->ProcessEvent(EV_HideMenu);
                    }
                } else if (!hud_weapons->isVisible()) {
                    Event *event = new Event(EV_ShowMenu);
                    event->AddInteger(false);
                    hud_weapons->ProcessEvent(event);

                    if (hud_items->isVisible()) {
                        hud_items->ProcessEvent(EV_HideMenu);
                    }
                }
            } else {
                hud_weapons->ForceHide();
                ui_weapHudTime = 0;
            }
        }

        //
        // try to show the item bar
        //
        if (hud_items) {
            if (ui_weaponsbar->integer && ui_itemsbar->integer) {
                int iEquippedDiff = 0;
                int iOwnedDiff    = 0;

                if (ui_weaponsbar->integer == 3) {
                    ui_itemHudTime = cls.realtime + ui_weaponsbartime->integer;

                    if (ui_weapHudTime && hud_weapons->isVisible()) {
                        ui_itemHudTime = 0;
                    }
                }

                if (ui_lastWeapHudState_Owned != cl.snap.ps.stats[STAT_WEAPONS]
                    || ui_lastWeapHudState_Equipped != cl.snap.ps.stats[STAT_EQUIPPED_WEAPON]) {
                    iOwnedDiff    = cl.snap.ps.stats[STAT_WEAPONS] ^ ui_lastWeapHudState_Owned & 0xF00;
                    iEquippedDiff = (ui_lastWeapHudState_Equipped ^ cl.snap.ps.stats[STAT_EQUIPPED_WEAPON]) & 0xF00;

                    // if we have different equipment, reset the weapons hud time
                    if (iOwnedDiff || iEquippedDiff) {
                        ui_weapHudTime = cls.realtime + ui_weaponsbartime->integer;
                    }
                }

                //
                // show items that the player holds
                //
                if (iOwnedDiff) {
                    if (iOwnedDiff & 0x100) {
                        if (cl.snap.ps.stats[STAT_WEAPONS] & 1) {
                            Event *event = new Event(EV_Widget_Disable);
                            hud_weapons->PassEventToWidget("slot1_icon", event);
                        } else {
                            Event *event = new Event(EV_Widget_Enable);
                            hud_weapons->PassEventToWidget("slot1_icon", event);
                        }
                    }
                    if (iOwnedDiff & 0x200) {
                        if (cl.snap.ps.stats[STAT_WEAPONS] & 2) {
                            Event *event = new Event(EV_Widget_Disable);
                            hud_weapons->PassEventToWidget("slot2_icon", event);
                        } else {
                            Event *event = new Event(EV_Widget_Enable);
                            hud_weapons->PassEventToWidget("slot2_icon", event);
                        }
                    }
                    if (iOwnedDiff & 0x400) {
                        if (cl.snap.ps.stats[STAT_WEAPONS] & 4) {
                            Event *event = new Event(EV_Widget_Disable);
                            hud_weapons->PassEventToWidget("slot3_icon", event);
                        } else {
                            Event *event = new Event(EV_Widget_Enable);
                            hud_weapons->PassEventToWidget("slot3_icon", event);
                        }
                    }
                    if (iOwnedDiff & 0x800) {
                        if (cl.snap.ps.stats[STAT_WEAPONS] & 8) {
                            Event *event = new Event(EV_Widget_Disable);
                            hud_weapons->PassEventToWidget("slot4_icon", event);
                        } else {
                            Event *event = new Event(EV_Widget_Enable);
                            hud_weapons->PassEventToWidget("slot4_icon", event);
                        }
                    }
                    ui_lastWeapHudState_Owned =
                        cl.snap.ps.stats[STAT_WEAPONS] & 0xF00 | (ui_lastWeapHudState_Owned & 0xF0);
                }
                //
                // highlight currently equipped weapons
                //
                else if (iEquippedDiff) {
                    if (iEquippedDiff & 0x100) {
                        if (cl.snap.ps.stats[STAT_EQUIPPED_WEAPON] & 1) {
                            Event *event = new Event(EV_Widget_Disable);
                            hud_weapons->PassEventToWidget("slot1_highlight", event);
                        } else {
                            Event *event = new Event(EV_Widget_Enable);
                            hud_weapons->PassEventToWidget("slot1_highlight", event);
                        }
                    } else if (iEquippedDiff & 0x200) {
                        if (cl.snap.ps.stats[STAT_EQUIPPED_WEAPON] & 2) {
                            Event *event = new Event(EV_Widget_Disable);
                            hud_weapons->PassEventToWidget("slot2_highlight", event);
                        } else {
                            Event *event = new Event(EV_Widget_Enable);
                            hud_weapons->PassEventToWidget("slot2_highlight", event);
                        }
                    } else if (iEquippedDiff & 0x400) {
                        if (cl.snap.ps.stats[STAT_EQUIPPED_WEAPON] & 4) {
                            Event *event = new Event(EV_Widget_Disable);
                            hud_weapons->PassEventToWidget("slot3_highlight", event);
                        } else {
                            Event *event = new Event(EV_Widget_Enable);
                            hud_weapons->PassEventToWidget("slot3_highlight", event);
                        }
                    } else if (iEquippedDiff & 0x800) {
                        if (cl.snap.ps.stats[STAT_EQUIPPED_WEAPON] & 8) {
                            Event *event = new Event(EV_Widget_Disable);
                            hud_weapons->PassEventToWidget("slot4_highlight", event);
                        } else {
                            Event *event = new Event(EV_Widget_Enable);
                            hud_weapons->PassEventToWidget("slot4_highlight", event);
                        }
                    } else {
                        ui_lastWeapHudState_Equipped =
                            cl.snap.ps.stats[STAT_EQUIPPED_WEAPON] & 0xF00 | (ui_lastWeapHudState_Equipped & 0xF0);
                    }
                }

                if (!ui_itemHudTime) {
                    if (hud_items->isVisible()) {
                        hud_items->ProcessEvent(EV_HideMenu);
                    }
                } else if (ui_itemHudTime < cls.realtime || ui_weapHudTime > ui_itemHudTime) {
                    ui_itemHudTime = 0;

                    if (hud_items->isVisible()) {
                        hud_items->ProcessEvent(EV_HideMenu);
                    }
                } else if (!hud_items->isVisible()) {
                    Event *event = new Event(EV_ShowMenu);
                    event->AddInteger(false);
                    hud_items->ProcessEvent(event);

                    if (hud_weapons->isVisible()) {
                        hud_weapons->ProcessEvent(EV_HideMenu);
                    }
                }
            } else {
                hud_items->ForceHide();
                ui_itemHudTime = 0;
            }
        }

        if (hud_health) {
            hud_health->ForceShow();
        }

        //
        // show the ammo hud
        //
        str ammo = "hud_ammo_";
        ammo += CL_ConfigString(CS_WEAPONS + cl.snap.ps.activeItems[ITEM_WEAPON]);

        if (!hud_ammo || hud_ammo->m_name.icmp(ammo)) {
            Menu *ammoMenu = menuManager.FindMenu(ammo);
            if (ammoMenu) {
                if (ammoMenu != hud_ammo) {
                    if (hud_ammo) {
                        hud_ammo->ForceHide();
                    }
                    hud_ammo = ammoMenu;
                }
            } else {
                ammoMenu = menuManager.FindMenu("hud_ammo_");
                if (ammoMenu) {
                    if (ammoMenu != hud_ammo) {
                        if (hud_ammo) {
                            hud_ammo->ForceHide();
                        }
                        hud_ammo = ammoMenu;
                    }
                }
            }
        }

        if (hud_ammo) {
            hud_ammo->ForceShow();
        }

        //
        // show the compass
        //
        if (hud_compass) {
            // HZM coop [user 2026-09-13] the top compass bar replaces the ring while it is live
            if (ui_compass->integer && !UI_CompassBarTop()) {
                hud_compass->ForceShow();
            } else {
                hud_compass->ForceHide();
            }
        }

        UI_ApplyHudFadeAlpha(); // HZM coop - HUD fade on the persistent chrome (compass exempt)

        //
        // show the boss health
        //
        if (hud_boss) {
            if (cl.snap.ps.stats[STAT_BOSSHEALTH] > 0 && !hud_boss->isVisible()) {
                Event *event = new Event(EV_ShowMenu);
                event->AddInteger(false);
                hud_boss->ProcessEvent(event);
            } else if (hud_boss->isVisible()) {
                hud_boss->ProcessEvent(EV_HideMenu);
            }
        }

        UI_ShowHudList();
    }

    //
    // show the scoreboard
    //
    if (scoreboard_menu) {
        if (scoreboardlist && scoreboardlist->IsVisible()) {
            scoreboard_menu->ForceShow();
        } else {
            scoreboard_menu->ForceHide();
        }
    }

    // HZM coop (bug-767): PER-FRAME exclusivity for the two in-game ESC boards. The stock
    // "dm_main" and the coop "coop_dm_main" menus are exclusive by design (UI_MenuEscape
    // pushes exactly one of them), but an off-stack board can still be re-shown later:
    // MenuManager::PopMenu/PushMenu post DELAYED "showmenu" events (uimenu.cpp) that can
    // land after the one-shot ForceHide in UI_MenuEscape (bug-745 race), and a stale
    // hudList entry used to ForceShow() a random menu every frame (fixed in CL_ShutdownUI,
    // same bug id). An off-stack visible board draws garbled double text over the real
    // menu and eats mouse clicks for anything under it (uWinMan input hits widgets, not
    // the menu stack). Enforce the invariant here, after every show/hide pump and right
    // before the draw: an ESC board that is not the CURRENT menu must not be visible.
    // Converges one frame after any zombie appears, no matter what resurrected it.
    {
        static const char *const cszEscBoards[1] = {"dm_main"};
        Menu                    *pTopMenu        = menuManager.CurrentMenu();
        int                      iBoard;

        for (iBoard = 0; iBoard < 1; iBoard++) {
            Menu *pBoard = menuManager.FindMenu(cszEscBoards[iBoard]);

            if (pBoard && pBoard != pTopMenu && pBoard->isVisible()) {
                // HZM coop (bug-767, 5th report): rate-limited breadcrumb - if this line
                // spams a session log while the doubled ESC text persists, something is
                // re-showing the board between this hide and the draw and the MENUDBG
                // draw-suppress guard in UIWidget::Display will name the frame.
                static int iNextHidePrint = 0;

                if (cls.realtime >= iNextHidePrint) {
                    iNextHidePrint = cls.realtime + 1000;
                    Com_Printf(
                        "^~^~^ MENUDBG zombie-hide '%s' (current='%s')\n",
                        cszEscBoards[iBoard],
                        pTopMenu ? pTopMenu->m_name.c_str() : "<none>"
                    );
                }

                pBoard->ForceHide();
            }
        }
    }

    uWinMan.UpdateViews();
}

/*
====================
UI_MultiplayerMenuWidgetsUpdate
====================
*/
void UI_MultiplayerMenuWidgetsUpdate(void)
{
    Event *event;

    // allow the map change widget when running in-game
    if (com_sv_running->integer) {
        event = new Event(EV_Widget_Disable);
        menuManager.PassEventToWidget("startnew", event);

        if (clc.state > CA_PRIMED && !cg_gametype->integer) {
            event = new Event(EV_Widget_Disable);
            menuManager.PassEventToWidget("changemap", event);
        } else {
            event = new Event(EV_Widget_Enable);
            menuManager.PassEventToWidget("changemap", event);
        }
    } else {
        event = new Event(EV_Widget_Disable);
        menuManager.PassEventToWidget("changemap", event);

        event = new Event(EV_Widget_Enable);
        menuManager.PassEventToWidget("startnew", event);
    }

    // allow the disconnect widget when in-game
    if (clc.state > CA_PRIMED) {
        event = new Event(EV_Widget_Enable);
        menuManager.PassEventToWidget("disconnect", event);
    } else {
        event = new Event(EV_Widget_Disable);
        menuManager.PassEventToWidget("disconnect", event);
    }

    // allow the join widget when in-game
    if (com_sv_running->integer || clc.state > CA_PRIMED) {
        event = new Event(EV_Widget_Disable);
        menuManager.PassEventToWidget("joinlan", event);

        event = new Event(EV_Widget_Disable);
        menuManager.PassEventToWidget("joininternet", event);
    } else {
        event = new Event(EV_Widget_Enable);
        menuManager.PassEventToWidget("joinlan", event);

        event = new Event(EV_Widget_Enable);
        menuManager.PassEventToWidget("joininternet", event);
    }
}

/*
====================
UI_MainMenuWidgetsUpdate
====================
*/
void UI_MainMenuWidgetsUpdate(void)
{
    if (clc.state > CA_PRIMED) {
        Event *event = new Event(EV_Widget_Enable);
        menuManager.PassEventToWidget("backtogame", event);
    } else {
        Event *event = new Event(EV_Widget_Disable);
        menuManager.PassEventToWidget("backtogame", event);
    }

    UI_UpdateContinueGame();
}

/*
====================
UI_MultiplayerMainMenuWidgetsUpdate
====================
*/
// Added in 2.0
void UI_MultiplayerMainMenuWidgetsUpdate(void)
{
    static const cvar_t *cg_allowvote = Cvar_Get("cg_allowvote", "1", 0);

    if (cg_allowvote->integer) {
        menuManager.PassEventToWidget("cantvote", new Event(EV_Widget_Disable));

        if (atoi(CL_ConfigString(CS_VOTE_TIME))) {
            menuManager.PassEventToWidget("callvotebutton", new Event(EV_Widget_Disable));

            if (cl.snap.ps.voted) {
                menuManager.PassEventToWidget("votebutton", new Event(EV_Widget_Disable));
                menuManager.PassEventToWidget("alreadyvoted", new Event(EV_Widget_Enable));
            } else {
                menuManager.PassEventToWidget("votebutton", new Event(EV_Widget_Enable));
                menuManager.PassEventToWidget("alreadyvoted", new Event(EV_Widget_Disable));
            }
        } else {
            menuManager.PassEventToWidget("callvotebutton", new Event(EV_Widget_Enable));
            menuManager.PassEventToWidget("votebutton", new Event(EV_Widget_Disable));
            menuManager.PassEventToWidget("alreadyvoted", new Event(EV_Widget_Disable));
        }
    } else {
        menuManager.PassEventToWidget("callvotebutton", new Event(EV_Widget_Disable));
        menuManager.PassEventToWidget("votebutton", new Event(EV_Widget_Disable));
        menuManager.PassEventToWidget("alreadyvoted", new Event(EV_Widget_Disable));
        menuManager.PassEventToWidget("cantvote", new Event(EV_Widget_Enable));
    }

    // HZM coop (bug-720): the old per-frame Enable/Disable of the two dm_main button stacks was removed -
    // the coop ESC menu now lives under its OWN menu name ("coop_dm_main", pushed by UI_MenuEscape when
    // coop_active is set), so the stock dm_main stays fully vanilla and no stack juggling is needed. This
    // updater still runs for BOTH menus (name-matched at the dispatch sites) purely for the vote row above.

    UI_UpdateContinueGame();
}

/*
====================
UI_ToggleMenu

Toggle a menu
====================
*/
void UI_ToggleMenu(str name)
{
    Menu *menu;

    menu = menuManager.CurrentMenu();

    if (menu) {
        UI_ForceMenuOff(false);

        if (menu->m_name != name) {
            UI_PushMenu(name);
        }
    } else {
        UI_PushMenu(name);
    }

    UI_FocusMenuIfExists();
}

/*
====================
UI_ToggleMenu_f
====================
*/
void UI_ToggleMenu_f()
{
    if (Cmd_Argc() <= 1) {
        Com_Printf("Usage: togglemenu <menuname>\n");
        return;
    }

    UI_ToggleMenu(Cmd_Argv(1));
}

/*
====================
UI_PopMenu
====================
*/
void UI_PopMenu(qboolean restore_cvars)
{
    Menu *menu;

    //
    //  Added in OPM
    //   Close any active floating windows (e.g. maplist)
    //
    UI_DeactiveFloatingWindows();

    if (uWinMan.DialogExists()) {
        uWinMan.RemoveAllDialogBoxes();
        return;
    }

    if (menuManager.CurrentMenu()) {
        menuManager.PopMenu(restore_cvars);
    }

    UI_FocusMenuIfExists();

    menu = menuManager.CurrentMenu();

    if (menu) {
        if (!str::cmp(menu->m_name, "main")) {
            UI_MainMenuWidgetsUpdate();
        } else if (!str::cmp(menu->m_name, "dm_main")) {
            UI_MultiplayerMainMenuWidgetsUpdate();
        } else if (!str::cmp(menu->m_name, "multiplayer")) {
            UI_MultiplayerMenuWidgetsUpdate();
        }
    }
}

/*
====================
UI_DeactiveFloatingWindows
====================
*/
void UI_DeactiveFloatingWindows(void)
{
    uWinMan.DeactiveFloatingWindows();
}

/*
====================
UI_PadDismissPopup

[HZM gamepad-next] B (Escape) closes a pad-opened pull-down first; returns qtrue when it did.
====================
*/
qboolean UI_PadDismissPopup(void)
{
    return UIPulldownMenu::PadDismiss() ? qtrue : qfalse;
}

/*
====================
UI_PushMenu
====================
*/
void UI_PushMenu(const char *name)
{
    Menu    *menu  = menuManager.CurrentMenu();
    qboolean bDiff = qfalse;

    if (menu) {
        bDiff = strcmp(menu->m_name, name) != 0;
    }

    if (!bDiff || !ui_pLoadingMenu || menu != ui_pLoadingMenu) {
        menuManager.PushMenu(name);
    }

    UI_FocusMenuIfExists();

    if (!str::cmp(name, "main")) {
        UI_MainMenuWidgetsUpdate();
    } else if (!str::cmp(name, "dm_main")) {
        UI_MultiplayerMainMenuWidgetsUpdate();
    } else if (!str::cmp(name, "multiplayer")) {
        UI_MultiplayerMenuWidgetsUpdate();
    }
}

/*
====================
UI_ForceMenu
====================
*/
void UI_ForceMenu(const char *name)
{
    Menu    *menu  = menuManager.CurrentMenu();
    qboolean bDiff = qfalse;

    if (menu) {
        bDiff = strcmp(menu->m_name, name) != 0;
    }

    if (!menu || bDiff) {
        menuManager.ForceMenu(name);
    }

    UI_FocusMenuIfExists();
}

/*
====================
UI_ShowMenu
====================
*/
void UI_ShowMenu(const char *name, qboolean bForce)
{
    Menu *pMenu;

    pMenu = menuManager.FindMenu(name);

    if (pMenu) {
        if (bForce) {
            pMenu->ForceShow();
        } else if (!pMenu->isVisible()) {
            Event *event = new Event(EV_ShowMenu);
            event->AddInteger(false);
            pMenu->ProcessEvent(event);
        }
    }
}

/*
====================
UI_HideMenu
====================
*/
void UI_HideMenu(const char *name, qboolean bForce)
{
    Menu *pMenu;

    pMenu = menuManager.FindMenu(name);

    if (pMenu) {
        if (bForce) {
            pMenu->ForceHide();
        } else if (pMenu->isVisible()) {
            pMenu->ProcessEvent(EV_HideMenu);
        }
    }
}

/*
====================
UI_PushMenu_f
====================
*/
void UI_PushMenu_f(void)
{
    if (Cmd_Argc() <= 1) {
        Com_Printf("Usage: pushmenu <menuname>\n");
        return;
    }

    UI_PushMenu(Cmd_Argv(1));
}

/*
====================
UI_PushMenuSP_f
====================
*/
void UI_PushMenuSP_f(void)
{
    if (Cmd_Argc() <= 1) {
        Com_Printf("Usage: pushmenu_sp <menuname>\n");
        return;
    }

    if ((!com_cl_running || !com_cl_running->integer || clc.state == CA_DISCONNECTED || !cg_gametype->integer)
        && (!com_sv_running || !com_sv_running->integer || g_gametype->integer == GT_SINGLE_PLAYER)) {
        UI_PushMenu(Cmd_Argv(1));
    }
}

/*

====================
UI_PushMenuMP_f
====================
*/
void UI_PushMenuMP_f(void)
{
    const char *cmd;

    if (Cmd_Argc() <= 1) {
        Com_Printf("Usage: pushmenu_mp <menuname>\n");
        return;
    }

    if (com_cl_running && com_cl_running->integer && clc.state != CA_DISCONNECTED && cg_gametype->integer
        && com_sv_running && com_sv_running->integer && g_gametype->integer != GT_SINGLE_PLAYER) {
        cmd = Cmd_Argv(1);

        //
        // Push the right menu depending on the gametype
        //
        if (!Q_stricmp(cmd, "SelectTeam")) {
            switch (cg_gametype->integer) {
            case GT_FFA:
                UI_PushMenu("SelectFFAModel");
                break;
            case GT_OBJECTIVE:
                UI_PushMenu("ObjSelectTeam");
                break;
            default:
                UI_PushMenu("SelectTeam");
            }
        } else {
            UI_PushMenu(cmd);
        }
    }
}

/*
====================
UI_ForceMenu_f
====================
*/
void UI_ForceMenu_f(void)
{
    if (Cmd_Argc() <= 1) {
        Com_Printf("Usage: forcemenu <menuname>\n");
        return;
    }

    UI_ForceMenu(Cmd_Argv(1));
}

/*
====================
UI_PopMenu_f
====================
*/
void UI_PopMenu_f(void)
{
    if (Cmd_Argc() <= 1) {
        Com_Printf("Usage: popmenu <restore_cvars - set to 1 if you want all cvars restored to their original values>");
        return;
    }

    UI_PopMenu(atoi(Cmd_Argv(1)));
}

/*
====================
UI_ShowMenu_f
====================
*/
void UI_ShowMenu_f(void)
{
    qboolean    bForce;
    const char *name;

    if (Cmd_Argc() <= 1) {
        Com_Printf("Usage: showmenu <menuname>\n");
        return;
    }

    name = Cmd_Argv(1);

    if (Cmd_Argc() > 2) {
        bForce = atoi(Cmd_Argv(2));
    } else {
        bForce = qfalse;
    }

    UI_ShowMenu(name, bForce);
}

/*
====================
UI_HideMenu_f
====================
*/
void UI_HideMenu_f(void)
{
    qboolean    bForce;
    const char *name;

    if (Cmd_Argc() <= 1) {
        Com_Printf("Usage: hidemenu <menuname>\n");
        return;
    }

    name = Cmd_Argv(1);

    if (Cmd_Argc() > 2) {
        bForce = atoi(Cmd_Argv(2));
    } else {
        bForce = qfalse;
    }

    UI_HideMenu(name, bForce);
}

/*
====================
UI_WidgetCommand_f
====================
*/
void UI_WidgetCommand_f(void)
{
    str name;
    str commandstring;

    if (Cmd_Argc() <= 2) {
        Com_Printf("Usage: widgetcommand <name> <args1...argsN>\n");
        return;
    }

    name          = Cmd_Argv(1);
    commandstring = Cmd_Argv(2);
    Event *event  = new Event(commandstring);

    for (int i = 3; i < Cmd_Argc(); i++) {
        event->AddToken(Cmd_Argv(i));
    }

    menuManager.PassEventToWidget(name, event);
}

/*
====================
UI_GlobalWidgetCommand_f
====================
*/
void UI_GlobalWidgetCommand_f(void)
{
    str name;
    str commandstring;

    if (Cmd_Argc() <= 2) {
        Com_Printf("Usage: globalwidgetcommand <name> <args1...argsN>\n");
        return;
    }

    name          = Cmd_Argv(1);
    commandstring = Cmd_Argv(2);
    Event *event  = new Event(commandstring);

    for (int i = 3; i < Cmd_Argc(); i++) {
        event->AddToken(Cmd_Argv(i));
    }

    uWinMan.PassEventToWidget(name, event);
}

/*
====================
UI_After_f - [HZM menu-next2, E5] uiafter <seconds> <command...>
Runs <command> after <seconds>; any key / click / pad button before then runs it at once (skipping a menu camera
move). Pairs with the widget event `zoomcam`: zoom the backdrop, THEN open the menu.
====================
*/
void UI_After_f(void)
{
    if (Cmd_Argc() < 3) {
        Com_Printf("Usage: uiafter <seconds> <command...>\n");
        return;
    }

    uWinMan.QueueAfter((float)atof(Cmd_Argv(1)), Cmd_Argc() == 3 ? Cmd_Argv(2) : Cmd_ArgsFrom(2));
}

/*
====================
UI_ListMenus_f
====================
*/
/*
====================
UI_Veil_f - [HZM attic-main] uiveil <alpha 0..1> <seconds>: fade the full-screen black veil (the dip around an attic -> flat menu cut)
====================
*/
void UI_Veil_f(void)
{
    if (Cmd_Argc() < 3) {
        Com_Printf("Usage: uiveil <alpha> <seconds>\n");
        return;
    }
    UIWidget::VeilTo((float)atof(Cmd_Argv(1)), (float)atof(Cmd_Argv(2)));
}

/*
====================
UI_ListMenus_f
====================
*/
void UI_ListMenus_f()
{
    menuManager.ListMenus();
}

/*
====================
UI_BindActive
====================
*/
qboolean UI_BindActive(void)
{
    return uWinMan.BindActive() != NULL;
}

/*
====================
UI_SetReturnMenuToCurrent
====================
*/
void UI_SetReturnMenuToCurrent(void)
{
    Menu *currentMenu = menuManager.CurrentMenu();

    if (currentMenu) {
        Cvar_Set("ui_returnmenu", currentMenu->m_name);
    } else {
        Cvar_Set("ui_returnmenu", "");
    }
}

/*
====================
UI_PushReturnMenu
====================
*/
qboolean UI_PushReturnMenu()
{
    str sMenuName;

    if (!ui_returnmenu->string || !*ui_returnmenu->string) {
        return qfalse;
    }

    sMenuName = ui_returnmenu->string;

    UI_PushMenu(sMenuName);
    Cvar_Set("ui_returnmenu", "");
    UI_FocusMenuIfExists();

    if (!menuManager.CurrentMenu()) {
        return qfalse;
    }

    if (!str::cmp(sMenuName, "main")) {
        UI_MainMenuWidgetsUpdate();
    } else if (!str::cmp(sMenuName, "dm_main")) {
        UI_MultiplayerMainMenuWidgetsUpdate();
    } else if (!str::cmp(sMenuName, "multiplayer")) {
        UI_MultiplayerMenuWidgetsUpdate();
    }

    return qtrue;
}

/*
====================
UI_PushReturnMenu_f
====================
*/
void UI_PushReturnMenu_f(void)
{
    UI_PushReturnMenu();
}

/*
====================
UI_MenuEscape
====================
*/
void UI_ApplyName_f(void);

// [HZM escmenu] the mod's in-game ESC board is the menu "dm_main" carrying the widget hzm_esc_resume (ui/dm_main.urc,
// GENERATED by the mod's docs/tools/gen_escmenu.py). Without it (stock urc) every route below stays stock.
str HzmMapName(const str& raw); // cl_uiserverlist.cpp

static bool UI_HzmEscBoard(Menu *pMenu)
{
    return pMenu && !pMenu->m_name.icmp("dm_main") && pMenu->GetNamedWidget("hzm_esc_resume") != NULL;
}

// [HZM escmenu] the board's title line: the map's display name, set every time the board opens (any mode, any server)
static void UI_HzmEscTitle(void)
{
    const char *info = &cl.gameState.stringData[cl.gameState.stringOffsets[CS_SERVERINFO]];
    const char *map  = Info_ValueForKey(info, "mapname");
    str         title;

    if (map && *map) {
        title = HzmMapName(map);
    }
    Cvar_Set("ui_hzmEscTitle", title.c_str());
}

void UI_MenuEscape(const char *name)
{
    if (server_loading) {
        return;
    }

    if (uWinMan.BindActive()) {
        UI_KeyEvent(K_ESCAPE, qfalse);
        return;
    }

    // [HZM escmenu] the ESC board's SCOREBOARD row latches the scoreboard on (cgame togglescores); the first ESC
    // closes it instead of opening the board. cgame mirrors the latch into cg_hzmScoresOpen.
    if (!menuManager.CurrentMenu() && clc.state == CA_ACTIVE && Cvar_VariableIntegerValue("cg_hzmScoresOpen")) {
        Cbuf_InsertTextOrigin("hidescores\n", CMD_ORIGIN_LOCAL);
        return;
    }

    if (menuManager.CurrentMenu() == mainmenu && clc.state == CA_DISCONNECTED) {
        // [HZM attic-main] the attic IS this menu: ESC at the radio shelf flies back to the overview
        if (UI_SceneEscape()) {
            return;
        }
        if (developer->integer) {
            if (UI_ConsoleIsVisible()) {
                UI_CloseConsole();
            } else {
                UI_OpenConsole();
            }
        }
        return;
    }

    if (uWinMan.DialogExists()) {
        uWinMan.RemoveAllDialogBoxes();
        return;
    }

    // [HZM v1.10.64] ESC / pad B leaving the ARMORY screen (mpoptions) keeps the typed name, like its BACK button (ui_applyname)
    if (menuManager.CurrentMenu() && !menuManager.CurrentMenu()->m_name.icmp("mpoptions")) {
        UI_ApplyName_f();
    }

    // [HZM menu-next2, E5] a menu camera move is running: ESC / pad B skips it (to its end) instead of popping anything
    if (UIWidget::CamMoveActive()) {
        UIWidget::CamMoveSkip();
        uWinMan.RunAfterDue(true);
        return;
    }

    // [HZM attic-main] the root attic scene (ui_atticMain): ESC at the radio shelf flies back to the attic overview
    if (UI_SceneEscape()) {
        return;
    }

    // [HZM menu-next2, E5] a menu may name its own ESC command (a radio: BACK with the camera pull-back)
    if (menuManager.CurrentMenu() && menuManager.CurrentMenu()->GetContainerWidget()
        && menuManager.CurrentMenu()->GetContainerWidget()->GetEscapeCommand().length()) {
        Cbuf_InsertTextOrigin(   // [benchfix2] run the menu ESC command next, not behind a running cfg or a bind tail
            va("%s\n", menuManager.CurrentMenu()->GetContainerWidget()->GetEscapeCommand().c_str()), CMD_ORIGIN_LOCAL);
        return;
    }

    if (menuManager.CurrentMenu()) {
        menuManager.PopMenu(qtrue);
    } else if (!Q_stricmp(name, "main") && clc.state > CA_PRIMED && cg_gametype->integer > 0) {
        // multiplayer
        // HZM coop (bug-720): coop sessions get their OWN ESC menu under a UNIQUE name. Overriding the
        // stock "dm_main" with a same-named mod URC never worked: CreateMenus builds a separate Menu per
        // URC container with no name dedup, PassEventToWidget reaches only the current menu's first name
        // match, and all dm_main handling is name-keyed - so the stock menu drew beneath the override
        // (the overlapping-text ESC menu). coop_active is set 1 by coop_mod/cfg/detect.cfg on coop join.
        // Falls back to the stock menu if the coop mod isn't installed.
        {
            // HZM coop: REVERTED to the stock ESC menu for all sessions (2026-07-18). The coop
            // "coop_dm_main" override caused an unresolved doubled/garbled ESC-menu bug across 6
            // rounds; user chose to return to stock ESC. Loadout access stays on the main-menu
            // ARMORY button + the lobby LOADOUT button (unchanged). The genuine engine bug fixes
            // found during that hunt are KEPT: the hudList 1-based-clear fix (FreeObjectList in
            // CL_ShutdownUI, bug-767), the CreateMenus duplicate-container dedup (uiwinman.cpp),
            // and this off-stack zombie-hide + MENUDBG forensics - now guarding the stock dm_main
            // only, which is always wrong to draw while it is not the current menu.
            Menu *pStockEsc = menuManager.FindMenu("dm_main");

            menuManager.DumpVisibleMenus("^~^~^ MENUDBG esc-open");

            if (pStockEsc) {
                pStockEsc->ForceHide();
            }

            UI_HzmEscTitle(); // [HZM escmenu]
            UI_PushMenu("dm_main");
        }
    } else if (!Q_stricmp(name, "main") && clc.state == CA_ACTIVE && UI_HzmEscBoard(menuManager.FindMenu("dm_main"))) {
        // [HZM escmenu] single player in a mission: the same in-game ESC board as MP / coop (its SP rows: RESUME,
        // LOAD / SAVE, OPTIONS, CONTROLS, REPORT A BUG, MAIN MENU, LEAVE MISSION, QUIT). The game pauses while it is
        // up (UI_Update below). MAIN MENU on the board still reaches the attic main menu.
        Menu *pEsc = menuManager.FindMenu("dm_main");

        pEsc->ForceHide();
        UI_HzmEscTitle();
        UI_PushMenu("dm_main");
    } else {
        // single-player
        UI_PushMenu(name);
    }

    UI_FocusMenuIfExists();

    if (menuManager.CurrentMenu()) {
        if (!str::cmp(name, "main")) {
            UI_MainMenuWidgetsUpdate();
        } else if (!str::cmp(name, "dm_main")) {
            UI_MultiplayerMainMenuWidgetsUpdate();
        } else if (!str::cmp(name, "multiplayer")) {
            UI_MultiplayerMenuWidgetsUpdate();
        }
    }
}

/*
====================
UI_ForceMenuOff
====================
*/
void UI_ForceMenuOff(bool force)
{
    menuManager.ClearMenus(force);
    UI_FocusMenuIfExists();
}

/*
====================
UI_UpdateConnectionString
====================
*/
void UI_UpdateConnectionString(void) {}

/*
====================
UI_ParseServerInfoMessage
====================
*/
void UI_ParseServerInfoMessage(msg_t *msg) {}

/*
====================
UI_DrawConnectText
====================
*/
void UI_DrawConnectText(void) {}

/*
====================
UI_DrawConnect
====================
*/
void UI_DrawConnect(void)
{
    Com_Printf("UI_DrawConnect called\n");
}

/*
====================
CL_PingServers_f
====================
*/
void CL_PingServers_f(void)
{
    int         i;
    netadr_t    adr;
    char        name[32];
    const char *adrstring;
    cvar_t     *noudp;
    cvar_t     *noipx;

    Com_Printf("pinging broadcast...\n");

    noudp = Cvar_Get("noudp", "0", CVAR_INIT);
    if (!noudp->integer) {
        adr.type = NA_BROADCAST;
        adr.port = BigShort(12203);
        CL_NET_OutOfBandPrint(adr, "info %i", 8);
    }

    noipx = Cvar_Get("noipx", "0", CVAR_INIT);
    if (!noipx->integer) {
        adr.type = NA_BROADCAST_IPX;
        adr.port = BigShort(12203);
        CL_NET_OutOfBandPrint(adr, "info %i", 8);
    }

    for (i = 0; i < 16; i++) {
        Com_sprintf(name, sizeof(name), "adr%i", i);
        adrstring = Cvar_VariableString(name);

        if (adrstring && *adrstring) {
            Com_Printf("pinging %s...\n", adrstring);

            if (NET_StringToAdr(adrstring, &adr, NA_IP)) {
                if (!adr.port) {
                    adr.port = BigShort(12203);
                }

                CL_NET_OutOfBandPrint(adr, "info %i", 8);
            } else {
                Com_Printf("Bad address: %s\n", adrstring);
            }
        }
    }
}

/*
====================
UI_MapList_f
====================
*/
void UI_MapList_f(void)
{
    str mappath = "maps";

    if (Cmd_Argc() == 2) {
        mappath += "/";
        mappath += Cmd_Argv(1);
    }

    MapRunnerClass *map = new MapRunnerClass;
    map->Setup("maps", mappath, ".bsp", "_sml");

    CL_SetMousePos(uid.vidWidth / 2, uid.vidHeight / 2);
}

/*
====================
UI_DMMapSelect_f
====================
*/
void UI_DMMapSelect_f(void)
{
    str basepath = "maps";
    str mappath;
    str gametype;

    if (Cmd_Argc() > 1) {
        const char *path;

        path = Cmd_Argv(1);

        if (strcmp(path, ".")) {
            basepath += "/";
            basepath += path;
        }

        if (Cmd_Argc() > 2) {
            path = Cmd_Argv(2);
            if (strcmp(path, ".")) {
                mappath += "maps/";
                mappath += path;
            }
        }

        if (Cmd_Argc() > 3) {
            gametype = Cmd_Argv(3);
        }
    }

    MpMapPickerClass *map = new MpMapPickerClass;
    map->Setup(basepath, mappath, gametype);

    CL_SetMousePos(uid.vidWidth / 2, uid.vidHeight / 2);
}

/*
====================
UI_StartDMMap_f
====================
*/
void UI_StartDMMap_f(void)
{
    int         iDedicated;
    int         iMaxClients;
    int         iUseGameSpy;
    int         iGameType = GT_FFA;
    int         iFragLimit;
    int         iTimeLimit;
    int         iTeamDamage;
    int         iInactiveSpectate;
    int         iInactiveKick;
    const char *pszTemp;
    const char *pszGameTypeString = "Free-For-All";
    const char *pszMapName;
    const char *pszMapListCvar = "sv_maplist";
    const char *pszMapListString;
    char        szHostName[32];

    if (Cmd_Argc() > 1) {
        iGameType = atoi(Cmd_Argv(1));
        if (Cmd_Argc() > 2) {
            pszGameTypeString = Cmd_Argv(2);

            if (Cmd_Argc() > 3) {
                pszMapListCvar = Cmd_Argv(3);
            }
        }
    }

    pszMapName = CvarGetForUI("ui_dmmap", "");

    if (!*pszMapName) {
        return;
    }

    iDedicated = atoi(CvarGetForUI("ui_dedicated", "0"));

    if (iDedicated < 0) {
        iDedicated = 0;
    } else if (iDedicated > 1) {
        iDedicated = 1;
    }

    Cvar_SetValue("ui_dedicated", iDedicated);

    iMaxClients = atoi(CvarGetForUI("ui_maxclients", "0"));

    if (iMaxClients < 1) {
        iMaxClients = 1;
    } else if (iMaxClients > MAX_CLIENTS) {
        iMaxClients = MAX_CLIENTS;
    }

    Cvar_SetValue("ui_maxclients", iMaxClients);

    iUseGameSpy = atoi(CvarGetForUI("ui_gamespy", "0"));

    if (iUseGameSpy < 0) {
        iUseGameSpy = 0;
    } else if (iUseGameSpy > 1) {
        iUseGameSpy = 1;
    }

    Cvar_SetValue("ui_gamespy", iUseGameSpy);

    iFragLimit = atoi(CvarGetForUI("ui_fraglimit", "0"));

    if (iFragLimit < 0) {
        iFragLimit = 0;
    }

    Cvar_SetValue("ui_fraglimit", iFragLimit);

    iTimeLimit = atoi(CvarGetForUI("ui_timelimit", "0"));

    if (iTimeLimit < 0) {
        iTimeLimit = 0;
    }

    Cvar_SetValue("ui_timelimit", iTimeLimit);

    iTeamDamage = atoi(CvarGetForUI("ui_teamdamage", "0"));

    if (iTeamDamage < 0) {
        iTeamDamage = 0;
    } else if (iTeamDamage > 1) {
        iTeamDamage = 1;
    }

    Cvar_SetValue("ui_teamdamage", iTeamDamage);

    iInactiveSpectate = atoi(CvarGetForUI("ui_inactivespectate", "0"));

    if (iInactiveSpectate < 0) {
        iInactiveSpectate = 0;
    }

    Cvar_SetValue("ui_inactivespectate", iInactiveSpectate);

    iInactiveKick = atoi(CvarGetForUI("ui_inactivekick", "0"));

    if (iInactiveKick < 0) {
        iInactiveKick = 0;
    }

    Cvar_SetValue("ui_inactivekick", iInactiveKick);

    pszMapListString = CvarGetForUI(pszMapListCvar, "");

    pszTemp = CvarGetForUI("ui_hostname", "Nameless Battle");
    Q_strncpyz(szHostName, pszTemp, sizeof(szHostName));

    for (int i = 0; i < sizeof(szHostName); i++) {
        if (szHostName[i] == ';' || szHostName[i] == '"' || szHostName[i] == '\\') {
            szHostName[i] = '_';
        }
    }

    Cvar_Set("ui_hostname", szHostName);

    Cbuf_AddText(
        va("set dedicated %i;"
           "set sv_maxclients %i;"
           "set sv_gamespy %i;"
           "set g_gametype %i;"
           "set g_gametypestring \"%s\";"
           "set fraglimit %i;"
           "set timelimit %i;"
           "set g_teamdamage %i;"
           "set g_inactivespectate %i;"
           "set g_inactivekick %i;"
           "set sv_maplist \"%s\";"
           "set sv_hostname \"%s\";"
           "set cheats 0;"
           "wait;"
           "map \"%s\"\n",
           iDedicated,
           iMaxClients,
           iUseGameSpy,
           iGameType,
           pszGameTypeString,
           iFragLimit,
           iTimeLimit,
           iTeamDamage,
           iInactiveSpectate,
           iInactiveKick,
           pszMapListString,
           szHostName,
           pszMapName)
    );
}

/*
====================
UI_PlayerModel_f
====================
*/
void UI_PlayerModel_f(void)
{
    qboolean bGermanModel;
    str      modelpath = "models/player";

    bGermanModel = qfalse;

    if (Cmd_Argc() > 1) {
        bGermanModel = atoi(Cmd_Argv(1)) ? qtrue : qfalse;

        if (Cmd_Argc() == 3) {
            modelpath += "/";
            modelpath += Cmd_Argv(2);
        }
    }

    PlayerModelPickerClass *picker = new PlayerModelPickerClass;
    picker->Setup("models/player", modelpath, bGermanModel);

    CL_SetMousePos(uid.vidWidth / 2, uid.vidHeight / 2);
}

/*
====================
UI_ApplyPlayerModel_f
====================
*/
void UI_ApplyPlayerModel_f(void)
{
    const char *pszUIPlayerModel;
    char        donotshowssindeorfr[64];

    pszUIPlayerModel = CvarGetForUI("ui_dm_playermodel_set", "american_army");
    Cvar_Set("dm_playermodel", pszUIPlayerModel);

    pszUIPlayerModel = CvarGetForUI("ui_dm_playergermanmodel_set", "german_wehrmacht_soldier");
    if (!Q_stricmpn(pszUIPlayerModel, "german_waffen_", 14)) {
        Q_strncpyz(donotshowssindeorfr, "german_waffenss_", sizeof(donotshowssindeorfr));
        Q_strcat(donotshowssindeorfr, sizeof(donotshowssindeorfr), pszUIPlayerModel + 14);
        Cvar_Set("dm_playergermanmodel", donotshowssindeorfr);
    } else {
        Cvar_Set("dm_playergermanmodel", pszUIPlayerModel);
    }

    Cvar_Set("name", CvarGetForUI("ui_name", "UnnamedSoldier"));
}

/*
====================
UI_ApplyName_f
====================
HZM coop [v1.10.64] user 2026-11-08: "ensure players name changes save between game restarts". The 3D multiplayer
room's ARMORY screen (the MP options menu, make_mpui.py) edits ui_name, but its BACK never copied it to the archived
'name' cvar (the stock BACK ran ui_applyplayermodel, which also re-applies the player models from the ui_* copies and
could undo an Armory model pick). This copies ONLY the name, trimmed; an empty field keeps the current name.
====================
*/
void UI_ApplyName_f(void)
{
    char        buf[MAX_STRING_CHARS];
    const char *src = CvarGetForUI("ui_name", "");
    int         n;

    while (*src == ' ') {
        src++;
    }
    Q_strncpyz(buf, src, sizeof(buf));
    n = (int)strlen(buf);
    while (n > 0 && buf[n - 1] == ' ') {
        buf[--n] = 0;
    }
    if (!buf[0]) {
        return;
    }
    if (strcmp(buf, Cvar_VariableString("name"))) {
        Cvar_Set("name", buf);
    }
}

/*
====================
UI_GetPlayerModel_f
====================
*/
void UI_GetPlayerModel_f(void)
{
    const char *pszUIPlayerModel;
    char        donotshowssindeorfr[64];

    //
    // Allies
    //
    pszUIPlayerModel = CvarGetForUI("dm_playermodel", "american_army");
    Cvar_Set("ui_dm_playermodel", PM_FilenameToDisplayname(pszUIPlayerModel));
    Cvar_Set("ui_dm_playermodel_set", pszUIPlayerModel);
    Cvar_Set("ui_disp_playermodel", va("models/player/%s.tik", pszUIPlayerModel));

    //
    // Axis
    //
    pszUIPlayerModel = CvarGetForUI("dm_playergermanmodel", "german_wehrmacht_soldier");
    Cvar_Set("ui_dm_playergermanmodel", PM_FilenameToDisplayname(pszUIPlayerModel));
    Cvar_Set("ui_dm_playergermanmodel_set", pszUIPlayerModel);

    if (!Q_stricmpn(pszUIPlayerModel, "german_waffen_", 14)) {
        Q_strncpyz(donotshowssindeorfr, "german_waffenss_", sizeof(donotshowssindeorfr));
        Q_strcat(donotshowssindeorfr, sizeof(donotshowssindeorfr), pszUIPlayerModel + 14);
        Cvar_Set("ui_disp_playergermanmodel", va("models/player/%s.tik", donotshowssindeorfr));
    } else {
        Cvar_Set("ui_disp_playergermanmodel", va("models/player/%s.tik", pszUIPlayerModel));
    }

    Cvar_Set("ui_name", CvarGetForUI("name", "UnnamedSoldier"));
}

/*
====================
UI_SoundPicker_f
====================
*/
void UI_SoundPicker_f(void)
{
    new SoundPickerClass;
}

/*
====================
UI_ViewSpawnList_f
====================
*/
void UI_ViewSpawnList_f(void)
{
    str modelpath = "models";

    ViewSpawnerClass *picker = new ViewSpawnerClass;
    picker->Setup("models", modelpath, ".tik");
}

/*
====================
UI_LODSpawnList_f
====================
*/
void UI_LODSpawnList_f(void)
{
    str modelpath = "models";

    LODSpawnerClass *picker = new LODSpawnerClass;
    picker->Setup("models", modelpath, ".tik");
}

/*
====================
UI_Notepad_f
====================
*/
void UI_Notepad_f(void)
{
    if (Cmd_Argc() > 1) {
        UI_LoadNotepadFile(Cmd_Argv(1));
    } else {
        UI_LoadNotepadFile(NULL);
    }
}

/*
====================
UI_EditScript_f
====================
*/
void UI_EditScript_f(void)
{
    const char *info;
    const char *mname;
    str         mapname;
    str         mappath;

    // editscript only works in-game
    if (clc.state != CA_ACTIVE) {
        Com_Printf("You need to load a map to edit its script\n");
        return;
    }

    mname   = Info_ValueForKey(&cl.gameState.stringData[cl.gameState.stringOffsets[CS_SERVERINFO]], "mapname");
    mapname = mname;

    // remove the spawnpoint name
    if (strchr(mname, '$')) {
        info                  = strchr(mname, '$');
        mapname[info - mname] = 0;
    }

    // make sure the map is loaded
    if (!strcmp(mapname, "")) {
        Com_Printf("No map loaded?\n");
        return;
    }

    mappath = "maps/" + mapname + ".scr";

    if (!UI_LoadNotepadFile(mappath)) {
        Com_Printf("Couldn't load/find script file for %s\n", mappath.c_str());
    }
}

/*
====================
UI_EditShader_f
====================
*/
void UI_EditShader_f(void)
{
    str shaderpath;

    if (Cmd_Argc() != 2) {
        Com_Printf("Usage: Editshader <file>\n");
        return;
    }

    shaderpath = "scripts/" + str(Cmd_Argv(1)) + ".shader";

    if (!UI_LoadNotepadFile(shaderpath)) {
        Com_Printf("Couldn't open shader named %s\n", shaderpath.c_str());
    }
}

/*
====================
UI_EditSpecificShader_f
====================
*/
void UI_EditSpecificShader_f(void) {}

/*
====================
UI_LoadMenu
====================
*/
void UI_LoadMenu(const char *name)
{
    char buffer[256];

    Com_sprintf(buffer, sizeof(buffer), "ui/%s", name);
    COM_StripExtension(buffer, buffer, sizeof(buffer));
    Q_strcat(buffer, 256, ".urc");

    new UILayout(buffer);
    uWinMan.CreateMenus();
    UI_FocusMenuIfExists();
}

/*
====================
UI_LoadMenu_f
====================
*/
void UI_LoadMenu_f(void)
{
    UI_LoadMenu(Cmd_Argv(1));
}

/*
====================
CvarGetForUI
====================
*/
const char *CvarGetForUI(const char *name, const char *defval)
{
    cvar_t *cvar = Cvar_FindVar(name);

    if (cvar) {
        if (cvar->latchedString && *cvar->latchedString) {
            return cvar->latchedString;
        } else {
            return cvar->string;
        }
    } else {
        return defval;
    }
}

/*
====================
ListFilesForUI
====================
*/
void ListFilesForUI(const char *filespec)
{
    int    nfiles;
    char **filenames;

    filenames = FS_ListFiles("", filespec, qfalse, &nfiles);

    for (int i = 0; i < nfiles; i++) {
        uie.AddFileToList(filenames[i]);
    }

    FS_FreeFileList(filenames);
}

/*
====================
IsKeyDown
====================
*/
int IsKeyDown(int key)
{
    return keys[key].down;
}

/*
====================
UI_WantsKeyboard
====================
*/
void UI_WantsKeyboard()
{
    Key_SetCatcher(Key_GetCatcher() | KEYCATCH_UI);
}

struct widgettrans_s {
    const char *src;
    const char *dst;
};

static widgettrans_s s_widgettrans[2] = {
    {"Label", "FakkLabel"},
    {NULL,    NULL       }
};

/*
====================
TranslateWidgetName
====================
*/
const char *TranslateWidgetName(const char *widget)
{
    widgettrans_s *trans = &s_widgettrans[0];

    for (int i = 0; trans->src != NULL; i++, trans++) {
        if (!strcmp(trans->src, widget)) {
            return trans->dst;
        }
    }

    return NULL;
}

/*
====================
UI_Cvar_Set
====================
*/
void UI_Cvar_Set(const char *var_name, const char *value)
{
    Cvar_Set2(var_name, value, qfalse);
}

/*
====================
CL_FillUIDef
====================
*/
void CL_FillUIDef(void)
{
    CL_GetMouseState(&uid.mouseX, &uid.mouseY, &uid.mouseFlags);
    uid.time       = cls.realtime;
    uid.vidHeight  = cls.glconfig.vidHeight;
    uid.vidWidth   = cls.glconfig.vidWidth;
    uid.uiHasMouse = in_guimouse != qfalse;
}

/*
====================
UI_RegisterSound
====================
*/
sfxHandle_t UI_RegisterSound(const char *sample, qboolean streamed)
{
    return S_RegisterSound(sample, streamed, qfalse);
}

/*
====================
UI_FadeSound
====================
*/
void UI_FadeSound(float fTime)
{
    S_FadeSound(fTime);
}

/*
====================
UI_StopAll
====================
*/
void UI_StopAll()
{
    S_StopAllSounds2(qtrue);
}

/*
====================
UI_StartLocalSound
====================
*/
void UI_StartLocalSound(const char *sound_name)
{
    S_StartLocalSound(sound_name, qtrue);
}

/*
====================
UI_StartLocalSoundDialog
====================
*/
void UI_StartLocalSoundDialog(const char *sound_name)
{
    S_StartLocalSoundChannel(sound_name, qtrue, CHAN_DIALOG);
}

/*
====================
CL_FillUIImports
====================
*/
void CL_FillUIImports(void)
{
    uii.Rend_DrawBox           = re.DrawBox;
    uii.Rend_DrawPicStretched  = re.DrawStretchPic;
    uii.Rend_DrawPicStretched2 = re.DrawStretchPic2;
    uii.Rend_DrawPicTiled      = re.DrawTilePic;
    uii.Rend_GetShaderHeight   = re.GetShaderHeight;
    uii.Rend_GetShaderWidth    = re.GetShaderWidth;
    uii.Rend_DrawString        = re.DrawString;
    uii.Rend_LoadFont          = re.LoadFont;
    uii.Rend_RegisterMaterial  = re.RegisterShaderNoMip;
    uii.Rend_RefreshMaterial   = re.RefreshShaderNoMip;
    uii.Rend_Scissor           = re.Scissor;
    uii.Rend_Set2D             = re.Set2DWindow;
    uii.Rend_SetColor          = re.SetColor;
    uii.Rend_ImageExists       = re.ImageExists;

    uii.Cmd_Stuff                   = Cbuf_AddText;
    uii.Cvar_GetString              = CvarGetForUI;
    uii.Cvar_Reset                  = Cvar_Reset;
    uii.Cvar_Find                   = Cvar_FindVar;
    uii.Cvar_Set                    = UI_Cvar_Set;
    uii.File_PickFile               = PickFile;
    uii.File_FreeFile               = FS_FreeFile;
    uii.File_ListFiles              = ListFilesForUI;
    uii.File_OpenFile               = FS_ReadFile;
    uii.File_WriteFile              = FS_WriteTextFile;
    uii.Snd_PlaySound               = UI_StartLocalSound;
    uii.Snd_PlaySoundDialog         = UI_StartLocalSoundDialog;
    uii.Snd_RegisterSound           = UI_RegisterSound;
    uii.Snd_FadeSound               = UI_FadeSound;
    uii.Snd_StopAllSound            = UI_StopAll;
    uii.Alias_Add                   = Alias_Add;
    uii.Alias_FindRandom            = Alias_FindRandom;
    uii.Sys_Error                   = Com_Error;
    uii.Sys_IsKeyDown               = IsKeyDown;
    uii.Sys_Milliseconds            = Sys_Milliseconds;
    uii.Sys_Printf                  = Com_Printf;
    uii.Sys_DPrintf                 = Com_DPrintf;
    uii.Sys_GetClipboard            = Sys_GetWholeClipboard;
    uii.Sys_SetClipboard            = Sys_SetClipboard;
    uii.Cmd_CompleteCommandByNumber = Cmd_CompleteCommandByNumber;
    uii.Cvar_CompleteCvarByNumber   = Cvar_CompleteVariableByNumber;
    uii.UI_WantsKeyboard            = UI_WantsKeyboard;
    uii.Client_TranslateWidgetName  = TranslateWidgetName;
    uii.Connect                     = CL_Connect;
    uii.Key_GetKeynameForCommand    = Key_GetKeynameForCommand;
    uii.Key_GetCommandForKey        = Key_GetBinding;
    uii.Key_SetBinding              = Key_SetBinding;
    uii.Key_GetKeysForCommand       = Key_GetKeysForCommand;
    uii.Key_KeynumToString          = Key_KeynumToBindString;

    uii.GetConfigstring   = CL_ConfigString;
    uii.UI_CloseDMConsole = UI_CloseDMConsole;

    uii.GetRefSequence    = CL_GetRefSequence;
    uii.IsRendererLoaded  = CL_IsRendererLoaded;
    uii.Rend_LoadRawImage = re.LoadRawImage;
    uii.Rend_FreeRawImage = re.FreeRawImage;
}

/*
====================
CL_BeginRegistration
====================
*/
void CL_BeginRegistration(void)
{
    // HZM bug-3015: no loading-screen draw anywhere inside the renderer (re)registration - see UI_TestUpdateScreen
    const qboolean wasNoLoadDraw = s_uiNoLoadDraw;

    s_uiNoLoadDraw = qtrue;
    // init console stuff
    re.BeginRegistration(&cls.glconfig);
    cls.rendererReady = qtrue; // HZM bug-2981: R_Init has run - UI fonts may (re)load now
    uWinMan.CleanupShadersFromList();
    s_uiNoLoadDraw = wasNoLoadDraw;
}

/*
====================
CL_EndRegistration
====================
*/
void CL_EndRegistration(void)
{
    int start, end;

    start = Sys_Milliseconds();

    S_EndRegistration();
    re.EndRegistration();

    if (!Sys_LowPhysicalMemory()) {
        Com_TouchMemory();
    }

    end = Sys_Milliseconds();

    // HZM bug-3016/bug-3103: was (start - end), which always printed a negative duration.
    // Log parsers (scratchpad rr/mapload_phases.py, rr/rinit_measure.py) accept either sign.
    Com_Printf("CL_EndRegistration: %5.2f seconds\n", (float)(end - start) / 1000.0);
}

/*
====================
UI_CreateDialog
====================
*/
void UI_CreateDialog(
    const char *title,
    char       *cvarname,
    const char *command,
    const char *cancelCommand,
    int         width,
    int         height,
    const char *shader,
    const char *okshader,
    const char *cancelshader
)
{
    UIDialog *dlg     = new UIDialog;
    UIRect2D  rect    = UIRect2D((uid.vidWidth - width) / 2, (uid.vidHeight - height) / 2, width, height);
    UColor    bgColor = UWindowColor;

    dlg->Create(NULL, rect, title, bgColor, UHudColor);
    dlg->LinkCvar(cvarname);
    dlg->SetOKCommand(command);
    dlg->SetCancelCommand(cancelCommand);
    dlg->SetLabelMaterial(uWinMan.RegisterShader(shader));
    dlg->SetOkMaterial(uWinMan.RegisterShader(okshader));

    if (cancelshader) {
        dlg->SetCancelMaterial(uWinMan.RegisterShader(cancelshader));
    }

    uWinMan.ActivateControl(dlg);
}

/*
====================
UI_ResolutionChange

HZM bug-3015: the body runs with s_uiNoLoadDraw set. MenuManager::RealignMenus re-registers menu materials
(UIPulldownMenu::getAlignmentRect -> RE_RegisterShaderNoMip -> R_FindImageFile), and on gl2 every image load ticks
the loading screen; a draw from there re-entered CL_StartHunkUsers and started cgame INSIDE SCR_UpdateScreen, so a
joiner whose server changed map (into m1l1) froze on the old frame for ~15 s (measured, symbolised stacks).
====================
*/
static void UI_ResolutionChange_Body(void);

void UI_ResolutionChange(void)
{
    const qboolean wasNoLoadDraw = s_uiNoLoadDraw;

    s_uiNoLoadDraw = qtrue;
    UI_ResolutionChange_Body();
    s_uiNoLoadDraw = wasNoLoadDraw;
}

static void UI_ResolutionChange_Body(void)
{
    UIRect2D frame;

    if (com_target_game->integer >= TG_MOHTA) {
        ui_compass_scale = Cvar_Get("ui_compass_scale", "0.75", CVAR_ARCHIVE | CVAR_LATCH);
    } else {
        // Older version doesn't have an adjustable compass, so assume 0.5 by default
        ui_compass_scale = Cvar_Get("ui_compass_scale", "0.55", CVAR_ARCHIVE | CVAR_LATCH);
    }

    CL_FillUIImports();
    CL_FillUIDef();

    // Added in OPM
    //  Scaling for high resolutions
    if (uid.vidWidth > maxWidthRes && uid.vidHeight > maxHeightRes) {
        const float vidRatio = (float)uid.vidWidth / (float)uid.vidHeight;

        uid.scaleRes[0] = (float)uid.vidWidth / (maxHeightRes * vidRatio);
        uid.scaleRes[1] = (float)uid.vidHeight / maxHeightRes;
        //uid.scaleRes[0] = (float)uid.vidWidth / maxWidthRes;
        //uid.scaleRes[1] = (float)uid.vidHeight / maxHeightRes;
        uid.bHighResScaling = qtrue;
    } else {
        uid.scaleRes[0]     = 1;
        uid.scaleRes[1]     = 1;
        uid.bHighResScaling = qfalse;
    }

    if (!uie.ResolutionChange) {
        return;
    }

    if (fakk_console) {
        frame = getDefaultConsoleRectangle();
        fakk_console->setFrame(frame);
    }

    if (dm_console) {
        if (dm_console->GetQuickMessageMode()) {
            frame = getQuickMessageDMConsoleRectangle();
        } else {
            frame = getDefaultDMConsoleRectangle();
        }

        dm_console->setFrame(frame);
    }

    if (developer_console) {
        frame = getDefaultConsoleRectangle();
        developer_console->setFrame(frame);
    }

    if (scoreboardlist) {
        delete scoreboardlist;
        scoreboardlist = NULL;
        UI_CreateScoreboard();
    }

    uie.ResolutionChange();
    menuManager.RealignMenus();

    if (view3d) {
        frame = UIRect2D(0, 0, uid.vidWidth, uid.vidHeight);
        view3d->setFrame(frame);
    }

    if (gmbox) {
        frame = getDefaultGMBoxRectangle();
        gmbox->setFrame(frame);
    }

    if (dmbox) {
        frame = getDefaultDMBoxRectangle();
        dmbox->setFrame(frame);
    }
}

/*
====================
UI_FinishLoadingScreen_f
====================
*/
void UI_FinishLoadingScreen_f(void)
{
    Com_Unpause();
    UI_ForceMenuOff(qtrue);

    ui_pLoadingMenu        = NULL;
    ui_sCurrentLoadingMenu = "";
    server_loading         = qfalse;
    server_loading_waiting = qfalse;

    UI_ActivateView3D();
}

/*
====================
S_ServerLoaded
====================
*/
void S_ServerLoaded(void)
{
    if (!svs.soundsNeedLoad) {
        return;
    }
    svs.soundsNeedLoad = qfalse;

    Com_DPrintf("Loading Previous Sound State.\n");
    S_StopAllSounds2(qfalse);

    S_TriggeredMusic_Stop();
    s_bSoundPaused = qtrue;
    S_ReLoad(&svs.soundSystem);

    if (svs.tm_filename[0]) {
        S_TriggeredMusic_SetupHandle(svs.tm_filename, svs.tm_loopcount, svs.tm_offset, 0);
    }
}

// HZM coop [Customize bench QA 2026-11-09] "hzmcust typetest": focus a named widget of the current menu and feed it
// characters through the same path a keyboard uses (CL_CharEvent), so the bench's words field can be tested by a cfg-only
// harness that never touches the real keyboard or takes window focus
void UI_HzmTypeIntoWidget(const char *widget, const char *text)
{
    // [benchsize] the named field gets the keyboard for certain (a bare Activate left the keys with whichever control had
    // them - the bench's second words field)
    Menu     *m = menuManager.CurrentMenu();
    UIWidget *w = m ? m->GetNamedWidget(widget) : NULL;
    if (w) {
        uWinMan.ActivateControl(w);
    } else {
        menuManager.PassEventToWidget(widget, new Event(EV_Widget_Activate));
    }
    for (; text && *text; text++) {
        CL_CharEvent((unsigned char)*text);
    }
}

/*
====================
UI_ServerLoaded
====================
*/
void UI_ServerLoaded(void)
{
    Menu   *pCurrentMenu;
    cvar_t *pMaxClients;
    Event  *event;

    CL_UpdateSnapFlags();
    SV_ServerLoaded();
    S_FadeSound(0);
    S_ServerLoaded();

    if (!server_loading) {
        return;
    }

    UI_EndLoad();
    pMaxClients = Cvar_Get("sv_maxclients", "1", 0);

    if (com_sv_running->integer && pMaxClients->integer > 1) {
        SV_Heartbeat_f();
    }

    uWinMan.showCursor(true);

    if (!ui_pLoadingMenu) {
        UI_FinishLoadingScreen_f();
        return;
    }

    pCurrentMenu = menuManager.CurrentMenu();

    if (pCurrentMenu != ui_pLoadingMenu || !pCurrentMenu->GetNamedWidget("continuebutton") || !com_sv_running->integer
        || pMaxClients->integer > 1) {
        UI_FinishLoadingScreen_f();
        return;
    }

    if (ui_sCurrentLoadingMenu == "loading_default") {
        UI_FinishLoadingScreen_f();
        return;
    }

    server_loading_waiting = qtrue;

    event = new Event(EV_Widget_Enable);
    ui_pLoadingMenu->PassEventToWidget("continuebutton", event);

    event = new Event(EV_Widget_Disable);
    ui_pLoadingMenu->PassEventToWidget("loadingflasher", event);

    event = new Event(EV_Widget_Disable);
    ui_pLoadingMenu->PassEventToWidget("loadingbar", event);

    event = new Event(EV_Widget_Disable);
    ui_pLoadingMenu->PassEventToWidget("loadingbar_border", event);

    UI_LoadHints_SetWidgets(qfalse); // HZM loading screen: the Continue screen is the stock one

    event = new Event(EV_Widget_Activate);
    ui_pLoadingMenu->PassEventToWidget("continuebutton", event);

    Com_FakePause();
}

/*
====================
UI_ClearCenterPrint
====================
*/
void UI_ClearCenterPrint(void)
{
    if (view3d) {
        view3d->ClearCenterPrint();
    }
}

/*
====================
UI_UpdateCenterPrint
====================
*/
void UI_UpdateCenterPrint(const char *s, float alpha)
{
    view3d->UpdateCenterPrint(s, alpha);
}

/*
====================
UI_UpdateLocationPrint
====================
*/
void UI_UpdateLocationPrint(int x, int y, const char *s, float alpha)
{
    view3d->UpdateLocationPrint(x, y, s, alpha);
}

/*
====================
UI_CenterPrint_f
====================
*/
void UI_CenterPrint_f(void)
{
    const char *s;
    float       alpha;

    if (Cmd_Argc() <= 1) {
        Com_Printf("Usage: centerprintf string [alpha]\n");
        return;
    }

    s = Cmd_Argv(1);

    if (Cmd_Argc() > 2) {
        alpha = atof(Cmd_Argv(2));
    } else {
        alpha = 1.0;
    }

    UI_UpdateCenterPrint(s, alpha);
}

/*
====================
UI_LocationPrint_f
====================
*/
void UI_LocationPrint_f(void)
{
    int         x, y;
    const char *s;
    float       alpha;

    if (Cmd_Argc() <= 3) {
        Com_Printf("Usage: locatinprint x y string [alpha]\n");
        return;
    }

    x = atoi(Cmd_Argv(1));
    y = atoi(Cmd_Argv(2));

    s = Cmd_Argv(3);

    if (Cmd_Argc() > 4) {
        alpha = atof(Cmd_Argv(4));
    } else {
        alpha = 1.0;
    }

    UI_UpdateLocationPrint(x, y, s, alpha);
}

/*
====================
UI_LoadInventory_f
====================
*/
void UI_LoadInventory_f(void)
{
    UI_CloseInventory();
    CL_LoadInventory(ui_inventoryfile->string, &client_inv);
}

/*
====================
UI_ClearState
====================
*/
void UI_ClearState(void)
{
    S_FadeSound(0.0);
    UI_ClearCenterPrint();

    if (gmbox) {
        gmbox->Clear();
    }

    if (dmbox) {
        dmbox->Clear();
    }

    // Added in OPM
    SCR_StopCinematic();
}

/*
====================
UI_CheckRestart
====================
*/
void UI_CheckRestart(void)
{
    if (ui_console->integer && !fakk_console) {
        fakk_console = getNewConsole();
    }

    if (!dm_console) {
        dm_console = getNewDMConsole();
    }

    if (!ui_console->integer && fakk_console) {
        fakk_console->SendSignal(W_Destroyed);
    }

    if (ui_minicon->integer) {
        if (!mini_console) {
            UISize2D size;
            UColor   back = UColor(0.0, 0.5, 1.0, 1.0);

            size.width  = 500;
            size.height = 100;

            mini_console = new FakkMiniconsole;
            mini_console->Create(size, UHudColor, back, 0.3f);
            mini_console->setAlwaysOnBottom(true);
            mini_console->setBorderStyle(border_none);
        }
    } else if (mini_console) {
        delete mini_console;
        mini_console = NULL;
    }

    if (ui_gmbox->integer) {
        if (!gmbox) {
            UIRect2D frame;

            gmbox = new UIGMBox;
            frame = getDefaultGMBoxRectangle();

            gmbox->Create(frame, UHudColor, UHudColor, 0);
            gmbox->setAlwaysOnBottom(true);
            gmbox->setBorderStyle(border_none);
        }
    } else if (gmbox) {
        delete gmbox;
        gmbox = NULL;
    }

    if (!dmbox) {
        UIRect2D frame;

        dmbox = new UIDMBox;
        frame = getDefaultDMBoxRectangle();

        dmbox->Create(frame, UHudColor, UHudColor, 0);
        dmbox->setAlwaysOnBottom(true);
        dmbox->setBorderStyle(border_outline);
    }

    menuManager.CheckRestart();
}

/*
====================
UI_ResetCvars
====================
*/
void UI_ResetCvars(void)
{
    menuManager.ResetCVars();
}

/*
====================
UI_ShowMouse_f
====================
*/
void UI_ShowMouse_f(void)
{
    if (view3d->IsActive()) {
        uWinMan.DeactivateCurrentControl();
    }
}

/*
====================
UI_HideMouse_f
====================
*/
void UI_HideMouse_f(void)
{
    if (!view3d->IsActive()) {
        uWinMan.ActivateControl(view3d);
        IN_MouseOff();
    }
}

class TestListItem : public UIListCtrlItem
{
    str strings[3];

public:
    virtual griditemtype_t getListItemType(int which) const;
    virtual str            getListItemString(int i) const;
    virtual int            getListItemValue(int which) const;
    virtual void           DrawListItem(int iColumn, const UIRect2D& drawRect, bool bSelected, UIFont *pFont);
    virtual qboolean       IsHeaderEntry(void) const;
};

/*
====================
UI_TestListCtrl_f
====================
*/
void UI_TestListCtrl_f(void)
{
    UIFloatingWindow *wnd = new UIFloatingWindow;
    UIListCtrl       *control;
    UIRect2D          frame = UIRect2D(20, 20, 400, 300);
    TestListItem     *i1, *i2, *i3;

    wnd->Create(NULL, frame, "Test list control", UWindowColor, UHudColor);

    control = new UIListCtrl;
    control->InitFrame(
        wnd->getChildSpace(), frame.pos.x, frame.pos.y, frame.size.width, frame.size.height, border_none, "verdana-12"
    );
    control->setBackgroundColor(UWhite, true);
    control->AddColumn("name", 0, 100, false, false);
    control->AddColumn("ping", 1, 64, false, false);
    control->AddColumn("IP", 2, 64, false, false);

    for (int i = 0; i < 100; i++) {
        i1 = new TestListItem;
        control->AddItem(i1);

        i2 = new TestListItem;
        control->AddItem(i2);

        i3 = new TestListItem;
        control->AddItem(i3);
    }
}

class StatsUpdater : public Listener
{
public:
    CLASS_PROTOTYPE(StatsUpdater);

    void UpdateStats(Event *ev);
};

Event EV_StatsUpdater_UpdateStats("updatestats", EV_DEFAULT, NULL, NULL, "Update the stats on the missionLog");

CLASS_DECLARATION(Listener, StatsUpdater, NULL) {
    {NULL, NULL}
};

static StatsUpdater statsUpdater;
static str          loadName;

void StatsUpdater::UpdateStats(Event *ev)
{
    cvar_t *pMaxClients = Cvar_Get("sv_maxclients", "1", 0);

    if (!com_sv_running->integer || pMaxClients->integer > 1) {
        return;
    }

    if (paused && !paused->integer) {
        CL_AddReliableCommand("stats", qfalse);
    }

    Event *event = new Event(EV_StatsUpdater_UpdateStats);
    PostEvent(event, 2.0);
}

static int  statsRequestTime;
static bool intermission_stats_up;
static bool isMissionLogVisible;

/*
====================
UI_ShowScoreboard_f
====================
*/
void UI_ShowScoreboard_f(const char *pszMenuName)
{
    if (pszMenuName) {
        if (scoreboard_menuname.length() && str::icmp(scoreboard_menuname, pszMenuName) && scoreboard_menu) {
            scoreboard_menu->ForceHide();
        }

        scoreboard_menuname = pszMenuName;
    }

    if (UI_MenuActive()) {
        if (scoreboard_menuname.length()) {
            scoreboard_menu = menuManager.FindMenu(scoreboard_menuname);

            if (scoreboard_menu) {
                scoreboard_menu->ForceHide();
            }
        }

        if (scoreboardlist && scoreboardlist->IsVisible()) {
            scoreboardlist->setShow(false);
        }
    } else {
        if (scoreboard_menuname.length()) {
            scoreboard_menu = menuManager.FindMenu(scoreboard_menuname);

            if (scoreboard_menu) {
                UIWidget *widget = scoreboard_menu->GetContainerWidget();
                if (widget) {
                    widget->BringToFrontPropogated();
                }
                scoreboard_menu->ForceShow();
            }
        }

        if (scoreboardlist && !scoreboardlist->IsVisible()) {
            scoreboardlist->setShow(true);
        }
    }
}

/*
====================
UI_HideScoreboard_f
====================
*/
void UI_HideScoreboard_f(void)
{
    if (scoreboardlist) {
        scoreboardlist->setShow(false);
    }

    if (scoreboard_menuname.length()) {
        // Fixed in 2.30 (scoreboard_menu check)
        if (scoreboard_menu) {
            scoreboard_menu->ForceHide();
        }
    }
}

class ScoreboardListItem : public UIListCtrlItem
{
    str      strings[8];
    qboolean bColorSet;
    UColor   backColor;
    UColor   textColor;
    qboolean bTitleItem;

public:
    ScoreboardListItem();

    void SetListItemStrings(
        const char *string1,
        const char *string2,
        const char *string3,
        const char *string4,
        const char *string5,
        const char *string6,
        const char *string7,
        const char *string8
    );
    virtual griditemtype_t getListItemType(int which) const;
    virtual str            getListItemString(int i) const;
    virtual int            getListItemValue(int which) const;
    virtual void           DrawListItem(int iColumn, const UIRect2D& drawRect, bool bSelected, UIFont *pFont);
    void                   SetColors(const UColor& newTextColor, const UColor& newBackColor);
    void                   ClearColors(void);
    void                   SetTitleItem(qboolean bSet);
    virtual qboolean       IsHeaderEntry(void) const;
};

ScoreboardListItem::ScoreboardListItem()
{
    bColorSet  = false;
    bTitleItem = false;
}

void ScoreboardListItem::DrawListItem(int iColumn, const UIRect2D& drawRect, bool bSelected, UIFont *pFont)
{
    DrawBox(drawRect, backColor, 1.0);
    pFont->setColor(textColor);
    pFont->Print(
        (drawRect.pos.x + 1) / uid.scaleRes[0],
        drawRect.pos.y / uid.scaleRes[1],
        Sys_LV_CL_ConvertString(getListItemString(iColumn)),
        -1,
        uid.scaleRes
    );

    if (bTitleItem) {
        UIRect2D lineRect;
        UColor   lineColor = backColor;

        lineRect = drawRect;
        lineRect.pos.y += lineRect.size.height - 2.0;
        lineRect.size.height = 2.0;

        DrawBox(lineRect, lineColor, 1.0);
    }
}

void ScoreboardListItem::SetColors(const UColor& newTextColor, const UColor& newBackColor)
{
    textColor = newTextColor;
    backColor = newBackColor;
    bColorSet = true;
}

void ScoreboardListItem::ClearColors(void)
{
    bColorSet = false;
}

/*
====================
UI_CreateScoreboard
====================
*/
void UI_CreateScoreboard(void)
{
    int         i;
    int         iColumnWidth;
    float       w, h, x, y;
    float       fColumnScale;
    float       fR, fG, fB, fA;
    float       fFontR, fFontG, fFontB, fFontA;
    const char *pszColumnName;

    if (!cge) {
        return;
    }

    scoreboardlist = new UIListCtrl;
    cge->CG_GetScoreBoardPosition(&x, &y, &w, &h);
    scoreboard_x = x;
    scoreboard_y = y;
    scoreboard_w = w;
    scoreboard_h = h;

    SCR_AdjustFrom640(&x, &y, &w, &h);
    fColumnScale = uid.vidWidth / 640.0;
    cge->CG_GetScoreBoardColor(&fR, &fG, &fB, &fA);
    cge->CG_GetScoreBoardFontColor(&fFontR, &fFontG, &fFontB, &fFontA);

    scoreboardlist->InitFrame(NULL, x, y, w, h, -1, "verdana-12");
    scoreboardlist->setBackgroundColor(UColor(fR, fG, fB, fA), true);
    scoreboardlist->setForegroundColor(UColor(fFontR, fFontG, fFontB, fFontA));

    for (i = 0; i < 8; i++) {
        pszColumnName = cge->CG_GetColumnName(i, &iColumnWidth);
        if (!pszColumnName) {
            break;
        }

        scoreboardlist->AddColumn(pszColumnName, i, iColumnWidth * fColumnScale + 0.5, false, false);
    }

    scoreboard_header = cge->CG_GetScoreBoardDrawHeader();
    scoreboardlist->setShow(false);
    scoreboardlist->AllowActivate(false);
    scoreboardlist->setAlwaysOnBottom(true);
    scoreboardlist->SetUseScrollBar(false);
    scoreboardlist->SetDrawHeader(scoreboard_header);
    scoreboardlist->setHeaderFont("facfont-20");
}

/*
====================
UI_SetScoreBoardItem
====================
*/
void UI_SetScoreBoardItem(
    int          iItemNumber,
    const char  *pszData1,
    const char  *pszData2,
    const char  *pszData3,
    const char  *pszData4,
    const char  *pszData5,
    const char  *pszData6,
    const char  *pszData7,
    const char  *pszData8,
    const vec4_t pTextColor,
    const vec4_t pBackColor,
    qboolean     bIsHeader
)
{
    int                 i;
    float               x, y, w, h;
    ScoreboardListItem *pItem;

    if (iItemNumber >= 64) {
        return;
    }

    if (scoreboardlist) {
        cge->CG_GetScoreBoardPosition(&x, &y, &w, &h);

        // Recreate the scoreboard if it has different rect
        if (scoreboard_x != x || scoreboard_y != y || scoreboard_w != w || scoreboard_h != h
            || scoreboard_header != cge->CG_GetScoreBoardDrawHeader()) {
            delete scoreboardlist;
            scoreboardlist = NULL;
            UI_CreateScoreboard();
        }
    } else {
        UI_CreateScoreboard();
    }

    if (scoreboardlist) {
        if (iItemNumber + 1 > scoreboardlist->getNumItems()) {
            pItem = new ScoreboardListItem;
            scoreboardlist->AddItem(pItem);
        } else {
            pItem = (ScoreboardListItem *)scoreboardlist->GetItem(iItemNumber + 1);
        }

        if (pItem) {
            if (!pszData1) {
                pszData1 = "";
            }
            if (!pszData2) {
                pszData2 = "";
            }
            if (!pszData3) {
                pszData3 = "";
            }
            if (!pszData4) {
                pszData4 = "";
            }
            if (!pszData5) {
                pszData5 = "";
            }
            if (!pszData6) {
                pszData6 = "";
            }
            if (!pszData7) {
                pszData7 = "";
            }
            if (!pszData8) {
                pszData8 = "";
            }

            pItem->SetListItemStrings(pszData1, pszData2, pszData3, pszData4, pszData5, pszData6, pszData7, pszData8);

            if (pTextColor && pBackColor) {
                UColor textColor, backColor;

                textColor = UColor(pTextColor[0], pTextColor[1], pTextColor[2], pTextColor[3]);
                backColor = UColor(pBackColor[0], pBackColor[1], pBackColor[2], pBackColor[3]);
                pItem->SetColors(textColor, backColor);
            } else {
                pItem->ClearColors();
            }

            for (i = 0; i < 8; i++) {
                pItem->getListItemString(i);
            }

            pItem->SetTitleItem(bIsHeader);
        }
    }
}

/*
====================
UI_DeleteScoreBoardItems
====================
*/
void UI_DeleteScoreBoardItems(int iMaxIndex)
{
    while (iMaxIndex + 1 <= scoreboardlist->getNumItems()) {
        scoreboardlist->DeleteItem(scoreboardlist->getNumItems());
    }
}

/*
====================
UI_Hud_f
====================
*/
void UI_Hud_f(void)
{
    qboolean hide;

    if (Cmd_Argc() != 2) {
        Com_Printf("Usage: ui_hud [1|0]");
        return;
    }

    ui_hud = atoi(Cmd_Argv(1));
    hide   = !ui_hud;

    if (hud_weapons && hide) {
        hud_weapons->ForceHide();
        ui_weapHudTime = 0;
    }

    if (hud_items && hide) {
        hud_items->ForceHide();
        ui_itemHudTime = 0;
    }

    if (hud_health) {
        if (hide) {
            hud_health->ForceHide();
        } else {
            hud_health->ForceShow();
        }
    }
    if (hud_ammo) {
        if (hide) {
            hud_ammo->ForceHide();
        } else {
            hud_ammo->ForceShow();
        }
    }
    if (hud_compass) {
        if (hide) {
            hud_compass->ForceHide();
        } else {
            hud_compass->ForceShow();
        }
    }

    if (hide) {
        UI_HideHudList();
    } else {
        UI_ShowHudList();
    }

    if (ui_hud) {
        Cvar_Set("cg_hud", "1");
    } else {
        Cvar_Set("cg_hud", "0");
    }
}

/*
====================
UI_ClearConsole_f
====================
*/
void UI_ClearConsole_f(void)
{
    if (fakk_console) {
        fakk_console->Clear();
    }

    if (dm_console) {
        dm_console->Clear();
    }

    if (developer_console) {
        developer_console->Clear();
    }
}

/*
====================
HZM coop [user 2026-09-27] LAUNCH MEMORIAL

"In Memory of Vince Zampella" on black before the main menu, once per process (not after a vid_restart). It is
a startup-intro stage (cls.startStage >= HZM_MEMORIAL_STAGE_IN), so while it runs the engine itself holds back
everything that must come after it: CL_Frame only pushes the main menu and starts the menu music once
CL_FinishedIntro() (cl_main.cpp), Com_Frame only runs the command buffer then (so the What's New card's
`wait 300; pushmenu` lands after it), and every key/click goes to UI_StartStageKeyEvent. Independent of
developer and cl_playintro (the retail EA/legal intro stays off in autoexec.cfg). Never on a dedicated server
(CL_InitializeUI does not call CL_TryStartIntro there). No art (an older pk3) = no memorial.
  cl_memorial 1|0            show it at launch
  cl_memorialSkip 1|0        any key or click skips it (after cl_memorialSkipAfter seconds)
  cl_memorialTimes "1 4 1"   fade in / hold / fade out, seconds
All flags 0 (TRAPS T7). Art: scripts/coop_memorial.shader hzmMemorial, docs/tools/gen_memorial.py - drawn
centred and aspect-correct at 1024/1440 of the screen height (1:1 at 1440p), clamped to 98% of the width.
====================
*/
static int s_memorialSkipAt; // cls.realtime from which a key/click may skip
static int s_memorialT0;     // cls.realtime when it started (the ^~^~^ MEMORIAL at= offsets)
// [user 2026-10-05] "can we use the same logo anim we have for loadscreen?" - the looping old<->new medal
// (scripts/coop_loadmorph.shader hzmLoadMedalMorph) under the memorial art, fading with it. NULL = no art, no logo.
static UIReggedMaterial *s_memorialLogo;
// [user 2026-11-11] the 3D menu's rooms load under the memorial's medal (cl_uiscene.cpp UI_SceneBootPump): what is
// left, and the HOLD phase waits for it (at most HZM_MEMORIAL_LOAD_MAX ms from the start) so no load bar follows
int UI_SceneBootPump(int budgetMs);
static int s_memorialLoadLeft;
#define HZM_MEMORIAL_LOAD_MAX 60000

static void UI_MemorialPhase(int stage, float alphaStart, float alphaEnd, int ms)
{
    cls.startStage          = stage;
    intro_stage.alpha_start = alphaStart;
    intro_stage.alpha_end   = alphaEnd;
    intro_stage.fadetime    = (alphaStart != alphaEnd) ? ms : 0;
    intro_stage.starttime   = cls.realtime;
    intro_stage.endtime     = cls.realtime + ms;
}

static void UI_MemorialTimes(float *fin, float *hold, float *fout)
{
    *fin = 1.0f;
    *hold = 4.0f;
    *fout = 1.0f;
    if (cl_memorialTimes) {
        sscanf(cl_memorialTimes->string, "%f %f %f", fin, hold, fout);
    }
    *fin  = Q_clamp_float(*fin, 0.0f, 10.0f);
    *hold = Q_clamp_float(*hold, 0.0f, 30.0f);
    *fout = Q_clamp_float(*fout, 0.0f, 10.0f);
}

static float UI_MemorialAlpha(void)
{
    float frac;

    if (!intro_stage.fadetime) {
        return intro_stage.alpha_end;
    }
    frac = Q_clamp_float((cls.realtime - intro_stage.starttime) / intro_stage.fadetime, 0, 1);
    return intro_stage.alpha_start + frac * (intro_stage.alpha_end - intro_stage.alpha_start);
}

static void UI_MemorialFinish(void)
{
    // ^~^~^ markers (TRAPS T14): the smoke test reads the memorial's beats from the log
    Com_Printf("^~^~^ MEMORIAL end at=%d\n", cls.realtime - s_memorialT0);
    cls.startStage = 0; // CL_Frame now pushes the main menu and starts its music
    IN_MouseOn();
}

// CL_TryStartIntro: returns qtrue when the memorial started (the retail intro is then skipped)
static qboolean UI_MemorialStart(void)
{
    static qboolean shown = qfalse;
    float           fin, hold, fout;

    if (shown || com_dedicated->integer) {
        return qfalse;
    }
    shown = qtrue; // once per process: CL_InitializeUI runs again after every vid_restart

    if (!cl_memorial || !cl_memorial->integer) {
        Com_Printf("^~^~^ MEMORIAL off (cl_memorial 0)\n");
        return qfalse;
    }
    intro_stage.material = uWinMan.RegisterShader("hzmMemorial");
    if (!intro_stage.material || !intro_stage.material->GetMaterial()) {
        Com_Printf("^~^~^ MEMORIAL none (no hzmMemorial art in this install) - straight to the menu\n");
        return qfalse;
    }

    // [user 2026-10-12] the card's own 512 px copy of the animated medal (docs/tools/gen_memorial_medal.py). An older
    // pak does not have it: its card still carries the baked badge, so no medal is drawn and it stays one badge.
    s_memorialLogo = uWinMan.RegisterShader("hzmMemorialMedalMorph");

    UI_MemorialTimes(&fin, &hold, &fout);
    IN_MouseOff(); // no GUI pointer on the black screen; clicks still arrive as keys (UI_StartStageKeyEvent)
    s_memorialT0 = cls.realtime;
    UI_MemorialPhase(HZM_MEMORIAL_STAGE_IN, 0.0f, 1.0f, (int)(fin * 1000.0f));
    s_memorialSkipAt = cls.realtime + (int)(Q_clamp_float(cl_memorialSkipAfter->value, 0.0f, 10.0f) * 1000.0f);
    Com_Printf(
        "^~^~^ MEMORIAL start in=%.1f hold=%.1f out=%.1f skip=%d after=%.1f\n",
        fin,
        hold,
        fout,
        cl_memorialSkip ? cl_memorialSkip->integer : 0,
        cl_memorialSkipAfter->value
    );
    return qtrue;
}

// UI_DrawIntro's end-of-phase callback (via CL_FinishedStartStage)
static void UI_MemorialAdvance(void)
{
    float fin, hold, fout;

    UI_MemorialTimes(&fin, &hold, &fout);
    switch (cls.startStage) {
    case HZM_MEMORIAL_STAGE_IN:
        UI_MemorialPhase(HZM_MEMORIAL_STAGE_HOLD, 1.0f, 1.0f, (int)(hold * 1000.0f));
        break;
    case HZM_MEMORIAL_STAGE_HOLD:
        if (s_memorialLoadLeft > 0 && cls.realtime - s_memorialT0 < HZM_MEMORIAL_LOAD_MAX) {
            UI_MemorialPhase(HZM_MEMORIAL_STAGE_HOLD, 1.0f, 1.0f, 100); // the menu is still loading: the medal keeps turning
            break;
        }
        Com_Printf("^~^~^ MEMORIAL loaded at=%d left=%d\n", cls.realtime - s_memorialT0, s_memorialLoadLeft);
        UI_MemorialPhase(HZM_MEMORIAL_STAGE_OUT, 1.0f, 0.0f, (int)(fout * 1000.0f));
        break;
    default:
        UI_MemorialFinish();
        break;
    }
}

// a key or click during the memorial
static void UI_MemorialKey(void)
{
    float cur;

    if (!cl_memorialSkip || !cl_memorialSkip->integer || cls.realtime < s_memorialSkipAt) {
        return;
    }
    Com_Printf("^~^~^ MEMORIAL skip at=%d stage=%d\n", cls.realtime - s_memorialT0, cls.startStage);
    if (cls.startStage == HZM_MEMORIAL_STAGE_OUT) {
        UI_MemorialFinish(); // a second press during the fade-out: straight to the menu
        return;
    }
    cur = UI_MemorialAlpha(); // a short fade-out from wherever it is, never a hard cut
    UI_MemorialPhase(HZM_MEMORIAL_STAGE_OUT, cur, 0.0f, (int)(350.0f * cur) + 1);
}

static void UI_MemorialDraw(void)
{
    const float swidth  = view3d->getFrame().getMaxX();
    const float sheight = view3d->getFrame().getMaxY();
    float       w, h, a;
    vec4_t      color;

    if (intro_stage.material && intro_stage.material->GetMaterial()) {
        // the art is 2:1; 1024/1440 of the height keeps it 1:1 at 1440p. Clamp to the width on narrow screens.
        h = sheight * (1024.0f / 1440.0f);
        w = h * 2.0f;
        if (w > swidth * 0.98f) {
            w = swidth * 0.98f;
            h = w * 0.5f;
        }
        a = UI_MemorialAlpha();
        VectorSet4(color, a, a, a, 1);
        re.SetColor(color);
        re.DrawStretchPic((swidth - w) * 0.5f, (sheight - h) * 0.5f, w, h, 0.0, 0.0, 1.0, 1.0,
                          intro_stage.material->GetMaterial());

        // [user 2026-10-12] "There should only be one badge, at the top, and it should be the animated one." The card
        // art keeps an empty 352 px slot at its top (44 px down, of the 1024 px card - gen_memorial.py) and the
        // looping old <-> new medal is drawn in it; the medal fills 460 / 512 of its own quad. Its stages carry their
        // own alphaGen, so the fade rides on rgb (on black that reads exactly as the art's fade).
        if (s_memorialLogo && s_memorialLogo->GetMaterial()) {
            const float s  = h * (352.0f / 1024.0f) * (512.0f / 460.0f);
            const float cy = (sheight - h) * 0.5f + h * ((44.0f + 176.0f) / 1024.0f);
            re.DrawStretchPic((swidth - s) * 0.5f, cy - s * 0.5f, s, s, 0.0, 0.0, 1.0, 1.0,
                              s_memorialLogo->GetMaterial());
        }
        re.SetColor(NULL);
    }

    // TEST HOOK (docs: launch memorial). Console commands do not run while the memorial is up, so a harness cannot
    // photograph it: cl_memorialShot "<ms> <ms> ..." takes an engine screenshot at each offset from the start
    // (memorial_shot_0.tga, _1, ...). Empty (the default) = nothing; never archived.
    {
        static cvar_t *shot = NULL;
        static int     nDone = 0;

        if (!shot) {
            shot = Cvar_Get("cl_memorialShot", "", 0);
        }
        if (shot->string[0]) {
            const char *sp = shot->string;
            int         k;

            for (k = 0; k < nDone && sp; k++) {
                sp = strchr(sp, ' ');
                sp = sp ? sp + 1 : NULL;
            }
            if (sp && sp[0] && cls.realtime - s_memorialT0 >= atoi(sp)) {
                Cbuf_ExecuteText(EXEC_NOW, va("screenshot memorial_shot_%d\n", nDone));
                nDone++;
            }
        }
    }

    // the menu's rooms register behind the card, ~30 ms a frame (after this frame's card is queued)
    s_memorialLoadLeft = UI_SceneBootPump(30);

    if (cls.realtime >= intro_stage.endtime) {
        CL_FinishedStartStage();
    }
}

/*
====================
CL_FinishedIntro
====================
*/
qboolean CL_FinishedIntro(void)
{
    return cls.startStage == 0;
}

qboolean UI_LeftMainMenu(void) // [bug-14361] connecting, loading a map or in a game (cl_uiscene.cpp UI_SceneLoadCoverCheck)
{
    return cls.loading == SS_LOADING || cls.loading == SS_LOADING2
        || (clc.state >= CA_CONNECTING && clc.state <= CA_ACTIVE);
}

// [user 2026-11-16, bug-11286] "intro screen and loading screen have two of the spinning icons. We just need one."
// The launch memorial (UI_MemorialDraw) and the map loading screen (ui/loadingbar.txt hzm_loadmedal) each draw their
// own turning medal; the menu-load veil (uiwinman.cpp UpdateViews) drew a second, centred one whenever the 3D menu's
// rooms were registering behind them. The veil's medal is only for a menu load nothing else covers.
// [jcinstant 2026-11-22] user: the medal "should only be there for loading screens." A client launched straight into a
// server (+connect, a joiner) leaves the 3D menu's boot load unfinished: its rooms stop pumping once the game takes the
// screen, UI_SceneLoadProgress stays >= 0, and the veil's medal sat centred over the join card and the game (8+ s,
// until the menu came back). Connected to a server (connecting .. active) the screen is the loading screen - which draws
// its own medal - or the game, so the veil's medal never draws there.
qboolean UI_OwnLoadMedalShown(void)
{
    return cls.startStage >= HZM_MEMORIAL_STAGE_IN || cls.loading == SS_LOADING || cls.loading == SS_LOADING2
        || (clc.state >= CA_CONNECTING && clc.state <= CA_ACTIVE);
}

/*
====================
CL_FinishedStartStage
====================
*/
void CL_FinishedStartStage(void)
{
    int wait;

    if (cls.startStage >= HZM_MEMORIAL_STAGE_IN) {
        UI_MemorialAdvance(); // HZM launch memorial
        return;
    }

    switch (cls.startStage++) {
    case 1:
        Cbuf_ExecuteText(EXEC_NOW, "cinematic EAlogo.RoQ\n");
        break;
    case 2:
        intro_stage.alpha_start = 0.0;
        intro_stage.alpha_end   = 1.0;

        wait                  = ui_titlescreen_fadein->value * 1000.0;
        intro_stage.fadetime  = wait;
        intro_stage.starttime = cls.realtime;
        intro_stage.endtime   = cls.realtime + wait;

        intro_stage.material = uWinMan.RegisterShader("mohaa_title");
        break;
    case 3:
        intro_stage.alpha_start = 1.0;
        intro_stage.alpha_end   = 1.0;

        wait                  = ui_legalscreen_stay->value * 1000.0;
        intro_stage.fadetime  = 0.0;
        intro_stage.starttime = cls.realtime;
        intro_stage.endtime   = cls.realtime + wait;
        break;
    case 4:
        intro_stage.alpha_start = 1.0;
        intro_stage.alpha_end   = 0.0;

        wait                  = ui_titlescreen_fadeout->value * 1000.0;
        intro_stage.fadetime  = wait;
        intro_stage.starttime = cls.realtime;
        intro_stage.endtime   = cls.realtime + wait;
        break;
    case 5:
        intro_stage.alpha_start = 0.0;
        intro_stage.alpha_end   = 1.0;

        wait                  = ui_legalscreen_fadein->value * 1000.0;
        intro_stage.fadetime  = wait;
        intro_stage.starttime = cls.realtime;
        intro_stage.endtime   = cls.realtime + wait;

        intro_stage.material = uWinMan.RegisterShader("legal");
        break;
    case 6:
        intro_stage.alpha_start = 1.0;
        intro_stage.alpha_end   = 1.0;

        wait                  = ui_legalscreen_stay->value * 1000.0;
        intro_stage.fadetime  = 0.0;
        intro_stage.starttime = cls.realtime;
        intro_stage.endtime   = cls.realtime + wait;
        break;
    case 7:
        intro_stage.alpha_start = 1.0;
        intro_stage.alpha_end   = 0.0;

        wait                  = ui_legalscreen_fadeout->value * 1000.0;
        intro_stage.fadetime  = wait;
        intro_stage.starttime = cls.realtime;
        intro_stage.endtime   = cls.realtime + wait;
        break;
    case 8:
        if (com_target_game->integer >= target_game_e::TG_MOHTA) {
            cls.startStage = 0;
            return;
        }

        Cbuf_ExecuteText(EXEC_NOW, "cinematic 2015intro.RoQ\n");
        break;
    case 9:
        Cbuf_ExecuteText(EXEC_NOW, "cinematic intro.RoQ\n");
        break;
    case 10:
        cls.startStage = 0;
        break;
    default:
        break;
    }
}

/*
====================
UI_StartStageKeyEvent
====================
*/
void UI_StartStageKeyEvent(void)
{
    if (cls.startStage >= HZM_MEMORIAL_STAGE_IN) {
        UI_MemorialKey(); // HZM launch memorial
        return;
    }

    switch (cls.startStage) {
    case 2:
        if (ui_skip_eamovie->integer) {
            SCR_StopCinematic();
        }
        break;
    case 3:
    case 4:
    case 5:
        if (ui_skip_titlescreen->integer) {
            cls.startStage = 5;
            CL_FinishedStartStage();
        }
        break;
    case 6:
    case 7:
    case 8:
        if (ui_skip_legalscreen->integer) {
            cls.startStage = 8;
            CL_FinishedStartStage();
        }
        break;
    case 9:
    case 10:
        SCR_StopCinematic();
        break;
    default:
        break;
    }
}

/*
====================
UI_StartIntro_f
====================
*/
void UI_StartIntro_f(void)
{
    cls.startStage = 1;
    IN_MouseOff();
    CL_FinishedStartStage();
}

/*
====================
CL_TryStartIntro
====================
*/
void CL_TryStartIntro(void)
{
    if (UI_MemorialStart()) {
        return; // HZM coop launch memorial
    }

    if (developer->integer || !cl_playintro->integer) {
        // No startup intro (developer mode, or the intro is disabled via `cl_playintro 0`).
        // HZM fix: only drop the console when actually in developer mode. Previously this toggled the
        // console whenever the intro was skipped, so setting `cl_playintro 0` to skip the EA logos (our
        // autoexec default) re-opened the console over the main menu at every launch. A plain intro-skip
        // must NOT show the console; the ~ key still toggles it.
        // [user 2026-09-25] ...and neither does developer mode any more: "Console always launches too" -
        // PLAY-GL2.bat sets developer 1, so the console dropped over the main menu (and the Field Report
        // card) on every launch. The ~ key opens it on demand instead (cl_keys.cpp accepts developer too).
    } else {
        // FIXME: no intro from now
        Cvar_Set(cl_playintro->name, "0");
        UI_StartIntro_f();
    }
}

/*
====================
SaveConsoleRectangle
====================
*/
static void SaveConsoleRectangle(void)
{
    bool     wasMinimized;
    UIRect2D r;

    if (!fakk_console) {
        return;
    }

    wasMinimized = fakk_console->IsMinimized();

    if (wasMinimized) {
        fakk_console->ProcessEvent(UIFloatingWindow::W_MinimizePressed);
    }

    if (!fakk_console->IsMinimized()) {
        r = fakk_console->getFrame();

        Cvar_Set(
            "ui_consoleposition", va("%d %d %d %d", (int)r.pos.x, (int)r.pos.y, (int)r.size.width, (int)r.size.height)
        );

        if (wasMinimized) {
            fakk_console->ProcessEvent(UIFloatingWindow::W_MinimizePressed);
        }
    }
}

/*
====================
LoadConsoleRectangle
====================
*/
static void LoadConsoleRectangle(void)
{
    bool wasMinimized;

    if (!fakk_console) {
        return;
    }

    wasMinimized = fakk_console->IsMinimized();

    if (wasMinimized) {
        fakk_console->ProcessEvent(UIFloatingWindow::W_MinimizePressed);
    }

    if (!fakk_console->IsMinimized() && wasMinimized) {
        fakk_console->ProcessEvent(UIFloatingWindow::W_MinimizePressed);
    }
}

/*
====================
UI_AddHud_f
====================
*/
void UI_AddHud_f(void)
{
    Menu *hud = menuManager.FindMenu(Cmd_Argv(1));

    if (hud) {
        if (!hudList.ObjectInList(hud)) {
            hudList.AddObject(hud);
        }

        hud->ShowMenu(NULL);
    } else {
        Com_DPrintf("Hud %s not found in menu system.\n", Cmd_Argv(1));
    }
}

/*
====================
UI_RemoveHud_f
====================
*/
void UI_RemoveHud_f(void)
{
    Menu *hud = menuManager.FindMenu(Cmd_Argv(1));

    if (hud && hudList.ObjectInList(hud)) {
        hud->ForceHide();
        hudList.RemoveObject(hud);
    }
}

/*
====================
UI_StartServer_f
====================
*/
void UI_StartServer_f(void)
{
    const char *map = Cmd_Argv(1);

    if (strlen(map)) {
        Cbuf_AddText(va("map %s\n", map));
    }
}

/*
====================
UI_ShowStatistics_f
====================
*/
void UI_ShowStatistics_f()
{
    cvar_t *pMaxClients = Cvar_Get("sv_maxclients", "1", 0);

    if (!com_sv_running->integer || pMaxClients->integer > 1) {
        return;
    }

    if (missionLog && !isMissionLogVisible) {
        isMissionLogVisible = true;
        missionLog->ShowMenu(NULL);
        IN_MouseOn();
    }

    if (statsRequestTime + 2000 <= cls.realtime) {
        if (paused && !paused->integer) {
            statsRequestTime = cls.realtime;
            CL_AddReliableCommand("stats", qfalse);
            Event *event = new Event(EV_StatsUpdater_UpdateStats);
            statsUpdater.PostEvent(event, 2.0);
        }
    }
}

/*
====================
UI_HideStatistics_f
====================
*/
void UI_HideStatistics_f()
{
    cvar_t *pMaxClients = Cvar_Get("sv_maxclients", "1", 0);

    if (!com_sv_running->integer || pMaxClients->integer > 1) {
        return;
    }

    if (missionLog) {
        isMissionLogVisible = false;
        missionLog->HideMenu(&EV_HideMenu);
        IN_MouseOff();
    }

    statsUpdater.CancelEventsOfType(EV_StatsUpdater_UpdateStats);
}

/*
====================
UI_SalesScreen_f
====================
*/
void UI_SalesScreen_f()
{
    if (random() > 0.5) {
        Cbuf_AddText("pushmenu sales_splash1\n");
    } else {
        Cbuf_AddText("pushmenu sales_splash2\n");
    }
}

/*
====================
CL_ShutdownUI
====================
*/
void CL_ShutdownUI(void)
{
    if (!cls.uiStarted) {
        return;
    }

    if (s_intermediateconsole) {
        delete s_intermediateconsole;
        s_intermediateconsole = NULL;
    }

    // remove all UI commands
    Cmd_RemoveCommand("pushmenu");
    Cmd_RemoveCommand("forcemenu");
    Cmd_RemoveCommand("popmenu");
    Cmd_RemoveCommand("showmenu");
    Cmd_RemoveCommand("widgetcommand");
    Cmd_RemoveCommand("uiafter");
    Cmd_RemoveCommand("uiveil");
    Cmd_RemoveCommand("listmenus");
    Cmd_RemoveCommand("togglemenu");
    Cmd_RemoveCommand("loadmenu");
    Cmd_RemoveCommand("maplist");
    Cmd_RemoveCommand("dmmapselect");
    Cmd_RemoveCommand("ui_startdmmap");
    Cmd_RemoveCommand("viewspawnlist");
    Cmd_RemoveCommand("lod_spawnlist");
    Cmd_RemoveCommand("soundpicker");
    Cmd_RemoveCommand("notepad");
    Cmd_RemoveCommand("editscript");
    Cmd_RemoveCommand("editshader");
    Cmd_RemoveCommand("inv_restart");
    Cmd_RemoveCommand("ui_showmouse");
    Cmd_RemoveCommand("ui_hidemouse");
    Cmd_RemoveCommand("ui_saveconsolepos");
    Cmd_RemoveCommand("ui_loadconsolepos");
    Cmd_RemoveCommand("ui_testlist");
    Cmd_RemoveCommand("clear");
    Cmd_RemoveCommand("ui_hud");
    Cmd_RemoveCommand("ui_resetcvars");
    Cmd_RemoveCommand("ui_checkrestart");
    Cmd_RemoveCommand("ui_addhud");
    Cmd_RemoveCommand("ui_removehud");
    Cmd_RemoveCommand("centerprint");
    Cmd_RemoveCommand("locationprint");
    Cmd_RemoveCommand("startserver");
    Cmd_RemoveCommand("finishloadingscreen");
    Cmd_RemoveCommand("playermodel");
    Cmd_RemoveCommand("ui_applyplayermodel");
    Cmd_RemoveCommand("ui_applyname");
    Cmd_RemoveCommand("ui_getplayermodel");
    Cmd_RemoveCommand("devcon");
    Cmd_RemoveCommand("+statistics");
    Cmd_RemoveCommand("-statistics");

    // HZM coop (bug-767): clear the ENTIRE hud list. The old forward loop
    // ("for (i = 0; i < NumObjects(); i++) RemoveObjectAt(i)") was broken twice over:
    // Container is 1-based (RemoveObjectAt(0) is a no-op) and removing while walking
    // forward shrinks the list under the index, so with 2+ entries all but the first
    // SURVIVED this "clear". Those survivors are raw Menu* and every Menu is freed a
    // few lines below (menuManager.DeleteAllMenus()), so each map change left 1-2
    // DANGLING pointers in hudList. The next map's CreateMenus reallocates ~100 Menus
    // into the just-freed blocks, so a stale entry lands on a random LIVE menu - and
    // UI_ShowHudList()/UI_DisplayHudList() then ForceShow() that random menu EVERY
    // FRAME. That is the un-killable "zombie menu": the stock dm_main board drawn over
    // the coop ESC menu (4th overlapping-text report), or an invisible board over the
    // team-select screen eating spawn clicks. One-shot ForceHide fixes (bug-745) could
    // never win because the per-frame ForceShow re-showed it on the next frame.
    hudList.FreeObjectList();

    // Removed in 2.0
    //  Crosshair is now handled by the cgame module
    //crosshairhud       = menuManager.FindMenu("crosshair");
    hud_weapons        = menuManager.FindMenu("hud_weapons");
    hud_items          = menuManager.FindMenu("hud_items");
    hud_health         = menuManager.FindMenu("hud_health");
    hud_compass        = menuManager.FindMenu("hud_compass");
    hud_boss           = menuManager.FindMenu("hud_boss");
    ui_pConnectingMenu = menuManager.FindMenu("connecting");

    // delete base hud
    if (view3d) {
        delete view3d;
        view3d = NULL;
    }
    if (fakk_console) {
        delete fakk_console;
        fakk_console = NULL;
    }
    if (dm_console) {
        delete dm_console;
        dm_console = NULL;
    }
    if (developer_console) {
        delete developer_console;
        developer_console = NULL;
    }
    if (mini_console) {
        delete mini_console;
        mini_console = NULL;
    }

    // delete game hud
    if (crosshairhud) {
        crosshairhud = NULL;
    }
    if (hud_weapons) {
        hud_weapons = NULL;
    }
    if (hud_items) {
        hud_items = NULL;
    }
    if (hud_health) {
        hud_health = NULL;
    }
    if (hud_ammo) {
        hud_ammo = NULL;
    }
    if (hud_compass) {
        hud_compass = NULL;
    }
    if (hud_boss) {
        hud_boss = NULL;
    }

    // delete informations hud
    if (scoreboardlist) {
        delete scoreboardlist;
        scoreboardlist = NULL;
    }
    if (gmbox) {
        delete gmbox;
        gmbox = NULL;
    }
    if (dmbox) {
        delete dmbox;
        dmbox = NULL;
    }

    // clear inventory
    client_inv.Clear();

    // shutdown the UI
    uie.Shutdown();

    // delete all menus
    menuManager.DeleteAllMenus();

    cls.uiStarted = false;
}

// HZM coop ARMORY FIT-TUNE: nudge one field of the CURRENT target transform cvar (name held in
// coop_loFitCur), so bindable keys and on-screen buttons can position any preview model live.
// The cvar holds 7 floats "offX offY offZ scale pitch yaw roll" - the same format the model widget
// reads via `modelxformcvar` (cl_uistd.cpp). Configs cannot do arithmetic; this command does.
static void UI_FitNudge_f(void)
{
    if (Cmd_Argc() < 3) {
        Com_Printf("usage: uifit <field 0-6: offX offY offZ scale pitch yaw roll> <delta>\n");
        return;
    }
    const char *target = Cvar_VariableString("coop_loFitCur");
    if (!target || !target[0]) {
        Com_Printf("^~^~^ uifit: no target - set coop_loFitCur to the transform cvar name\n");
        return;
    }
    int   field = atoi(Cmd_Argv(1));
    float delta = atof(Cmd_Argv(2));
    if (field < 0 || field > 6) {
        Com_Printf("uifit: field must be 0-6\n");
        return;
    }
    float       xf[7] = {0, 0, 0, 1, 0, 0, 0};
    const char *cur   = Cvar_VariableString(target);
    if (cur && cur[0]) {
        sscanf(cur, "%f %f %f %f %f %f %f", &xf[0], &xf[1], &xf[2], &xf[3], &xf[4], &xf[5], &xf[6]);
    }
    xf[field] += delta;
    char buf[128];
    Com_sprintf(buf, sizeof(buf), "%.2f %.2f %.2f %.3f %.1f %.1f %.1f", xf[0], xf[1], xf[2], xf[3], xf[4], xf[5], xf[6]);
    Cvar_Set(target, buf);
    Com_Printf("^~^~^ FIT %s = %s\n", target, buf);
}

// HZM coop: print every armory fit cvar (for baking the tuned values back into the generator).
static void UI_FitDump_f(void)
{
    static const char *names[] = {
        "coop_loFitCur", "coop_loPrevId", "coop_loXfmW",  "coop_loXfmT1", "coop_loXfmT2",
        "coop_loXfmT3",  "coop_loXfmT4",  "coop_loXfmH",  "coop_loXfmC",  "coop_loXfmCH", "coop_loXfmWH"
    };
    int i;
    Com_Printf("^~^~^ FITDUMP BEGIN\n");
    for (i = 0; i < (int)(sizeof(names) / sizeof(names[0])); i++) {
        Com_Printf("^~^~^ %s = %s\n", names[i], Cvar_VariableString(names[i]));
    }
    Com_Printf("^~^~^ FITDUMP END\n");
}

/*
====================
CL_InitUI
====================
*/
#define UI_OLD_API_VERSION 4

void CL_InitializeUI(void)
{
    int    nfiles;
    char **filenames;
    int    i;

    // Register all variables
    ui_minicon         = Cvar_Get("ui_minicon", "0", 1);
    ui_gmbox           = Cvar_Get("ui_gmbox", "1", 1);
    ui_consoleposition = Cvar_Get("ui_consoleposition", "", 1);
    ui_console         = Cvar_Get("ui_console", "0", 1);
    ui_crosshair       = Cvar_Get("ui_crosshair", "0", 1); // HZM coop - default OFF; archived user choice must persist (no autoexec stomp)
    ui_weaponsbar      = Cvar_Get("ui_weaponsbar", "1", 1);
    ui_weaponsbartime  = Cvar_Get("ui_weaponsbartime", "2500", 1);
    ui_itemsbar        = Cvar_Get("ui_itemsbar", "0", 1);
    sound_overlay      = Cvar_Get("soundoverlay", "0", 0);
    ui_debugload       = Cvar_Get("ui_debugload", "0", 0);
    // HZM coop [user 2026-09-26] loading-screen probe. flags 0: a diagnostic is never archived (TRAPS T7),
    // so it can never latch on in a player's saved config.
    cl_loadProbe       = Cvar_Get("cl_loadProbe", "0", 0);
    // HZM coop [user 2026-09-27] launch memorial (UI_MemorialStart). flags 0: defaults ship to everyone (TRAPS T7)
    cl_memorial          = Cvar_Get("cl_memorial", "1", 0);
    cl_memorialSkip      = Cvar_Get("cl_memorialSkip", "1", 0);
    cl_memorialSkipAfter = Cvar_Get("cl_memorialSkipAfter", "1", 0);
    cl_memorialTimes     = Cvar_Get("cl_memorialTimes", "1 4 1", 0);
    // HZM coop [user 2026-09-26] loading screen (ui/loadingbar.txt, UI_LoadHints_*). All flags 0: session values,
    // never saved. ui_loadIconScale is the medal's scalecvar and must exist BEFORE the menus below are parsed
    // (Cvar_Find); it scales position too, so it stays 1. coop_defaults.cfg seeds the same values for old exes.
    ui_loadHints       = Cvar_Get("ui_loadHints", "-1", 0);
    ui_loadHintSecs    = Cvar_Get("ui_loadHintSecs", "7", 0);
    // 100 ms (was a hard-coded 33): the medal animates at 10 frames/s, so faster redraws only cost load time
    ui_loadRedrawMs    = Cvar_Get("ui_loadRedrawMs", "100", 0);
    Cvar_Get("ui_loadhint", "", 0);
    Cvar_Get("ui_loadHintsOn", "1", 0);
    // -1 = HZM_LOADHINTNAV_AUTO. ui_loadHintNavOn is what ui/loadingbar.txt's two arrow widgets test. Only this
    // exe ever sets it to 1, so an old exe (which cannot page) never shows arrows. No cfg seeds it, on purpose.
    ui_loadHintNav     = Cvar_Get("ui_loadHintNav", "-1", 0);
    Cvar_Get("ui_loadHintNavOn", "0", 0);
    Cvar_Get("ui_loadClassic", "0", 0);
    // HZM coop [user 2026-09-28] LOADING-SCREEN ART POOL: ui/loadingbar.txt's hzm_loadart widgets show while ui_loadArtOn is 1 and draw the shader
    // named by ui_loadArtShader. Only this exe sets them (UI_LoadArt_Begin), so an old exe shows each map's own art.
    ui_loadArt = Cvar_Get("ui_loadArt", "-1", 0);
    Cvar_Get("ui_loadArtOn", "0", 0);
    Cvar_Get("ui_loadArtShader", "", 0);
    CL_LoadCine_Init(); // HZM coop [user 2026-10-18] cl_loadCinematic: a moving clip behind the tip strip and bar
    CL_LoadMusic_Init(); // HZM coop: cl_loadMusic
    Cvar_Get("ui_loadIconScale", "1", 0);
    Cvar_Get("ui_signshader", "", 0);
    ui_compass             = Cvar_Get("ui_compass", "1", 0);
    // HZM coop [user 2026-09-13] top compass bar - see UI_CompassBarTop. flags 0: a per-session value cgame
    // republishes, never a preference. coop_compassBarExe tells cgame that this exe honours the band, so a
    // new cgame on an older exe draws no bar at all rather than a bar under an unmoved kill feed.
    coop_compassBarLive    = Cvar_Get("coop_compassBarLive", "0", 0);
    Cvar_Get("coop_compassBarExe", "1", CVAR_ROM);
    ui_newvidmode          = Cvar_Get("ui_newvidmode", "-1", 0);
    ui_inventoryfile       = Cvar_Get("ui_inventoryfile", "global/inventory.txt", 0);
    ui_drawcoords          = Cvar_Get("ui_drawcoords", "0", 0);
    ui_health_start        = Cvar_Get("ui_health_start", "0", 0);
    ui_health_end          = Cvar_Get("ui_health_end", "0", 0);
    ui_GunneryEvaluation   = Cvar_Get("ui_GunneryEvaluation", "0", 0);
    ui_GroinShots          = Cvar_Get("ui_GroinShots", "0", 0);
    ui_RightArmShots       = Cvar_Get("ui_RightArmShots", "0", 0);
    ui_LeftArmShots        = Cvar_Get("ui_LeftArmShots", "0", 0);
    ui_RightLegShots       = Cvar_Get("ui_RightLegShots", "0", 0);
    ui_LeftLegShots        = Cvar_Get("ui_LeftLegShots", "0", 0);
    ui_TorsoShots          = Cvar_Get("ui_TorsoShots", "0", 0);
    ui_HeadShots           = Cvar_Get("ui_HeadShots", "0", 0);
    ui_NumEnemysKilled     = Cvar_Get("ui_NumEnemysKilled", "0", 0);
    ui_NumObjectsDestroyed = Cvar_Get("ui_NumObjectsDestroyed", "0", 0);
    ui_NumHitsTaken        = Cvar_Get("ui_NumHitsTaken", "0", 0);
    ui_PreferredWeapon     = Cvar_Get("ui_PreferredWeapon", "none", 0);
    ui_Accuracy            = Cvar_Get("ui_Accuracy", "0", 0);
    ui_NumObjectives       = Cvar_Get("ui_NumObjectives", "0", 0);
    ui_NumComplete         = Cvar_Get("ui_NumComplete", "0", 0);
    ui_NumHits             = Cvar_Get("ui_NumHits", "0", 0);
    ui_NumShotsFired       = Cvar_Get("ui_NumShotsFired", "0", 0);
    ui_gmboxspam           = Cvar_Get("ui_gmboxspam", "1", 0);
    ui_gotmedal            = Cvar_Get("ui_gotmedal", "0", 0);
    ui_success             = Cvar_Get("ui_success", "0", 0);
    ui_failed              = Cvar_Get("ui_failed", "0", 0);
    ui_returnmenu          = Cvar_Get("ui_returnmenu", "0", 0);
    ui_skip_eamovie        = Cvar_Get("ui_skip_eamovie", "1", 0);
    ui_skip_titlescreen    = Cvar_Get("ui_skip_titlescreen", "1", 0);
    ui_skip_legalscreen    = Cvar_Get("ui_skip_legalscreen", "1", 0);
    ui_titlescreen_fadein  = Cvar_Get("ui_titlescreen_fadein", "1", 0);
    ui_titlescreen_fadeout = Cvar_Get("ui_titlescreen_fadeout", "1", 0);
    ui_titlescreen_stay    = Cvar_Get("ui_titlescreen_stay", "3", 0);
    ui_legalscreen_fadein  = Cvar_Get("ui_legalscreen_fadein", "1", 0);
    ui_legalscreen_fadeout = Cvar_Get("ui_legalscreen_fadeout", "1", 0);
    ui_legalscreen_stay    = Cvar_Get("ui_legalscreen_stay", "3", 0);
    cl_greenfps            = Cvar_Get("cl_greenfps", "0", 1);
    cl_playintro           = Cvar_Get("cl_playintro", "1", 0);
    cl_movieaudio          = Cvar_Get("cl_movieaudio", "1", 0);
    Cvar_Get("ui_startmap", "", 1);
    Cvar_Get("dlg_badsave", "This save game is invalid", 0);

    Cvar_Set("cg_hud", ui_hud ? "1" : "0");

    CL_FillUIDef();
    CL_FillUIImports();
    UI_InitExports();
    uie.Init();

    UI_LoadInventory_f();
    UI_CreateScoreboard();

    // New since mohta
    // Version number
    Cvar_Set("game_version", va("v%s", com_target_shortversion->string));

    // Add all commands
    Cmd_AddCommand("pushmenu", UI_PushMenu_f);
    Cmd_AddCommand("pushmenu_sp", UI_PushMenuSP_f);
    Cmd_AddCommand("pushmenu_dm", UI_PushMenuMP_f);
    Cmd_AddCommand("forcemenu", UI_ForceMenu_f);
    Cmd_AddCommand("popmenu", UI_PopMenu_f);
    Cmd_AddCommand("showmenu", UI_ShowMenu_f);
    Cmd_AddCommand("hidemenu", UI_HideMenu_f);
    Cmd_AddCommand("widgetcommand", UI_WidgetCommand_f);
    Cmd_AddCommand("globalwidgetcommand", UI_GlobalWidgetCommand_f);
    Cmd_AddCommand("uiafter", UI_After_f);
    Cmd_AddCommand("uiveil", UI_Veil_f);
    Cmd_AddCommand("listmenus", UI_ListMenus_f);
    Cmd_AddCommand("togglemenu", UI_ToggleMenu_f);
    Cmd_AddCommand("loadmenu", UI_LoadMenu_f);
    Cmd_AddCommand("uifit", UI_FitNudge_f);      // HZM coop armory fit-tune: nudge a transform cvar field
    Cmd_AddCommand("uifitdump", UI_FitDump_f);   // HZM coop: print armory fit cvars for baking
    Cmd_AddCommand("maplist", UI_MapList_f);
    Cmd_AddCommand("dmmapselect", UI_DMMapSelect_f);
    Cmd_AddCommand("ui_startdmmap", UI_StartDMMap_f);
    Cmd_AddCommand("viewspawnlist", UI_ViewSpawnList_f);
    Cmd_AddCommand("lod_spawnlist", UI_LODSpawnList_f);
    Cmd_AddCommand("soundpicker", UI_SoundPicker_f);
    Cmd_AddCommand("notepad", UI_Notepad_f);
    Cmd_AddCommand("editscript", UI_EditScript_f);
    Cmd_AddCommand("editshader", UI_EditShader_f);
    Cmd_AddCommand("editspecificshader", UI_EditSpecificShader_f);
    Cmd_AddCommand("inv_restart", UI_LoadInventory_f);
    Cmd_AddCommand("ui_showmouse", UI_ShowMouse_f);
    Cmd_AddCommand("ui_hidemouse", UI_HideMouse_f);
    Cmd_AddCommand("ui_saveconsolepos", SaveConsoleRectangle);
    Cmd_AddCommand("ui_loadconsolepos", LoadConsoleRectangle);
    Cmd_AddCommand("ui_testlist", UI_TestListCtrl_f);
    Cmd_AddCommand("clear", UI_ClearConsole_f);
    Cmd_AddCommand("ui_hud", UI_Hud_f);
    Cmd_AddCommand("ui_resetcvars", UI_ResetCvars);
    Cmd_AddCommand("ui_checkrestart", UI_CheckRestart);
    Cmd_AddCommand("centerprint", UI_CenterPrint_f);
    Cmd_AddCommand("locationprint", UI_LocationPrint_f);
    Cmd_AddCommand("ui_addhud", UI_AddHud_f);
    Cmd_AddCommand("ui_removehud", UI_RemoveHud_f);
    Cmd_AddCommand("startserver", UI_StartServer_f);
    Cmd_AddCommand("finishloadingscreen", UI_FinishLoadingScreen_f);
    Cmd_AddCommand("playermodel", UI_PlayerModel_f);
    Cmd_AddCommand("ui_applyplayermodel", UI_ApplyPlayerModel_f);
    Cmd_AddCommand("ui_getplayermodel", UI_GetPlayerModel_f);
    Cmd_AddCommand("ui_applyname", UI_ApplyName_f);
    Cmd_AddCommand("+statistics", UI_ShowStatistics_f);
    Cmd_AddCommand("-statistics", UI_HideStatistics_f);
    Cmd_AddCommand("setreturnmenu", UI_SetReturnMenuToCurrent);
    Cmd_AddCommand("gotoreturnmenu", UI_PushReturnMenu_f);
    Cmd_AddCommand("salesscreen", UI_SalesScreen_f);
    Cmd_AddCommand("launchgamespy", UI_LaunchGameSpy_f);

    if (developer->integer) {
        UColor bgColor;

        Cmd_AddCommand("devcon", UI_ToggleDeveloperConsole_f);

        developer_console = new UIFloatingConsole;

        bgColor = UWindowColor;

        developer_console->Create(NULL, getDefaultConsoleRectangle(), "Developer Console", bgColor, UHudColor);
        developer_console->setConsoleHandler(ConsoleCommandHandler);
        developer_console->setConsoleBackground(UBlack, 0.800000011920929);
        developer_console->setShow(false);
        developer_console->Connect(&s_consolehider, UIFloatingWindow::W_ClosePressed, UIFloatingWindow::W_ClosePressed);
        developer_console->Connect(&s_consolehider, W_Destroyed, W_Destroyed);
    }

    // Create the 3D view
    view3d = new View3D;
    view3d->setAlwaysOnBottom(true);
    view3d->InitFrame(NULL, 0, 0, uid.vidWidth, uid.vidHeight, -1, "facfont-20");
    view3d->setName("view3d");
    view3d->InitSubtitle();

    memset(&intro_stage, 0, sizeof(intro_stage));

    // Register the loading material
    ui_static_materials.loading = uWinMan.RegisterShader("textures/menu/loading");

    if (ui_console->integer || developer->integer > 0) {
        // Create the console (starts HIDDEN via getNewConsole/setShow(false); toggled with the console key).
        // HZM fix: do NOT create the mini-console here. It was gated on ui_console (not ui_minicon) and never
        // hidden, so with `ui_console 1` (console enabled in Advanced Options) a console box dropped over the
        // menu at every launch. The mini-console is created only when ui_minicon is set - UI_CheckRestart
        // (further down) already handles that. So ui_console now just enables the ~ console without auto-showing.
        fakk_console = getNewConsole();
    }

    // Create the dm console
    if (!dm_console) {
        dm_console = getNewDMConsole();
    }

    // Create the game message box
    if (ui_gmbox->integer && !gmbox) {
        gmbox = new UIGMBox;
        gmbox->Create(getDefaultGMBoxRectangle(), UHudColor, UHudColor, 0.0);
        gmbox->setAlwaysOnBottom(true);
        gmbox->setBorderStyle(border_none);
    }

    // Create the deathmatch message box
    if (!dmbox) {
        dmbox = new UIDMBox;
        dmbox->Create(getDefaultDMBoxRectangle(), UHudColor, UHudColor, 0.0);
        dmbox->setAlwaysOnBottom(true);
        dmbox->setBorderStyle(border_outline);
    }

    // Load all urc files
    filenames = FS_ListFiles("ui/", "urc", qfalse, &nfiles);

    for (i = 0; i < nfiles; i++) {
        char szFilename[MAX_QPATH];

        Com_sprintf(szFilename, sizeof(szFilename), "ui/%s", filenames[i]);
        new UILayout(szFilename);
    }

    FS_FreeFileList(filenames);

    uWinMan.CreateMenus();

    // find the crosshair
    // Removed in 2.0
    //  Crosshair is now handled by the cgame module
    //crosshairhud = menuManager.FindMenu("crosshair");
    // find weapons hud
    hud_weapons = menuManager.FindMenu("hud_weapons");
    // find items hud
    hud_items = menuManager.FindMenu("hud_items");
    // find the health hud
    hud_health = menuManager.FindMenu("hud_health");
    // find the compass hud
    hud_compass = menuManager.FindMenu("hud_compass");
    // find the boss health hud
    hud_boss = menuManager.FindMenu("hud_boss");
    // find the stats screen
    missionLog = menuManager.FindMenu("StatsScreen");
    // find the connection menu
    ui_pConnectingMenu = menuManager.FindMenu("connecting");

    if (crosshairhud) {
        crosshairhud->ShowMenu(NULL);
    }
    if (hud_health) {
        hud_health->ShowMenu(NULL);
    }
    if (hud_compass) {
        hud_compass->ShowMenu(NULL);
    }

    // find the main menu
    mainmenu = menuManager.FindMenu("main");

    IN_MouseOn();

    // realign menus
    menuManager.RealignMenus();

    // clear input
    CL_ClearButtons();

    cls.uiStarted = qtrue;

    if (!com_dedicated->integer) {
        CL_TryStartIntro();
    }
}

static char        **loadStrings;
static unsigned int *loadTimes;
static char         *loadStringsBuffer;

class LoadResourceInfo
{
public:
    class LoadResourceInfo *next;
    unsigned int            loadCount;
    char                    name[1];

public:
    LoadResourceInfo();
};

static LoadResourceInfo *loadHead;

/*
====================
UI_BeginLoadResource
====================
*/
void UI_BeginLoadResource(void)
{
    clock_t time = clock();

    startCountHigh = time >> 32;
    startCountLow  = time;
}

/*
====================
UI_EndLoadResource
====================
*/
void UI_EndLoadResource(void)
{
    clock_t time;

    time =
        clock() - (((clock_t)startCountHigh << 32) | startCountLow) + (((clock_t)loadCountHigh << 32) | loadCountLow);

    loadCountHigh = time >> 32;
    loadCountLow  = time;
    loadCount     = time >> 25;
}

/*
====================
UI_EndLoadResource
====================
*/
void UI_EndLoadResource(const char *name)
{
    LoadResourceInfo *newLoadHead;

    if (!loadCount) {
        return;
    }

    newLoadHead            = (LoadResourceInfo *)Z_Malloc(sizeof(LoadResourceInfo) + strlen(name));
    newLoadHead->next      = loadHead;
    newLoadHead->loadCount = loadCount;
    strcpy(newLoadHead->name, name);
    loadHead = newLoadHead;

    loadNumber++;
    loadCountLow  = 0;
    loadCountHigh = 0;
}

/*
====================
UI_IsResourceLoaded
====================
*/
qboolean UI_IsResourceLoaded(const char *name)
{
    switch (*name) {
    case 97:
    case 98:
    case 99:
    case 100:
    case 101:
    case 104:
        return TIKI_FindTikiAnim(name + 1) != NULL;
    case 103:
        return SkeletorCacheFindFilename(name + 1, NULL);
    case 107:
        return S_IsSoundRegistered(name + 1);
    case 110:
        return uii.Rend_ImageExists(name + 1);
    default:
        return qfalse;
    }
}

/*
====================
UI_RegisterLoadResource
====================
*/
void UI_RegisterLoadResource(const char *name)
{
    int i, j;
    int low, high;

    low  = 0;
    high = loadNumber - 1;

    while (low <= high) {
        i = (low + high) / 2;
        j = strcmp(name, loadStrings[i]);

        if (j < 0) {
            high = i - 1;
        } else if (j > 0) {
            low = i + 1;
        } else {
            currentLoadTime += loadTimes[i];
            loadTimes[i] = 0;
            break;
        }
    }
}

/*
====================
HZM coop [user 2026-09-26] LOADING-SCREEN PROBE (cl_loadProbe)

docs/proposals/loading_screen_2026-09-26/research.md section 5, "probe first": the baseline every
loading-screen change is measured against - how many frames the player really sees during a map load,
and where the screen freezes. cl_loadProbe 1 (flags 0, default 0) prints, once per load:
  ^~^~^ LOADDRAW  the summary (UI_EndLoad / UI_AbortLoad, or a new UI_BeginLoad mid-load)
  ^~^~^ LOADGAP   the LOADPROBE_TOPGAPS longest freezes: length, when, and the resource names either side
Frames are counted in SCR_UpdateScreen (UI_LoadScreenFrame*), so the probe sees EVERY frame of the load -
the throttled UI_LoadResource ticks and the ordinary CL_Frame redraws between blocking calls - but only
frames that really drew: the SCR_UpdateScreen recursion guard returns before the hooks, and a tick it
swallowed is counted as 'supp'. The first gap starts at UI_BeginLoad, so on gl2 it contains the per-map
R_Init, during which the PREVIOUS frame stays on screen. Read-only: it never draws or loads anything.
====================
*/
#define LOADPROBE_TOPGAPS  5
#define LOADPROBE_NAMELEN  48
#define LOADPROBE_FROZENMS 200 // a gap at least this long counts toward 'frozen' / 'n200'

typedef struct {
    int  ms;
    int  at;
    char before[LOADPROBE_NAMELEN];
    char after[LOADPROBE_NAMELEN];
} loadProbeGap_t;

static struct {
    qboolean       active;
    int            tickDepth;     // > 0 while UI_TestUpdateScreen is inside SCR_UpdateScreen
    char           map[MAX_QPATH];
    const char    *path;          // "listen" or "remote"
    int            startMs;
    int            firstFrameMs;  // UI_BeginLoad -> end of the first loading frame; -1 until drawn
    int            lastDrawEnd;
    int            hunkStart;
    int            drawStart;
    int            draws;         // loading frames that really drew
    int            tickDraws;     // ... of which a UI_LoadResource tick drew
    int            suppressed;    // ticks past the throttle that the recursion guard swallowed
    int            pumpOnly;      // ticks that only pumped messages: renderer down or mid-registration (bug-3015)
    int            drawMsTotal;
    int            drawMsMax;
    int            hunkMs;        // CL_StartHunkUsers inside a loading frame (gl2 R_Init, cgame init)
    int            resources;     // UI_LoadResource calls
    int            srvDoneMs;     // "*143" = SV_SpawnServer finished; -1 if not seen (remote client)
    int            frozenMs;      // sum of gaps >= LOADPROBE_FROZENMS
    int            frozenCount;
    int            hints;         // hint lines shown (loading-screen hints)
    char           lastRes[LOADPROBE_NAMELEN];
    char           resAtLastDraw[LOADPROBE_NAMELEN];
    loadProbeGap_t top[LOADPROBE_TOPGAPS];
} s_loadProbe;

static const char *UI_LoadProbe_Class(const char *name)
{
    int n;

    switch (name[0]) {
    case 0:
        return "none";
    case 'a':
    case 'b':
    case 'c':
    case 'd':
    case 'e':
    case 'h':
        return "tiki";
    case 'g':
        return "anim";
    case 'l':
        return "skel";
    case 'k':
        return "sound";
    case 'n':
        return "image";
    case 's':
        return "patch";
    case 'm':
    case 'o':
        return "alias";
    case 'i':
        return "entity";
    case 'B':
        return "begin";
    case '*':
        if (name[1] == 't') {
            return "aliastick";
        }
        if (!strcmp(name, "*end")) {
            return "end";
        }
        n = atoi(name + 1);
        if (n == 124) {
            return "rinit";
        }
        if (n >= 132 && n <= 143) {
            return "server";
        }
        if (n >= 144 && n <= 150) {
            return "spawn";
        }
        return "mark";
    default:
        return "other";
    }
}

static void UI_LoadProbe_Report(const char *reason)
{
    int i;
    int now = Sys_Milliseconds();

    if (!s_loadProbe.active) {
        return;
    }
    s_loadProbe.active = qfalse;

    Com_Printf(
        "^~^~^ LOADDRAW map=%s path=%s end=%s ms=%d first=%d draws=%d tick=%d supp=%d pump=%d redrawms=%d drawms=%d drawmax=%d hunk=%d "
        "res=%d srv=%d frozen=%d n200=%d hints=%d maxgap=%d phase=%s->%s before=%s after=%s r=%s vsync=%d mode=%s\n",
        s_loadProbe.map,
        s_loadProbe.path,
        reason,
        now - s_loadProbe.startMs,
        s_loadProbe.firstFrameMs,
        s_loadProbe.draws,
        s_loadProbe.tickDraws,
        s_loadProbe.suppressed,
        s_loadProbe.pumpOnly,
        ui_loadRedrawMs ? ui_loadRedrawMs->integer : -1,
        s_loadProbe.drawMsTotal,
        s_loadProbe.drawMsMax,
        s_loadProbe.hunkMs,
        s_loadProbe.resources,
        s_loadProbe.srvDoneMs,
        s_loadProbe.frozenMs,
        s_loadProbe.frozenCount,
        s_loadProbe.hints,
        s_loadProbe.top[0].ms,
        UI_LoadProbe_Class(s_loadProbe.top[0].before),
        UI_LoadProbe_Class(s_loadProbe.top[0].after),
        s_loadProbe.top[0].before[0] ? s_loadProbe.top[0].before : "-",
        s_loadProbe.top[0].after[0] ? s_loadProbe.top[0].after : "-",
        Cvar_VariableString("cl_renderer"),
        Cvar_VariableIntegerValue("r_swapInterval"),
        cls.loading == SS_LOADING2 ? "bar" : "flasher"
    );

    for (i = 0; i < LOADPROBE_TOPGAPS; i++) {
        if (s_loadProbe.top[i].ms <= 0) {
            break;
        }
        Com_Printf(
            "^~^~^ LOADGAP map=%s rank=%d ms=%d at=%d phase=%s->%s before=%s after=%s\n",
            s_loadProbe.map,
            i + 1,
            s_loadProbe.top[i].ms,
            s_loadProbe.top[i].at,
            UI_LoadProbe_Class(s_loadProbe.top[i].before),
            UI_LoadProbe_Class(s_loadProbe.top[i].after),
            s_loadProbe.top[i].before[0] ? s_loadProbe.top[i].before : "-",
            s_loadProbe.top[i].after[0] ? s_loadProbe.top[i].after : "-"
        );
    }
}

static void UI_LoadProbe_Begin(const char *mapname)
{
    // a new gamestate mid-load: close the old record rather than merging two loads into one
    UI_LoadProbe_Report("restart");

    if (!cl_loadProbe || !cl_loadProbe->integer) {
        return;
    }

    {
        const int tickDepth = s_loadProbe.tickDepth; // survives the reset if a load begins inside a tick
        Com_Memset(&s_loadProbe, 0, sizeof(s_loadProbe));
        s_loadProbe.tickDepth = tickDepth;
    }
    s_loadProbe.active       = qtrue;
    s_loadProbe.startMs      = Sys_Milliseconds();
    s_loadProbe.lastDrawEnd  = s_loadProbe.startMs;
    s_loadProbe.firstFrameMs = -1;
    s_loadProbe.srvDoneMs    = -1;
    s_loadProbe.path         = (com_sv_running && com_sv_running->integer) ? "listen" : "remote";
    Q_strncpyz(s_loadProbe.map, mapname, sizeof(s_loadProbe.map));
    Q_strncpyz(s_loadProbe.lastRes, "BEGIN", sizeof(s_loadProbe.lastRes));
    Q_strncpyz(s_loadProbe.resAtLastDraw, "BEGIN", sizeof(s_loadProbe.resAtLastDraw));
}

static void UI_LoadProbe_Resource(const char *name)
{
    if (!s_loadProbe.active) {
        return;
    }
    s_loadProbe.resources++;
    Q_strncpyz(s_loadProbe.lastRes, name, sizeof(s_loadProbe.lastRes));
    if (s_loadProbe.srvDoneMs < 0 && !strcmp(name, "*143")) {
        s_loadProbe.srvDoneMs = Sys_Milliseconds() - s_loadProbe.startMs;
    }
}

static void UI_LoadProbe_Gap(int gap, int at)
{
    int i, j;

    if (gap >= LOADPROBE_FROZENMS) {
        s_loadProbe.frozenMs += gap;
        s_loadProbe.frozenCount++;
    }

    for (i = 0; i < LOADPROBE_TOPGAPS; i++) {
        if (gap > s_loadProbe.top[i].ms) {
            break;
        }
    }
    if (i >= LOADPROBE_TOPGAPS) {
        return;
    }
    for (j = LOADPROBE_TOPGAPS - 1; j > i; j--) {
        s_loadProbe.top[j] = s_loadProbe.top[j - 1];
    }
    s_loadProbe.top[i].ms = gap;
    s_loadProbe.top[i].at = at;
    Q_strncpyz(s_loadProbe.top[i].before, s_loadProbe.resAtLastDraw, sizeof(s_loadProbe.top[i].before));
    Q_strncpyz(s_loadProbe.top[i].after, s_loadProbe.lastRes, sizeof(s_loadProbe.top[i].after));
}

/*
====================
HZM coop [user 2026-09-26] LOADING-SCREEN HINTS (ui/loadhints.txt -> ui_loadhint)

The hint strip of ui/loadingbar.txt is a linkcvar label on ui_loadhint, re-read on every draw. Nothing else can
change a cvar during a blocking load - no script, cfg or timer runs - so the exe does it:
  UI_BeginLoad      reads ui/loadhints.txt (every load: a few KB, and it follows pk3 updates), keeps the lines
                    whose tag fits this load ([G] always, [C] coop, [M] multiplayer), shuffles them and publishes
                    the first. Also republishes ui_loadHintsOn and re-enables our widgets (SP Continue hid them).
  each loading      UI_LoadScreenFramePreDraw advances to the next line every ui_loadHintSecs, JUST BEFORE the
  frame             frame draws, so a new hint is on screen the moment it changes. The timer starts at the FIRST
                    drawn frame: gl2's per-map R_Init can hold the previous frame for up to ~15 s, and a hint that
                    expired unseen would be wasted.
  UI_EndLoad        stops. UI_ServerLoaded hides our widgets when single player's Continue button appears.
It only ever writes cvars: it never touches fonts or the renderer (bug-2981), and adds no redraw of its own.
ui_loadHints: -1 = auto (HZM_LOADHINTS_AUTO), 0 = off (strip and hint hidden), 1 = on. flags 0, never saved, so a
change of the auto default reaches every player (TRAPS T7). An old exe shows the one hint coop_defaults.cfg seeds;
a missing or unreadable file (e.g. a pure server without the coop pak) keeps the last good list, or the seed.
====================
*/
#define HZM_LOADHINTS_AUTO 1 // ui_loadHints -1 means this. ON: user decision 2026-09-26 (ship all 60 hints).
#define LOADHINTS_MAX      256 // [2026-10-05] was 128 - the file reached it; an older exe just shows the first 128
#define LOADHINT_LEN       128

static struct {
    int          count;                        // lines in the last good read of ui/loadhints.txt
    char         text[LOADHINTS_MAX][LOADHINT_LEN];
    char         tag[LOADHINTS_MAX];           // 'C', 'M' or 'G'
    int          order[LOADHINTS_MAX];         // this load's shuffled, mode-filtered line indices
    int          orderCount;
    int          pos;
    int          nextMs;                       // 0 = start the timer at the first drawn frame
    int          lastShownPlus1;               // survives loads: a load never opens on the hint the last one showed
    unsigned int rng;
    qboolean     active;
    qboolean     nav;                          // LEFT/RIGHT paging on for this load (ui_loadHintNavOn 1)
} s_loadHints;

// ours in ui/loadingbar.txt; the engine never addresses them otherwise
static const char *s_loadHintWidgets[] = {
    "hzm_loadmedal", "hzm_loadhint", "hzm_loadhint_bg", "hzm_loadhint_line", "hzm_loadhint_prev", "hzm_loadhint_next"
};

static void UI_LoadHints_SetWidgets(qboolean enable)
{
    int i;

    if (!ui_pLoadingMenu) {
        return;
    }
    for (i = 0; i < (int)ARRAY_LEN(s_loadHintWidgets); i++) {
        // Menu::PassEventToWidget leaks the event when no widget has the name, so an older or third-party
        // loadingbar.txt without our widgets must not be sent one
        if (ui_pLoadingMenu->GetNamedWidget(s_loadHintWidgets[i])) {
            ui_pLoadingMenu->PassEventToWidget(
                s_loadHintWidgets[i], new Event(enable ? EV_Widget_Enable : EV_Widget_Disable)
            );
        }
    }
}

static void UI_LoadHints_Read(void)
{
    char       *buf = NULL;
    const char *p, *end;
    long        len;
    int         n;

    len = FS_ReadFile("ui/loadhints.txt", (void **)&buf);
    if (len <= 0 || !buf) {
        return; // keep the last good list
    }

    n   = 0;
    p   = buf;
    end = buf + len;
    while (p < end && n < LOADHINTS_MAX) {
        const char *ls = p;
        const char *le;
        char        tag = 'G';
        int         k;

        while (p < end && *p != '\n') {
            p++;
        }
        le = p;
        if (p < end) {
            p++;
        }

        while (ls < le && (*ls == ' ' || *ls == '\t')) {
            ls++;
        }
        while (le > ls && (le[-1] == '\r' || le[-1] == ' ' || le[-1] == '\t')) {
            le--;
        }
        if (le <= ls || *ls == '#' || (le - ls >= 2 && ls[0] == '/' && ls[1] == '/')) {
            continue;
        }
        if (le - ls >= 3 && ls[0] == '[' && ls[2] == ']' && (ls[1] == 'C' || ls[1] == 'M' || ls[1] == 'G')) {
            tag = ls[1];
            ls += 3;
            while (ls < le && (*ls == ' ' || *ls == '\t')) {
                ls++;
            }
        }
        if (le <= ls) {
            continue;
        }

        for (k = 0; ls < le && k < LOADHINT_LEN - 1; ls++) {
            // the verdana glyph set is ASCII 32-126 (docs/tools/loadscreen_lint.py rejects anything else)
            s_loadHints.text[n][k++] = (*ls >= 32 && *ls <= 126) ? *ls : '?';
        }
        s_loadHints.text[n][k] = 0;
        s_loadHints.tag[n]     = tag;
        n++;
    }
    FS_FreeFile(buf);

    if (n > 0) {
        s_loadHints.count = n;
    }
}

static qboolean UI_LoadHints_IsMpLoad(const char *mapname)
{
    const char *info;

    // stock and custom MP maps
    if (!Q_stricmpn(mapname, "dm/", 3) || !Q_stricmpn(mapname, "obj/", 4) || !Q_stricmpn(mapname, "lib/", 4)) {
        return qtrue;
    }
    if (com_sv_running && com_sv_running->integer) {
        // the host: a campaign map played as an MP arena (Push etc.) is launched with the one-shot sv_mpForceArena,
        // which SV_SpawnServer consumes only AFTER CL_MapLoading has called us (sv_init.c, bug-2836)
        return Cvar_VariableIntegerValue("sv_mpForceArena") ? qtrue : qfalse;
    }
    // a joiner: the server put the arena variant in serverinfo before it sent this gamestate
    info = cl.gameState.stringData + cl.gameState.stringOffsets[CS_SERVERINFO];
    return !Q_stricmp(Info_ValueForKey(info, "sv_mapVariant"), "mp") ? qtrue : qfalse;
}

static void UI_LoadHints_Show(void)
{
    const int idx = s_loadHints.order[s_loadHints.pos];

    s_loadHints.lastShownPlus1 = idx + 1;
    Cvar_Set("ui_loadhint", s_loadHints.text[idx]);

    if (s_loadProbe.active) {
        s_loadProbe.hints++;
        Com_Printf(
            "^~^~^ LOADHINT map=%s n=%d/%d line=%d tag=%c at=%d\n",
            s_loadProbe.map,
            s_loadHints.pos + 1,
            s_loadHints.orderCount,
            idx + 1,
            s_loadHints.tag[idx],
            Sys_Milliseconds() - s_loadProbe.startMs
        );
    }
}

/*
====================
HZM coop [user 2026-09-27] LOADING-SCREEN HINT ARROWS

LEFT/RIGHT page back and forth through this load's hints and restart the ui_loadHintSecs timer, so a hint the player
picked stays up for a full period. A load is mostly one blocking call, so there are two ways in:
  UI_TestUpdateScreen  while the load blocks, no client frame runs and every key waits in the SDL queue until the
                       load ends. After each tick's message pump, IN_TakeLoadingNavKeys (sdl_input.c) takes the
                       LEFT/RIGHT KEY-DOWNS out of that queue. Key-ups and every other key stay queued exactly as before.
  CL_KeyEvent          (cl_keys.cpp) the stretches that do run frames, e.g. a joiner waiting on the server.
A press belongs to the hint strip from its key-down to its key-up (s_loadNavHeld). Its auto-repeats are swallowed
without paging, and its key-up is swallowed too, so the game never sees half a key press. Ownership ends with the
load. If a key is still held when the load ends, its key-up reaches the game with no matching key-down, which does
nothing, and SDL drops in-game auto-repeats (sdl_input.c IN_ProcessEvents). So a key held through the end of a load
never fires a bind. The keypad arrows are not taken (autoexec.cfg binds them to dev tools).
The arrows are two ui/loadingbar.txt widgets (hzm_loadhint_prev/next). They show only while ui_loadHintNavOn is 1,
and only this exe ever sets it, so an old exe that cannot page never shows them. UI_LoadHints_PlaceNav moves them
beside the hint text on every drawn frame. They register and draw like every other loading-menu widget
(UI_LoadScreenPrimeMaterials primes them - bug-3015).
ui_loadHintNav: -1 = auto (HZM_LOADHINTNAV_AUTO), 0 = off (keys pass through, no arrows), 1 = on. flags 0 (TRAPS T7).
====================
*/
#define HZM_LOADHINTNAV_AUTO 1 // ui_loadHintNav -1 means this. ON: user decision 2026-09-27 (design A).
#define LOADNAV_GAP          8.0f  // virtual px between the hint text and an arrow's box
#define LOADNAV_BOX_W        7.0f  // an arrow's box, virtual px - the same 1:2 as the 32x64 art
#define LOADNAV_BOX_H        14.0f

static qboolean s_loadNavHeld[2]; // [0] LEFT, [1] RIGHT: a press the hint strip owns, key-down to key-up

static int UI_LoadHints_Secs(void)
{
    int secs = ui_loadHintSecs ? ui_loadHintSecs->integer : 7;

    if (secs < 3) {
        secs = 3;
    } else if (secs > 60) {
        secs = 60;
    }
    return secs;
}

static void UI_LoadHints_NavStop(void)
{
    s_loadHints.nav  = qfalse;
    s_loadNavHeld[0] = qfalse;
    s_loadNavHeld[1] = qfalse;
    Cvar_Set("ui_loadHintNavOn", "0");
}

static void UI_LoadHints_Nav(int steps)
{
    if (!s_loadHints.active || !s_loadHints.nav || s_loadHints.orderCount < 2 || !steps) {
        return;
    }

    steps %= s_loadHints.orderCount;
    s_loadHints.pos    = (s_loadHints.pos + steps + s_loadHints.orderCount) % s_loadHints.orderCount;
    s_loadHints.nextMs = Sys_Milliseconds() + UI_LoadHints_Secs() * 1000;

    if (s_loadProbe.active) {
        Com_Printf(
            "^~^~^ LOADHINTNAV map=%s steps=%d at=%d\n",
            s_loadProbe.map,
            steps,
            Sys_Milliseconds() - s_loadProbe.startMs
        );
    }
    UI_LoadHints_Show();
}

/*
UI_TestUpdateScreen, right after each message pump. It does not touch the renderer, so it is safe in the pump-only
ticks too: a page taken there shows on the next frame that draws.
*/
static void UI_LoadHints_PollNav(void)
{
    int left, right;

    if (!s_loadHints.active || !s_loadHints.nav || UI_ConsoleIsVisible()) {
        return;
    }

    IN_TakeLoadingNavKeys(&left, &right);
    if (left) {
        s_loadNavHeld[0] = qtrue;
    }
    if (right) {
        s_loadNavHeld[1] = qtrue;
    }
    UI_LoadHints_Nav(right - left);
}

/*
CL_KeyEvent, before anything else sees the key. qtrue = the hint strip took it.
*/
qboolean UI_LoadHints_KeyNav(int key, qboolean down)
{
    int i;

    if (key != K_LEFTARROW && key != K_RIGHTARROW) {
        return qfalse;
    }
    i = (key == K_RIGHTARROW) ? 1 : 0;

    if (!down) {
        if (s_loadNavHeld[i]) {
            s_loadNavHeld[i] = qfalse;
            return qtrue; // the key-up of a press we own
        }
        return qfalse;
    }
    if (s_loadNavHeld[i]) {
        return qtrue; // an auto-repeat of a press we own
    }
    if (!s_loadHints.active || !s_loadHints.nav || UI_ConsoleIsVisible()) {
        return qfalse;
    }

    s_loadNavHeld[i] = qtrue;
    UI_LoadHints_Nav(i ? 1 : -1);
    return qtrue;
}

/*
Every drawn loading frame (UI_LoadScreenFramePreDraw): put the two arrow widgets LOADNAV_GAP virtual px either side
of the CURRENT hint's measured text, at the text's own scale. So they sit beside the words on every aspect ratio and
for every hint length, and they are never stretched. The maths is the label's own draw: UIFont::PrintJustified
centres the text in the label's frame, at UI_UniformTextScale (uifont.cpp). With ui_textUniform 1 that is the
VERTICAL virtual scale on both axes.
*/
static void UI_LoadHints_PlaceNav(void)
{
    UIWidget   *label, *prev, *next;
    UIFont     *font;
    const char *uni;
    float       sx, sy, tw, cx, cy, w, h;
    UIRect2D    frame, r;

    if (!s_loadHints.active || !s_loadHints.nav || !ui_pLoadingMenu) {
        return;
    }

    label = ui_pLoadingMenu->GetNamedWidget("hzm_loadhint");
    prev  = ui_pLoadingMenu->GetNamedWidget("hzm_loadhint_prev");
    next  = ui_pLoadingMenu->GetNamedWidget("hzm_loadhint_next");
    if (!label || !prev || !next) {
        return; // an older or third-party loadingbar.txt
    }
    font = label->getFont();
    if (!font) {
        return;
    }

    {
        const vec2_t& vs = label->getVirtualScale();
        sx               = vs[0];
        sy               = vs[1];
    }
    uni = Cvar_VariableString("ui_textUniform");
    if (sx != sy && (!uni[0] || atoi(uni))) {
        sx = sy;
    }

    tw    = font->getWidth(CL_ExpandKeyTokens(Cvar_VariableString("ui_loadhint")), -1) * sx;
    frame = label->getFrame();
    cx    = frame.pos.x + frame.size.width * 0.5f;
    cy    = frame.pos.y + frame.size.height * 0.5f;
    w     = LOADNAV_BOX_W * sy;
    h     = LOADNAV_BOX_H * sy;

    r = UIRect2D(cx - tw * 0.5f - LOADNAV_GAP * sy - w, cy - h * 0.5f, w, h);
    frame = prev->getFrame();
    if (r.pos != frame.pos || r.size != frame.size) {
        prev->setFrame(r);
    }
    r = UIRect2D(cx + tw * 0.5f + LOADNAV_GAP * sy, cy - h * 0.5f, w, h);
    frame = next->getFrame();
    if (r.pos != frame.pos || r.size != frame.size) {
        next->setFrame(r);
    }
}

static void UI_LoadHints_Begin(const char *mapname)
{
    int      i, j, t;
    qboolean on, mp;

    s_loadHints.active = qfalse;
    UI_LoadHints_NavStop();
    if (!ui_loadHints) {
        return; // the UI is not initialised yet
    }

    if (ui_loadHints->integer < 0) {
        on = HZM_LOADHINTS_AUTO ? qtrue : qfalse;
    } else {
        on = ui_loadHints->integer ? qtrue : qfalse;
    }
    Cvar_Set("ui_loadHintsOn", on ? "1" : "0");
    if (!on) {
        return;
    }

    UI_LoadHints_Read();
    if (!s_loadHints.count) {
        return; // no hint file on this install: the seeded ui_loadhint stays, exactly as on an old exe
    }

    mp                     = UI_LoadHints_IsMpLoad(mapname);
    s_loadHints.orderCount = 0;
    for (i = 0; i < s_loadHints.count; i++) {
        t = s_loadHints.tag[i];
        if (t == 'G' || (t == 'M' && mp) || (t == 'C' && !mp)) {
            s_loadHints.order[s_loadHints.orderCount++] = i;
        }
    }
    if (!s_loadHints.orderCount) {
        return;
    }

    // Fisher-Yates on a private LCG: a fresh order every load, and the game's rand() stream is left alone
    s_loadHints.rng ^= (unsigned int)Sys_Milliseconds() * 2654435761u;
    for (i = s_loadHints.orderCount - 1; i > 0; i--) {
        s_loadHints.rng        = s_loadHints.rng * 1664525u + 1013904223u;
        j                      = (int)((s_loadHints.rng >> 8) % (unsigned int)(i + 1));
        t                      = s_loadHints.order[i];
        s_loadHints.order[i]   = s_loadHints.order[j];
        s_loadHints.order[j]   = t;
    }
    if (s_loadHints.orderCount > 1 && s_loadHints.order[0] + 1 == s_loadHints.lastShownPlus1) {
        t                    = s_loadHints.order[0];
        s_loadHints.order[0] = s_loadHints.order[1];
        s_loadHints.order[1] = t;
    }

    s_loadHints.pos    = 0;
    s_loadHints.nextMs = 0;
    s_loadHints.active = qtrue;
    // LEFT/RIGHT paging (UI_LoadHints_Nav) needs at least two hints to page through
    if (s_loadHints.orderCount > 1 && ui_loadHintNav
        && (ui_loadHintNav->integer < 0 ? HZM_LOADHINTNAV_AUTO : ui_loadHintNav->integer)) {
        s_loadHints.nav = qtrue;
        Cvar_Set("ui_loadHintNavOn", "1");
    }
    UI_LoadHints_Show();
}

static void UI_LoadHints_Tick(void)
{
    int now, secs;

    if (!s_loadHints.active) {
        return;
    }

    now  = Sys_Milliseconds();
    secs = UI_LoadHints_Secs();

    if (!s_loadHints.nextMs) {
        // the first drawn frame of this load: the hint published at UI_BeginLoad is only now on screen
        s_loadHints.nextMs = now + secs * 1000;
        return;
    }
    if (now < s_loadHints.nextMs) {
        return;
    }
    if (s_loadHints.orderCount > 1) {
        s_loadHints.pos = (s_loadHints.pos + 1) % s_loadHints.orderCount;
        UI_LoadHints_Show();
    }
    s_loadHints.nextMs = now + secs * 1000;
}

/*
====================
UI_LoadScreenFrameBegin / UI_LoadScreenFramePreDraw / UI_LoadScreenFrameEnd

Called by SCR_UpdateScreen (cl_scrn.cpp) around CL_StartHunkUsers and the draw, AFTER its recursion guard,
so they see exactly the frames that draw. Outside a load they return at the first compare.
====================
*/
/*
====================
UI_LoadScreenPrimeMaterials

HZM bug-3015 (P5b): CL_StartHunkUsers calls this right before CL_InitCGame. UI materials register LAZILY on first
draw (UIReggedMaterial::GetMaterial), and after a gl2 re-init CleanupShadersFromList has marked every one stale - so
the first loading frame would re-register the whole loading menu. If that frame is drawn from a resource tick fired
inside a shader parse (gl2 R_FindImageFile ticks), the nested registration clobbers the parse in progress:
tr_shader.c parses into file-static shader/stages and is not re-entrant. So register them HERE, where nothing is
mid-registration, with every tick inside pumping only. It must NOT draw: a draw at CA_LOADING before CL_InitCGame
reaches CL_CGameRendering with no cgame (bug-3035, the crash of the first attempt).
====================
*/
void UI_LoadScreenPrimeMaterials(void)
{
    qboolean wasNoLoadDraw;
    int      i;

    if (!ui_pLoadingMenu || !cls.rendererReady || (cls.loading != SS_LOADING && cls.loading != SS_LOADING2)) {
        return;
    }

    wasNoLoadDraw  = s_uiNoLoadDraw;
    s_uiNoLoadDraw = qtrue;
    for (i = 1; i <= ui_pLoadingMenu->m_itemlist.NumObjects(); i++) {
        ui_pLoadingMenu->m_itemlist.ObjectAt(i)->PrimeMaterials();
    }
    s_uiNoLoadDraw = wasNoLoadDraw;
}

void UI_LoadScreenFrameBegin(void)
{
    if (!s_loadProbe.active) {
        return;
    }
    s_loadProbe.hunkStart = Sys_Milliseconds();
}

void UI_LoadScreenFramePreDraw(void)
{
    UI_LoadHints_Tick(); // HZM loading-screen hints: a new hint lands on the frame about to draw
    UI_LoadHints_PlaceNav(); // HZM hint arrows: beside the text of the hint about to draw

    if (!s_loadProbe.active) {
        return;
    }
    s_loadProbe.drawStart = Sys_Milliseconds();
    s_loadProbe.hunkMs += s_loadProbe.drawStart - s_loadProbe.hunkStart;
}

void UI_LoadScreenFrameEnd(void)
{
    int now, drawMs;

    if (!s_loadProbe.active) {
        return;
    }

    now    = Sys_Milliseconds();
    drawMs = now - s_loadProbe.drawStart;

    UI_LoadProbe_Gap(s_loadProbe.drawStart - s_loadProbe.lastDrawEnd, s_loadProbe.lastDrawEnd - s_loadProbe.startMs);

    s_loadProbe.draws++;
    if (s_loadProbe.tickDepth > 0) {
        s_loadProbe.tickDraws++;
    }
    s_loadProbe.drawMsTotal += drawMs;
    if (drawMs > s_loadProbe.drawMsMax) {
        s_loadProbe.drawMsMax = drawMs;
    }
    if (s_loadProbe.firstFrameMs < 0) {
        s_loadProbe.firstFrameMs = now - s_loadProbe.startMs;
    }
    s_loadProbe.lastDrawEnd = now;
    Q_strncpyz(s_loadProbe.resAtLastDraw, s_loadProbe.lastRes, sizeof(s_loadProbe.resAtLastDraw));
}

/*
====================
UI_TestUpdateScreen
====================
*/
void UI_TestUpdateScreen(unsigned int timeout)
{
    unsigned int newTime = Sys_Milliseconds();
    unsigned int startRenderTime, endRenderTime;
    int          probeDraws;

    CL_LoadMusic_Tick(); // HZM coop: keep the loading music stream fed (no-op unless it plays)

    if (timeout > 0 && (newTime - lastTime) < (timeout + updateTime)) {
        return;
    }

    // HZM coop [2026-09-27] bug-3015 (P4): never draw from INSIDE a renderer (re)registration, or while the renderer
    // is down. gl2's R_Init ends with a "*124" UI_LoadResource; drawing from there re-entered CL_StartHunkUsers, which
    // then ran the WHOLE cgame init inside SCR_UpdateScreen's recursion guard, so every tick of it was swallowed: a
    // client whose server changed map sat on the previous frame for ~16 s (measured: hunk=16200 supp=200). Pump only -
    // Windows keeps the window alive - and the OUTER CL_StartHunkUsers runs cgame init after R_Init returns, where its
    // ticks redraw normally. cls.rendererReady alone is not enough: it stays TRUE across a map change (it is cleared
    // only when the renderer shuts down), and that is exactly the path that froze.
    if (!cls.rendererReady || s_uiNoLoadDraw) {
        Sys_PumpMessageLoop();
        UI_LoadHints_PollNav(); // HZM hint arrows: LEFT/RIGHT out of the queue the pump just filled
        if (s_loadProbe.active) {
            s_loadProbe.pumpOnly++;
        }
        return;
    }

    startRenderTime = Sys_Milliseconds();
    Sys_PumpMessageLoop();
    UI_LoadHints_PollNav(); // HZM hint arrows: LEFT/RIGHT out of the queue the pump just filled
    // HZM loading-screen probe: mark this frame as a resource tick, and count a tick that the
    // SCR_UpdateScreen recursion guard swallows (it fired inside R_Init or a nested cgame init)
    probeDraws = s_loadProbe.draws;
    CL_LoadCine_PreDraw(); // HZM coop: swap interval 0 while a loading clip plays (no-op otherwise)
    s_loadProbe.tickDepth++;
    SCR_UpdateScreen();
    s_loadProbe.tickDepth--;
    {   // HZM coop test aid: ui_loadShotSeq <prefix> takes a screenshot of the loading screen every ui_loadShotMs (default 1000) ms
        // while a map loads (prefix_NNN.jpg) and logs ^~^~^ LOADSHOT with the clip state, so a load can be inspected end to end.
        static int  seqN, seqLast;
        static char seqPre[64];
        const char *pre = Cvar_VariableString("ui_loadShotSeq");

        if (Q_stricmp(pre, seqPre)) {
            Q_strncpyz(seqPre, pre, sizeof(seqPre));
            seqN = 0; // a new prefix starts a new series; the same prefix keeps counting across loads
        }
        if (pre[0] && cls.loading != SS_DEAD) {
            int every = Cvar_VariableIntegerValue("ui_loadShotMs"), now = Sys_Milliseconds();

            if (every < 100) {
                every = 1000;
            }
            if (!seqLast || now - seqLast >= every) {
                seqLast = now;
                Com_Printf("^~^~^ LOADSHOT %s_%03d cine=%d el=%d\n", pre, seqN, CL_LoadCine_Active() ? 1 : 0, CL_LoadCine_ElapsedMs());
                Cbuf_ExecuteText(EXEC_NOW, va("screenshotJPEG %s_%03d\n", pre, seqN++));
                SCR_UpdateScreen();
            }
        } else {
            seqLast = 0;
        }
    }
    {   // [gamepad-next] test aid: ui_loadShot <name> takes ONE screenshot a few frames into a real map load
        static int shotTicks;
        const char *nm = Cvar_VariableString("ui_loadShot");

        if (nm[0]) {
            if (++shotTicks == 12) {
                Cbuf_ExecuteText(EXEC_NOW, va("screenshotJPEG %s\n", nm));
                Cvar_Set("ui_loadShot", "");
                shotTicks = 0;
                SCR_UpdateScreen();
            }
        } else {
            shotTicks = 0;
        }
    }
    if (s_loadProbe.active && s_loadProbe.draws == probeDraws) {
        s_loadProbe.suppressed++;
    }
    endRenderTime = Sys_Milliseconds();

    updateTime = Q_min(endRenderTime - startRenderTime, 1000);
    lastTime   = endRenderTime;
}

/*
====================
UI_ClearResource
====================
*/
void UI_ClearResource(void)
{
    if (cls.loading == SS_DEAD || cls.loading != SS_GAME) {
        return;
    }

    UI_BeginLoadResource();
    UI_TestUpdateScreen(0);
}

/*
====================
UI_LoadResource
====================
*/
void UI_LoadResource(const char *name)
{
    if (cls.loading == SS_DEAD) {
        return;
    }

    UI_LoadProbe_Resource(name); // HZM loading-screen probe
    CL_LoadMusic_Tick();         // HZM coop: loading music

    if (cls.loading == SS_GAME) {
        UI_EndLoadResource();
        UI_EndLoadResource(name);
        UI_BeginLoadResource();
    } else if (cls.loading == SS_LOADING2) {
        UI_RegisterLoadResource(name);
        Cvar_SetValue("loadingbar", (float)currentLoadTime / (float)totalLoadTime);
    }

    if (CL_LoadCine_Active()) {
        // HZM coop [user 2026-10-18]: a clip plays - keep START-to-START draws at 1000/cl_loadCineFps ms. The gate in
        // UI_TestUpdateScreen measures from the END of the last draw and adds its duration, so subtract it twice.
        int to = CL_LoadCine_TickMs() - 2 * (int)updateTime;

        UI_TestUpdateScreen((unsigned int)Q_max(to, 1));
        return;
    }

    // HZM [2026-09-27] was a hard-coded 33 ms; ui_loadRedrawMs (default 100) - see CL_InitializeUI
    UI_TestUpdateScreen(ui_loadRedrawMs ? (unsigned int)Q_min(Q_max(ui_loadRedrawMs->integer, 16), 1000) : 100);
}

/*
====================
UI_FreeLoadStrings
====================
*/
void UI_FreeLoadStrings()
{
    if (loadStrings) {
        Z_Free(loadStrings);
        loadStrings = NULL;
    }
}

/*
====================
UI_DeleteLoadInfo
====================
*/
void UI_DeleteLoadInfo()
{
    LoadResourceInfo *ptr;
    LoadResourceInfo *nextPtr;

    for (ptr = loadHead; ptr != NULL; ptr = nextPtr) {
        nextPtr = ptr->next;
        Z_Free(ptr);
    }
}

/*
====================
UI_ParseLoadMapinfo
====================
*/
bool UI_ParseLoadMapinfo(Script *scr)
{
    int         size, index;
    int         allocLen;
    char       *pos;
    const char *token;
    char       *newPos;
    int         time;

    loadNumber = scr->GetInteger(false);
    size       = scr->GetInteger(false);
    scr->SkipWhiteSpace(true);

    allocLen          = size + sizeof(loadStrings[0]) * loadNumber + sizeof(loadTimes[0]) * loadNumber;
    loadStrings       = (char **)Z_Malloc(allocLen);
    loadTimes         = (unsigned int *)(loadStrings + loadNumber);
    loadStringsBuffer = (char *)(loadTimes + loadNumber);
    pos               = loadStringsBuffer;

    totalLoadTime = 0;
    index         = 0;

    do {
        token  = scr->GetToken(true);
        newPos = &pos[strlen(token) + 1];
        strcpy(pos, token);
        loadStrings[index] = pos;

        time = scr->GetInteger(true);

        if (UI_IsResourceLoaded(pos)) {
            loadTimes[index] = 0;
        } else {
            loadTimes[index] = time;
            totalLoadTime += time;
        }

        pos = newPos;
        index++;
    } while (index != loadNumber);

    assert(pos <= (char *)loadStrings + allocLen);

    if (newPos != loadStringsBuffer + size) {
        UI_FreeLoadStrings();
        return false;
    }

    return true;
}

/*
====================
UI_ArchiveLoadMapinfo
====================
*/
bool UI_ArchiveLoadMapinfo(const char *mapname)
{
    Script scr;
    int    version;
    byte  *tempbuf;
    int    length;
    bool   success;

    length = FS_ReadFile(loadName, (void **)&tempbuf);

    if (length <= 0) {
        return false;
    }

    scr.LoadFile(loadName, length, (const char *)tempbuf);
    FS_FreeFile(tempbuf);

    version = scr.GetInteger(false);
    scr.SkipWhiteSpace(true);

    if (version == 3) {
        success = UI_ParseLoadMapinfo(&scr);
    } else {
        Com_Printf("Expecting version %d map info file.  Map info is version %d.\n", 3, version);
        success = false;
    }

    scr.Close();
    return success;
}

/*
====================
UI_LoadArt_Begin

HZM coop [user 2026-09-28] LOADING-SCREEN ART POOL (docs/proposals/bt_loadscreens_2026-09-28).
ui/loadart.txt, one entry per line ('//' and '#' comment lines, blank lines ignored):
    art <shader> <tag> [tag ...]          an image (a scripts/*.shader name) and the tags it carries
    map <mapname>[*] <token> [token ...]  a rule; the FIRST rule whose name matches wins (case-insensitive;
                                          a trailing '*' matches any map starting with the text before it)
        token  tag    the image qualifies if it carries ANY of the rule's plain tags (no plain tag = every image)
               !tag   ...and carries NONE of the rule's '!' tags
               -      no art for this map: its own loading screen shows, exactly as on an old exe
A map with no matching rule, an empty pool, ui_loadArt 0 or a missing file all publish ui_loadArtOn 0.
====================
*/
#define LOADART_MAX      64
#define LOADART_TAGS     8
#define LOADART_TOKLEN   64
#define LOADART_TOKS     16

static struct {
    unsigned int rng;
    char         last[LOADART_TOKLEN]; // the previous pick: never shown twice in a row when the pool allows
} s_loadArt;

// splits one line into whitespace-separated tokens (truncated to LOADART_TOKLEN-1); returns the count
static int UI_LoadArt_Tokens(const char *ls, const char *le, char tok[][LOADART_TOKLEN], int max)
{
    int n = 0;

    while (ls < le && n < max) {
        int k = 0;
        while (ls < le && (*ls == ' ' || *ls == '\t')) {
            ls++;
        }
        if (ls >= le || (le - ls >= 2 && ls[0] == '/' && ls[1] == '/')) {
            break; // end of line, or a trailing // comment
        }
        while (ls < le && *ls != ' ' && *ls != '\t') {
            if (k < LOADART_TOKLEN - 1) {
                tok[n][k++] = *ls;
            }
            ls++;
        }
        tok[n][k] = 0;
        n++;
    }
    return n;
}

static qboolean UI_LoadArt_MapMatches(const char *pattern, const char *mapname)
{
    size_t len = strlen(pattern);

    if (len && pattern[len - 1] == '*') {
        return !Q_stricmpn(pattern, mapname, (int)(len - 1)) ? qtrue : qfalse;
    }
    return !Q_stricmp(pattern, mapname) ? qtrue : qfalse;
}

static void UI_LoadArt_Begin(const char *mapname)
{
    static char art[LOADART_MAX][LOADART_TAGS + 1][LOADART_TOKLEN]; // [i][0] = shader, [i][1..] = tags
    static int  artTags[LOADART_MAX];
    char        tok[LOADART_TOKS][LOADART_TOKLEN];
    char        rule[LOADART_TOKS][LOADART_TOKLEN];
    int         pool[LOADART_MAX];
    char       *buf = NULL;
    const char *p, *end;
    long        len;
    int         nArt = 0, nRule = -1, nPool = 0, i, j, k, n, pick;
    qboolean    on;

    Cvar_Set("ui_loadArtOn", "0");
    if (!ui_loadArt) {
        return; // the UI is not initialised yet
    }
    on = ui_loadArt->integer < 0 ? qtrue : (ui_loadArt->integer ? qtrue : qfalse);
    if (!on || !mapname || !*mapname) {
        return;
    }

    len = FS_ReadFile("ui/loadart.txt", (void **)&buf);
    if (len <= 0 || !buf) {
        return; // no pool on this install: the map's own screen
    }

    p   = buf;
    end = buf + len;
    while (p < end) {
        const char *ls = p;
        const char *le;

        while (p < end && *p != '\n') {
            p++;
        }
        le = p;
        if (p < end) {
            p++;
        }
        while (ls < le && (*ls == ' ' || *ls == '\t')) {
            ls++;
        }
        while (le > ls && (le[-1] == '\r' || le[-1] == ' ' || le[-1] == '\t')) {
            le--;
        }
        if (le <= ls || *ls == '#' || (le - ls >= 2 && ls[0] == '/' && ls[1] == '/')) {
            continue;
        }

        n = UI_LoadArt_Tokens(ls, le, tok, LOADART_TOKS);
        if (n >= 2 && !Q_stricmp(tok[0], "art") && nArt < LOADART_MAX) {
            Q_strncpyz(art[nArt][0], tok[1], LOADART_TOKLEN);
            artTags[nArt] = 0;
            for (k = 2; k < n && artTags[nArt] < LOADART_TAGS; k++) {
                Q_strncpyz(art[nArt][1 + artTags[nArt]], tok[k], LOADART_TOKLEN);
                artTags[nArt]++;
            }
            nArt++;
        } else if (n >= 2 && !Q_stricmp(tok[0], "map") && nRule < 0 && UI_LoadArt_MapMatches(tok[1], mapname)) {
            nRule = n - 2; // the first matching rule wins; later ones are ignored
            for (k = 0; k < nRule; k++) {
                Q_strncpyz(rule[k], tok[2 + k], LOADART_TOKLEN);
            }
        }
    }
    FS_FreeFile(buf);

    if (nRule < 0) {
        Com_DPrintf("^~^~^ LOADART map=%s rule=none\n", mapname);
        return;
    }

    for (i = 0; i < nArt; i++) {
        qboolean anyInclude = qfalse, included = qfalse, excluded = qfalse;

        for (k = 0; k < nRule; k++) {
            if (!strcmp(rule[k], "-")) {
                excluded = qtrue; // "-": this map keeps its own screen
                break;
            }
            if (rule[k][0] == '!') {
                for (j = 0; j < artTags[i]; j++) {
                    if (!Q_stricmp(rule[k] + 1, art[i][1 + j])) {
                        excluded = qtrue;
                    }
                }
            } else {
                anyInclude = qtrue;
                for (j = 0; j < artTags[i]; j++) {
                    if (!Q_stricmp(rule[k], art[i][1 + j])) {
                        included = qtrue;
                    }
                }
            }
        }
        if (!excluded && (included || !anyInclude)) {
            pool[nPool++] = i;
        }
    }
    if (!nPool) {
        Com_DPrintf("^~^~^ LOADART map=%s pool=0\n", mapname);
        return;
    }

    // a private LCG (the hints' recipe): the game's rand() stream is left alone
    s_loadArt.rng ^= (unsigned int)Sys_Milliseconds() * 2654435761u;
    s_loadArt.rng = s_loadArt.rng * 1664525u + 1013904223u;
    pick          = pool[(s_loadArt.rng >> 8) % (unsigned int)nPool];
    if (nPool > 1 && !Q_stricmp(art[pick][0], s_loadArt.last)) {
        s_loadArt.rng = s_loadArt.rng * 1664525u + 1013904223u;
        k             = (int)((s_loadArt.rng >> 8) % (unsigned int)(nPool - 1));
        for (i = 0; i < nPool; i++) {
            if (Q_stricmp(art[pool[i]][0], s_loadArt.last) && k-- == 0) {
                pick = pool[i];
                break;
            }
        }
    }

    Q_strncpyz(s_loadArt.last, art[pick][0], sizeof(s_loadArt.last));
    Cvar_Set("ui_loadArtShader", art[pick][0]);
    Cvar_Set("ui_loadArtOn", "1");
    Com_DPrintf("^~^~^ LOADART map=%s pool=%d pick=%s\n", mapname, nPool, art[pick][0]);
}

/*
====================
UI_LoadCine_DrawWidget

The loading menu's hzm_loadcine Label (ui/loadingbar.txt) draws the clip through UILabel::Draw.
====================
*/
void UI_LoadCine_DrawWidget(void)
{
    if (CL_LoadCine_Active()) {
        CL_LoadCine_Draw((float)uid.vidWidth, (float)uid.vidHeight);
    }
}

// HZM coop [lobbyload]: a lobby / briefing load takes the art rule of the mission it leads to, and every load of one mission start
// (mission, lobby, briefing, mission) keeps the SAME picture. A mission without pool art leaves the lobby its own rule.
static void UI_LoadArt_BeginFor(const char *mapname, const char *upcoming)
{
    static char     lastKey[MAX_QPATH];
    static qboolean lastTransit;
    const qboolean  transit = upcoming[0] ? qtrue : qfalse;
    const char     *key     = transit ? upcoming : mapname;

    if ((transit || lastTransit) && ui_loadArt && ui_loadArt->integer && s_loadArt.last[0] && !Q_stricmp(key, lastKey)) {
        Cvar_Set("ui_loadArtShader", s_loadArt.last);
        Cvar_Set("ui_loadArtOn", "1");
        Com_DPrintf("^~^~^ LOADART map=%s keep=%s for=%s\n", mapname, s_loadArt.last, key);
    } else {
        UI_LoadArt_Begin(key);
        if (transit && !Cvar_VariableIntegerValue("ui_loadArtOn")) {
            UI_LoadArt_Begin(mapname);
            key = mapname;
        }
        Q_strncpyz(lastKey, Cvar_VariableIntegerValue("ui_loadArtOn") ? key : "", sizeof(lastKey));
    }
    lastTransit = transit;
}

/*
====================
UI_BeginLoad
====================
*/
void UI_BeginLoad(const char *pszMapName)
{
    str         mapfile;
    const char *upcoming = CL_LoadCine_UpcomingMap(pszMapName); // HZM coop [lobbyload]: "" unless this is a lobby / briefing load

    if (cls.loading) {
        if (cls.loading == SS_GAME) {
            UI_DeleteLoadInfo();
        }

        UI_FreeLoadStrings();
        cls.loading = SS_DEAD;
    }

    server_loading         = qtrue;
    server_loading_waiting = qfalse;
    strcpy(server_mapname, pszMapName);

    UI_LoadProbe_Begin(pszMapName); // HZM loading-screen probe
    UI_LoadHints_Begin(pszMapName); // HZM loading-screen hints (before the first frame below)
    UI_LoadArt_BeginFor(pszMapName, upcoming); // HZM loading-screen art pool (ui/loadart.txt), also before the first frame

    // HZM coop [lobbyload]: the lobby / briefing load uses the upcoming mission's own loading menu
    const char *loadingMenu = upcoming[0] ? upcoming : server_mapname;
    if (str::icmp(ui_sCurrentLoadingMenu, loadingMenu)) {
        ui_sCurrentLoadingMenu = loadingMenu;
        ui_pLoadingMenu        = menuManager.FindMenu(ui_sCurrentLoadingMenu);
    }

    if (!ui_pLoadingMenu) {
        ui_sCurrentLoadingMenu = "loading_default";
        ui_pLoadingMenu        = menuManager.FindMenu(ui_sCurrentLoadingMenu);
    }

    // HZM coop [user 2026-10-18] LOADING CINEMATIC: only when the loading menu carries the hzm_loadcine widget
    // (ui/loadingbar.txt of a pak that ships clips); otherwise nothing changes and the art pool above stands.
    CL_LoadCine_End("begin");
    CL_LoadMusic_End(qtrue);
    CL_LoadMusic_Begin(pszMapName); // HZM coop: Frontline music for the load (cl_loadMusic)
    if (ui_pLoadingMenu && ui_pLoadingMenu->GetNamedWidget("hzm_loadcine") && CL_LoadCine_Begin(pszMapName, upcoming)) {
        Cvar_Set("ui_loadArtOn", "0"); // the clip replaces the pool art
    }

    UI_ForceMenuOff(true);
    UI_DeactiveFloatingWindows();

    if (ui_pLoadingMenu) {
        if (!developer->integer && UI_ConsoleIsVisible()) {
            UI_CloseConsole();
        }

        ui_pLoadingMenu->PassEventToWidget("continuebutton", new Event(EV_Widget_Disable));
        UI_LoadHints_SetWidgets(qtrue); // HZM: undo a previous single-player Continue screen's hide

        loadName = "maps/";
        loadName += pszMapName;
        mapfile = loadName;
        loadName += ".min";

        if (CL_UseLargeLightmap(pszMapName)) {
            mapfile += ".bsp";
        } else {
            // Added in 2.0
            mapfile += "_sml.bsp";
        }

        if (UI_ArchiveLoadMapinfo(mapfile)) {
            cls.loading = SS_LOADING2;
        } else {
            cls.loading = SS_GAME;
        }

        if (cls.loading == SS_LOADING2) {
            ui_pLoadingMenu->PassEventToWidget("loadingflasher", new Event(EV_Widget_Disable));
            ui_pLoadingMenu->PassEventToWidget("loadingbar", new Event(EV_Widget_Enable));
            ui_pLoadingMenu->PassEventToWidget("loadingbar_border", new Event(EV_Widget_Enable));

            currentLoadTime = 0;
            Cvar_SetValue("loadingbar", 0);

            L_ProcessPendingEvents();

            lastTime = Sys_Milliseconds();
            if (com_sv_running->integer) {
                SCR_UpdateScreen();
            }
        } else {
            ui_pLoadingMenu->PassEventToWidget("loadingflasher", new Event(EV_Widget_Enable));
            ui_pLoadingMenu->PassEventToWidget("loadingbar", new Event(EV_Widget_Disable));
            ui_pLoadingMenu->PassEventToWidget("loadingbar_border", new Event(EV_Widget_Disable));

            UI_BeginLoadResource();
            loadCountLow  = 0;
            loadCountHigh = 0;
            loadHead      = NULL;
            loadNumber    = 0;

            cls.loading = SS_LOADING;

            L_ProcessPendingEvents();
            lastTime = Sys_Milliseconds();

            if (com_sv_running->integer) {
                SCR_UpdateScreen();
            }
        }
    } else {
        cls.loading = SS_LOADING;

        // process all events
        L_ProcessPendingEvents();

        lastTime = Sys_Milliseconds();

        if (com_sv_running->integer) {
            SCR_UpdateScreen();
        }
    }
}

/*
====================
UI_CompareLoadResources
====================
*/
int UI_CompareLoadResources(const void *elem1, const void *elem2)
{
    LoadResourceInfo *e1 = *(LoadResourceInfo **)elem1;
    LoadResourceInfo *e2 = *(LoadResourceInfo **)elem2;

    return strcmp(e1->name, e2->name);
}

/*
====================
UI_EndLoad
====================
*/
void UI_EndLoad(void)
{
    LoadResourceInfo  *ptr;
    LoadResourceInfo **base;
    int                i;
    fileHandle_t       file;
    int                size;
    char               buf[1024];

    if (!cls.loading) {
        return;
    }

    UI_LoadResource("*end");

    if (CL_LoadCine_Active()) {
        // HZM coop [user 2026-10-18]: fade the clip to black at the very end of the load (the loading screen is still
        // the one up, so these are ordinary draws), then drop it; the game's first frame follows. The fade is 2% of the
        // load, at most 250 ms and none under 30 ms, so it can never be a visible share of the load time (budget 5%).
        int fadeMs = Q_min(CL_LoadCine_ElapsedMs() / 50, Q_min(CL_LoadCine_FadeMs() / 2, 250)), t0 = Sys_Milliseconds(), el;

        if (cls.rendererReady && fadeMs >= 30) {
            while ((el = Sys_Milliseconds() - t0) < fadeMs) {
                CL_LoadCine_SetFadeOut((float)el / (float)fadeMs);
                CL_LoadCine_PreDraw();
                Sys_PumpMessageLoop();
                SCR_UpdateScreen();
            }
        }
        CL_LoadCine_End("end");
    }
    CL_LoadMusic_End(qfalse); // HZM coop: fade the loading music out as the map's own score starts

    if (cls.loading == SS_GAME) {
        base = (LoadResourceInfo **)Z_Malloc(loadNumber * sizeof(LoadResourceInfo *));

        i = 0;
        for (ptr = loadHead; ptr != NULL; ptr = ptr->next) {
            base[i] = ptr;
            i++;
        }

        qsort(base, loadNumber, sizeof(LoadResourceInfo *), UI_CompareLoadResources);

        size = 0;
        for (i = 0; i < loadNumber; i++) {
            ptr = base[i];
            size += strlen(ptr->name) + 1;
        }

        file = FS_FOpenFileWrite(loadName);
        Com_sprintf(buf, sizeof(buf), "%d\n%d %d\n", 3, loadNumber, size);

        FS_Write(buf, strlen(buf), file);

        for (i = 0; i < loadNumber; i++) {
            Com_sprintf(buf, sizeof(buf), "%s\n%d\n", base[i]->name, base[i]->loadCount);
            FS_Write(buf, strlen(buf), file);
        }

        FS_FCloseFile(file);
        Z_Free(base);
        UI_DeleteLoadInfo();
    } else if (cls.loading == SS_LOADING2) {
        if (ui_debugload->integer) {
            Com_Printf("Following resources not accounted for on load:\n");
        }

        for (i = 0; i < loadNumber; i++) {
            if (loadTimes[i]) {
                if (ui_debugload->integer) {
                    Com_Printf("%s\n", loadStrings[i]);
                }

                loadTimes[i] = 0;
            }
        }

        currentLoadTime = totalLoadTime;
    }

    s_loadHints.active = qfalse; // HZM loading-screen hints stop with the load
    UI_LoadHints_NavStop();      // and the arrows: a key still held now releases into the game as a no-op
    UI_LoadProbe_Report("end"); // HZM loading-screen probe (before SS_DEAD, so 'mode' still reads the load)

    UI_FreeLoadStrings();

    cls.loading = SS_DEAD;
}

/*
====================
UI_AbortLoad
====================
*/
void UI_AbortLoad(void)
{
    CL_LoadCine_End("abort"); // HZM coop [user 2026-10-18]
    CL_LoadMusic_End(qtrue);
    s_loadHints.active = qfalse; // HZM loading-screen hints
    UI_LoadHints_NavStop();
    UI_LoadProbe_Report("abort"); // HZM loading-screen probe

    if (cls.loading) {
        if (cls.loading == SS_GAME) {
            UI_DeleteLoadInfo();
        }
        cls.loading = SS_DEAD;
    }
}

/*
====================
CL_FontStringWidth
====================
*/
int CL_FontStringWidth(fontheader_t *pFont, const char *pszString, int iMaxLen)
{
    return uie.FontStringWidth(pFont, pszString, iMaxLen);
}

griditemtype_t TestListItem::getListItemType(int which) const
{
    return TYPE_STRING;
}

str TestListItem::getListItemString(int i) const
{
    return strings[i];
}

int TestListItem::getListItemValue(int i) const
{
    return atoi(strings[i]);
}

void TestListItem::DrawListItem(int iColumn, const UIRect2D& drawRect, bool bSelected, UIFont *pFont) {}

qboolean TestListItem::IsHeaderEntry(void) const
{
    return qfalse;
}

void ScoreboardListItem::SetListItemStrings(
    const char *string1,
    const char *string2,
    const char *string3,
    const char *string4,
    const char *string5,
    const char *string6,
    const char *string7,
    const char *string8
)
{
    strings[0] = string1;
    strings[1] = string2;
    strings[2] = string3;
    strings[3] = string4;
    strings[4] = string5;
    strings[5] = string6;
    strings[6] = string7;
    strings[7] = string8;
}

griditemtype_t ScoreboardListItem::getListItemType(int i) const
{
    return bColorSet != 0 ? TYPE_OWNERDRAW : TYPE_STRING;
}

str ScoreboardListItem::getListItemString(int i) const
{
    return strings[i];
}

int ScoreboardListItem::getListItemValue(int i) const
{
    return atoi(strings[i]);
}

void ScoreboardListItem::SetTitleItem(qboolean bSet)
{
    bTitleItem = bSet;
}

qboolean ScoreboardListItem::IsHeaderEntry(void) const
{
    return bTitleItem;
}

// HZM coop [v1.10.57] demo overlay toggles: the kill feed / chat box empties when either is turned off
void UI_DemoEdClearDMBox(void)
{
    if (dmbox) {
        dmbox->Clear();
    }
}
