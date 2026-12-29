/*
===========================================================================
Copyright (C) 2025 the OpenMoHAA team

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
// Some tools used to drawing 2d stuff

#include "cg_local.h"

// [gamepad-next] the text of a key in a printed line ("Press Use(%s) ..."): a controller button gets its short name
// (A, LB, RT, D-UP ...) instead of PAD0_LEFTSHOULDER; anything else is the engine's own name.
static const char *CG_KeyText(int key)
{
    static const struct {
        const char *from, *to;
    } t[] = {{"PAD0_A", "A"}, {"PAD0_B", "B"}, {"PAD0_X", "X"}, {"PAD0_Y", "Y"}, {"PAD0_LEFTSHOULDER", "LB"},
             {"PAD0_RIGHTSHOULDER", "RB"}, {"PAD0_LEFTTRIGGER", "LT"}, {"PAD0_RIGHTTRIGGER", "RT"},
             {"PAD0_DPAD_UP", "D-pad Up"}, {"PAD0_DPAD_DOWN", "D-pad Down"}, {"PAD0_DPAD_LEFT", "D-pad Left"},
             {"PAD0_DPAD_RIGHT", "D-pad Right"}, {"PAD0_LEFTSTICK_CLICK", "L3"}, {"PAD0_RIGHTSTICK_CLICK", "R3"},
             {"PAD0_BACK", "View"}, {"PAD0_START", "Menu"}};
    const char *nm = cgi.Key_KeynumToBindString(key);
    int         i;

    for (i = 0; nm && i < (int)(sizeof(t) / sizeof(t[0])); i++) {
        if (!Q_stricmp(nm, t[i].from)) {
            return t[i].to;
        }
    }
    return nm;
}

extern "C" void CG_DrawCoopIcons(void);

// HZM coop - HUD FADE state (logic lives above CG_Draw2D; declared here because huddraw/
// magazines drawing earlier in the file multiplies the same alpha)
static int   s_hudTouchTime = -100000; // cg.time of the last HUD-relevant activity
static float s_hudFadeAlpha = 1.0f; // the fade CLOCK (linear 0..1, one start time, one duration)
static int   s_hudRepublish = 0;    // [jcinstant] ui_hudAlpha was written outside CG_UpdateHudFade: publish afresh
// [bug-3950] the fade CURVE: ONE shaped value every consumer draws with. It was linear for the URC panels, the
// huddraw layers, the team logo and the ammo text, but squared in the stamina arc and the compass bar, so at
// the same instant a panel stood at 0.5 while the arc stood at 0.25 and the strip at 0.25: the arc and compass
// went first and the panels lingered. Squared everywhere (a thin bright stroke outlives a dark panel at equal
// alpha, bug-2555), published to the UI layer as ui_hudAlpha, and one cutoff (0.02) for all of them.
static float s_hudFadeShown = 1.0f;

/*
================
CG_AdjustFrom640

Adjusted for resolution and screen aspect ratio
================
*/
void CG_AdjustFrom640(float *x, float *y, float *w, float *h)
{
#if 0
	// adjust for wide screens
	if ( cgs.glconfig.vidWidth * 480 > cgs.glconfig.vidHeight * 640 ) {
		*x += 0.5 * ( cgs.glconfig.vidWidth - ( cgs.glconfig.vidHeight * 640 / 480 ) );
	}
#endif
    // scale for screen sizes
    *x *= cgs.screenXScale;
    *y *= cgs.screenYScale;
    *w *= cgs.screenXScale;
    *h *= cgs.screenYScale;
}

/*
=============
CG_TileClearBox

This repeats a 64*64 tile graphic to fill the screen around a sized down
refresh window.
=============
*/
void CG_TileClearBox(int x, int y, int w, int h, qhandle_t hShader)
{
    float s1, t1, s2, t2;

    s1 = x / 64.0;
    t1 = y / 64.0;
    s2 = (x + w) / 64.0;
    t2 = (y + h) / 64.0;
    cgi.R_DrawStretchPic(x, y, w, h, s1, t1, s2, t2, hShader);
}

/*
==============
CG_TileClear

Clear around a sized down screen
==============
*/
void CG_TileClear(void)
{
    int top, bottom, left, right;
    int w, h;

    w = cgs.glconfig.vidWidth;
    h = cgs.glconfig.vidHeight;

    if (cg.refdef.x == 0 && cg.refdef.y == 0 && cg.refdef.width == w && cg.refdef.height == h) {
        return; // full screen rendering
    }

    top    = cg.refdef.y;
    bottom = top + cg.refdef.height - 1;
    left   = cg.refdef.x;
    right  = left + cg.refdef.width - 1;

    // clear above view screen
    CG_TileClearBox(0, 0, w, top, cgs.media.backTileShader);

    // clear below view screen
    CG_TileClearBox(0, bottom, w, h - bottom, cgs.media.backTileShader);

    // clear left of view screen
    CG_TileClearBox(0, top, left, bottom - top + 1, cgs.media.backTileShader);

    // clear right of view screen
    CG_TileClearBox(right, top, w - right, bottom - top + 1, cgs.media.backTileShader);
}

/*
===============================================================================

LAGOMETER

===============================================================================
*/

#define LAG_SAMPLES 128

typedef struct {
    int frameSamples[LAG_SAMPLES];
    int frameCount;
    int snapshotFlags[LAG_SAMPLES];
    int snapshotSamples[LAG_SAMPLES];
    int snapshotCount;
} lagometer_t;

lagometer_t lagometer;

/*
==============
CG_AddLagometerFrameInfo

Adds the current interpolate / extrapolate bar for this frame
==============
*/
void CG_AddLagometerFrameInfo(void)
{
    int offset;

    offset                                                           = cg.time - cg.latestSnapshotTime;
    lagometer.frameSamples[lagometer.frameCount & (LAG_SAMPLES - 1)] = offset;
    lagometer.frameCount++;
}

/*
==============
CG_AddLagometerSnapshotInfo

Each time a snapshot is received, log its ping time and
the number of snapshots that were dropped before it.

Pass NULL for a dropped packet.
==============
*/
void CG_AddLagometerSnapshotInfo(snapshot_t *snap)
{
    // dropped packet
    if (!snap) {
        lagometer.snapshotSamples[lagometer.snapshotCount & (LAG_SAMPLES - 1)] = -1;
        lagometer.snapshotCount++;
        return;
    }

    // add this snapshot's info
    lagometer.snapshotSamples[lagometer.snapshotCount & (LAG_SAMPLES - 1)] = snap->ping;
    lagometer.snapshotFlags[lagometer.snapshotCount & (LAG_SAMPLES - 1)]   = snap->snapFlags;
    lagometer.snapshotCount++;
}

/*
==============
CG_DrawDisconnect
==============
*/
void CG_DrawDisconnect(void)
{
    float     x, y;
    float     w, h;
    int       cmdNum;
    qhandle_t handle;
    usercmd_t cmd;

    // draw the phone jack if we are completely past our buffers
    cmdNum = cgi.GetCurrentCmdNumber() - CMD_BACKUP + 1;
    cgi.GetUserCmd(cmdNum, &cmd);
    if (!cg.snap || cmd.serverTime <= cg.snap->ps.commandTime
        || cmd.serverTime > cg.time) { // special check for map_restart
        return;
    }

    // blink it
    if ((cg.time >> 9) & 1) {
        return;
    }

    handle = cgi.R_RegisterShader("gfx/2d/net.tga");
    w      = cgi.R_GetShaderWidth(handle) * cgs.uiHiResScale[0];
    h      = cgi.R_GetShaderHeight(handle) * cgs.uiHiResScale[1];
    x      = ((float)cgs.glconfig.vidWidth - w) * 0.5;
    y      = (float)cgs.glconfig.vidHeight - h;

    cgi.R_DrawStretchPic(x, y, w, h, 0, 0, 1, 1, handle);
}

#define MAX_LAGOMETER_PING  900
#define MAX_LAGOMETER_RANGE 300

/*
==============
CG_DrawLagometer
==============
*/
void CG_DrawLagometer(void)
{
    int   a, i;
    float v;
    float ax, ay, aw, ah, mid, range;
    int   color;
    float vscale;

    if (!cg_lagometer->integer) {
        CG_DrawDisconnect();
        return;
    }

    //
    // draw the graph
    //
    ax = 272.0;
    ay = 432.0;
    aw = 96.0;
    ah = 48.0;
    CG_AdjustFrom640(&ax, &ay, &aw, &ah);

    cgi.R_SetColor(NULL);
    cgi.R_DrawStretchPic(ax, ay, aw, ah, 0, 0, 1, 1, cgs.media.lagometerShader);

    color = -1;
    range = ah / 3;
    mid   = ay + range;

    vscale = range / MAX_LAGOMETER_RANGE;

    // draw the frame interpoalte / extrapolate graph
    for (a = 0; a < aw; a++) {
        i = (lagometer.frameCount - 1 - a) & (LAG_SAMPLES - 1);
        v = lagometer.frameSamples[i];
        v *= vscale;
        if (v > 0) {
            if (color != 1) {
                color = 1;
                cgi.R_SetColor(g_color_table[ColorIndex(COLOR_YELLOW)]);
            }
            if (v > range) {
                v = range;
            }
            cgi.R_DrawBox(ax + aw - a, mid - v, 1, v);
        } else if (v < 0) {
            if (color != 2) {
                color = 2;
                cgi.R_SetColor(g_color_table[ColorIndex(COLOR_BLUE)]);
            }
            v = -v;
            if (v > range) {
                v = range;
            }
            cgi.R_DrawBox(ax + aw - a, mid, 1, v);
        }
    }

    // draw the snapshot latency / drop graph
    range  = ah / 2;
    vscale = range / MAX_LAGOMETER_PING;

    for (a = 0; a < aw; a++) {
        i = (lagometer.snapshotCount - 1 - a) & (LAG_SAMPLES - 1);
        v = lagometer.snapshotSamples[i];
        if (v > 0) {
            if (lagometer.snapshotFlags[i] & SNAPFLAG_RATE_DELAYED) {
                if (color != 5) {
                    color = 5; // YELLOW for rate delay
                    cgi.R_SetColor(g_color_table[ColorIndex(COLOR_YELLOW)]);
                }
            } else {
                if (color != 3) {
                    color = 3;
                    cgi.R_SetColor(g_color_table[ColorIndex(COLOR_GREEN)]);
                }
            }
            v = v * vscale;
            if (v > range) {
                v = range;
            }
            cgi.R_DrawBox(ax + aw - a, ay + ah - v, 1, v);
        } else if (v < 0) {
            if (color != 4) {
                color = 4; // RED for dropped snapshots
                cgi.R_SetColor(g_color_table[ColorIndex(COLOR_RED)]);
            }
            cgi.R_DrawBox(ax + aw - a, ay + ah - range, 1, range);
        }
    }

    cgi.R_SetColor(NULL);

    CG_DrawDisconnect();
}

static void CG_DrawPauseIcon()
{
    qhandle_t handle;
    float     x, y, w, h;

    if (paused->integer == 2) {
        // [HZM escmenu] 2 = the menu pause (Com_FakePause). The stock menus that set it were fullscreen and hid the
        // game view; the single-player ESC board keeps the frozen game on screen, and the icon peeked out under it.
        return;
    } else if (paused->integer) {
        handle = cgs.media.pausedShader;
    } else {
        if (cg.predicted_player_state.pm_flags & PMF_LEVELEXIT) {
            // blink it
            if ((cg.time >> 9) & 1) {
                return;
            }
            handle = cgs.media.levelExitShader;
        } else {
            return;
        }
    }
    w = cgi.R_GetShaderWidth(handle);
    h = cgi.R_GetShaderHeight(handle);
    if (cg.snap && cg.snap->ps.blend[3] > 0) {
        y = cgs.glconfig.vidHeight * 0.45f - h / 2.f;
    } else {
        y = cgs.glconfig.vidHeight * 0.75f - h / 2.f;
    }
    x = (cgs.glconfig.vidWidth - w) / 2.f;

    cgi.R_SetColor(colorWhite);
    cgi.R_DrawStretchPic(x, y, w * cgs.uiHiResScale[0], h * cgs.uiHiResScale[1], 0, 0, 1, 1, handle);
}

static void CG_DrawServerLag()
{
    float     x, y;
    float     w, h;
    qhandle_t handle;

    if (!cg_drawsvlag->integer) {
        return;
    }

    if (!developer->integer && !cgs.gametype) {
        return;
    }

    if (!cgs.serverLagTime) {
        return;
    }

    if (cg.time - cgs.serverLagTime > 3000) {
        return;
    }

    // blink it
    if ((cg.time >> 9) & 1) {
        return;
    }

    handle = cgi.R_RegisterShader("gfx/2d/slowserver");
    w      = (float)cgi.R_GetShaderWidth(handle) * cgs.uiHiResScale[0] / 4;
    h      = (float)cgi.R_GetShaderHeight(handle) * cgs.uiHiResScale[1] / 4;
    x      = ((float)cgs.glconfig.vidWidth - w) / 2;
    y      = (float)cgs.glconfig.vidHeight - h;
    cgi.R_DrawStretchPic(x, y, w, h, 0.0, 0.0, 1.0, 1.0, handle);
}

/*
==============
CG_DrawIcons
==============
*/
void CG_DrawIcons(void)
{
    if (!cg_hud->integer) {
        return;
    }

    CG_DrawPauseIcon();
    CG_DrawServerLag();
}

void CG_DrawOverlayTopBottom(qhandle_t handleTop, qhandle_t handleBottom, float fAlpha)
{
    int    iHalfWidth;
    int    iWidthOffset;
    vec4_t color;

    color[0] = 1.0;
    color[1] = 1.0;
    color[2] = 1.0;
    color[3] = fAlpha;
    cgi.R_SetColor(color);

    iHalfWidth   = cgs.glconfig.vidHeight >> 1;
    iWidthOffset = (cgs.glconfig.vidWidth - cgs.glconfig.vidHeight) >> 1;

    cgi.R_DrawStretchPic(iWidthOffset, 0.0, iHalfWidth, iHalfWidth, 1.0, 0.0, 0.0, 1.0, handleTop);
    cgi.R_DrawStretchPic(iWidthOffset + iHalfWidth, 0.0, iHalfWidth, iHalfWidth, 0.0, 0.0, 1.0, 1.0, handleTop);
    cgi.R_DrawStretchPic(iWidthOffset, iHalfWidth, iHalfWidth, iHalfWidth, 1.0, 0.0, 0.0, 1.0, handleBottom);
    cgi.R_DrawStretchPic(
        iWidthOffset + iHalfWidth, iHalfWidth, iHalfWidth, iHalfWidth, 0.0, 0.0, 1.0, 1.0, handleBottom
    );

    color[0] = 0.0;
    color[1] = 0.0;
    color[2] = 0.0;
    cgi.R_SetColor(color);

    cgi.R_DrawStretchPic(0.0, 0.0, iWidthOffset, cgs.glconfig.vidHeight, 0.0, 0.0, 1.0, 1.0, cgs.media.lagometerShader);
    cgi.R_DrawStretchPic(
        cgs.glconfig.vidWidth - iWidthOffset,
        0.0,
        iWidthOffset,
        cgs.glconfig.vidHeight,
        0.0,
        0.0,
        1.0,
        1.0,
        cgs.media.lagometerShader
    );
}

void CG_DrawOverlayMiddle(qhandle_t handle, float fAlpha)
{
    int    iHalfWidth;
    int    iWidthOffset;
    vec4_t color;

    color[0] = 1.0;
    color[1] = 1.0;
    color[2] = 1.0;
    color[3] = fAlpha;
    cgi.R_SetColor(color);

    iHalfWidth   = cgs.glconfig.vidHeight >> 1;
    iWidthOffset = (cgs.glconfig.vidWidth - cgs.glconfig.vidHeight) >> 1;

    cgi.R_DrawStretchPic(iWidthOffset, 0.0, iHalfWidth, iHalfWidth, 0.0, 0.0, 1.0, 1.0, handle);
    cgi.R_DrawStretchPic(iWidthOffset + iHalfWidth, 0.0, iHalfWidth, iHalfWidth, 1.0, 0.0, 0.0, 1.0, handle);
    cgi.R_DrawStretchPic(iWidthOffset, iHalfWidth, iHalfWidth, iHalfWidth, 0.0, 1.0, 1.0, 0.0, handle);
    cgi.R_DrawStretchPic(iWidthOffset + iHalfWidth, iHalfWidth, iHalfWidth, iHalfWidth, 1.0, 1.0, 0.0, 0.0, handle);

    // [2026-08-21] DO NOT "FIX" THESE PILLARS WITHOUT READING THIS.
    //
    // They look like a hardcoded opaque black letterbox - (vidWidth - vidHeight)/2 per side, 420px
    // each at 1920x1080 - and an audit of this function reported exactly that. It is WRONG.
    // cgs.media.lagometerShader is "gfx/2d/blank", whose shader declares:
    //     blendFunc GL_SRC_ALPHA GL_ONE_MINUS_SRC_ALPHA
    //     alphaGen oneMinusVertex        <- INVERTED
    // and color[3] is still fAlpha here, left over from the overlay draw above. So the rendered
    // alpha is (1 - fAlpha): at full zoom the pillars are fully TRANSPARENT, and they are only
    // visible while the scope fades in and out. There is no 44% of black screen to reclaim.
    //
    // Which means the real reason a scope does not show a proper surround is NOT these quads - it is
    // that the scene is rendered ONCE, at the zoomed fov, so the periphery is magnified exactly as
    // much as the lens. Fixing that needs a second scene render at normal fov with the zoomed image
    // composited into a circular mask. Do that; do not touch these.
    // [bug-3462] CORRECTION, measured: in this engine a 2D quad's vertex alpha is NOT the R_SetColor alpha
    // (an explicit alphaGen vertex stage drew a reticle at 1 - fade), so oneMinusVertex here draws at fAlpha and
    // these pillars ARE opaque black at full zoom (G:/mohaa-scopes run s2b). The modern scope view
    // (cg_hzmscope.c) replaces this path for every rifle scope; binoculars still come through here.
    color[0] = 0.0;
    color[1] = 0.0;
    color[2] = 0.0;
    cgi.R_SetColor(color);

    cgi.R_DrawStretchPic(0.0, 0.0, iWidthOffset, cgs.glconfig.vidHeight, 0.0, 0.0, 1.0, 1.0, cgs.media.lagometerShader);
    cgi.R_DrawStretchPic(
        cgs.glconfig.vidWidth - iWidthOffset,
        0.0,
        iWidthOffset,
        cgs.glconfig.vidHeight,
        .0,
        0.0,
        1.0,
        1.0,
        cgs.media.lagometerShader
    );
}

void CG_DrawOverlayFullScreen(qhandle_t handle, float fAlpha)
{
    int    iHalfWidth, iHalfHeight;
    vec4_t color;

    color[0] = 1.0;
    color[1] = 1.0;
    color[2] = 1.0;
    color[3] = fAlpha;
    cgi.R_SetColor(color);

    iHalfHeight = cgs.glconfig.vidHeight >> 1;
    iHalfWidth  = cgs.glconfig.vidWidth >> 1;

    cgi.R_DrawStretchPic(0.0, 0.0, iHalfWidth, iHalfHeight, 0.0, 0.0, 1.0, 1.0, handle);
    cgi.R_DrawStretchPic(iHalfWidth, 0.0, iHalfWidth, iHalfHeight, 1.0, 0.0, 0.0, 1.0, handle);
    cgi.R_DrawStretchPic(0.0, iHalfHeight, iHalfWidth, iHalfHeight, 0.0, 1.0, 1.0, 0.0, handle);
    cgi.R_DrawStretchPic(iHalfWidth, iHalfHeight, iHalfWidth, iHalfHeight, 1.0, 1.0, 0.0, 0.0, handle);
}

void CG_DrawZoomOverlay()
{
    static int   zoomType;
    static float fAlpha;
    const char  *weaponstring;
    qboolean     bDrawOverlay;

    weaponstring = "";
    bDrawOverlay = qtrue;

    if (!cg.snap) {
        return;
    }

    if (cg.snap->ps.activeItems[1] >= 0) {
        weaponstring = CG_ConfigString(CS_WEAPONS + cg.snap->ps.activeItems[1]);
    }

    // [user 2026-08-21] VARIANT-SAFE: a binocular or camera skin variant would otherwise fall
    // through to the default zoom type.
    {
        static char vb[64];
        if (CoopStripSkinSuffix(weaponstring, vb, sizeof(vb))) {
            weaponstring = vb;
        }
    }
    // [user 2026-08-21] "Im seeing the texture over my screen problem we once solved before."
    //
    // bDrawOverlay is initialised qtrue above and ONLY the final else-branch ever clears it, so the
    // Spy Camera / Binoculars / Bombing Run arms below drew their overlay whenever that item was the
    // ACTIVE ITEM - not while actually looking through it. Binoculars and the coop Bombing Run reward
    // take the FULL-SCREEN overlay (zoomType 3), so simply having one selected pasted a texture over
    // the whole view and left it there.
    //
    // The variant-safe strip added directly above widened the blast radius the same day: a binocular
    // SKIN VARIANT used to fail the whole-string compare and fall through to the else-branch, which is
    // INZOOM-gated and therefore behaved correctly by accident. Stripping the suffix made variants
    // match here and inherit the ungated path.
    //
    // This is a ZOOM overlay, so gate every type on actually being zoomed. The generic arm keeps its
    // extra <= 30 test (that distinguishes a rifle scope from a wide binocular fov); the dedicated
    // arms only need "is the zoom live at all".
    if (!cg.snap->ps.stats[STAT_INZOOM]) {
        bDrawOverlay = qfalse;
    } else if (!Q_stricmp(weaponstring, "Spy Camera")) {
        zoomType = 2;
    } else if (!Q_stricmp(weaponstring, "Binoculars") || !Q_stricmp(weaponstring, "Bombing Run")) {
        // HZM coop: the "Bombing Run" weapon is a binoculars reskin - use the
        // full-screen binocular overlay instead of the generic sniper scope.
        zoomType = 3;
    } else {
        if (cg.snap->ps.stats[STAT_INZOOM] && cg.snap->ps.stats[STAT_INZOOM] <= 30) {
            if (!Q_stricmp(weaponstring, "KAR98 - Sniper")) {
                zoomType = 1;
            } else {
                zoomType = 0;
            }
        } else {
            bDrawOverlay = qfalse;
        }
    }

    // HZM coop [bug-3462] modern scope view: every rifle scope draws its own optic (cg_hzmscope.c); the retail
    // overlay below stays for binoculars, the Spy Camera, the Bombing Run, and cg_hzmScope 0.
    if (CG_HzmScopeDraw2D()) {
        fAlpha = 0.0f;
        return;
    }

    if (bDrawOverlay) {
        fAlpha += cg.frametime * 0.015;
        if (fAlpha > 1.0) {
            fAlpha = 1.0;
        }
    } else {
        fAlpha -= cg.frametime * 0.015;
        if (fAlpha < 0.0) {
            fAlpha = 0.0;
        }

        if (!fAlpha) {
            return;
        }
    }

    switch (zoomType) {
    case 1:
        CG_DrawOverlayTopBottom(cgs.media.kar98TopOverlayShader, cgs.media.kar98BottomOverlayShader, fAlpha);
        break;
    case 3:
        CG_DrawOverlayFullScreen(cgs.media.binocularsOverlayShader, fAlpha);
        break;
    default:
        CG_DrawOverlayMiddle(cgs.media.zoomOverlayShader, fAlpha);
        break;
    }
}

void CG_HudDrawShader(int iInfo)
{
    if (CG_HdFamilyFromShader(cgi.HudDrawElements[iInfo].shaderName) >= 0) {
        // HZM coop hdring: a hold-progress element is drawn procedurally; its handle only marks it visible
        cgi.HudDrawElements[iInfo].hShader = CG_HdRampShader();
    } else if (cgi.HudDrawElements[iInfo].shaderName[0]) {
        cgi.HudDrawElements[iInfo].hShader = cgi.R_RegisterShaderNoMip(cgi.HudDrawElements[iInfo].shaderName);
    } else {
        cgi.HudDrawElements[iInfo].hShader = 0;
    }
}

void CG_HudDrawFont(int iInfo)
{
    if (cgi.HudDrawElements[iInfo].fontName[0]) {
        cgi.HudDrawElements[iInfo].pFont = cgi.R_LoadFont(cgi.HudDrawElements[iInfo].fontName);
    } else {
        cgi.HudDrawElements[iInfo].pFont = nullptr;
    }
}

void CG_RefreshHudDrawElements()
{
    int i;

    for (i = 0; i < MAX_HUDDRAW_ELEMENTS; ++i) {
        CG_HudDrawShader(i);
        CG_HudDrawFont(i);
    }
}

/*
HZM coop [text sweep 2026-10-19, bug-4093] STYLED SCRIPT TEXT. Every scripted huddraw / ihuddraw STRING in a coop session
is drawn here by one rule instead of by edits to ~600 script lines:
 - SIZE: a 640x480 "virtual" string was scaled by vid/480 (2.25x at 1080p) with a different font each; every string now
   uses u = vidHeight / 500 (one scale for all screens) times its tier.
 - TIER: body = verdana-12 (courier / verdana-10 too; a plain verdana-14 at 0.9) ~16 px cap at 1080p; headline = facfont /
   handle / delima -> verdana-14 x1.4 ~26 px; urgent alert = a red / orange string -> verdana-14 x1.7 ~31 px.
   marlett (symbol font) and the debrief / rank card slots (62-73, 127-134) are left alone.
 - ANCHOR: the string keeps the centre line (x for centred / right aligned text, y always) it had in its ORIGINAL
   font, so a script that centred "PROMOTED" by hand still looks centred.
 - LEGIBILITY: a 1 px black shadow at 0.8 of the string's own (faded) alpha.
Not applied to the lobby and briefing maps (their layout was drawn for the original sizes), while the HUD is hidden by a
cinematic / credits roll / intermission (titles keep their authored look), or outside a coop session.
coop_hudTextStyle 0 turns the whole rule off.
*/
static cvar_t       *s_cvTextStyle;
static cvar_t       *s_cvTextSess;
static fontheader_t *s_fHeadline;
static fontheader_t *s_fBody;

static qboolean CG_CoopCineHudActive(void); // defined with the cinematic hold below

static qboolean CG_HudTextStyleOn(void)
{
    if (!s_cvTextStyle) {
        s_cvTextStyle = cgi.Cvar_Get("coop_hudTextStyle", "1", CVAR_ARCHIVE);
        s_cvTextSess  = cgi.Cvar_Get("coop_isCoopSession", "0", 0);
    }
    if (!s_cvTextStyle->integer || !s_cvTextSess->integer) {
        return qfalse;
    }
    if (strstr(cgs.mapname, "briefing/") || strstr(cgs.mapname, "co_lobby")) {
        return qfalse;
    }
    // a cinematic / credits roll / intermission hides the HUD: the scripted text there IS the picture (titles), keep it as authored
    if (!cg.snap || (cg.snap->ps.pm_flags & (PMF_NO_HUD | PMF_INTERMISSION))) {
        return qfalse;
    }
    return qtrue;
}

// A string that sits ON a panel (a baked card / service-record page drawn in the same 640x480 frame) must keep
// scaling with that panel, or it shrinks to a stamp in the middle of a big card at 1080p. The pixel rects of the
// visible panel-sized shader elements are collected once per frame (not full-screen curtains: those are backdrops).
#define HUD_MAX_PANELS 8
static float s_panelRect[HUD_MAX_PANELS][4];
static int   s_nPanels;

static qboolean CG_HudElemPixelRect(int i, float *px, float *py, float *pw, float *ph)
{
    float fX = cgi.HudDrawElements[i].iX, fY = cgi.HudDrawElements[i].iY;
    float fW = cgi.HudDrawElements[i].iWidth, fH = cgi.HudDrawElements[i].iHeight;
    float sx, sy;

    if (cgi.HudDrawElements[i].bVirtualScreen) {
        sx = cgs.glconfig.vidWidth / 640.0f;
        sy = cgs.glconfig.vidHeight / 480.0f;
        if (cgi.HudDrawElements[i].iHorizontalAlign == HUD_ALIGN_X_CENTER) {
            fX += 320.0f - fW * 0.5f;
        } else if (cgi.HudDrawElements[i].iHorizontalAlign == HUD_ALIGN_X_RIGHT) {
            fX += 640.0f;
        }
        if (cgi.HudDrawElements[i].iVerticalAlign == HUD_ALIGN_Y_CENTER) {
            fY += 240.0f - fH * 0.5f;
        } else if (cgi.HudDrawElements[i].iVerticalAlign == HUD_ALIGN_Y_BOTTOM) {
            fY += 480.0f;
        }
    } else {
        sx = cgs.uiHiResScale[0];
        sy = cgs.uiHiResScale[1];
        fX *= sx;
        fY *= sy;
        fW *= sx;
        fH *= sy;
        if (cgi.HudDrawElements[i].iHorizontalAlign == HUD_ALIGN_X_CENTER) {
            fX += cgs.glconfig.vidWidth * 0.5f - fW * 0.5f;
        } else if (cgi.HudDrawElements[i].iHorizontalAlign == HUD_ALIGN_X_RIGHT) {
            fX += cgs.glconfig.vidWidth;
        }
        if (cgi.HudDrawElements[i].iVerticalAlign == HUD_ALIGN_Y_CENTER) {
            fY += cgs.glconfig.vidHeight * 0.5f - fH * 0.5f;
        } else if (cgi.HudDrawElements[i].iVerticalAlign == HUD_ALIGN_Y_BOTTOM) {
            fY += cgs.glconfig.vidHeight;
        }
        sx = sy = 1.0f;
    }
    *px = fX * sx;
    *py = fY * sy;
    *pw = fW * sx;
    *ph = fH * sy;
    return qtrue;
}

