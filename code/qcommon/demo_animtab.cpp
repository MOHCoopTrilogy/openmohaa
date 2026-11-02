/*
HZM coop [bug-10330] demo animation tables - see demo_animtab.h.

Sidecar format (text, appended to; one file per demo):
    HZMANIMTAB 1
    map <mapname>
    model <model configstring>
    count <n>
    <alias of anim 0>
    ...
    model <model configstring>
    same <earlier model configstring in this map section>
A model is keyed by map + configstring because the same tiki numbers its anims differently on
different maps (map-only `includes` blocks in new_generic_human.tik).
*/

#include "demo_animtab.h"
#include "qcommon.h"
#include "tiki.h"

#include <string>
#include <vector>
#include <unordered_map>
#include <unordered_set>

static cvar_t *demo_animRemap;

static std::string AT_Lower(const char *s)
{
    std::string out(s ? s : "");
    for (size_t i = 0; i < out.size(); i++) {
        if (out[i] >= 'A' && out[i] <= 'Z') {
            out[i] += 'a' - 'A';
        }
    }
    return out;
}

static std::string AT_Key(const char *mapname, const char *model)
{
    return AT_Lower(mapname) + "|" + AT_Lower(model);
}

void DemoAnimTab_PathFor(const char *demoPath, char *out, int outSize)
{
    char *dot;

    Q_strncpyz(out, demoPath, outSize);
    dot = strrchr(out, '.');
    if (dot && !strchr(dot, '/') && !strchr(dot, '\\')) {
        *dot = 0;
    }
    Q_strcat(out, outSize, ".animtab");
}

// the tiki the game numbered this model's anims with (the cache key is the full configstring,
// "weapon|mp40|...|models/human/x.tik"; a bare path is tried as the fallback)
static dtiki_t *AT_FindTiki(const char *model)
{
    dtiki_t    *tiki;
    const char *bar;

    if (!model || !model[0]) {
        return NULL;
    }
    tiki = TIKI_FindTiki(model);
    if (!tiki) {
        bar = strrchr(model, '|');
        if (bar && bar[1]) {
            tiki = TIKI_FindTiki(bar + 1);
        }
    }
    if (!tiki || !tiki->a || tiki->a->num_anims <= 0) {
        return NULL;
    }
    return tiki;
}

/*
===============
Record side
===============
*/

// keys ("map|model") already in a sidecar
static void AT_ReadKeys(const char *path, std::unordered_set<std::string>& keys)
{
    char       *buf = NULL;
    long        len;
    const char *p;
    char        line[1024];
    std::string map;

    len = FS_ReadFileEx(path, (void **)&buf, qtrue);
    if (len <= 0 || !buf) {
        return;
    }
    p = buf;
    while (*p) {
        int n = 0;
        while (*p && *p != '\n' && n < (int)sizeof(line) - 1) {
            if (*p != '\r') {
                line[n++] = *p;
            }
            p++;
        }
        while (*p && *p != '\n') {
            p++;
        }
        if (*p == '\n') {
            p++;
        }
        line[n] = 0;
        if (!strncmp(line, "map ", 4)) {
            map = line + 4;
        } else if (!strncmp(line, "model ", 6)) {
            keys.insert(AT_Key(map.c_str(), line + 6));
        }
    }
    FS_FreeFile(buf);
}

