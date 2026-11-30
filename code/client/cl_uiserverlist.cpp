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

// cl_uiserverlist.cpp -- UI Server list
// Modifications that were made in OPM:
//  1) Move most global variables inside UIFAKKServerList
//  2) Made a global RefreshStatus() function so the status is consistent
//     when there are multiple server list instances

#include "cl_ui.h"
#include "../uilib/uitheme.h" // [HZM E2]
#include "../gamespy/goaceng.h"
#include "../gamespy/sv_gamespy.h"
#include "../gamespy/common/gsPlatformSocket.h"

Event EV_FAKKServerList_Connect("connect", EV_DEFAULT, NULL, NULL, "Connect to the specified server");

Event EV_FAKKServerList_RefreshServerList("refreshserverlist", EV_DEFAULT, NULL, NULL, "Refresh the serverlist");

Event EV_FAKKServerList_RefreshLANServerList(
    "refreshlanserverlist", EV_DEFAULT, NULL, NULL, "Refresh the LAN serverlist"
);

Event EV_FAKKServerList_CancelRefresh("cancelrefresh", EV_DEFAULT, NULL, NULL, "Cancel serverlist Refresh");

Event EV_FAKKServerList_LANListing(
    "lanlisting",
    EV_DEFAULT,
    NULL,
    NULL,
    "Makes this server list to LAN stuff when there's a choice between Internet & LAN servers"
);

Event EV_FAKKServerList_UpdateServer("updateserver", EV_DEFAULT, NULL, NULL, "Update the selected server");

// [HZM mpui] the field-office server browser
Event EV_FAKKServerList_HzmBrowser("hzmbrowser", EV_DEFAULT, NULL, NULL, "HZM: paper rows, display names, tabs, filters, favourites");
Event EV_FAKKServerList_HzmTab("hzmtab", EV_DEFAULT, "i", "tab", "HZM: 0 internet, 1 LAN, 2 favourites (clears and refreshes)");
Event EV_FAKKServerList_HzmRefresh("hzmrefresh", EV_DEFAULT, NULL, NULL, "HZM: refresh the current tab");
Event EV_FAKKServerList_HzmFav("hzmfav", EV_DEFAULT, NULL, NULL, "HZM: add / remove the selected server to the favourites (ui_sbFavs)");
Event EV_FAKKServerList_HzmSort("hzmsort", EV_DEFAULT, "iI", "column reverse", "HZM: sort by a column (0 name, 2 ping, 3 players, 4 mode, 5 map)");

str  HzmMapName(const str& raw);
str  HzmModeName(const char *gt);
str  HzmCleanName(const char *name);
bool HzmIsFav(const str& ip, int qport);

class FAKKServerListItem : public UIListCtrlItem
{
    UIFAKKServerList *m_parent; // Added in OPM
    str               m_strings[6];
    str               m_sVersion;
    bool              m_bDifferentVersion;
    bool              m_bFavorite;
    bool              m_bQueryDone;
    bool              m_bQueryFailed;
    int               m_iNumPlayers;

public:
    str          m_sIP;
    unsigned int m_uiRealIP;
    int          m_iPort;
    int          m_iGameSpyPort;

    // [HZM mpui] browser fields (m_strings keep the displayed text: 0 clean name, 4 mode, 5 map display name)
    str  m_hzmRawMap;
    str  m_hzmRawName;
    int  m_hzmMax;
    bool m_hzmCoop;
    bool m_hzmSH;       // answered on the Spearhead (mohta) list: favourites re-ask it there, not as a wrong-version TT server

public:
    FAKKServerListItem(
        UIFAKKServerList *parent, str string1, str string2, str string3, str string4, str string5, str string6, str ver
    );

    griditemtype_t getListItemType(int index) const override;
    int            getListItemValue(int i) const override;
    str            getListItemString(int i) const override;
    void           setListItemString(int i, str sNewString);
    void           DrawListItem(int iColumn, const UIRect2D& drawRect, bool bSelected, UIFont *pFont) override;
    qboolean       IsHeaderEntry() const override;
    bool           IsQueried() const;
    void           SetQueried(bool bIsQueried);
    bool           IfQueryFailed() const;
    void           SetQueryFailed(bool bFailed);
    void           SetNumPlayers(int iNum);
    bool           IsFavorite() const;
    void           SetFavorite(bool bIsFavorite);
    str            GetListItemVersion() const;
    void           SetListItemVersion(str sNewVer);
    void           SetDifferentVersion(bool bIsDifferentVersion);
    bool           IsDifferentVersion() const;
    int            GetNumPlayers() const;
};

// ---- [HZM mpui] browser helpers ---------------------------------------------------------------------------------------
// map file -> display name, from ui/hzm_mapnames.txt ("mapname|Display Name" per line; generated by the mod's make_mpui.py)
static Container<str> s_hzmMapKeys, s_hzmMapNames;
static bool           s_hzmMapsLoaded;

static void HzmLoadMapNames(void)
{
    char *buf = NULL;

    s_hzmMapsLoaded = true;
    if (FS_ReadFileEx("ui/hzm_mapnames.txt", (void **)&buf, qtrue) <= 0 || !buf) {
        return;
    }
    const char *p = buf;
    while (*p) {
        const char *e = p;
        while (*e && *e != '\n' && *e != '\r') {
            e++;
        }
        str  line(p, 0, (int)(e - p));
        const char *bar = strchr(line.c_str(), '|');
        if (bar && line[0] != '/' && line[0] != '#') {
            str key(line.c_str(), 0, (int)(bar - line.c_str()));
            key.tolower();
            s_hzmMapKeys.AddObject(key);
            s_hzmMapNames.AddObject(str(bar + 1));
        }
        p = e;
        while (*p == '\n' || *p == '\r') {
            p++;
        }
    }
    FS_FreeFile(buf);
}

str HzmMapName(const str& raw)
{
    if (!s_hzmMapsLoaded) {
        HzmLoadMapNames();
    }
    str key = raw;
    key.tolower();
    for (int i = 1; i <= s_hzmMapKeys.NumObjects(); i++) {
        if (!str::cmp(s_hzmMapKeys.ObjectAt(i), key)) {
            return s_hzmMapNames.ObjectAt(i);
        }
    }
    // not in the table: the base name, without mp_ / _dm _tow _obj _lib, words capitalised ("mp_druckkammern_tow" -> "Druckkammern")
    const char *b = strrchr(key.c_str(), '/');
    str         s = b ? str(b + 1) : key;
    if (!strncmp(s.c_str(), "mp_", 3)) {
        s = str(s.c_str() + 3);
    }
    static const char *suf[] = {"_dm", "_tow", "_obj", "_lib", "_ctf", "_ffa"};
    for (int i = 0; i < 6; i++) {
        const int n = (int)strlen(suf[i]);
        if (s.length() > n && !str::cmp(s.c_str() + s.length() - n, suf[i])) {
            s = str(s.c_str(), 0, s.length() - n);
            break;
        }
    }
    char out[128];
    int  o = 0;
    bool up = true;
    for (int i = 0; i < s.length() && o < 126; i++) {
        char c = s[i] == '_' ? ' ' : s[i];
        out[o++] = up && c >= 'a' && c <= 'z' ? c - 32 : c;
        up       = c == ' ';
    }
    out[o] = 0;
    return o ? str(out) : raw;
}

// HZM coop [bug-11617] the MAP column: an own-disc mission this PC has not converted is tagged "(own disc) ..." in front, and
// a converted one shows the mission's name (Com_ByoMission, common.c) - joining the first one shows the own-disc join box
static str HzmBrowserMap(const char *raw)
{
    const char *title;
    str         name;

    if (!raw || !Com_ByoMission(raw, &title, NULL)) {
        return HzmMapName(raw ? raw : "");
    }
    if (title) {
        char out[96];
        bool up = true;
        int  o  = 0;
        for (const char *c = title; *c && o < (int)sizeof(out) - 1; c++) {
            out[o++] = up ? *c : (char)tolower((unsigned char)*c);   // "ANCHOR & ANVIL" -> "Anchor & Anvil"
            up       = *c == ' ';
        }
        out[o] = 0;
        name   = out;
    } else {
        name = HzmMapName(raw);
    }
    if (CL_ByoJoinMissing(raw)) {
        name = str("(own disc) ") + name;   // in front: the MAP column cuts a suffix off ("Sealed Orders (own")
    }
    return name;
}

str HzmModeName(const char *gt)
{
    if (!gt || !*gt || !Q_stricmp(gt, "0")) {
        return "?";
    }
    if (Q_stristr(gt, "free") && Q_stristr(gt, "all")) {
        return "Free-for-all";
    }
    if (Q_stristr(gt, "team")) {
        return "Team Match";
    }
    if (Q_stristr(gt, "round")) {
        return "Round Based";
    }
    if (Q_stristr(gt, "objective")) {
        return "Objective";
    }
    if (Q_stristr(gt, "tug") || !Q_stricmp(gt, "tow")) {
        return "Tug of War";
    }
    if (Q_stristr(gt, "liberation")) {
        return "Liberation";
    }
    return gt;
}

// the hostname without colour codes and padding
str HzmCleanName(const char *name)
{
    char out[256];
    int  o = 0;
    for (const char *p = name; *p && o < 254; p++) {
        if (*p == '^' && p[1]) {
            p++;
            continue;
        }
        if ((unsigned char)*p < 32) {
            continue;
        }
        if (o == 0 && *p == ' ') {
            continue;
        }
        out[o++] = *p;
    }
    while (o > 0 && out[o - 1] == ' ') {
        o--;
    }
    out[o] = 0;
    return o ? str(out) : str("(unnamed)");
}

// ui_sbFavs: "ip:queryport ip:queryport ..."
bool HzmIsFav(const str& ip, int qport)
{
    const char *favs = Cvar_VariableString("ui_sbFavs");
    const char *want = va("%s:%d", ip.c_str(), qport);
    const int   n    = (int)strlen(want);
    for (const char *p = favs; p && *p;) {
        while (*p == ' ') {
            p++;
        }
        if (!strncmp(p, want, n) && (p[n] == ' ' || p[n] == ':' || !p[n])) {
            return true;
        }
        while (*p && *p != ' ') {
            p++;
        }
    }
    return false;
}

//static int         g_iTotalNumPlayers;
qboolean g_bNumericSort = qfalse;
qboolean g_bReverseSort = qfalse;
//qboolean           g_NeedAdditionalLANSearch = qfalse;
//qboolean           g_bDoneUpdating[2];
//ServerListInstance g_ServerListInst[2];