static void CG_HudCollectPanels(void)
{
    const float W = (float)cgs.glconfig.vidWidth, H = (float)cgs.glconfig.vidHeight;
    int         i;
    float       x, y, w, h;

    s_nPanels = 0;
    for (i = 0; i < MAX_HUDDRAW_ELEMENTS && s_nPanels < HUD_MAX_PANELS; i++) {
        if (cgi.HudDrawElements[i].string[0] || !cgi.HudDrawElements[i].hShader || cgi.HudDrawElements[i].vColor[3] < 0.05f) {
            continue;
        }
        CG_HudElemPixelRect(i, &x, &y, &w, &h);
        if (w >= 0.31f * W && h >= 0.21f * H && w * h < 0.6f * W * H) {
            s_panelRect[s_nPanels][0] = x;
            s_panelRect[s_nPanels][1] = y;
            s_panelRect[s_nPanels][2] = w;
            s_panelRect[s_nPanels][3] = h;
            s_nPanels++;
        }
    }
}

static qboolean CG_HudPointOnPanel(float x, float y)
{
    int k;

    for (k = 0; k < s_nPanels; k++) {
        if (x >= s_panelRect[k][0] && x <= s_panelRect[k][0] + s_panelRect[k][2] && y >= s_panelRect[k][1]
            && y <= s_panelRect[k][1] + s_panelRect[k][3]) {
            return qtrue;
        }
    }
    return qfalse;
}

// returns qfalse when the string should be drawn the old way (symbol font, unknown font metrics)
static qboolean CG_HudDrawStyledString(int i, float fX, float fY, qboolean bVirtual, const float *vColor, const vec2_t virtualScale)
{
    const char   *fn   = cgi.HudDrawElements[i].fontName;
    const char   *txt  = cgi.LV_ConvertString(cgi.HudDrawElements[i].string);
    fontheader_t *of   = cgi.HudDrawElements[i].pFont ? cgi.HudDrawElements[i].pFont : cgs.media.hudDrawFont;
    fontheader_t *nf   = of;
    float         mult = 1.0f;
    vec2_t        os, ns, hu;
    float         ow, oh, nw, nh, ox, oy, x, y, sh;
    vec4_t        shadow;

    if (!Q_stricmpn(fn, "marlett", 7)) {
        return qfalse;
    }
    if (!s_fHeadline) {
        s_fHeadline = cgi.R_LoadFont("verdana-14");
        s_fBody     = cgi.R_LoadFont("verdana-12");
    }
    // slots of the debrief / rank card (xp.scr 62-73, 127-134): sized in bug-4004, left exactly as authored
    if ((i >= 62 && i <= 73) || (i >= 127 && i <= 134)) {
        return qfalse;
    }
    // tiers, in feed-relative units: u = vidHeight / 500 (2.16 at 1080p, 1.44 at 720p, 1.54 at 1024x768) - the same
    // resolution scaling for every screen; cap heights at 1080p: body ~16 px, headline ~26 px, urgent alert ~31 px
    //   body     verdana-12 (courier, verdana-10 too) x1.0, a plain verdana-14 x0.9
    //   headline facfont / handle / delima -> verdana-14 x1.4
    //   alert    a red / orange string (r > 0.8, g < 0.6, b < 0.5) -> verdana-14 x1.7
    {
        float u = cgs.glconfig.vidHeight / 500.0f;
        hu[0] = hu[1] = u;
        if (vColor[0] > 0.8f && vColor[1] < 0.6f && vColor[2] < 0.5f) {
            nf   = s_fHeadline;
            mult = 1.7f;
        } else if (!Q_stricmpn(fn, "facfont", 7) || !Q_stricmpn(fn, "handle", 6) || !Q_stricmpn(fn, "delima", 6)) {
            nf   = s_fHeadline;
            mult = 1.4f;
        } else if (!Q_stricmpn(fn, "courier", 7) || !Q_stricmpn(fn, "verdana-10", 10) || !Q_stricmpn(fn, "verdana-12", 10)) {
            nf = s_fBody;
        } else {
            mult = 0.9f; // verdana-14 / default
        }
    }
    if (!of || !nf || !of->sgl[0] || !nf->sgl[0] || of->sgl[0]->height <= 0.0f || nf->sgl[0]->height <= 0.0f) {
        return qfalse;
    }
    if (bVirtual) {
        os[0] = virtualScale[0];
        os[1] = virtualScale[1];
        ox    = fX * virtualScale[0];
        oy    = fY * virtualScale[1];
    } else {
        os[0] = cgs.uiHiResScale[0];
        os[1] = cgs.uiHiResScale[1];
        ox    = fX;
        oy    = fY;
    }
    if (CG_HudPointOnPanel(ox, oy)) {
        // on a panel: keep the string's pixel height (it scales with the card), only the face changes
        ns[0] = os[0] * of->sgl[0]->height / nf->sgl[0]->height;
        ns[1] = os[1] * of->sgl[0]->height / nf->sgl[0]->height;
    } else {
        ns[0] = hu[0] * mult;
        ns[1] = hu[1] * mult;
    }

    ow = (float)cgi.UI_FontStringWidth(of, txt, -1) * os[0];
    oh = of->sgl[0]->height * os[1];
    nw = (float)cgi.UI_FontStringWidth(nf, txt, -1) * ns[0];
    nh = nf->sgl[0]->height * ns[1];

    x = ox;
    if (cgi.HudDrawElements[i].iHorizontalAlign == HUD_ALIGN_X_CENTER) {
        x = ox + (ow - nw) * 0.5f;
    } else if (cgi.HudDrawElements[i].iHorizontalAlign == HUD_ALIGN_X_RIGHT) {
        x = ox + (ow - nw);
    }
    y = oy + (oh - nh) * 0.5f;
    // never under the compass bar: a string that would overlap its strip (centre, 0.42W wide) starts 6 px below the band
    {
        static cvar_t *s_cvBand;
        float          band, cw, half, cx = cgs.glconfig.vidWidth * 0.5f;

        if (!s_cvBand) {
            s_cvBand = cgi.Cvar_Get("coop_compassBarLive", "0", 0);
        }
        band = (float)s_cvBand->integer;
        cw   = (0.42f * cgs.glconfig.vidWidth < 0.75f * cgs.glconfig.vidHeight) ? 0.42f * cgs.glconfig.vidWidth : 0.75f * cgs.glconfig.vidHeight;
        half = cw * 0.5f;
        if (band > 0.0f && y < band + 6.0f && y + nh > 0.0f && x + nw > cx - half && x < cx + half) {
            y = band + 6.0f;
        }
    }
    x = (float)(int)(x + 0.5f);
    y = (float)(int)(y + 0.5f);

    sh        = (hu[1] > 1.4f) ? (float)(int)(hu[1] * 0.75f + 0.5f) : 1.0f;
    shadow[0] = shadow[1] = shadow[2] = 0.0f;
    shadow[3] = vColor[3] * 0.8f;
    cgi.R_SetColor(shadow);
    cgi.R_DrawString(nf, txt, (x + sh) / ns[0], (y + sh) / ns[1], -1, ns);
    cgi.R_SetColor(vColor);
    cgi.R_DrawString(nf, txt, x / ns[0], y / ns[1], -1, ns);
    return qtrue;
}

// HZM coop [v1.10.63 dailies] ASPECT-CORRECT VIRTUAL HUDDRAW. A virtual (640x480) ihuddraw element is stretched to the
// screen on both axes, so at 16:9 / 21:9 text and art come out 1.33x / 1.75x too wide. The wire has one bit for the mode
// (bVirtualScreen), so the server names the slots that want the other behaviour in the client cvar coop_hudAspect
// ("76-78,84-87,156-175", set by coop_mod/daily.scr): those are scaled UNIFORMLY by vidHeight/480 and anchored to the
// edge their alignment names (right-aligned = offset from the real right edge). At 4:3 the result is identical to the
// stretched path. An older cgame ignores the cvar and draws them stretched, exactly as before.
static qboolean CG_HudAspectSlot(int i)
{
    static cvar_t       *pAsp = NULL;
    static int           iMod = -1;
    static unsigned char mask[MAX_HUDDRAW_ELEMENTS];

    if (!pAsp) {
        pAsp = cgi.Cvar_Get("coop_hudAspect", "", 0);
    }
    if (pAsp->modificationCount != iMod) {
        const char *c = pAsp->string;
        iMod          = pAsp->modificationCount;
        memset(mask, 0, sizeof(mask));
        while (*c) {
            int a = 0, z;
            while (*c && (*c < '0' || *c > '9')) {
                c++;
            }
            if (!*c) {
                break;
            }
            while (*c >= '0' && *c <= '9') {
                a = a * 10 + (*c++ - '0');
            }
            z = a;
            if (*c == '-') {
                c++;
                z = 0;
                while (*c >= '0' && *c <= '9') {
                    z = z * 10 + (*c++ - '0');
                }
            }
            for (; a <= z && a < MAX_HUDDRAW_ELEMENTS; a++) {
                if (a >= 0) {
                    mask[a] = 1;
                }
            }
        }
    }
    return (i >= 0 && i < MAX_HUDDRAW_ELEMENTS && mask[i]) ? qtrue : qfalse;
}

void CG_HudDrawElements()
{
    int    i;
    float  fX, fY;
    float  fWidth, fHeight;
    vec2_t virtualScale;
    qboolean bCineHold;

    if (!cg_huddraw_force->integer && !cg_hud->integer) {
        return;
    }
    // HZM coop: cutscene HUD hold (coop_mod/cutscene.scr::cut_lock pokes coop_cineHud): every scripted huddraw / ihuddraw
    // element (rank star, carried-item icons, cards ...) is hidden while CG_CoopCineHudActive holds (self-expiring, consumed
    // from the cvar there) and comes back with it - the script state is untouched
    // [bug-4406, user 2026-10-26 "tap F to fight the current is gone"] the hold hides every scripted element EXCEPT the
    // QTE prompt slots 124-126 (m3l1a coop_qteBar: plate, fill, "Tap F to fight the current"). coop_cineHudLoop holds
    // this hide for the whole boat ride and the underwater struggle is INSIDE it, so since the hold began covering
    // ihuddraw (2026-10-20) the bar and its words were never drawn. Those three slots are the only thing the player
    // must see to play the beat; they are drawn by no one else.
    bCineHold = CG_CoopCineHudActive();

    virtualScale[0] = cgs.glconfig.vidWidth / 640.0;
    virtualScale[1] = cgs.glconfig.vidHeight / 480.0;
    qboolean bTextStyle = CG_HudTextStyleOn();
    if (bTextStyle) {
        CG_HudCollectPanels();
    }

    for (i = 0; i < MAX_HUDDRAW_ELEMENTS; i++) {
        if (bCineHold && (i < 124 || i > 126)) {
            continue;
        }
        if (CG_DemoEdHudSlotHidden(i)) { // HZM coop [v1.10.57] demo objectives toggle (4)
            continue;
        }
        if ((!cgi.HudDrawElements[i].hShader && !cgi.HudDrawElements[i].string[0])
            || !cgi.HudDrawElements[i].vColor[3]) {
            // skip invisible elements
            CG_HdHoldReset(i);   // HZM coop hdring: a hidden hold bar restarts its fill ease
            continue;
        }

        fX      = cgi.HudDrawElements[i].iX;
        fY      = cgi.HudDrawElements[i].iY;
        fWidth  = cgi.HudDrawElements[i].iWidth;
        fHeight = cgi.HudDrawElements[i].iHeight;

        if (cgi.HudDrawElements[i].bVirtualScreen && CG_HudAspectSlot(i)) {
            // HZM coop [v1.10.63 dailies] aspect-correct path (CG_HudAspectSlot)
            float  fS = cgs.glconfig.vidHeight / 480.0f;
            vec2_t vAs;
            vec4_t vCol;
            vAs[0] = vAs[1] = fS;
            fX *= fS;
            fY *= fS;
            fWidth *= fS;
            fHeight *= fS;
            if (cgi.HudDrawElements[i].iHorizontalAlign == HUD_ALIGN_X_CENTER) {
                fX += cgs.glconfig.vidWidth * 0.5f - fWidth * 0.5f;
            } else if (cgi.HudDrawElements[i].iHorizontalAlign == HUD_ALIGN_X_RIGHT) {
                fX += cgs.glconfig.vidWidth;
            }
            if (cgi.HudDrawElements[i].iVerticalAlign == HUD_ALIGN_Y_CENTER) {
                fY += cgs.glconfig.vidHeight * 0.5f - fHeight * 0.5f;
            } else if (cgi.HudDrawElements[i].iVerticalAlign == HUD_ALIGN_Y_BOTTOM) {
                fY += cgs.glconfig.vidHeight;
            }
            Vector4Copy(cgi.HudDrawElements[i].vColor, vCol);
            if (i < 100) {
                vCol[3] *= s_hudFadeShown;
            }
            cgi.R_SetColor(vCol);
            if (cgi.HudDrawElements[i].string[0]) {
                fontheader_t *pFont = cgi.HudDrawElements[i].pFont;
                // the styled path takes the anchor in virtual units and multiplies by the scale it is given
                if (!(bTextStyle && CG_HudDrawStyledString(i, fX / fS, fY / fS, qtrue, vCol, vAs))) {
                    if (!pFont) {
                        pFont = cgs.media.hudDrawFont;
                    }
                    cgi.R_DrawString(pFont, cgi.LV_ConvertString(cgi.HudDrawElements[i].string), fX / fS, fY / fS, -1, vAs);
                }
            } else {
                cgi.R_DrawStretchPic(fX, fY, fWidth, fHeight, 0.0, 0.0, 1.0, 1.0, cgi.HudDrawElements[i].hShader);
            }
            cgi.R_SetColor(NULL);
            continue;
        }

        if (!cgi.HudDrawElements[i].bVirtualScreen) {
            fWidth *= cgs.uiHiResScale[0];
            fHeight *= cgs.uiHiResScale[1];
            fX *= cgs.uiHiResScale[0];
            fY *= cgs.uiHiResScale[1];
        }

        if (cgi.HudDrawElements[i].iHorizontalAlign == HUD_ALIGN_X_CENTER) {
            if (cgi.HudDrawElements[i].bVirtualScreen) {
                fX += 320.0 - fWidth * 0.5;
            } else {
                fX += cgs.glconfig.vidWidth * 0.5 - fWidth * 0.5;
            }
        } else if (cgi.HudDrawElements[i].iHorizontalAlign == HUD_ALIGN_X_RIGHT) {
            if (cgi.HudDrawElements[i].bVirtualScreen) {
                fX += 640.0;
            } else {
                fX += cgs.glconfig.vidWidth;
            }
        }

        if (cgi.HudDrawElements[i].iVerticalAlign == HUD_ALIGN_Y_CENTER) {
            if (cgi.HudDrawElements[i].bVirtualScreen) {
                fY += 240.0 - fHeight * 0.5;
            } else {
                fY += cgs.glconfig.vidHeight * 0.5 - fHeight * 0.5;
            }
        } else if (cgi.HudDrawElements[i].iVerticalAlign == HUD_ALIGN_Y_BOTTOM) {
            if (cgi.HudDrawElements[i].bVirtualScreen) {
                fY += 480.0;
            } else {
                fY += cgs.glconfig.vidHeight;
            }
        }

        // HZM coop - HUD fade: scripted huddraw chrome (score, reward icons, counters) follows the
        // same activity-driven fade as the health/ammo panels (compass exempt - it is not huddraw).
        // Slots >= 100 are PERSISTENT lobby UI (the bottom-left roster + the top-left control help) and
        // must stay fully visible - they are exempt from the fade.
        vec4_t vFadedCol;
        Vector4Copy(cgi.HudDrawElements[i].vColor, vFadedCol);
        if (i < 100) {
            vFadedCol[3] *= s_hudFadeShown;
        }
        cgi.R_SetColor(vFadedCol);
        if (cgi.HudDrawElements[i].string[0]) {
            fontheader_t *pFont = cgi.HudDrawElements[i].pFont;
            if (bTextStyle
                && CG_HudDrawStyledString(i, fX, fY, cgi.HudDrawElements[i].bVirtualScreen, vFadedCol, virtualScale)) {
                cgi.R_SetColor(NULL);
                continue;
            }
            if (!pFont) {
                pFont = cgs.media.hudDrawFont;
            }

            if (cgi.HudDrawElements[i].bVirtualScreen) {
                cgi.R_DrawString(pFont, cgi.LV_ConvertString(cgi.HudDrawElements[i].string), fX, fY, -1, virtualScale);
            } else {
                cgi.R_DrawString(
                    pFont,
                    cgi.LV_ConvertString(cgi.HudDrawElements[i].string),
                    fX / cgs.uiHiResScale[0],
                    fY / cgs.uiHiResScale[1],
                    -1,
                    cgs.uiHiResScale
                );
            }
        } else {
            if (cgi.HudDrawElements[i].bVirtualScreen) {
                CG_AdjustFrom640(&fX, &fY, &fWidth, &fHeight);
            }

            {
                // HZM coop hdring: hold-progress ring/bar family (cg_hdprogress.c) - same fade as the other scripted chrome
                int hdFam = CG_HdFamilyFromShader(cgi.HudDrawElements[i].shaderName);
                if (hdFam >= 0) {
                    float hdA = cgi.HudDrawElements[i].vColor[3] * (i < 100 ? s_hudFadeAlpha : 1.0f);
                    CG_HdHudElement(i, hdA, hdFam);
                    continue;
                }
            }
            cgi.R_DrawStretchPic(fX, fY, fWidth, fHeight, 0.0, 0.0, 1.0, 1.0, cgi.HudDrawElements[i].hShader);
        }
    }
}

void CG_InitializeObjectives()
{
    int i;

    cg.ObjectivesAlphaTime    = 0.0;
    cg.ObjectivesBaseAlpha    = 0.0;
    cg.ObjectivesDesiredAlpha = 0.0;
    cg.ObjectivesCurrentAlpha = 0.0;

    for (i = 0; i < MAX_OBJECTIVES; i++) {
        cg.Objectives[i].flags   = 0;
        cg.Objectives[i].text[0] = 0;
    }
}

void CG_DrawObjectives()
{
    float        vColor[4];
    float        fX, fY;
    int          iNumObjectives;
    float        fObjectivesTop;
    static float fWidth;
    float        fHeight;
    int          iNumLines[20];
    int          iTotalNumLines;
    int          i;
    int          iCurrentObjective;
    float        fTimeDelta;
    const char  *pszLocalizedText;
    const char  *pszLine;

    iTotalNumLines = 0;
    for (i = CS_OBJECTIVES; i < CS_OBJECTIVES + MAX_OBJECTIVES; ++i) {
        CG_ProcessConfigString(i, qfalse);
    }

    iCurrentObjective         = atoi(CG_ConfigString(CS_CURRENT_OBJECTIVE));
    fTimeDelta                = cg.ObjectivesAlphaTime - cg.time;
    cg.ObjectivesCurrentAlpha = cg.ObjectivesDesiredAlpha;
    if (fTimeDelta > 0) {
        cg.ObjectivesCurrentAlpha =
            (cg.ObjectivesBaseAlpha - cg.ObjectivesDesiredAlpha) * sin(fTimeDelta / (M_PI * 50.f + 2.f))
            + cg.ObjectivesDesiredAlpha;
    }

    if (cg.ObjectivesCurrentAlpha < 0.02) {
        return;
    }

    // Added in 2.0
    //  Get the minimum Y value, it should be below the compass
    fObjectivesTop = cgi.UI_GetObjectivesTop();
    iNumObjectives = 0;

    for (i = 0; i < MAX_OBJECTIVES; i++) {
        if ((cg.Objectives[i].flags == OBJ_FLAG_NONE) || (cg.Objectives[i].flags & OBJ_FLAG_HIDDEN)) {
            continue;
        }

        iNumObjectives++;
        iNumLines[i]     = 0;
        pszLocalizedText = cgi.LV_ConvertString(cg.Objectives[i].text);

        for (pszLine = strchr(pszLocalizedText, '\n'); pszLine; pszLine = strchr(pszLine + 1, '\n')) {
            iNumLines[i]++;
        }

        iTotalNumLines += iNumLines[i];
    }

    fX        = 25.0;
    fY        = fObjectivesTop + 5;
    fWidth    = (float)(iTotalNumLines * 12 + fObjectivesTop + iNumObjectives * 25 + 32) - fY;
    vColor[2] = 0.2f;
    vColor[1] = 0.2f;
    vColor[0] = 0.2f;
    vColor[3] = cg.ObjectivesCurrentAlpha * 0.75;
    cgi.R_SetColor(vColor);
    cgi.R_DrawStretchPic(
        fX,
        fY,
        450.0 * cgs.uiHiResScale[0],
        fWidth * cgs.uiHiResScale[1],
        0.0,
        0.0,
        1.0,
        1.0,
        cgs.media.objectivesBackShader
    );

    fX        = 30.0;
    fY        = fObjectivesTop + 10;
    vColor[0] = 1.0;
    vColor[1] = 1.0;
    vColor[2] = 1.0;
    vColor[3] = cg.ObjectivesCurrentAlpha;
    cgi.R_SetColor(vColor);
    cgi.R_DrawString(
        cgs.media.objectiveFont,
        cgi.LV_ConvertString("Mission Objectives:"),
        fX,
        fY / cgs.uiHiResScale[1],
        -1,
        cgs.uiHiResScale
    );
    fY = fY + 5.0;

    cgi.R_DrawString(
        cgs.media.objectiveFont,
        "_______________________________________________________",
        fX,
        fY / cgs.uiHiResScale[1],
        -1,
        cgs.uiHiResScale
    );
    fHeight = fObjectivesTop + 35 * cgs.uiHiResScale[1];

    for (i = 0; i < MAX_OBJECTIVES; ++i) {
        qhandle_t hBoxShader;

        if ((cg.Objectives[i].flags == OBJ_FLAG_NONE) || (cg.Objectives[i].flags & OBJ_FLAG_HIDDEN)) {
            continue;
        }

        if ((cg.Objectives[i].flags & OBJ_FLAG_CURRENT) != 0) {
            vColor[0]  = 1.0;
            vColor[1]  = 1.0;
            vColor[2]  = 1.0;
            vColor[3]  = cg.ObjectivesCurrentAlpha;
            hBoxShader = cgs.media.uncheckedBoxShader;
        } else if ((cg.Objectives[i].flags & OBJ_FLAG_COMPLETED) != 0) {
            vColor[0]  = 0.75;
            vColor[1]  = 0.75;
            vColor[2]  = 0.75;
            vColor[3]  = cg.ObjectivesCurrentAlpha;
            hBoxShader = cgs.media.checkedBoxShader;
        } else {
            vColor[0]  = 1.0;
            vColor[1]  = 1.0;
            vColor[2]  = 1.0;
            vColor[3]  = cg.ObjectivesCurrentAlpha;
            hBoxShader = cgs.media.uncheckedBoxShader;
        }
        if (i == iCurrentObjective && !(cg.Objectives[i].flags & OBJ_FLAG_COMPLETED)) {
            vColor[0] = 1.0;
            vColor[1] = 1.0;
            vColor[2] = 0.0;
            vColor[3] = cg.ObjectivesCurrentAlpha;
        }

        cgi.R_SetColor(vColor);
        fX = 55.0;
        fY = fHeight;
        cgi.R_DrawString(
            cgs.media.objectiveFont,
            cgi.LV_ConvertString(cg.Objectives[i].text),
            55.0,
            fY / cgs.uiHiResScale[1],
            -1,
            cgs.uiHiResScale
        );

        fX        = 30.0;
        fY        = fHeight;
        vColor[0] = 1.0;
        vColor[1] = 1.0;
        vColor[2] = 1.0;
        vColor[3] = cg.ObjectivesCurrentAlpha;
        cgi.R_SetColor(vColor);
        cgi.R_DrawStretchPic(
            fX * cgs.uiHiResScale[0],
            fY,
            16.0 * cgs.uiHiResScale[0],
            16.0 * cgs.uiHiResScale[1],
            0.0,
            0.0,
            1.0,
            1.0,
            hBoxShader
        );

        fHeight += iNumLines[i] * 12 + 25 * cgs.uiHiResScale[1];
    }
}

static qboolean CG_CoopCineHudActive(void);   // defined with the cinematic hold below

void CG_DrawPlayerTeam()
{
    qhandle_t handle;
    if (!cg_hud->integer) {
        return;
    }
    // HZM coop [user 2026-10-20] the Allied star is persistent chrome that used to ignore drawhud 0 (PMF_NO_HUD) and the
    // cinematic hold, so it stayed on screen through every cutscene-locked scene (U-boat finale). Same gates as the
    // health frame: no HUD, intermission, cinematic hold.
    if (cg.snap && (cg.snap->ps.pm_flags & (PMF_NO_HUD | PMF_INTERMISSION))) {
        return;
    }
    if (CG_CoopCineHudActive()) {
        return;
    }

    if (!cg.snap || cgs.gametype <= GT_FFA) {
        return;
    }

    handle = 0;
    if (cg.snap->ps.stats[STAT_TEAM] == 3) {
        handle = cgi.R_RegisterShader("textures/hud/allies");
    } else if (cg.snap->ps.stats[STAT_TEAM] == 4) {
        handle = cgi.R_RegisterShader("textures/hud/axis");
    }

    if (handle) {
        // HZM coop - HUD fade: the team logo is persistent chrome, follow the fade
        // The badge is a bright, high-contrast stroke on a dark scene: at the same alpha as the dark panels it was still
        // plainly visible when they were gone (mid-fade frames, hudpolish hp9). Colour follows the fade too.
        vec4_t vTeamCol = {1.0f, 1.0f, 1.0f, 1.0f};
        vTeamCol[0] = vTeamCol[1] = vTeamCol[2] = s_hudFadeShown;
        vTeamCol[3] = s_hudFadeShown;
        if (vTeamCol[3] <= 0.02f) {
            return;
        }
        cgi.R_SetColor(vTeamCol);
        cgi.R_DrawStretchPic(
            96.0 * cgs.uiHiResScale[0],
            cgs.glconfig.vidHeight - 46 * cgs.uiHiResScale[1],
            24.0 * cgs.uiHiResScale[0],
            24.0 * cgs.uiHiResScale[1],
            0.0,
            0.0,
            1.0,
            1.0,
            handle
        );
    }
}

void CG_DrawPlayerEntInfo()
{
    int         iClientNum;
    const char *pszClientInfo;
    const char *pszName;
    float       fX, fY;
    float       color[4];
    qhandle_t   handle;

    if (!cg_hud->integer) {
        return;
    }

    if (!cg.snap || cg.snap->ps.stats[STAT_INFOCLIENT] == -1 || !CG_DemoShowNames()) {
        return;
    }

    iClientNum    = cg.snap->ps.stats[STAT_INFOCLIENT];
    handle        = 0;
    pszClientInfo = CG_ConfigString(iClientNum + CS_PLAYERS);
    pszName       = Info_ValueForKey(pszClientInfo, "name");

    color[0] = 0.5;
    color[1] = 1.0;
    color[2] = 0.5;
    color[3] = 1.0;

    fX = 56.0;
    fY = (float)cgs.glconfig.vidHeight * 0.5;

    if (cg.clientinfo[iClientNum].team == TEAM_ALLIES) {
        handle = cgi.R_RegisterShader("textures/hud/allies");
    } else if (cg.clientinfo[iClientNum].team == TEAM_AXIS) {
        handle = cgi.R_RegisterShader("textures/hud/axis");
    }

    if (handle) {
        cgi.R_SetColor(0);
        cgi.R_DrawStretchPic(
            fX, fY, 16.0 * cgs.uiHiResScale[0], 16.0 * cgs.uiHiResScale[1], 0.0, 0.0, 1.0, 1.0, handle
        );
    }

    cgi.R_SetColor(color);
    cgi.R_DrawString(
        cgs.media.hudDrawFont,
        (char *)pszName,
        fX / cgs.uiHiResScale[0] + 24.0,
        fY / cgs.uiHiResScale[1],
        -1,
        cgs.uiHiResScale
    );
    cgi.R_DrawString(
        cgs.media.hudDrawFont,
        va("%i", cg.snap->ps.stats[STAT_INFOCLIENT_HEALTH]),
        fX / cgs.uiHiResScale[0] + 24.0,
        fY / cgs.uiHiResScale[1] + 20.0,
        -1,
        cgs.uiHiResScale
    );
}

void CG_UpdateAttackerDisplay()
{
    int         iClientNum;
    const char *pszClientInfo;
    const char *pszName;
    float       fX, fY;
    float       color[4];

    if (!cg_hud->integer) {
        return;
    }

    if (!cg.snap || cg.snap->ps.stats[STAT_ATTACKERCLIENT] == -1 || !CG_DemoShowNames()) {
        return;
    }

    iClientNum    = cg.snap->ps.stats[STAT_ATTACKERCLIENT];
    pszClientInfo = CG_ConfigString(CS_PLAYERS + iClientNum);
    pszName       = Info_ValueForKey(pszClientInfo, "name");

    color[3] = 1.0;
    fY       = (float)(cgs.glconfig.vidHeight - 90);
    fX       = 56.0;

    if (cgs.gametype > GT_FFA) {
        qhandle_t handle;

        handle = 0;
        if (cg.clientinfo[iClientNum].team == TEAM_ALLIES) {
            handle = cgi.R_RegisterShader("textures/hud/allies");
        } else if (cg.clientinfo[iClientNum].team == TEAM_AXIS) {
            handle = cgi.R_RegisterShader("textures/hud/axis");
        }

        if (handle) {
            cgi.R_SetColor(0);
            cgi.R_DrawStretchPic(
                56.0 * cgs.uiHiResScale[0],
                fY,
                24.0 * cgs.uiHiResScale[0],
                24.0 * cgs.uiHiResScale[1],
                0.0,
                0.0,
                1.0,
                1.0,
                handle
            );
        }

        if ((cg.snap->ps.stats[STAT_TEAM] == TEAM_ALLIES || cg.snap->ps.stats[STAT_TEAM] == TEAM_AXIS)
            && cg.clientinfo[iClientNum].team == cg.snap->ps.stats[STAT_TEAM]) {
            color[0] = 0.5;
            color[1] = 1.0;
            color[2] = 0.5;
        } else {
            color[0] = 1.0;
            color[1] = 0.5;
            color[2] = 0.5;
        }

        fX = 56.0;
    } else {
        color[0] = 1.0;
        color[1] = 0.5;
        color[2] = 0.5;
    }

    cgi.R_SetColor(color);
    cgi.R_DrawString(
        cgs.media.attackerFont, pszName, fX / cgs.uiHiResScale[0] + 32.0, fY / cgs.uiHiResScale[1], -1, cgs.uiHiResScale
    );
}

