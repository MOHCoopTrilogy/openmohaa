/*
===========================================================================
HZM coop - the Film Room's demo list (ui/filmroom.urc: `resource HZMDemoList`, name "FilmList").

Every demos/*.dm_<protocol>, with what its .dmi says (cl_filmroom.cpp / sv_demo.c write one beside every
demo they make; an older demo shows its file name and size only). Selecting a row puts its picture on the
"FilmShot" label (demos/<name>.jpg, else the map's loading art) and fills ui_frTitle / ui_frLine1..4.

[bug-14585] The folder is read when the room opens, on `refresh` and after a rename or a delete; a filter works on what was
read. A .dmi is read again only when it changed. The pictures come from cl_filmpics.cpp, off the game's thread.

widgetcommand FilmList <cmd>:
  playdemo, renderdemo (F10's recipe: plays it straight into an AVI), removedemo (asks first),
  renamedemo (to ui_frNewName), refresh, filter <0 all | 1 recordings | 2 replays | 3 clips | 4 server>,
  replaylength <+1 | -1> (sv_replay / cl_replay: off, 30 s, 1, 2, 5 minutes - shown in ui_frReplayText)
===========================================================================
*/

#include "cl_ui.h"
#include "cl_uifilmroom.h"
#include "cl_filmpics.h"
#include "../qcommon/localization.h"

#include <string>
#include <unordered_map>
#include <vector>

#include <chrono>