// Fixed in OPM
//  It was a static vaariable inside UpdateServerListCallBack
//  that was set to 0 when the mode changed. This caused some issues

static void AddFilter(char *filter, const char *value);
static void AddFilter(char *filter, const char *value, size_t maxsize);

FAKKServerListItem::FAKKServerListItem(
    UIFAKKServerList *parent, str string1, str string2, str string3, str string4, str string5, str string6, str ver
)
{
    m_parent     = parent;
    m_strings[0] = string1;
    m_strings[1] = string2;
    m_strings[2] = string3;
    m_strings[3] = string4;
    m_strings[4] = string5;
    m_strings[5] = string6;
    m_sVersion   = ver;

    m_bFavorite    = false;
    m_bQueryDone   = false;
    m_bQueryFailed = false;
    m_iNumPlayers  = 0;
    m_uiRealIP     = 0;
    m_iPort        = 0;
    m_iGameSpyPort = 0;
    m_hzmMax       = 0;
    m_hzmCoop      = false;
    m_hzmSH        = false;
}

griditemtype_t FAKKServerListItem::getListItemType(int index) const
{
    return griditemtype_t::TYPE_OWNERDRAW;
}

int FAKKServerListItem::getListItemValue(int i) const
{
    return atoi(m_strings[i]);
}

str FAKKServerListItem::getListItemString(int i) const
{
    return m_strings[i];
}

void FAKKServerListItem::setListItemString(int i, str sNewString)
{
    m_strings[i] = sNewString;
}

void FAKKServerListItem::DrawListItem(int iColumn, const UIRect2D& drawRect, bool bSelected, UIFont *pFont)
{
    static cvar_t *pColoringType = Cvar_Get("cl_browserdetailedcolors", "0", CVAR_ARCHIVE);
    UIRect2D       newRect       = drawRect;
    vec2_t         virtualScale;

    virtualScale[0] = m_parent->getHighResScale()[0];
    virtualScale[1] = m_parent->getHighResScale()[1];

    if (m_parent->m_hzm) {
        // [HZM mpui] typed roster on manila paper: alternating sheets, ink text, the selection a red grease-pencil band
        // the row height is the font at the VIRTUAL scale (UIListCtrl::DrawContent); print at that scale too, or the text is the
        // hi-res size and sits small at the top of a tall row
        virtualScale[0] = m_parent->getVirtualScale()[0];
        virtualScale[1] = m_parent->getVirtualScale()[1];
        const int   row  = m_parent->FindItem(this);
        const bool  bad  = IfQueryFailed() || (IsDifferentVersion() && IsQueried());
        UColor      bg   = (row & 1) ? UColor(0.905f, 0.865f, 0.745f, 1.0f) : UColor(0.855f, 0.810f, 0.685f, 1.0f);
        UColor      ink  = UColor(0.14f, 0.11f, 0.07f, 1.0f);
        str         text = getListItemString(iColumn);

        if (!IsQueried()) {
            ink = UColor(0.48f, 0.43f, 0.34f, 1.0f);
        } else if (bad) {
            ink = UColor(0.50f, 0.22f, 0.16f, 1.0f);
        } else if (iColumn == 4 && m_hzmCoop) {
            ink = UColor(0.20f, 0.33f, 0.12f, 1.0f);          // co-op servers: olive ink
        } else if (iColumn == 3 && m_hzmMax > 0 && m_iNumPlayers >= m_hzmMax) {
            ink = UColor(0.58f, 0.13f, 0.09f, 1.0f);          // full
        } else if (iColumn == 2) {
            const int ping = atoi(m_strings[2]);
            ink            = ping < 90 ? UColor(0.20f, 0.33f, 0.12f, 1.0f) : (ping < 170 ? ink : UColor(0.58f, 0.13f, 0.09f, 1.0f));
        }
        if (bSelected) {
            bg  = UColor(0.50f, 0.11f, 0.07f, 1.0f);
            ink = UColor(0.97f, 0.93f, 0.80f, 1.0f);
        }
        if (!IsQueried() && iColumn != 0) {
            text = "...";
        }
        if (bad && iColumn == 4) {
            text = va("v%s", m_sVersion.c_str());              // why it is greyed out: the server runs another version
        }
        DrawBox(newRect, bg, 1.0);
        // a hairline under each row, like a ruled sheet
        DrawBox(UIRect2D(newRect.pos.x, newRect.pos.y + newRect.size.height - 1.0f, newRect.size.width, 1.0f), UColor(0.62f, 0.56f, 0.44f, 1.0f), 1.0);
        float x = newRect.pos.x / virtualScale[0] + 4.0f;
        if (iColumn == 0 && m_bFavorite) {
            // favourite: a red pin mark in the margin
            const float s = newRect.size.height * 0.36f;
            DrawBox(UIRect2D(newRect.pos.x + 3.0f * virtualScale[0], newRect.pos.y + (newRect.size.height - s) * 0.5f, s, s),
                    bSelected ? UColor(0.97f, 0.93f, 0.80f, 1.0f) : UColor(0.62f, 0.10f, 0.07f, 1.0f), 1.0);
            x += s / virtualScale[0] + 3.0f;
        }
        pFont->setColor(ink);
        pFont->Print(x, newRect.pos.y / virtualScale[1], text.c_str(), -1, virtualScale);
        return;
    }

    if (!pColoringType->integer) {
        if (IfQueryFailed() || (IsDifferentVersion() && IsQueried())) {
            if (bSelected) {
                DrawBox(newRect, UI_ThemeColor(UITC_SRV_FAILSEL_BG, UColor(0.2f, 0.0f, 0.0f)), 1.0);
                pFont->setColor(UI_ThemeColor(UITC_SRV_FAILSEL_FG, UColor(0.9f, 0.0f, 0.0f)));
            } else {
                DrawBox(newRect, UI_ThemeColor(UITC_SRV_FAIL_BG, UColor(0.1f, 0.0f, 0.0f)), 1.0);
                pFont->setColor(UI_ThemeColor(UITC_SRV_FAIL_FG, UColor(0.55f, 0.0f, 0.0f)));
            }
        } else if (IsQueried()) {
            if (bSelected) {
                DrawBox(newRect, UI_ThemeColor(UITC_SRV_SEL_BG, UColor(0.2f, 0.18f, 0.015f)), 1.0);
                pFont->setColor(UI_ThemeColor(UITC_SRV_SEL_FG, UColor(0.9f, 0.8f, 0.6f)));
            } else {
                DrawBox(newRect, UI_ThemeColor(UITC_SRV_ROW_BG, UColor(0.02f, 0.07f, 0.004f)), 1.0);
                pFont->setColor(UI_ThemeColor(UITC_SRV_ROW_FG, UHudColor));
            }
        } else {
            if (bSelected) {
                DrawBox(newRect, UI_ThemeColor(UITC_SRV_NEWSEL_BG, UColor(0.15f, 0.18f, 0.18f)), 1.0);
                pFont->setColor(UI_ThemeColor(UITC_SRV_NEWSEL_FG, UColor(0.6f, 0.7f, 0.8f)));
            } else {
                DrawBox(newRect, UI_ThemeColor(UITC_SRV_NEW_BG, UColor(0.005f, 0.07f, 0.02f)), 1.0);
                pFont->setColor(UI_ThemeColor(UITC_SRV_NEW_FG, UColor(0.05f, 0.5f, 0.6f)));
            }
        }

        pFont->Print(
            newRect.pos.x / virtualScale[0] + 1.0,
            newRect.pos.y / virtualScale[1],
            getListItemString(iColumn).c_str(),
            -1,
            virtualScale
        );
    } else {
        if (IfQueryFailed() || (IsDifferentVersion() && IsQueried())) {
            if (bSelected) {
                DrawBox(newRect, UI_ThemeColor(UITC_SRV_FAILSEL_BG, UColor(0.2f, 0.0f, 0.0f)), 1.0);
                pFont->setColor(UI_ThemeColor(UITC_SRV_FAILSEL_FG, UColor(0.9f, 0.0f, 0.0f)));
            } else {
                DrawBox(newRect, UI_ThemeColor(UITC_SRV_FAIL_BG, UColor(0.1f, 0.0f, 0.0f)), 1.0);
                pFont->setColor(UI_ThemeColor(UITC_SRV_FAIL_FG, UColor(0.55f, 0.0f, 0.0f)));
            }
        } else if (IsQueried()) {
            if (bSelected) {
                DrawBox(newRect, UI_ThemeColor(UITC_SRV_SEL_BG, UColor(0.2f, 0.18f, 0.015f)), 1.0);
                pFont->setColor(UI_ThemeColor(UITC_SRV_SEL_FG, UColor(0.9f, 0.8f, 0.6f)));
            } else {
                DrawBox(newRect, UI_ThemeColor(UITC_SRV_ROW_BG, UColor(0.02f, 0.07f, 0.005f)), 1.0);
                pFont->setColor(UI_ThemeColor(UITC_SRV_ROW_FG, UHudColor));
            }
        } else {
            if (bSelected) {
                DrawBox(newRect, UI_ThemeColor(UITC_SRV_NEWSEL_BG, UColor(0.15f, 0.18f, 0.18f)), 1.0);
                pFont->setColor(UI_ThemeColor(UITC_SRV_NEWSEL_FG, UColor(0.6f, 0.7f, 0.8f)));
            } else {
                DrawBox(newRect, UI_ThemeColor(UITC_SRV_NEW_BG, UColor(0.005f, 0.07f, 0.02f)), 1.0);
                pFont->setColor(UI_ThemeColor(UITC_SRV_NEW_FG, UColor(0.05f, 0.5f, 0.6f)));
            }
        }

        pFont->Print(
            newRect.pos.x / virtualScale[0] + 1.0,
            newRect.pos.y / virtualScale[1],
            getListItemString(iColumn).c_str(),
            -1,
            virtualScale
        );
    }
}

qboolean FAKKServerListItem::IsHeaderEntry() const
{
    if (m_parent && m_parent->m_hzm) {
        return qfalse;          // [HZM mpui] favourites keep the row font (a pin mark instead of the header font)
    }
    return m_bFavorite;
}

bool FAKKServerListItem::IsQueried() const
{
    return m_bQueryDone;
}