void CG_UpdateCountdown()
{
    const char *message = "";

    if (!cg.snap) {
        return;
    }

    if (cg.matchStartTime != -1) {
        int iSecondsLeft, iMinutesLeft;

        iSecondsLeft = (cgs.matchEndTime - cg.time) / 1000;
        if (iSecondsLeft >= 0) {
            iMinutesLeft = iSecondsLeft / 60;
            message      = va("%s %2i:%02i", cgi.LV_ConvertString("Time Left:"), iMinutesLeft, iSecondsLeft % 60);
        } else if (!cgs.matchEndTime) {
            message = "";
        }
    } else {
        // The match has not started yet
        message = "Waiting For Players";
    }

    // HZM [user 2026-11-11] "there is a timer at the top left that differs from the timer you built". A Liberation
    // hunt has its own clock (the script HUD, mp_ops.scr lib_watch) and it starts later than the engine's match
    // clock, so the stock label is blanked for that mode only. Team Match and Objective operations keep it.
    if (cgi.Cvar_Get("ui_opsLive", "0", 0)->integer == 1
        && !Q_stricmp(cgi.Cvar_Get("ui_opsGoMode", "", 0)->string, "LIB")) {
        message = "";
    }

    if (strcmp(ui_timemessage->string, message)) {
        cgi.Cvar_Set("ui_timemessage", message);
    }
}

static void CG_RemoveStopwatch()
{
    cgi.Cmd_Execute(EXEC_NOW, "ui_removehud hud_stopwatch\n");
    cgi.Cmd_Execute(EXEC_NOW, "ui_removehud hud_fuse\n");
    cgi.Cmd_Execute(EXEC_NOW, "ui_removehud hud_fuse_wet\n");
}

void CG_DrawStopwatch()
{
    int iFraction;

    if (!cg_hud->integer) {
        CG_RemoveStopwatch();
        return;
    }

    if (!cgi.stopWatch->iStartTime) {
        CG_RemoveStopwatch();
        return;
    }

    if (cgi.stopWatch->iStartTime >= cgi.stopWatch->iEndTime) {
        CG_RemoveStopwatch();
        return;
    }

    if (cgi.stopWatch->iEndTime <= cg.time) {
        CG_RemoveStopwatch();
        return;
    }

    if (cg.ObjectivesCurrentAlpha >= 0.02) {
        CG_RemoveStopwatch();
        return;
    }

    if (cg.snap && cg.snap->ps.stats[STAT_HEALTH] <= 0) {
        CG_RemoveStopwatch();
        return;
    }
    if (cgi.stopWatch->eType >= SWT_FUSE_WET) {
        iFraction = cgi.stopWatch->iEndTime - cgi.stopWatch->iStartTime;
    } else {
        iFraction = cgi.stopWatch->iEndTime - cg.time;
    }

    cgi.Cvar_Set("ui_stopwatch", va("%i", iFraction));

    switch (cgi.stopWatch->eType) {
    case SWT_NORMAL:
    default:
        cgi.Cmd_Execute(EXEC_NOW, "ui_addhud hud_stopwatch\n");
        break;
    case SWT_FUSE:
        cgi.Cmd_Execute(EXEC_NOW, "ui_addhud hud_fuse\n");
        break;
    case SWT_FUSE_WET:
        cgi.Cmd_Execute(EXEC_NOW, "ui_removehud hud_fuse\n");
        cgi.Cmd_Execute(EXEC_NOW, "ui_addhud hud_fuse_wet\n");
        break;
    }
}

void CG_DrawInstantMessageMenu()
{
    float     w, h;
    float     x, y;
    qhandle_t handle;

    if (!cg.iInstaMessageMenu) {
        return;
    }

    if (cg.iInstaMessageMenu > 0) {
        handle = cgi.R_RegisterShader(va("textures/hud/instamsg_group_%c", cg.iInstaMessageMenu + 96));
    } else {
        handle = cgi.R_RegisterShader("textures/hud/instamsg_main");
    }

    w = cgi.R_GetShaderWidth(handle);
    h = cgi.R_GetShaderHeight(handle);
    x = 8.0;
    y = ((float)cgs.glconfig.vidHeight - h) * 0.5;
    cgi.R_SetColor(0);
    cgi.R_DrawStretchPic(
        x * cgs.uiHiResScale[0], y, w * cgs.uiHiResScale[0], h * cgs.uiHiResScale[1], 0.0, 0.0, 1.0, 1.0, handle
    );
}

extern "C" int CG_CoopJoinCardMap(void);           // HZM coop [joincard] this map runs the join card (server sends its text)
void CG_DrawSpectatorView_ver_15()
{
    const char *pszString;
    int         iKey1, iKey2;
    int         iKey1b, iKey2b;
    float       fX, fY;
    qboolean    bOnTeam;

    if (!(cg.predicted_player_state.pm_flags & PMF_SPECTATING)) {
        return;
    }

    bOnTeam = qfalse;
    if (cg.snap->ps.stats[STAT_TEAM] == TEAM_ALLIES || cg.snap->ps.stats[STAT_TEAM] == TEAM_AXIS) {
        bOnTeam = 1;
    }

    if (!bOnTeam) {
        // HZM coop [.119, bug-14351] whoever is out of lives cannot join by firing: main.scr sets coop_lmsOut, CG_Init clears it
        if (cgi.Cvar_Get("coop_lmsOut", "0", 0)->integer) {
            pszString = cgi.LV_ConvertString("You are out until the mission restarts or the next one begins.");
        } else {
            cgi.Key_GetKeysForCommand("+attackprimary", &iKey1, &iKey2);
            pszString = cgi.LV_ConvertString(va("Press Fire(%s) to join the battle!", CG_KeyText(iKey1)));
        }
        fX        = (float)(cgs.glconfig.vidWidth
                     - cgi.UI_FontStringWidth(cgs.media.attackerFont, pszString, -1) * cgs.uiHiResScale[0])
           * 0.5;
        fY = cgs.glconfig.vidHeight - 64.0 * cgs.uiHiResScale[1];
        cgi.R_SetColor(NULL);
        cgi.R_DrawString(
            cgs.media.attackerFont, pszString, fX / cgs.uiHiResScale[0], fY / cgs.uiHiResScale[1], -1, cgs.uiHiResScale
        );
    }

    if (cg.predicted_player_state.pm_flags & PMF_CAMERA_VIEW) {
        cgi.Key_GetKeysForCommand("+moveup", &iKey1, &iKey2);
        cgi.Key_GetKeysForCommand("+movedown", &iKey1b, &iKey2b);

        pszString = cgi.LV_ConvertString(
            va("Press Jump(%s) or Duck(%s) to follow a different player.",
               CG_KeyText(iKey1),
               CG_KeyText(iKey1b))
        );

        fX = (float)(cgs.glconfig.vidWidth
                     - cgi.UI_FontStringWidth(cgs.media.attackerFont, pszString, -1) * cgs.uiHiResScale[0])
           * 0.5;
        fY = (float)cgs.glconfig.vidHeight - 40.0 * cgs.uiHiResScale[1];
        cgi.R_SetColor(0);
        cgi.R_DrawString(
            cgs.media.attackerFont, pszString, fX / cgs.uiHiResScale[0], fY / cgs.uiHiResScale[1], -1, cgs.uiHiResScale
        );
    }

    if (!bOnTeam && (cg.predicted_player_state.pm_flags & PMF_CAMERA_VIEW)
        && !CG_CoopJoinCardMap()) { // HZM coop [joincard] coop_specHold: USE no longer leaves the follow
        cgi.Key_GetKeysForCommand("+use", &iKey1, &iKey2);
        pszString =
            cgi.LV_ConvertString(va("Press Use(%s) to enter free spectate mode.", CG_KeyText(iKey1)));

        fX = (float)(cgs.glconfig.vidWidth
                     - cgi.UI_FontStringWidth(cgs.media.attackerFont, pszString, -1) * cgs.uiHiResScale[0])
           * 0.5;
        fY = (float)cgs.glconfig.vidHeight - 24.0 * cgs.uiHiResScale[1];
        cgi.R_SetColor(0);
        cgi.R_DrawString(
            cgs.media.attackerFont, pszString, fX / cgs.uiHiResScale[0], fY / cgs.uiHiResScale[1], -1, cgs.uiHiResScale
        );
    }

    if (!(cg.predicted_player_state.pm_flags & PMF_CAMERA_VIEW)) {
        cgi.Key_GetKeysForCommand("+use", &iKey1, &iKey2);

        pszString = cgi.LV_ConvertString(
            va("Press Use(%s) to enter player following spectate mode.", CG_KeyText(iKey1))
        );

        fX = (float)(cgs.glconfig.vidWidth
                     - cgi.UI_FontStringWidth(cgs.media.attackerFont, pszString, -1) * cgs.uiHiResScale[0])
           * 0.5;
        fY = (float)cgs.glconfig.vidHeight - 24.0 * cgs.uiHiResScale[1];
        cgi.R_SetColor(0);
        cgi.R_DrawString(
            cgs.media.attackerFont, pszString, fX / cgs.uiHiResScale[0], fY / cgs.uiHiResScale[1], -1, cgs.uiHiResScale
        );
    }

    if ((cg.predicted_player_state.pm_flags & PMF_CAMERA_VIEW) != 0 && cg.snap
        && cg.snap->ps.stats[STAT_INFOCLIENT] != -1 && CG_DemoShowNames()) {
        int       iClientNum;
        qhandle_t hShader;
        vec4_t    color;
        char      buf[128];

        iClientNum = cg.snap->ps.stats[STAT_INFOCLIENT];
        Com_sprintf(
            buf, sizeof(buf), "%s : %i", cg.clientinfo[iClientNum].name, cg.snap->ps.stats[STAT_INFOCLIENT_HEALTH]
        );

        hShader  = 0;
        color[0] = 0.5;
        color[1] = 1.0;
        color[2] = 0.5;
        color[3] = 1.0;

        fX = (float)(cgs.glconfig.vidWidth
                     - (cgi.UI_FontStringWidth(cgs.media.attackerFont, pszString, -1) - 16) * cgs.uiHiResScale[0])
           * 0.5;
        fY = (float)cgs.glconfig.vidHeight - 80.0 * cgs.uiHiResScale[1];
        cgi.R_SetColor(color);
        cgi.R_DrawString(
            cgs.media.attackerFont, buf, fX / cgs.uiHiResScale[0], fY / cgs.uiHiResScale[1], -1, cgs.uiHiResScale
        );

        if (cg.clientinfo[iClientNum].team == TEAM_ALLIES) {
            hShader = cgi.R_RegisterShader("textures/hud/allies");
        } else if (cg.clientinfo[iClientNum].team == TEAM_AXIS) {
            hShader = cgi.R_RegisterShader("textures/hud/axis");
        }

        if (hShader) {
            cgi.R_SetColor(NULL);
            cgi.R_DrawStretchPic(
                fX - 20.0 * cgs.uiHiResScale[0],
                fY,
                16.0 * cgs.uiHiResScale[0],
                16.0 * cgs.uiHiResScale[1],
                0.0,
                0.0,
                1.0,
                1.0,
                hShader
            );
        }
    }
}

void CG_DrawSpectatorView_ver_6()
{
    const char *pszString;
    int         iKey1, iKey2;
    int         iKey1b, iKey2b;
    float       fX, fY;
    qboolean    bOnTeam;

    if (!(cg.predicted_player_state.pm_flags & PMF_SPECTATING)) {
        return;
    }

    bOnTeam = qfalse;
    if (cg.snap->ps.stats[STAT_TEAM] == TEAM_ALLIES || cg.snap->ps.stats[STAT_TEAM] == TEAM_AXIS) {
        bOnTeam = 1;
    }

    // retrieve keys for +use
    cgi.Key_GetKeysForCommand("+use", &iKey1, &iKey2);

    if (cg.predicted_player_state.pm_flags & PMF_CAMERA_VIEW) {
        pszString =
            cgi.LV_ConvertString(va("Press Use(%s) to follow a different player.", CG_KeyText(iKey1)));
    } else {
        pszString = cgi.LV_ConvertString(va("Press Use(%s) to follow a player.", CG_KeyText(iKey1)));
    }

    fX = (float)(cgs.glconfig.vidWidth
                 - cgi.UI_FontStringWidth(cgs.media.attackerFont, pszString, -1) * cgs.uiHiResScale[0])
       * 0.5;
    fY = (float)cgs.glconfig.vidHeight - 40.0 * cgs.uiHiResScale[1];
    cgi.R_SetColor(0);
    cgi.R_DrawString(
        cgs.media.attackerFont, pszString, fX / cgs.uiHiResScale[0], fY / cgs.uiHiResScale[1], -1, cgs.uiHiResScale
    );

    if (!bOnTeam && (cg.predicted_player_state.pm_flags & PMF_CAMERA_VIEW)) {
        cgi.Key_GetKeysForCommand("+moveup", &iKey1, &iKey2);
        cgi.Key_GetKeysForCommand("+movedown", &iKey1b, &iKey2b);
        pszString = cgi.LV_ConvertString(
            va("Press Jump(%s) or Duck(%s) to free spectate.",
               CG_KeyText(iKey1),
               CG_KeyText(iKey1b))
        );

        fX = (float)(cgs.glconfig.vidWidth
                     - cgi.UI_FontStringWidth(cgs.media.attackerFont, pszString, -1) * cgs.uiHiResScale[0])
           * 0.5;
        fY = (float)cgs.glconfig.vidHeight - 24.0 * cgs.uiHiResScale[1];
        cgi.R_SetColor(0);
        cgi.R_DrawString(
            cgs.media.attackerFont, pszString, fX / cgs.uiHiResScale[0], fY / cgs.uiHiResScale[1], -1, cgs.uiHiResScale
        );
    }
}

void CG_DrawSpectatorView()
{
    if (cg.demoPlayback) {
        return; // HZM coop - demo editor: "Press Fire to join" / "Press Use to spectate" are for a live player
    }
    if (cg_protocol >= PROTOCOL_MOHTA_MIN) {
        CG_DrawSpectatorView_ver_15();
    } else {
        CG_DrawSpectatorView_ver_6();
    }
}

// [user 2026-09-03] CINEMATIC CROSSHAIR SUPPRESSION - a NON-ARCHIVED, SELF-EXPIRING hold.
//
// WHAT IS DELIBERATELY NOT DONE. ui_crosshair (cg_main.c) and cg_crosshair are BOTH CVAR_ARCHIVE -
// the player's own saved preference, and CVAR_ARCHIVE is exactly what Cvar_WriteVariables persists.
// A scene that wrote one and then failed to restore it - death, disconnect, map change, a Script
// Error that skipped the restore statement - would latch his crosshair off in his config FOREVER.
// That is bug-2298's shape, so neither is written.
//
// WHAT IS DONE. The server pokes coop_cineHud with a HOLD IN SECONDS. Three properties, in the
// order they matter:
//   1. flags 0 - it can never reach a config, because Cvar_WriteVariables writes only ARCHIVE.
//   2. it EXPIRES. The value is consumed into a deadline and the cvar cleared, so if the server
//      stops re-arming for ANY reason - the script thread dies, the map changes, the player
//      disconnects mid-beat - the crosshair returns on its own inside the hold. The script's
//      explicit release is a LATENCY fix, not the thing that makes this safe.
//   3. the hold is CLAMPED here, so no value on the wire can buy a long hide.
// An EMPTY string is the idle/consumed state; any non-empty value is a pending message, and "0"
// is an explicit immediate release. cg_main.c's hzmClearFx list writes "0" on every CG_Init, so
// a fresh connect or map load always releases on its first drawn frame.
static int s_coopCineHudUntil = 0;

static qboolean CG_CoopCineHudActive(void)
{
    static cvar_t *pCine = NULL;

    if (!pCine) {
        pCine = cgi.Cvar_Get("coop_cineHud", "0", 0);
    }

    if (pCine->string[0]) {
        float hold = pCine->value;

        if (hold > 8.0f) {
            hold = 8.0f;    // a hostile or garbage value cannot buy a long hide
        }
        if (hold <= 0.0f) {
            s_coopCineHudUntil = 0;
        } else {
            s_coopCineHudUntil = cg.time + (int)(hold * 1000.0f);
        }
        cgi.Cvar_Set("coop_cineHud", "");   // consumed, as coop_dizzy / coop_lensSplash are
    }

    if (!s_coopCineHudUntil) {
        return qfalse;
    }

    // cg.time runs BACKWARDS across a map load, and this static outlives one. Treat any backward
    // jump larger than the clamp as an expiry, so a stale deadline can never outlast the level it
    // was set in even if the hzmClearFx write above were somehow missed.
    if (cg.time >= s_coopCineHudUntil || cg.time < s_coopCineHudUntil - 9000) {
        s_coopCineHudUntil = 0;
        return qfalse;
    }
    return qtrue;
}

// [2026-08-28] Hit-marker state. Declared HERE rather than beside CG_DrawHitMarker because
// CG_DrawCrosshair - which is defined above it - writes the aim point every frame.
static float s_coopAimX = -1.0f, s_coopAimY = -1.0f;
static int s_coopBlindCue = -1; // [v3.2] cg.time the crosshair was drawn as the blind-fire cue
static int   s_coopAimSet = 0;
// HZM coop [user 2026-10-05] the bleed-out ring (cg_coopbleed.c) centres on the same real aim point
qboolean CG_CoopAimPoint(float *pX, float *pY)
{
    if (!s_coopAimSet || cg.time - s_coopAimSet >= 500) {
        return qfalse;
    }
    *pX = s_coopAimX;
    *pY = s_coopAimY;
    return qtrue;
}
static int   s_coopHitTime = 0;
static qboolean s_coopHitKill = qfalse;

// HZM MP - HARDCORE modifier (user 2026-09-14). True only when the server published the serverinfo flag
// g_mpHardcore (parsed into cgs.mpHardcore by CG_ParseServerinfo) AND this is not a coop session. The
// flag is set only by the MP hardcore script on an MP server, so cgs.mpHardcore is 0 in every coop
// session and the fast path returns immediately there; the coop_isCoopSession backstop (same flag the
// compass bar reads, set 1 by coop's player.scr, reset to 0 on CG_Init/Shutdown) is belt-and-braces so a
// stray serverinfo value can never blank the coop HUD. Consumers: CG_DrawCrosshair, CG_DrawStaminaArc
// (both skip drawing) and CG_UpdateHudFade (forces the health/ammo chrome alpha to 0).
static qboolean CG_MpHardcoreActive(void)
{
    static cvar_t *pSess = NULL;
    if (!cgs.mpHardcore) {
        return qfalse;
    }
    if (!pSess) {
        pSess = cgi.Cvar_Get("coop_isCoopSession", "0", 0);
    }
    if (pSess && pSess->integer) {
        return qfalse; // coop session - never touch the coop HUD whatever the flag says
    }
    return qtrue;
}
// HZM coop - HARDCORE host rule (user 2026-09-25). True only when the server published g_coopHardcore AND this client
// is in a coop session (coop_isCoopSession, set by coop player.scr, reset per map). Fail-open: an old server or a
// lost session stufftext leaves the classic HUD.
qboolean CG_CoopHardcoreActive(void)
{
    static cvar_t *pSess = NULL;
    if (!cgs.coopHardcore) {
        return qfalse;
    }
    if (!pSess) {
        pSess = cgi.Cvar_Get("coop_isCoopSession", "0", 0);
    }
    return (pSess && pSess->integer) ? qtrue : qfalse;
}

// Either Hardcore - the MP modifier or the coop host rule: the shared "no crosshair, no stamina, MAGS only on a reload"
// rules. CG_MpHardcoreActive itself is unchanged (it stays false in every coop session).
static qboolean CG_HardcoreHudActive(void)
{
    return (CG_MpHardcoreActive() || CG_CoopHardcoreActive()) ? qtrue : qfalse;
}

// [coverlook] the blind-fire probe (BG_CoopBlindfireAimEx): nothing solid between two points - the same
// MASK_SOLID test Weapon::Shoot makes on the server, so the cue and the round agree
static qboolean CG_CoopCoverClear(const vec3_t s, const vec3_t e, void *ctx)
{
    trace_t tr;

    (void)ctx;
    CG_Trace(&tr, s, vec3_origin, vec3_origin, e, cg.snap->ps.clientNum, MASK_SOLID, qfalse, qtrue, "CoopBfClear");
    return (tr.fraction >= 1.0f && !tr.startsolid && !tr.allsolid) ? qtrue : qfalse;
}

// [v1.10.62, user] BLIND-FIRE AIM CUE, independent of the crosshair setting (the coop crosshair is off by default,
// and the cue must show where unaimed fire goes). In cover, not aiming: trace the blind-fire round exactly as
// Weapon::Shoot will fire it (BG_CoopBlindfireAim from the view, the low-cover raise) and draw a loose, dim,
// wobbling orange ring at its impact on screen. coop_blindCue 0 = off.
void CG_DrawCoopBlindCue(void)
{
    static cvar_t   *pCue = NULL, *pBfRaise = NULL;
    coopCoverState_t cs;
    vec3_t           vEye, vFwd, vEnd, vDir;
    trace_t          tr;
    float            f, r, u, tanx, tany, x, y, sz;
    qhandle_t        sh;
    vec4_t           col = {1.0f, 0.45f, 0.1f, 0.75f};

    if (!pCue) {
        pCue     = cgi.Cvar_Get("coop_blindCue", "1", CVAR_ARCHIVE);
        pBfRaise = cgi.Cvar_Get("coop_blindfireRaise", "32", CVAR_ARCHIVE);
    }
    if (!pCue->integer || !cg.snap || !cg.renderingThirdPerson || CG_AimingDownSights()
        || cg.snap->ps.stats[STAT_HEALTH] <= 0 || !BG_CoopCoverUnpack(&cg.predicted_player_state, &cs)) {
        return;
    }
    VectorCopy(cg.predicted_player_state.origin, vEye);
    vEye[2] += cg.predicted_player_state.viewheight;
    AngleVectorsLeft(cg.predicted_player_state.viewangles, vFwd, NULL, NULL);
    if (cs.type == COOPCOVER_TYPE_LOW) {
        vEye[2] += pBfRaise->value;
    }
    BG_CoopBlindfireAimEx(&cs, cg.predicted_player_state.origin, vFwd, vFwd, vEye, CG_CoopCoverClear, NULL);
    VectorMA(vEye, 8192, vFwd, vEnd);
    CG_Trace(&tr, vEye, vec3_origin, vec3_origin, vEnd, cg.snap->ps.clientNum, MASK_SHOT, qfalse, qtrue, "CoopBlindCue");
    VectorSubtract(tr.endpos, cg.refdef.vieworg, vDir);
    f = DotProduct(vDir, cg.refdef.viewaxis[0]);
    r    = DotProduct(vDir, cg.refdef.viewaxis[1]);
    u    = DotProduct(vDir, cg.refdef.viewaxis[2]);
    tanx = tan(DEG2RAD(((cg.refdef.fov_x > 1.0f) ? cg.refdef.fov_x : 90.0f) * 0.5f));
    tany = tan(DEG2RAD(((cg.refdef.fov_y > 1.0f) ? cg.refdef.fov_y : 73.0f) * 0.5f));
    x    = (f > 1.0f) ? (cgs.glconfig.vidWidth * 0.5f) * (1.0f - (r / f) / tanx) : -1.0f;
    y    = (f > 1.0f) ? (cgs.glconfig.vidHeight * 0.5f) * (1.0f - (u / f) / tany) : -1.0f;
    // [coverlook] coop_coverProbe 1 (listen server): one COVERLOOK line 4/s - the view, the bent blind-fire aim and
    // the camera, each as a yaw RELATIVE TO THE WALL NORMAL (+ = left/CCW), and where the cue lands on screen (0..1)
    {
        static cvar_t *pPr = NULL;
        static int     s_nextL = 0;

        if (!pPr) { pPr = cgi.Cvar_Get("coop_coverProbe", "0", 0); }
        if (pPr->integer && (cg.time >= s_nextL || cg.time < s_nextL - 1000)) {
            float ny = RAD2DEG(atan2(cs.normal[1], cs.normal[0]));
            vec3_t ca;

            s_nextL = cg.time + 250;
            vectoangles(cg.refdef.viewaxis[0], ca);
            cgi.Printf("^~^~^ COVERLOOK t=%d type=%d side=%d edge=%d nyaw=%.1f view=%.1f aim=%.1f aimP=%.1f cam=%.1f "
                       "cueX=%.3f cueY=%.3f dist=%.0f\n",
                       cg.time, cs.type, cs.side, cs.edge, ny,
                       AngleNormalize180(cg.predicted_player_state.viewangles[YAW] - ny),
                       AngleNormalize180(RAD2DEG(atan2(vFwd[1], vFwd[0])) - ny), RAD2DEG(asin(vFwd[2])),
                       AngleNormalize180(ca[YAW] - ny), x >= 0 ? x / cgs.glconfig.vidWidth : -1.0f,
                       y >= 0 ? y / cgs.glconfig.vidHeight : -1.0f, tr.fraction * 8192.0f);
        }
    }
    if (f <= 1.0f) {
        return; // the impact is behind the camera - nothing honest to draw
    }
    if (x < 0 || y < 0 || x > cgs.glconfig.vidWidth || y > cgs.glconfig.vidHeight) {
        return;
    }
    x += 7.0f * sin(cg.time * 0.0041f);
    y += 5.0f * sin(cg.time * 0.0057f + 1.3f);
    // an orange dot inside a broken ring - drawn with *white so the colour shows (the crosshair art ignores tint)
    sz = cgs.glconfig.vidHeight * 0.05f;
    sh = cgi.R_RegisterShaderNoMip("*white");
    if (!sh) {
        return;
    }
    cgi.R_SetColor(col);
    {
        float d = 6.0f, b = sz * 0.28f, th = 3.0f, rr = sz * 0.5f;

        cgi.R_DrawStretchPic(x - d * 0.5f, y - d * 0.5f, d, d, 0, 0, 1, 1, sh);            // the dot
        cgi.R_DrawStretchPic(x - rr, y - b * 0.5f, th, b, 0, 0, 1, 1, sh);                  // left arc
        cgi.R_DrawStretchPic(x + rr - th, y - b * 0.5f, th, b, 0, 0, 1, 1, sh);             // right arc
        cgi.R_DrawStretchPic(x - b * 0.5f, y - rr, b, th, 0, 0, 1, 1, sh);                  // top arc
        cgi.R_DrawStretchPic(x - b * 0.5f, y + rr - th, b, th, 0, 0, 1, 1, sh);             // bottom arc
    }
    cgi.R_SetColor(NULL);
}