// [bug-14585] measuring, for developers (0 = off, nothing is printed): `set ui_frStats <n>` prints a summary of the frames since the last change of <n> and starts again
static double FR_Now(void)
{
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
static struct {
    int    phase;
    int    frames, over33;
    double last, worst, sum;
    double openAt;
    int    openFrames;
} s_frs;
static cvar_t *ui_frStats;

static void FR_StatFrame(void)
{
    double now = FR_Now();

    if (!ui_frStats) {
        ui_frStats = Cvar_Get("ui_frStats", "0", 0);
    }
    if (ui_frStats->integer != s_frs.phase) {
        if (s_frs.phase) {
            int    pics;
            double ms, worst;

            FilmPics_Stats(&pics, &ms, &worst);
            Com_Printf("^~^~^ FRSTAT phase=%d frames=%d worst=%.1f avg=%.1f over33=%d pics=%d picms=%.1f picworst=%.1f\n",
                s_frs.phase, s_frs.frames, s_frs.worst, s_frs.frames ? s_frs.sum / s_frs.frames : 0.0, s_frs.over33,
                pics, ms, worst);
        }
        s_frs.phase  = ui_frStats->integer;
        s_frs.frames = s_frs.over33 = 0;
        s_frs.worst = s_frs.sum = 0;
        s_frs.last = 0;
    }
    if (!s_frs.phase) {
        s_frs.last = 0;
        return;
    }
    if (s_frs.last > 0) {
        double dt = now - s_frs.last;
        s_frs.frames++;
        s_frs.sum += dt;
        s_frs.worst  = dt > s_frs.worst ? dt : s_frs.worst;
        s_frs.over33 += dt > 33.4;
    }
    if (s_frs.openAt > 0 && ++s_frs.openFrames == 2) {
        Com_Printf("^~^~^ FRSTAT open_to_first_frame=%.1f\n", now - s_frs.openAt);
        s_frs.openAt = 0;
    }
    s_frs.last = now;
}

enum { FRC_TITLE, FRC_KIND, FRC_MAP, FRC_LENGTH, FRC_DATE, FRC_FILE, FRC_NUM };

class HZMDemoItem : public UIListCtrlItem
{
public:
    str strings[FRC_NUM];
    int kindGroup;
    int players;   // [v1.10.62] the grid's card: how many players the .dmi names
    int shot;      // its picture: 0 = not looked up yet, 1 = shotSrc says where, -1 = none
    str shotArt;
    filmPicSource_t shotSrc;

    int            getListItemValue(int which) const override { return atoi(strings[which]); }
    griditemtype_t getListItemType(int which) const override { return griditemtype_t::TYPE_STRING; }
    str            getListItemString(int which) const override;
    void           DrawListItem(int iColumn, const UIRect2D& drawRect, bool bSelected, UIFont *pFont) override {}
    qboolean       IsHeaderEntry() const override { return qfalse; }
};

str HZMDemoItem::getListItemString(int which) const
{
    char buf[64];

    switch (which) {
    case FRC_LENGTH:
        {
            int s = atoi(strings[FRC_LENGTH]);
            if (s <= 0) {
                return "-";
            }
            Com_sprintf(buf, sizeof(buf), "%d:%02d", s / 60, s % 60);
            return buf;
        }
    case FRC_DATE:
        {
            time_t     t  = (time_t)atol(strings[FRC_DATE]);
            struct tm *lt = t > 0 ? localtime(&t) : NULL;
            if (!lt) {
                return "-";
            }
            strftime(buf, sizeof(buf), "%d %b  %H:%M", lt);
            return buf;
        }
    default:
        return strings[which];
    }
}

// The letters keep their own proportions on a wide screen, as every label round this list does (uifont.cpp): drawn with
// the screen's sideways stretch they were a third too wide - the line over the cards was cut off, WHOLE MAP ran into the map
static float FR_TextScaleX(const float *vs)
{
    return vs[0] > vs[1] ? vs[1] : vs[0];
}

Event EV_HZMDemoList_Play("playdemo", EV_DEFAULT, NULL, NULL, "Play the selected demo");
Event EV_HZMDemoList_Render("renderdemo", EV_DEFAULT, NULL, NULL, "Render the selected demo to a video");
Event EV_HZMDemoList_Remove("removedemo", EV_DEFAULT, NULL, NULL, "Delete the selected demo (asks first)");
Event EV_HZMDemoList_Delete("deletedemo", EV_DEFAULT, NULL, NULL, "Delete the selected demo... for real");
Event EV_HZMDemoList_NoDelete("nodeletedemo", EV_DEFAULT, NULL, NULL, "Keep the selected demo");
Event EV_HZMDemoList_Rename("renamedemo", EV_DEFAULT, NULL, NULL, "Rename the selected demo to ui_frNewName");
Event EV_HZMDemoList_Refresh("refresh", EV_DEFAULT, NULL, NULL, "List the demos again");
Event EV_HZMDemoList_Filter("filter", EV_DEFAULT, "i", "kind", "0 all, 1 recordings, 2 replays, 3 clips, 4 server");
Event EV_HZMDemoList_Replay("replaylength", EV_DEFAULT, "i", "step", "+1 / -1 through off, 30 s, 1, 2, 5 minutes");
Event EV_HZMDemoList_Grid("grid", EV_DEFAULT, NULL, NULL, "Picture cards / a list (ui_frGrid)");

CLASS_DECLARATION(UIListCtrl, UIHZMDemoList, NULL) {
    {&EV_UIListBase_ItemSelected,      &UIHZMDemoList::SelectDemo  },
    {&EV_UIListBase_ItemDoubleClicked, &UIHZMDemoList::PlayDemo    },
    {&EV_HZMDemoList_Play,             &UIHZMDemoList::PlayDemo    },
    {&EV_HZMDemoList_Render,           &UIHZMDemoList::RenderDemo  },
    {&EV_HZMDemoList_Remove,           &UIHZMDemoList::RemoveDemo  },
    {&EV_HZMDemoList_Delete,           &UIHZMDemoList::DeleteDemo  },
    {&EV_HZMDemoList_NoDelete,         &UIHZMDemoList::NoDeleteDemo},
    {&EV_HZMDemoList_Rename,           &UIHZMDemoList::RenameDemo  },
    {&EV_HZMDemoList_Refresh,          &UIHZMDemoList::Refresh     },
    {&EV_HZMDemoList_Filter,           &UIHZMDemoList::Filter      },
    {&EV_HZMDemoList_Replay,           &UIHZMDemoList::ReplayLength},
    {&EV_HZMDemoList_Grid,             &UIHZMDemoList::GridToggle  },
    {&W_LeftMouseDown,                 &UIHZMDemoList::GridPressed },
    {NULL,                             NULL                        }
};

static const int s_replaySteps[] = {0, 30, 60, 120, 300};

static void FR_ReplayText(void)
{
    int s = Cvar_VariableIntegerValue("cl_replay");
    if (s <= 0) {
        Cvar_Set("ui_frReplayText", "OFF");
    } else if (s < 60) {
        Cvar_Set("ui_frReplayText", va("%d SEC", s));
    } else {
        Cvar_Set("ui_frReplayText", va("%d MIN", s / 60));
    }
}

UIHZMDemoList::UIHZMDemoList()
{
    Connect(this, EV_UIListBase_ItemDoubleClicked, EV_UIListBase_ItemDoubleClicked);
    Connect(this, EV_UIListBase_ItemSelected, EV_UIListBase_ItemSelected);
    AllowActivate(true);
    m_bRemovePending = false;
    setHeaderFont("verdana-12");
}

UIHZMDemoList::~UIHZMDemoList() {}

void UIHZMDemoList::UpdateUIElement(void)
{
    float width;

    s_frs.openAt     = FR_Now();
    s_frs.openFrames = 0;
    setFont("verdana-12"); // the urc's font line is not applied to list rows
    RemoveAllColumns();
    // a column is as wide as its longest text; the names and the maps share what is left (nothing to spare on 4:3)
    {
        const float *vs = getVirtualScale();
        const float  k  = FR_TextScaleX(vs) / vs[0];
        const float  dateW = k > 0.9f ? 0.18f : 0.34f * k; // 4:3 has room for the day only (DrawList)
        const float  mapW = k > 0.9f ? 0.15f : 0.12f;

        width = getClientFrame().size.width - 16.0f * vs[0]; // the scrollbar
        AddColumn("FILM", FRC_TITLE, width * (1.0f - 0.445f * k - dateW - mapW), false, false);
        AddColumn("TYPE", FRC_KIND, width * 0.28f * k, false, false);
        AddColumn("MAP", FRC_MAP, width * mapW, false, false);
        AddColumn("TIME", FRC_LENGTH, width * 0.165f * k, true, true);
        AddColumn("DATE", FRC_DATE, width * dateW, true, true);
    }
    uWinMan.ActivateControl(this);
    FR_ReplayText();
    SetupFiles();
}

static const char *FR_KindLabel(const char *kind, int *group)
{
    if (!Q_stricmp(kind, "full")) {
        *group = 1;
        return "WHOLE MAP";
    }
    if (!Q_stricmp(kind, "client")) {
        *group = 1;
        return "MY VIEW";
    }
    if (!Q_stricmp(kind, "replay")) {
        *group = 2;
        return "REPLAY";
    }
    if (!Q_stricmp(kind, "clip")) {
        *group = 3;
        return "CLIP";
    }
    if (!Q_stricmp(kind, "auto") || !Q_stricmp(kind, "server")) {
        *group = 4;
        return "SERVER";
    }
    if (!Q_stricmp(kind, "old")) { // [bug-14707] FR_ScanFiles
        *group = 1;
        return "TOO OLD";
    }
    if (!Q_stricmp(kind, "newer")) {
        *group = 1;
        return "TOO NEW";
    }
    *group = 1;
    return "DEMO";
}

/*
[bug-14585] What the last look into demos/ found. Sizes and times come from the folder itself (FS_ListFileStats), not from
opening every demo; a .dmi whose size and time are the same as before is not read again. demos/thumbs/index keeps what the .dmi
files said for the next start of the game: "<size> <time> <length of the text> <name>\n<text>\n" for each. It may be deleted.
*/
typedef struct {
    std::string name;
    std::string info; // the .dmi
    long long   bytes;
    long long   dmiSize, dmiTime; // size -1 = it has none: the time stands for the recording's own size then
} frEntry_t;

static std::vector<frEntry_t> s_entries;
static long long              s_totalBytes;

#define FR_INDEX "demos/thumbs/index"

static void FR_LoadIndex(std::unordered_map<std::string, frEntry_t>& into)
{
    char *buf = NULL;
    long  len = FS_ReadFileEx(FR_INDEX, (void **)&buf, qtrue);
    char *p, *end;

    if (!buf) {
        return;
    }
    p   = buf;
    end = buf + (len > 0 ? len : 0);
    while (p < end) {
        frEntry_t e;
        int       n = 0, text = -1;
        char     *nl = (char *)memchr(p, '\n', end - p);

        if (!nl) {
            break;
        }
        *nl = 0;
        if (sscanf(p, "%lld %lld %d %n", &e.dmiSize, &e.dmiTime, &text, &n) != 3 || !n || text < 0 || text >= end - nl - 1) {
            break;
        }
        e.name  = p + n;
        e.info  = std::string(nl + 1, text);
        e.bytes = 0;
        p       = nl + 1 + text + 1;
        into[e.name] = e;
    }
    FS_FreeFile(buf);
}

static void FR_SaveIndex(void)
{
    std::string out;

    for (const frEntry_t& e : s_entries) {
        {
            out += va("%lld %lld %d ", e.dmiSize, e.dmiTime, (int)e.info.size());
            out += e.name + "\n" + e.info + "\n";
        }
    }
    FS_WriteFile(FR_INDEX, out.data(), (int)out.size());
}

typedef struct {
    long long size, time;
} frStat_t;

static std::string FR_Key(const char *name)
{
    std::string k = name;

#ifdef _WIN32
    for (char& c : k) {
        c = (char)tolower((unsigned char)c);
    }
#endif
    return k;
}

static void FR_Found(const char *name, long long size, long long mtime, void *ctx)
{
    ((std::unordered_map<std::string, frStat_t> *)ctx)->insert({FR_Key(name), {size, mtime}});
}

static void FR_ScanFiles(void)
{
    static bool                               indexRead;
    bool                                      changed = false;
    std::unordered_map<std::string, frStat_t> files;
    std::unordered_map<std::string, frEntry_t> old;
    char                                     **list;
    int                                        num, i;
    char                                       ext[16];

    for (frEntry_t& e : s_entries) {
        std::string key = e.name;
        old[key]        = std::move(e);
    }
    if (!indexRead) {
        indexRead = true;
        FR_LoadIndex(old);
    }
    FS_ListFileStats("demos", FR_Found, &files);
    s_entries.clear();
    s_totalBytes = 0;
    Com_sprintf(ext, sizeof(ext), ".dm_%d", com_protocol->integer);
    list = FS_ListFiles("demos", ext, qfalse, &num);
    s_entries.reserve(num);
    for (i = 0; i < num; i++) {
        frEntry_t e;
        char      base[MAX_QPATH];
        char     *dot;

        Q_strncpyz(base, list[i], sizeof(base));
        dot = strrchr(base, '.');
        if (dot) {
            *dot = 0;
        }
        e.name  = base;
        e.bytes = 0;
        auto onDisk = files.find(FR_Key(list[i]));
        if (onDisk != files.end()) {
            e.bytes = onDisk->second.size;
        } else {
            long len = FS_ReadFileEx(va("demos/%s", list[i]), NULL, qtrue); // in a pak
            e.bytes  = len > 0 ? len : 0;
        }
        s_totalBytes += e.bytes;
        e.dmiSize = e.dmiTime = -1;
        onDisk                = files.find(FR_Key(va("%s.dmi", base)));
        if (onDisk != files.end()) {
            e.dmiSize = onDisk->second.size;
            e.dmiTime = onDisk->second.time;
        } else {
            e.dmiTime = -1 - e.bytes;
        }
        auto was = old.find(e.name);
        if (was != old.end() && was->second.dmiSize == e.dmiSize && was->second.dmiTime == e.dmiTime) {
            e.info = was->second.info;
        } else {
            char *buf = NULL;
            char  info[1024];

            changed = true;
            if (FS_ReadFileEx(va("demos/%s.dmi", base), (void **)&buf, qtrue) > 0 && buf) {
                Q_strncpyz(info, buf, sizeof(info));
                e.info = info;
            }
            if (buf) {
                FS_FreeFile(buf);
            }
            if (e.info.empty()) {
                // [bug-14707] nothing says what it is: read its start, so a recording no build can play any more says so
                // before anyone tries. Once per file, the index remembers.
                frProbe_t can = CL_FR_ProbeDemo(va("demos/%s", list[i]), qfalse);
                e.info        = can == FRP_OLD ? "\\kind\\old" : can == FRP_NEWER ? "\\kind\\newer" : "";
            }
        }
        s_entries.push_back(std::move(e));
    }
    FS_FreeFileList(list);
    if (changed) {
        FR_SaveIndex();
    }
}

static const frEntry_t *FR_Entry(const char *name)
{
    for (const frEntry_t& e : s_entries) {
        if (!Q_stricmp(e.name.c_str(), name)) {
            return &e;
        }
    }
    return NULL;
}

void UIHZMDemoList::SetupFiles(void)
{
    double t0 = FR_Now();

    FR_ScanFiles();
    if (Cvar_VariableIntegerValue("ui_frStats")) {
        Com_Printf("^~^~^ FRSTAT scan=%.1f files=%d\n", FR_Now() - t0, (int)s_entries.size());
    }
    FillList();
}

// the rows of the picked filter, out of what the last look found
void UIHZMDemoList::FillList(void)
{
    int                    i, shown = 0, filter = Cvar_VariableIntegerValue("ui_frFilter"), num = (int)s_entries.size();
    double                 t0 = FR_Now();
    std::vector<HZMDemoItem *> gone;

    for (i = 1; i <= m_itemlist.NumObjects(); i++) {
        gone.push_back((HZMDemoItem *)m_itemlist.ObjectAt(i));
    }
    DeleteAllItems(); // empties the list, the rows themselves are ours
    for (HZMDemoItem *it : gone) {
        delete it;
    }
    for (const frEntry_t& e : s_entries) {
        HZMDemoItem *it = new HZMDemoItem;
        char         info[1024];
        const char  *maps;

        Q_strncpyz(info, e.info.c_str(), sizeof(info));
        it->strings[FRC_TITLE]  = e.name.c_str();
        it->strings[FRC_KIND]   = FR_KindLabel(Info_ValueForKey(info, "kind"), &it->kindGroup);
        maps                    = Info_ValueForKey(info, "maps");
        {
            char first[64];
            const char *sp = strchr(maps, ' ');
            Q_strncpyz(first, maps, sp ? Q_min((int)(sp - maps) + 1, (int)sizeof(first)) : (int)sizeof(first));
            it->strings[FRC_MAP] = sp ? va("%s +", first) : first;
        }
        it->strings[FRC_LENGTH] = info[0] ? Info_ValueForKey(info, "length") : "0";
        it->strings[FRC_DATE]   = info[0] ? Info_ValueForKey(info, "time") : "0";
        it->strings[FRC_FILE]   = e.name.c_str();
        it->shot                = 0;
        it->players             = 0;
        {
            // [v1.10.62] the grid's card: players named in the .dmi (comma separated)
            const char *pl = info[0] ? Info_ValueForKey(info, "players") : "";
            if (pl[0]) {
                it->players = 1;
                for (; *pl; pl++) {
                    it->players += *pl == ',';
                }
            }
        }
        if (filter > 0 && it->kindGroup != filter) {
            delete it;
            continue;
        }
        AddItem(it);
        shown++;
    }

    Cvar_Set(
        "ui_frCount",
        va("%d %s  /  %.0f MB on disk", num, num == 1 ? "FILM" : "FILMS", s_totalBytes / (1024.0 * 1024.0))
    );
    SortByColumn(FRC_DATE);
    if (shown) {
        TrySelectItem(1);
        SelectDemo(NULL);
    } else {
        ShowNothing();
    }
    if (Cvar_VariableIntegerValue("ui_frStats")) {
        Com_Printf("^~^~^ FRSTAT fill=%.1f files=%d\n", FR_Now() - t0, num);
    }
}

void UIHZMDemoList::ShowNothing(void)
{
    UIWidget *wid = findSibling("FilmShot");

    Cvar_Set("ui_frSel", "");
    Cvar_Set("ui_frTitle", "NO FILMS HERE YET");
    Cvar_Set("ui_frLine1", "F9 records while you play - hosting, it records the whole map.");
    Cvar_Set("ui_frLine2", "HOME saves what just happened (instant replay).");
    Cvar_Set("ui_frLine3", "Dedicated servers record every map on their own.");
    Cvar_Set("ui_frLine4", "");
    FilmPics_WantShot(NULL, 0);
    if (wid) {
        wid->setMaterial(uWinMan.RegisterShader("textures/mohmenu/filmroom/fr_nofilm.tga"));
    }
}

str UIHZMDemoList::SelectedFile(void)
{
    if (getCurrentItem() <= 0 || getCurrentItem() > getNumItems()) {
        return "";
    }
    return GetItem(getCurrentItem())->getListItemString(FRC_FILE);
}

static qboolean FR_Exists(const char *path)
{
    return FS_ReadFileEx(path, NULL, qtrue) > 0 ? qtrue : qfalse;
}

// where a row's picture comes from: its own, else the map's loading art, else none
static bool FR_ShotFor(HZMDemoItem *it)
{
    if (it->shot == 0) {
        const char *base = it->strings[FRC_FILE].c_str();
        char        map[64];
        char       *sp;
        long long   size = 0;

        Q_strncpyz(map, it->strings[FRC_MAP].c_str(), sizeof(map));
        sp = strchr(map, ' ');
        if (sp) {
            *sp = 0;
        }
        it->shot            = 1;
        it->shotArt         = "";
        it->shotSrc.stamp   = 0;
        it->shotSrc.osPath[0] = 0;
        if (FS_StatFile(va("demos/%s.jpg", base), &size, &it->shotSrc.stamp, it->shotSrc.osPath, sizeof(it->shotSrc.osPath)) && size > 0) {
        } else if (map[0] && FR_Exists(va("textures/mohmenu/dmloading/%s.jpg", map))) {
            it->shotArt = va("textures/mohmenu/dmloading/%s.jpg", map);
        } else if (map[0] && FR_Exists(va("ui/coop_tiles/%s.jpg", map))) {
            it->shotArt = va("ui/coop_tiles/%s.jpg", map);
        } else {
            it->shot = -1;
        }
    }
    it->shotSrc.demo = it->strings[FRC_FILE].c_str();
    it->shotSrc.art  = it->shotArt.c_str();
    return it->shot > 0;
}

// the details' screen follows the picked row: the picture is asked for every frame until it is in, and until then the last one
// stays up (nothing on the first)
void UIHZMDemoList::UpdateShot(void)
{
    UIWidget    *wid = findSibling("FilmShot");
    HZMDemoItem *it;
    const char  *mat;

    if (!wid || getCurrentItem() <= 0 || getCurrentItem() > getNumItems()) {
        return;
    }
    it = (HZMDemoItem *)GetItem(getCurrentItem());
    if (!FR_ShotFor(it)) {
        FilmPics_WantShot(NULL, 0);
        wid->setMaterial(uWinMan.RegisterShader("textures/mohmenu/filmroom/fr_nofilm.tga"));
        return;
    }
    {
        UIRect2D r = wid->getFrame();
        FilmPics_WantShot(&it->shotSrc, r.size.height > 0 ? r.size.width / r.size.height : 16.0f / 9.0f);
    }
    mat = FilmPics_ShotMaterial();
    wid->setMaterial(mat ? uWinMan.RegisterShader(mat) : NULL);
}

void UIHZMDemoList::SelectDemo(Event *ev)
{
    str              name = SelectedFile();
    char             info[1024], players[256], mapsBuf[256], kind[32], date[32], pov[64];
    const frEntry_t *e;
    const char      *maps;
    int              len;

    if (!name.length()) {
        ShowNothing();
        return;
    }
    e = FR_Entry(name.c_str());
    Q_strncpyz(info, e ? e->info.c_str() : "", sizeof(info));
    Q_strncpyz(mapsBuf, Info_ValueForKey(info, "maps"), sizeof(mapsBuf));
    maps = mapsBuf;
    len  = atoi(Info_ValueForKey(info, "length"));
    Q_strncpyz(players, Info_ValueForKey(info, "players"), sizeof(players));
    {
        char *p;
        for (p = players; *p; p++) {
            if (*p == ',') {
                *p = '/';
            }
        }
    }
    Q_strncpyz(kind, Info_ValueForKey(info, "kind"), sizeof(kind));
    Q_strncpyz(date, Info_ValueForKey(info, "date"), sizeof(date));
    Q_strncpyz(pov, Info_ValueForKey(info, "pov"), sizeof(pov));
    Cvar_Set("ui_frSel", name.c_str());
    Cvar_Set("ui_frNewName", name.c_str());
    Cvar_Set("ui_frTitle", name.c_str());
    if (!Q_stricmp(kind, "old") || !Q_stricmp(kind, "newer")) {
        bool old = !Q_stricmp(kind, "old");
        Cvar_Set("ui_frLine1", old ? "TOO OLD TO PLAY" : "TOO NEW TO PLAY");
        Cvar_Set("ui_frLine2", old ? "Recorded before version 1.5 (early September 2026)." : "Recorded with a newer version of the mod.");
        Cvar_Set("ui_frLine3", old ? "This game can no longer read it." : "Update your game to play it.");
        Cvar_Set("ui_frLine4", va("%.1f MB", (e ? e->bytes : 0) / (1024.0 * 1024.0)));
    } else if (info[0]) {
        int g;
        Cvar_Set("ui_frLine1", va("%s   %d:%02d   %s", FR_KindLabel(kind, &g), len / 60, len % 60, date));
        Cvar_Set("ui_frLine2", va("MAPS  %s", maps[0] ? maps : "-"));
        Cvar_Set("ui_frLine3", va("PLAYERS  %s", players[0] ? players : "-"));
        Cvar_Set("ui_frLine4", va("%s%s   %.1f MB", pov[0] ? "FILMED BY  " : "", pov, (e ? e->bytes : 0) / (1024.0 * 1024.0)));
    } else {
        Cvar_Set("ui_frLine1", "DEMO");
        Cvar_Set("ui_frLine2", "Recorded before the Film Room - no details kept.");
        Cvar_Set("ui_frLine3", "");
        Cvar_Set("ui_frLine4", va("%.1f MB", (e ? e->bytes : 0) / (1024.0 * 1024.0)));
    }
}

void UIHZMDemoList::PlayDemo(Event *ev)
{
    str name = SelectedFile();
    if (!name.length()) {
        return;
    }
    // [v1.10.68] a framed start: when the menu defines ui_frTransition (the attic: fly to the pull-down screen while the projector
    // runs), the demo command waits in ui_frPlayCmd and the transition runs it (vstr ui_frPlayCmd) once the screen fills the view
    if (Cvar_VariableString("ui_frTransition")[0]) {
        Cvar_Set("ui_frPlayCmd", va("demo \"%s\"", name.c_str()));
        Cbuf_AddText("vstr ui_frTransition\n");
        return;
    }
    Cbuf_AddText(va("demo \"%s\"\n", name.c_str()));
}

void UIHZMDemoList::RenderDemo(Event *ev)
{
    str name = SelectedFile();
    if (!name.length()) {
        return;
    }
    // F10's recipe (coop_mod/cfg/clip_f10_go.cfg): the AVI starts on the demo's first frame, F11 ends it
    Cbuf_AddText(va(
        "set clip_f11 \"exec coop_mod/cfg/clip_f11_go.cfg\"; set activeAction video; demo \"%s\"\n", name.c_str()
    ));
}

void UIHZMDemoList::RemoveDemo(Event *ev)
{
    if (m_bRemovePending || !SelectedFile().length()) {
        return;
    }
    Cbuf_ExecuteText(
        EXEC_NOW,
        "dialog \"\" \"\" \"widgetcommand FilmList deletedemo\" \"widgetcommand FilmList nodeletedemo\" 256 64 "
        "confirm_delete menu_button_trans menu_button_trans\n"
    );
    m_bRemovePending = true;
}

void UIHZMDemoList::NoDeleteDemo(Event *ev)
{
    m_bRemovePending = false;
}

static void FR_ForEachFile(const char *base, const char *newBase)
{
    const char *exts[] = {"dm_%d", "dmi", "jpg", "animtab"};
    int         i;
    char        ext[16];

    FilmPics_Forget(base); // the loader may be reading or making one of them
    for (i = 0; i < (int)ARRAY_LEN(exts); i++) {
        Com_sprintf(ext, sizeof(ext), exts[i], com_protocol->integer);
        if (newBase) {
            if (FR_Exists(va("demos/%s.%s", base, ext))) {
                FS_Rename(va("demos/%s.%s", base, ext), va("demos/%s.%s", newBase, ext));
            }
        } else {
            FS_HomeRemove(va("demos/%s.%s", base, ext));
        }
    }
    // the card's small picture. One left under the new name by an older film would pass for this one's: it goes first
    if (newBase) {
        FS_HomeRemove(va("demos/thumbs/%s.jpg", newBase));
        FS_Rename(va("demos/thumbs/%s.jpg", base), va("demos/thumbs/%s.jpg", newBase));
    } else {
        FS_HomeRemove(va("demos/thumbs/%s.jpg", base));
    }
    // what the demo editor keeps beside it: the camera path, names, reel, clip points, captions, weather, speeds, drawings, and
    // which icons and names show. A rename took only the first two along
    {
        static const char *kept[] = {"cam", "names", "reel", "clip", "cap", "wx", "spd", "tel", "vis"};
        for (i = 0; i < (int)ARRAY_LEN(kept); i++) {
            if (!newBase) {
                FS_HomeRemove(va("demos/cameras/%s.%s", base, kept[i]));
            } else if (FR_Exists(va("demos/cameras/%s.%s", base, kept[i]))) {
                FS_Rename(va("demos/cameras/%s.%s", base, kept[i]), va("demos/cameras/%s.%s", newBase, kept[i]));
            }
        }
    }
}

void UIHZMDemoList::DeleteDemo(Event *ev)
{
    str name = SelectedFile();

    m_bRemovePending = false;
    if (!name.length()) {
        return;
    }
    FR_ForEachFile(name.c_str(), NULL);
    SetupFiles();
}

void UIHZMDemoList::RenameDemo(Event *ev)
{
    str         name = SelectedFile();
    char        clean[MAX_QPATH];
    const char *in = Cvar_VariableString("ui_frNewName");
    int         i, o = 0;

    if (!name.length()) {
        return;
    }
    // a file name: letters, digits, - and _ only (spaces become _)
    for (i = 0; in[i] && o < (int)sizeof(clean) - 1; i++) {
        char c = in[i];
        if (isalnum((unsigned char)c) || c == '-' || c == '_') {
            clean[o++] = c;
        } else if (c == ' ') {
            clean[o++] = '_';
        }
    }
    clean[o] = 0;
    if (!clean[0] || !Q_stricmp(clean, name.c_str())) {
        return;
    }
    if (FR_Exists(va("demos/%s.dm_%d", clean, com_protocol->integer))) {
        Cvar_Set("ui_frLine4", va("^1A film called %s already exists", clean));
        return;
    }
    FR_ForEachFile(name.c_str(), clean);
    SetupFiles();
}

void UIHZMDemoList::Refresh(Event *ev)
{
    SetupFiles();
}

void UIHZMDemoList::Filter(Event *ev)
{
    Cvar_Set("ui_frFilter", va("%d", ev->NumArgs() > 0 ? ev->GetInteger(1) : 0));
    FillList();
}

void UIHZMDemoList::ReplayLength(Event *ev)
{
    int cur = Cvar_VariableIntegerValue("cl_replay"), step = ev->NumArgs() > 0 ? ev->GetInteger(1) : 1;
    int i, at = 0, n = (int)(sizeof(s_replaySteps) / sizeof(s_replaySteps[0]));

    for (i = 0; i < n; i++) {
        if (s_replaySteps[i] <= cur) {
            at = i;
        }
    }
    at += step > 0 ? 1 : -1;
    if (at < 0) {
        at = 0;
    }
    if (at >= n) {
        at = n - 1;
    }
    Cvar_Set("cl_replay", va("%d", s_replaySteps[at]));
    Cvar_Set("sv_replay", va("%d", s_replaySteps[at]));
    FR_ReplayText();
}

/*
Draw - the room's look on the base list's geometry (the rows stay where UIListBase hit-tests them): no boxes,
an amber column line, transparent rows with a faint stripe, the selection an amber band with a bright left edge,
the type coloured by kind, text trimmed to its column.
*/
/*
HZM coop [bug-10540] a card is ~12 characters wide, and the dated names (srv_<map>_<date>_<time> from F9 on a host,
server_ / auto_ / replay_<date>_<time>...) all cut to the same "srv_m2l3_20." - three films, three identical cards. A
name carrying a _YYYY-MM-DD_HH-MM-SS stamp shows its time of day on the card instead (plus any _2 / _3 suffix); the map
and the day are on the line below, the full name in the details. Any other name is shown as it is.
*/
static qboolean FR_CardTitle(const char *name, char *out, int size)
{
    const char *p;

    for (p = name; *p; p++) {
        int k, ok = 1;
        // _YYYY-MM-DD_HH-MM-SS
        static const char pat[] = "_dddd-dd-dd_dd-dd-dd";
        for (k = 0; pat[k] && ok; k++) {
            if (!p[k]) {
                ok = 0;
            } else if (pat[k] == 'd') {
                ok = p[k] >= '0' && p[k] <= '9';
            } else {
                ok = p[k] == pat[k];
            }
        }
        if (ok) {
            const char *t   = p + 12; // HH-MM-SS
            const char *end = p + 20;
            const char *suf = "";
            // srv_<map>_<stamp>_2: the uniqueness suffix right after the stamp
            if (end[0] == '_' && end[1] >= '0' && end[1] <= '9') {
                suf = end;
            }
            Com_sprintf(out, size, "%c%c:%c%c:%c%c%s%s", t[0], t[1], t[3], t[4], t[6], t[7], suf[0] ? " #" : "",
                        suf[0] ? suf + 1 : "");
            return qtrue;
        }
    }
    return qfalse;
}

static void FR_PrintFit(UIFont *f, float x, float y, float w, const char *s, const float *screen)
{
    char        buf[128];
    int         n;
    const float vs[2] = {FR_TextScaleX(screen), screen[1]};

    Q_strncpyz(buf, s, sizeof(buf));
    n = (int)strlen(buf);
    while (n > 1 && f->getWidth(buf, -1) * vs[0] > w) {
        buf[--n] = 0;
        if (n > 2) {
            buf[n - 1] = '.';
        }
    }
    f->Print(x / vs[0], y / vs[1], buf, -1, vs);
}

/*
HZM coop [v1.10.62] visual demo browser: ui_frGrid 1 (the default) shows the films as picture cards - the film's own
picture (demos/<name>.jpg, made when it was recorded), else the map's loading art - with its name, map, length, date
and how many players it has. Click a card to pick it (the details and the big picture fill in as before), double-click
or Enter to play; arrows move, the wheel scrolls. G (or the GRID button: widgetcommand FilmList grid) switches to the
old list, which still sorts by its column headers.
*/
static cvar_t  *ui_frGrid;
static int      s_gridTop; // the first card row on show

static bool FR_GridOn(void)
{
    if (!ui_frGrid) {
        ui_frGrid = Cvar_Get("ui_frGrid", "1", CVAR_ARCHIVE);
    }
    return ui_frGrid->integer != 0;
}

// the card layout, shared by the drawing and the mouse
static void FR_GridLayout(float W, const float *vs, int *cols, float *cw, float *ch, float *gap)
{
    *gap  = 10.0f * vs[0];
    *cols = (int)((W - 16.0f * vs[0]) / (72.0f * vs[0]));
    if (*cols < 1) {
        *cols = 1;
    }
    *cw = (W - 16.0f * vs[0] - *gap * (*cols - 1)) / *cols;
    *ch = *cw * 9.0f / 16.0f + 34.0f * vs[1];
}

void UIHZMDemoList::DrawGrid(void)
{
    const float *vs = getVirtualScale();
    int          cols, n = m_itemlist.NumObjects(), i, rows, vis;
    bool         allIn = true;
    float        cw, ch, gap, top = 22.0f * vs[1];
    UColor       amber(0.91f, 0.72f, 0.38f, 1.0f);

    FR_GridLayout(m_frame.size.width, vs, &cols, &cw, &ch, &gap);
    rows = (n + cols - 1) / cols;
    vis  = (int)((m_frame.size.height - top) / (ch + gap));
    if (vis < 1) {
        vis = 1;
    }
    // keep the picked card on show
    if (m_currentItem > 0) {
        int r = (m_currentItem - 1) / cols;
        if (r < s_gridTop) {
            s_gridTop = r;
        } else if (r >= s_gridTop + vis) {
            s_gridTop = r - vis + 1;
        }
    }
    if (s_gridTop > rows - vis) {
        s_gridTop = rows - vis;
    }
    if (s_gridTop < 0) {
        s_gridTop = 0;
    }
    m_font->setColor(UColor(0.91f, 0.72f, 0.38f, 0.85f * m_local_alpha));
    FR_PrintFit(m_font, 4.0f * vs[0], 3.0f * vs[1], m_frame.size.width - 8.0f * vs[0], va("%d %s   -   double-click / Enter: play   G: list", n, n == 1 ? "FILM" : "FILMS"), vs);
    DrawBox(UIRect2D(0, top - 4.0f * vs[1], m_frame.size.width - 16.0f * vs[0], 1.0f * vs[1]), UColor(0.91f, 0.72f, 0.38f, 0.45f), m_local_alpha);
    for (i = s_gridTop * cols; i < n && i < (s_gridTop + vis) * cols; i++) {
        HZMDemoItem *it  = (HZMDemoItem *)m_itemlist.ObjectAt(i + 1);
        int          r   = i / cols - s_gridTop, c = i % cols;
        float        x   = c * (cw + gap), y = top + r * (ch + gap), ph = cw * 9.0f / 16.0f;
        bool         sel = (i + 1) == m_currentItem;
        int          shot;
        static const float kc[5][3] = {{0.94f, 0.89f, 0.80f}, {0.91f, 0.72f, 0.38f}, {0.55f, 0.78f, 0.66f}, {0.62f, 0.72f, 0.92f}, {0.86f, 0.62f, 0.52f}};
        int          g = it->kindGroup >= 0 && it->kindGroup < 5 ? it->kindGroup : 0;

        DrawBox(UIRect2D(x, y, cw, ch), sel ? UColor(0.91f, 0.72f, 0.38f, 0.28f) : UColor(1.0f, 0.9f, 0.7f, 0.06f), m_local_alpha);
        shot = FR_ShotFor(it) ? FilmPics_Card(&it->shotSrc) : -1;
        if (shot < 0) {
            it->shot = -1; // nothing there, or not a picture: not asked for again
        }
        allIn = allIn && shot != 0;
        if (shot > 0) {
            vec4_t white = {1.0f, 1.0f, 1.0f, 1.0f};
            white[3]     = m_local_alpha;
            uii.Rend_SetColor(white);
            uii.Rend_DrawPicStretched(x + 3.0f * vs[0], y + 3.0f * vs[1], cw - 6.0f * vs[0], ph - 6.0f * vs[1], 0, 0, 1, 1, shot);
        } else {
            DrawBox(UIRect2D(x + 3.0f * vs[0], y + 3.0f * vs[1], cw - 6.0f * vs[0], ph - 6.0f * vs[1]), UColor(0.05f, 0.045f, 0.035f, 1.0f), m_local_alpha);
        }
        // the kind, a coloured tab on the picture
        DrawBox(UIRect2D(x + 3.0f * vs[0], y + 3.0f * vs[1], 5.0f * vs[0], ph - 6.0f * vs[1]), UColor(kc[g][0], kc[g][1], kc[g][2], 0.9f), m_local_alpha);
        if (sel) {
            DrawBox(UIRect2D(x, y, cw, 2.0f * vs[1]), amber, m_local_alpha);
            DrawBox(UIRect2D(x, y + ch - 2.0f * vs[1], cw, 2.0f * vs[1]), amber, m_local_alpha);
            DrawBox(UIRect2D(x, y, 2.0f * vs[0], ch), amber, m_local_alpha);
            DrawBox(UIRect2D(x + cw - 2.0f * vs[0], y, 2.0f * vs[0], ch), amber, m_local_alpha);
        }
        m_font->setColor(sel ? UColor(1.0f, 0.96f, 0.88f, m_local_alpha) : UColor(0.94f, 0.89f, 0.80f, m_local_alpha));
        {
            char        title[64];
            char        day[32] = "";
            time_t      tt      = (time_t)atol(it->strings[FRC_DATE]);
            struct tm  *lt      = tt > 0 ? localtime(&tt) : NULL;
            const char *line2;

            if (!FR_CardTitle(it->strings[FRC_TITLE].c_str(), title, sizeof(title))) {
                Q_strncpyz(title, it->strings[FRC_TITLE].c_str(), sizeof(title));
            }
            if (lt) {
                strftime(day, sizeof(day), "%d %b", lt);
            }
            FR_PrintFit(m_font, x + 5.0f * vs[0], y + ph, cw - 10.0f * vs[0], title, vs);
            m_font->setColor(UColor(0.86f, 0.82f, 0.74f, 0.72f * m_local_alpha));
            // [bug-10540] map and length, then the day if the card has room for it (the old line ended in the full
            // date + time + players and was always cut to "."; the details beside the grid carry all of it)
            line2 = va("%s  %s  %s", it->strings[FRC_MAP].c_str(), it->getListItemString(FRC_LENGTH).c_str(), day);
            if (m_font->getWidth(line2, -1) * FR_TextScaleX(vs) > cw - 10.0f * vs[0]) {
                line2 = va("%s  %s", it->strings[FRC_MAP].c_str(), it->getListItemString(FRC_LENGTH).c_str());
            }
            if (!Q_stricmpn(it->strings[FRC_KIND].c_str(), "TOO ", 4)) {
                line2 = va("%s", it->strings[FRC_KIND].c_str()); // [bug-14707] a recording this game cannot read says so on its card
                m_font->setColor(UColor(0.91f, 0.72f, 0.38f, m_local_alpha));
            }
            FR_PrintFit(m_font, x + 5.0f * vs[0], y + ph + 15.0f * vs[1], cw - 10.0f * vs[0], line2, vs);
        }
    }
    // everything on show is in: the row below and the row above are next, so a step of the arrows finds them ready
    for (i = 0; allIn && i < 2 * cols; i++) {
        int k = i < cols ? (s_gridTop + vis) * cols + i : (s_gridTop - 1) * cols + i - cols;
        if (k >= 0 && k < n) {
            HZMDemoItem *it = (HZMDemoItem *)m_itemlist.ObjectAt(k + 1);
            if (FR_ShotFor(it) && FilmPics_Card(&it->shotSrc) < 0) {
                it->shot = -1;
            }
        }
    }
    if (rows > vis) {
        // where the window is in the whole list
        float th = m_frame.size.height - top, k = (float)vis / rows;
        DrawBox(UIRect2D(m_frame.size.width - 6.0f * vs[0], top, 3.0f * vs[0], th), UColor(1.0f, 0.9f, 0.7f, 0.10f), m_local_alpha);
        DrawBox(UIRect2D(m_frame.size.width - 6.0f * vs[0], top + th * s_gridTop / rows, 3.0f * vs[0], th * k), amber, m_local_alpha);
    }
}

void UIHZMDemoList::GridToggle(Event *ev)
{
    FR_GridOn();
    Cvar_Set("ui_frGrid", ui_frGrid->integer ? "0" : "1");
    m_bDrawHeader = ui_frGrid->integer ? qfalse : qtrue;
}

void UIHZMDemoList::GridPressed(Event *ev)
{
    static int   lastItem = -1, lastTime;
    UIPoint2D    p;
    const float *vs = getVirtualScale();
    int          cols, i;
    float        cw, ch, gap, top = 22.0f * vs[1];

    if (!FR_GridOn()) {
        UIListCtrl::MousePressed(ev);
        return;
    }
    p = MouseEventToClientPoint(ev);
    FR_GridLayout(m_frame.size.width, vs, &cols, &cw, &ch, &gap);
    if (p.y < top || p.x > cols * (cw + gap)) {
        return;
    }
    i = (s_gridTop + (int)((p.y - top) / (ch + gap))) * cols + (int)(p.x / (cw + gap));
    if (i < 0 || i >= m_itemlist.NumObjects()) {
        return;
    }
    TrySelectItem(i + 1);
    SelectDemo(NULL);
    if (lastItem == i + 1 && uid.time - lastTime < 500) {
        PlayDemo(NULL);
        lastItem = -1;
        return;
    }
    lastItem = i + 1;
    lastTime = uid.time;
}

void UIHZMDemoList::Draw(void)
{
    FR_StatFrame();
    FilmPics_Frame();
    UpdateShot();
    if (FR_GridOn()) {
        m_bDrawHeader = qfalse;
        if (m_vertscroll) {
            m_vertscroll->setShow(false);
        }
        DrawGrid();
        return;
    }
    m_bDrawHeader = qtrue;
    if (m_vertscroll) {
        m_vertscroll->setShow(true);
    }
    DrawList();
}

void UIHZMDemoList::DrawList(void)
{
    const float *vs     = getVirtualScale();
    int          height = m_font->getHeight(vs);
    int          top, item, i;
    float        atleft, rowW;
    UIFont      *hf = m_headerfont ? m_headerfont : m_font;
    UColor       amber(0.91f, 0.72f, 0.38f, 1.0f);

    if (m_vertscroll) {
        m_vertscroll->setBackgroundColor(UColor(0.07f, 0.06f, 0.045f, 1.0f), false);
        m_vertscroll->setThumbColor(UColor(0.36f, 0.29f, 0.17f, 1.0f));
        m_vertscroll->setSolidBorderColor(UColor(0.22f, 0.18f, 0.11f, 1.0f));
        m_vertscroll->setForegroundColor(amber);
    }
    rowW = m_frame.size.width - 16.0f * vs[0];

    if (m_bDrawHeader) {
        int hh = getHeaderHeight();
        hf->setColor(UColor(0.91f, 0.72f, 0.38f, 0.85f * m_local_alpha));
        atleft = 0;
        for (i = 1; i <= m_columnlist.NumObjects(); i++) {
            const columndef_t& c = m_columnlist.ObjectAt(i);
            FR_PrintFit(hf, atleft + 4.0f * vs[0], 2.0f * vs[1], c.width - 6.0f * vs[0], c.title.c_str(), vs);
            atleft += c.width;
        }
        DrawBox(UIRect2D(0, hh - 2.0f * vs[1], rowW, 1.0f * vs[1]), UColor(0.91f, 0.72f, 0.38f, 0.45f), m_local_alpha);
    }

    top  = getHeaderHeight();
    item = m_vertscroll ? m_vertscroll->getTopItem() + 1 : 1;
    for (; item <= m_itemlist.NumObjects(); item++) {
        HZMDemoItem *it  = (HZMDemoItem *)m_itemlist.ObjectAt(item);
        bool         sel = item == m_currentItem;

        if (sel) {
            DrawBox(UIRect2D(0, top, rowW, height), UColor(0.91f, 0.72f, 0.38f, 0.18f), m_local_alpha);
            DrawBox(UIRect2D(0, top, 3.0f * vs[0], height), amber, m_local_alpha);
        } else if (item & 1) {
            DrawBox(UIRect2D(0, top, rowW, height), UColor(1.0f, 0.9f, 0.7f, 0.035f), m_local_alpha);
        }
        atleft = 0;
        for (i = 1; i <= m_columnlist.NumObjects(); i++) {
            const columndef_t& c = m_columnlist.ObjectAt(i);
            UColor             col(0.94f, 0.89f, 0.80f, 1.0f);

            if (c.name == FRC_KIND) {
                static const float kc[5][3] = {
                    {0.94f, 0.89f, 0.80f}, {0.91f, 0.72f, 0.38f}, {0.55f, 0.78f, 0.66f}, {0.62f, 0.72f, 0.92f}, {0.86f, 0.62f, 0.52f}
                };
                int g = it->kindGroup >= 0 && it->kindGroup < 5 ? it->kindGroup : 0;
                col   = UColor(kc[g][0], kc[g][1], kc[g][2], 1.0f);
            } else if (c.name == FRC_DATE || c.name == FRC_LENGTH || c.name == FRC_MAP) {
                col.a = 0.7f;
            }
            if (sel && c.name == FRC_TITLE) {
                col = UColor(1.0f, 0.96f, 0.88f, 1.0f);
            }
            col.a *= m_local_alpha;
            m_font->setColor(col);
            {
                str cell = it->getListItemString(c.name);

                if (c.name == FRC_DATE && cell.length() > 6 && m_font->getWidth(cell.c_str(), -1) * FR_TextScaleX(vs) > c.width - 5.0f * vs[0]) {
                    cell = str(cell, 0, 6); // the day without the clock, not a cut clock
                }
                FR_PrintFit(m_font, atleft + 4.0f * vs[0], top, c.width - 5.0f * vs[0], cell.c_str(), vs);
            }
            atleft += c.width;
        }
        top += height;
        if (height + top > m_frame.size.height) {
            break;
        }
    }
}

qboolean UIHZMDemoList::KeyEvent(int key, unsigned int time)
{
    if (key == 'g' || key == 'G') {
        GridToggle(NULL); // [v1.10.62] cards / list
        return qtrue;
    }
    if (FR_GridOn()) {
        int cols, n = getNumItems(), cur = getCurrentItem(), to = -1;
        float cw, ch, gap;
        FR_GridLayout(m_frame.size.width, getVirtualScale(), &cols, &cw, &ch, &gap);
        switch (key) {
        case K_LEFTARROW:
            to = cur - 1;
            break;
        case K_RIGHTARROW:
            to = cur + 1;
            break;
        case K_UPARROW:
            to = cur - cols;
            break;
        case K_DOWNARROW:
            to = cur + cols;
            break;
        case K_MWHEELUP:
            s_gridTop--;
            return qtrue;
        case K_MWHEELDOWN:
            s_gridTop++;
            return qtrue;
        }
        if (to != -1) {
            if (to >= 1 && to <= n) {
                TrySelectItem(to);
                SelectDemo(NULL);
            }
            return qtrue;
        }
    }
    switch (key) {
    case K_DEL:
        RemoveDemo(NULL);
        return qtrue;
    case K_ENTER:
    case K_KP_ENTER:
        PlayDemo(NULL);
        return qtrue;
    case K_UPARROW:
        if (getCurrentItem() > 1) {
            TrySelectItem(getCurrentItem() - 1);
            SelectDemo(NULL);
            return qtrue;
        }
        break;
    case K_DOWNARROW:
        if (getCurrentItem() < getNumItems()) {
            TrySelectItem(getCurrentItem() + 1);
            SelectDemo(NULL);
            return qtrue;
        }
        break;
    default:
        return UIListCtrl::KeyEvent(key, time);
    }
    return qfalse;
}