void DemoAnimTab_Update(const char *demoPath, const char *mapname, demoAnimTabCS_t cs, int csModels, int maxModels)
{
    char                                         path[MAX_QPATH];
    std::unordered_set<std::string>              have;
    std::unordered_map<std::string, std::string> firstOfList; // joined names -> model written with them
    std::string                                  out;
    fileHandle_t                                 f;
    qboolean                                     isNew;
    int                                          i, j, written = 0;

    if (!demoPath || !demoPath[0] || !cs) {
        return;
    }
    if (!mapname || !mapname[0]) {
        mapname = "unknown";
    }
    DemoAnimTab_PathFor(demoPath, path, sizeof(path));
    AT_ReadKeys(path, have);
    isNew = have.empty() && !FS_FileExists(path) ? qtrue : qfalse;

    for (i = 1; i < maxModels; i++) {
        const char *model = cs(csModels + i);
        dtiki_t    *tiki;
        std::string joined;

        if (!model || !model[0] || model[0] == '*') {
            continue; // empty, or an inline brush model
        }
        if (have.count(AT_Key(mapname, model))) {
            continue;
        }
        tiki = AT_FindTiki(model);
        if (!tiki) {
            continue; // not a skeletal model, or not loaded (nothing to number)
        }
        for (j = 0; j < tiki->a->num_anims; j++) {
            const char *a = TIKI_Anim_NameForNum(tiki, j);
            joined += a ? a : "";
            joined += '\n';
        }
        if (!written) {
            out += "map ";
            out += mapname;
            out += '\n';
        }
        out += "model ";
        out += model;
        out += '\n';
        auto it = firstOfList.find(joined);
        if (it != firstOfList.end()) {
            out += "same " + it->second + "\n";
        } else {
            out += "count " + std::to_string(tiki->a->num_anims) + "\n";
            out += joined;
            firstOfList[joined] = model;
        }
        have.insert(AT_Key(mapname, model));
        written++;
    }
    if (!written) {
        return;
    }
    f = FS_FOpenFileAppend(path);
    if (!f) {
        Com_Printf("^3demo animtab: couldn't write %s\n", path);
        return;
    }
    if (isNew) {
        FS_Write("HZMANIMTAB 1\n", 13, f);
    }
    FS_Write(out.c_str(), (int)out.size(), f);
    FS_FCloseFile(f);
    Com_DPrintf("demo animtab: %s +%d model(s) for %s\n", path, written, mapname);
}

void DemoAnimTab_Copy(const char *srcDemoPath, const char *dstDemoPath)
{
    char         src[MAX_QPATH], dst[MAX_QPATH];
    void        *buf = NULL;
    long         len;
    fileHandle_t f;

    DemoAnimTab_PathFor(srcDemoPath, src, sizeof(src));
    DemoAnimTab_PathFor(dstDemoPath, dst, sizeof(dst));
    len = FS_ReadFileEx(src, &buf, qtrue);
    if (len <= 0 || !buf) {
        return; // the source demo predates the sidecar: the clip has none either
    }
    f = FS_FOpenFileWrite(dst);
    if (f) {
        FS_Write(buf, (int)len, f);
        FS_FCloseFile(f);
    }
    FS_FreeFile(buf);
}

void DemoAnimTab_Remove(const char *demoPath)
{
    char path[MAX_QPATH];

    DemoAnimTab_PathFor(demoPath, path, sizeof(path));
    FS_HomeRemove(path);
}

/*
===============
Playback side
===============
*/

struct atList_t {
    std::vector<std::string> names; // recorded numbering
};

struct atRemap_t {
    std::string      model;   // configstring this was built for
    dtiki_t         *tiki;    // the tiki it maps into
    qboolean         identity;
    std::vector<int> oldToNew;
};

static std::unordered_map<std::string, atList_t>  at_lists;   // "map|model" -> recorded names
static std::unordered_map<std::string, atRemap_t> at_remaps;  // "map|model" -> table for the loaded tiki
static qboolean                                   at_active;
static std::unordered_set<std::string>            at_warned; // one diagnostic per model

void DemoAnimTab_Clear(void)
{
    at_lists.clear();
    at_remaps.clear();
    at_warned.clear();
    at_active = qfalse;
}

qboolean DemoAnimTab_Active(void)
{
    return at_active;
}

void DemoAnimTab_Load(const char *demoPath)
{
    char        path[MAX_QPATH];
    char       *buf = NULL;
    long        len;
    char       *p, *line;
    std::string map, model;
    atList_t   *cur  = NULL;
    int         left = 0;

    DemoAnimTab_Clear();
    if (!demo_animRemap) {
        demo_animRemap = Cvar_Get("demo_animRemap", "1", CVAR_ARCHIVE);
    }
    DemoAnimTab_PathFor(demoPath, path, sizeof(path));
    len = FS_ReadFileEx(path, (void **)&buf, qtrue);
    if (len <= 0 || !buf) {
        Com_DPrintf("demo animtab: no %s (demo predates anim tables) - anims play as recorded\n", path);
        return;
    }
    p = buf;
    while (*p) {
        line = p;
        while (*p && *p != '\n') {
            p++;
        }
        if (*p == '\n') {
            *p++ = 0;
        }
        if (line[0] && line[strlen(line) - 1] == '\r') {
            line[strlen(line) - 1] = 0;
        }
        if (left > 0 && cur) {
            cur->names.push_back(line);
            left--;
            continue;
        }
        if (!strncmp(line, "map ", 4)) {
            map = line + 4;
        } else if (!strncmp(line, "model ", 6)) {
            model = line + 6;
            cur   = NULL;
        } else if (!strncmp(line, "count ", 6)) {
            cur  = &at_lists[AT_Key(map.c_str(), model.c_str())];
            left = atoi(line + 6);
            cur->names.clear();
            cur->names.reserve(left > 0 ? left : 0);
        } else if (!strncmp(line, "same ", 5)) {
            auto it = at_lists.find(AT_Key(map.c_str(), line + 5));
            if (it != at_lists.end()) {
                atList_t copy = it->second;
                at_lists[AT_Key(map.c_str(), model.c_str())] = copy;
            }
        }
    }
    FS_FreeFile(buf);
    at_active = at_lists.empty() ? qfalse : qtrue;
    Com_Printf("demo animtab: %s - %d model table(s); anims are matched by name%s\n", path, (int)at_lists.size(),
        demo_animRemap->integer ? "" : " (OFF: demo_animRemap 0)");
}