void CG_DrawCrosshair()
{
    centity_t *friendEnt;
    qhandle_t  shader;
    vec3_t     forward;
    vec3_t     end;
    vec3_t     mins, maxs;
    trace_t    trace;
    float      x, y;
    float      width, height;

    shader = (qhandle_t)0;

    // HZM MP / coop - Hardcore removes the crosshair (the MP modifier or the coop host rule).
    if (CG_HardcoreHudActive()) {
        return;
    }

    if (!cg_hud->integer || !ui_crosshair->integer) {
        return;
    }

    if (!cg.snap) {
        return;
    }

    // [scopes1025] a scoped rifle in the hands (hip or ADS): only the reticle INSIDE the lens exists, never the HUD crosshair
    if (CG_HzmScopeHeld()) {
        return;
    }

    // HZM coop [user 2026-10-05] "when gun is mounted crosshair needs to be turned off". Once the
    // brace has engaged (envelope past half - the same point the gun visibly settles into the rest)
    // the crosshair goes; the brace pip stays as the "you are braced" indicator.
    {
        extern float CG_CoopBrace(void);
        if (CG_CoopBrace() > 0.5f) {
            return;
        }
    }

    // HZM coop [237] - the free-cam capture-hide that lived here was REMOVED: the user wants the
    // crosshair IN free cam too. The 3P true-aim projection below draws it where the gun actually
    // points (not screen center), so it stays truthful while the camera orbits freely.

    // HZM coop - hide the crosshair while aiming down sights (ADS button held) so the iron sights are used.
    // Sniper scopes already hide it via STAT_INZOOM below; this covers the iron-sight ADS (not scoped).
    // STAGED 3P ADS: while the camera is still THIRD person (over-the-shoulder aim stage) the crosshair
    // is the aiming reference, so keep it - hide only once the view is actually first-person irons.
    {
        usercmd_t adsCmd;
        cgi.GetUserCmd(cgi.GetCurrentCmdNumber(), &adsCmd);
        if ((adsCmd.buttons & BUTTON_COOPADS) && cg.snap->ps.stats[STAT_HEALTH] > 0
            && !cg.snap->ps.stats[STAT_INZOOM] && !cg.renderingThirdPerson) {
            return;
        }
    }

    if ((cg.snap->ps.pm_flags & PMF_NO_HUD) || (cg.snap->ps.pm_flags & PMF_INTERMISSION)) {
        return;
    }

    if (!cg.snap->ps.stats[STAT_CROSSHAIR]
        && (!cg.snap->ps.stats[STAT_INZOOM] || cg.snap->ps.stats[STAT_INZOOM] > 30)) {
        return;
    }

    // Fixed in OPM: R_RegisterShaderNoMip
    //  Use R_RegisterShaderNoMip, as it's UI stuff

    if (cgs.gametype != GT_FFA) {
        AngleVectorsLeft(cg.refdefViewAngles, forward, NULL, NULL);

        VectorMA(cg.refdef.vieworg, 8192, forward, end);
        VectorClear(mins);
        VectorClear(maxs);

        CG_Trace(&trace, cg.refdef.vieworg, mins, maxs, end, 9999, MASK_SOLID, qfalse, qtrue, "CG_DrawCrosshair");

        // ENTITYNUM_WORLD check added in OPM
        if ((trace.entityNum != ENTITYNUM_NONE && trace.entityNum != ENTITYNUM_WORLD)
            && trace.entityNum != cg.snap->ps.clientNum) {
            int myFlags;

            friendEnt = &cg_entities[trace.entityNum];
            if (cgs.gametype != GT_SINGLE_PLAYER) {
                myFlags = cg_entities[cg.snap->ps.clientNum].currentState.eFlags & EF_ANY_TEAM;
            } else {
                // the player will always be considered as an allied
                // in single-player
                myFlags = EF_ALLIES;
            }

            if (((myFlags & EF_ALLIES) && (friendEnt->currentState.eFlags & EF_ALLIES))
                || ((myFlags & EF_AXIS) && (friendEnt->currentState.eFlags & EF_AXIS))) {
                // friend
                if (cg.snap->ps.stats[STAT_CROSSHAIR]) {
                    shader = cgi.R_RegisterShaderNoMip(cg_crosshair_friend->string);
                }
            } else {
                // enemy
                if (cg.snap->ps.stats[STAT_CROSSHAIR]) {
                    shader = cgi.R_RegisterShaderNoMip(cg_crosshair->string);
                }
            }
        } else {
            if (cg.snap->ps.stats[STAT_CROSSHAIR]) {
                shader = cgi.R_RegisterShaderNoMip(cg_crosshair->string);
            }
        }
    } else {
        // FFA
        if (cg.snap->ps.stats[STAT_CROSSHAIR]) {
            shader = cgi.R_RegisterShaderNoMip(cg_crosshair->string);
        }
    }

    if (shader) {
        qboolean bProjected = qfalse;

        width  = cgi.R_GetShaderWidth(shader);
        height = cgi.R_GetShaderHeight(shader);

        // [user 07-11] CROSSHAIR SIZE slider (Options -> Advanced): scale the crosshair art. 1 = native
        // size. Applied here (before centring + the 3P true-aim projection + the draw) so every downstream
        // placement uses the scaled dimensions and the crosshair stays centred on the true aim point.
        {
            static cvar_t *pChSize = NULL;
            if (!pChSize) { pChSize = cgi.Cvar_Get("cg_crosshairSize", "1", CVAR_ARCHIVE); }
            if (pChSize->value > 0.05f) {
                width  *= pChSize->value;
                height *= pChSize->value;
            }
        }

        x      = (cgs.glconfig.vidWidth - width) * 0.5f;
        y      = (cgs.glconfig.vidHeight - height) * 0.5f;

        // HZM coop - THIRD-PERSON TRUE AIM: in 3P the camera sits behind/beside the shoulder, so the
        // screen-centre crosshair marks the CAMERA ray, not the bullet ray (bullets leave the EYE along
        // ps->viewangles). Trace the actual bullet ray and re-project its impact point through the
        // offset camera, so the crosshair sits exactly where the shot will land at any range.
        {
            static cvar_t *p3p = NULL;
            if (!p3p) { p3p = cgi.Cvar_Get("cg_crosshair3p", "1", CVAR_ARCHIVE); }
            if (p3p->integer && cg.renderingThirdPerson) {
                vec3_t  vEye, vFwd, vAimEnd, vDir;
                qboolean bBlindCue = qfalse;
                trace_t trAim;
                float   f, r, u, tanx, tany;

                VectorCopy(cg.predicted_player_state.origin, vEye);
                vEye[2] += cg.predicted_player_state.viewheight;

                // HZM coop [user 2026-08-07] IN COVER, trace from the MUZZLE, not the eye.
                // Weapon::GetMuzzlePosition raises the blind-fire origin by coop_blindfireRaise over
                // low cover (the gun is held overhead), so rounds leave from higher than the eye and
                // the crosshair was pointing somewhere they never went - the player had to tilt up to
                // compensate. Reading the SAME cvar the server fires from means the two cannot drift:
                // change the muzzle raise and the crosshair follows it automatically.
                // Vertical only. Wall blind-fire also swings the DIRECTION by coop_blindfireYaw (50
                // degrees around the corner); matching that needs the cover side and normal, which
                // the client does not have, so it is deliberately left alone.
                // [user 2026-11-01] COVER v3: the crosshair shows the BLIND-FIRE round, not the view ray.
                // The raise applies to LOW cover only (the server's GetMuzzlePosition raises nothing at a
                // wall - the old coop_coverView gate lifted the wall crosshair 26u off the real shot), and
                // the direction/origin are bent by the same BG_CoopBlindfireAim Weapon::Shoot uses, from
                // the same predicted cover pack - so the reticle sits on the corner shot, the over-the-top
                // shot or the out-from-the-wall shot exactly. Aiming (ADS) is real aimed fire: untouched.
                {
                    static cvar_t   *pBfRaise = NULL;
                    coopCoverState_t cs;

                    if (!pBfRaise) { pBfRaise = cgi.Cvar_Get("coop_blindfireRaise", "32", CVAR_ARCHIVE); }
                    AngleVectorsLeft(cg.predicted_player_state.viewangles, vFwd, NULL, NULL);
                    if (BG_CoopCoverUnpack(&cg.predicted_player_state, &cs) && !CG_AimingDownSights()) {
                        bBlindCue = qtrue;
                        if (cs.type == COOPCOVER_TYPE_LOW) {
                            vEye[2] += pBfRaise->value;
                        }
                        BG_CoopBlindfireAimEx(&cs, cg.predicted_player_state.origin, vFwd, vFwd, vEye, CG_CoopCoverClear, NULL);
                    }
                }
                VectorMA(vEye, 8192, vFwd, vAimEnd);
                CG_Trace(
                    &trAim, vEye, vec3_origin, vec3_origin, vAimEnd, cg.snap->ps.clientNum, MASK_SHOT,
                    qfalse, qtrue, "CG_DrawCrosshair3P"
                );

                VectorSubtract(trAim.endpos, cg.refdef.vieworg, vDir);
                f = DotProduct(vDir, cg.refdef.viewaxis[0]);
                if (f > 1.0f) { // impact in front of the camera; else keep the centre crosshair
                    r    = DotProduct(vDir, cg.refdef.viewaxis[1]); // viewaxis[1] = LEFT
                    u    = DotProduct(vDir, cg.refdef.viewaxis[2]);
                    tanx = tan(DEG2RAD(((cg.refdef.fov_x > 1.0f) ? cg.refdef.fov_x : 90.0f) * 0.5f));
                    tany = tan(DEG2RAD(((cg.refdef.fov_y > 1.0f) ? cg.refdef.fov_y : 73.0f) * 0.5f));
                    x    = (cgs.glconfig.vidWidth  * 0.5f) * (1.0f - (r / f) / tanx) - width * 0.5f;
                    y    = (cgs.glconfig.vidHeight * 0.5f) * (1.0f - (u / f) / tany) - height * 0.5f;
                    bProjected = qtrue;
                    // [v3.2, user 2026-11-02] BLIND-FIRE AIM CUE: "how are you supposed to see what you are blind
                    // firing at". In cover and not aiming, the reticle marks the blind-fire impact, drawn LOOSE -
                    // larger, dimmer, wobbling a few pixels - because the shot is unaimed. coop_blindCue 0 = off.
                    {
                        static cvar_t *pCue = NULL;

                        if (!pCue) { pCue = cgi.Cvar_Get("coop_blindCue", "1", CVAR_ARCHIVE); }
                        if (0 && bBlindCue && pCue->integer) { // [v1.10.62] drawn by CG_DrawCoopBlindCue instead
                            float s = 1.7f;

                            x += width * 0.5f * (1.0f - s) + 7.0f * sin(cg.time * 0.0041f);
                            y += height * 0.5f * (1.0f - s) + 5.0f * sin(cg.time * 0.0057f + 1.3f);
                            width *= s;
                            height *= s;
                            s_coopBlindCue = cg.time;
                        }
                    }
                }
            }
        }

        // HZM coop - FREE-AIM: move the crosshair to the actual aim point (offset from screen centre by the
        // deadzone offset) so it marks where bullets go, not the camera centre. (First-person mechanism;
        // skipped when the 3P projection above already placed the crosshair.)
        if (!bProjected) {
            float faYaw, faPitch;
            if (CG_GetFreeAim(&faYaw, &faPitch)) {
                float fovx = (cg.refdef.fov_x > 1.0f) ? cg.refdef.fov_x : 90.0f;
                float fovy = (cg.refdef.fov_y > 1.0f) ? cg.refdef.fov_y : 73.0f;
                x -= (cgs.glconfig.vidWidth  * 0.5f) * (tan(DEG2RAD(faYaw))   / tan(DEG2RAD(fovx * 0.5f)));
                y += (cgs.glconfig.vidHeight * 0.5f) * (tan(DEG2RAD(faPitch)) / tan(DEG2RAD(fovy * 0.5f)));
            }
        }

        // [2026-08-28] Remember where the crosshair ACTUALLY ended up, after the 3P true-aim
        // re-projection and the free-aim offset above. The hit marker anchors to this instead of
        // screen centre - in third person and free-aim the two are different places, and a marker
        // pinned to the middle of the screen would float away from the shot it is confirming.
        s_coopAimX = x + width * 0.5f;
        s_coopAimY = y + height * 0.5f;
        s_coopAimSet = cg.time;

        if (s_coopBlindCue == cg.time) {
            vec4_t cue = {1.0f, 0.45f, 0.1f, 0.8f}; // orange: readable on snow and sky alike
            cgi.R_SetColor(cue);
        } else {
            cgi.R_SetColor(NULL);
        }
        cgi.R_DrawStretchPic(x, y, width * cgs.uiHiResScale[0], height * cgs.uiHiResScale[1], 0, 0, 1, 1, shader);
        cgi.R_SetColor(NULL);
    }
}

void CG_DrawVote()
{
    const char *text;
    int         seconds;
    int         percentYes;
    int         percentNo;
    int         percentUndecided;
    float       x, y;
    vec4_t      col;

    if (!cgs.voteTime) {
        return;
    }

    if (cgs.voteRefreshed) {
        cgs.voteRefreshed = qfalse;
    }

    seconds = (30000 - (cg.time - cgs.voteTime)) / 1000 + 1;
    if (seconds < 0) {
        seconds = 0;
    }

    percentYes       = cgs.numVotesYes * 100 / (cgs.numUndecidedVotes + cgs.numVotesNo + cgs.numVotesYes);
    percentNo        = cgs.numVotesNo * 100 / (cgs.numUndecidedVotes + cgs.numVotesNo + cgs.numVotesYes);
    percentUndecided = cgs.numUndecidedVotes * 100 / (cgs.numUndecidedVotes + cgs.numVotesNo + cgs.numVotesYes);

    x = 8 * cgs.uiHiResScale[0];
    y = ((cgs.glconfig.vidHeight > 480) ? (cgs.glconfig.vidHeight * 0.725f) : (cgs.glconfig.vidHeight * 0.75f));

    cgi.R_SetColor(NULL);

    text = va("%s: %s", cgi.LV_ConvertString("Vote Running"), cgs.voteString);
    cgi.R_DrawString(
        cgs.media.attackerFont, text, x / cgs.uiHiResScale[0], y / cgs.uiHiResScale[1], -1, cgs.uiHiResScale
    );

    y += 12 * cgs.uiHiResScale[1];

    text =
        va("%s: %isec  %s: %i%%  %s: %i%%  %s: %i%%",
           cgi.LV_ConvertString("Time"),
           seconds,
           cgi.LV_ConvertString("Yes"),
           percentYes,
           cgi.LV_ConvertString("No"),
           percentNo,
           cgi.LV_ConvertString("Undecided"),
           percentUndecided);
    cgi.R_DrawString(
        cgs.media.attackerFont, text, x / cgs.uiHiResScale[0], y / cgs.uiHiResScale[1], -1, cgs.uiHiResScale
    );

    if (cg.snap && !cg.snap->ps.voted) {
        col[0] = 0.5;
        col[1] = 1.0;
        col[2] = 0.5;
        col[3] = 1.0;
        cgi.R_SetColor(col);

        y += 12 * cgs.uiHiResScale[1];

        text = cgi.LV_ConvertString("Vote now, it's your patriotic duty!");
        cgi.R_DrawString(
            cgs.media.attackerFont, text, x / cgs.uiHiResScale[0], y / cgs.uiHiResScale[1], -1, cgs.uiHiResScale
        );

        y += 12 * cgs.uiHiResScale[1];

        text = cgi.LV_ConvertString("To vote Yes, press F1. To vote No, press F2.");
        cgi.R_DrawString(
            cgs.media.attackerFont, text, x / cgs.uiHiResScale[0], y / cgs.uiHiResScale[1], -1, cgs.uiHiResScale
        );
        cgi.R_SetColor(NULL);
    }
}

/*
==============
CG_Draw2D
==============
*/
/*
=================
CG_DrawStaminaArc

HZM coop [user 2026-09-09, bug-2555] "Could we find a way to represent stamina using the white
outline around the top of the health bar in the HUD?"

The arc used to be a static URC Label (hud_health.urc "healthframe"); it is drawn here instead so it
can be partially revealed. Two passes of the SAME shader over the SAME texture: dim grey across the
whole arc, then white across the left `frac` of it, using R_DrawStretchPic's explicit s/t so the crop
is a real UV clip - the curved stroke is cropped, never squashed. At full stamina the result is
pixel-identical to the old Label.

The value shares STAT_MGHEAT; see bg_public.h. 0 means the server has not written it, which is NOT
the same as an empty pool - draw full and stay quiet rather than show a false empty gauge.

Placement is cvar-driven because the URC-rect to screen-pixel transform was never derived, and
rebuilding the client for each nudge is a bad loop. Defaults are the computed values.
=================
*/
extern "C" void CG_DrawCoopFeed(qboolean cineHide); // HZM coop [user 2026-10-05] event feed (cg_coopfeed.c)
extern "C" void CG_DrawCoopLoot(void);             // HZM coop [user 2026-10-05] use-to-loot prompt (cg_coopfeed.c)
extern "C" void CG_DrawLobbyKeys(void);            // HZM coop [user 2026-10-21] lobby button keys / pad glyphs (cg_coopfeed.c)
extern "C" float CG_CoopJoinCardCover(void); // HZM coop [jcinstant 2026-11-22] 0..1, how much of the screen the card covers
extern "C" void CG_DrawCoopJoinCard(void);         // HZM coop [joincard 2026-11-08] join card (cg_coopjoincard.c)
extern "C" void CG_DrawCoopDebrief(void);          // HZM coop [user 2026-11-03] end-of-mission debrief (cg_coopdebrief.c)
extern "C" void CG_DrawCoopObjPanel(void);         // HZM coop [objpanel v1.10.110] the O-key objectives panel (cg_coopobjpanel.c)
extern "C" void CG_DrawCoopAct(void);              // HZM coop [user 2026-10-18] icon action prompts (cg_coopfeed.c)

static void CG_DrawStaminaArc(void)
{
    static qhandle_t hFrame = 0;
    static cvar_t   *pX = NULL, *pY = NULL, *pW = NULL, *pH = NULL, *pOn = NULL;
    static float     fShown = 1.0f;
    int              raw;
    float            frac, x, y, w, h, fA;
    vec4_t           col;

    if (!cg.snap) {
        return;
    }
    // HZM MP / coop - Hardcore removes the stamina indicator (the MP modifier or the coop host rule).
    if (CG_HardcoreHudActive()) {
        return;
    }
    if (!pOn) {
        pOn = cgi.Cvar_Get("coop_staminaArc", "1", CVAR_ARCHIVE);
        pX  = cgi.Cvar_Get("coop_staminaArcX", "32", CVAR_ARCHIVE);
        pY  = cgi.Cvar_Get("coop_staminaArcY", "95", CVAR_ARCHIVE);
        pW  = cgi.Cvar_Get("coop_staminaArcW", "256", CVAR_ARCHIVE);
        pH  = cgi.Cvar_Get("coop_staminaArcH", "60", CVAR_ARCHIVE);
    }
    if (!pOn->integer) {
        return;
    }
    // the same gates the URC menu had for free, now explicit: lobby (drawhud 0), intermission,
    // and the coop cinematic HUD suppression
    if (cg.snap->ps.pm_flags & (PMF_NO_HUD | PMF_INTERMISSION)) {
        return;
    }
    if (CG_CoopCineHudActive()) {
        return;
    }
    if (!hFrame) {
        hFrame = cgi.R_RegisterShader("hud_health_frame");
    }
    if (!hFrame) {
        return;
    }

    raw = cg.snap->ps.stats[STAT_MGHEAT] & 127; // [bug-3372] bit 128 = the sprint exhaustion latch
    if ((cg.snap->ps.pm_flags & PMF_TURRET) || raw <= 0) {
        frac = 1.0f;   // mounted (the stat is MG heat) or no data yet - a full, ordinary frame
    } else {
        frac = (float)(raw - 1) / 100.0f;
    }
    if (frac < 0.0f) { frac = 0.0f; } else if (frac > 1.0f) { frac = 1.0f; }

    // the stat arrives at snapshot rate (~20 Hz) as an integer, so ease it or it visibly ticks
    fShown += (frac - fShown) * 0.25f;
    if (fShown < 0.0f) { fShown = 0.0f; } else if (fShown > 1.0f) { fShown = 1.0f; }

    x = pX->value * cgs.uiHiResScale[0];
    y = cg.refdef.height - pY->value * cgs.uiHiResScale[1];
    w = pW->value * cgs.uiHiResScale[0];
    h = pH->value * cgs.uiHiResScale[1];

    // [user 2026-09-09] "It also appears to get stuck on the screen after all other icons fade."
    // Not an alpha bug - ui_hudAlpha IS s_hudFadeAlpha (published at the end of CG_UpdateHudFade),
    // so this already fades on exactly the same clock as the URC panels. It is PERCEPTUAL: a thin
    // bright line on a dark background stays legible at an alpha where a dark HUD panel has already
    // gone. Squaring keeps 1.0 at 1.0 and collapses the tail - 0.3 becomes 0.09 - so the two vanish
    // together without desynchronising them.
    fA = s_hudFadeShown; // [bug-3950] the shared curve (already squared)

    // [bug-2593] Hard cutoff to match the URC HUD widgets, which draw NOTHING once their fade
    // multiplier is essentially out (uiwidget.cpp: m_hudFadeMul <= 0.02 returns early). A thin
    // bright stroke stays perceptible at an alpha where the dark panels have already gone, so
    // stop drawing the arc at the same point the rest of the bottom-left cluster does, and the
    // whole cluster vanishes together instead of the frame lingering through the fade tail.
    if (s_hudFadeShown <= 0.02f) {
        return;
    }

    // [user 2026-09-09] "the gauge itself for stamina you can barely see, i thought you were going
    // to make the white outline itself the stamina bar." It IS the outline - the failure was
    // CONTRAST. At 0.40 grey against a 1.00 white remainder, a thin stroke over a dark scene reads
    // as one continuous line. At 0.13 the arc visibly SHORTENS instead of subtly greying.
    col[0] = col[1] = col[2] = 0.13f;
    col[3] = fA;
    cgi.R_SetColor(col);
    cgi.R_DrawStretchPic(x, y, w, h, 0.0f, 0.0f, 1.0f, 1.0f, hFrame);

    // the remaining portion: full white, and amber under 15% - the only moment the number actually
    // changes what the player does, because sprint is about to cut out
    if (fShown > 0.001f) {
        col[0] = 1.00f;
        col[1] = (fShown < 0.15f) ? 0.72f : 1.00f;
        col[2] = (fShown < 0.15f) ? 0.35f : 1.00f;
        col[3] = fA;
        cgi.R_SetColor(col);
        cgi.R_DrawStretchPic(x, y, w * fShown, h, 0.0f, 0.0f, fShown, 1.0f, hFrame);
    }
    cgi.R_SetColor(NULL);
}

/*
=================
CG_DrawMGHeat  (HZM coop)

How hot the machine gun in your hands is: a mounted one from STAT_MGHEAT, which the turret fills as you fire and drains as
it cools (fgame/weapturret.cpp); a carried one counted here. Drawn as the barrel over the ammunition (cg_ammohud.cpp).
=================
*/
void CG_AmmoHudHeat(float heat, qboolean hot, qboolean locked, qboolean mounted, int belt); // cg_ammohud.cpp

extern "C" int CG_CoopDebriefActive(void); // cg_coopdebrief.c

// [ammohud 2026-12-28] may the bottom-right corner (ammo, heat, mount prompt) draw this frame? One test for all three: not
// in a cutscene or under letterbox bars, not over the join card or the debrief, not in the lobby or a briefing (nothing to
// shoot there), not for the dead, not under the Film Room's free camera, not under the scoreboard
// (it covers most of the corner and left the spare count sticking out), not with the HUD switched off.
static qboolean CG_AmmoHudGate(void)
{
    const playerState_t *ps;

    if (CG_CoopCineHudActive() || CG_DemoCamActive() || !cg.snap || !cg_hud->integer || cg.showScores) {
        return qfalse;
    }
    ps = &cg.snap->ps;
    if ((ps->pm_flags & (PMF_NO_HUD | PMF_INTERMISSION)) || ps->stats[STAT_HEALTH] <= 0 || ps->stats[STAT_LETTERBOX] > 0) {
        return qfalse;
    }
    if (CG_CoopJoinCardCover() > 0.001f || CG_CoopDebriefActive()) {
        return qfalse;
    }
    return (strstr(cgs.mapname, "briefing/") || strstr(cgs.mapname, "co_lobby")) ? qfalse : qtrue;
}

static void CG_DrawMGHeat(void)
{
    int      heat, raw;
    qboolean show;

    if (!cg.snap) {
        return;
    }
    // hidden with the rest of the HUD (photo mode, cutscenes, the dead); the heat itself is counted on
    show = CG_AmmoHudGate();
    if (!(cg.snap->ps.pm_flags & PMF_TURRET)) {
        // [v1.10.54] user 2026-11-01: "you need the red meter for mg42/30 cal overheating". The CARRIED MG42 / .30 cal
        // cook off in game.dll (Weapon::CoopHandHeatGun, v1.10.51) but STAT_MGHEAT is the sprint pool off a turret, so
        // the heat cannot be sent. The cgame runs the SAME model from the rounds it sees leave the magazine: +50 x fire
        // delay a round (125 x while cooked), cooling 8/s (25/s once cooked) - the server's numbers - and draws the
        // turret's bar. A round = one step down of STAT_CLIPAMMO; a reload (the clip going UP) is not a shot.
        static int   s_iLastClip = -1, s_iLastWpn = -1, s_iLastT = 0;
        static float s_fHeat     = 0.0f;
        static int   s_bHot      = 0, s_iLockEnd = 0; // [ammohud] a cook-off is a dead gun for 2 s (Weapon::Shoot)
        const char  *wn;
        float        fd = 0.0f, dt;   // fd: heat per round now (bg_misc.cpp BG_CoopHandHeatPerRound, v1.10.64)
        int          wi = cg.snap->ps.activeItems[1], clip = cg.snap->ps.stats[STAT_CLIPAMMO];

        wn = (wi >= 0) ? CG_ConfigString(CS_WEAPONS + wi) : NULL;
        fd = BG_CoopHandHeatPerRound(wn);
        dt       = (s_iLastT && cg.time > s_iLastT) ? (cg.time - s_iLastT) / 1000.0f : 0.0f;
        s_iLastT = cg.time;
        if (dt > 0.5f) { dt = 0.5f; }
        s_fHeat -= (s_bHot ? 25.0f : 8.0f) * dt;
        if (s_fHeat <= 0.0f) { s_fHeat = 0.0f; s_bHot = 0; }
        if (fd <= 0.0f || wi != s_iLastWpn) {
            s_iLastWpn  = wi;
            s_iLastClip = clip;
            if (fd <= 0.0f) { return; }
        }
        if (clip < s_iLastClip && s_iLastClip - clip <= 6) {
            s_fHeat += (float)(s_iLastClip - clip) * (s_bHot ? 2.5f : 1.0f) * fd;
            if (s_fHeat >= 100.0f) {
                s_fHeat = 100.0f;
                if (!s_bHot) { s_iLockEnd = cg.time + 2000; }
                s_bHot = 1;
            }
        }
        s_iLastClip = clip;
        {
            static int s_iNextDbg = 0;
            if (cg.time >= s_iNextDbg && cgi.Cvar_Get("coop_fireDebug", "0", 0)->integer && s_fHeat > 0.5f) {
                s_iNextDbg = cg.time + 400;
                cgi.Printf("^~^~^ HANDHEATHUD heat %.1f hot %d clip %d\n", s_fHeat, s_bHot, clip);
            }
        }
        if (show && s_fHeat > 0.5f) {
            int left = s_iLockEnd - cg.time;
            CG_AmmoHudHeat(s_fHeat * 0.01f, s_bHot ? qtrue : qfalse, (s_bHot && left > 0 && left <= 2000) ? qtrue : qfalse, qfalse, 0);
        }
        return;
    }

    // [user 2026-08-17] STAT_MGHEAT is PACKED - see fgame/weapturret.cpp. There was no free stat
    // slot for the belt count, so one short carries both: belt in bits 0-8, quantised heat in 9-14.
    // beltField 0 = no belt (unlimited) -> draw no number. Ship game.dll and cgame.dll TOGETHER.
    raw  = cg.snap->ps.stats[STAT_MGHEAT];
    heat = (raw >> 9) & 63;
    // [ammohud 2026-12-27] "hot" and "locked" are not sent; both follow from the heat. Full = overheated, and the gun is dead for
    // 2 s (coopheatrates, vehicleturret.cpp); hot until it is cold again. Someone who gets on a gun that is already hot
    // sees it by how fast it cools (25 a second against 8), without the padlock.
    {
        static int s_ent = -1, s_last = 0, s_hot = 0, s_lockEnd = 0, s_refT = 0, s_ref = 0;
        int        ent = cg.snap->ps.clientNum * 1024 + (cg.snap->ps.activeItems[1] & 1023), left;

        if (ent != s_ent || cg.time < s_last || cg.time - s_last > 300) {
            s_ent  = ent;
            s_hot  = 0;
            s_refT = cg.time;
            s_ref  = heat;
        } else if (heat >= 62 && !s_hot) {
            s_hot     = 1;
            s_lockEnd = cg.time + 2000;
        }
        s_last = cg.time;
        if (cg.time - s_refT >= 250) {
            if (s_ref - heat >= 3 && cg.time - s_refT < 400) {
                if (!s_hot && s_ref >= 55) {
                    // it falls this fast from this high: full came and went between two frames (it lasts about 60 ms)
                    s_lockEnd = s_refT + 2000;
                }
                s_hot = 1;
            }
            s_refT = cg.time;
            s_ref  = heat;
        }
        if (heat <= 1) { // a vehicle gun rests at 1
            s_hot = 0;
        }
        left = s_lockEnd - cg.time;
        if (show) {
            CG_AmmoHudHeat(heat / 63.0f, s_hot ? qtrue : qfalse, (s_hot && left > 0 && left <= 2000) ? qtrue : qfalse, qtrue, (raw & 511) - 1);
        }
    }
}

// HZM coop - ADS TUNE seeding: entering tune mode normally snaps the gun to the un-tuned cvar defaults
// (tune mode reads the live cg_ads* cvars instead of the baked per-gun table). Seed those cvars with the
// held gun's BAKED values the first time you hold it in tune mode - and on every gun switch - so the gun
// stays exactly at its real (baked) position and you only nudge the small offset to centre it, instead of
// re-tuning from zero. Only re-seeds on gun change, so your live nudges are never clobbered mid-tune.
static void CG_SeedAdsTuneFromBaked(void)
{
    static int          sLastSeededWpn = -2;
    const adsGunTune_t *t;
    const char         *wpn;
    int                 wi;

    if (!cg_adsTune || !cg_adsTune->integer) {
        sLastSeededWpn = -2; // tune off: re-seed next time it's enabled
        return;
    }
    if (!cg.snap || cg.snap->ps.activeItems[1] < 0) {
        return;
    }
    wi = cg.snap->ps.activeItems[1];
    if (wi == sLastSeededWpn) {
        return; // already seeded this gun this session - keep the user's nudges
    }
    wpn            = CG_ConfigString(CS_WEAPONS + wi);
    t              = CG_FindAdsTune(wpn);
    sLastSeededWpn = wi;
    if (!t) {
        return; // no baked entry for this gun: leave the cvars at their fallback values
    }
    cgi.Cvar_Set("cg_adsPitch", va("%g", t->sPitch));
    cgi.Cvar_Set("cg_adsYaw", va("%g", t->sYaw));
    cgi.Cvar_Set("cg_adsRoll", va("%g", t->sRoll));
    cgi.Cvar_Set("cg_adsShiftX", va("%g", t->sShiftX));
    cgi.Cvar_Set("cg_adsShiftY", va("%g", t->sShiftY));
    cgi.Cvar_Set("cg_adsCrouchPitch", va("%g", t->cPitch));
    cgi.Cvar_Set("cg_adsCrouchYaw", va("%g", t->cYaw));
    cgi.Cvar_Set("cg_adsCrouchRoll", va("%g", t->cRoll));
    cgi.Cvar_Set("cg_adsCrouchShiftX", va("%g", t->cShiftX));
    cgi.Cvar_Set("cg_adsCrouchShiftY", va("%g", t->cShiftY));
}

