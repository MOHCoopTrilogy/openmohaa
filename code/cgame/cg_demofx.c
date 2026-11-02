/*
===========================================================================
HZM coop [demo-fx] demo editor #4 / #8, cgame side.
  - CG_DemoFxOutline: marks the players (demo_outlines 1) or players + AI (2) for the gl2 outline pass
    (RF_HZM_XRAY, + RF_HZM_XRAYAXIS for the Axis). Demo playback only; the living only; never the first-person
    view's own models. Render-local bits: the renderer does the rest (tr_hzm_demofx.c).
  - CG_DemoFxDraw2D: the on-screen value after J / K / B / Shift+J / Shift+K (the client writes demo_fxLabel),
    full HUD only, so it never lands in a clean recording.
===========================================================================
*/

#include "cg_local.h"

void CG_DemoFxOutline(const centity_t *cent, refEntity_t *model)
{
    static cvar_t        *pMode = NULL;
    const entityState_t *s1     = &cent->currentState;
    qboolean              ai;

    if (!cg.demoPlayback) {
        return;
    }
    if (!pMode) {
        pMode = cgi.Cvar_Get("demo_outlines", "0", 0);
    }
    if (pMode->integer <= 0 || !model->tiki || (s1->eFlags & EF_DEAD)
        || (model->renderfx & (RF_FIRST_PERSON | RF_DEPTHHACK | RF_HZM_PIPONLY))) {
        return;
    }
    if (s1->eType == ET_PLAYER) {
        ai = qfalse;
    } else if ((s1->eType == ET_MODELANIM || s1->eType == ET_MODELANIM_SKEL) && (s1->renderfx & RF_SHADOW_PRECISE)
               && model->tiki->a && model->tiki->a->bIsCharacter) {
        ai = qtrue;   // a sentient character: an actor
    } else {
        return;
    }
    if (ai && pMode->integer < 2) {
        return;
    }
    model->renderfx |= RF_HZM_XRAY;
    if (s1->eFlags & EF_AXIS) {
        model->renderfx |= RF_HZM_XRAYAXIS;
    }
}

void CG_DemoFxDraw2D(void)
{
    static cvar_t       *pLabel = NULL;
    static fontheader_t *font   = NULL;
    static int           s_mod = -1, s_until = 0;
    float                W = (float)cgs.glconfig.vidWidth, H = (float)cgs.glconfig.vidHeight;
    float                s = H / 720.0f, w, pw, ph, px, py, a;
    int                  now = cgi.Milliseconds();
    vec4_t               bg = {0.04f, 0.04f, 0.05f, 0.62f}, edge = {1.0f, 0.86f, 0.52f, 0.55f}, gold = {1.0f, 0.86f, 0.52f, 1.0f};
    vec4_t               shadow = {0.0f, 0.0f, 0.0f, 0.8f};
    vec2_t               sc;

    if (!pLabel) {
        pLabel = cgi.Cvar_Get("demo_fxLabel", "", 0);
    }
    if (pLabel->modificationCount != s_mod) {
        if (s_mod != -1 && pLabel->string[0]) {
            s_until = now + 1800;
        }
        s_mod = pLabel->modificationCount;
    }
    if (now >= s_until || !cg.demoPlayback || CG_DemoHudMode() != 0) {
        return;
    }
    if (!font) {
        font = cgi.R_LoadFont("verdana-14");
    }
    if (!font) {
        return;
    }
    if (s < 0.8f) {
        s = 0.8f;
    }
    a  = (s_until - now) < 450 ? (s_until - now) / 450.0f : 1.0f;
    w  = (float)cgi.UI_FontStringWidth(font, pLabel->string, -1) * s;
    pw = w + 40.0f * s;
    ph = 26.0f * s;
    px = (W - pw) * 0.5f;
    py = H * 0.14f + 32.0f * s;   // under the filter's label, which sits at 0.14
    bg[3] *= a;
    edge[3] *= a;
    gold[3] *= a;
    shadow[3] *= a;
    cgi.R_SetColor(bg);
    cgi.R_DrawBox(px, py, pw, ph);
    cgi.R_SetColor(edge);
    cgi.R_DrawBox(px, py + ph - 2.0f, pw, 2.0f);
    sc[0] = sc[1] = s;
    px = (W - w) * 0.5f;
    cgi.R_SetColor(shadow);
    cgi.R_DrawString(font, pLabel->string, (px + 1.0f) / s, (py + 5.0f * s + 1.0f) / s, -1, sc);
    cgi.R_SetColor(gold);
    cgi.R_DrawString(font, pLabel->string, px / s, (py + 5.0f * s) / s, -1, sc);
    cgi.R_SetColor(NULL);
}