void FAKKServerListItem::SetQueried(bool bIsQueried)
{
    m_bQueryDone = bIsQueried;
    if (m_bQueryDone) {
        m_bQueryFailed = false;
    } else {
        SetNumPlayers(0);
    }
}

bool FAKKServerListItem::IfQueryFailed() const
{
    return m_bQueryFailed;
}

void FAKKServerListItem::SetQueryFailed(bool bFailed)
{
    m_bQueryFailed = bFailed;
}

void FAKKServerListItem::SetNumPlayers(int iNum)
{
    // Removed in OPM
    //if (m_iNumPlayers) {
    //    g_iTotalNumPlayers -= m_iNumPlayers;
    //}
    //g_iTotalNumPlayers += iNum;
    //Cvar_Set("dm_playercount", va("%d", g_iTotalNumPlayers));

    m_iNumPlayers = iNum;
}

bool FAKKServerListItem::IsFavorite() const
{
    return m_bFavorite;
}

void FAKKServerListItem::SetFavorite(bool bIsFavorite)
{
    m_bFavorite = bIsFavorite;
}

str FAKKServerListItem::GetListItemVersion() const
{
    return m_sVersion;
}

void FAKKServerListItem::SetListItemVersion(str sNewVer)
{
    m_sVersion = sNewVer;
}

void FAKKServerListItem::SetDifferentVersion(bool bIsDifferentVersion)
{
    m_bDifferentVersion = bIsDifferentVersion;
}

bool FAKKServerListItem::IsDifferentVersion() const
{
    return m_bDifferentVersion;
}

int FAKKServerListItem::GetNumPlayers() const
{
    return m_iNumPlayers;
}

CLASS_DECLARATION(UIListCtrl, UIFAKKServerList, NULL) {
    {&EV_UIListBase_ItemSelected,             &UIFAKKServerList::SelectServer        },
    {&EV_UIListBase_ItemDoubleClicked,        &UIFAKKServerList::ConnectServer       },
    {&EV_FAKKServerList_RefreshServerList,    &UIFAKKServerList::RefreshServerList   },
    {&EV_FAKKServerList_RefreshLANServerList, &UIFAKKServerList::RefreshLANServerList},
    {&EV_FAKKServerList_CancelRefresh,        &UIFAKKServerList::CancelRefresh       },
    {&EV_FAKKServerList_Connect,              &UIFAKKServerList::ConnectServer       },
    {&EV_FAKKServerList_LANListing,           &UIFAKKServerList::MakeLANListing      },
    {&EV_FAKKServerList_UpdateServer,         &UIFAKKServerList::UpdateServer        },
    {&EV_FAKKServerList_HzmBrowser,           &UIFAKKServerList::HzmBrowser          },
    {&EV_FAKKServerList_HzmTab,               &UIFAKKServerList::HzmTabEv            },
    {&EV_FAKKServerList_HzmRefresh,           &UIFAKKServerList::HzmRefreshEv        },
    {&EV_FAKKServerList_HzmFav,               &UIFAKKServerList::HzmFavEv            },
    {&EV_FAKKServerList_HzmSort,              &UIFAKKServerList::HzmSortEv           },
    {NULL,                                    NULL                                   }
};

UIFAKKServerList::UIFAKKServerList()
{
    setBackgroundColor(UWhite, true);
    Connect(this, EV_UIListBase_ItemDoubleClicked, EV_UIListBase_ItemDoubleClicked);
    Connect(this, EV_UIListBase_ItemSelected, EV_UIListBase_ItemSelected);

    AllowActivate(true);
    setHeaderFont("facfont-20");
    m_serverList[0]   = NULL;
    m_serverList[1]   = NULL;
    m_bHasList        = false;
    m_bGettingList[0] = false;
    m_bGettingList[1] = false;
    m_bUpdatingList   = false;
    m_bLANListing     = false;
    m_iLastSortColumn = 2;
    m_hzm             = false;
    m_hzmTab          = 0;
    m_hzmPendingTab   = -1;
    m_hzmRev          = false;
    m_hzmFilterSig    = 0;
    m_hzmPublished    = -1;
    m_hzmLanStart     = -100000;
}

void UIFAKKServerList::SelectServer(Event *ev)
{
    if (m_hzm) {
        HzmPublishSel();
    }
}

void UIFAKKServerList::ConnectServer(Event *ev)
{
    const FAKKServerListItem *pItem;

    if (getCurrentItem() <= 0) {
        return;
    }

    pItem = static_cast<const FAKKServerListItem *>(GetItem(getCurrentItem()));
    if (pItem->IsDifferentVersion()) {
        const char *message;
        float       neededVersion = com_target_shortversion->value;
        float       serverVersion = atof(pItem->GetListItemVersion().c_str());

        // Tolerate patch version
        if (fabs(neededVersion - serverVersion) >= 0.1) {
            UI_SetReturnMenuToCurrent();

            message =
                va("Server is version %s, you are targeting %s",
                   pItem->GetListItemVersion().c_str(),
                   com_target_shortversion->string);
            Cvar_Set("com_errormessage", message);

            UI_PushMenu("wrongversion");
        } else {
            message =
                va("Can not connect to v%s server, you are targeting v%s",
                   pItem->GetListItemVersion().c_str(),
                   com_target_shortversion->string);

            Cvar_Set("dm_serverstatus", message);
        }
    } else {
        char cmdString[256];

        UI_SetReturnMenuToCurrent();

        Com_sprintf(cmdString, sizeof(cmdString), "connect %s\n", pItem->getListItemString(1).c_str());
        Cbuf_AddText(cmdString);
        ServerListHalt(m_serverList[0]);
    }
}

qboolean UIFAKKServerList::KeyEvent(int key, unsigned int time)
{
    switch (key) {
    case K_ENTER:
    case K_KP_ENTER:
        ConnectServer(NULL);
        return qtrue;
    case K_UPARROW:
        if (getCurrentItem() > 1) {
            TrySelectItem(getCurrentItem() - 1);
            SelectServer(NULL);
            if (m_hzm && m_vertscroll && getCurrentItem() <= m_vertscroll->getTopItem()) {
                m_vertscroll->setTopItem(getCurrentItem() - 1);
            }

            return qtrue;
        } else {
            return qfalse;
        }
        break;
    case K_DOWNARROW:
        if (getCurrentItem() < getNumItems()) {
            TrySelectItem(getCurrentItem() + 1);
            SelectServer(NULL);
            if (m_hzm && m_vertscroll && getCurrentItem() > m_vertscroll->getTopItem() + m_vertscroll->getPageHeight()) {
                m_vertscroll->setTopItem(getCurrentItem() - m_vertscroll->getPageHeight());
            }

            return qtrue;
        } else {
            return qfalse;
        }
        break;
    case 'f':
    case 'F':
        if (m_hzm) {
            HzmFavEv(NULL);
            return qtrue;
        }
        return UIListCtrl::KeyEvent(key, time);
    case 'u':
    case 'U':
        if (getCurrentItem() > 0) {
            const FAKKServerListItem *pItem = static_cast<const FAKKServerListItem *>(GetItem(getCurrentItem()));
            ServerListAuxUpdate(
                m_serverList[0], pItem->m_sIP.c_str(), pItem->m_iGameSpyPort, true, GQueryType::qt_status
            );
        }
        return UIListCtrl::KeyEvent(key, time);
    case 'c':
    case 'C':
        ServerListHalt(m_serverList[0]);
        return qtrue;
    case 'i':
    case 'I':
        {
            int                       i, j;
            const FAKKServerListItem *pServerItem1;
            const FAKKServerListItem *pServerItem2;
            int                       iNumErrors = 0;

            for (i = 1; i <= getNumItems(); i++) {
                pServerItem1 = static_cast<const FAKKServerListItem *>(GetItem(i));

                for (j = i + 1; j <= getNumItems(); j++) {
                    pServerItem2 = static_cast<const FAKKServerListItem *>(GetItem(j));

                    if (!str::icmp(pServerItem1->m_sIP.c_str(), pServerItem2->m_sIP.c_str())) {
                        if (pServerItem1->m_iPort == pServerItem2->m_iPort) {
                            Com_DPrintf(
                                "*#*#* Duplicate server address: %s:%i\n",
                                pServerItem1->m_sIP.c_str(),
                                pServerItem1->m_iPort
                            );
                            iNumErrors++;
                        }

                        if (pServerItem1->m_iGameSpyPort == pServerItem2->m_iGameSpyPort) {
                            Com_DPrintf(
                                "*#*#* servers at IP %s sharing GameSpy port %i\n",
                                pServerItem1->m_sIP.c_str(),
                                pServerItem1->m_iGameSpyPort
                            );
                            iNumErrors++;
                        }
                    }
                }
            }

            Com_DPrintf("*#*#* %i problems detected\n", iNumErrors);
        }
        return qtrue;
    default:
        return UIListCtrl::KeyEvent(key, time);
    }
}

void UIFAKKServerList::UpdateUIElement(void)
{
    float width;

    RemoveAllColumns();

    width = getClientFrame().size.width;

    if (m_hzm) {
        // [HZM mpui] no IP column (the selection strip shows it); the widths fill the sheet exactly
        AddColumn("SERVER", 0, width * 0.40f, false, false);
        AddColumn("MAP", 5, width * 0.235f, false, false);
        AddColumn("MODE", 4, width * 0.14f, false, false);
        AddColumn("PLAYERS", 3, width * 0.12f, true, true);
        AddColumn("PING", 2, width - (int)(width * 0.40f) - (int)(width * 0.235f) - (int)(width * 0.14f) - (int)(width * 0.12f), true, false);
        return;
    }

    AddColumn("Server Name", 0, width * 0.31f, false, false);
    AddColumn("Map", 5, width * 0.135f, false, false);
    AddColumn("Players", 3, width * 0.085f, true, true);
    AddColumn("Gametype", 4, width * 0.18f, false, false);
    AddColumn("Ping", 2, width * 0.05f, true, false);
    AddColumn("IP", 1, width * 0.23f, false, false);

    RefreshStatus();
    uWinMan.ActivateControl(this);
}