// HZM coop - ADS tuning overlay: a bright centre crosshair (the bullet aim-point you align the sights to)
// plus a live readout of the held weapon and its tune values. Shown only while cg_adsTune is on.
static void CG_DrawAdsTune(void)
{
    float       cx, cy;
    vec4_t      col;
    char        txt[256];
    const char *wpn = "";

    if (!cg_adsTune || !cg_adsTune->integer) {
        return;
    }

    cx = cgs.glconfig.vidWidth * 0.5f;
    cy = cgs.glconfig.vidHeight * 0.5f;

    // HZM coop - SYMMETRY GUIDE LINES: a dim full-screen cross through the exact centre while tuning, so the
    // iron-sight picture can be judged for left/right (vertical line) and up/down (horizontal line) symmetry.
    // Kept faint so they don't fight the sight. cg_adsGuides 0 = off.
    {
        static cvar_t *adsGuides = NULL;
        if (!adsGuides) {
            adsGuides = cgi.Cvar_Get("cg_adsGuides", "1", CVAR_ARCHIVE);
        }
        if (adsGuides->integer) {
            vec4_t gcol;
            gcol[0] = 0.1f; gcol[1] = 1.0f; gcol[2] = 0.1f; gcol[3] = 0.28f;
            cgi.R_SetColor(gcol);
            cgi.R_DrawBox(cx, 0.0f, 1.0f, (float)cgs.glconfig.vidHeight); // vertical centre line
            cgi.R_DrawBox(0.0f, cy, (float)cgs.glconfig.vidWidth, 1.0f);  // horizontal centre line
        }
    }

    col[0] = 0.1f; col[1] = 1.0f; col[2] = 0.1f; col[3] = 1.0f;
    cgi.R_SetColor(col);
    cgi.R_DrawBox(cx - 6.0f, cy, 13.0f, 1.0f);
    cgi.R_DrawBox(cx, cy - 6.0f, 1.0f, 13.0f);

    if (cg.snap && cg.snap->ps.activeItems[1] >= 0) {
        wpn = CG_ConfigString(CS_WEAPONS + cg.snap->ps.activeItems[1]);
    }
    {
        const char *modeName = (cg_adsMode && cg_adsMode->integer == 1) ? "YAW"
                             : (cg_adsMode && cg_adsMode->integer == 2) ? "SHIFT"
                             : (cg_adsMode && cg_adsMode->integer == 3) ? "ROLL"
                                                                        : "PITCH";
        qboolean    ducked   = (cg.predicted_player_state.pm_flags & PMF_DUCKED) ? qtrue : qfalse;
        Com_sprintf(
            txt,
            sizeof(txt),
            "ADS TUNE [%s] %s   MODE: %s   stand P%.1f Y%.1f R%.1f Sx%.2f Sy%.2f   crouch P%.1f Y%.1f R%.1f Sx%.2f Sy%.2f",
            wpn,
            ducked ? "CROUCH" : "STAND",
            modeName,
            cg_adsPitch->value,
            cg_adsYaw->value,
            cg_adsRoll ? cg_adsRoll->value : 0.f,
            cg_adsShiftX ? cg_adsShiftX->value : 0.f,
            cg_adsShiftY ? cg_adsShiftY->value : 0.f,
            cg_adsCrouchPitch->value,
            cg_adsCrouchYaw->value,
            cg_adsCrouchRoll->value,
            cg_adsCrouchShiftX ? cg_adsCrouchShiftX->value : 0.f,
            cg_adsCrouchShiftY ? cg_adsCrouchShiftY->value : 0.f
        );
    }
    col[0] = 1.0f; col[1] = 1.0f; col[2] = 0.3f; col[3] = 1.0f;
    cgi.R_SetColor(col);
    cgi.R_DrawString(cgs.media.objectiveFont, txt, 30.0f, 40.0f / cgs.uiHiResScale[1], -1, cgs.uiHiResScale);

    cgi.R_SetColor(NULL);
}

// HZM coop - ADS focus VIGNETTE: softly darken the screen edges while aiming, for a "focus on the sights"
// depth-of-field feel (renderergl1 has no true DoF). Fades in/out over ~0.15s. Texture is black with a
// radial alpha (clear centre -> soft-dark edges); drawn full-screen, alpha-blended.
static void CG_DrawAdsVignette(void)
{
    static qhandle_t hVig    = 0;
    static float     fAlpha  = 0.0f;
    static float     fBreath = 0.0f; // HZM coop - eased breath-hold "focus-in" boost (0..1)
    float            step, bstep;
    qboolean         bBreath;

    if (!hVig) {
        hVig = cgi.R_RegisterShaderNoMip("textures/hud/coop_ads_vignette");
    }
    if (!hVig) {
        return;
    }

    // HZM coop - the focus vignette/DoF applies in first-person irons AND the 3P over-the-shoulder aim
    // stage (user request 2026-07-06: shoulder aim gets the same base-ADS effects). In 3P we key off the
    // shoulder camera envelope so the effect engages with the camera ease; breath-hold deepening below
    // stays FP-only (there is no breath system in 3P).
    step = (cg.frametime > 0) ? ((float)cg.frametime / 150.0f) : 1.0f; // ~0.15s in/out
    if (CG_AimingDownSights() && (!cg.renderingThirdPerson || CG_AdsShoulderFrac() > 0.5f)) {
        fAlpha += step;
        if (fAlpha > 1.0f) { fAlpha = 1.0f; }
    } else {
        fAlpha -= step;
        if (fAlpha < 0.0f) { fAlpha = 0.0f; }
    }

    // HZM coop - breath-hold DEEPENS the ADS focus: ease a second value up while ACTIVELY steadying breath
    // (the same state that applies cg_breathZoom), and back down when the hold ends/recharges.
    bstep   = (cg.frametime > 0) ? ((float)cg.frametime / 250.0f) : 1.0f; // ~0.25s, a hair slower than the base
    bBreath = (CG_AimingDownSights() && !cg.renderingThirdPerson && CG_IsBreathSteady()) ? qtrue : qfalse;
    if (bBreath) {
        fBreath += bstep;
        if (fBreath > 1.0f) { fBreath = 1.0f; }
    } else {
        fBreath -= bstep;
        if (fBreath < 0.0f) { fBreath = 0.0f; }
    }

    // HZM coop - drive the renderer's DEPTH OF FIELD from this same eased ADS fade. Set every frame (0 when
    // not aiming) so the gl1 DoF pass (renderergl1 RB_DepthOfField) blurs the edges while you aim and is fully
    // disabled otherwise. cg_dofStrength scales it (0 = off). This is separate from the dark vignette below.
    {
        cvar_t *pDof = cgi.Cvar_Get("cg_dofStrength", "0.6", CVAR_ARCHIVE);
        float   fDof = pDof ? pDof->value : 0.6f;
        // breath-hold softens the world edges a touch MORE (up to +40% blur) to reinforce the focus.
        cgi.Cvar_Set("r_dofBlur", va("%g", (fAlpha + fBreath * 0.4f) * fDof));
    }

    if (fAlpha <= 0.0f) {
        return;
    }

    // draw ONCE full-screen (CG_DrawOverlayFullScreen mirrors the texture into 4 quadrants - meant for a
    // quarter-scope image - which tiled our full vignette into a dark frame). One quad = one big vignette.
    {
        vec4_t col;
        col[0] = 1.0f;
        col[1] = 1.0f;
        col[2] = 1.0f;
        col[3] = fAlpha;
        cgi.R_SetColor(col);
        cgi.R_DrawStretchPic(
            0.0f, 0.0f, (float)cgs.glconfig.vidWidth, (float)cgs.glconfig.vidHeight, 0.0f, 0.0f, 1.0f, 1.0f, hVig
        );
        cgi.R_SetColor(NULL);
    }

    // HZM coop - EXTRA darkening pass while holding breath: stacks a second vignette on top of the base for a
    // stronger "tunnel-in on the sights" focus. cg_adsBreathVignette scales the added darkness (0 = disable).
    if (fBreath > 0.0f) {
        cvar_t *pBVig = cgi.Cvar_Get("cg_adsBreathVignette", "0.55", CVAR_ARCHIVE);
        float   a     = fBreath * (pBVig ? pBVig->value : 0.55f);
        if (a > 0.0f) {
            vec4_t col;
            if (a > 1.0f) { a = 1.0f; }
            col[0] = 1.0f;
            col[1] = 1.0f;
            col[2] = 1.0f;
            col[3] = a;
            cgi.R_SetColor(col);
            cgi.R_DrawStretchPic(
                0.0f, 0.0f, (float)cgs.glconfig.vidWidth, (float)cgs.glconfig.vidHeight, 0.0f, 0.0f, 1.0f, 1.0f, hVig
            );
            cgi.R_SetColor(NULL);
        }
    }
}

// HZM coop - the AMMUNITION CORNER, bottom right: when it shows. What it shows is cg_ammohud.cpp [ammohud, user 2026-12-27:
// "simplified but, based on what kind of mag type each weapon would use ... and the total count"]: the loaded container
// with its rounds, and the spare ones. It replaced the "MAGS n" / "BELT n +n" texts.
void CG_AmmoHudTurret(int belt, qboolean draw);
void CG_AmmoHudCarried(float alpha);
void CG_AmmoHudMount(float env, qboolean offered);

static void CG_DrawMagazines(void)
{
    float alpha;

    if (!CG_AmmoHudGate()) {
        return;
    }
    if (cg.snap->ps.activeItems[1] < 0) {
        return; // no weapon equipped
    }
    if (cg.snap->ps.pm_flags & PMF_TURRET) {
        // on a gun the count is always up, as its heat is (Hardcore and the calm fade never hid them)
        CG_AmmoHudTurret((cg.snap->ps.stats[STAT_MGHEAT] & 511) - 1, qtrue);
        return;
    }
    // HZM MP / coop - Hardcore (user 2026-09-25): the magazine count only while reloading and ~2s after. The trigger is
    // the SERVER's reload state (ps.iViewModelAnim); the client idle flourish only ever injects RECHAMBER.
    if (CG_HardcoreHudActive()) {
        static int s_hcMagUntil = 0;
        const int  va           = cg.snap->ps.iViewModelAnim;
        if (s_hcMagUntil - cg.time > 2000) {
            s_hcMagUntil = 0; // cg.time restarted with a new map
        }
        if (va == VM_ANIM_RELOAD || va == VM_ANIM_RELOAD_SINGLE || va == VM_ANIM_RELOAD_END) {
            s_hcMagUntil = cg.time + 2000;
        }
        if (cg.time >= s_hcMagUntil) {
            return;
        }
    }

    // Hardcore shows it only around a reload (above) - the calm fade must not hide that too
    alpha = CG_HardcoreHudActive() ? 1.0f : s_hudFadeShown;
    CG_AmmoHudCarried(alpha);
    cgi.R_SetColor(NULL);
}

/*
===============================================================================
HZM coop - HUD FADE (user design 2026-07-06)

The persistent HUD chrome (health + ammo panels; the COMPASS is exempt by user
request) fades out after coop_hudFadeTime seconds of "calm" and fades back fast
on any HUD-relevant activity:
  - firing (either barrel) or holding ADS (deliberate engagement)
  - health change (damage taken / heals), ammo or clip change (shots, reloads,
    pickups), weapon switch or weapon pickup
  - objective updates (CS_OBJECTIVES hook in cg_main.c) and incoming suppression
    (CG_AddSuppression hook in cg_view.c) via CG_HudFadeTouch()
Safety: below 25% max health (or dead/DBNO) the HUD never fades.
cgame computes one alpha and publishes it in ui_hudAlpha for the client UI layer
(cl_ui.cpp applies it to the hud_health / hud_ammo menu containers). Transient
panels (objectives list, prompts, weapon bar) keep their own lifetimes.
coop_hudFade 0 disables (classic always-on HUD).
===============================================================================
*/

// coop_hudFadeDebug 1: print every fade-touch with its reason (rate-limited per reason) so a stuck
// always-visible HUD can be diagnosed from qconsole.log.
static void CG_HudFadeDebug(const char *reason)
{
    static cvar_t *pDbg = NULL;
    static int     lastPrint = -100000;
    if (!pDbg) { pDbg = cgi.Cvar_Get("coop_hudFadeDebug", "0", 0); }
    if (pDbg->integer && cg.time - lastPrint > 250) {
        cgi.Printf("^~^~^ HUDFADE touch: %s (t=%d)\n", reason, cg.time);
        lastPrint = cg.time;
    }
}

void CG_HudFadeTouch(void)
{
    s_hudTouchTime = cg.time;
    CG_HudFadeDebug("external (objective/suppression)");
}

static void CG_UpdateHudFade(void)
{
    static cvar_t *pOn = NULL, *pHold = NULL;
    static int     lastHealth = -99999, lastWeap = -99999, lastAmmoSig = -99999, lastOwned = -99999;
    static float   lastPub = -2.0f;
    if (s_hudRepublish) {
        lastPub        = -2.0f; // [jcinstant] CG_CoopJoinCardPreHide wrote the cvar: the next value goes out whatever it is
        s_hudRepublish = 0;
    }
    usercmd_t      ucmd;
    int            h, maxh, weap, ammoSig, owned;
    float          target, step;

    if (!pOn)   { pOn   = cgi.Cvar_Get("coop_hudFade", "1", CVAR_ARCHIVE); }
    if (!pHold) { pHold = cgi.Cvar_Get("coop_hudFadeTime", "5", CVAR_ARCHIVE); }
    if (!cg.snap) {
        return;
    }

    // deliberate inputs: firing or aiming (ADS hold; NOT free-look - that never rests)
    memset(&ucmd, 0, sizeof(ucmd));
    cgi.GetUserCmd(cgi.GetCurrentCmdNumber(), &ucmd);
    if (ucmd.buttons & (BUTTON_ATTACKLEFT | BUTTON_ATTACKRIGHT | BUTTON_COOPADS)) {
        s_hudTouchTime = cg.time;
        CG_HudFadeDebug(va("buttons 0x%x", ucmd.buttons));
    }

    // HZM coop [user 07-10]: viewing the objectives (scoreboard held) keeps the HUD awake so the
    // player can read their health/ammo alongside the objectives.
    if (cg.showScores) {
        s_hudTouchTime = cg.time;
    }

    // HZM coop [user 07-10]: script-driven wake. The server bumps the coop_hudPoke cvar (via a
    // stuffed seta - allowed by the coop_* servercmd whitelist) at moments the cgame can't see on
    // its own, e.g. the INSTANT a medkit heal starts (before health actually ticks up). Any change
    // to the cvar's value is treated as activity.
    {
        static char sLastPoke[32] = "";
        cvar_t    *pPoke = cgi.Cvar_Get("coop_hudPoke", "0", 0);
        if (pPoke && Q_stricmp(pPoke->string, sLastPoke)) {
            if (sLastPoke[0]) {
                s_hudTouchTime = cg.time;
                CG_HudFadeDebug("script poke (coop_hudPoke)");
            }
            Q_strncpyz(sLastPoke, pPoke->string, sizeof(sLastPoke));
        }
    }

    // state deltas: health, ammo+clip, active weapon, owned-weapons mask (pickups)
    h       = cg.snap->ps.stats[STAT_HEALTH];
    weap    = cg.snap->ps.activeItems[1];
    ammoSig = cg.snap->ps.stats[STAT_AMMO] * 1024 + cg.snap->ps.stats[STAT_CLIPAMMO];
    owned   = cg.snap->ps.stats[STAT_WEAPONS];
    if (h != lastHealth || weap != lastWeap || ammoSig != lastAmmoSig || owned != lastOwned) {
        if (lastHealth != -99999) { // very first snapshot is baseline, not activity
            CG_HudFadeDebug(
                va("delta h %d->%d weap %d->%d ammo %d->%d owned %d->%d",
                   lastHealth, h, lastWeap, weap, lastAmmoSig, ammoSig, lastOwned, owned)
            );
        }
        s_hudTouchTime = cg.time;
        lastHealth = h;
        lastWeap = weap;
        lastAmmoSig = ammoSig;
        lastOwned = owned;
    }

    // hurt/downed safety: the red health warning must never hide
    maxh = cg.snap->ps.stats[STAT_MAXHEALTH];
    if (h <= 0 || (maxh > 0 && h * 4 <= maxh)) {
        s_hudTouchTime = cg.time;
        CG_HudFadeDebug(va("low health %d/%d", h, maxh));
    }

    // [user 07-11] IN COVER or DOWN (DBNO): keep the HUD up the WHOLE time. Posted in cover you're holding a
    // position and watching; downed you need to read your state while bleeding out - neither should let the
    // health/ammo panels fade. coop_dbnoView is the per-client DBNO signal (also forces the bleed-out view).
    {
        static cvar_t *pHudDbno = NULL;
        if (!pHudDbno) { pHudDbno = cgi.Cvar_Get("coop_dbnoView", "0", 0); }
        if ((cg.predicted_player_state.pm_flags & PMF_COOP_COVER) || (pHudDbno && pHudDbno->integer)) {
            s_hudTouchTime = cg.time;
        }
    }

    // [user 07-12] BOMB TIMER: while the engine stopwatch is counting down (a charge was planted / a fuse
    // is burning), keep the HUD up - planting UNFADES it instantly and it stays readable for the whole
    // countdown; once the timer expires (or is cleared via 'stopwatch 0') normal fading resumes.
    // Running-test mirrors CG_DrawStopwatch exactly (same clock: cg.time).
    if (cgi.stopWatch->iStartTime && cgi.stopWatch->iStartTime < cgi.stopWatch->iEndTime
        && cgi.stopWatch->iEndTime > cg.time) {
        s_hudTouchTime = cg.time;
        CG_HudFadeDebug("stopwatch running (bomb timer)");
    }

    // [user 2026-09-09, bug-2555] SPRINTING OR RECOVERING. None of the wakes above fire for it -
    // not the fire/ADS buttons, not a health or ammo delta, not cover, not DBNO - so a player who
    // had been quiet for coop_hudFadeTime would sprint and watch a FADED stamina arc, and the whole
    // ~9.5 s refill would always complete behind the fade, because recovering is by definition
    // quiet. Any value that is neither 0 (no data) nor 101 (full) means the pool is in motion.
    // Gated on PMF_TURRET because the stat carries MG heat while mounted (see bg_public.h).
    if (!(cg.snap->ps.pm_flags & PMF_TURRET)) {
        static int lastStamRaw = -1;
        int        stamRaw     = cg.snap->ps.stats[STAT_MGHEAT] & 127; // [bug-3372] bit 128 = sprint latch

        // [vet 2026-09-09] Wake on a CHANGE, not on "the value is not full". The original test
        // pinned the entire HUD awake for as long as the pool sat at anything other than exactly
        // full, so any resting value short of the top would have held every panel on screen for
        // ever. A change is what "the player is exerting himself" actually means.
        if (stamRaw > 0 && stamRaw != lastStamRaw) {
            s_hudTouchTime = cg.time;
        }
        lastStamRaw = stamRaw;
    }

    // [user 07-12] OBJECTIVES MENU OPEN (the O toggle): unfade instantly and stay up for as long as the
    // menu is open - the player is READING; fading the health/ammo away next to it made no sense. The
    // client-side flag is set 1/0 by ui/coop_objectives/obj_add|rem.cfg (and reset on spawn by obj_reset.cfg).
    {
        static cvar_t *pObjOpen = NULL;
        if (!pObjOpen) { pObjOpen = cgi.Cvar_Get("coop_objOpen", "0", 0); }
        if (pObjOpen && pObjOpen->integer) {
            s_hudTouchTime = cg.time;
        }
    }

    if (pOn->integer) {
        float hold = pHold->value;
        if (hold < 1.0f) { hold = 1.0f; }
        target = (cg.time - s_hudTouchTime < (int)(hold * 1000.0f)) ? 1.0f : 0.0f;
    } else {
        target = 1.0f;
    }

    // fast in (~0.2s), gentle out (~0.75s)
    step = (cg.frametime > 0) ? (float)cg.frametime / ((target > s_hudFadeAlpha) ? 200.0f : 750.0f) : 1.0f;
    if (target > s_hudFadeAlpha) {
        s_hudFadeAlpha += step;
        if (s_hudFadeAlpha > 1.0f) { s_hudFadeAlpha = 1.0f; }
    } else if (target < s_hudFadeAlpha) { // [ammohud 2026-12-27] not at rest: full on, it dropped a step and came back every other frame
        s_hudFadeAlpha -= step;
        if (s_hudFadeAlpha < 0.0f) { s_hudFadeAlpha = 0.0f; }
    }
    // [bug-3950] one shaped value for every consumer; the UI layer (hud_health / hud_ammo / hud_items / hud_weapons /
    // ui_addhud panels) and the item readout read it through ui_hudAlpha
    s_hudFadeShown = s_hudFadeAlpha * s_hudFadeAlpha;

    // HZM coop - HARDCORE host rule hides ONLY the health bar, through the client's health-only alpha (cl_ui.cpp
    // UI_ApplyHudFadeAlpha reads ui_hudHealthAlpha). The shared ui_hudAlpha lever the MP branch below uses would also
    // blank the objectives panel, the bomb / fuse stopwatches and every ui_addhud panel - coop needs those. Published
    // on change only; an old exe ignores it and keeps its health bar (fail-open).
    {
        static int s_lastHcHealth = -1;
        // [bug-3954] a briefing map shows no health cluster either: it sat under the ready-up roster (the cross over the
        // first name). ui_hudHealthAlpha touches ONLY hud_health, so the briefing's ui_addhud slides (which ride
        // ui_hudAlpha) are untouched. Same map test as CG_DrawCoopItems.
        const int  hcHealth       = (CG_CoopHardcoreActive() || strstr(cgs.mapname, "briefing/")) ? 1 : 0;
        if (hcHealth != s_lastHcHealth) {
            cgi.Cvar_Set("ui_hudHealthAlpha", hcHealth ? "0" : "1");
            s_lastHcHealth = hcHealth;
        }
    }

    // HZM MP - HARDCORE hides the persistent health/ammo chrome by forcing the PUBLISHED alpha to 0.
    // MP only (CG_MpHardcoreActive gates on cgs.mpHardcore + !coop session), so coop's fade is untouched.
    // Only the published value is overridden, not the internal s_hudFadeAlpha, so normal fading resumes
    // the instant the flag clears (the next non-hardcore frame republishes the real alpha because lastPub
    // was left at 0). NOTE: ui_hudAlpha drives BOTH the hud_health AND hud_ammo menus (cl_ui.cpp
    // UI_ApplyHudFadeAlpha), so this also hides the ammo panel - the health bar is a client URC menu, not
    // cgame-drawn, and ui_hudAlpha is the only cgame-side lever for it (it is shared with ammo). The
    // crosshair and stamina arc are hidden at their own draw sites above.
    if (CG_MpHardcoreActive()) {
        if (lastPub != 0.0f) {
            cgi.Cvar_Set("ui_hudAlpha", "0");
            lastPub = 0.0f;
        }
        return;
    }

    // publish for the client UI layer - on change only (no per-frame cvar churn at rest)
    {
        // [jcinstant 2026-11-22] the join card / its load cover hides the UI chrome (health cluster, ammo, weapon bar)
        // it would otherwise sit over; only the published value, so the fade clock itself is untouched
        float pub = s_hudFadeShown * (1.0f - CG_CoopJoinCardCover());
        if (pub < lastPub - 0.002f || pub > lastPub + 0.002f || (pub != lastPub && (pub == 0.0f || pub == 1.0f))) {
            cgi.Cvar_Set("ui_hudAlpha", va("%.3f", pub));
            lastPub = pub;
        }
    }
}

/*
===============================================================================
HZM coop - TOP COMPASS BAR (user design 2026-09-13, hzm-mohaa-coop-mod/_research/compass_bar_design.md)

A heading strip across the top centre that REPLACES the round hud_compass ring while it is live:
a fixed 150-degree arc, 5-degree ticks, a label every 15 degrees, 8 cardinal letters, a centre
heading readout, the current objective (with its distance in metres) and same-team teammates.

COOP-ONLY (v1). The bar is LIVE only when all three hold:
  - the player pref coop_compassBar is on (CVAR_ARCHIVE, seeded in coop_defaults.cfg);
  - a coop script set the session flag coop_isCoopSession (player.scr stufftexts it on setup and
    re-pushes it from ::manage; it is reset to 0 on every CG_Init and CG_Shutdown). No MP file may
    name it - docs/tools/check_mp_isolation.py clause 15;
  - the exe registered coop_compassBarExe, i.e. it knows how to move the DM box. A new cgame on an
    older exe therefore draws nothing rather than a bar under an unmoved kill feed.

LIVE vs VISIBLE. coop_compassBarLive (flags 0) carries the band height in real pixels, or 0. It is
written on change only and derives from the three conditions above plus the resolution - never
from the per-frame gates - so the ring cannot flicker back during a scope or a cutscene. cl_ui.cpp
hides the ring and moves the DM box down by exactly that many pixels; at 0 the layout is stock.
CG_CompassBarVisible is the per-frame half. Turret and vehicle seats read STAT_INZOOM 80 and set
PMF_CAMERA_VIEW, so both of those gates exempt PMF_TURRET or every vehicle would lose the bar.

FADE. The bar follows the HUD fade on the same clock (s_hudFadeAlpha), squared like the stamina arc
(bug-2555: a thin bright stroke outlives a dark panel at the same alpha), with a hard early-out, and
the markers go with it (floor 0, user decision 2026-09-13). The only new wake is an edge: the
current objective index changing (CG_CompassBarObjectiveChanged).

ROWS. The mockup drew markers over the tick labels (the objective star on a number, teammate
chevrons on S and W). Labels now own the top row outright; ticks hang from its bottom edge and the
markers sit in the row below, bottom-aligned to the band and capped to that row's height, so a
marker can cross a tick but never reach a label. Distance and name text live in the marker row too.
The band stays at 0.040H, clear of the XP popup (virtual y21) and the ready-gate prompt (y20).

There is no scissor, rotation or triangle primitive (cg_public.h): ticks, the band and every marker
are *white stretch-pics (markers one quad per pixel row), all in real pixels from vidWidth/Height.
coop_compassProbe 1 prints the deciding inputs every 0.5 s as "^~^~^ CBPROBE" lines.
===============================================================================
*/

#define CB_ARC           150.0f // degrees across the bar - fixed, so ADS (fov) never rescales it
#define CB_MARKER_FLOOR  0.0f   // marker alpha floor under the HUD fade (user decision: markers fade out too)
#define CB_SENTINEL_L    1730   // Player::UpdateStats writes exactly this triple when there is no objective location
#define CB_SENTINEL_R    1870
#define CB_SENTINEL_C    1800
#define CB_MATE_MAX_AGE  5000   // ms a radar-only teammate stays on the bar
#define CB_MATE_FADE_AGE 1500   // ms before a radar-only teammate starts fading by packet age
#define CB_NAME_DEG      4.0f   // a teammate's name shows only this close to the centre

static cvar_t *s_cbOn      = NULL; // coop_compassBar         pref, ARCHIVE
static cvar_t *s_cbScale   = NULL; // coop_compassBarScale    pref, ARCHIVE, clamped 0.75..1.0
static cvar_t *s_cbOpacity = NULL; // coop_compassBarOpacity  pref, ARCHIVE, clamped 0.3..1.0
static cvar_t *s_cbObj     = NULL; // coop_compassBarObj      pref, ARCHIVE (2 = all active is not in v1; drawn as 1)
static cvar_t *s_cbMates   = NULL; // coop_compassBarMates    pref, ARCHIVE
static cvar_t *s_cbLive    = NULL; // coop_compassBarLive     published band height px, flags 0
static cvar_t *s_cbSession = NULL; // coop_isCoopSession      set by coop script, flags 0
// MP analog of coop_isCoopSession: the MP framework sets it so the modern compass bar draws in multiplayer
// too (user 2026-09-17). Coop never sets it, so coop is byte-identical. The cvar name is only ever written
// inside the HZM-MP hook markers below (isolation clause 14, mp_compass_session).
static cvar_t *s_cbMpSession = NULL; // the MP compass-session flag, set by MP script, flags 0
static cvar_t *s_cbExe     = NULL; // coop_compassBarExe      CVAR_ROM "1" from an exe that honours the band
static cvar_t *s_cbProbe   = NULL; // coop_compassProbe       dev probe, flags 0
static cvar_t *s_cbMarks   = NULL; // coop_objMarks           [bug-13541] extra objective points "x:y:z,..." / "-", set by coop script, flags 0
static cvar_t *s_cbOfficers = NULL; // coop_offMarks         [bug-15099] officers a player has seen "ent:state:x:y:z,..." / "-", set by coop script, flags 0

enum { CB_DIAMOND, CB_CHEVRON, CB_CHEVRON_HOLLOW, CB_CARET_LEFT, CB_CARET_RIGHT };

typedef struct {
    float cx, half, ppd;          // centre x, half width, pixels per degree
    float top, band;              // top margin and bottom edge (the published band height)
    float labelH, labelCy;        // label row height and centre
    float tickTop;                // ticks hang from here; the marker row lies below it
    float numPx, cardPx, smallPx; // text heights: numbers + NE/SE/SW/NW, N/E/S/W, marker-row text
    float edgeW, clampPx;         // edge fade width, current-objective pin distance from centre
    int   objPx, matePx;          // marker sizes, capped to the marker row
    int   tickW, minorH, majorH, cardH;
} cbGeo_t;

