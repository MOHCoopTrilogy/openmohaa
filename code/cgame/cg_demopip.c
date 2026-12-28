/*
===========================================================================
HZM coop [demo-pip] demo picture-in-picture, cgame side.

The client publishes demo_pip ("slot  x y z  pitch yaw roll  fov  rx ry rw rh", cl_filmroom.cpp) and the gl2
renderer draws that view into the corner (tr_hzm_demopip.c). Here:
  - the frame and the watched player's name over the corner (every HUD mode; the name not in "no HUD");
  - CG_DemoPipBody: the main view's own first-person player has no world body in the scene (his arms and gun
    are the view model, which the corner view leaves out), so a teammate's eyes would see nobody where he
    stands. A copy of his world model, flagged RF_HZM_PIPONLY, is drawn in the corner view and nowhere else.
Nothing here touches the lens / scope / injury cvars: the corner picture never passes through those passes.
===========================================================================
*/

#include "cg_local.h"

static cvar_t *s_pipCv;
static int     s_pipMod = -1;
static int     s_pipSlot = -1;
static float   s_pipRect[4];
static float   s_pipFov;

static void CG_DemoPipParse(void)
{
    int   slot;
    float v[7], r[4];

    if (!s_pipCv) {
        s_pipCv = cgi.Cvar_Get("demo_pip", "", CVAR_ROM);
    }
    if (s_pipCv->modificationCount == s_pipMod) {
        return;
    }
    s_pipMod  = s_pipCv->modificationCount;
    s_pipSlot = -1;
    if (s_pipCv->string[0]
        && sscanf(
               s_pipCv->string, "%d %f %f %f %f %f %f %f %f %f %f %f", &slot, &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6],
               &r[0], &r[1], &r[2], &r[3]
           ) == 12
        && slot >= 0 && slot < MAX_CLIENTS) {
        s_pipSlot = slot;
        s_pipFov  = v[6];
        memcpy(s_pipRect, r, sizeof(s_pipRect));
    }
}

/*
[bug-10403] the watched player looks through a rifle scope (his fov at the retail scope threshold, 30, or under): the corner
was a bare magnified picture - no housing, no reticle, nothing that said "scoped". It gets the scope's own opaque black
housing and reticle (cg_hzmscope.c CG_HzmScopeCorner), a clean scoped view in the corner. demo_pipScope 0 = the bare picture.
*/
static void CG_DemoPipScope(float x, float y, float w, float h)
{
    static cvar_t *cv;

    if (!cv) {
        cv = cgi.Cvar_Get("demo_pipScope", "1", CVAR_ARCHIVE);
    }
    if (!cv->integer || s_pipFov <= 0.0f || s_pipFov > 30.0f || !CG_HZM_RendererIsGl2()) {   // gl1 draws no corner picture
        CG_HzmScopeCornerFov(-1);
        return;
    }
    CG_HzmScopeCorner(x, y, w, h, s_pipSlot);
    CG_HzmScopeCornerFov(s_pipSlot);
}

int CG_DemoPipSlot(void)
{
    if (!cg.demoPlayback) {
        return -1;
    }
    CG_DemoPipParse();
    return s_pipSlot;
}