void UIFAKKServerList::RefreshServerList(Event *ev)
{
    int                 i;
    FAKKServerListItem *pNewServerItem;

    if (m_serverList[0] && ServerListState(m_serverList[0]) != sl_idle) {
        // Fixed in OPM
        //  Only free the server list if it isn't currently being queried.
        //  The server list must not be queried
        return;
    }

    if (m_serverList[1] && ServerListState(m_serverList[1]) != sl_idle) {
        return;
    }

    for (i = 1; i <= getNumItems(); i++) {
        pNewServerItem = static_cast<FAKKServerListItem *>(GetItem(i));
        m_iTotalNumPlayers -= pNewServerItem->GetNumPlayers();
        pNewServerItem->SetQueried(false);
        pNewServerItem->SetNumPlayers(0);
        pNewServerItem->SetQueryFailed(false);
    }

    if (m_serverList[0]) {
        ServerListClear(m_serverList[0]);
        // Added in 2.0: Free the server list
        //  Since 2.0, the UI no longer refreshes the server list when clicking "Browse Internet Servers"
        ServerListFree(m_serverList[0]);
        m_serverList[0] = NULL;
    }

    if (m_serverList[1]) {
        ServerListClear(m_serverList[1]);
        ServerListFree(m_serverList[1]);
        m_serverList[1] = NULL;
    }

    if (!m_serverList[0] && (com_target_game->integer < target_game_e::TG_MOHTT || !m_serverList[1])) {
        NewServerList();
    }

    m_bDoneUpdating[0] = false;
    m_bDoneUpdating[1] = false;

    Cvar_Set("dm_playercount", "0");
    {
        char           filter[256]          = {0};
        static cvar_t *dm_max_players       = Cvar_Get("dm_max_players", "0", CVAR_ARCHIVE);
        static cvar_t *dm_min_players       = Cvar_Get("dm_min_players", "0", CVAR_ARCHIVE);
        static cvar_t *dm_show_demo_servers = Cvar_Get("dm_show_demo_servers", "1", CVAR_ARCHIVE);
        static cvar_t *dm_realism_mode      = Cvar_Get("dm_realism_mode", "0", CVAR_ARCHIVE);
        static cvar_t *dm_filter_listen     = Cvar_Get("dm_filter_listen", "1", CVAR_ARCHIVE);
        static cvar_t *dm_filter_empty      = Cvar_Get("dm_filter_empty", "0", CVAR_ARCHIVE);
        static cvar_t *dm_filter_full       = Cvar_Get("dm_filter_full", "0", CVAR_ARCHIVE);

        if (dm_min_players->integer) {
            AddFilter(filter, va("numplayers >= %d", dm_min_players->integer), sizeof(filter));
        }

        if (dm_max_players->integer) {
            AddFilter(filter, va("numplayers <= %d", dm_max_players->integer), sizeof(filter));
        }

        if (dm_show_demo_servers && !dm_show_demo_servers->integer) {
            AddFilter(filter, "gamever not like 'd%'", sizeof(filter));
        }

        if (dm_realism_mode && dm_realism_mode->integer == 1) {
            AddFilter(filter, "realism=1", sizeof(filter));
        }

        if (dm_filter_listen->integer == 1) {
            AddFilter(filter, "dedicated=1", sizeof(filter));
        }

        if (dm_filter_empty && dm_filter_empty->integer) {
            AddFilter(filter, "numplayers > 0", sizeof(filter));
        }

        if (dm_filter_full && dm_filter_full->integer == 1) {
            AddFilter(filter, "numplayers < maxplayers", sizeof(filter));
        }

        ServerListUpdate2(m_serverList[0], true, filter, GQueryType::qt_status);

        if (m_serverList[1]) {
            ServerListUpdate2(m_serverList[1], true, filter, GQueryType::qt_status);
        }
    }

    m_bUpdatingList = true;

    RefreshStatus();
}

void UIFAKKServerList::RefreshLANServerList(Event *ev)
{
    int                 i;
    FAKKServerListItem *pNewServerItem;

    for (i = 1; i <= getNumItems(); i++) {
        pNewServerItem = static_cast<FAKKServerListItem *>(GetItem(i));
        m_iTotalNumPlayers -= pNewServerItem->GetNumPlayers();
        pNewServerItem->SetQueried(false);
        pNewServerItem->SetNumPlayers(0);
        pNewServerItem->SetQueryFailed(false);
    }

    if (m_serverList[0]) {
        ServerListClear(m_serverList[0]);
    }

    if (m_serverList[1]) {
        ServerListClear(m_serverList[1]);
    }

    if (!m_serverList[0] && (com_target_game->integer < target_game_e::TG_MOHTT || !m_serverList[1])) {
        NewServerList();
    }

    m_bDoneUpdating[0]        = false;
    m_bDoneUpdating[1]        = false;
    m_NeedAdditionalLANSearch = true;

    Cvar_Set("dm_playercount", "0");
    // Search all LAN servers from port 12300 to 12316
    ServerListLANUpdate(m_serverList[0], true, 12300, 12316, 1);

    if (m_serverList[1]) {
        // If another game is supported search for it
        ServerListLANUpdate(m_serverList[1], true, 12300, 12316, 1);
    }
}

static void AddFilter(char *filter, const char *value)
{
    if (*filter) {
        strcat(filter, va(" and %s", value));
    } else {
        strcpy(filter, value);
    }
}

//
// Added in OPM
//  Filter with safety checks
//
static void AddFilter(char *filter, const char *value, size_t maxsize)
{
    const char *newval;
    size_t      valuelen;
    size_t      filterlen;

    if (*filter) {
        newval = va(" and %s", value);
    } else {
        newval = value;
    }

    valuelen  = strlen(newval);
    filterlen = strlen(filter);
    if (filterlen + valuelen >= maxsize) {
        return;
    }

    strncpy(filter + filterlen, newval, maxsize - filterlen);
}

void UIFAKKServerList::CancelRefresh(Event *ev)
{
    ServerListHalt(m_serverList[0]);
    if (m_serverList[1]) {
        ServerListHalt(m_serverList[1]);
    }
}

void UIFAKKServerList::NewServerList(void)
{
    int         iNumConcurrent;
    const char *secret_key;
    const char *game_name;
    cvar_t     *pRateCvar = Cvar_Get("rate", "5000", CVAR_ARCHIVE | CVAR_USERINFO);

    if (pRateCvar->integer > 25000) {
        iNumConcurrent = 15;
    } else if (pRateCvar->integer > 5000) {
        iNumConcurrent = 10;
    } else if (pRateCvar->integer > 3000) {
        iNumConcurrent = 6;
    } else {
        iNumConcurrent = 4;
    }

    m_iServerQueryCount = 0;
    m_iServerTotalCount = 0;

    if (com_target_game->integer < target_game_e::TG_MOHTT) {
        game_name  = GS_GetCurrentGameName();
        secret_key = GS_GetCurrentGameKey();

        // standard mohaa server
        m_ServerListInst[0].iServerType = com_target_game->integer;
        m_ServerListInst[0].serverList  = this;

        m_serverList[0] = ServerListNew(
            game_name,
            game_name,
            secret_key,
            iNumConcurrent,
            (void *)&UpdateServerListCallBack,
            1,
            (void *)&m_ServerListInst[0]
        );

        m_serverList[1] = NULL;
    } else {
        static cvar_t *dm_omit_spearhead = Cvar_Get("dm_omit_spearhead", "0", 1);

        game_name  = GS_GetGameName(target_game_e::TG_MOHTT);
        secret_key = GS_GetGameKey(target_game_e::TG_MOHTT);

        m_ServerListInst[0].iServerType = target_game_e::TG_MOHTT;
        m_ServerListInst[0].serverList  = this;

        // As there are 2 server lists it's better to balance the number of parallel requests
        iNumConcurrent = iNumConcurrent * 4 / 5;

        m_serverList[0] = ServerListNew(
            game_name,
            game_name,
            secret_key,
            iNumConcurrent,
            (void *)&UpdateServerListCallBack,
            1,
            (void *)&m_ServerListInst[0]
        );

        if (!dm_omit_spearhead->integer) {
            // Since mohtt is compatible with mohta
            // Search for both type of servers
            game_name  = GS_GetGameName(target_game_e::TG_MOHTA);
            secret_key = GS_GetGameKey(target_game_e::TG_MOHTA);

            m_ServerListInst[1].iServerType = target_game_e::TG_MOHTA;
            m_ServerListInst[1].serverList  = this;

            m_serverList[1] = ServerListNew(
                game_name,
                game_name,
                secret_key,
                iNumConcurrent,
                (void *)&UpdateServerListCallBack,
                1,
                (void *)&m_ServerListInst[1]
            );
        }
    }
}

void UIFAKKServerList::MakeLANListing(Event *ev)
{
    m_bLANListing = true;
}

void UIFAKKServerList::UpdateServer(Event *ev)
{
    if (m_currentItem <= 0) {
        return;
    }

    FAKKServerListItem *item = (FAKKServerListItem *)GetItem(getCurrentItem());
    ServerListAuxUpdate(m_serverList[0], item->m_sIP.c_str(), item->m_iGameSpyPort, true, GQueryType::qt_status);

    if (com_target_game->integer >= target_game_e::TG_MOHTT) {
        const cvar_t *dm_omit_spearhead = Cvar_Get("dm_omit_spearhead", "0", CVAR_ARCHIVE);
        // check for Spearhead
        if (!dm_omit_spearhead->integer) {
            ServerListAuxUpdate(
                m_serverList[1], item->m_sIP.c_str(), item->m_iGameSpyPort, true, GQueryType::qt_status
            );
        }
    }
}