typedef struct {
    char          txt[8];
    fontheader_t *font;
    float         x, px, alpha;
    qboolean      north;
} cbLabel_t;

typedef struct {
    int      clientNum;
    float    x, alpha, absDeg;
    qboolean hollow;
} cbMate_t;

static float CB_Abs(float v)
{
    return (v < 0.0f) ? -v : v;
}

static float CB_Round(float v)
{
    return (float)floor(v + 0.5f);
}

static float CG_CompassBarClamp(float v, float lo, float hi)
{
    if (!(v >= lo)) {
        return lo; // also catches NaN from a garbage cvar
    }
    return (v > hi) ? hi : v;
}

static void CG_CompassBarCvars(void)
{
    if (s_cbOn) {
        return;
    }
    s_cbOn      = cgi.Cvar_Get("coop_compassBar", "1", CVAR_ARCHIVE);
    s_cbScale   = cgi.Cvar_Get("coop_compassBarScale", "1.0", CVAR_ARCHIVE);
    s_cbOpacity = cgi.Cvar_Get("coop_compassBarOpacity", "0.9", CVAR_ARCHIVE);
    s_cbObj     = cgi.Cvar_Get("coop_compassBarObj", "1", CVAR_ARCHIVE);
    s_cbMates   = cgi.Cvar_Get("coop_compassBarMates", "1", CVAR_ARCHIVE);
    // flags 0 on the three below: server-drivable or derived, so none of them may ever reach a config.
    // Registered EAGERLY (from CG_Init) because a stuffed "set" of a cvar that does not exist yet lands
    // user-created - the coop_cineHud / coop_voxCut first-frame trap (bug-2318).
    s_cbLive    = cgi.Cvar_Get("coop_compassBarLive", "0", 0);
    s_cbSession = cgi.Cvar_Get("coop_isCoopSession", "0", 0);
    // HZM-MP-BEGIN(mp_compass_reg)
    s_cbMpSession = cgi.Cvar_Get("coop_mpCompass", "0", 0); // MP session flag - eager (bug-2318 first-frame trap)
    // HZM-MP-END(mp_compass_reg)
    s_cbExe     = cgi.Cvar_Get("coop_compassBarExe", "", 0); // an old exe never registers it: "" reads 0
    s_cbProbe   = cgi.Cvar_Get("coop_compassProbe", "0", 0);
    s_cbMarks   = cgi.Cvar_Get("coop_objMarks", "-", 0); // [bug-13541] eager (bug-2318 first-frame trap)
    s_cbOfficers = cgi.Cvar_Get("coop_offMarks", "-", 0); // [bug-15099] eager, as above
    cgi.Cvar_Get("coop_emoteU", "", 0); // [emotes] the Tab wheel's padlocks (coop_mod/emotes.scr) - eager, flags 0, never archived
}

static void CG_CompassBarReset(void)
{
    CG_CompassBarCvars();
    cgi.Cvar_Set("coop_isCoopSession", "0");
    // HZM-MP-BEGIN(mp_compass_reset)
    cgi.Cvar_Set("coop_mpCompass", "0"); // clean slate each map; re-set on MP spawn
    // HZM-MP-END(mp_compass_reset)
    cgi.Cvar_Set("coop_compassBarLive", "0");
    cgi.Cvar_Set("coop_objMarks", "-"); // [bug-13541] a map that publishes none never shows the last map's points
    cgi.Cvar_Set("coop_offMarks", "-"); // [bug-15099] the same for the officers
    cgi.Cvar_Set("coop_emoteU", ""); // [emotes] a new server re-publishes its own; until then only the free emote shows unlocked
}

void CG_CompassBarInit(void)
{
    CG_CompassBarReset();
}

void CG_CompassBarShutdown(void)
{
    CG_CompassBarReset();
}

// CS_CURRENT_OBJECTIVE changed value (cg_main.c). Wakes the HUD fade so the new marker is seen - only
// while the bar is live, so MP and a coop player with the bar off keep today's fade exactly.
void CG_CompassBarObjectiveChanged(void)
{
    CG_CompassBarCvars();
    if (!s_cbLive->integer) {
        return;
    }
    s_hudTouchTime = cg.time;
    CG_HudFadeDebug("current objective changed (CS_CURRENT_OBJECTIVE)");
}

static int CG_CompassBarBandPx(void)
{
    float s = CG_CompassBarClamp(s_cbScale->value, 0.75f, 1.0f);

    return (int)(0.040f * (float)cgs.glconfig.vidHeight * s + 0.5f);
}

// Written on change only (the ui_hudAlpha pattern). Compared against the cvar itself rather than a private
// copy, so a stray console or server write to coop_compassBarLive is corrected on the next frame.
static void CG_CompassBarPublishLive(void)
{
    int live = 0;

    if (s_cbOn->integer && (s_cbSession->integer || s_cbMpSession->integer) && s_cbExe->integer
        && cgs.glconfig.vidHeight > 0) {
        live = CG_CompassBarBandPx();
    }
    if (!live && CG_CoopJoinCardCover() >= 0.999f) {
        live = 1; // [jcinstant 2026-11-22] the UI's ring compass (exempt from the HUD fade) is hidden under the join card
    }
    if (live != s_cbLive->integer) {
        cgi.Cvar_Set("coop_compassBarLive", va("%i", live));
    }
}

// [jcinstant 2026-11-22] called from CG_DrawActiveFrame, BEFORE this frame's UI layer draws the health / ammo / weapon
// chrome and the ring compass: while the join card (or its load cover) is fully up, both are hidden from the very first
// frame. CG_UpdateHudFade / CG_CompassBarPublishLive (CG_Draw2D) keep publishing as before; they compare against what
// is published, so the two never fight.
void CG_CoopJoinCardHudEarly(void)
{
    static cvar_t *pHudA = NULL;
    if (!cg.snap || CG_CoopJoinCardCover() < 0.999f) {
        return;
    }
    if (!pHudA) {
        pHudA = cgi.Cvar_Get("ui_hudAlpha", "1", 0);
    }
    if (pHudA->value != 0.0f) {
        cgi.Cvar_Set("ui_hudAlpha", "0");
    }
    CG_CompassBarCvars();
    CG_CompassBarPublishLive();
}

// [jcinstant 2026-11-22] the UI applies ui_hudAlpha / the compass hide BEFORE the cgame draws, i.e. one frame late, so
// the first frame after a load showed the health cross and the ring compass over the join card (PrintWindow capture,
// coop_fl_1_1). At CG_Init on a map whose serverinfo says the card runs, both go off before the first frame; the first
// CG_UpdateHudFade / CG_CompassBarPublishLive then publish the real values (a player who is not a free spectator gets
// his HUD back one frame later).
void CG_CoopJoinCardPreHide(void)
{
    if (atoi(Info_ValueForKey(CG_ConfigString(CS_SERVERINFO), "coop_specHold")) != 1) {
        return;
    }
    cgi.Cvar_Set("ui_hudAlpha", "0");
    s_hudRepublish = 1;
    CG_CompassBarCvars();
    cgi.Cvar_Set("coop_compassBarLive", "1");
}

static qboolean CG_CompassBarVisible(void)
{
    const playerState_t *ps;
    int                  pmf;

    // FIRST and unconditional: the accessor consumes coop_cineHud and ages its deadline
    if (CG_CoopCineHudActive()) {
        return qfalse;
    }
    if (!cg.snap || !s_cbLive->integer || !cg_hud->integer) {
        return qfalse;
    }
    ps  = &cg.snap->ps;
    pmf = ps->pm_flags;
    // lobby (drawhud 0), intermission, spectating (while following, ps is the other player's state)
    if (pmf & (PMF_NO_HUD | PMF_INTERMISSION | PMF_SPECTATING)) {
        return qfalse;
    }
    // the letterbox is painted BEFORE CG_Draw2D, so cgame 2D would otherwise sit on top of it
    if (ps->stats[STAT_LETTERBOX] > 0) {
        return qfalse;
    }
    // NOT gated on PMF_CAMERA_VIEW: it stays set through free-look rides such as the m1l1 truck bed (runtime
    // 2026-09-13: camview=1 while the player turned 6 -> 40 degrees), where the stock HUD and round ring stay up.
    // Hiding the bar there left the player with no compass at all. Real cutscenes hide the HUD through the
    // cinematic hold, PMF_NO_HUD and the letterbox checks above.
    // dead. While riding, STAT_HEALTH carries the VEHICLE's health, so a seat is never "dead" here
    if (!(ps->stats[STAT_HEALTH] > 0 || (pmf & PMF_TURRET))) {
        return qfalse;
    }
    // scoped rifle / binoculars use 15..30; every VehicleTurretGun user, tank drivers included, reads 80
    if (ps->stats[STAT_INZOOM] > 0 && ps->stats[STAT_INZOOM] <= 30 && !(pmf & PMF_TURRET)) {
        return qfalse;
    }
    return qtrue;
}

static void CG_CompassBarGeometry(cbGeo_t *g)
{
    float H = (float)cgs.glconfig.vidHeight;
    float W = (float)cgs.glconfig.vidWidth;
    float s = CG_CompassBarClamp(s_cbScale->value, 0.75f, 1.0f);
    float bw, avail;

    // width: 0.42W, capped at 0.75H so ultrawide does not get a 3000 px strip and the half-width stays
    // clear of hud_timelimit/hud_score at top-right
    bw         = CB_Round(((0.42f * W < 0.75f * H) ? 0.42f * W : 0.75f * H) * s);
    g->cx      = (float)floor(W * 0.5f);
    g->half    = bw * 0.5f;
    g->ppd     = bw / CB_ARC;
    g->band    = (float)CG_CompassBarBandPx(); // exactly the published value, so the DM box meets the band
    g->top     = CB_Round(0.004f * H * s);
    g->numPx   = 0.0160f * H * s;
    g->cardPx  = 0.0185f * H * s;
    g->smallPx = 0.0130f * H * s;
    g->labelH  = CB_Round(g->cardPx);
    g->labelCy = g->top + g->labelH * 0.5f;
    g->tickTop = g->top + g->labelH + 1.0f;
    g->edgeW   = 0.12f * g->half;
    g->clampPx = g->half - 0.012f * H * s;

    // the marker row: from the tick top to the band bottom, less one row for the dark rim, so the
    // rim's top row still lies below the label row
    avail     = g->band - 2.0f - g->tickTop;
    g->objPx  = (int)CB_Round(0.016f * H * s);
    g->matePx = (int)CB_Round(0.013f * H * s);
    if ((float)g->objPx > avail) {
        g->objPx = (int)avail;
    }
    if ((float)g->matePx > avail) {
        g->matePx = (int)avail;
    }

    g->tickW  = (int)CB_Round(0.0019f * H);
    g->minorH = (int)CB_Round(0.0045f * H * s);
    g->majorH = (int)CB_Round(0.0070f * H * s);
    g->cardH  = (int)CB_Round(0.0090f * H * s);
    if (g->tickW < 1) {
        g->tickW = 1;
    }
    if (g->minorH < 1) {
        g->minorH = 1;
    }
}

// smoothstep over the outer 12% of each half - there is no scissor, so the ends fade instead of clipping
static float CG_CompassBarEdge(const cbGeo_t *g, float x)
{
    float t = (g->half - CB_Abs(x - g->cx)) / g->edgeW;

    if (t <= 0.0f) {
        return 0.0f;
    }
    if (t >= 1.0f) {
        return 1.0f;
    }
    return t * t * (3.0f - 2.0f * t);
}

// One *white quad snapped to whole pixels. Adjacent quads that share a float edge round it identically,
// so the stepped band has no gaps or doubled columns.
static void CG_CompassBarQuad(qhandle_t hWhite, float x0, float y0, float x1, float y1)
{
    x0 = CB_Round(x0);
    x1 = CB_Round(x1);
    y0 = CB_Round(y0);
    y1 = CB_Round(y1);
    if (x1 <= x0) {
        x1 = x0 + 1.0f;
    }
    if (y1 <= y0) {
        return;
    }
    cgi.R_DrawStretchPic(x0, y0, x1 - x0, y1 - y0, 0.0f, 0.0f, 1.0f, 1.0f, hWhite);
}

// A marker as one quad per pixel row, cropped to the bar. grow widens every span and adds a row above
// and below, which is how the dark rim is drawn under the fill.
static void CG_CompassBarShape(qhandle_t hWhite, const cbGeo_t *g, int shape, float cx, float bottom, int size, float grow)
{
    float hw    = (float)size * 0.5f;
    float thick = (shape == CB_CHEVRON_HOLLOW) ? (float)size * 0.16f : (float)size * 0.30f;
    float lo    = g->cx - g->half;
    float hi    = g->cx + g->half;
    int   ig    = (int)grow;
    int   r;

    if (thick < ((shape == CB_CHEVRON_HOLLOW) ? 1.0f : 2.0f)) {
        thick = (shape == CB_CHEVRON_HOLLOW) ? 1.0f : 2.0f;
    }

    for (r = -ig; r < size + ig; r++) {
        float y  = bottom - (float)size + (float)r;
        float rc = (float)r + 0.5f; // row centre; the rim rows reuse the nearest real row
        float spans[4];
        int   n = 0, k;

        if (rc < 0.5f) {
            rc = 0.5f;
        } else if (rc > (float)size - 0.5f) {
            rc = (float)size - 0.5f;
        }

        switch (shape) {
        case CB_DIAMOND:
            {
                float w  = hw * (1.0f - CB_Abs(rc - hw) / hw);
                spans[0] = cx - w - grow;
                spans[1] = cx + w + grow;
                n        = 1;
            }
            break;
        case CB_CHEVRON:
        case CB_CHEVRON_HOLLOW:
            {
                // a "v": the arms start at the edges on the top row and meet at the bottom
                float o  = (hw - thick * 0.5f) * (1.0f - rc / (float)size);
                float th = thick * 0.5f + grow;
                if (o <= th) {
                    spans[0] = cx - o - th;
                    spans[1] = cx + o + th;
                    n        = 1;
                } else {
                    spans[0] = cx - o - th;
                    spans[1] = cx - o + th;
                    spans[2] = cx + o - th;
                    spans[3] = cx + o + th;
                    n        = 2;
                }
            }
            break;
        case CB_CARET_LEFT:
        case CB_CARET_RIGHT:
            {
                float w   = (float)size * 0.8f * (1.0f - CB_Abs(rc - hw) / hw);
                float tip = (shape == CB_CARET_LEFT) ? cx - (float)size * 0.4f : cx + (float)size * 0.4f;
                if (shape == CB_CARET_LEFT) {
                    spans[0] = tip - grow;
                    spans[1] = tip + w + grow;
                } else {
                    spans[0] = tip - w - grow;
                    spans[1] = tip + grow;
                }
                n = 1;
            }
            break;
        }

        for (k = 0; k < n; k++) {
            float x0 = spans[k * 2], x1 = spans[k * 2 + 1];
            if (x0 < lo) {
                x0 = lo;
            }
            if (x1 > hi) {
                x1 = hi;
            }
            if (x1 > x0) {
                CG_CompassBarQuad(hWhite, x0, y, x1, y + 1.0f);
            }
        }
    }
}

static float CG_CompassBarTextWidth(fontheader_t *font, const char *txt, float px)
{
    if (!font || !font->sgl[0] || font->sgl[0]->height <= 0.0f) {
        return 0.0f;
    }
    return (float)cgi.UI_FontStringWidth(font, txt, -1) * (px / font->sgl[0]->height);
}

// R_DrawString scales the glyphs AND the passed position by pvVirtualScreen (tr_font.cpp), so a uniform
// {k,k} with the position divided by k puts a string of real pixel height px exactly where asked -
// independent of the 640x480 virtual space and of cgs.uiHiResScale. align: -1 left, 0 centre, 1 right.
static void CG_CompassBarText(fontheader_t *font, const char *txt, float x, float cy, float px, int align, const vec4_t col)
{
    vec2_t k;
    vec4_t shadow;
    float  w, y;

    if (!font || !font->sgl[0] || font->sgl[0]->height <= 0.0f || col[3] <= 0.004f) {
        return;
    }
    k[0] = k[1] = px / font->sgl[0]->height;
    w           = (float)cgi.UI_FontStringWidth(font, txt, -1) * k[0];
    if (align == 0) {
        x -= w * 0.5f;
    } else if (align > 0) {
        x -= w;
    }
    x = CB_Round(x);
    y = CB_Round(cy - px * 0.5f);

    shadow[0] = shadow[1] = shadow[2] = 0.0f;
    shadow[3]                         = col[3] * 0.85f;
    cgi.R_SetColor(shadow);
    cgi.R_DrawString(font, txt, (x + 1.0f) / k[0], (y + 1.0f) / k[1], -1, k);
    cgi.R_SetColor(col);
    cgi.R_DrawString(font, txt, x / k[0], y / k[1], -1, k);
}

// STAT_OBJECTIVECENTER is VIEW-relative, in tenths: AngleSubtract(v_angle, toYaw(objective - centroid)) + 180
// (Player::UpdateStats). Undone against the SAME snapshot's viewangles, so it neither swims against the
// predicted view nor depends on the seat. Returns the objective's world yaw.
static qboolean CG_CompassBarObjectiveYaw(float *outYaw)
{
    const playerState_t *ps = &cg.snap->ps;
    int                  l  = ps->stats[STAT_OBJECTIVELEFT];
    int                  r  = ps->stats[STAT_OBJECTIVERIGHT];
    int                  c  = ps->stats[STAT_OBJECTIVECENTER];

    if (cg.ObjectivesCurrentIndex < 0 || cg.ObjectivesCurrentIndex >= MAX_OBJECTIVES) {
        return qfalse; // current_objectives 0 sends -1
    }
    if (l <= 0 || r <= 0 || c <= 0) {
        return qfalse; // not written by the server (clamped 1..3599 once it is)
    }
    // no location. A real location yields this exact triple only inside a <0.1 degree cone dead ahead
    // within ~227 units, so hiding on an exact match costs nothing
    if (l == CB_SENTINEL_L && r == CB_SENTINEL_R && c == CB_SENTINEL_C) {
        return qfalse;
    }
    *outYaw = AngleNormalize360(ps->viewangles[YAW] - ((float)c * 0.1f - 180.0f));
    return qtrue;
}

// LEFT/RIGHT sit (60 - atan(300 / dist)) degrees either side of CENTER, clamped to 7 when near, so the
// distance reads back. Resolution coarsens with range, which is why it is shown as "~N m".
static float CG_CompassBarDecodeDistance(qboolean *outHere)
{
    const playerState_t *ps  = &cg.snap->ps;
    int                  d   = (ps->stats[STAT_OBJECTIVERIGHT] - ps->stats[STAT_OBJECTIVELEFT] + 3600) % 3600;
    float                off = (float)d * 0.05f;
    float                a;

    *outHere = qfalse;
    if (off <= 7.05f) {
        *outHere = qtrue; // the spread is at its near clamp: "here", no number
        return 0.0f;
    }
    a = 60.0f - off;
    if (a < 0.05f) {
        a = 0.05f;
    }
    return 300.0f / (float)tan(DEG2RAD(a));
}

// Exact distance from the configstring loc, used only when it is provably the point the stat follows: the
// current index, not TOW/Liberation (per-team locations behind one shared configstring), and within 2
// degrees of the stat bearing. set_objective_pos maps leave loc stale, and the bearing test catches that.
static qboolean CG_CompassBarLocDistance(float objYaw, float *outDist, float *outDyaw)
{
    const cobjective_t *obj;
    vec3_t              delta;
    float               locYaw;

    if (cg.ObjectivesCurrentIndex < 0 || cg.ObjectivesCurrentIndex >= MAX_OBJECTIVES) {
        return qfalse;
    }
    obj = &cg.Objectives[cg.ObjectivesCurrentIndex];
    if (!obj->hasLoc || cgs.gametype >= GT_TOW) {
        return qfalse;
    }
    VectorSubtract(obj->loc, cg.snap->ps.origin, delta);
    locYaw   = (float)(atan2(delta[1], delta[0]) * (180.0 / M_PI));
    *outDyaw = AngleSubtract(locYaw, objYaw);
    *outDist = VectorLength(delta);
    return (*outDyaw >= -2.0f && *outDyaw <= 2.0f) ? qtrue : qfalse;
}

// 1 map unit = 1 inch
static void CG_CompassBarDistanceText(char *buf, int size, float units, qboolean exact)
{
    int m = (int)(units * 0.0254f + 0.5f);

    if (!exact && m >= 100) {
        m = ((m + 5) / 10) * 10;
    }
    Com_sprintf(buf, size, exact ? "%i m" : "~%i m", m);
}

static void CG_CompassBarAddMate(
    cbMate_t *list, int *count, const cbGeo_t *g, float camYaw, int clientNum, const float *me, float wx, float wy,
    float alphaMul, qboolean hollow
)
{
    float     yaw, deg, x;
    cbMate_t *m;

    if (*count >= MAX_CLIENTS || (wx == me[0] && wy == me[1])) {
        return;
    }
    yaw = (float)(atan2(wy - me[1], wx - me[0]) * (180.0 / M_PI));
    deg = AngleSubtract(yaw, camYaw); // engine yaw runs counter-clockwise: + is to the LEFT
    x   = g->cx - deg * g->ppd;
    if (CB_Abs(x - g->cx) > g->half) {
        return; // outside the arc: teammates are hidden, never pinned
    }
    m            = &list[(*count)++];
    m->clientNum = clientNum;
    m->x         = x;
    m->alpha     = alphaMul * CG_CompassBarEdge(g, x);
    m->absDeg    = CB_Abs(deg);
    m->hollow    = hollow;
}

// coop_compassProbe 1 - the values design section 7.2 step 2 needs, printed OUTSIDE every gate (TRAPS T14)
static void CG_CompassBarProbe(qboolean visible)
{
    static int           nextPrint = 0;
    const playerState_t *ps;
    char                 ages[320];
    float                camYaw, north, objYaw = 0.0f, decoded, locDist = -1.0f, locDyaw = 0.0f;
    qboolean             haveObj, here = qfalse, locOk = qfalse;
    int                  i, len = 0;

    if (!cg.snap) {
        return;
    }
    // cg.time runs backwards across a map load: a deadline more than one period ahead is stale
    if (cg.time < nextPrint && cg.time >= nextPrint - 1000) {
        return;
    }
    nextPrint = cg.time + 500;

    ps      = &cg.snap->ps;
    camYaw  = cg.refdefViewAngles[YAW];
    north   = AngleNormalize360((float)ps->stats[STAT_COMPASSNORTH] * (360.0f / 65536.0f));
    haveObj = CG_CompassBarObjectiveYaw(&objYaw);
    decoded = CG_CompassBarDecodeDistance(&here);
    if (haveObj) {
        locOk = CG_CompassBarLocDistance(objYaw, &locDist, &locDyaw);
    }

    cgi.Printf(
        "^~^~^ CBPROBE t=%d live=%d vis=%d pref=%d sess=%d exe=%d gt=%d fade=%.2f vid=%dx%d\n",
        cg.time,
        s_cbLive->integer,
        (int)visible,
        s_cbOn->integer,
        s_cbSession->integer,
        s_cbExe->integer,
        (int)cgs.gametype,
        s_hudFadeAlpha,
        cgs.glconfig.vidWidth,
        cgs.glconfig.vidHeight
    );
    cgi.Printf(
        "^~^~^ CBPROBE yaw cam=%.1f ps=%.1f camang=%.1f north=%.1f heading=%.1f\n",
        camYaw,
        ps->viewangles[YAW],
        cg.camera_angles[YAW],
        north,
        AngleNormalize360(north - camYaw)
    );
    cgi.Printf(
        "^~^~^ CBPROBE obj idx=%d L=%d R=%d C=%d have=%d objyaw=%.1f bearing=%.1f decoded=%.0fu here=%d loc=%.0fu dyaw=%.1f exact=%d\n",
        cg.ObjectivesCurrentIndex,
        ps->stats[STAT_OBJECTIVELEFT],
        ps->stats[STAT_OBJECTIVERIGHT],
        ps->stats[STAT_OBJECTIVECENTER],
        (int)haveObj,
        objYaw,
        haveObj ? AngleNormalize360(north - objYaw) : -1.0f,
        decoded,
        (int)here,
        locDist,
        locDyaw,
        (int)locOk
    );
    cgi.Printf(
        "^~^~^ CBPROBE state inzoom=%d health=%d vhealth=%d pmf=0x%x turret=%d camview=%d spec=%d nohud=%d letterbox=%d team=%d\n",
        ps->stats[STAT_INZOOM],
        ps->stats[STAT_HEALTH],
        ps->stats[STAT_VEHICLE_HEALTH],
        ps->pm_flags,
        (ps->pm_flags & PMF_TURRET) ? 1 : 0,
        (ps->pm_flags & PMF_CAMERA_VIEW) ? 1 : 0,
        (ps->pm_flags & PMF_SPECTATING) ? 1 : 0,
        (ps->pm_flags & PMF_NO_HUD) ? 1 : 0,
        ps->stats[STAT_LETTERBOX],
        (ps->clientNum >= 0 && ps->clientNum < MAX_CLIENTS) ? cg.clientinfo[ps->clientNum].team : -1
    );

    // radar capture: client:ageMs, "c" = clamped to the rim, "s" = also in this snapshot
    ages[0] = 0;
    for (i = 0; i < MAX_CLIENTS && len < (int)sizeof(ages) - 24; i++) {
        const compassMate_t *cm = &cg.compassMates[i];
        if (!cm->time) {
            continue;
        }
        len += (int)Com_sprintf(
            ages + len,
            sizeof(ages) - (size_t)len,
            " %d:%d%s%s",
            i,
            cg.time - cm->time,
            cm->clamped ? "c" : "",
            cg_entities[i].currentValid ? "s" : ""
        );
    }
    cgi.Printf(
        "^~^~^ CBPROBE radar range=%s mates%s\n",
        cgi.Cvar_Get("com_radar_range", "1024", 0)->string,
        len ? ages : " none"
    );
}

// HZM coop [squad commands 2026-11-15] this player's commandable squadmates (cg_coopsquad.c, coop_mod/squadcmd.scr) as
// stars in the marker row: green, amber while down, grey once dead (the original's compass stars). Like teammates
// they are hidden outside the arc, never pinned; drawn over the teammate chevrons, under the objective.
static void CG_CompassBarSquad(const cbGeo_t *g, float camYaw, float markerA)
{
    static const vec3_t cLive = {0.45f, 0.90f, 0.40f};
    static const vec3_t cDown = {1.00f, 0.72f, 0.25f};
    static const vec3_t cDead = {0.55f, 0.55f, 0.55f};
    const float        *me;
    vec4_t              col;
    int                 i, n, st;
    float               wx, wy, yaw, deg, x, a, rad;

    n = CG_CoopSquadStarCount();
    if (!n || !cg.snap || g->matePx < 3 || markerA <= 0.02f) {
        return;
    }
    me  = cg.snap->ps.origin;
    rad = (float)g->matePx * 0.62f;
    for (i = 0; i < n; i++) {
        if (!CG_CoopSquadStar(i, &wx, &wy, &st) || (wx == me[0] && wy == me[1])) {
            continue;
        }
        yaw = (float)(atan2(wy - me[1], wx - me[0]) * (180.0 / M_PI));
        deg = AngleSubtract(yaw, camYaw);
        x   = g->cx - deg * g->ppd;
        if (CB_Abs(x - g->cx) > g->half) {
            continue;
        }
        a      = markerA * CG_CompassBarEdge(g, x) * (st == 0 ? 0.8f : 1.0f);
        col[0] = col[1] = col[2] = 0.0f;
        col[3]                   = a * 0.85f;
        cgi.R_SetColor(col);
        CG_CoopSquadStarShape(x, g->band - 1.0f - rad * 0.95f, rad, g->cx - g->half, g->cx + g->half, 1.0f);
        VectorCopy(st == 1 ? cLive : (st == 2 ? cDown : cDead), col);
        col[3] = a;
        cgi.R_SetColor(col);
        CG_CoopSquadStarShape(x, g->band - 1.0f - rad * 0.95f, rad, g->cx - g->half, g->cx + g->half, 0.0f);
    }
}

/*
HZM coop [bug-13541, user 2026-12-20] OBJECTIVE MARKS: "the anvil supply trucks are confusing, mark all of them on the
compass". The diamond shows ONE point, the engine's current objective. A mission with several live targets at once
publishes each one in coop_objMarks (coop_mod/objmarks.scr): "x:y:z,x:y:z" (ints, up to 8), "-" = none, the coop_sqStars
wire. Each is a smaller diamond in the objective's own family (orange, not the current gold; squad stars and teammate
chevrons are other shapes), edge-pinned as a caret like the diamond, metres on the nearest one only. Re-parsed only when
the cvar changes. Hidden with the objective (coop_compassBarObj 0). Reset to "-" with the session flag every map.
*/
#define CB_MARKS_MAX 8
static vec3_t s_cbMarkPos[CB_MARKS_MAX];
static int    s_cbMarkN   = 0;
static int    s_cbMarkMod = -1;

static int CG_CompassBarMarksParse(void)
{
    const char *s;
    int         n = 0;

    CG_CompassBarCvars();
    if (s_cbMarks->modificationCount == s_cbMarkMod) {
        return s_cbMarkN;
    }
    s_cbMarkMod = s_cbMarks->modificationCount;
    s           = s_cbMarks->string;
    while (*s && n < CB_MARKS_MAX) {
        float x, y, z;
        if (sscanf(s, "%f:%f:%f", &x, &y, &z) != 3) {
            break;
        }
        VectorSet(s_cbMarkPos[n], x, y, z);
        n++;
        s = strchr(s, ',');
        if (!s) {
            break;
        }
        s++;
    }
    s_cbMarkN = n;
    return n;
}