/*
CG_DemoPipBody - from CG_ModelAnim, first person, while `model` is still the WORLD model. qtrue = submit *out
after the rig (ENTITYNUM_NONE parent, so nothing attaches to it).
*/
qboolean CG_DemoPipBody(const centity_t *cent, const refEntity_t *model, refEntity_t *out)
{
    static int    s_tag[NUM_BONE_CONTROLLERS];
    static vec4_t s_quat[NUM_BONE_CONTROLLERS];
    static cvar_t *split, *split1;
    int           slot = CG_DemoPipSlot(), i;
    qboolean      splitOn;

    if (!split) {
        split  = cgi.Cvar_Get("demo_split", "0", 0);
        split1 = cgi.Cvar_Get("demo_split1", "", CVAR_ROM);
    }
    // [v1.10.62] a split screen shows the recorded player from the other tiles too (his own tile leaves the stand-in
    // out: tr_hzm_demopip.c R_HzmPipSkipEntity)
    splitOn = (cg.demoPlayback && split->integer >= 2 && split1->string[0]) ? qtrue : qfalse;
    if ((!splitOn && (slot < 0 || slot == cent->currentState.number)) || !model->tiki || !cg.snap) {
        return qfalse;
    }
    if (cg.snap->ps.stats[STAT_HEALTH] <= 0 || (cent->currentState.eFlags & EF_DEAD)) {
        return qfalse;   // the first-person death view moves the model onto the camera
    }
    *out = *model;
    // the bone controllers hold the FULL view pitch on the spine (PmoveAdjustAngleSettings_Client): seen from outside the chest
    // folds. -1 = no override: the pose its own animation gives it (as cg_fpBody's copies)
    for (i = 0; i < NUM_BONE_CONTROLLERS; i++) {
        s_tag[i] = -1;
        VectorSet4(s_quat[i], 0.0f, 0.0f, 0.0f, 1.0f);
    }
    out->bone_tag   = s_tag;
    out->bone_quat  = s_quat;
    out->bone_count = 0;
    out->renderfx &= ~(RF_FIRST_PERSON | RF_THIRD_PERSON | RF_DEPTHHACK);
    out->renderfx |= RF_HZM_PIPONLY | RF_NOSHADOW;
    cgi.ForceUpdatePose(out);
    return qtrue;
}

/*
CG_DemoPipDraw2D - the corner's frame and name. Last 2D of every HUD mode (before CG_DemoEdNeutralLens).
*/
void CG_DemoPipDraw2D(void)
{
    static fontheader_t *font = NULL;
    vec4_t               edge = {1.0f, 0.86f, 0.52f, 0.85f};
    vec4_t               shadow = {0.0f, 0.0f, 0.0f, 0.7f};
    vec4_t               gold = {1.0f, 0.86f, 0.52f, 1.0f};
    float                W = (float)cgs.glconfig.vidWidth, H = (float)cgs.glconfig.vidHeight;
    float                x, y, w, h, t, s;
    const char          *name;
    char                 nb[MAX_NAME_LENGTH * 2];
    char                *cut;
    vec2_t               sc;

    if (CG_DemoPipSlot() < 0) {
        CG_HzmScopeCornerFov(-1);
        return;
    }
    x = s_pipRect[0] * W;
    y = s_pipRect[1] * H;
    w = s_pipRect[2] * W;
    h = s_pipRect[3] * H;
    t = H / 720.0f < 1.0f ? 1.0f : (float)(int)(H / 720.0f + 0.5f);   // a 1-2 px frame

    CG_DemoPipScope(x, y, w, h);

    cgi.R_SetColor(edge);
    cgi.R_DrawBox(x - t, y - t, w + 2 * t, t);
    cgi.R_DrawBox(x - t, y + h, w + 2 * t, t);
    cgi.R_DrawBox(x - t, y, t, h);
    cgi.R_DrawBox(x + w, y, t, h);
    cgi.R_SetColor(NULL);

    if (CG_DemoHudMode() == 2 || !CG_DemoShowNames()) {
        return;   // no HUD, or player names hidden [bug-14726]: the frame only, for clean captures
    }
    if (!font) {
        font = cgi.R_LoadFont("verdana-14");
    }
    name = Info_ValueForKey(CG_ConfigString(CS_PLAYERS + s_pipSlot), "name");
    if (!font || !name || !name[0]) {
        return;
    }
    // HZM coop [v1.10.61] the mod's key-bind bus appends " ,<code>" to the player's name for a moment (bind ->
    // playerNameCommand -> restored). A paused seek can land inside that moment and hold it: "Sgt.Host ,hn43".
    Q_strncpyz(nb, name, sizeof(nb));
    cut = strstr(nb, " ,");
    if (cut) {
        *cut = 0;
    }
    name = nb;
    s     = H / 720.0f < 0.8f ? 0.8f : H / 720.0f;
    sc[0] = sc[1] = s * 0.8f;
    cgi.R_SetColor(shadow);
    cgi.R_DrawString(font, name, (x + 6.0f + 1.0f) / sc[0], (y + 4.0f + 1.0f) / sc[1], -1, sc);
    cgi.R_SetColor(gold);
    cgi.R_DrawString(font, name, (x + 6.0f) / sc[0], (y + 4.0f) / sc[1], -1, sc);
    cgi.R_SetColor(NULL);
}