int UIFAKKServerList::ServerCompareFunction(const UIListCtrlItem *i1, const UIListCtrlItem *i2, int columnname)
{
    int                       iCompResult;
    int                       val1, val2;
    const FAKKServerListItem *fi1 = static_cast<const FAKKServerListItem *>(i1);
    const FAKKServerListItem *fi2 = static_cast<const FAKKServerListItem *>(i2);

    if (fi1->IsFavorite() != fi2->IsFavorite()) {
        if (fi1->IsFavorite()) {
            iCompResult = -1;
        } else {
            iCompResult = 1;
        }

        if (g_bReverseSort) {
            iCompResult = -iCompResult;
        }
    } else if (fi1->IsQueried() != fi2->IsQueried()) {
        if (fi1->IsQueried()) {
            iCompResult = -1;
        } else {
            iCompResult = 1;
        }

        if (g_bReverseSort) {
            iCompResult = -iCompResult;
        }
    } else if (fi1->IsDifferentVersion() != fi2->IsDifferentVersion()) {
        if (fi1->IsDifferentVersion()) {
            iCompResult = 1;
        } else {
            iCompResult = -1;
        }

        if (g_bReverseSort) {
            iCompResult = -iCompResult;
        }
    } else if (fi1->IfQueryFailed() != fi2->IfQueryFailed()) {
        if (fi1->IfQueryFailed()) {
            iCompResult = 1;
        } else {
            iCompResult = -1;
        }

        if (g_bReverseSort) {
            iCompResult = -iCompResult;
        }
    } else if (g_bNumericSort) {
        val1 = fi1->getListItemValue(columnname);
        val2 = fi2->getListItemValue(columnname);

        if (val1 < val2) {
            iCompResult = -1;
        } else if (val1 > val2) {
            iCompResult = 1;
        } else {
            iCompResult = 0;
        }
    } else {
        iCompResult = str::icmp(fi1->getListItemString(columnname), fi2->getListItemString(columnname));
    }

    if (!iCompResult) {
        if (columnname != -2) {
            val1 = fi1->getListItemValue(2);
            val2 = fi2->getListItemValue(2);

            if (val1 < val2) {
                iCompResult = -1;
            } else if (val1 > val2) {
                iCompResult = 1;
            } else {
                iCompResult = 0;
            }
        }

        if (!iCompResult) {
            if (columnname != 4) {
                iCompResult = str::icmp(fi1->getListItemString(4), fi2->getListItemString(4));
            }
        }

        if (!iCompResult) {
            if (columnname != 5) {
                iCompResult = str::icmp(fi1->getListItemString(5), fi2->getListItemString(5));
            }
        }

        if (!iCompResult) {
            if (columnname != 3) {
                val1 = fi1->getListItemValue(3);
                val2 = fi2->getListItemValue(3);

                if (val1 < val2) {
                    iCompResult = 1;
                } else if (val1 > val2) {
                    iCompResult = -1;
                } else {
                    iCompResult = 0;
                }
            }
        }

        if (!iCompResult) {
            if (columnname != 0) {
                iCompResult = str::icmp(fi1->getListItemString(0), fi2->getListItemString(0));
            }
        }

        if (!iCompResult) {
            if (columnname != -1) {
                iCompResult = str::icmp(fi1->getListItemString(1), fi2->getListItemString(1));
            }
        }

        if (g_bReverseSort) {
            iCompResult = -iCompResult;
        }
    }

    return iCompResult;
}

void UIFAKKServerList::Draw(void)
{
    if (m_hzm) {
        // a tab switch asked for while a query ran: start it as soon as both lists are idle
        if (m_hzmPendingTab >= 0) {
            bool idle = true;
            for (int k = 0; k < NUM_SERVERLISTS; k++) {
                if (m_serverList[k]) {
                    ServerListThink(m_serverList[k]);
                    if (ServerListState(m_serverList[k]) != GServerListState::sl_idle) {
                        idle = false;
                    }
                }
            }
            // [HZM mpui] no timeout: retiring a still-busy list and starting the tab on fresh lists crashed the client in the
            // harness film run (1.5 s after the switch), and thinking + freeing a retired list froze it for 24 s. A halted list
            // reaches idle on its own; the tab waits for it (the roster shows "Listening for servers..." meanwhile).
            if (idle) {
                const int tab   = m_hzmPendingTab;
                m_hzmPendingTab = -1;
                HzmStart(tab);
            }
        }
        if (!m_bHasList && m_hzmPendingTab < 0) {
            m_bHasList = true;
            HzmStart(m_hzmTab);
        }
        // the filter toggles / search field are plain cvars: re-filter the moment one changes
        const int sig = HzmFilterSig();
        if (sig != m_hzmFilterSig) {
            m_hzmFilterSig = sig;
            HzmRefilter();
        }
        if (m_serverList[0]) {
            ServerListThink(m_serverList[0]);
            if (m_serverList[1]) {
                ServerListThink(m_serverList[1]);
            }
        }
        if (m_hzmTab == 1 && cls.bNewLocalServerInfo) {
            HzmSyncLocal();
        }
        bool busy = m_hzmTab == 1 && uid.time - m_hzmLanStart < 2500;
        for (int k = 0; k < NUM_SERVERLISTS; k++) {
            if (m_serverList[k] && ServerListState(m_serverList[k]) != GServerListState::sl_idle) {
                busy = true;
            }
        }
        Cvar_Set("ui_sbBusy", busy ? "1" : "0");
        if (m_vertscroll) {
            m_vertscroll->setPaper(true);    // the scrollbar is made after the hzmbrowser keyword is read
        }
        HzmDrawHeader();
        DrawContent();
        return;
    }

    if (m_serverList[0]) {
        GServerListState listState[2];

        ServerListThink(m_serverList[0]);
        if (m_serverList[1]) {
            ServerListThink(m_serverList[1]);
        }

        listState[0] = ServerListState(m_serverList[0]);
        listState[1] = m_serverList[1] ? ServerListState(m_serverList[1]) : GServerListState::sl_idle;
        if (listState[0] != GServerListState::sl_idle || listState[1] != GServerListState::sl_idle) {
            menuManager.PassEventToWidget("refresh", new Event(EV_Widget_Disable));
            menuManager.PassEventToWidget("cancelrefresh", new Event(EV_Widget_Enable));
        } else {
            menuManager.PassEventToWidget("refresh", new Event(EV_Widget_Enable));
            menuManager.PassEventToWidget("cancelrefresh", new Event(EV_Widget_Disable));
        }
    } else if (!m_bHasList) {
        if (m_bLANListing) {
            RefreshLANServerList(NULL);
        } else {
            RefreshServerList(NULL);
        }

        m_bHasList = true;

        menuManager.PassEventToWidget("refresh", new Event(EV_Widget_Enable));
        menuManager.PassEventToWidget("cancelrefresh", new Event(EV_Widget_Disable));

        if (m_NeedAdditionalLANSearch) {
            m_NeedAdditionalLANSearch = false;
            ServerListLANUpdate(m_serverList[0], true, 12201, 12233, 1);

            if (m_serverList[1]) {
                ServerListLANUpdate(m_serverList[1], true, 12201, 12233, 1);
            }
        }
    }

    UIListCtrl::Draw();
}

void UIFAKKServerList::SortByColumn(int column)
{
    int             i;
    bool            exists     = 0;
    bool            numeric    = 0;
    bool            reverse    = 0;
    UIListCtrlItem *selected   = NULL;
    bool            selvisible = false;

    for (i = 1; i <= m_columnlist.NumObjects(); i++) {
        const columndef_t& def = m_columnlist.ObjectAt(i);
        if (def.name == column) {
            // found one
            numeric = def.numeric;
            reverse = def.reverse_sort;
            exists  = true;
            break;
        }
    }

    if (!exists) {
        m_iLastSortColumn = 0;
        return;
    }

    if (m_hzm && m_hzmRev) {
        reverse = !reverse;     // [HZM mpui] hzmsort <col> 1
    }

    m_iLastSortColumn = column;
    s_qsortcolumn     = column;
    s_qsortobject     = this;
    s_qsortreverse    = reverse;
    g_bNumericSort    = numeric;
    g_bReverseSort    = reverse;

    if (getCurrentItem()) {
        selected = m_itemlist.ObjectAt(getCurrentItem());
        if (GetScrollBar()) {
            selvisible = getCurrentItem() >= GetScrollBar()->getTopItem() + 1
                      && getCurrentItem() <= GetScrollBar()->getPageHeight() + GetScrollBar()->getTopItem();
        } else {
            selvisible = getCurrentItem() > 0;
        }
    }

    setCompareFunction(&UIFAKKServerList::ServerCompareFunction);
    if (m_itemlist.NumObjects()) {
        m_itemlist.Sort(&UIListCtrl::QsortCompare);
    }

    if (selected) {
        if (selvisible) {
            TrySelectItem(FindItem(selected));
        } else {
            m_currentItem = FindItem(selected);
        }
    }
}