// [bug-13541] for the objectives panel: how many marks are live, and the nearest one's distance in map units
extern "C" int CG_CoopObjMarksNearest(float *outUnits)
{
    int   i, n;
    float best = -1.0f;

    if (!cg.snap) {
        return 0;
    }
    n = CG_CompassBarMarksParse();
    for (i = 0; i < n; i++) {
        vec3_t d;
        float  l;
        VectorSubtract(s_cbMarkPos[i], cg.snap->ps.origin, d);
        l = VectorLength(d);
        if (best < 0.0f || l < best) {
            best = l;
        }
    }
    *outUnits = best;
    return n;
}

static void CG_CompassBarMarks(
    const cbGeo_t *g, qhandle_t hWhite, float camYaw, float markerA, qboolean objOn, float objL, float objR, float gap
)
{
    static const vec3_t cMark = {1.00f, 0.58f, 0.20f};
    const float        *me;
    vec4_t              col;
    char                txt[32];
    int                 i, n, m = 0, size, nearest = -1, cnt, grew;
    float               mkX[CB_MARKS_MAX], mkD[CB_MARKS_MAX];
    float               nearD = 0.0f, lo, hi, half, reach;

    if (!s_cbObj->integer || markerA <= 0.02f || !cg.snap) {
        return;
    }
    n = CG_CompassBarMarksParse();
    if (!n) {
        return;
    }
    size = (int)CB_Round((float)g->objPx * 0.75f);
    if (size < 3) {
        return;
    }
    me = cg.snap->ps.origin;
    for (i = 0; i < n; i++) {
        vec3_t   d;
        float    yaw, dx, x, a, len;
        qboolean clamped = qfalse;
        int      shape;

        VectorSubtract(s_cbMarkPos[i], me, d);
        if (CB_Abs(d[0]) < 1.0f && CB_Abs(d[1]) < 1.0f) {
            continue; // standing on it: no bearing
        }
        yaw = (float)(atan2(d[1], d[0]) * (180.0 / M_PI));
        dx  = -AngleSubtract(yaw, camYaw) * g->ppd;
        if (CB_Abs(dx) > g->clampPx) {
            clamped = qtrue;
            dx      = (dx < 0.0f) ? -g->clampPx : g->clampPx;
        }
        x     = g->cx + dx;
        a     = markerA * (clamped ? 0.7f : 0.95f);
        shape = clamped ? ((x < g->cx) ? CB_CARET_LEFT : CB_CARET_RIGHT) : CB_DIAMOND;
        col[0] = col[1] = col[2] = 0.0f;
        col[3]                   = a * 0.85f;
        cgi.R_SetColor(col);
        CG_CompassBarShape(hWhite, g, shape, x, g->band - 1.0f, size, 1.0f);
        VectorCopy(cMark, col);
        col[3] = a;
        cgi.R_SetColor(col);
        CG_CompassBarShape(hWhite, g, shape, x, g->band - 1.0f, size, 0.0f);

        len    = VectorLength(d);
        mkX[m] = x;
        mkD[m] = len;
        if (nearest < 0 || len < nearD) {
            nearest = m;
            nearD   = len;
        }
        m++;
    }
    if (nearest < 0) {
        return;
    }
    // [objpanel QA 2026-12-20] marks at nearly one bearing (two trucks parked together, or several pinned to the same
    // edge) used to get the nearest one's metres printed across the others. The marks within a diamond + gap of each
    // other, chained outward from the nearest, are one group: every diamond still draws, but there is ONE label for the
    // group ("112 m x3" when it holds more than one), placed outside the whole group and never over any other mark
    half  = (float)size * 0.5f;
    reach = (float)size + gap;
    lo = hi = mkX[nearest];
    cnt     = 1;
    do {
        grew = 0;
        cnt  = 0;
        for (i = 0; i < m; i++) {
            if (mkX[i] >= lo - reach && mkX[i] <= hi + reach) {
                cnt++;
                if (mkX[i] < lo) {
                    lo   = mkX[i];
                    grew = 1;
                }
                if (mkX[i] > hi) {
                    hi   = mkX[i];
                    grew = 1;
                }
            }
        }
    } while (grew);
    // metres beside the group: right of it, else left, never over the current objective's marker or text, or a mark
    CG_CompassBarDistanceText(txt, sizeof(txt), nearD, qtrue);
    if (cnt > 1) {
        Q_strcat(txt, sizeof(txt), va(" x%d", cnt));
    }
    {
        float tw = CG_CompassBarTextWidth(cgs.media.hudDrawFont, txt, g->smallPx);
        int   side, align = -1;
        float x0 = 0.0f;

        for (side = 0; side < 2; side++) {
            qboolean ok = qtrue;
            x0          = side == 0 ? hi + half + gap : lo - half - gap - tw;
            if (x0 < g->cx - g->half || x0 + tw > g->cx + g->half) {
                ok = qfalse;
            }
            if (objOn && x0 < objR + 3.0f && x0 + tw > objL - 3.0f) {
                ok = qfalse;
            }
            for (i = 0; ok && i < m; i++) {
                if (x0 < mkX[i] + half + 1.0f && x0 + tw > mkX[i] - half - 1.0f) {
                    ok = qfalse;
                }
            }
            if (ok) {
                align = side == 0 ? -1 : 1;
                break;
            }
        }
        if (side == 2) {
            return; // no clean place for it: the diamonds alone, never a label over something
        }
        VectorCopy(cMark, col);
        col[3] = markerA * 0.95f;
        CG_CompassBarText(
            cgs.media.hudDrawFont, txt, (align < 0) ? x0 : x0 + tw, g->band - 1.0f - (float)size * 0.5f, g->smallPx,
            align, col
        );
    }
}

/*
HZM coop [bug-15099, owner 2026-12-28] OFFICER MARKS: "add the officers eagle on the compass if he is spotted by a player".
The server says which officers a player has seen (coop_mod/officermarks.scr, coop_offMarks "ent:state:x:y:z,...", "-" = none;
state 100 = seen now, 99 = last seen spot, 98..1 = that spot fading). Seen now and in this client's own snapshot = his real
place, so the mark is as smooth as the man; else the published spot, eased. Like squadmates he leaves the bar at its ends,
never pinned. The eagle is twice as wide as the other marks: it steps aside for the objective's diamond (5 degrees at the
most, eased) and for another eagle, and the diamond's metres change sides rather than run under it.
*/
#define CB_OFFICERS_MAX 8
typedef struct {
    int   ent, state;
    float pos[2];             // published
    float shown[2];           // drawn: eased towards pos
    float alpha, shift, x;    // eased opacity, eased step aside (px), bar x this frame
    int   live;               // on the bar this frame
    int   fresh;              // first frame of this mark: nothing to ease from
} cbOfficer_t;
static cbOfficer_t s_cbOff[CB_OFFICERS_MAX];
static int         s_cbOffN   = 0;
static int         s_cbOffMod = -1;

static void CG_CompassBarOfficersParse(void)
{
    cbOfficer_t old[CB_OFFICERS_MAX];
    const char *s;
    int         i, oldN = s_cbOffN;

    if (s_cbOfficers->modificationCount == s_cbOffMod) {
        return;
    }
    s_cbOffMod = s_cbOfficers->modificationCount;
    memcpy(old, s_cbOff, sizeof(old));
    s_cbOffN = 0;
    for (s = s_cbOfficers->string; *s && s_cbOffN < CB_OFFICERS_MAX; s++) {
        cbOfficer_t *o = &s_cbOff[s_cbOffN];
        int          ent, state;
        float        x, y, z;

        if (sscanf(s, "%d:%d:%f:%f:%f", &ent, &state, &x, &y, &z) != 5 || ent < 0 || ent >= MAX_GENTITIES) {
            break;
        }
        memset(o, 0, sizeof(*o));
        o->fresh = 1;
        for (i = 0; i < oldN; i++) {
            if (old[i].ent == ent) {
                *o = old[i];
            }
        }
        o->ent    = ent;
        o->state  = state;
        o->pos[0] = x;
        o->pos[1] = y;
        s_cbOffN++;
        s = strchr(s, ',');
        if (!s) {
            break;
        }
    }
}

// where each eagle goes this frame. Also moves the objective's metres to the diamond's other side when an eagle is in them
static void CG_CompassBarOfficersPlace(
    const cbGeo_t *g, float camYaw, float markerA, qboolean objOn, float objX, float gap, const char *distTxt, int *distAlign,
    float *distX, float *objL, float *objR
)
{
    const float *me;
    float        half, ease, objHalf = (float)g->objPx * 0.5f, tw;
    int          i, j, pass;

    CG_CompassBarOfficersParse();
    if (!s_cbOffN || !cg.snap) {
        return;
    }
    half = CB_Round(g->band - 2.0f - g->tickTop); // the whole marker row high, twice that wide
    me   = cg.snap->ps.origin;
    ease = 1.0f - (float)exp(-(float)cg.frametime / 150.0f);
    for (i = 0; i < s_cbOffN; i++) {
        cbOfficer_t *o = &s_cbOff[i];
        float        want[2], wantA, dx, dy, deg, x, push = 0.0f;

        o->live = 0;
        want[0] = o->pos[0];
        want[1] = o->pos[1];
        wantA   = (o->state >= 99) ? 1.0f : (float)o->state / 99.0f;
        if (cg_entities[o->ent].currentValid) {
            const entityState_t *es = &cg_entities[o->ent].currentState;
            if ((es->renderfx & RF_COOP_BOSS) && (es->renderfx & RF_ADDITIVE_DLIGHT)) {
                if (es->eFlags & EF_DEAD) {
                    continue; // he fell this moment: gone at once, the server's word is still on its way
                }
                if (o->state == 100) {
                    want[0] = o->shown[0] = cg_entities[o->ent].lerpOrigin[0];
                    want[1] = o->shown[1] = cg_entities[o->ent].lerpOrigin[1];
                }
            }
        }
        dx = want[0] - o->shown[0];
        dy = want[1] - o->shown[1];
        if (o->fresh || dx * dx + dy * dy > 512.0f * 512.0f) {
            o->shown[0] = want[0];
            o->shown[1] = want[1];
        } else {
            o->shown[0] += dx * ease * 0.5f;
            o->shown[1] += dy * ease * 0.5f;
        }
        if (o->fresh || o->state == 100) {
            o->alpha = wantA; // seen again = back at once
        } else {
            o->alpha += (wantA - o->alpha) * ease;
        }

        dx = o->shown[0] - me[0];
        dy = o->shown[1] - me[1];
        if (CB_Abs(dx) < 1.0f && CB_Abs(dy) < 1.0f) {
            continue; // standing on the spot: no bearing
        }
        deg = AngleSubtract((float)(atan2(dy, dx) * (180.0 / M_PI)), camYaw);
        x   = g->cx - deg * g->ppd;
        if (CB_Abs(x - g->cx) > g->half) {
            o->shift = 0.0f;
            continue;
        }
        // step aside: the diamond, then the eagles already placed; a second pass settles what the first one moved
        for (pass = 0; pass < 2; pass++) {
            float need, d;
            if (objOn) {
                need = half + objHalf + 2.0f;
                d    = x + push - objX;
                if (CB_Abs(d) < need) {
                    push = objX + ((d < 0.0f) ? -need : need) - x;
                }
            }
            for (j = 0; j < i; j++) {
                if (!s_cbOff[j].live) {
                    continue;
                }
                need = half * 2.0f + 2.0f;
                d    = x + push - s_cbOff[j].x;
                if (CB_Abs(d) < need) {
                    push = s_cbOff[j].x + ((d < 0.0f) ? -need : need) - x;
                }
            }
        }
        o->shift = o->fresh ? push : o->shift + (push - o->shift) * ease;
        o->fresh = 0;
        o->x     = x + o->shift;
        o->live  = 1;
    }

    if (objOn && distTxt[0]) {
        float l = (*distAlign < 0) ? *distX : *objL, r = (*distAlign < 0) ? *objR : *distX;

        tw = r - l;
        for (i = 0; i < s_cbOffN; i++) {
            const cbOfficer_t *o = &s_cbOff[i];
            float              nl, nr;

            if (!o->live || o->x + half < l || o->x - half > r) {
                continue;
            }
            nl = (*distAlign < 0) ? objX - objHalf - gap - tw : objX + objHalf + gap;
            nr = nl + tw;
            for (j = 0; j < s_cbOffN; j++) {
                if (s_cbOff[j].live && s_cbOff[j].x + half >= nl && s_cbOff[j].x - half <= nr) {
                    break;
                }
            }
            if (j == s_cbOffN && nl >= g->cx - g->half && nr <= g->cx + g->half) {
                *distAlign = -*distAlign;
                *distX     = (*distAlign < 0) ? nl : nr;
                *objL      = (*distAlign < 0) ? objX - objHalf : nl;
                *objR      = (*distAlign < 0) ? nr : objX + objHalf;
            }
            break;
        }
    }

    if (s_cbProbe->integer) {
        static int nextT = 0;
        if (cg.time >= nextT || nextT - cg.time > 1000) {
            nextT = cg.time + 250;
            for (i = 0; i < s_cbOffN; i++) {
                const cbOfficer_t *o = &s_cbOff[i];
                cgi.Printf(
                    "^~^~^ CBOFFICER ent %d state %d on %d x %.0f of %.0f..%.0f shift %.0f alpha %.2f at %.0f %.0f own %d camyaw %.1f\n",
                    o->ent, o->state, o->live, o->x, g->cx - g->half, g->cx + g->half, o->shift, o->alpha * markerA,
                    o->shown[0], o->shown[1], cg_entities[o->ent].currentValid ? 1 : 0, camYaw
                );
            }
        }
    }
}

static void CG_CompassBarOfficersDraw(const cbGeo_t *g, float markerA)
{
    static qhandle_t hEagle = 0;
    float            h      = CB_Round(g->band - 2.0f - g->tickTop);
    vec4_t           col;
    int              i;

    if (!s_cbOffN || h < 6.0f || markerA <= 0.02f) {
        return;
    }
    if (!hEagle) {
        hEagle = cgi.R_RegisterShaderNoMip("textures/hud/coop_officer_bar");
        if (!hEagle) {
            return;
        }
    }
    for (i = 0; i < s_cbOffN; i++) {
        const cbOfficer_t *o = &s_cbOff[i];

        if (!o->live) {
            continue;
        }
        col[0] = col[1] = col[2] = 1.0f;
        col[3]                   = markerA * o->alpha * CG_CompassBarEdge(g, o->x);
        if (col[3] <= 0.01f) {
            continue;
        }
        cgi.R_SetColor(col);
        cgi.R_DrawStretchPic(CB_Round(o->x - h), g->band - 1.0f - h, h * 2.0f, h, 0.0f, 0.0f, 1.0f, 1.0f, hEagle);
    }
}

// HZM coop [objpanel v1.10.110] the current objective for the objectives panel (cg_coopobjpanel.c): the same inputs as
// the bar's diamond. 0 = no location, 1 = located (*outUnits, *outExact, *outOctant = 0 N, 1 NE ... 7 NW, compass
// bearing: STAT_COMPASSNORTH - world yaw, as the bar's heading), 2 = "here" (inside the stat's near clamp).
extern "C" int CG_CoopObjBearing(float *outUnits, int *outExact, int *outOctant)
{
    float    objYaw, north, bearing, dist, locDist = 0.0f, locDyaw = 0.0f;
    qboolean here, exact;

    if (!cg.snap || !CG_CompassBarObjectiveYaw(&objYaw)) {
        return 0;
    }
    north      = AngleNormalize360((float)cg.snap->ps.stats[STAT_COMPASSNORTH] * (360.0f / 65536.0f));
    bearing    = AngleNormalize360(north - objYaw);
    *outOctant = ((int)((bearing + 22.5f) / 45.0f)) & 7;
    dist       = CG_CompassBarDecodeDistance(&here);
    exact      = CG_CompassBarLocDistance(objYaw, &locDist, &locDyaw);
    if (exact) {
        dist = locDist;
    } else if (here) {
        return 2;
    }
    *outUnits = dist;
    *outExact = exact ? 1 : 0;
    return 1;
}

// the bar's own metres text ("142 m" exact, "~140 m" from the stat)
extern "C" void CG_CoopObjDistText(char *buf, int size, float units, int exact)
{
    CG_CompassBarDistanceText(buf, size, units, exact ? qtrue : qfalse);
}

extern "C" int CG_CoopDebriefActive(void); // cg_coopdebrief.c

// HZM coop [objpanel v1.10.110] may the objectives panel draw this frame? The bar's per-frame gates (cinematic hold,
// lobby / intermission / spectating, letterbox, dead, scoped) plus the full-screen coop layers it must never sit on:
// the scoreboard, the join card and the debrief. The coop-session and open tests are the panel's own.
extern "C" int CG_CoopObjPanelGate(void)
{
    const playerState_t *ps;
    int                  pmf;

    if (CG_CoopCineHudActive() || CG_DemoCamActive()) {
        return 0;
    }
    if (!cg.snap || !cg_hud->integer || cg.showScores) {
        return 0;
    }
    ps  = &cg.snap->ps;
    pmf = ps->pm_flags;
    if (pmf & (PMF_NO_HUD | PMF_INTERMISSION | PMF_SPECTATING)) {
        return 0;
    }
    if (ps->stats[STAT_LETTERBOX] > 0) {
        return 0;
    }
    if (!(ps->stats[STAT_HEALTH] > 0 || (pmf & PMF_TURRET))) {
        return 0;
    }
    if (ps->stats[STAT_INZOOM] > 0 && ps->stats[STAT_INZOOM] <= 30 && !(pmf & PMF_TURRET)) {
        return 0;
    }
    if (CG_CoopJoinCardCover() > 0.001f || CG_CoopDebriefActive()) {
        return 0;
    }
    return 1;
}

static void CG_DrawCompassBar(void)
{
    static qhandle_t         hWhite     = 0;
    static const char *const cardinal[] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
    static const vec3_t      cKhaki     = {0.93f, 0.90f, 0.80f};
    static const vec3_t      cRed       = {0.90f, 0.30f, 0.18f};
    static const vec3_t      cGold      = {1.00f, 0.82f, 0.25f};
    static const vec3_t      cMate      = {0.50f, 0.85f, 0.50f};
    cbGeo_t                  g;
    cbLabel_t                labels[16];
    cbMate_t                 mates[MAX_CLIENTS];
    qboolean                 inSnap[MAX_CLIENTS];
    vec4_t                   col;
    char                     buf[32], distTxt[32], nameTxt[32];
    int                      numLabels = 0, numMates = 0, labelStep, first, b, i, j, bestMate = -1, distAlign = -1;
    float                    H, s, camYaw, north, heading, opacity, fA2, tickA, markerA, plateHalf, gap;
    float                    objYaw = 0.0f, objX = 0.0f, objL = 0.0f, objR = 0.0f, distX = 0.0f;
    qboolean                 visible, objOn = qfalse, objClamped = qfalse;

    CG_CompassBarCvars();
    CG_CompassBarPublishLive();
    visible = CG_CompassBarVisible();
    if (s_cbProbe->integer) {
        CG_CompassBarProbe(visible);
    }
    if (!visible) {
        return;
    }

    // same clock as every other faded element, squared (bug-2555), hard early-out: nothing lingers
    opacity = CG_CompassBarClamp(s_cbOpacity->value, 0.3f, 1.0f);
    fA2     = s_hudFadeShown; // [bug-3950] the shared curve (already squared)
    tickA   = opacity * fA2;
    markerA = opacity * ((fA2 > CB_MARKER_FLOOR) ? fA2 : CB_MARKER_FLOOR);
    if (tickA <= 0.02f && markerA <= 0.02f) {
        return;
    }

    if (!hWhite) {
        hWhite = cgi.R_RegisterShaderNoMip("*white");
    }
    CG_CompassBarGeometry(&g);
    if (g.half < 8.0f) {
        return;
    }
    H   = (float)cgs.glconfig.vidHeight;
    s   = CG_CompassBarClamp(s_cbScale->value, 0.75f, 1.0f);
    gap = CB_Round(0.003f * H * s) + 1.0f;

    // refdefViewAngles is the final rendered camera (third person, free-cam, every seat). No smoothing:
    // the stock ring's spring would make a numeric readout lag and overshoot.
    camYaw  = cg.refdefViewAngles[YAW];
    north   = AngleNormalize360((float)cg.snap->ps.stats[STAT_COMPASSNORTH] * (360.0f / 65536.0f)); // a short on the wire
    heading = AngleNormalize360(north - camYaw); // compass bearing, clockwise

    //
    // band: black, with a stepped alpha ramp over the edge fade at both ends
    //
    col[0] = col[1] = col[2] = 0.0f;
    col[3]                   = 0.35f * opacity * fA2;
    if (col[3] > 0.004f) {
        float x0    = g.cx - g.half;
        float x1    = g.cx + g.half;
        float stepW = g.edgeW / 8.0f;

        cgi.R_SetColor(col);
        CG_CompassBarQuad(hWhite, x0 + stepW * 8.0f, g.top, x1 - stepW * 8.0f, g.band);
        for (i = 0; i < 8; i++) {
            float t = ((float)i + 0.5f) / 8.0f;
            col[3]  = 0.35f * opacity * fA2 * t * t * (3.0f - 2.0f * t);
            cgi.R_SetColor(col);
            CG_CompassBarQuad(hWhite, x0 + stepW * (float)i, g.top, x0 + stepW * (float)(i + 1), g.band);
            CG_CompassBarQuad(hWhite, x1 - stepW * (float)(i + 1), g.top, x1 - stepW * (float)i, g.band);
        }
    }

    //
    // ticks (hanging from the label row) and the labels to draw later
    //
    labelStep = (15.0f * g.ppd >= 3.2f * g.numPx) ? 15 : 30; // 30 only where 15 would crowd (small 4:3 modes)
    plateHalf = 1.6f * g.numPx;
    first     = (int)floor((heading - CB_ARC * 0.5f) / 5.0f) * 5;
    for (b = first; (float)b <= heading + CB_ARC * 0.5f; b += 5) {
        int        bb = ((b % 360) + 360) % 360;
        float      dx = AngleSubtract((float)bb, heading) * g.ppd;
        float      x, ea, w;
        int        h;
        cbLabel_t *lab;

        if (CB_Abs(dx) > g.half) {
            continue;
        }
        x  = g.cx + dx;
        ea = CG_CompassBarEdge(&g, x);
        if (tickA * ea <= 0.004f) {
            continue;
        }

        VectorCopy((bb == 0) ? cRed : cKhaki, col);
        col[3] = tickA * ea;
        cgi.R_SetColor(col);
        h = (bb % 45 == 0) ? g.cardH : ((bb % 15 == 0) ? g.majorH : g.minorH);
        CG_CompassBarQuad(hWhite, x - (float)g.tickW * 0.5f, g.tickTop, x + (float)g.tickW * 0.5f, g.tickTop + (float)h);

        if (numLabels >= (int)(sizeof(labels) / sizeof(labels[0]))) {
            continue;
        }
        lab = &labels[numLabels];
        if (bb % 45 == 0) {
            Q_strncpyz(lab->txt, cardinal[bb / 45], sizeof(lab->txt));
            lab->font = (bb % 90 == 0) ? cgs.media.attackerFont : cgs.media.hudDrawFont;
            lab->px   = (bb % 90 == 0) ? g.cardPx : g.numPx;
        } else if (bb % labelStep == 0) {
            Com_sprintf(lab->txt, sizeof(lab->txt), "%i", bb);
            lab->font = cgs.media.hudDrawFont;
            lab->px   = g.numPx;
        } else {
            continue;
        }
        w = CG_CompassBarTextWidth(lab->font, lab->txt, lab->px);
        if (x + w * 0.5f > g.cx - plateHalf - 3.0f && x - w * 0.5f < g.cx + plateHalf + 3.0f) {
            continue; // under the heading plate
        }
        lab->x     = x;
        lab->alpha = col[3];
        lab->north = (bb == 0) ? qtrue : qfalse;
        numLabels++;
    }

    // exact-centre accent, in the tick row
    VectorCopy(cRed, col);
    col[3] = tickA;
    cgi.R_SetColor(col);
    CG_CompassBarQuad(hWhite, g.cx - 1.0f, g.tickTop, g.cx + 1.0f, g.tickTop + CB_Round(0.012f * H * s));

    // heading plate, in the label row
    col[0] = col[1] = col[2] = 0.0f;
    col[3]                   = 0.55f * opacity * fA2;
    cgi.R_SetColor(col);
    CG_CompassBarQuad(hWhite, g.cx - plateHalf, g.top, g.cx + plateHalf, g.top + g.labelH);
    VectorCopy(cKhaki, col);
    col[3] = 0.45f * tickA;
    cgi.R_SetColor(col);
    CG_CompassBarQuad(hWhite, g.cx - plateHalf, g.top, g.cx + plateHalf, g.top + 1.0f);
    CG_CompassBarQuad(hWhite, g.cx - plateHalf, g.top + g.labelH - 1.0f, g.cx + plateHalf, g.top + g.labelH);
    CG_CompassBarQuad(hWhite, g.cx - plateHalf, g.top, g.cx - plateHalf + 1.0f, g.top + g.labelH);
    CG_CompassBarQuad(hWhite, g.cx + plateHalf - 1.0f, g.top, g.cx + plateHalf, g.top + g.labelH);

    //
    // current objective: pinned to the nearer end (as a caret) when it is outside the arc
    //
    distTxt[0] = 0;
    if (s_cbObj->integer && g.objPx >= 3 && markerA > 0.02f && CG_CompassBarObjectiveYaw(&objYaw)) {
        float    half = (float)g.objPx * 0.5f;
        float    dx   = -AngleSubtract(objYaw, camYaw) * g.ppd;
        float    dist, locDist = 0.0f, locDyaw = 0.0f;
        qboolean exact, here;

        objOn = qtrue;
        if (CB_Abs(dx) > g.clampPx) {
            objClamped = qtrue;
            dx         = (dx < 0.0f) ? -g.clampPx : g.clampPx;
        }
        objX = g.cx + dx;
        objL = objX - half;
        objR = objX + half;

        dist  = CG_CompassBarDecodeDistance(&here);
        exact = CG_CompassBarLocDistance(objYaw, &locDist, &locDyaw);
        if (exact) {
            dist = locDist;
        }
        if (exact || !here) {
            CG_CompassBarDistanceText(distTxt, sizeof(distTxt), dist, exact);
        }
        if (distTxt[0]) {
            float tw = CG_CompassBarTextWidth(cgs.media.hudDrawFont, distTxt, g.smallPx);
            // beside the marker in the marker row; on the inner side when pinned right or out of room
            if ((objClamped && dx > 0.0f) || (!objClamped && objR + gap + tw > g.cx + g.half)) {
                distAlign = 1;
                distX     = objL - gap;
                objL      = distX - tw;
            } else {
                distAlign = -1;
                distX     = objR + gap;
                objR      = distX + tw;
            }
        }
    }

    // HZM coop [bug-15099] before anything that reads objL / objR / distX
    CG_CompassBarOfficersPlace(&g, camYaw, markerA, objOn, objX, gap, distTxt, &distAlign, &distX, &objL, &objR);

    //
    // teammates, same team only: exact from the snapshot, else from the raw radar capture (cg_radar.cpp)
    //
    if (s_cbMates->integer && g.matePx >= 3 && markerA > 0.02f && cgs.gametype >= GT_TEAM
        && cg.snap->ps.clientNum >= 0 && cg.snap->ps.clientNum < MAX_CLIENTS) {
        int          local  = cg.snap->ps.clientNum;
        int          myTeam = cg.clientinfo[local].team;
        const float *me     = cg.snap->ps.origin;

        if (myTeam >= TEAM_ALLIES) {
            memset(inSnap, 0, sizeof(inSnap));
            for (i = 0; i < cg.snap->numEntities; i++) {
                const entityState_t *es = &cg.snap->entities[i];
                int                  n  = es->number;

                if (n < 0 || n >= MAX_CLIENTS || n == local || es->eType != ET_PLAYER) {
                    continue;
                }
                inSnap[n] = qtrue;
                if ((es->eFlags & EF_DEAD) || cg.clientinfo[n].team != myTeam) {
                    continue;
                }
                CG_CompassBarAddMate(
                    mates, &numMates, &g, camYaw, n, me, cg_entities[n].lerpOrigin[0], cg_entities[n].lerpOrigin[1],
                    1.0f, qfalse
                );
            }
            for (i = 0; i < MAX_CLIENTS; i++) {
                const compassMate_t *cm  = &cg.compassMates[i];
                int                  age = cg.time - cm->time;
                float                ageA;

                if (i == local || inSnap[i] || !cm->time || age < 0 || age >= CB_MATE_MAX_AGE) {
                    continue;
                }
                if (cg.clientinfo[i].team != myTeam || !cg.clientinfo[i].name[0]) {
                    continue;
                }
                ageA = (age <= CB_MATE_FADE_AGE)
                         ? 1.0f
                         : 1.0f - (float)(age - CB_MATE_FADE_AGE) / (float)(CB_MATE_MAX_AGE - CB_MATE_FADE_AGE);
                CG_CompassBarAddMate(mates, &numMates, &g, camYaw, i, me, cm->origin[0], cm->origin[1], 0.6f * ageA, cm->clamped);
            }
        }
    }

    // farthest from centre first, so the one nearest the centre is drawn on top
    for (i = 1; i < numMates; i++) {
        cbMate_t m = mates[i];
        for (j = i - 1; j >= 0 && mates[j].absDeg < m.absDeg; j--) {
            mates[j + 1] = mates[j];
        }
        mates[j + 1] = m;
    }
    for (i = 0; i < numMates; i++) {
        int shape = mates[i].hollow ? CB_CHEVRON_HOLLOW : CB_CHEVRON;
        col[0] = col[1] = col[2] = 0.0f;
        col[3]                   = markerA * mates[i].alpha * 0.85f;
        cgi.R_SetColor(col);
        CG_CompassBarShape(hWhite, &g, shape, mates[i].x, g.band - 1.0f, g.matePx, 1.0f);
        VectorCopy(cMate, col);
        col[3] = markerA * mates[i].alpha;
        cgi.R_SetColor(col);
        CG_CompassBarShape(hWhite, &g, shape, mates[i].x, g.band - 1.0f, g.matePx, 0.0f);
        if (mates[i].absDeg <= CB_NAME_DEG && (bestMate < 0 || mates[i].absDeg < mates[bestMate].absDeg)) {
            bestMate = i;
        }
    }

    CG_CompassBarSquad(&g, camYaw, markerA); // HZM coop [squad commands 2026-11-15]
    CG_CompassBarMarks(&g, hWhite, camYaw, markerA, objOn, objL, objR, gap); // HZM coop [bug-13541] every live target
    CG_CompassBarOfficersDraw(&g, markerA); // HZM coop [bug-15099] the eagle of every officer a player has seen

    // the current objective is drawn over every teammate
    if (objOn) {
        float a     = markerA * (objClamped ? 0.8f : 1.0f);
        int   shape = objClamped ? ((objX < g.cx) ? CB_CARET_LEFT : CB_CARET_RIGHT) : CB_DIAMOND;

        col[0] = col[1] = col[2] = 0.0f;
        col[3]                   = a * 0.85f;
        cgi.R_SetColor(col);
        CG_CompassBarShape(hWhite, &g, shape, objX, g.band - 1.0f, g.objPx, 1.0f);
        VectorCopy(cGold, col);
        col[3] = a;
        cgi.R_SetColor(col);
        CG_CompassBarShape(hWhite, &g, shape, objX, g.band - 1.0f, g.objPx, 0.0f);
    }

    //
    // text last (every R_DrawString flushes; at most ~28 calls a frame)
    //
    for (i = 0; i < numLabels; i++) {
        VectorCopy(labels[i].north ? cRed : cKhaki, col);
        col[3] = labels[i].alpha;
        CG_CompassBarText(labels[i].font, labels[i].txt, labels[i].x, g.labelCy, labels[i].px, 0, col);
    }

    Com_sprintf(buf, sizeof(buf), "%03i", ((int)(heading + 0.5f)) % 360);
    col[0] = col[1] = col[2] = 1.0f;
    col[3]                   = tickA;
    CG_CompassBarText(cgs.media.hudDrawFont, buf, g.cx, g.labelCy, g.numPx, 0, col);

    if (objOn && distTxt[0]) {
        VectorCopy(cGold, col);
        col[3] = markerA * (objClamped ? 0.8f : 1.0f);
        CG_CompassBarText(
            cgs.media.hudDrawFont, distTxt, distX, g.band - 1.0f - (float)g.objPx * 0.5f, g.smallPx, distAlign, col
        );
    }

    // one name, for the teammate nearest the centre, and only where it does not run into the objective
    if (bestMate >= 0) {
        const cbMate_t *m  = &mates[bestMate];
        float           tw, x0, x1, nx;
        int             align = -1;

        Q_strncpyz(nameTxt, cg.clientinfo[m->clientNum].name, sizeof(nameTxt));
        tw = CG_CompassBarTextWidth(cgs.media.hudDrawFont, nameTxt, g.smallPx);
        nx = m->x + (float)g.matePx * 0.5f + gap;
        if (nx + tw > g.cx + g.half) {
            align = 1;
            nx    = m->x - (float)g.matePx * 0.5f - gap;
        }
        x0 = (align < 0) ? nx : nx - tw;
        x1 = x0 + tw;
        if (!objOn || x1 < objL - 3.0f || x0 > objR + 3.0f) {
            VectorCopy(cMate, col);
            col[3] = markerA * m->alpha;
            CG_CompassBarText(
                cgs.media.hudDrawFont, nameTxt, nx, g.band - 1.0f - (float)g.matePx * 0.5f, g.smallPx, align, col
            );
        }
    }

    cgi.R_SetColor(NULL);
}