static atRemap_t *AT_GetRemap(const char *mapname, const char *modelName)
{
    std::string key = AT_Key(mapname, modelName);
    auto        it  = at_remaps.find(key);
    dtiki_t    *tiki;

    if (it != at_remaps.end()) {
        return &it->second;
    }
    auto lit = at_lists.find(key);
    if (lit == at_lists.end()) {
        if (at_warned.insert(key).second) {
            Com_DPrintf("demo animtab: no table for '%s' on '%s' - plays as recorded\n", modelName, mapname);
        }
        return NULL; // the sidecar has no table for this model on this map
    }
    tiki = AT_FindTiki(modelName);
    if (!tiki) {
        if (at_warned.insert(key + "#tiki").second) {
            Com_DPrintf("demo animtab: '%s' is not loaded (yet) - retried next snapshot\n", modelName);
        }
        return NULL; // not loaded yet - retry next snapshot
    }

    const std::vector<std::string>& oldNames = lit->second.names;
    atRemap_t                       r;
    int                             numNew = tiki->a->num_anims;
    int                             i, changed = 0, missing = 0;
    std::unordered_map<std::string, std::vector<int>> byName; // new: name -> indices in order
    std::unordered_map<std::string, int>              seen;   // old: occurrences so far

    r.model = modelName;
    r.tiki  = tiki;
    for (i = 0; i < numNew; i++) {
        byName[AT_Lower(TIKI_Anim_NameForNum(tiki, i))].push_back(i);
    }
    // the fallback for a recorded anim this install no longer has: its idle, else anim 0
    int idle = 0;
    {
        auto iit = byName.find("idle");
        if (iit != byName.end()) {
            idle = iit->second[0];
        }
    }
    r.oldToNew.resize(oldNames.size());
    for (i = 0; i < (int)oldNames.size(); i++) {
        std::string n = AT_Lower(oldNames[i].c_str());
        int         k = seen[n]++; // the k-th anim of this name (random groups share one name)
        auto        nit = byName.find(n);
        int         to;

        if (nit == byName.end()) {
            to = idle;
            missing++;
        } else {
            to = nit->second[k < (int)nit->second.size() ? k : 0];
        }
        r.oldToNew[i] = to;
        if (to != i) {
            changed++;
        }
    }
    r.identity = (changed == 0 && (int)oldNames.size() == numNew) ? qtrue : qfalse;
    Com_DPrintf("demo animtab: %s on %s: %d recorded / %d loaded anims, %d renumbered, %d missing\n", modelName, mapname,
        (int)oldNames.size(), numNew, changed, missing);
    if (changed || missing) {
        Com_Printf("^~^~^ ANIMTAB remap model=%s map=%s recorded=%d loaded=%d renumbered=%d missing=%d\n", modelName, mapname,
            (int)oldNames.size(), numNew, changed, missing);
    }
    return &(at_remaps[key] = r);
}

void DemoAnimTab_Remap(entityState_t *es, const char *mapname, const char *modelName)
{
    atRemap_t *r;
    int        i;

    if (!at_active || !es || !modelName || !modelName[0] || (demo_animRemap && !demo_animRemap->integer)) {
        return;
    }
    r = AT_GetRemap(mapname, modelName);
    if (!r || r->identity) {
        return;
    }
    for (i = 0; i < MAX_FRAMEINFOS; i++) {
        int idx = es->frameInfo[i].index;
        if (idx >= 0 && idx < (int)r->oldToNew.size()) {
            es->frameInfo[i].index = r->oldToNew[idx];
        }
    }
}