void UIFAKKServerList::UpdateServerListCallBack(
    GServerList serverlist, int msg, void *instance, void *param1, void *param2
)
{
    int                 i, j;
    int                 iPort, iGameSpyPort;
    unsigned int        iRealIP;
    str                 sAddress;
    GServer             server;
    FAKKServerListItem *pNewServerItem;
    UIFAKKServerList   *uiServerList;
    int                 iServerType;
    // filters
    static cvar_t *dm_filter_empty      = Cvar_Get("dm_filter_empty", "0", CVAR_ARCHIVE);
    static cvar_t *dm_filter_full       = Cvar_Get("dm_filter_full", "0", CVAR_ARCHIVE);
    static cvar_t *dm_filter_pure       = Cvar_Get("dm_filter_pure", "0", CVAR_ARCHIVE);
    static cvar_t *dm_max_ping          = Cvar_Get("dm_max_ping", "0", CVAR_ARCHIVE);
    static cvar_t *dm_free_for_all      = Cvar_Get("dm_free_for_all", "1", CVAR_ARCHIVE);
    static cvar_t *dm_objective_match   = Cvar_Get("dm_objective_match", "1", CVAR_ARCHIVE);
    static cvar_t *dm_round_based_match = Cvar_Get("dm_round_based_match", "1", CVAR_ARCHIVE);
    static cvar_t *dm_team_match        = Cvar_Get("dm_team_match", "1", CVAR_ARCHIVE);
    static cvar_t *dm_tow_match         = Cvar_Get("dm_tow_match", "1", CVAR_ARCHIVE);
    static cvar_t *dm_liberation_match  = Cvar_Get("dm_liberation_match", "1", CVAR_ARCHIVE);
    static cvar_t *dm_run_fast          = Cvar_Get("dm_run_fast", "1", CVAR_ARCHIVE);
    static cvar_t *dm_run_normal        = Cvar_Get("dm_run_normal", "1", CVAR_ARCHIVE);
    static cvar_t *dm_omit_spearhead    = Cvar_Get("dm_omit_spearhead", "0", CVAR_ARCHIVE);

    iServerType    = ((FAKKServerListInstance *)instance)->iServerType;
    uiServerList   = ((FAKKServerListInstance *)instance)->serverList;
    if (uiServerList->m_hzm && serverlist != uiServerList->m_serverList[0] && serverlist != uiServerList->m_serverList[1]) {
        return;     // [HZM mpui] a retired list (tab switched while it was querying)
    }
    pNewServerItem = NULL;
    server         = (GServer)param1;

    // Changed in OPM
    //  Instead of calling Cvar_Set() for each list
    //  RefreshStatus() is called to combine results of all lists

    if (param2) {
        if (msg == LIST_PROGRESS && param2 == (void *)-1) {
            iRealIP = inet_addr(ServerGetAddress(server));
            ServerGetIntValue(server, "hostport", PORT_SERVER);
            iGameSpyPort = ServerGetQueryPort(server);

            if (uiServerList->m_hzm) {
                pNewServerItem = uiServerList->HzmFind(iRealIP, iGameSpyPort);
                if (pNewServerItem) {
                    pNewServerItem->SetQueryFailed(true);
                    uiServerList->HzmRefilter();
                }
                return;
            }

            for (i = 1; i <= uiServerList->getNumItems(); i++) {
                pNewServerItem = static_cast<FAKKServerListItem *>(uiServerList->GetItem(i));
                if (pNewServerItem->m_uiRealIP == iRealIP && pNewServerItem->m_iGameSpyPort == iGameSpyPort) {
                    break;
                }
            }

            if (i <= uiServerList->getNumItems() && pNewServerItem) {
                pNewServerItem->SetQueryFailed(true);
            }

            return;
        }

        // Removed in OPM
        //Cvar_Set("dm_serverstatusbar", va("%i", (int)(uintptr_t)param2));
        // Fixed in OPM
        //  As both lists are combined, show the correct percentage
        // Removed in OPM
        //Cvar_Set("dm_serverstatusbar", va("%i", 100 * m_iServerQueryCount / m_iServerTotalCount));
    }

    if (msg == LIST_PROGRESS) {
        const char *pszHostName;
        bool        bDiffVersion;
        bool        bIsDemo;
        str         sServerName;
        str         sPlayers;
        const char *pszGameVer;
        const char *pszGameVerNumber;
        float       fGameVer;

        pszHostName      = ServerGetStringValue(server, "hostname", "(NONE)");
        bDiffVersion     = false;
        bIsDemo          = false;
        pszGameVer       = ServerGetStringValue(server, "gamever", "1.00");
        pszGameVerNumber = pszGameVer;

        if (pszGameVerNumber[0] == 'd') {
            // demo server
            pszGameVerNumber++;
            bIsDemo = true;
        }

        fGameVer = atof(pszGameVerNumber);

        if (com_target_game->integer >= target_game_e::TG_MOHTT) {
            if (iServerType == target_game_e::TG_MOHTT) {
                //if (fabs(fGameVer - com_target_version->value) > 0.1f) {
                //    bDiffVersion = true;
                //}
                if (fabs(fGameVer) < 2.3f) {
                    bDiffVersion = true;
                }
            } else {
                //if (fabs(fGameVer - com_target_version->value) > 0.3f) {
                //    bDiffVersion = true;
                //}
                if (fabs(fGameVer) < 2.1f) {
                    bDiffVersion = true;
                }
            }
        } else {
            if (fabs(fGameVer - com_target_shortversion->value) > 0.1f) {
                bDiffVersion = true;
            }
        }
        // always show the version
        if (!bIsDemo) {
            sServerName = va(" (%s) %s", pszGameVerNumber, pszHostName);
        } else {
            sServerName = va(" (d%s) %s", pszGameVerNumber, pszHostName);
        }

        iRealIP      = inet_addr(ServerGetAddress(server));
        iPort        = ServerGetIntValue(server, "hostport", PORT_SERVER);
        iGameSpyPort = ServerGetQueryPort(server);
        sAddress     = va("%s:%i", ServerGetAddress(server), iPort);
        sPlayers = va("%d/%d", ServerGetIntValue(server, "numplayers", 0), ServerGetIntValue(server, "maxplayers", 0));

        if (uiServerList->m_hzm) {
            pNewServerItem = uiServerList->HzmFind(iRealIP, iGameSpyPort);
            if (!pNewServerItem) {
                pNewServerItem                 = new FAKKServerListItem(uiServerList, "?", sAddress, "?", "?/?", "?", "?", "?");
                pNewServerItem->m_sIP          = ServerGetAddress(server);
                pNewServerItem->m_uiRealIP     = iRealIP;
                pNewServerItem->m_iGameSpyPort = iGameSpyPort;
                uiServerList->m_hzmPool.AddObject(pNewServerItem);
            }
        } else {
        for (i = 1; i <= uiServerList->getNumItems(); i++) {
            pNewServerItem = static_cast<FAKKServerListItem *>(uiServerList->GetItem(i));
            if (pNewServerItem->m_uiRealIP == iRealIP && pNewServerItem->m_iGameSpyPort == iGameSpyPort) {
                break;
            }
        }

        if (i > uiServerList->getNumItems() || !pNewServerItem) {
            pNewServerItem             = new FAKKServerListItem(uiServerList, "?", sAddress, "?", "?/?", "?", "?", "?");
            pNewServerItem->m_sIP      = ServerGetAddress(server);
            pNewServerItem->m_uiRealIP = iRealIP;
            pNewServerItem->m_iGameSpyPort = iGameSpyPort;

            uiServerList->AddItem(pNewServerItem);
        }
        }

        uiServerList->m_iTotalNumPlayers -= pNewServerItem->GetNumPlayers();

        pNewServerItem->m_iPort = iPort;

        pNewServerItem->setListItemString(0, sServerName);
        pNewServerItem->setListItemString(1, sAddress);
        pNewServerItem->setListItemString(2, va("%d", ServerGetPing(server)));
        pNewServerItem->setListItemString(3, sPlayers.c_str());
        pNewServerItem->setListItemString(4, ServerGetStringValue(server, "gametype", "(NONE)"));
        pNewServerItem->setListItemString(5, ServerGetStringValue(server, "mapname", "(NONE)"));
        pNewServerItem->SetListItemVersion(pszGameVer);
        pNewServerItem->SetDifferentVersion(bDiffVersion);
        pNewServerItem->SetQueried(true);
        pNewServerItem->SetNumPlayers(ServerGetIntValue(server, "numplayers", 0));
        uiServerList->m_iTotalNumPlayers += pNewServerItem->GetNumPlayers();
        // Removed in OPM
        //Cvar_Set("dm_servercount", va("%d/%d", m_iServerQueryCount, m_iServerTotalCount));

        if (uiServerList->m_hzm) {
            const char *gt = ServerGetStringValue(server, "gametype", "");
            pNewServerItem->m_hzmRawName = pszHostName;
            pNewServerItem->m_hzmRawMap  = ServerGetStringValue(server, "mapname", "");
            pNewServerItem->m_hzmMax     = ServerGetIntValue(server, "maxplayers", 0);
            pNewServerItem->m_hzmCoop    = Q_stristr(gt, "coop") != NULL || Q_stristr(gt, "co-op") != NULL;
            pNewServerItem->m_hzmSH      = com_target_game->integer >= target_game_e::TG_MOHTT && iServerType == target_game_e::TG_MOHTA;
            pNewServerItem->setListItemString(0, HzmCleanName(pszHostName));
            pNewServerItem->setListItemString(4, pNewServerItem->m_hzmCoop ? str("Co-op") : HzmModeName(gt));
            pNewServerItem->setListItemString(5, HzmBrowserMap(pNewServerItem->m_hzmRawMap.c_str()));
            pNewServerItem->SetFavorite(HzmIsFav(pNewServerItem->m_sIP, iGameSpyPort));
            uiServerList->m_iServerQueryCount = uiServerList->m_hzmPool.NumObjects();
            uiServerList->HzmRefilter();
        } else {
        uiServerList->SortByLastSortColumn();

        uiServerList->m_iServerQueryCount = uiServerList->getNumItems();
        }
    } else if (msg == LIST_STATECHANGED) {
        switch (ServerListState(serverlist)) {
        case GServerListState::sl_idle:
            if (com_target_game->integer >= target_game_e::TG_MOHTT) {
                if (iServerType == target_game_e::TG_MOHTT) {
                    uiServerList->m_bDoneUpdating[0] = true;
                } else if (iServerType == target_game_e::TG_MOHTA || dm_omit_spearhead->integer) {
                    uiServerList->m_bDoneUpdating[1] = true;
                }
            } else {
                uiServerList->m_bDoneUpdating[0] = true;
                uiServerList->m_bDoneUpdating[1] = true;
            }

            if (uiServerList->m_bDoneUpdating[0] && uiServerList->m_bDoneUpdating[1]) {
                // Removed in OPM
                //Cvar_Set("dm_serverstatus", "Done Updating.");
                //Cvar_Set("dm_serverstatusbar", "0");
                //Cvar_Set("dm_servercount", va("%d", uiServerList->getNumItems()));

                uiServerList->m_bUpdatingList = false;
                if (uiServerList->m_hzm) {
                    uiServerList->HzmRefilter();
                } else {
                uiServerList->SortByLastSortColumn();
                }
            }
            break;
        case GServerListState::sl_listxfer:
            // Removed in OPM
            //Cvar_Set("dm_serverstatus", "Getting List.");

            if (com_target_game->integer >= target_game_e::TG_MOHTT) {
                if (iServerType == target_game_e::TG_MOHTT) {
                    uiServerList->m_bGettingList[0] = true;
                }
                if (iServerType == target_game_e::TG_MOHTA) {
                    uiServerList->m_bGettingList[1] = true;
                }
            } else {
                uiServerList->m_bGettingList[0] = true;
                uiServerList->m_bGettingList[1] = false;
            }
            uiServerList->m_bUpdatingList = true;
            return;
        case GServerListState::sl_lanlist:
            // Removed in OPM
            //Cvar_Set("dm_serverstatus", "Searching LAN.");

            uiServerList->m_bUpdatingList = true;
            break;
        case GServerListState::sl_querying:
            // Removed in OPM
            //Cvar_Set("dm_serverstatus", "Querying Servers.");

            uiServerList->m_bUpdatingList = true;
            break;
        default:
            break;
        }

        //if (!uiServerList->m_bGettingList[0] && !uiServerList->m_bGettingList[1]) {
        //    return;
        //}

        //
        // Rebuild the number of servers
        //

        uiServerList->m_iServerTotalCount = 0;
        for (i = 0; i < ARRAY_LEN(uiServerList->m_serverList); i++) {
            if (uiServerList->m_bGettingList[i] && uiServerList->m_serverList[i]) {
                uiServerList->m_iServerTotalCount += ServerListCount(uiServerList->m_serverList[i]);
            }
        }

        // Removed in 2.0
        //  Only add entries for servers that are queried successfully
        //  it avoids unnecessary entries
#if 0
        for (j = 0; j < ServerListCount(serverlist); j++) {
            GServer arrayServer = ServerListGetServer(serverlist, j);
        
            iRealIP = inet_addr(ServerGetAddress(arrayServer));
            iGameSpyPort = ServerGetQueryPort(arrayServer);

            for (i = 1; i <= uiServerList->getNumItems(); i++) {
                pNewServerItem = static_cast<FAKKServerListItem*>(uiServerList->GetItem(i));
                if (pNewServerItem->m_uiRealIP == iRealIP && pNewServerItem->m_iGameSpyPort == iGameSpyPort) {
                    break;
                }
            }

            if (i <= uiServerList->getNumItems() && pNewServerItem) {
                continue;
            }

            pNewServerItem = new FAKKServerListItem(uiServerList, "?", sAddress, "?", "?/?", "?", "?", "?");
            pNewServerItem->m_sIP = ServerGetAddress(arrayServer);
            pNewServerItem->m_uiRealIP = iRealIP;
            pNewServerItem->m_iPort = PORT_SERVER;
            pNewServerItem->m_iGameSpyPort = iGameSpyPort;
            pNewServerItem->SetDifferentVersion(false);
            pNewServerItem->SetQueried(false);

            uiServerList->AddItem(pNewServerItem);
        }
#endif

        /*
        for (i = 1; i <= uiServerList->getNumItems(); i++)
        {
            pNewServerItem = static_cast<FAKKServerListItem*>(uiServerList->GetItem(i));

            if (!pNewServerItem->IsFavorite())
            {
                for (j = 0; j < ServerListCount(serverlist); j++) {
                    GServer arrayServer = ServerListGetServer(serverlist, j);

                    iRealIP = inet_addr(ServerGetAddress(arrayServer));
                    iGameSpyPort = ServerGetQueryPort(arrayServer);

                    if (pNewServerItem->m_uiRealIP == iRealIP && pNewServerItem->m_iGameSpyPort == iGameSpyPort) {
                        break;
                    }
                }

                if (j == ServerListCount(serverlist)) {
                    uiServerList->DeleteItem(j);
                    j--;
                }
            }
        }
        */
    }

    // Changed in OPM
    uiServerList->RefreshStatus();
}