// HZM gl2 re-port (bug-gl2-dbnofx / bug-gl2-suppressfx): renderergl2 has no HZM post-FX
// module, so the low-health desaturate/red-vignette and the suppression tunnel-vignette
// (gl1 post passes, renderergl1/tr_postprocess_gl1.c) never appear under gl2. Approximate
// both as plain 2D overlays drawn through the material pipeline: a "*white" colour wash +
// the existing radial-alpha vignette texture (textures/hud/coop_ads_vignette - black with
// a clear centre). Gated HARD to cl_renderer == opengl2 so it can never double with gl1's
// shader implementation. Consumes the exact same cvars gl1 consumes (r_ppLowHealth*,
// r_ppSuppression / r_ppSuppress*, r_ppHealthFrac) - cg_view.c publishes the dynamic ones
// every frame, so the on/off switches and tuning dials behave identically on both renderers.
static void CG_DrawGl2PostFxFallback(void)
{
    static cvar_t   *pRenderer = NULL;
    static qhandle_t hWhite    = 0;
    static qhandle_t hVig      = 0;
    float            vidW, vidH;
    vec4_t           col;

    if (!pRenderer) {
        pRenderer = cgi.Cvar_Get("cl_renderer", "opengl1", 0);
    }
    if (!pRenderer || Q_stricmp(pRenderer->string, "opengl2")) {
        return; // gl1 (or anything else): the renderer's own post-FX pass owns these effects
    }

    if (!hWhite) {
        hWhite = cgi.R_RegisterShaderNoMip("*white");
    }
    if (!hVig) {
        hVig = cgi.R_RegisterShaderNoMip("textures/hud/coop_ads_vignette");
    }

    vidW = (float)cgs.glconfig.vidWidth;
    vidH = (float)cgs.glconfig.vidHeight;

    // ---- low-health / DBNO: red wash + darkened edges (plan Fix 5) ----
    {
        static cvar_t *pOn = NULL, *pFrac = NULL, *pStart = NULL, *pAmt = NULL, *pBeat = NULL;
        if (!pOn) {
            pOn = cgi.Cvar_Get("r_ppLowHealth", "1", CVAR_ARCHIVE);
        }
        if (!pFrac) {
            pFrac = cgi.Cvar_Get("r_ppHealthFrac", "1", 0);
        }
        if (!pStart) {
            pStart = cgi.Cvar_Get("r_ppLowHealthStart", "0.5", CVAR_ARCHIVE);
        }
        if (!pAmt) {
            pAmt = cgi.Cvar_Get("r_ppLowHealthAmount", "1.0", CVAR_ARCHIVE);
        }
        if (!pBeat) {
            pBeat = cgi.Cvar_Get("r_ppLowHealthBeat", "0.25", CVAR_ARCHIVE);
        }

        if (pOn->integer) {
            // identical ramp to gl1 (tr_postprocess_gl1.c:755-785): clear onset at the
            // threshold, ramping to full as you bleed out, with the heartbeat throb.
            // cg_view.c forces r_ppHealthFrac to 0.02 while DBNO -> near-max here.
            float frac  = pFrac->value;
            float start = pStart->value;
            float hurt  = 0.0f;
            if (start < 0.05f) {
                start = 0.05f;
            }
            if (frac < start) {
                float ramp = (start - frac) / start;
                float depth, beatRate;
                if (ramp < 0.0f) {
                    ramp = 0.0f;
                } else if (ramp > 1.0f) {
                    ramp = 1.0f;
                }
                hurt = (0.35f + 0.65f * ramp) * pAmt->value;
                if (hurt > 1.0f) {
                    hurt = 1.0f;
                }
                depth = pBeat->value;
                if (depth < 0.0f) {
                    depth = 0.0f;
                } else if (depth > 1.0f) {
                    depth = 1.0f;
                }
                beatRate = 1.8f + hurt * 1.6f;
                hurt *= (1.0f - depth) + depth * (float)sin(cg.time * 0.001f * beatRate);
                if (hurt < 0.0f) {
                    hurt = 0.0f;
                }
                if (hurt > 1.0f) {
                    hurt = 1.0f;
                }
            }
            if (hurt > 0.001f) {
                // whole-frame red wash (alpha blending can't desaturate, so the wash
                // carries the "wounded" read the gl1 shader gets from its red mix)
                if (hWhite) {
                    col[0] = 0.45f;
                    col[1] = 0.02f;
                    col[2] = 0.02f;
                    col[3] = hurt * 0.30f;
                    cgi.R_SetColor(col);
                    cgi.R_DrawStretchPic(0, 0, vidW, vidH, 0, 0, 1, 1, hWhite);
                }
                // darkened edges: radial-alpha vignette (clear centre -> dark edges)
                // approximates the shader's edge-heavy red + edge-darken terms
                if (hVig) {
                    col[0] = 1.0f;
                    col[1] = 1.0f;
                    col[2] = 1.0f;
                    col[3] = hurt * 0.60f;
                    cgi.R_SetColor(col);
                    cgi.R_DrawStretchPic(0, 0, vidW, vidH, 0, 0, 1, 1, hVig);
                }
                cgi.R_SetColor(NULL);
            }
        }
    }

    // ---- suppression: tunnel-vignette (plan Fix 6) ----
    {
        static cvar_t *pOn = NULL, *pVal = NULL, *pAmt = NULL;
        if (!pOn) {
            pOn = cgi.Cvar_Get("r_ppSuppression", "1", CVAR_ARCHIVE);
        }
        if (!pVal) {
            pVal = cgi.Cvar_Get("r_ppSuppress", "0", 0);
        }
        if (!pAmt) {
            pAmt = cgi.Cvar_Get("r_ppSuppressAmount", "1.0", CVAR_ARCHIVE);
        }

        if (pOn->integer) {
            float s = pVal->value * pAmt->value;
            if (s < 0.0f) {
                s = 0.0f;
            } else if (s > 1.0f) {
                s = 1.0f;
            }
            if (s > 0.001f) {
                // tunnel closes in: matches gl1's edge term c *= (1 - vig * s * 0.72)
                if (hVig) {
                    col[0] = 1.0f;
                    col[1] = 1.0f;
                    col[2] = 1.0f;
                    col[3] = s * 0.72f;
                    cgi.R_SetColor(col);
                    cgi.R_DrawStretchPic(0, 0, vidW, vidH, 0, 0, 1, 1, hVig);
                }
                // faint neutral-grey wash stands in for the shader's desaturation term
                if (hWhite) {
                    col[0] = 0.5f;
                    col[1] = 0.5f;
                    col[2] = 0.5f;
                    col[3] = s * 0.18f;
                    cgi.R_SetColor(col);
                    cgi.R_DrawStretchPic(0, 0, vidW, vidH, 0, 0, 1, 1, hWhite);
                }
                cgi.R_SetColor(NULL);
            }
        }
    }
}

/*
=================================================================================================
HZM coop [user 2026-08-21] DIRECTIONAL DAMAGE INDICATOR.

The data was already on the wire and unused. STAT_DAMAGEDIR is written by Player::Pain
(player.cpp:3704) as Vector::toYaw() * 10 - a WORLD yaw in tenths of a degree - and published every
frame by Player::UpdateStats. Nothing client-side has ever read it. There is even a deliberate +-1
nudge in Player::Pain so that a repeat hit from an identical bearing still registers as a CHANGE,
which is direct evidence the field was designed for a consumer that was never written.

That nudge is exact, not approximate: toYaw() truncates to whole degrees before the x10, so the stat
is always a multiple of 10 and the equality test at player.cpp:3706 cannot be defeated by float
error. Repeat hits alternate B <-> B+1. So triggering on CHANGE is sound; triggering on "non-zero"
would not be, because damage_yaw is latched and never decayed.

FOUR THINGS THAT WOULD OTHERWISE MAKE THIS LIE, all found in review before shipping:

 1. VEHICLES PUBLISH A DIFFERENT UNIT. Vehicle::EventDamage (vehicle.cpp:6023) writes
    AngleSubtract(camera_yaw, dir_yaw) + 180.5 - whole DEGREES, already VIEW-RELATIVE, and skipping
    the nudge. Reading that as tenths collapses every bearing into a 36 degree smear and then
    subtracts the view yaw a second time. A passenger still goes through Player::Pain, so the two
    encodings can interleave on the same stat frame to frame. Suppressed entirely while the player
    is glued to a vehicle or a turret.

 2. FALL / DROWN / SCRIPTED DAMAGE HAS NO BEARING. player.cpp:7111 passes vec_zero as the direction,
    and Vector::toYaw() returns 0.0 for a zero vector, so every fall would draw a confident arrow at
    world yaw 180. A stat of exactly 0 is therefore treated as "no bearing" and draws nothing.

 3. THE SCREEN SENSE IS MIRRORED. MOHAA yaw is counter-clockwise-positive; screen angles are
    clockwise-positive. Worked example: player at yaw 0, attacker at +Y (yaw 90) -> damage travels
    -Y -> dirYaw 270 -> AngleSubtract(270+180, 0) = +90, which Player::Pain itself classifies as
    PAIN_LEFT. Feeding +90 straight to a screen angle puts the wedge on the RIGHT. Negated below.

 4. IT MUST NOT FIRE WHILE SPECTATING. CG_Draw2D has no gate of its own, and while following another
    player cg.snap->ps is THEIR playerstate - so their hits would drive an indicator measured against
    OUR view angles. The predicate is copied from cg_view.c, which carries the warning that
    'health <= 0' alone is not enough because Player::Spectator() leaves health at max.

Drawn from small quads on the "*white" handle rather than an art asset: there is no rotated-2D
primitive in the cgame import table (R_DrawStretchPic and R_DrawBox are all there is), so a rotating
wedge would otherwise need a pre-rotated sprite sheet.
=================================================================================================
*/
#define COOP_DMGIND_SLOTS 4

static void CG_DrawDamageIndicator(void)
{
    static cvar_t *pOn = NULL, *pTime = NULL, *pRadius = NULL;
    static int     s_lastDir  = -1;
    static int     s_slotDir[COOP_DMGIND_SLOTS];
    static int     s_slotTime[COOP_DMGIND_SLOTS];
    static int     s_slotNext = 0;
    static qboolean s_init = qfalse;
    static qhandle_t hWhite = 0;
    playerState_t *ps;
    int            i, dir, life;
    float          cx, cy, rad;

    if (!pOn)     { pOn     = cgi.Cvar_Get("coop_dmgIndicator", "1", CVAR_ARCHIVE); }
    if (!pTime)   { pTime   = cgi.Cvar_Get("coop_dmgIndicatorTime", "1200", CVAR_ARCHIVE); }
    if (!pRadius) { pRadius = cgi.Cvar_Get("coop_dmgIndicatorRadius", "0.17", CVAR_ARCHIVE); }

    if (!s_init) {
        for (i = 0; i < COOP_DMGIND_SLOTS; i++) { s_slotDir[i] = -1; s_slotTime[i] = 0; }
        s_init = qtrue;
    }
    if (!hWhite) { hWhite = cgi.R_RegisterShaderNoMip("*white"); }
    if (pOn->integer <= 0 || !cg.snap) {
        return;
    }
    ps = &cg.snap->ps;

    // ---- gate (fix 4, plus fix 1) ----------------------------------------------------------
    // Re-seed the change detector whenever the gate is shut, so re-entering does not fire on the
    // delta that accumulated while we were not looking.
    if (ps->stats[STAT_HEALTH] <= 0
        || (ps->pm_flags & (PMF_SPECTATING | PMF_INTERMISSION | PMF_CAMERA_VIEW | PMF_TURRET
                            | PMF_NO_MOVE | PMF_FROZEN))) {
        s_lastDir = ps->stats[STAT_DAMAGEDIR];
        for (i = 0; i < COOP_DMGIND_SLOTS; i++) { s_slotDir[i] = -1; }
        return;
    }

    // ---- edge detect ------------------------------------------------------------------------
    dir = ps->stats[STAT_DAMAGEDIR];
    if (dir != s_lastDir) {
        s_lastDir = dir;
        if (dir != 0) {                      // fix 2: 0 means "no bearing", not "due south"
            s_slotDir[s_slotNext]  = dir;
            s_slotTime[s_slotNext] = cg.time;
            s_slotNext = (s_slotNext + 1) % COOP_DMGIND_SLOTS;
        }
    }

    life = pTime->integer;
    if (life < 100) { life = 100; }

    cx  = cgs.glconfig.vidWidth * 0.5f;
    cy  = cgs.glconfig.vidHeight * 0.5f;
    rad = cgs.glconfig.vidHeight * pRadius->value;

    for (i = 0; i < COOP_DMGIND_SLOTS; i++) {
        float  age, a, rel, mid, step;
        vec4_t col;
        int    seg;

        if (s_slotDir[i] < 0) {
            continue;
        }
        age = (float)(cg.time - s_slotTime[i]) / (float)life;
        if (age >= 1.0f || age < 0.0f) {
            s_slotDir[i] = -1;
            continue;
        }
        a = 1.0f - age;
        a *= a;                              // ease out: hold, then fade

        // world bearing of the ATTACKER: the stat carries the direction the damage TRAVELLED, so
        // +180 turns it back toward the source (the same convention Player::Pain uses before it
        // classifies front/left/right/rear). Then subtract our own yaw, and NEGATE for screen
        // handedness (fix 3).
        rel = (float)s_slotDir[i] * 0.1f + 180.0f - cg.refdefViewAngles[YAW];
        while (rel > 180.0f)  { rel -= 360.0f; }
        while (rel < -180.0f) { rel += 360.0f; }
        mid = -rel * (float)(M_PI / 180.0);

        col[0] = 0.85f;
        col[1] = 0.08f;
        col[2] = 0.06f;
        col[3] = a * 0.85f;
        cgi.R_SetColor(col);

        // a ~44 degree arc built from 11 short quads - thicker in the middle so it reads as a wedge
        step = (float)(M_PI / 180.0) * 4.0f;
        for (seg = -5; seg <= 5; seg++) {
            float ang = mid + seg * step;
            float t   = 1.0f - (float)(seg < 0 ? -seg : seg) / 6.0f;   // 1 at centre
            float w   = 3.0f + 5.0f * t;
            float px  = cx + (float)sin(ang) * rad;
            float py  = cy - (float)cos(ang) * rad;
            cgi.R_DrawStretchPic(px - w * 0.5f, py - w * 0.5f, w, w, 0, 0, 1, 1,
                                 hWhite);
        }
    }
    cgi.R_SetColor(NULL);
}

// HZM coop [user 2026-08-27] BRACE PIP - the discoverability story. Without an indicator a real
// share of players never work out the system exists and just think the gun feels inconsistent.
//
// DRAWN PROCEDURALLY, NOT FROM A TEXTURE, and that is the whole "ultra high def" answer: a texture
// has one native size and is resampled at every other resolution, so it is soft at 1440p and mush on
// a 4K ultrawide. Filled rects have no native size at all - every edge lands on a real pixel boundary
// at any resolution, so the mark is exactly as sharp at 3440x1440 as at 640x480. Geometry scales off
// screen HEIGHT (never a fixed pixel count) so it holds the same visual weight on any monitor, and
// the thickness is rounded to whole pixels so no edge ever half-covers one and greys itself.
//
// Four short ticks bracketing the crosshair, opening outward as the brace engages: it reads as the
// weapon settling into a rest, and it cannot be mistaken for the crosshair itself.
// HZM coop [user 2026-08-28] HIT MARKERS.
//
// Retail ships NO hit-marker art - a sweep of all 17 retail paks found only a 16x16 crosshair. So this
// is procedural, like the brace pip beside it: four diagonal arms stepped out of small filled boxes,
// which needs no texture, no shader registration and no asset that could go missing from a pak.
//
// Neutral for a hit, RED for a kill - the convention players already read fluently. The kill also holds
// longer, so the two differ in duration as well as colour and stay distinguishable for a colour-blind
// player. Radius is deliberately INSIDE the brace pip's 0.020-0.028 band so the two never collide.
void CG_CoopHitMark(qboolean bKill)
{
    // a kill outranks a hit landing in the same instant - never let the plain tick mask a confirmed kill
    if (bKill || !s_coopHitKill || cg.time - s_coopHitTime > 60) {
        s_coopHitKill = bKill;
    }
    s_coopHitTime = cg.time;
}

static void CG_DrawHitMarker(void)
{
    static cvar_t *pOn = NULL;
    float          cx, cy, gap, len, th, a, frac;
    int            life, age, i, steps;
    vec4_t         col;

    if (!pOn) { pOn = cgi.Cvar_Get("coop_hitMarker", "1", CVAR_ARCHIVE); }
    if (!pOn->integer || !s_coopHitTime) { return; }

    life = s_coopHitKill ? 420 : 260;
    age  = cg.time - s_coopHitTime;
    if (age < 0 || age > life) { return; }

    frac = 1.0f - (float)age / (float)life;
    a    = frac * frac;   // hold bright, then leave quickly - a linear fade reads as a smear

    // anchor to the real aim point; fall back to centre only if the crosshair is not being drawn
    if (s_coopAimSet && cg.time - s_coopAimSet < 500) {
        cx = s_coopAimX; cy = s_coopAimY;
    } else {
        cx = cgs.glconfig.vidWidth * 0.5f; cy = cgs.glconfig.vidHeight * 0.5f;
    }

    th  = cgs.glconfig.vidHeight * 0.0028f;
    if (th < 1.0f) { th = 1.0f; }
    th  = (float)(int)(th + 0.5f);          // whole pixels - a half-covered edge reads grey, not thin
    gap = cgs.glconfig.vidHeight * 0.008f;
    len = cgs.glconfig.vidHeight * 0.012f;
    gap += len * (1.0f - frac) * 0.35f;     // the arms drift outward as it fades, so it reads as a pop

    if (s_coopHitKill) { col[0] = 1.0f;  col[1] = 0.22f; col[2] = 0.17f; }
    else               { col[0] = 1.0f;  col[1] = 1.0f;  col[2] = 1.0f;  }
    col[3] = a;
    cgi.R_SetColor(col);

    // R_DrawBox is axis-aligned, so the diagonals are stepped. At this size the steps are sub-pixel
    // dense and read as clean strokes; a rotated texture would need an asset this game does not have.
    steps = (int)(len / (th * 0.7f));
    if (steps < 3)  { steps = 3; }
    if (steps > 24) { steps = 24; }
    for (i = 0; i <= steps; i++) {
        float d  = gap + (len * (float)i / (float)steps);
        float dx = d * 0.7071f;
        cgi.R_DrawBox(cx - dx - th * 0.5f, cy - dx - th * 0.5f, th, th);
        cgi.R_DrawBox(cx + dx - th * 0.5f, cy - dx - th * 0.5f, th, th);
        cgi.R_DrawBox(cx - dx - th * 0.5f, cy + dx - th * 0.5f, th, th);
        cgi.R_DrawBox(cx + dx - th * 0.5f, cy + dx - th * 0.5f, th, th);
    }
    cgi.R_SetColor(NULL);
}


extern "C" qboolean CG_BleedSelfActive(void); // cg_coopbleed.c

static void CG_DrawBracePip(void)
{
    // [user 2026-09-21] off the crosshair, low on the right beside the ammo. [user 2026-12-27] "I like the key and picture":
    // no words any more - the bound key on its cap and a drawing of the gun over (offered) or on (mounted) the rest.
    float    env   = CG_CoopBrace();
    qboolean avail = CG_CoopBraceAvail();

    // the server's last offer can outlive the body it was made to: no prompt for a spectator or while down and bleeding out
    if ((env > 0.004f || avail) && CG_AmmoHudGate() && !(cg.snap->ps.pm_flags & PMF_SPECTATING) && !CG_BleedSelfActive()) {
        CG_AmmoHudMount(env, avail);
    }
}

void CG_Draw2D(void)
{
    // HZM coop [bug-14051] CG_Init loads the map BEFORE CG_PrepRefresh loads the HUD's fonts and shaders, and the client
    // refreshes the screen while it loads (CM_LoadMap -> UI_TestUpdateScreen). Anything still switched on from the last
    // map (the MOUNT prompt: coop_braceAvail) was then drawn with a NULL font, and the game crashed on the next map.
    if (!cgs.media.hudFontsLoaded) {
        return;
    }

    // HZM coop - demo editor / clean HUD (cleanhud, KP Minus - live play too): with the HUD hidden only the
    // eye's own view effects are drawn (scope reticle, zoom and ADS overlays: they are the picture, not HUD),
    // and none of those under the demo free camera. Names-only mode adds the name tags.
    qboolean bDemoCam = CG_DemoCamActive();
    if (CG_DemoHudMode() != 0 && cg.snap) {
        CG_UpdateHudFade();
        CG_UpdateCountdown();
        (void)CG_CoopCineHudActive(); // the accessor ages its deadline every frame (see below)
        if (!bDemoCam) {
            CG_DrawGl2PostFxFallback();
            CG_HzmScopeDrawReticle();
            CG_DrawZoomOverlay();
            CG_DrawAdsVignette();
        }
        if (!CG_DemoPhotoOn()) { // HZM coop [v1.10.59] a photo's tiles: the picture only (the letterbox goes on after)
            CG_DemoEdDraw2D();
            CG_DemoEdLetterbox();
            CG_DemoPipDraw2D(); // HZM coop [demo-pip] the corner view's frame + name
            CG_DemoFxDraw2D();  // HZM coop [demo-fx] the J / K / B value label
        }
        CG_DemoEdNeutralLens(); // last in the frame: no lens / injury effect on the free camera
        return;
    }

    CG_UpdateHudFade();
    CG_UpdateCountdown();
    CG_DrawGl2PostFxFallback(); // HZM gl2 re-port: under the HUD, over the scene (gl2 only)
    if (!bDemoCam) { // the recorded player's eye overlays never sit on the free camera
    CG_HzmScopeDrawReticle(); // [scopes1025] the live in-lens reticle, hip included
    CG_DrawZoomOverlay();
    CG_DrawAdsVignette();
    }
    CG_DrawLagometer();
    // HZM coop [user 2026-09-13] top compass bar: over the ADS vignette, UNDER script huddraw, so full-screen
    // script dims (Service Record panel, e3l4 curtain) still cover it
    if (CG_DemoEdOverlayOn(2)) { // HZM coop [v1.10.57] demo overlay toggles (3 compass, 4 objectives)
        CG_DrawCompassBar();
    }
    CG_HudDrawElements();
    if (CG_DemoEdOverlayOn(3)) {
        CG_DrawObjectives();
    }
    CG_DrawIcons();
    CG_DrawStopwatch();
    CG_DrawSpectatorView();
    CG_DrawPlayerTeam();
    CG_DrawPlayerEntInfo();
    CG_UpdateAttackerDisplay();
    CG_DrawVote();
    CG_DrawInstantMessageMenu();
    CG_PadAimAssist(); // [v1.10.47] controller aim friction (publishes cl_padAimTarget)
    CG_DrawWheel(); // [v1.10.46] weapon / ability wheel
    CG_DrawCoopSquad(!CG_CoopCineHudActive() && !bDemoCam); // HZM coop [squad commands 2026-11-15] hold timer + send marker
    // HZM coop [user 2026-09-03] "ensure crosshair is off during the full intro and cinematic".
    // All three go together: the brace pip and the hit marker are drawn AT the crosshair's aim
    // point and read as part of it. The accessor must be called every frame regardless of the
    // outcome - it is what consumes the cvar and ages the deadline - so it stays the condition,
    // never something short-circuited away.
    if (!CG_CoopCineHudActive() && !bDemoCam) {
        if (!CG_WheelShown()) { // [emotes] the crosshair family would draw over the wheel's centre label
            CG_DrawCrosshair();
            CG_DrawCoopBlindCue();
            CG_DrawBracePip();      // HZM coop - gun-brace indicator, drawn over the crosshair
            CG_DrawHitMarker();     // HZM coop - hit/kill confirmation at the true aim point
        }
        CG_DrawCoopBleed();     // HZM coop [user 2026-10-05] bleed-out ring + teammate medic icons (cg_coopbleed.c)
        CG_DrawCoopLoot();      // HZM coop [user 2026-10-05] use-to-loot: gun / ammo / search icons under the crosshair
        CG_DrawLobbyKeys();     // HZM coop [user 2026-10-21] lobby LOADOUT / SERVICE RECORD key caps
        CG_DrawCoopAct();       // HZM coop [user 2026-10-18] icon action prompts (heal / resupply / plant ...), same slot as the loot prompt
    }
    if (!bDemoCam) {
        CG_DrawDamageIndicator();
    }
    CG_DrawCoopIcons();
    CG_DrawMGHeat();
    CG_DrawStaminaArc();
    CG_DrawCoopFeed(CG_CoopCineHudActive()); // HZM coop [user 2026-10-05] event feed, bottom-left above health
    CG_DrawCoopObjPanel(); // HZM coop [objpanel v1.10.110] objectives panel: over the feed, under the join card and the debrief
    CG_DrawCoopJoinCard(); // HZM coop [joincard 2026-11-08] free-roam spectator: black screen + title card over the HUD
    CG_DrawCoopDebrief(); // HZM coop [user 2026-11-03] end-of-mission debrief: over every HUD layer (it darkens the screen itself)
    CG_DrawMagazines();
    CG_SeedAdsTuneFromBaked(); // seed live cvars from the baked table so tune mode doesn't snap the gun
    CG_DrawAdsTune();
    CG_DemoEdLetterbox();  // HZM coop - demo letterbox bars (demo_letterbox)
    CG_DemoEdDraw2DTail(); // HZM coop - demo editor: name tags under the free camera + status line
    CG_DemoPipDraw2D(); // HZM coop [demo-pip] the corner view's frame + name
    CG_DemoFxDraw2D();  // HZM coop [demo-fx] the J / K / B value label
    CG_DemoEdNeutralLens(); // HZM coop - demo editor: LAST, so nothing the 2D pass published reaches the free camera
}