void UIFAKKServerList::RefreshStatus()
{
    bool doneUpdating;
    int  i;

    Cvar_Set("dm_servercount", va("%d", getNumItems()));
    Cvar_Set("dm_playercount", va("%d", m_iTotalNumPlayers));
    if (m_iServerTotalCount) {
        Cvar_Set("dm_serverstatusbar", va("%i", 100 * m_iServerQueryCount / m_iServerTotalCount));
    }

    doneUpdating = true;

    for (i = 0; i < NUM_SERVERLISTS; i++) {
        if (!m_serverList[i]) {
            continue;
        }

        if (ServerListState(m_serverList[i]) != GServerListState::sl_idle || !m_bDoneUpdating[i]) {
            doneUpdating = false;
            break;
        }
    }

    for (i = 0; i < NUM_SERVERLISTS; i++) {
        if (!m_serverList[i]) {
            continue;
        }

        switch (ServerListState(m_serverList[i])) {
        case GServerListState::sl_idle:
            if (doneUpdating) {
                Cvar_Set("dm_serverstatus", "Done Updating.");
                Cvar_Set("dm_serverstatusbar", "0");
            } else {
                Cvar_Set("dm_serverstatus", "Querying Servers.");
            }
            break;
        case GServerListState::sl_listxfer:
            Cvar_Set("dm_serverstatus", "Getting List.");
            break;
        case GServerListState::sl_lanlist:
            Cvar_Set("dm_serverstatus", "Searching LAN.");
            Cvar_Set("dm_servercount", va("%d/%d", m_iServerQueryCount, m_iServerTotalCount));
            return;
        case GServerListState::sl_querying:
            Cvar_Set("dm_serverstatus", "Querying Servers.");
            Cvar_Set("dm_servercount", va("%d/%d", m_iServerQueryCount, m_iServerTotalCount));
            return;
        default:
            break;
        }
    }
}

// =====================================================================================================================
// [HZM mpui] the field-office server browser
// =====================================================================================================================
void UIFAKKServerList::HzmBrowser(Event *ev)
{
    m_hzm = true;
    setHeaderFont("handle-16");
    m_hzmFilterSig = HzmFilterSig();
    UpdateUIElement();
    if (m_vertscroll) {
        m_vertscroll->setPaper(true);
    }
}

FAKKServerListItem *UIFAKKServerList::HzmFind(unsigned int ip, int qport) const
{
    for (int i = 1; i <= m_hzmPool.NumObjects(); i++) {
        FAKKServerListItem *it = m_hzmPool.ObjectAt(i);
        if (it->m_uiRealIP == ip && it->m_iGameSpyPort == qport) {
            return it;
        }
    }
    return NULL;
}

int UIFAKKServerList::HzmFilterSig(void) const
{
    // a cheap signature of every filter input; any change re-filters
    unsigned h = 2166136261u;
    const char *cv[] = {"ui_sbHideFull", "ui_sbHideEmpty", "ui_sbCoopOnly", "ui_sbSearch", "ui_sbMaxPing", "ui_sbFavs"};
    for (int i = 0; i < 6; i++) {
        for (const char *p = Cvar_VariableString(cv[i]); *p; p++) {
            h = (h ^ (unsigned char)*p) * 16777619u;
        }
        h = (h ^ 0xff) * 16777619u;
    }
    return (int)h;
}

bool UIFAKKServerList::HzmPass(const FAKKServerListItem *it) const
{
    if (m_hzmTab == 2 && !it->IsFavorite()) {
        return false;
    }
    if (!it->IsQueried()) {
        return m_hzmTab == 2;        // a favourite still being asked shows as a pending row
    }
    if (Cvar_VariableIntegerValue("ui_sbHideFull") && it->m_hzmMax > 0 && it->GetNumPlayers() >= it->m_hzmMax) {
        return false;
    }
    if (Cvar_VariableIntegerValue("ui_sbHideEmpty") && it->GetNumPlayers() <= 0) {
        return false;
    }
    if (Cvar_VariableIntegerValue("ui_sbCoopOnly") && !it->m_hzmCoop) {
        return false;
    }
    const int maxPing = Cvar_VariableIntegerValue("ui_sbMaxPing");
    if (maxPing > 0 && atoi(it->getListItemString(2)) > maxPing) {
        return false;
    }
    const char *q = Cvar_VariableString("ui_sbSearch");
    if (q && *q) {
        if (!Q_stristr(it->getListItemString(0).c_str(), q) && !Q_stristr(it->getListItemString(5).c_str(), q)
            && !Q_stristr(it->m_hzmRawMap.c_str(), q) && !Q_stristr(it->getListItemString(4).c_str(), q)) {
            return false;
        }
    }
    return true;
}

void UIFAKKServerList::HzmRefilter(void)
{
    UIListCtrlItem *sel   = getCurrentItem() > 0 ? GetItem(getCurrentItem()) : NULL;
    int             top   = m_vertscroll ? m_vertscroll->getTopItem() : 0;
    int             shown = 0, players = 0;

    m_itemlist.ClearObjectList();
    for (int i = 1; i <= m_hzmPool.NumObjects(); i++) {
        FAKKServerListItem *it = m_hzmPool.ObjectAt(i);
        if (HzmPass(it)) {
            m_itemlist.AddObject(it);
            shown++;
            players += it->GetNumPlayers();
        }
    }
    if (m_vertscroll) {
        m_vertscroll->setNumItems(m_itemlist.NumObjects());
    }
    SortByLastSortColumn();
    m_currentItem = sel ? FindItem(sel) : 0;
    if (m_vertscroll) {
        const int maxTop = m_itemlist.NumObjects() - m_vertscroll->getPageHeight();
        m_vertscroll->setTopItem(top > maxTop ? (maxTop > 0 ? maxTop : 0) : top);
    }

    static const char *tabName[] = {"INTERNET", "LAN", "FAVOURITES"};
    Cvar_Set("ui_sbCount", va("%d", shown));
    Cvar_Set("ui_sbStatus",
             va("%s  -  %d server%s listed, %d soldier%s in the field%s", tabName[m_hzmTab < 0 || m_hzmTab > 2 ? 0 : m_hzmTab], shown,
                shown == 1 ? "" : "s", players, players == 1 ? "" : "s",
                m_hzmPool.NumObjects() > shown ? va("  (%d hidden by filters)", m_hzmPool.NumObjects() - shown) : ""));
    Cvar_Set("ui_sbEmpty", shown ? "0" : "1");
    HzmPublishSel();
}

void UIFAKKServerList::HzmPublishSel(void)
{
    if (getCurrentItem() <= 0) {
        if (m_hzmPublished != 0) {
            Cvar_Set("ui_sbSelName", "No server selected");
            Cvar_Set("ui_sbSelMap", "");
            Cvar_Set("ui_sbSelInfo", "Pick a row, then JOIN - or double-click it.");
            Cvar_Set("ui_sbHasSel", "0");
            Cvar_Set("ui_sbSelFav", "0");
            m_hzmPublished = 0;
        }
        return;
    }
    const FAKKServerListItem *it = static_cast<const FAKKServerListItem *>(GetItem(getCurrentItem()));
    Cvar_Set("ui_sbSelName", it->getListItemString(0).c_str());
    Cvar_Set("ui_sbSelMap", va("%s  (%s)", it->getListItemString(5).c_str(), it->m_hzmRawMap.c_str()));
    Cvar_Set("ui_sbSelInfo",
             va("%s  -  %d / %d players  -  ping %s  -  %s%s", it->getListItemString(4).c_str(), it->GetNumPlayers(), it->m_hzmMax,
                it->getListItemString(2).c_str(), it->getListItemString(1).c_str(),
                it->IsDifferentVersion() ? va("  -  version %s", it->GetListItemVersion().c_str()) : ""));
    Cvar_Set("ui_sbHasSel", "1");
    Cvar_Set("ui_sbSelFav", it->IsFavorite() ? "1" : "0");
    m_hzmPublished = 1;
}

void UIFAKKServerList::HzmClear(void)
{
    m_itemlist.ClearObjectList();
    m_currentItem = 0;
    if (m_vertscroll) {
        m_vertscroll->setNumItems(0);
        m_vertscroll->setTopItem(0);
    }
    for (int i = 1; i <= m_hzmPool.NumObjects(); i++) {
        delete m_hzmPool.ObjectAt(i);
    }
    m_hzmPool.ClearObjectList();
    m_iTotalNumPlayers  = 0;
    m_iServerQueryCount = 0;
    m_hzmPublished      = -1;
}

void UIFAKKServerList::HzmStart(int tab)
{
    m_hzmTab = tab < 0 || tab > 2 ? 0 : tab;
    Cvar_Set("ui_sbTab", va("%d", m_hzmTab));
    HzmClear();

    // [HZM mpui] favourites re-use the idle internet lists: asking (ServerListAuxUpdate) on a FRESH list crashed the client in the
    // harness film runs; on the lists an internet refresh made it is the proven path.
    if (m_hzmTab == 0) {
        RefreshServerList(NULL);
    } else if (m_hzmTab == 1) {
        // the engine's own LAN scan (the retail LAN menu's source: getinfo broadcast on the server ports -> cls.localServers).
        // The gamespy LAN listing never listed anything on a fresh list (see CreateServerListLANSocket) and is not used.
        m_hzmLanStart = uid.time;
        Cbuf_AddText("localservers\n");
        m_bUpdatingList = true;
        m_hzmFilterSig  = HzmFilterSig();
        HzmRefilter();
        return;
    } else if (m_hzmTab == 99) {
        if (!m_serverList[0]) {
            NewServerList();
        }
        if (m_serverList[0]) {
            ServerListClear(m_serverList[0]);
        }
        if (m_serverList[1]) {
            ServerListClear(m_serverList[1]);
        }
        m_bDoneUpdating[0] = m_bDoneUpdating[1] = false;
        // one sweep over both stock port ranges (12201-12233 holds the default 12203 game / 12300 query layout's neighbours,
        // 12300-12316 the classic query ports)
        ServerListLANUpdate(m_serverList[0], true, 12201, 12316, 1);
    } else {
        if (!m_serverList[0]) {
            NewServerList();
        }
        if (m_serverList[0]) {
            ServerListClear(m_serverList[0]);
            const char *favs = Cvar_VariableString("ui_sbFavs");
            char        buf[1024];
            Q_strncpyz(buf, favs, sizeof(buf));
            int n = 0;
            for (char *tok = strtok(buf, " "); tok; tok = strtok(NULL, " ")) {
                // ip:queryport[:sh]
                char *colon = strchr(tok, ':');
                if (!colon) {
                    continue;
                }
                *colon = 0;
                const int  qport = atoi(colon + 1);
                const bool sh    = strstr(colon + 1, ":sh") != NULL;
                // a placeholder row so the favourite shows (pending) before it answers
                FAKKServerListItem *it = new FAKKServerListItem(this, va("%s:%d", tok, qport), va("%s:%d", tok, qport), "?", "?/?", "?", "?", "?");
                it->m_sIP          = tok;
                it->m_uiRealIP     = inet_addr(tok);
                it->m_iGameSpyPort = qport;
                it->SetFavorite(true);
                m_hzmPool.AddObject(it);
                it->m_hzmSH        = sh;
                ServerListAuxUpdate(sh && m_serverList[1] ? m_serverList[1] : m_serverList[0], tok, qport, true, GQueryType::qt_status);
                n++;
            }
            if (!n) {
                Cvar_Set("dm_serverstatus", "No favourites yet: pick a server and press FAVOURITE.");
            }
        }
    }
    m_bUpdatingList = true;
    m_hzmFilterSig  = HzmFilterSig();
    HzmRefilter();
}

void UIFAKKServerList::HzmTabEv(Event *ev)
{
    const int tab = ev->NumArgs() >= 1 ? ev->GetInteger(1) : 0;
    // a running query is halted; Draw thinks it until it is idle and then starts the tab (see the note in Draw).
    bool busy = false;
    for (int k = 0; k < NUM_SERVERLISTS; k++) {
        if (m_serverList[k] && ServerListState(m_serverList[k]) != GServerListState::sl_idle) {
            ServerListHalt(m_serverList[k]);
            busy = true;
        }
    }
    Cvar_Set("ui_sbTab", va("%d", tab));
    m_bHasList = true;
    if (busy) {
        m_hzmPendingTab  = tab;
        HzmClear();
        HzmRefilter();
    } else {
        m_hzmPendingTab = -1;
        HzmStart(tab);
    }
}

void UIFAKKServerList::HzmRefreshEv(Event *ev)
{
    Event e(EV_FAKKServerList_HzmTab);
    e.AddInteger(m_hzmTab);
    HzmTabEv(&e);
}

void UIFAKKServerList::HzmFavEv(Event *ev)
{
    if (getCurrentItem() <= 0) {
        return;
    }
    FAKKServerListItem *it   = static_cast<FAKKServerListItem *>(GetItem(getCurrentItem()));
    str                 key  = va("%s:%d", it->m_sIP.c_str(), it->m_iGameSpyPort);
    str                 full = va("%s:%d%s", it->m_sIP.c_str(), it->m_iGameSpyPort, it->m_hzmSH ? ":sh" : "");
    str                 favs = Cvar_VariableString("ui_sbFavs");
    str                 out;
    char                buf[1024];
    bool                had = false;

    Q_strncpyz(buf, favs.c_str(), sizeof(buf));
    for (char *tok = strtok(buf, " "); tok; tok = strtok(NULL, " ")) {
        if (!strncmp(tok, key.c_str(), key.length()) && (tok[key.length()] == 0 || tok[key.length()] == ':')) {
            had = true;
            continue;
        }
        if (out.length()) {
            out += " ";
        }
        out += tok;
    }
    if (!had) {
        if (out.length()) {
            out += " ";
        }
        out += full;
    }
    Cvar_Set("ui_sbFavs", out.c_str());
    it->SetFavorite(!had);
    HzmRefilter();
}

void UIFAKKServerList::HzmSortEv(Event *ev)
{
    m_hzmRev = ev->NumArgs() >= 2 && ev->GetInteger(2) != 0;
    SortByColumn(ev->GetInteger(1));
    m_hzmFilterSig = 0;   // re-publish on the next draw
}

void UIFAKKServerList::HzmDrawHeader(void)
{
    // an olive-drab tab strip with stencilled column names; the sorted column is underlined
    UIFont *pFont = m_headerfont ? m_headerfont : m_font;
    const int height = getHeaderHeight();
    int       atleft = 0;

    pFont->setColor(UColor(0.95f, 0.90f, 0.74f, 1.0f));
    for (int i = 1; i <= m_columnlist.NumObjects(); i++) {
        const columndef_t& column = m_columnlist.ObjectAt(i);
        DrawBox(UIRect2D(atleft, 0, column.width, height), UColor(0.25f, 0.26f, 0.17f, 1.0f), m_local_alpha);
        DrawBox(UIRect2D(atleft + column.width - 1.0f, 2.0f, 1.0f, height - 4.0f), UColor(0.47f, 0.47f, 0.33f, 1.0f), m_local_alpha);
        if (column.name == m_iLastSortColumn) {
            DrawBox(UIRect2D(atleft + 3.0f, height - 3.0f * getVirtualScale()[1], column.width - 7.0f, 2.0f * getVirtualScale()[1]),
                    UColor(0.86f, 0.70f, 0.30f, 1.0f), m_local_alpha);
        }
        pFont->Print(atleft / getVirtualScale()[0] + 5.0f, 2.0f, column.title.c_str(), -1, getVirtualScale());
        atleft += column.width;
    }
    if (m_frame.size.width > atleft) {
        DrawBox(UIRect2D(atleft, 0, m_frame.size.width - atleft, height), UColor(0.25f, 0.26f, 0.17f, 1.0f), m_local_alpha);
    }
    // the empty sheet under the last row
    if (!m_itemlist.NumObjects()) {
        m_font->setColor(UColor(0.40f, 0.35f, 0.27f, 1.0f));
        const char *msg = Cvar_VariableIntegerValue("ui_sbBusy") ? "Listening for servers..." : "No servers match. Refresh, or loosen the filters.";
        m_font->Print(8.0f, height / getVirtualScale()[1] + 10.0f, msg, -1, getVirtualScale());
    }
}

// [HZM mpui] the LAN tab: mirror cls.localServers (answers to `localservers`) into the pool
void UIFAKKServerList::HzmSyncLocal(void)
{
    cls.bNewLocalServerInfo = false;
    for (int i = 0; i < cls.numlocalservers; i++) {
        const serverInfo_t *si   = &cls.localServers[i];
        const str           addr = NET_AdrToStringwPort(si->adr);
        FAKKServerListItem *it   = NULL;
        for (int k = 1; k <= m_hzmPool.NumObjects(); k++) {
            if (!str::cmp(m_hzmPool.ObjectAt(k)->getListItemString(1), addr)) {
                it = m_hzmPool.ObjectAt(k);
                break;
            }
        }
        if (!it) {
            it                 = new FAKKServerListItem(this, "?", addr, "?", "?/?", "?", "?", "?");
            it->m_sIP          = NET_AdrToString(si->adr);
            it->m_uiRealIP     = inet_addr(it->m_sIP.c_str());
            it->m_iPort        = BigShort(si->adr.port);
            it->m_iGameSpyPort = it->m_iPort;      // the game port: a LAN favourite is re-asked there
            m_hzmPool.AddObject(it);
        }
        it->m_hzmRawName = si->hostName;
        it->m_hzmRawMap  = si->mapName;
        it->m_hzmMax     = si->maxClients;
        it->m_hzmCoop    = Q_stristr(si->gameTypeString, "coop") != NULL || Q_stristr(si->gameTypeString, "co-op") != NULL;
        it->setListItemString(0, HzmCleanName(si->hostName));
        it->setListItemString(2, va("%d", si->ping));
        it->setListItemString(3, va("%d/%d", si->clients, si->maxClients));
        it->setListItemString(4, it->m_hzmCoop ? str("Co-op") : HzmModeName(si->gameTypeString));
        it->setListItemString(5, HzmBrowserMap(si->mapName));
        it->SetNumPlayers(si->clients);
        it->SetQueried(true);
        it->SetFavorite(HzmIsFav(it->m_sIP, it->m_iGameSpyPort));
    }
    HzmRefilter();
}
