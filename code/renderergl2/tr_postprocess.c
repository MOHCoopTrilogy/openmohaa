/*
===========================================================================
Copyright (C) 2011 Andrei Drexler, Richard Allen, James Canete

This file is part of Reaction source code.

Reaction source code is free software; you can redistribute it
and/or modify it under the terms of the GNU General Public License as
published by the Free Software Foundation; either version 2 of the License,
or (at your option) any later version.

Reaction source code is distributed in the hope that it will be
useful, but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with Reaction source code; if not, write to the Free Software
Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA  02110-1301  USA
===========================================================================
*/

#include "tr_local.h"
#include "../renderercommon/hzm_storm.h" // HZM coop [2026-09-28] storm darkness
#include "../renderercommon/hzm_waterwet.h" // HZM_WaterWetOmahaMap
#include "tr_fbo.h"   // HZM smoke&fire fire mask: FBO_Create / R_CheckFBO
#include "tr_dsa.h"   // HZM smoke&fire fire mask: GL_BindFramebuffer
#ifdef USE_INTERNAL_SDL_HEADERS
#	include "SDL.h"
#else
#	include <SDL.h>
#endif

// HZM: does the active tone pass run the ACES grade (tonemap_hzm) rather than rend2's Hable curve?
// The bloom bright pass needs this to choose its display-domain proxy, and RB_ToneMap uses it to gate
// the grade branch. Factored so the predicate lives in exactly one place.
//
// The coop daylight/night look is a NON-ARCHIVED layer (r_ppNight*, written by cgame's
// CG_CoopDaylightThink) multiplied on top of the player's own grade here, so night never writes the
// player's archived r_pp* cvars and cannot survive a restart (bug-2584). When night is active the grade
// path runs even if the player disabled r_ppTonemap, so a scripted dusk still darkens the world.
static cvar_t *r_ppNightExposure = NULL, *r_ppNightContrast = NULL, *r_ppNightSaturation = NULL, *r_ppNightTemp = NULL;
// coop PER-MAP grade layer: a SECOND non-archived layer, published by cgame from the server-set
// coop_mapGrade cvar (see cgame CG_CoopMapGradeThink). Same contract as the night layer above.
static cvar_t *r_ppMapExposure = NULL, *r_ppMapContrast = NULL, *r_ppMapSaturation = NULL, *r_ppMapTemp = NULL;
// HZM coop [v1.10.59] demo time of day: "exposure contrast saturation temperature", set by the client while a
// demo plays with a time-of-day override (cl_demoedit.cpp WX_), empty otherwise. The last layer, after the storm.
static cvar_t *r_ppDemoGrade = NULL;
static float   s_demoGrade[4] = {1, 1, 1, 0};
static int     s_demoGradeMod = -1;

static qboolean RB_HZMDemoGrade(void)
{
	if (!r_ppDemoGrade) {
		r_ppDemoGrade = ri.Cvar_Get("r_ppDemoGrade", "", CVAR_ROM);
	}
	if (r_ppDemoGrade->modificationCount != s_demoGradeMod) {
		s_demoGradeMod = r_ppDemoGrade->modificationCount;
		s_demoGrade[0] = s_demoGrade[1] = s_demoGrade[2] = 1;
		s_demoGrade[3] = 0;
		if (r_ppDemoGrade->string[0])
			sscanf(r_ppDemoGrade->string, "%f %f %f %f", &s_demoGrade[0], &s_demoGrade[1], &s_demoGrade[2], &s_demoGrade[3]);
		s_demoGrade[0] = Com_Clamp(0.1f, 3.0f, s_demoGrade[0]);
		s_demoGrade[1] = Com_Clamp(0.5f, 2.0f, s_demoGrade[1]);
		s_demoGrade[2] = Com_Clamp(0.0f, 2.0f, s_demoGrade[2]);
		s_demoGrade[3] = Com_Clamp(-1.0f, 1.0f, s_demoGrade[3]);
	}
	return (qboolean)(s_demoGrade[0] != 1 || s_demoGrade[1] != 1 || s_demoGrade[2] != 1 || s_demoGrade[3] != 0);
}

static void RB_HZMGradeCvars(void)
{
	if (!r_ppNightExposure) {
		// NOT archived (flags 0): a night value written once by a script/rcon must not persist.
		r_ppNightExposure   = ri.Cvar_Get("r_ppNightExposure",   "1", 0);
		r_ppNightContrast   = ri.Cvar_Get("r_ppNightContrast",   "1", 0);
		r_ppNightSaturation = ri.Cvar_Get("r_ppNightSaturation", "1", 0);
		r_ppNightTemp       = ri.Cvar_Get("r_ppNightTemp",       "0", 0);
		// coop PER-MAP grade layer (server-published via coop_mapGrade, relayed by cgame). NOT
		// archived (flags 0), identity (1,1,1,0). Multiplied on top of BOTH the player's own grade
		// and the night layer, so it never writes the player's archived r_pp* cvars (bug-2584 class).
		r_ppMapExposure     = ri.Cvar_Get("r_ppMapExposure",     "1", 0);
		r_ppMapContrast     = ri.Cvar_Get("r_ppMapContrast",     "1", 0);
		r_ppMapSaturation   = ri.Cvar_Get("r_ppMapSaturation",   "1", 0);
		r_ppMapTemp         = ri.Cvar_Get("r_ppMapTemp",         "0", 0);
	}
}

// HZM coop [2026-09-28] storm darkness (hzm_storm.h 3): r_hzmStormNow, written by cgame, parsed once per change and
// CLAMPED here whatever it holds. Identity when empty and on the Omaha list. NOT part of RB_HZMToneUsesGrade: the storm
// never switches a player from the Hable path to the grade path (that would be a pop) - it multiplies whichever runs.
static hzmStormState_t s_hzmStorm = { 1.0f, 1.0f, 1.0f, 0.0f, 0.0f, { 1.0f, 1.0f, 1.0f }, 1.0f, 0 };
static const hzmStormState_t s_hzmStormIdentity = { 1.0f, 1.0f, 1.0f, 0.0f, 0.0f, { 1.0f, 1.0f, 1.0f }, 1.0f, 0 };
static cvar_t         *r_hzmStormNow = NULL;
static int             s_hzmStormMod = -1;
static int             s_hzmStormSunLive = 0;

const hzmStormState_t *R_HZM_Storm(void)
{
	float v[9];
	int   was;

	if (!r_hzmStormNow) {
		r_hzmStormNow = ri.Cvar_Get("r_hzmStormNow", "", 0);
	}
	if (tr.world && tr.hzmOmahaWorld) {
		return &s_hzmStormIdentity;   // vet F24: a second line of defence behind cgame's own refusal
	}
	if (r_hzmStormNow->modificationCount == s_hzmStormMod) {
		return &s_hzmStorm;
	}
	s_hzmStormMod = r_hzmStormNow->modificationCount;
	was = s_hzmStorm.active;
	s_hzmStorm = s_hzmStormIdentity;
	if (r_hzmStormNow->string[0] && sscanf(r_hzmStormNow->string, "%f %f %f %f %f %f %f %f %f",
		&v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &v[7], &v[8]) == 9) {
		s_hzmStorm.expo    = Com_Clamp(HZM_STORM_EXPO_MIN, 1.0f, v[0]);
		s_hzmStorm.cont    = Com_Clamp(HZM_STORM_CONT_MIN, HZM_STORM_CONT_MAX, v[1]);
		s_hzmStorm.sat     = Com_Clamp(HZM_STORM_SAT_MIN, 1.0f, v[2]);
		s_hzmStorm.temp    = Com_Clamp(-HZM_STORM_TEMP_MAX, HZM_STORM_TEMP_MAX, v[3]);
		s_hzmStorm.sunFade = Com_Clamp(0.0f, 1.0f, v[4]);
		s_hzmStorm.fog[0]  = Com_Clamp(HZM_STORM_FOG_MIN, HZM_STORM_FOG_MAX, v[5]);
		s_hzmStorm.fog[1]  = Com_Clamp(HZM_STORM_FOG_MIN, HZM_STORM_FOG_MAX, v[6]);
		s_hzmStorm.fog[2]  = Com_Clamp(HZM_STORM_FOG_MIN, HZM_STORM_FOG_MAX, v[7]);
		s_hzmStorm.gain    = Com_Clamp(HZM_STORM_GAIN_MIN, 1.0f, v[8]);
		s_hzmStorm.active  = 1;
	}
	if (was != s_hzmStorm.active) {   // edges only (vet F12: a ramp changes the cvar every frame)
		ri.Printf(PRINT_DEVELOPER, "^~^~^ STORMBUILD gl2 storm layer %s\n", s_hzmStorm.active ? "on" : "off");
	}
	return &s_hzmStorm;
}

void R_HZM_StormSetSunLive(int live)
{
	s_hzmStormSunLive = live;
}

// the exposure multiplier: the grade term, and where the runtime sun term is not live (so removing the sun darkens
// nothing) the no-sun compensation (hzm_storm.h 4)
float R_HZM_StormExposure(int withGain)
{
	const hzmStormState_t *hs = R_HZM_Storm();

	if (!hs->active) {
		return 1.0f;
	}
	return hs->expo * (withGain ? hs->gain : 1.0f) * (s_hzmStormSunLive ? 1.0f : 1.0f - HZM_STORM_NOSUN_K * hs->sunFade);
}

qboolean RB_HZMNightGradeActive(void)
{
	RB_HZMGradeCvars();
	return (qboolean)(r_ppNightExposure->value != 1.0f || r_ppNightContrast->value != 1.0f
		|| r_ppNightSaturation->value != 1.0f || r_ppNightTemp->value != 0.0f);
}

qboolean RB_HZMMapGradeActive(void)
{
	RB_HZMGradeCvars();
	return (qboolean)(r_ppMapExposure->value != 1.0f || r_ppMapContrast->value != 1.0f
		|| r_ppMapSaturation->value != 1.0f || r_ppMapTemp->value != 0.0f);
}

// HZM fl-linear-eng [nij31 NB48] the converted Frontline disc maps draw texture x vertex colour LINEARLY, as the disc
// does (its framebuffer is a plain modulate; the converter restores the disc's vertex light exactly: light_gain 1/2.84
// against the map overbright). The ACES grade could only meet the original at one luma (the map row's exposure point);
// this path skips it: out = clamp(scene) ^ display gamma, so after the hardware ramp (r_gamma) the screen shows the
// scene value itself. Gate: maps/coop_fl_* only (the converter's own names) and r_ppDiscLinear (default 1). Stock maps
// never take it.
static cvar_t *r_ppDiscLinear = NULL;

// HZM fl-linear-eng [nij31 user 2026-12-10] THE converted-disc-map gate: the converter's own names - Frontline
// (maps/coop_fl_*) and EA (maps/coop_ea_*). Used by the linear tone path, the post SSAO / DoF skip and the char sun.
qboolean R_HZM_IsDiscMap(void)
{
	static char lastWorld[MAX_QPATH];
	qboolean disc;

	if (!tr.world) {
		return qfalse;
	}
	disc = (qboolean)(Q_stricmpn(tr.world->name, "maps/coop_fl_", 13) == 0 || Q_stricmpn(tr.world->name, "maps/coop_ea_", 13) == 0);
	if (Q_stricmp(tr.world->name, lastWorld)) {   // by name: a new world can reuse the old world_t address
		Q_strncpyz(lastWorld, tr.world->name, sizeof(lastWorld));
		ri.Printf(PRINT_ALL, "^~^~^ HZMDISCMAP %s disc=%d linear=%d ssao=%s dof=%s\n", tr.world->name, disc,
			disc && (!r_ppDiscLinear || r_ppDiscLinear->integer), disc ? "skipped" : ((r_ppSSAO && r_ppSSAO->integer) ? "on" : "off"),
			disc ? "skipped" : ((r_ppDoF && r_ppDoF->integer) ? "on" : "off"));
	}
	return disc;
}

qboolean RB_HZMDiscLinear(void)
{
	if (!r_ppDiscLinear) {
		r_ppDiscLinear = ri.Cvar_Get("r_ppDiscLinear", "1", CVAR_ARCHIVE);
	}
	if (!r_ppDiscLinear->integer || !tr.world) {
		return qfalse;
	}
	return R_HZM_IsDiscMap();
}

// HZM fl-linear-eng [.107] the original's display gamma ramp (the Xbox D3D SetGammaRamp table, read from the disc game's
// RAM: Frontline an S-curve, 32->16 64->46 128->126 192->201). Data-driven: gfx/hzm/disc_ramp_fl.txt / _ea.txt, 256
// integers 0..255 (index = framebuffer byte, value = displayed byte). No file = that game has no ramp. The linear
// branch of tonemap_hzm applies it before the display-gamma compensation. r_hzmDiscRamp 0 = off.
qboolean RB_HZMDiscRampBind(void)
{
	static cvar_t *r_hzmDiscRamp = NULL;
	int g;

	if (!r_hzmDiscRamp) {
		r_hzmDiscRamp = ri.Cvar_Get("r_hzmDiscRamp", "1", 0);
	}
	if (!r_hzmDiscRamp->integer || !tr.world) {
		return qfalse;
	}
	if (Q_stricmpn(tr.world->name, "maps/coop_fl_", 13) == 0) {
		g = 0;
	} else if (Q_stricmpn(tr.world->name, "maps/coop_ea_", 13) == 0) {
		g = 1;
	} else {
		return qfalse;
	}
	if (!tr.hzmDiscRampTried[g]) {
		const char *path = g ? "gfx/hzm/disc_ramp_ea.txt" : "gfx/hzm/disc_ramp_fl.txt";
		union { char *c; void *v; } buf;
		int len, n = 0, v = 0, inNum = 0, i;
		byte rgba[256 * 4];
		int ramp[256];

		tr.hzmDiscRampTried[g] = qtrue;
		buf.v = NULL;
		len = ri.FS_ReadFile(path, &buf.v);
		if (len > 0 && buf.c) {
			for (i = 0; i <= len && n < 256; i++) {
				char ch = (i < len) ? buf.c[i] : ' ';
				if (ch == '/' && i + 1 < len && buf.c[i + 1] == '/') {   // a // comment runs to the end of the line
					while (i < len && buf.c[i] != '\n') i++;
					ch = ' ';
				}
				if (ch >= '0' && ch <= '9') {
					v = v * 10 + (ch - '0');
					inNum = 1;
				} else if (inNum) {
					ramp[n++] = v > 255 ? 255 : v;
					v = 0;
					inNum = 0;
				}
			}
		}
		if (len >= 0 && buf.v) {
			ri.FS_FreeFile(buf.v);
		}
		if (n == 256) {
			for (i = 0; i < 256; i++) {
				rgba[i * 4 + 0] = rgba[i * 4 + 1] = rgba[i * 4 + 2] = (byte)ramp[i];
				rgba[i * 4 + 3] = 255;
			}
			tr.hzmDiscRampImage[g] = R_CreateImage(g ? "*hzmDiscRampEa" : "*hzmDiscRampFl", rgba, 256, 1, IMGTYPE_COLORALPHA,
				IMGFLAG_NO_COMPRESSION | IMGFLAG_NOLIGHTSCALE | IMGFLAG_CLAMPTOEDGE, GL_RGBA8);
			ri.Printf(PRINT_ALL, "^~^~^ HZMDISCRAMP %s loaded: 32->%d 64->%d 128->%d 192->%d 255->%d\n", path, ramp[32], ramp[64],
				ramp[128], ramp[192], ramp[255]);
		} else {
			ri.Printf(PRINT_ALL, "^~^~^ HZMDISCRAMP %s %s: no ramp\n", path, len > 0 ? "has not 256 values" : "absent");
		}
	}
	if (!tr.hzmDiscRampImage[g]) {
		return qfalse;
	}
	GL_BindToTMU(tr.hzmDiscRampImage[g], TB_SPECULARMAP);
	return qtrue;
}

// HZM fl-linear-eng [.107] the disc-map linear transform on its own, for the frames the tone pass never sees
// (r_postProcess 0, r_hdr 0): the tone shader's linear branch only - pow(clamp(x), display gamma) so the hardware ramp
// gives the scene value back - no exposure, grade, bloom, fire tone, storm or cloud dither. fbo NULL = the back buffer
// (r_hdr 0: no scene FBO exists; 8-bit, through screenScratch). Converted disc maps only; elsewhere it returns at once.
void RB_HZMDiscLinearPass(FBO_t *fbo)
{
	vec4_t hp, grade, zero;

	if (!glRefConfig.framebufferObject || !tr.screenScratchFbo || !RB_HZMDiscLinear())
		return;
	if (fbo && (fbo->width != tr.screenScratchFbo->width || fbo->height != tr.screenScratchFbo->height))
		return;   // a display-size target at a scaled scene: not this pass's case
	if (!fbo)
	{
		FBO_FastBlit(NULL, NULL, tr.screenScratchFbo, NULL, GL_COLOR_BUFFER_BIT, GL_NEAREST);
	}
	VectorSet4(zero, 0.0f, 0.0f, 0.0f, 0.0f);
	GLSL_SetUniformVec4(&tr.tonemapHzmShader, UNIFORM_VCLDITHER, zero);
	VectorSet4(grade, RB_HZMDiscRampBind() ? 1.0f : 0.0f, 0.0f, 0.0f, 0.0f);   // u_Color.x = the disc ramp (the LUT on every path)
	VectorSet4(hp, 0.0f, 0.0f, 0.0f, glConfig.deviceSupportsGamma && r_gamma->value > 0.0f ? r_gamma->value : 1.0f);
	FBO_SetHzmParams(hp);
	if (fbo)
	{
		FBO_Blit(fbo, NULL, NULL, tr.screenScratchFbo, NULL, &tr.tonemapHzmShader, grade, 0);
		FBO_SetHzmParams(NULL);
		FBO_FastBlit(tr.screenScratchFbo, NULL, fbo, NULL, GL_COLOR_BUFFER_BIT, GL_NEAREST);
	}
	else
	{
		FBO_Blit(tr.screenScratchFbo, NULL, NULL, NULL, NULL, &tr.tonemapHzmShader, grade, 0);
		FBO_SetHzmParams(NULL);
	}
}

qboolean RB_HZMToneUsesGrade(void)
{
	static cvar_t *r_tonemapMode = NULL, *r_ppTonemap = NULL, *r_ppGrade = NULL;

	if (!r_tonemapMode) {
		r_tonemapMode = ri.Cvar_Get("r_tonemapMode", "0", CVAR_ARCHIVE);
		r_ppTonemap   = ri.Cvar_Get("r_ppTonemap",   "0", CVAR_ARCHIVE);
		r_ppGrade     = ri.Cvar_Get("r_ppGrade",     "0", CVAR_ARCHIVE);
	}

	if (r_tonemapMode->integer == 1 || r_ppTonemap->integer || r_ppGrade->integer || RB_HZMDiscLinear())
		return qtrue;

	return (qboolean)(RB_HZMNightGradeActive() || RB_HZMMapGradeActive() || RB_HZMDemoGrade());
}

// HZM exposure-aware bloom (bug-1149): the auto-exposure luminance measurement, split out of RB_ToneMap
// so RB_PostProcess can run it BEFORE bloom in r_ppBloomMode 1. That does two things: the bloom bright
// pass reads a current-frame calcLevels texel, and auto-exposure no longer sees the bloom energy and so
// cannot dim the glow away. Byte-identical to the block that used to live inline in RB_ToneMap; in
// r_ppBloomMode 0 it is still called from RB_ToneMap at the same point, so mode 0 is unchanged.
void RB_ToneMapMeasureLevels(FBO_t *hdrFbo, ivec4_t hdrBox)
{
	ivec4_t srcBox, dstBox;
	vec4_t color;
	static int lastFrameCount = 0;

	if (lastFrameCount == 0 || tr.frameCount < lastFrameCount || tr.frameCount - lastFrameCount > 5)
	{
		// determine average log luminance
		FBO_t *srcFbo, *dstFbo, *tmp;
		int size = 256;

		lastFrameCount = tr.frameCount;

		VectorSet4(dstBox, 0, 0, size, size);

		// HZM gl2 MSAA (plan P2b, ME-F2): the linear resolve when this post chain made one (else hdrFbo, as today)
		FBO_Blit(R_MsaaLinearSource(hdrFbo), hdrBox, NULL, tr.textureScratchFbo[0], dstBox, &tr.calclevels4xShader[0], NULL, 0);

		srcFbo = tr.textureScratchFbo[0];
		dstFbo = tr.textureScratchFbo[1];

		// downscale to 1x1 texture
		while (size > 1)
		{
			VectorSet4(srcBox, 0, 0, size, size);
			//size >>= 2;
			size >>= 1;
			VectorSet4(dstBox, 0, 0, size, size);

			if (size == 1)
				dstFbo = tr.targetLevelsFbo;

			//FBO_Blit(targetFbo, srcBox, NULL, tr.textureScratchFbo[nextScratch], dstBox, &tr.calclevels4xShader[1], NULL, 0);
			FBO_FastBlit(srcFbo, srcBox, dstFbo, dstBox, GL_COLOR_BUFFER_BIT, GL_LINEAR);

			tmp = srcFbo;
			srcFbo = dstFbo;
			dstFbo = tmp;
		}
	}

	// blend with old log luminance for gradual change
	VectorSet4(srcBox, 0, 0, 0, 0);

	color[0] = 
	color[1] =
	color[2] = 1.0f;
	if (glRefConfig.textureFloat)
		color[3] = 0.03f;
	else
		color[3] = 0.1f;

	FBO_Blit(tr.targetLevelsFbo, srcBox, NULL, tr.calcLevelsFbo, NULL,  NULL, color, GLS_SRCBLEND_SRC_ALPHA | GLS_DSTBLEND_ONE_MINUS_SRC_ALPHA);
}

float RB_HZM_FireToneGain(void);   // HZM smoke&fire: fire-mask gain for the tone pass (binds the mask), 0 = off
float RB_HZM_FireToneLdr(void);    // HZM smoke&fire [round 45]: r_hzmFireTone 2's fire display gain, 0 = mode 1 / off

void RB_ToneMap(FBO_t *hdrFbo, ivec4_t hdrBox, FBO_t *ldrFbo, ivec4_t ldrBox, int autoExposure, qboolean skipLevels)
{
	vec4_t color;

	// skipLevels is set when RB_PostProcess already measured (r_ppBloomMode 1). Otherwise measure here,
	// exactly as before, so r_ppBloomMode 0 is byte-identical.
	if (autoExposure && !skipLevels)
		RB_ToneMapMeasureLevels(hdrFbo, hdrBox);

	// tonemap
	color[0] =
	color[1] =
	color[2] = pow(2, r_cameraExposure->value - autoExposure); //exp2(r_cameraExposure->value);
	color[3] = 1.0f;

	// HZM gl2 PARITY GRADE: run gl1's exact ACES grade instead of rend2's Hable, driven by the SAME
	// r_pp* cvars gl1 uses, so gl2 reproduces the OG on-screen look. gl1's exposure term replaces
	// r_cameraExposure, so u_Color carries the grade, not a gain. Gate is RB_HZMToneUsesGrade().
	{
		static cvar_t *r_ppExposure = NULL, *r_ppContrast = NULL, *r_ppSaturation = NULL, *r_ppTemp = NULL;
		static cvar_t *r_ppGrade = NULL;

		if (!r_ppExposure) {
			r_ppExposure   = ri.Cvar_Get("r_ppExposure",   "0.889971", CVAR_ARCHIVE);
			r_ppContrast   = ri.Cvar_Get("r_ppContrast",   "0.951289", CVAR_ARCHIVE);
			r_ppSaturation = ri.Cvar_Get("r_ppSaturation", "1.031519", CVAR_ARCHIVE);
			r_ppTemp       = ri.Cvar_Get("r_ppTemp",       "0",        CVAR_ARCHIVE);
			r_ppGrade      = ri.Cvar_Get("r_ppGrade",      "0",        CVAR_ARCHIVE);
		}

		if (RB_HZMToneUsesGrade()) {
			vec4_t grade;
			float  expo = r_ppExposure->value;
			float  cont = r_ppContrast->value;
			float  sat  = r_ppSaturation->value;
			float  temp = r_ppTemp->value;

			// Color-grade presets override the manual sliders (war-film looks), matching gl1
			// tr_postprocess_gl1.c:1082-1089 exactly. 0 = use the manual cvars above.
			switch (r_ppGrade->integer) {
			case 1: expo = 1.0f;  cont = 1.05f; sat = 1.0f;  temp =  0.00f; break; // Neutral
			case 2: expo = 1.05f; cont = 1.10f; sat = 1.05f; temp =  0.10f; break; // Warm "Normandy"
			case 3: expo = 0.95f; cont = 1.10f; sat = 0.85f; temp = -0.10f; break; // Cold "Ardennes"
			case 4: expo = 1.0f;  cont = 1.35f; sat = 0.55f; temp = -0.02f; break; // Bleach bypass
			default: break;
			}

			// coop night layer: non-archived multipliers on top of whatever the player chose (or the
			// preset above). Identity is (1,1,1,0), so at full daylight this is a no-op and the grade
			// is exactly the player's own. This is the ONLY place the night look is applied - cgame
			// never writes the archived r_pp* cvars (bug-2584).
			RB_HZMGradeCvars();
			expo *= r_ppNightExposure->value;
			cont *= r_ppNightContrast->value;
			sat  *= r_ppNightSaturation->value;
			temp += r_ppNightTemp->value;

			// coop PER-MAP grade layer: composes on top of the night layer, so the full order is
			// player/preset -> night -> map. Identity (1,1,1,0) = no change, so at the shipped
			// baseline (no coop_mapGrade published) this is byte-identical to before. cgame resets
			// these to identity at CG_Init/CG_Shutdown so a grade never leaks across maps or into MP.
			expo *= r_ppMapExposure->value;
			cont *= r_ppMapContrast->value;
			sat  *= r_ppMapSaturation->value;
			temp += r_ppMapTemp->value;

			// HZM coop [2026-09-28] storm darkness: the last layer (player -> night -> map -> storm). Identity at rest.
			{
				const hzmStormState_t *hs = R_HZM_Storm();
				if (hs->active) {
					expo *= R_HZM_StormExposure(0);
					cont *= hs->cont;
					sat  *= hs->sat;
					temp += hs->temp;
				}
			}

			// HZM coop [v1.10.59] demo time of day: the very last layer
			if (RB_HZMDemoGrade()) {
				expo *= s_demoGrade[0];
				cont *= s_demoGrade[1];
				sat  *= s_demoGrade[2];
				temp += s_demoGrade[3];
			}

			grade[0] = expo;
			grade[1] = cont;
			grade[2] = sat;
			grade[3] = temp;

			// HZM gl2 volumetric clouds: the animated cloud-masked dither samples tr.renderDepthImage, so write through
			// screenScratch's depth-less alias (same colour image) while it is on - no feedback loop (tr_fbo.c globalFogFbo)
			if (RB_HZM_CloudsToneDither(&tr.tonemapHzmShader) && ldrFbo == tr.screenScratchFbo)
				ldrFbo = tr.globalFogFbo;

			// HZM coop [2026-09-28] storm darkness: the display-referred gain rides u_HzmParams.x (0 = none, every
			// other user of that spare vec4 sets and clears its own)
			{
				// .x storm darkness (0 = none), .y the fire tone (HZM smoke&fire, 0 = off); cleared after
				vec4_t hp;
				// .w > 0: the disc-map linear path, carrying the display gamma the hardware ramp will apply (fl-linear-eng)
				VectorSet4(hp, R_HZM_Storm()->active ? 1.0f - R_HZM_Storm()->gain : 0.0f, RB_HZM_FireToneGain(), RB_HZM_FireToneLdr(),
					RB_HZMDiscLinear() ? (glConfig.deviceSupportsGamma && r_gamma->value > 0.0f ? r_gamma->value : 1.0f) : 0.0f);
				if (hp[3] > 0.0f) {
					// HZM fl-linear-eng [.107] the linear branch reads u_Color.x only: 1 = the disc ramp is bound
					VectorSet4(grade, RB_HZMDiscRampBind() ? 1.0f : 0.0f, 0.0f, 0.0f, 0.0f);
				}
				FBO_SetHzmParams(hp);
				FBO_Blit(hdrFbo, hdrBox, NULL, ldrFbo, ldrBox, &tr.tonemapHzmShader, grade, 0);
				FBO_SetHzmParams(NULL);
				return;
			}
		}
	}

	// HZM coop [2026-09-28] storm darkness on the Hable path: a gain on u_Color, applied AFTER the auto-exposure
	// measurement (which reads the HDR buffer), so adaptation cannot undo it - an exposure bias by construction
	color[0] *= R_HZM_StormExposure(1);
	color[1] *= R_HZM_StormExposure(1);
	color[2] *= R_HZM_StormExposure(1);

	if (autoExposure)
		GL_BindToTMU(tr.calcLevelsImage,  TB_LEVELSMAP);
	else
		GL_BindToTMU(tr.fixedLevelsImage, TB_LEVELSMAP);

	// HZM gl2 volumetric clouds: the same dither on the Hable path (see the grade path above)
	if (RB_HZM_CloudsToneDither(&tr.tonemapShader) && ldrFbo == tr.screenScratchFbo)
		ldrFbo = tr.globalFogFbo;

	{
		vec4_t hp;
		VectorSet4(hp, 0.0f, RB_HZM_FireToneGain(), RB_HZM_FireToneLdr(), 0.0f);   // HZM smoke&fire fire tone
		FBO_SetHzmParams(hp);
		FBO_Blit(hdrFbo, hdrBox, NULL, ldrFbo, ldrBox, &tr.tonemapShader, color, 0);
		FBO_SetHzmParams(NULL);
	}
}

/*
=============
RB_GlobalFog

HZM gl2 re-port: MOHAA GLOBAL farplane distance fog as a screen-space depth pass. gl2's GLSL
pipeline only fogs Q3 fog-BRUSH volumes; the global atmospheric distance fog (viewParms.farplane_*)
was never applied. Mixes the scene toward farplane_color by linear eye-distance, mirroring gl1's
fixed-function GL_FOG_LINEAR (START = farplane_bias, END = farplane_distance). src and dst must differ.

v2 (fog-parity pass). Three changes from the first port, all of them "gl2's fog is thinner
than gl1's" candidates:

 1. The eye distance is reconstructed from the PROJECTION MATRIX ACTUALLY USED to rasterise
    the world (latched in RB_SetupGlobalFog), not from r_znear + backEnd.viewParms.zFar. The
    old form assumed the projection's near plane is r_znear (further clamped to >= 1) and its
    far plane is the zFar carried by the RC_POSTPROCESS command's copy of tr.viewParms. Any
    mismatch scales the whole distance curve, and the fog fraction with it.
 2. Everything is driven off rb_globalFog, latched from the MAIN world view, so a portal /
    sky-portal / shadow sub-view can never supply the parameters.
 3. dstFbo must not have tr.renderDepthImage attached - see tr.globalFogFbo in tr_fbo.c.
    Sampling a depth image that is attached to the bound draw framebuffer is a rendering
    feedback loop and the fetch is undefined.
=============
*/
void RB_GlobalFog(FBO_t *srcFbo, ivec4_t srcBox, FBO_t *dstFbo, ivec4_t dstBox)
{
	vec4_t viewInfo, fogColor, fogDist, fogDepth;
	float  ooRange;

	if (!rb_globalFog.active)
		return;

	ooRange = 1.0f / (rb_globalFog.end - rb_globalFog.start);

	// (projMat[10], projMat[14], fog-the-sky, debug mode)
	VectorSet4(viewInfo,
		rb_globalFog.projMat10,
		rb_globalFog.projMat14,
		(r_globalFogSky && !r_globalFogSky->integer) ? 0.0f : 1.0f,
		r_globalFogDebug ? (float)r_globalFogDebug->integer : 0.0f);

	VectorSet4(fogColor, rb_globalFog.color[0], rb_globalFog.color[1], rb_globalFog.color[2], 1.0f);

	// (start, end, 1/(end-start), overall fraction scale)
	VectorSet4(fogDist, rb_globalFog.start, rb_globalFog.end, ooRange,
		r_globalFogScale ? r_globalFogScale->value : 1.0f);

	// (1/projMat[0], 1/projMat[5], radial-distance toggle, unused)
	VectorSet4(fogDepth,
		(rb_globalFog.projMat0 != 0.0f) ? (1.0f / rb_globalFog.projMat0) : 0.0f,
		(rb_globalFog.projMat5 != 0.0f) ? (1.0f / rb_globalFog.projMat5) : 0.0f,
		(r_globalFogRadial && r_globalFogRadial->integer) ? 1.0f : 0.0f,
		(r_hzmFogCap && r_hzmFogCap->value > 0.0f && r_hzmFogCap->value < 1.0f) ? r_hzmFogCap->value : 1.0f);

	if (r_globalFogDebug && r_globalFogDebug->integer == 1)
	{
		static int nextLog = 0;
		int now = ri.Milliseconds();

		if (now >= nextLog)
		{
			float centerDepth = -1.0f, centerDist = -1.0f;
			FBO_t *oldFbo = glState.currentFBO;

			// read the raw window depth at the centre of the view so the log shows the
			// value the shader is actually reconstructing from
			FBO_Bind(srcFbo);
			qglReadPixels(srcBox[0] + srcBox[2] / 2, srcBox[1] + srcBox[3] / 2, 1, 1,
				GL_DEPTH_COMPONENT, GL_FLOAT, &centerDepth);
			FBO_Bind(oldFbo);

			{
				float denom = rb_globalFog.projMat10 + (2.0f * centerDepth - 1.0f);
				if (denom > -1e-6f)
					denom = -1e-6f;
				centerDist = rb_globalFog.projMat14 / denom;
			}

			ri.Printf(PRINT_ALL,
				"^~^~^ GLOBALFOG start=%.1f end=%.1f color=%.3f %.3f %.3f "
				"projZNear=%.3f projZFar=%.1f vpZFar=%.1f r_znear=%.2f "
				"centerZw=%.6f centerDist=%.1f centerFrac=%.3f identityLight=%.3f\n",
				rb_globalFog.start, rb_globalFog.end,
				rb_globalFog.color[0], rb_globalFog.color[1], rb_globalFog.color[2],
				rb_globalFog.zNear, rb_globalFog.zFar,
				backEnd.viewParms.zFar, r_znear->value,
				centerDepth, centerDist,
				(centerDist - rb_globalFog.start) * ooRange,
				tr.identityLight);

			nextLog = now + 1000;
		}
	}

	// scene colour arrives on TB_COLORMAP via FBO_Blit(src); depth goes on TB_LEVELSMAP.
	// GLSL_SetUniform* upload straight to the program object (qglProgramUniform*EXT), so
	// setting them before FBO_Blit's internal bind is fine.
	GL_BindToTMU(R_MsaaDepthMinMaxOr(tr.renderDepthImage), TB_LEVELSMAP);   // HZM MSAA P2b: (min, max) when resolved
	GLSL_SetUniformVec4(&tr.globalFogShader, UNIFORM_VIEWINFO,     viewInfo);
	GLSL_SetUniformVec4(&tr.globalFogShader, UNIFORM_FOGCOLORMASK, fogColor);
	GLSL_SetUniformVec4(&tr.globalFogShader, UNIFORM_FOGDISTANCE,  fogDist);
	GLSL_SetUniformVec4(&tr.globalFogShader, UNIFORM_FOGDEPTH,     fogDepth);

	FBO_Blit(srcFbo, srcBox, NULL, dstFbo, dstBox, &tr.globalFogShader, fogColor, 0);
}

// ===================================================================== HZM smoke&fire CHAR LIGHT (6c stage 4)
// A burnt-out fire leaves a char spot (cgame: an emitter `dlight` with an all-negative colour, coop_fs_charlt.tik). The
// front end collects them instead of lighting with a negative colour (round 55: that whitened a pine trunk and drew a
// rainbow streak); the main world view latches the frame's list; the backend multiplies the HDR scene by
// 1 - strength x smoothstep falloff around each spot, from the depth buffer, before fog / bloom / tone. Only darkens.
// Everything opaque near the spot - ground, walls, crates, hay, wrecks, bodies - reads soot-dark; sky never.
// r_hzmCharLight 0 = off, r_hzmCharGain scales the strength. One full-screen MULTIPLY pass (GL_DST_COLOR GL_ZERO) of
// the global-fog program per spot, straight into the HDR scene.
#define HZM_CHAR_MAX 8
typedef struct { vec3_t org; float radius, strength; } hzmCharSpot_t;
static hzmCharSpot_t s_charFront[HZM_CHAR_MAX], s_charLatched[HZM_CHAR_MAX];
static int s_charFrontN, s_charLatchedN;
static float s_charView[16];
static qboolean s_charViewValid;

void R_HZM_CharAdd( const vec3_t org, float radius, float strength )
{
	if ( s_charFrontN >= HZM_CHAR_MAX || radius <= 0.0f || strength <= 0.0f )
		return;
	VectorCopy( org, s_charFront[s_charFrontN].org );
	s_charFront[s_charFrontN].radius = radius;
	s_charFront[s_charFrontN].strength = strength > 1.0f ? 1.0f : strength;
	s_charFrontN++;
}

void R_HZM_CharLatchScene( const refdef_t *fd )
{
	if ( fd->rdflags & RDF_NOWORLDMODEL )
		return;
	memcpy( s_charLatched, s_charFront, sizeof( s_charFront ) );
	s_charLatchedN = s_charFrontN;
	s_charFrontN = 0;
}

void RB_HZM_CharLatchView( const float *modelMatrix )
{
	memcpy( s_charView, modelMatrix, sizeof( s_charView ) );
	s_charViewValid = qtrue;
}

void RB_HZM_CharPass( FBO_t *srcFbo, ivec4_t srcBox )
{
	static cvar_t *r_hzmCharLight = NULL, *r_hzmCharGain = NULL;
	vec4_t viewInfo, spot, str, depth;
	int i, k;

	if ( !r_hzmCharLight ) {
		r_hzmCharLight = ri.Cvar_Get( "r_hzmCharLight", "1", CVAR_ARCHIVE );
		r_hzmCharGain = ri.Cvar_Get( "r_hzmCharGain", "1", CVAR_ARCHIVE );
	}
	if ( !r_hzmCharLight->integer || s_charLatchedN <= 0 || !srcFbo || !s_charViewValid
		|| !rb_viewProj.valid || !tr.globalFogShader.program ) {
		return;
	}
	VectorSet4( viewInfo, rb_viewProj.projMat10, rb_viewProj.projMat14, 1.0f, -1.0f );
	VectorSet4( depth, rb_viewProj.projMat0 != 0.0f ? 1.0f / rb_viewProj.projMat0 : 0.0f,
		rb_viewProj.projMat5 != 0.0f ? 1.0f / rb_viewProj.projMat5 : 0.0f, 0.0f, 1.0f );
	// [round 63] no stacking: spots closer than 0.8 radius MERGE into one (centre averaged, radius grown to cover, the
	// strongest strength) - six overlapping spots on the m5l2b verge multiplied into one near-black field (it60)
	{
		hzmCharSpot_t c[HZM_CHAR_MAX];
		int n = 0, j, merged;
		for ( i = 0; i < s_charLatchedN; i++ ) {
			const hzmCharSpot_t *q = &s_charLatched[i];
			merged = 0;
			for ( j = 0; j < n && !merged; j++ ) {
				vec3_t d;
				float l;
				VectorSubtract( q->org, c[j].org, d );
				l = VectorLength( d );
				if ( l < 0.8f * ( c[j].radius > q->radius ? c[j].radius : q->radius ) ) {
					VectorMA( c[j].org, 0.5f, d, c[j].org );
					c[j].radius = ( c[j].radius > q->radius ? c[j].radius : q->radius ) + 0.5f * l;
					if ( c[j].radius > 1.6f * q->radius )
						c[j].radius = 1.6f * q->radius;
					if ( q->strength > c[j].strength )
						c[j].strength = q->strength;
					merged = 1;
				}
			}
			if ( !merged )
				c[n++] = *q;
		}
		memcpy( s_charLatched, c, sizeof( c[0] ) * n );
		s_charLatchedN = n;
	}
	for ( i = 0; i < s_charLatchedN; i++ ) {
		const float *p = s_charLatched[i].org, *m = s_charView;
		for ( k = 0; k < 3; k++ ) {
			spot[k] = m[k] * p[0] + m[4 + k] * p[1] + m[8 + k] * p[2] + m[12 + k];
		}
		spot[3] = s_charLatched[i].radius;
		// .yzw = world up (0 0 1) in eye space: the view matrix's third column
		VectorSet4( str, s_charLatched[i].strength * r_hzmCharGain->value, m[8], m[9], m[10] );
		GL_BindToTMU( R_MsaaDepthMinMaxOr( tr.renderDepthImage ), TB_LEVELSMAP );
		GLSL_SetUniformVec4( &tr.globalFogShader, UNIFORM_VIEWINFO, viewInfo );
		GLSL_SetUniformVec4( &tr.globalFogShader, UNIFORM_FOGCOLORMASK, spot );
		GLSL_SetUniformVec4( &tr.globalFogShader, UNIFORM_FOGDISTANCE, str );
		GLSL_SetUniformVec4( &tr.globalFogShader, UNIFORM_FOGDEPTH, depth );
		FBO_BlitFromTexture( tr.whiteImage, NULL, NULL, srcFbo, srcBox, &tr.globalFogShader, NULL,
			GLS_SRCBLEND_DST_COLOR | GLS_DSTBLEND_ZERO );
	}
	backEnd.msaaLinearValid = qfalse;
}

/*
=============
RB_BokehBlur


Blurs a part of one framebuffer to another.

Framebuffers can be identical. 
=============
*/
void RB_BokehBlur(FBO_t *src, ivec4_t srcBox, FBO_t *dst, ivec4_t dstBox, float blur)
{
//	ivec4_t srcBox, dstBox;
	vec4_t color;
	
	blur *= 10.0f;

	if (blur < 0.004f)
		return;

	if (glRefConfig.framebufferObject)
	{
		// bokeh blur
		if (blur > 0.0f)
		{
			ivec4_t quarterBox;

			quarterBox[0] = 0;
			quarterBox[1] = tr.quarterFbo[0]->height;
			quarterBox[2] = tr.quarterFbo[0]->width;
			quarterBox[3] = -tr.quarterFbo[0]->height;

			// create a quarter texture
			//FBO_Blit(NULL, NULL, NULL, tr.quarterFbo[0], NULL, NULL, NULL, 0);
			FBO_FastBlit(src, srcBox, tr.quarterFbo[0], quarterBox, GL_COLOR_BUFFER_BIT, GL_LINEAR);
		}

#ifndef HQ_BLUR
		if (blur > 1.0f)
		{
			// create a 1/16th texture
			//FBO_Blit(tr.quarterFbo[0], NULL, NULL, tr.textureScratchFbo[0], NULL, NULL, NULL, 0);
			FBO_FastBlit(tr.quarterFbo[0], NULL, tr.textureScratchFbo[0], NULL, GL_COLOR_BUFFER_BIT, GL_LINEAR);
		}
#endif

		if (blur > 0.0f && blur <= 1.0f)
		{
			// Crossfade original with quarter texture
			VectorSet4(color, 1, 1, 1, blur);

			FBO_Blit(tr.quarterFbo[0], NULL, NULL, dst, dstBox, NULL, color, GLS_SRCBLEND_SRC_ALPHA | GLS_DSTBLEND_ONE_MINUS_SRC_ALPHA);
		}
#ifndef HQ_BLUR
		// ok blur, but can see some pixelization
		else if (blur > 1.0f && blur <= 2.0f)
		{
			// crossfade quarter texture with 1/16th texture
			FBO_Blit(tr.quarterFbo[0], NULL, NULL, dst, dstBox, NULL, NULL, 0);

			VectorSet4(color, 1, 1, 1, blur - 1.0f);

			FBO_Blit(tr.textureScratchFbo[0], NULL, NULL, dst, dstBox, NULL, color, GLS_SRCBLEND_SRC_ALPHA | GLS_DSTBLEND_ONE_MINUS_SRC_ALPHA);
		}
		else if (blur > 2.0f)
		{
			// blur 1/16th texture then replace
			int i;

			for (i = 0; i < 2; i++)
			{
				vec2_t blurTexScale;
				float subblur;

				subblur = ((blur - 2.0f) / 2.0f) / 3.0f * (float)(i + 1);

				blurTexScale[0] =
				blurTexScale[1] = subblur;

				color[0] =
				color[1] =
				color[2] = 0.5f;
				color[3] = 1.0f;

				if (i != 0)
					FBO_Blit(tr.textureScratchFbo[0], NULL, blurTexScale, tr.textureScratchFbo[1], NULL, &tr.bokehShader, color, GLS_SRCBLEND_ONE | GLS_DSTBLEND_ONE);
				else
					FBO_Blit(tr.textureScratchFbo[0], NULL, blurTexScale, tr.textureScratchFbo[1], NULL, &tr.bokehShader, color, 0);
			}

			FBO_Blit(tr.textureScratchFbo[1], NULL, NULL, dst, dstBox, NULL, NULL, 0);
		}
#else // higher quality blur, but slower
		else if (blur > 1.0f)
		{
			// blur quarter texture then replace
			int i;

			src = tr.quarterFbo[0];
			dst = tr.quarterFbo[1];

			VectorSet4(color, 0.5f, 0.5f, 0.5f, 1);

			for (i = 0; i < 2; i++)
			{
				vec2_t blurTexScale;
				float subblur;

				subblur = (blur - 1.0f) / 2.0f * (float)(i + 1);

				blurTexScale[0] =
				blurTexScale[1] = subblur;

				color[0] =
				color[1] =
				color[2] = 1.0f;
				if (i != 0)
					color[3] = 1.0f;
				else
					color[3] = 0.5f;

				FBO_Blit(tr.quarterFbo[0], NULL, blurTexScale, tr.quarterFbo[1], NULL, &tr.bokehShader, color, GLS_SRCBLEND_SRC_ALPHA | GLS_DSTBLEND_ONE_MINUS_SRC_ALPHA);
			}

			FBO_Blit(tr.quarterFbo[1], NULL, NULL, dst, dstBox, NULL, NULL, 0);
		}
#endif
	}
}


static void RB_RadialBlur(FBO_t *srcFbo, FBO_t *dstFbo, int passes, float stretch, float x, float y, float w, float h, float xcenter, float ycenter, float alpha)
{
	ivec4_t srcBox, dstBox;
	int srcWidth, srcHeight;
	vec4_t color;
	const float inc = 1.f / passes;
	const float mul = powf(stretch, inc);
	float scale;

	alpha *= inc;
	VectorSet4(color, alpha, alpha, alpha, 1.0f);

	srcWidth  = srcFbo ? srcFbo->width  : glConfig.vidWidth;
	srcHeight = srcFbo ? srcFbo->height : glConfig.vidHeight;

	VectorSet4(srcBox, 0, 0, srcWidth, srcHeight);

	VectorSet4(dstBox, x, y, w, h);
	FBO_Blit(srcFbo, srcBox, NULL, dstFbo, dstBox, NULL, color, 0);

	--passes;
	scale = mul;
	while (passes > 0)
	{
		float iscale = 1.f / scale;
		float s0 = xcenter * (1.f - iscale);
		float t0 = (1.0f - ycenter) * (1.f - iscale);

		srcBox[0] = s0 * srcWidth;
		srcBox[1] = t0 * srcHeight;
		srcBox[2] = iscale * srcWidth;
		srcBox[3] = iscale * srcHeight;
			
		FBO_Blit(srcFbo, srcBox, NULL, dstFbo, dstBox, NULL, color, GLS_SRCBLEND_ONE | GLS_DSTBLEND_ONE );

		scale *= mul;
		--passes;
	}
}


static qboolean RB_UpdateSunFlareVis(void)
{
	GLuint sampleCount = 0;
	if (!glRefConfig.occlusionQuery)
		return qtrue;

	tr.sunFlareQueryIndex ^= 1;
	if (!tr.sunFlareQueryActive[tr.sunFlareQueryIndex])
		return qtrue;

	/* debug code */
	if (0)
	{
		int iter;
		for (iter=0 ; ; ++iter)
		{
			GLint available = 0;
			qglGetQueryObjectiv(tr.sunFlareQuery[tr.sunFlareQueryIndex], GL_QUERY_RESULT_AVAILABLE, &available);
			if (available)
				break;
		}

		ri.Printf(PRINT_DEVELOPER, "Waited %d iterations\n", iter);
	}
	
	// Note: On desktop OpenGL this is a sample count (glRefConfig.occlusionQueryTarget == GL_SAMPLES_PASSED)
	// but on OpenGL ES this is a boolean (glRefConfig.occlusionQueryTarget == GL_ANY_SAMPLES_PASSED)
	qglGetQueryObjectuiv(tr.sunFlareQuery[tr.sunFlareQueryIndex], GL_QUERY_RESULT, &sampleCount);
	return sampleCount > 0;
}

void RB_SunRays(FBO_t *srcFbo, ivec4_t srcBox, FBO_t *dstFbo, ivec4_t dstBox)
{
	vec4_t color;
	float dot;
	const float cutoff = 0.25f;
	qboolean colorize = qtrue;
	float sunRayScale = 1.0f;

//	float w, h, w2, h2;
	mat4_t mvp;
	vec4_t pos, hpos;

	dot = DotProduct(tr.sunDirection, backEnd.viewParms.or.axis[0]);
	if (dot < cutoff)
		return;

	// HZM fix: many MOHAA night maps still carry a worldspawn sundirection/suncolor purely to
	// tint ambient/sphere lighting toward moonlight (e.g. m1l1 ships suncolor "10 15 30" - a
	// near-black value, nothing like an actual visible sun). The sun bridge (bug-1154) correctly
	// treats that as "a sun exists" for lighting purposes, but this ray effect only ever checked
	// VIEW DIRECTION, never the light's actual brightness, so a near-black "sun" still drew full-
	// intensity god ray shafts across a starry night sky. Scale ray strength by how bright the
	// sun light actually is instead of an on/off gate, so real dusk/dawn sun keeps a soft falloff
	// rather than popping, and drop the pass entirely once it would be invisible anyway.
	{
		float sunLum = 0.299f * tr.sunLight[0] + 0.587f * tr.sunLight[1] + 0.114f * tr.sunLight[2];
		// m1l1's night-map moonlight tint (suncolor "10 15 30") luminances to ~15 - well under a
		// real dawn/dusk/daylight sun (raw worldspawn suncolor values are typically 150-255-ish
		// on at least one channel). 48 draws the line comfortably above moonlight-tier data.
		if (sunLum < 48.0f)
			return;
		sunRayScale = sunLum / 128.0f;
		if (sunRayScale > 1.0f)
			sunRayScale = 1.0f;
	}

	if (!RB_UpdateSunFlareVis())
		return;

	// From RB_DrawSun()
	{
		float dist;
		mat4_t trans, model;

		Mat4Translation( backEnd.viewParms.or.origin, trans );
		Mat4Multiply( backEnd.viewParms.world.modelMatrix, trans, model );
		Mat4Multiply(backEnd.viewParms.projectionMatrix, model, mvp);

		dist = backEnd.viewParms.zFar / 1.75;		// div sqrt(3)

		VectorScale( tr.sunDirection, dist, pos );
	}

	// project sun point
	//Mat4Multiply(backEnd.viewParms.projectionMatrix, backEnd.viewParms.world.modelMatrix, mvp);
	Mat4Transform(mvp, pos, hpos);

	// transform to UV coords
	hpos[3] = 0.5f / hpos[3];

	pos[0] = 0.5f + hpos[0] * hpos[3];
	pos[1] = 0.5f + hpos[1] * hpos[3];

	// initialize quarter buffers
	{
		float mul = sunRayScale;
		ivec4_t rayBox, quarterBox;
		int srcWidth  = srcFbo ? srcFbo->width  : glConfig.vidWidth;
		int srcHeight = srcFbo ? srcFbo->height : glConfig.vidHeight;

		VectorSet4(color, mul, mul, mul, 1);

		rayBox[0] = srcBox[0] * tr.sunRaysFbo->width  / srcWidth;
		rayBox[1] = srcBox[1] * tr.sunRaysFbo->height / srcHeight;
		rayBox[2] = srcBox[2] * tr.sunRaysFbo->width  / srcWidth;
		rayBox[3] = srcBox[3] * tr.sunRaysFbo->height / srcHeight;

		quarterBox[0] = 0;
		quarterBox[1] = tr.quarterFbo[0]->height;
		quarterBox[2] = tr.quarterFbo[0]->width;
		quarterBox[3] = -tr.quarterFbo[0]->height;

		// first, downsample the framebuffer
		if (colorize)
		{
			FBO_FastBlit(srcFbo, srcBox, tr.quarterFbo[0], quarterBox, GL_COLOR_BUFFER_BIT, GL_LINEAR);
			FBO_Blit(tr.sunRaysFbo, rayBox, NULL, tr.quarterFbo[0], quarterBox, NULL, color, GLS_SRCBLEND_DST_COLOR | GLS_DSTBLEND_ZERO);
		}
		else
		{
			FBO_FastBlit(tr.sunRaysFbo, rayBox, tr.quarterFbo[0], quarterBox, GL_COLOR_BUFFER_BIT, GL_LINEAR);
		}
	}

	// radial blur passes, ping-ponging between the two quarter-size buffers
	{
		const float stretch_add = 2.f/3.f;
		float stretch = 1.f + stretch_add;
		int i;
		for (i=0; i<2; ++i)
		{
			RB_RadialBlur(tr.quarterFbo[i&1], tr.quarterFbo[(~i) & 1], 5, stretch, 0.f, 0.f, tr.quarterFbo[0]->width, tr.quarterFbo[0]->height, pos[0], pos[1], 1.125f);
			stretch += stretch_add;
		}
	}
	
	// add result back on top of the main buffer
	{
		float mul = 1.f;

		VectorSet4(color, mul, mul, mul, 1);

		FBO_Blit(tr.quarterFbo[0], NULL, NULL, dstFbo, dstBox, NULL, color, GLS_SRCBLEND_ONE | GLS_DSTBLEND_ONE);
	}
}

static void RB_BlurAxis(FBO_t *srcFbo, FBO_t *dstFbo, float strength, qboolean horizontal)
{
	float dx, dy;
	float xmul, ymul;
	float weights[3] = {
		0.227027027f,
		0.316216216f,
		0.070270270f,
	};
	float offsets[3] = {
		0.f,
		1.3846153846f,
		3.2307692308f,
	};

	xmul = horizontal;
	ymul = 1.f - xmul;

	xmul *= strength;
	ymul *= strength;

	{
		ivec4_t srcBox, dstBox;
		vec4_t color;

		VectorSet4(color, weights[0], weights[0], weights[0], 1.0f);
		VectorSet4(srcBox, 0, 0, srcFbo->width, srcFbo->height);
		VectorSet4(dstBox, 0, 0, dstFbo->width, dstFbo->height);
		FBO_Blit(srcFbo, srcBox, NULL, dstFbo, dstBox, NULL, color, 0);

		VectorSet4(color, weights[1], weights[1], weights[1], 1.0f);
		dx = offsets[1] * xmul;
		dy = offsets[1] * ymul;
		VectorSet4(srcBox, dx, dy, srcFbo->width, srcFbo->height);
		FBO_Blit(srcFbo, srcBox, NULL, dstFbo, dstBox, NULL, color, GLS_SRCBLEND_ONE | GLS_DSTBLEND_ONE);
		VectorSet4(srcBox, -dx, -dy, srcFbo->width, srcFbo->height);
		FBO_Blit(srcFbo, srcBox, NULL, dstFbo, dstBox, NULL, color, GLS_SRCBLEND_ONE | GLS_DSTBLEND_ONE);

		VectorSet4(color, weights[2], weights[2], weights[2], 1.0f);
		dx = offsets[2] * xmul;
		dy = offsets[2] * ymul;
		VectorSet4(srcBox, dx, dy, srcFbo->width, srcFbo->height);
		FBO_Blit(srcFbo, srcBox, NULL, dstFbo, dstBox, NULL, color, GLS_SRCBLEND_ONE | GLS_DSTBLEND_ONE);
		VectorSet4(srcBox, -dx, -dy, srcFbo->width, srcFbo->height);
		FBO_Blit(srcFbo, srcBox, NULL, dstFbo, dstBox, NULL, color, GLS_SRCBLEND_ONE | GLS_DSTBLEND_ONE);
	}
}

static void RB_HBlur(FBO_t *srcFbo, FBO_t *dstFbo, float strength)
{
	RB_BlurAxis(srcFbo, dstFbo, strength, qtrue);
}

static void RB_VBlur(FBO_t *srcFbo, FBO_t *dstFbo, float strength)
{
	RB_BlurAxis(srcFbo, dstFbo, strength, qfalse);
}

void RB_GaussianBlur(FBO_t *srcFbo, FBO_t *dstFbo, float blur)
{
	//float mul = 1.f;
	float factor = Com_Clamp(0.f, 1.f, blur);

	if (factor <= 0.f)
		return;

	{
		ivec4_t srcBox, dstBox;
		vec4_t color;

		VectorSet4(color, 1, 1, 1, 1);

		// first, downsample the framebuffer
		FBO_FastBlit(srcFbo, NULL, tr.quarterFbo[0], NULL, GL_COLOR_BUFFER_BIT, GL_LINEAR);
		FBO_FastBlit(tr.quarterFbo[0], NULL, tr.textureScratchFbo[0], NULL, GL_COLOR_BUFFER_BIT, GL_LINEAR);

		// set the alpha channel
		qglColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_TRUE);
		FBO_BlitFromTexture(tr.whiteImage, NULL, NULL, tr.textureScratchFbo[0], NULL, NULL, color, GLS_DEPTHTEST_DISABLE);
		qglColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);

		// blur the tiny buffer horizontally and vertically
		RB_HBlur(tr.textureScratchFbo[0], tr.textureScratchFbo[1], factor);
		RB_VBlur(tr.textureScratchFbo[1], tr.textureScratchFbo[0], factor);

		// finally, merge back to framebuffer
		VectorSet4(srcBox, 0, 0, tr.textureScratchFbo[0]->width, tr.textureScratchFbo[0]->height);
		VectorSet4(dstBox, 0, 0, glConfig.vidWidth,              glConfig.vidHeight);
		color[3] = factor;
		FBO_Blit(tr.textureScratchFbo[0], srcBox, NULL, dstFbo, dstBox, NULL, color, GLS_SRCBLEND_SRC_ALPHA | GLS_DSTBLEND_ONE_MINUS_SRC_ALPHA);
	}
}

/*
=============================================================================================================================
HZM smoke&fire [2026-11-29] FIRE MASK - fire and flame sprites kept out of bloom and FXAA (bug-11705)

Round 23 of the fire-smooth work (docs/proposals/smokefire_2026-11-24/PLAN.md 6c) measured the post chain as the thing
that softens every additive flame: the flames are the brightest pixels on screen, so the bloom haloes every tongue, and
FXAA smears the fine detail inside it (crispness 0.39 with both, 0.72 without, xemu 0.77).

Design (a mask, not a second pass after post): a shader marked `qer_hzmFireMask` draws as before - same sort position,
same fog, same tone curve, same occlusion by smoke in front of it. While the sprite list draws, the scene FBO writes
COLOR0 and an R8 COLOR1 in the same pass (MRT, generic_fp out_Mask = colour x u_HzmParams.x: 1 for a fire stage,
0 for any other sprite), so the mask has the scene's own samples and depth and costs no extra draw.
At the head of the post chain the mask is resolved to a single-sample image; then
  * the bloom bright pass weighs its input by (1 - mask): everything but the fire blooms exactly as before;
  * FXAA returns the untouched source pixel where the mask is set;
  * r_hzmFireGlow > 0 adds a separate glow from the fire pixels only (default 0: xemu shows no halo).
Drawing the fire after the post chain instead was rejected: it loses the fog, the tone curve's exposure and the
smoke-in-front ordering, all of which the mask keeps for free.

Nothing changes where no `qer_hzmFireMask` shader drew in the view: no mask clear, no resolve, and both passes get
u_HzmParams.x = 0, which is the unchanged shader path. r_hzmFireMask 0 after a run with it on: the attachment stays
allocated until the next vid_restart and is never drawn or read. The legacy MSAA path (renderbuffer scene) is not
covered: the mask stays off there, with one line.

Cvars: r_hzmFireMask 1 (ARCHIVE; read at FBO_Init to allocate, live to use), r_hzmFireMaskGain 4 (mask R x gain,
clamped to 1 = full weight), r_hzmFireGlow 0 (intensity of the fire-only glow), r_hzmFireGlowBlur 1 (0 = no blur:
a tight glow from the half-res bright pass alone).
=============================================================================================================================
*/

FBO_t    *FBO_Create(const char *name, int width, int height);   // tr_fbo.c defines these without a header prototype (as tr_msaa.c declares them)
qboolean  R_CheckFBO(const FBO_t *fbo);

#ifndef GL_R8
#define GL_R8 0x8229
#endif

static struct {
	cvar_t   *enable, *gain, *glow, *glowBlur;
	image_t  *ssImage;      // the single-sample mask bloom / FXAA read (TB_DELUXEMAP)
	image_t  *msImage;      // its multisample twin when the scene is multisampled (new MSAA path)
	FBO_t    *sceneFbo;     // the scene FBO the mask is COLOR1 of
	FBO_t    *ssFbo;        // ssImage as COLOR0: the resolve target
	qboolean  needClear;    // a new world view began in sceneFbo: clear the mask when its sprite list starts
	qboolean  inList;       // the sprite list is drawing into COLOR0 + COLOR1 right now
	qboolean  drawn;        // a fire stage drew in this view
	qboolean  ready;        // resolved for this post chain
} s_fm;

static void R_HZM_FireMaskCvars(void)
{
	if (s_fm.enable)
		return;
	s_fm.enable   = ri.Cvar_Get("r_hzmFireMask",     "1", CVAR_ARCHIVE);
	s_fm.gain     = ri.Cvar_Get("r_hzmFireMaskGain", "4", 0);
	s_fm.glow     = ri.Cvar_Get("r_hzmFireGlow",     "0", 0);
	s_fm.glowBlur = ri.Cvar_Get("r_hzmFireGlowBlur", "1", 0);
}

void R_HZM_FireMaskInit(void)
{
	FBO_t   *scene = tr.sceneFbo;
	int      w, h;
	qboolean ms;

	R_HZM_FireMaskCvars();
	// every pointer from the previous init died with FBO_Shutdown / R_DeleteTextures
	s_fm.ssImage = s_fm.msImage = NULL;
	s_fm.sceneFbo = s_fm.ssFbo = NULL;
	s_fm.needClear = qtrue;
	s_fm.inList = s_fm.drawn = s_fm.ready = qfalse;

	if (!s_fm.enable->integer || !scene || !tr.renderImage || !glRefConfig.framebufferObject || !glRefConfig.framebufferBlit
	    || !qglDrawBuffers || !qglBindFragDataLocation || qglesMajorVersion >= 1
	    || !(glRefConfig.glslMajorVersion > 1 || (glRefConfig.glslMajorVersion == 1 && glRefConfig.glslMinorVersion >= 30)))
		return;   // generic_fp writes out_Mask on desktop GLSL 1.30+ only; elsewhere COLOR1 would take undefined values

	ms = (qboolean)(tr.msaaSceneFbo && scene == tr.msaaSceneFbo && tr.msaaSamples >= 2);
	if (!ms && tr.msaaResolveFbo)
	{
		ri.Printf(PRINT_ALL, "^~^~^ FIREMASK off: legacy MSAA scene (renderbuffers) is not covered\n");
		return;
	}
	if (tr.numFBOs >= MAX_FBOS - 1)
	{
		ri.Printf(PRINT_ALL, "^~^~^ FIREMASK off: no FBO slot (%d of %d)\n", tr.numFBOs, MAX_FBOS);
		return;
	}

	w = tr.renderImage->width;
	h = tr.renderImage->height;

	s_fm.ssImage = R_CreateImage("*hzmFireMask", NULL, w, h, IMGTYPE_COLORALPHA, IMGFLAG_NO_COMPRESSION | IMGFLAG_CLAMPTOEDGE, GL_R8);
	s_fm.ssFbo = FBO_Create("_hzmFireMask", w, h);
	FBO_AttachImage(s_fm.ssFbo, s_fm.ssImage, GL_COLOR_ATTACHMENT0, 0);
	if (!R_CheckFBO(s_fm.ssFbo))
	{
		ri.Printf(PRINT_ALL, "^~^~^ FIREMASK off: the single-sample mask FBO is incomplete\n");
		s_fm.ssFbo = NULL;
		return;
	}

	if (ms)
	{
		GLint prev = 0;

		s_fm.msImage = R_CreateImageMS("*hzmFireMaskMS", w, h, GL_R8);
		qglGetIntegerv(GL_TEXTURE_BINDING_2D_MULTISAMPLE, &prev);
		qglBindTexture(GL_TEXTURE_2D_MULTISAMPLE, s_fm.msImage->texnum);
		qglTexImage2DMultisample(GL_TEXTURE_2D_MULTISAMPLE, tr.msaaSamples, GL_R8, w, h, GL_TRUE);
		qglBindTexture(GL_TEXTURE_2D_MULTISAMPLE, (GLuint)prev);
		FBO_AttachImage(scene, s_fm.msImage, GL_COLOR_ATTACHMENT1, 0);
	}
	else
	{
		FBO_AttachImage(scene, s_fm.ssImage, GL_COLOR_ATTACHMENT1, 0);
	}

	if (!R_CheckFBO(scene))
	{
		// put the scene target back exactly as it was
		qglNamedFramebufferTexture2DEXT(scene->frameBuffer, GL_COLOR_ATTACHMENT1, ms ? GL_TEXTURE_2D_MULTISAMPLE : GL_TEXTURE_2D, 0, 0);
		R_CheckFBO(scene);
		ri.Printf(PRINT_ALL, "^~^~^ FIREMASK off: the scene FBO is incomplete with the mask attached\n");
		s_fm.ssFbo = NULL;
		return;
	}

	s_fm.sceneFbo = scene;
	ri.Printf(PRINT_ALL, "^~^~^ FIREMASK on %dx%d R8 samples=%d (%d FBOs)\n", w, h, ms ? tr.msaaSamples : 0, tr.numFBOs);
}

void RB_HZM_FireMaskBeginView(FBO_t *fbo)
{
	if (!s_fm.sceneFbo || fbo != s_fm.sceneFbo || (backEnd.refdef.rdflags & RDF_NOWORLDMODEL))
		return;
	s_fm.needClear = qtrue;
	s_fm.drawn = qfalse;
}

/*
[round 33] The sprite list draws COLOR0 + COLOR1 in ONE pass (MRT): the generic fragment shader writes out_Mask = its
colour x u_HzmParams.x, which RB_HZM_FireMaskUniform sets to 1 for a qer_hzmFireMask stage and 0 for any other sprite
(additive: + 0; alpha-blended smoke over a flame: mask x (1 - a)). Two draw-buffer changes per view. The first two
designs drew every fire batch a second time - switching glDrawBuffer on the scene FBO (re-validated per batch: a batch
per particle when the three tongue flipbooks alternate; 132 -> 72 fps on the close gable), then binding a mask FBO that
shared the scene depth (worse, 123 -> 43: the shared multisample depth lost its compression on every switch).
*/
void RB_HZM_FireMaskSprites(qboolean begin)
{
	static const GLenum two[2] = { GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1 };
	static const GLenum one[1] = { GL_COLOR_ATTACHMENT0 };

	if (!begin)
	{
		if (s_fm.inList)
		{
			if (glState.currentFBO != s_fm.sceneFbo)
				FBO_Bind(s_fm.sceneFbo);
			qglDrawBuffers(1, one);
			s_fm.inList = qfalse;
		}
		return;
	}

	if (!s_fm.sceneFbo || glState.currentFBO != s_fm.sceneFbo || !s_fm.enable->integer || s_fm.inList
	    || backEnd.depthFill || backEnd.projection2D || (backEnd.refdef.rdflags & RDF_NOWORLDMODEL))
		return;

	qglDrawBuffers(2, two);
	if (s_fm.needClear)
	{
		// glClearBufferfv (GL 3.0, not in the qgl table) clears draw buffer 1 alone and leaves the shared clear colour;
		// it honours the scissor (the view's own rectangle - all the post chain reads)
		typedef void (APIENTRY *hzmClearBufferfv_t)(GLenum buffer, GLint drawbuffer, const GLfloat *value);
		static hzmClearBufferfv_t clearBufferfv;
		static qboolean tried;
		static const GLfloat zero[4] = { 0.0f, 0.0f, 0.0f, 0.0f };

		if (!tried)
		{
			clearBufferfv = (hzmClearBufferfv_t)SDL_GL_GetProcAddress("glClearBufferfv");
			tried = qtrue;
		}
		if (!clearBufferfv)
		{
			qglDrawBuffers(1, one);
			return;   // no clear = no mask (never reached on a GL 3 context)
		}
		clearBufferfv(GL_COLOR, 1, zero);
		s_fm.needClear = qfalse;
	}
	s_fm.inList = qtrue;
}

void RB_HZM_FireMaskUniform(shaderProgram_t *sp, qboolean fire)
{
	vec4_t p;

	if (!s_fm.inList)
		return;
	VectorSet4(p, fire ? 1.0f : 0.0f, 0.0f, 0.0f, 0.0f);
	GLSL_SetUniformVec4(sp, UNIFORM_HZMPARAMS, p);
	if (fire)
		s_fm.drawn = qtrue;
}

qboolean RB_HZM_FireMaskResolve(void)
{
	s_fm.ready = qfalse;
	if (!s_fm.sceneFbo || !s_fm.drawn || !s_fm.enable->integer)
		return qfalse;

	if (s_fm.msImage)
	{
		int x = backEnd.viewParms.viewportX, y = backEnd.viewParms.viewportY;
		int x1 = x + backEnd.viewParms.viewportWidth, y1 = y + backEnd.viewParms.viewportHeight;

		qglScissor(x, y, x1 - x, y1 - y);
		GL_BindFramebuffer(GL_READ_FRAMEBUFFER, s_fm.sceneFbo->frameBuffer);
		GL_BindFramebuffer(GL_DRAW_FRAMEBUFFER, s_fm.ssFbo->frameBuffer);
		R_GfxReadBuffer(GL_COLOR_ATTACHMENT1);
		qglBlitFramebuffer(x, y, x1, y1, x, y, x1, y1, GL_COLOR_BUFFER_BIT, GL_NEAREST);
		R_GfxReadBuffer(GL_COLOR_ATTACHMENT0);   // read-buffer state is per FBO: the scene's back to its default
		GL_BindFramebuffer(GL_FRAMEBUFFER, 0);
		glState.currentFBO = NULL;
	}
	s_fm.ready = qtrue;
	return qtrue;
}

// [round 43] the tone pass: the fire-mask gain for u_HzmParams.y (0 = off) with the mask bound on TB_DELUXEMAP.
// r_hzmFireTone (flags 0): 1 = masked fire pixels keep their hue through the tone curve; 2 (default, round 45) = shown as the
// console showed additive fire (RB_HZM_FireToneLdr below); 0 = off
float RB_HZM_FireToneGain(void)
{
	static cvar_t *r_hzmFireTone = NULL;

	if (!r_hzmFireTone)
		r_hzmFireTone = ri.Cvar_Get("r_hzmFireTone", "2", 0);
	if (!r_hzmFireTone->integer || !s_fm.ready || !s_fm.ssImage || !s_fm.gain || s_fm.gain->value <= 0.0f)
		return 0.0f;
	GL_BindToTMU(s_fm.ssImage, TB_DELUXEMAP);
	return s_fm.gain->value;
}

// [round 45] r_hzmFireTone 2: masked fire pixels are shown as the console showed additive fire - the raw sum clamped per
// channel at r_hzmFireToneGain (no tone curve, no auto exposure). Returns that gain, 0 in mode 0 / 1.
float RB_HZM_FireToneLdr(void)
{
	static cvar_t *r_hzmFireTone = NULL, *r_hzmFireToneGain = NULL;

	if (!r_hzmFireTone)
	{
		r_hzmFireTone = ri.Cvar_Get("r_hzmFireTone", "2", 0);
		r_hzmFireToneGain = ri.Cvar_Get("r_hzmFireToneGain", "1.15", 0);
	}
	if (r_hzmFireTone->integer != 2 || r_hzmFireToneGain->value <= 0.0f)
		return 0.0f;
	return r_hzmFireToneGain->value;
}

// for one post pass: bind the mask and set u_HzmParams (x = gain, y = mode). x = 0 (the unchanged pass) when no fire
// drew. The caller restores the spare vec4 with FBO_SetHzmParams(saved).
static qboolean RB_HZM_FireMaskBindPass(float mode, vec4_t saved)
{
	vec4_t p;

	FBO_GetHzmParams(saved);
	VectorSet4(p, 0.0f, mode, 0.0f, 0.0f);
	if (s_fm.ready && s_fm.ssImage && s_fm.gain && s_fm.gain->value > 0.0f)
	{
		p[0] = s_fm.gain->value;
		GL_BindToTMU(s_fm.ssImage, TB_DELUXEMAP);
	}
	FBO_SetHzmParams(p);
	return (qboolean)(p[0] > 0.0f);
}

// the optional fire-only glow (r_hzmFireGlow > 0): the bloom chain once more on the fire pixels alone, through the same
// bright pass (same threshold / mode in thresh), at its own intensity; r_hzmFireGlowBlur 0 skips the blur (tight glow)
static void RB_HZM_FireGlow(FBO_t *srcFbo, ivec4_t srcBox, FBO_t *f0, FBO_t *f1, ivec4_t box, vec4_t thresh)
{
	vec4_t saved, color;
	vec2_t dir;

	if (!s_fm.ready || !s_fm.glow || s_fm.glow->value <= 0.0f)
		return;
	if (!RB_HZM_FireMaskBindPass(1.0f, saved))
	{
		FBO_SetHzmParams(saved);
		return;
	}
	GL_BindToTMU(tr.calcLevelsImage, TB_LEVELSMAP);
	FBO_Blit(R_MsaaLinearSource(srcFbo), srcBox, NULL, f0, box, &tr.bloomBrightShader, thresh, 0);
	FBO_SetHzmParams(saved);
	if (s_fm.glowBlur->integer)
	{
		VectorSet2(dir, 1.0f, 0.0f);
		FBO_Blit(f0, box, dir, f1, box, &tr.bloomBlurShader, NULL, 0);
		VectorSet2(dir, 0.0f, 1.0f);
		FBO_Blit(f1, box, dir, f0, box, &tr.bloomBlurShader, NULL, 0);
	}
	VectorSet4(color, s_fm.glow->value, s_fm.glow->value, s_fm.glow->value, 1.0f);
	FBO_Blit(f0, box, NULL, srcFbo, srcBox, NULL, color, GLS_SRCBLEND_ONE | GLS_DSTBLEND_ONE);
}

/*
=============
RB_HZMBloom

HZM gl2 POST-FX PORT (bug-1149): renderergl1's bloom, driven by the SAME Advanced-Graphics levers
(r_ppBloom / r_ppBloomThreshold / r_ppBloomIntensity) so the menu and the player's saved config
control both renderers identically and cannot drift apart.

gl1's chain (tr_postprocess_gl1.c RB_PostFxApply) is: bright-pass the scene into a half-res target,
blur it horizontally then vertically with a 9-tap Gaussian, then composite it back over the scene
additively. This is a straight port of that, using gl2's existing FBO_Blit plumbing:

  * tr.quarterFbo[0..1] are already half-res RGBA8 colour targets - gl1 sizes its bloom buffers at
    width/2 x height/2, so they match exactly.
  * the blur direction rides UNIFORM_INVTEXRES: FBO_Blit divides its inSrcTexScale argument by the
    source image's dimensions, so (1,0) becomes (1/srcW, 0) and (0,1) becomes (0, 1/srcH) -
    identical to gl1's u_dir, with no new uniform.
  * the additive composite needs no shader of its own: FBO_Blit with a NULL program uses
    tr.textureColorShader (texture * u_Color), which IS gl1's ADD_FS.

Placement: gl1 applies bloom BEFORE its tonemap/grade, so the caller runs this immediately ahead of
the tone stage. src and dst are the same FBO - the scene is read, and the blurred highlights are
blended back onto it.
=============
*/
void RB_HZMBloom(FBO_t *srcFbo, ivec4_t srcBox)
{
	static cvar_t *r_ppBloom = NULL, *r_ppBloomThreshold = NULL, *r_ppBloomIntensity = NULL;
	static cvar_t *r_ppBloomMode = NULL, *r_ppBloomKnee = NULL;
	// HZM coop [2026-11-15] per-zone bloom (cgame CG_CoopZoneFxThink): non-archived intensity multiplier, 1 = identity
	static cvar_t *r_ppZoneBloom = NULL;
	float   zoneMul;
	ivec4_t bloomBox;
	vec2_t  dir;
	vec4_t  color;
	int     mode;
	FBO_t  *b0, *b1;
	vec4_t  fmSaved, threshColor;   // HZM smoke&fire fire mask

	if (!r_ppBloom) {
		// same names and same defaults as renderergl1 tr_init.c, so one set of levers drives both
		r_ppBloom          = ri.Cvar_Get("r_ppBloom",          "1",   CVAR_ARCHIVE);
		r_ppBloomThreshold = ri.Cvar_Get("r_ppBloomThreshold", "0.6", CVAR_ARCHIVE);
		r_ppBloomIntensity = ri.Cvar_Get("r_ppBloomIntensity", "1.3", CVAR_ARCHIVE);
		// r_ppBloomMode 1 = exposure-aware glow (seeded 1 in coop_defaults.cfg); 0 = the byte-identical
		// legacy pass, the clean A/B fallback. Default 0 in code so an un-seeded profile is unchanged.
		// r_ppBloomKnee is the display-domain smoothstep half-width around the threshold (mode 1 only).
		r_ppBloomMode      = ri.Cvar_Get("r_ppBloomMode",      "0",   CVAR_ARCHIVE);
		r_ppBloomKnee      = ri.Cvar_Get("r_ppBloomKnee",      "0.1", CVAR_ARCHIVE);
	}

	if (!r_ppZoneBloom)
		r_ppZoneBloom = ri.Cvar_Get("r_ppZoneBloom", "1", 0);
	zoneMul = Com_Clamp(0.25f, 3.0f, r_ppZoneBloom->value);

	if (!r_ppBloom->integer)
		return;

	if (!srcFbo || !tr.quarterFbo[0] || !tr.quarterFbo[1])
		return;

	// Mode 1 needs the 16F half-res pair (only allocated when the scene buffer is HDR float). If it is
	// missing, fall back to the legacy mode-0 path so an r_hdr 0 install still gets bloom.
	mode = r_ppBloomMode->integer;
	if (mode && (!tr.bloomFbo[0] || !tr.bloomFbo[1]))
		mode = 0;

	if (mode == 0) {
		ivec4_t quarterBox;

		VectorSet4(quarterBox, 0, 0, tr.quarterFbo[0]->width, tr.quarterFbo[0]->height);

		// 1) bright-pass the scene into the half-res target (threshold rides u_Color.x; u_Color.z 0 = mode 0)
		VectorSet4(color, r_ppBloomThreshold->value, 0.0f, 0.0f, 1.0f);
		VectorCopy4(color, threshColor);
		RB_HZM_FireMaskBindPass(0.0f, fmSaved);   // HZM smoke&fire: the fire stays out of the bloom (no-op without fire)
		FBO_Blit(R_MsaaLinearSource(srcFbo), srcBox, NULL, tr.quarterFbo[0], quarterBox, &tr.bloomBrightShader, color, 0);   // HZM MSAA P2b
		FBO_SetHzmParams(fmSaved);

		// 2) horizontal then vertical 9-tap Gaussian, ping-ponging between the two half-res targets
		VectorSet2(dir, 1.0f, 0.0f);
		FBO_Blit(tr.quarterFbo[0], quarterBox, dir, tr.quarterFbo[1], quarterBox, &tr.bloomBlurShader, NULL, 0);

		VectorSet2(dir, 0.0f, 1.0f);
		FBO_Blit(tr.quarterFbo[1], quarterBox, dir, tr.quarterFbo[0], quarterBox, &tr.bloomBlurShader, NULL, 0);

		// 3) additive composite back over the scene at full res (intensity rides u_Color)
		color[0] =
		color[1] =
		color[2] = r_ppBloomIntensity->value * zoneMul;
		color[3] = 1.0f;
		FBO_Blit(tr.quarterFbo[0], quarterBox, NULL, srcFbo, srcBox, NULL, color,
			GLS_SRCBLEND_ONE | GLS_DSTBLEND_ONE);
		RB_HZM_FireGlow(srcFbo, srcBox, tr.quarterFbo[0], tr.quarterFbo[1], quarterBox, threshColor);
		return;
	}

	// MODE 1 - exposure-aware. Threshold in the DISPLAY domain of the active tone curve; the kept
	// highlight keeps its linear HDR colour (capped at a firefly ceiling) in a 16F buffer, so the glow
	// is not clipped and auto-exposure (measured before this, in RB_PostProcess) cannot dim it away.
	b0 = tr.bloomFbo[0];
	b1 = tr.bloomFbo[1];
	VectorSet4(bloomBox, 0, 0, b0->width, b0->height);

	// u_Color = (threshold, knee, modeSel, maxBright). modeSel folds in the tone path so the shader
	// picks the matching display proxy: 1 = ACES/grade domain, 2 = rend2 Hable + auto-exposure domain.
	color[0] = r_ppBloomThreshold->value;
	color[1] = r_ppBloomKnee->value;
	color[2] = RB_HZMToneUsesGrade() ? 1.0f : 2.0f;
	color[3] = 8.0f;   // firefly ceiling on the kept linear colour

	// the Hable-domain proxy reads the smoothed auto-exposure luminance; FBO_Blit does not touch
	// TB_LEVELSMAP, so this bind survives into the bright pass. Harmless on the grade domain.
	GL_BindToTMU(tr.calcLevelsImage, TB_LEVELSMAP);
	VectorCopy4(color, threshColor);
	RB_HZM_FireMaskBindPass(0.0f, fmSaved);   // HZM smoke&fire: the fire stays out of the bloom (no-op without fire)
	FBO_Blit(R_MsaaLinearSource(srcFbo), srcBox, NULL, b0, bloomBox, &tr.bloomBrightShader, color, 0);   // HZM MSAA P2b
	FBO_SetHzmParams(fmSaved);

	// separable blur on the 16F pair (u_dir rides u_InvTexRes via FBO_Blit's srcTexScale, as in mode 0)
	VectorSet2(dir, 1.0f, 0.0f);
	FBO_Blit(b0, bloomBox, dir, b1, bloomBox, &tr.bloomBlurShader, NULL, 0);

	VectorSet2(dir, 0.0f, 1.0f);
	FBO_Blit(b1, bloomBox, dir, b0, bloomBox, &tr.bloomBlurShader, NULL, 0);

	// additive composite back over the HDR scene, bilinear-upsampled from D/2 (intensity rides u_Color)
	color[0] =
	color[1] =
	color[2] = r_ppBloomIntensity->value * zoneMul;
	color[3] = 1.0f;
	FBO_Blit(b0, bloomBox, NULL, srcFbo, srcBox, NULL, color,
		GLS_SRCBLEND_ONE | GLS_DSTBLEND_ONE);
	RB_HZM_FireGlow(srcFbo, srcBox, b0, b1, bloomBox, threshColor);
}

/*
=============
RB_HZMZoneMix

HZM coop [2026-11-22] the European Assault bloom as the original composites it (code decode F4: bloom.cpp
0xa7460 writes the zone's "Bloom" level into the frame's destination alpha, 0xa7a50 draws the blurred frame back
over it): the DISPLAY-referred frame blended toward a blurred copy of itself, out = mix(scene, blur, w), with no
threshold. It lifts the dark parts of a room toward their neighbourhood (the original's interior haze) and leaves
average-bright surfaces where they are - unlike the additive r_ppBloom, which brightens walls first.

w = r_ppZoneMix (non-archived, set only by cgame CG_CoopZoneFxThink from the map's coop_zoneFx zones: BloomTrigger
"Bloom" / 255). 0 = off: the pass returns before touching anything, so stock maps and the player's r_pp* sliders are
unchanged. r_ppZoneMixBlur (cheat) scales the blur reach; the original blurs in a 256 >> Level target (Level 1 on
1_11), ours in the 256x256 scratch pair with a widened 9-tap kernel.
=============
*/
void RB_HZMZoneMix(FBO_t *srcFbo, ivec4_t srcBox)
{
	static cvar_t *r_ppZoneMix = NULL, *r_ppZoneMixBlur = NULL;
	float   w, reach;
	ivec4_t qBox, sBox;
	vec4_t  color;

	if (!r_ppZoneMix) {
		r_ppZoneMix     = ri.Cvar_Get("r_ppZoneMix",     "0", 0);
		r_ppZoneMixBlur = ri.Cvar_Get("r_ppZoneMixBlur", "2", CVAR_CHEAT);
	}
	w = Com_Clamp(0.0f, 1.0f, r_ppZoneMix->value);
	if (w <= 0.0f || !srcFbo || !tr.quarterFbo[0] || !tr.textureScratchFbo[0] || !tr.textureScratchFbo[1])
		return;
	reach = Com_Clamp(0.25f, 8.0f, r_ppZoneMixBlur->value);

	VectorSet4(qBox, 0, 0, tr.quarterFbo[0]->width, tr.quarterFbo[0]->height);
	VectorSet4(sBox, 0, 0, tr.textureScratchFbo[0]->width, tr.textureScratchFbo[0]->height);

	// downsample the frame: scene -> half -> 256x256
	FBO_FastBlit(srcFbo, srcBox, tr.quarterFbo[0], qBox, GL_COLOR_BUFFER_BIT, GL_LINEAR);
	FBO_FastBlit(tr.quarterFbo[0], qBox, tr.textureScratchFbo[0], sBox, GL_COLOR_BUFFER_BIT, GL_LINEAR);

	// opaque alpha, so the composite weight is exactly w (RB_GaussianBlur's recipe)
	VectorSet4(color, 1, 1, 1, 1);
	qglColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_TRUE);
	FBO_BlitFromTexture(tr.whiteImage, NULL, NULL, tr.textureScratchFbo[0], NULL, NULL, color, GLS_DEPTHTEST_DISABLE);
	qglColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);

	RB_HBlur(tr.textureScratchFbo[0], tr.textureScratchFbo[1], reach);
	RB_VBlur(tr.textureScratchFbo[1], tr.textureScratchFbo[0], reach);

	// mix back: out = blur * w + scene * (1 - w)
	color[3] = w;
	FBO_Blit(tr.textureScratchFbo[0], sBox, NULL, srcFbo, srcBox, NULL, color,
		GLS_SRCBLEND_SRC_ALPHA | GLS_DSTBLEND_ONE_MINUS_SRC_ALPHA);
}

/*
=============
RB_RenderScaleResample

HZM render-scale supersampling + AMD FSR 1 (r_renderScale). ONE stage at the very end of the post
chain: bring the fully post-processed scene from SCENE size (src, tr.sceneFbo or its MSAA resolve)
to DISPLAY size (tr.renderFbo), before any 2D/HUD is drawn.

  scale < 1.0 : FSR 1 EASU spatial upscale (r_upscaleFilter 1), or a bilinear blit (0 / no EASU)
  scale > 1.0 : SSAA quality tent downsample (r_upscaleFilter 1), or a bilinear blit (0)
  scale == 1.0: never called (tr.renderScaleActive is qfalse; the pipeline is byte-identical)

Optional RCAS then sharpens at display size (r_fsrSharpness > 0). RCAS reads the resample's output
in tr.displayScratchFbo and writes tr.renderFbo, so it never reads and writes one image. While RCAS
runs, RB_HZMScreenFx skips r_ppSharpen (no double sharpening) - see tr.rcasActive.

FsrEasuConF / the RCAS sharpness are ported from FidelityFX-FSR-1.0 ffx_fsr1.h (MIT, AMD 2021) with
the constants passed as plain floats (no uint bit-reinterpret) - see code/thirdparty/FidelityFX-FSR-1.0.
=============
*/
static void FsrEasuConF(float *con0, float *con1, float *con2, float *con3,
    float inViewX, float inViewY, float inSizeX, float inSizeY, float outX, float outY)
{
	// Output integer position to a pixel position in the input viewport.
	con0[0] = inViewX / outX;
	con0[1] = inViewY / outY;
	con0[2] = 0.5f * inViewX / outX - 0.5f;
	con0[3] = 0.5f * inViewY / outY - 0.5f;
	// Viewport pixel position to normalized image space (upper-left of the 'F' tap).
	con1[0] =  1.0f / inSizeX;
	con1[1] =  1.0f / inSizeY;
	con1[2] =  1.0f / inSizeX;
	con1[3] = -1.0f / inSizeY;
	con2[0] = -1.0f / inSizeX;
	con2[1] =  2.0f / inSizeY;
	con2[2] =  1.0f / inSizeX;
	con2[3] =  2.0f / inSizeY;
	con3[0] =  0.0f;
	con3[1] =  4.0f / inSizeY;
	con3[2] =  0.0f;
	con3[3] =  0.0f;
}

void RB_RenderScaleResample(FBO_t *src)
{
	FBO_t *dst = tr.renderFbo;
	FBO_t *resampleDst;
	float s  = tr.renderScale;
	float sw = (float)tr.sceneWidth,   sh = (float)tr.sceneHeight;
	float dw = (float)glConfig.vidWidth, dh = (float)glConfig.vidHeight;
	qboolean useFilter = (r_upscaleFilter && r_upscaleFilter->integer);

	if (!src || !dst || !tr.renderScaleActive)
		return;

	// RCAS (if active) reads the resample output from displayScratch and writes renderFbo, so the
	// resample must land in displayScratch first. Otherwise it writes renderFbo directly.
	resampleDst = tr.rcasActive ? tr.displayScratchFbo : dst;
	if (!resampleDst)
		resampleDst = dst;

	if (useFilter && s < 1.0f && tr.fsrEasuAvailable)
	{
		float con0[4], con1[4], con2[4], con3[4];
		FsrEasuConF(con0, con1, con2, con3, sw, sh, sw, sh, dw, dh);
		GLSL_SetUniformVec4(&tr.fsrEasuShader, UNIFORM_FSRCON0, con0);
		GLSL_SetUniformVec4(&tr.fsrEasuShader, UNIFORM_FSRCON1, con1);
		GLSL_SetUniformVec4(&tr.fsrEasuShader, UNIFORM_FSRCON2, con2);
		GLSL_SetUniformVec4(&tr.fsrEasuShader, UNIFORM_FSRCON3, con3);
		FBO_Blit(src, NULL, NULL, resampleDst, NULL, &tr.fsrEasuShader, NULL, 0);
	}
	else if (useFilter && s > 1.0f)
	{
		// 4-tap bilinear tent: taps at +-(0.5 * S/D - 0.25) source texels, in source UV.
		vec4_t con0;
		float offx = (0.5f * sw / dw - 0.25f) / sw;
		float offy = (0.5f * sh / dh - 0.25f) / sh;
		if (offx < 0.0f) offx = 0.0f;
		if (offy < 0.0f) offy = 0.0f;
		VectorSet4(con0, offx, offy, 0.0f, 0.0f);
		GLSL_SetUniformVec4(&tr.fsrDownscaleShader, UNIFORM_FSRCON0, con0);
		FBO_Blit(src, NULL, NULL, resampleDst, NULL, &tr.fsrDownscaleShader, NULL, 0);
	}
	else
	{
		// bilinear blit (r_upscaleFilter 0, or EASU unavailable at scale < 1.0). glBlitFramebuffer
		// scales with GL_LINEAR.
		FBO_FastBlit(src, NULL, resampleDst, NULL, GL_COLOR_BUFFER_BIT, GL_LINEAR);
	}

	if (tr.rcasActive)
	{
		// r_fsrSharpness is a 0..1 amount; 1 = maximum sharpening (0 stops), lower = softer.
		// RCAS con.x = 2^(-stops), stops = 2 * (1 - amount).
		vec4_t con0;
		float amount = r_fsrSharpness->value;
		float stops, sharp;

		if (amount > 1.0f) amount = 1.0f;
		if (amount < 0.0f) amount = 0.0f;
		stops = 2.0f * (1.0f - amount);
		sharp = (float)pow(2.0, -(double)stops);

		VectorSet4(con0, sharp, 0.0f, 0.0f, 0.0f);
		GLSL_SetUniformVec4(&tr.fsrRcasShader, UNIFORM_FSRCON0, con0);
		FBO_Blit(resampleDst, NULL, NULL, dst, NULL, &tr.fsrRcasShader, NULL, 0);
	}
}

/*
=============
RB_HZMScreenFx

HZM gl2 POST-FX PORT (bug-1150): the screen-space tail of renderergl1's chain - FXAA, then the
contrast-adaptive sharpen, then rain-on-lens - in gl1's order, after the tone/grade stage, driven
by the same Advanced-Graphics levers so one set of sliders controls both renderers.

Each stage is a full-screen pass that must not read and write the same attachment (a rendering
feedback loop is undefined), so each one blits THROUGH tr.screenScratchFbo and back - exactly the
round-trip RB_ToneMap already uses.

Rain wetness comes from r_ppRainWet, which the CGAME publishes per frame (0..1 = rain intensity AND
under open sky, eased so beads build and dry). The cgame is renderer-agnostic, so that signal is
already there when gl2 is active - it was simply never consumed, which is why the lens stayed dry
on gl2 while gl1 showed beads.
=============
*/
/*
=============
RB_HZMDizzyAmount

HZM (bug-1233) - the 0..1 "how badly hurt are you" factor, shared by the dizzy double-vision pass
and the injury chromatic aberration. Factored out deliberately: both consumers live in DIFFERENT
post-process functions, so a cached value would depend on which one ran first. This recomputes from
the two cvars cgame publishes, so it is correct regardless of call order and costs two cvar reads.
Returns 0 when the feature is off or the player is healthy.
=============
*/
static float RB_HZMDizzyAmount(void)
{
	static cvar_t *pOn = NULL, *pAmt = NULL, *pStart = NULL, *pFrac = NULL, *pDbno = NULL;
	float dz, frac, start;

	if (!pOn) {
		pOn    = ri.Cvar_Get("r_ppDizzy",       "1",   CVAR_ARCHIVE);
		pAmt   = ri.Cvar_Get("r_ppDizzyAmount", "1",   CVAR_ARCHIVE);
		pStart = ri.Cvar_Get("r_ppDizzyStart",  "0.8", CVAR_ARCHIVE);
		pFrac  = ri.Cvar_Get("r_ppHealthFrac",  "1",   0);   // cgame-published
		pDbno  = ri.Cvar_Get("coop_dbnoView",   "0",   0);   // cgame-published
	}

	if (!pOn->integer) {
		return 0.0f;
	}

	dz    = 0.0f;
	frac  = pFrac->value;
	start = pStart->value;
	if (start < 0.05f) start = 0.05f;

	if (frac < start) {
		dz = (start - frac) / start;
	}
	if (pDbno->integer && dz < 0.85f) {
		dz = 0.85f;
	}

	dz *= pAmt->value;
	if (dz < 0.0f) dz = 0.0f;
	if (dz > 1.0f) dz = 1.0f;
	return dz;
}

void RB_HZMScreenFx(FBO_t *srcFbo, ivec4_t srcBox)
{
	static cvar_t *r_ppFXAA = NULL, *r_ppSharpen = NULL, *r_ppSharpenAmount = NULL;
	static cvar_t *r_ppRainDrops = NULL, *r_ppRainWet = NULL, *r_ppRainAmount = NULL;
	static cvar_t *r_ppMotionBlur = NULL, *r_ppMotionBlurAmount = NULL;
	vec2_t texScale;
	vec4_t color;

	if (!r_ppFXAA) {
		// same names and defaults as renderergl1 tr_init.c
		r_ppFXAA          = ri.Cvar_Get("r_ppFXAA",          "1",    CVAR_ARCHIVE);
		r_ppSharpen       = ri.Cvar_Get("r_ppSharpen",       "1",    CVAR_ARCHIVE);
		r_ppSharpenAmount = ri.Cvar_Get("r_ppSharpenAmount", "0.35", CVAR_ARCHIVE);
		r_ppRainDrops     = ri.Cvar_Get("r_ppRainDrops",     "1",    CVAR_ARCHIVE);
		r_ppRainAmount    = ri.Cvar_Get("r_ppRainAmount",    "1",    CVAR_ARCHIVE);
		r_ppRainWet       = ri.Cvar_Get("r_ppRainWet",       "0",    0);   // cgame-published, per frame
		// [user 07-29] camera motion blur. Plain CVAR_ARCHIVE, deliberately NOT CVAR_LATCH: this pass
		// allocates nothing at init, so there is no reason to demand a vid_restart - and vid_restart from
		// an open menu is a known crash in this renderer (bug-1181). Registered exactly ONCE: Cvar_Get
		// OR-combines flags across duplicate registrations, which is how r_lodscale silently became
		// cheat-protected (bug-1125).
		r_ppMotionBlur       = ri.Cvar_Get("r_ppMotionBlur",       "0",    CVAR_ARCHIVE);   // opt-in
		r_ppMotionBlurAmount = ri.Cvar_Get("r_ppMotionBlurAmount", "0.35", CVAR_ARCHIVE);
	}

	if (!srcFbo || !tr.screenScratchFbo)
		return;

	// one texel: FBO_Blit divides this by the source dimensions, giving gl1's u_rcpFrame / u_rcp
	VectorSet2(texScale, 1.0f, 1.0f);

	// HZM [user 07-29] CAMERA MOTION BLUR. Runs FIRST in this chain - before FXAA - on purpose: the
	// blur is a resampling operation and leaves faint tap stepping on high-contrast edges, which FXAA
	// then cleans up for free. Reversed, FXAA's work would simply be smeared away.
	//
	// The motion vector comes from REPROJECTION, not from differencing Euler angles: keep the previous
	// frame's forward vector, express it in the CURRENT frame's view basis, perspective-divide. That
	// gives exactly where the old view centre moved to on screen, and it is immune to Euler wraparound
	// - a yaw crossing 359->1 is a 2 degree turn, but subtracting the angles says 358 and would flash a
	// full-screen smear once per spin.
	if (r_ppMotionBlur->integer && r_ppMotionBlurAmount->value > 0.0001f)
	{
		static vec3_t   prevFwd   = { 0.0f, 0.0f, 0.0f };
		static int      prevTime  = 0;
		static qboolean prevValid = qfalse;
		vec4_t          mbColor;
		float           px, py, pz, sx, sy, tx, ty, mag;
		int             now = backEnd.refdef.time;

		// view-space coordinates of the PREVIOUS forward direction. viewaxis is [forward, left, up]
		// (Quake3 convention), so px is a LEFT-handed lateral term - the sign is irrelevant here because
		// the shader samples symmetrically about the fragment.
		pz = DotProduct(prevFwd, backEnd.refdef.viewaxis[0]);
		px = DotProduct(prevFwd, backEnd.refdef.viewaxis[1]);
		py = DotProduct(prevFwd, backEnd.refdef.viewaxis[2]);

		sx = sy = 0.0f;
		if (prevValid && pz > 0.01f && now > prevTime)
		{
			// project onto the near plane, then divide by the half-extent there so the result lands in
			// 0..1 UV units rather than NDC
			tx = tan(DEG2RAD(backEnd.refdef.fov_x) * 0.5f);
			ty = tan(DEG2RAD(backEnd.refdef.fov_y) * 0.5f);
			if (tx > 0.0001f && ty > 0.0001f)
			{
				sx = ((px / pz) / tx) * 0.5f;
				sy = ((py / pz) / ty) * 0.5f;
			}
		}

		// CUT REJECTION. Without it, the first frame of every map load, every teleport/warp and every
		// cutscene camera switch smears the whole screen once - which reads as a graphical fault, not as
		// motion. A real mouse turn cannot move the view centre a third of a screen in one frame, so
		// anything past the cap is a discontinuity rather than a turn.
		mag = sqrt(sx * sx + sy * sy);
		if (mag > 0.35f)
		{
			sx = sy = 0.0f;
		}

		if (sx != 0.0f || sy != 0.0f)
		{
			// FRAMERATE: sx/sy are PER-FRAME deltas, so they already scale with frame time - which is
			// physically what a fixed shutter angle does, since a longer frame exposes longer. No further
			// normalisation is wanted; adding one would suppress the effect at low framerates, which is
			// exactly where it helps most.
			VectorSet4(mbColor, r_ppMotionBlurAmount->value, sx, sy, 0.0f);
			FBO_Blit(srcFbo, srcBox, NULL, tr.screenScratchFbo, srcBox, &tr.motionBlurShader, mbColor, 0);
			FBO_FastBlit(tr.screenScratchFbo, srcBox, srcFbo, srcBox, GL_COLOR_BUFFER_BIT, GL_NEAREST);
		}

		VectorCopy(backEnd.refdef.viewaxis[0], prevFwd);
		prevTime  = now;
		prevValid = qtrue;
	}

	// HZM render scale (Decision D9): FXAA off while supersampling (scale > 1.0) - the extra scene
	// resolution already resolves edges, and downsampling then averages FXAA's smear. At scale < 1.0
	// FXAA stays ON: it anti-aliases the scene before EASU (which expects AA input).
	if (r_ppFXAA->integer && !(tr.renderScaleActive && tr.renderScale > 1.0f))
	{
		vec4_t fmSaved;

		RB_HZM_FireMaskBindPass(0.0f, fmSaved);   // HZM smoke&fire: fire pixels keep the un-smeared source (no-op without fire)
		FBO_Blit(srcFbo, srcBox, texScale, tr.screenScratchFbo, srcBox, &tr.fxaaShader, NULL, 0);
		FBO_SetHzmParams(fmSaved);
		FBO_FastBlit(tr.screenScratchFbo, srcBox, srcFbo, srcBox, GL_COLOR_BUFFER_BIT, GL_NEAREST);
	}

	// HZM render scale (Decision D5): while RCAS runs at the resample stage it replaces r_ppSharpen,
	// so nothing is sharpened twice. tr.rcasActive is set in RB_PostProcess before this pass.
	if (r_ppSharpen->integer && !tr.rcasActive)
	{
		VectorSet4(color, r_ppSharpenAmount->value, 0.0f, 0.0f, 1.0f);
		FBO_Blit(srcFbo, srcBox, texScale, tr.screenScratchFbo, srcBox, &tr.sharpenShader, color, 0);
		FBO_FastBlit(tr.screenScratchFbo, srcBox, srcFbo, srcBox, GL_COLOR_BUFFER_BIT, GL_NEAREST);
	}

	// ---- heat haze + localized muzzle shimmer (gl1 order: after sharpen, before rain)
	{
		static cvar_t *r_ppHeatHaze = NULL, *r_ppHeat = NULL, *r_ppHeatAmount = NULL;
		static cvar_t *r_ppMuzzleHeat = NULL, *r_ppMuzzleX = NULL, *r_ppMuzzleY = NULL, *r_ppMuzzleRadius = NULL;
		static cvar_t *r_ppMuzzleAx = NULL, *r_ppMuzzleAy = NULL, *r_ppMuzzleAs = NULL;   // cgame-owned, NOT archived
		float muzX, muzY;
		float heat, muzHeat, muzR;
		int hzSpots = 0;

		if (!r_ppHeatHaze) {
			r_ppHeatHaze     = ri.Cvar_Get("r_ppHeatHaze",     "1",    CVAR_ARCHIVE);
			r_ppHeat         = ri.Cvar_Get("r_ppHeat",         "0",    0);   // cgame-published, per frame
			r_ppHeatAmount   = ri.Cvar_Get("r_ppHeatAmount",   "1",    CVAR_ARCHIVE);
			r_ppMuzzleHeat   = ri.Cvar_Get("r_ppMuzzleHeat",   "0",    CVAR_ARCHIVE);
			r_ppMuzzleX      = ri.Cvar_Get("r_ppMuzzleX",      "0.5",  CVAR_ARCHIVE);
			r_ppMuzzleY      = ri.Cvar_Get("r_ppMuzzleY",      "0.6",  CVAR_ARCHIVE);
			r_ppMuzzleRadius = ri.Cvar_Get("r_ppMuzzleRadius", "0.28", CVAR_ARCHIVE);
			r_ppMuzzleAx     = ri.Cvar_Get("r_ppMuzzleAx",     "0.5",  0);
			r_ppMuzzleAy     = ri.Cvar_Get("r_ppMuzzleAy",     "0.5",  0);
			r_ppMuzzleAs     = ri.Cvar_Get("r_ppMuzzleAs",     "0",    0);
		}

		if (r_ppHeatHaze->integer)
		{
			heat = r_ppHeat->value * r_ppHeatAmount->value;
			if (heat < 0.0f) heat = 0.0f;
			if (heat > 1.0f) heat = 1.0f;

			muzHeat = r_ppMuzzleHeat->value * r_ppHeatAmount->value;
			if (muzHeat < 0.0f) muzHeat = 0.0f;
			if (muzHeat > 1.0f) muzHeat = 1.0f;

			muzR = r_ppMuzzleRadius->value;
			if (muzR < 0.02f) muzR = 0.02f;
			muzX = r_ppMuzzleX->value;
			muzY = r_ppMuzzleY->value;
			if (r_ppMuzzleAs->value > 0.01f) {   // cgame is anchoring the shimmer to the barrel: its point, the user radius scaled
				muzX = r_ppMuzzleAx->value;
				muzY = r_ppMuzzleAy->value;
				muzR *= r_ppMuzzleAs->value;
			}

			// HZM fx_1025: localized fire/blast spots published by cgame (r_ppHz0..7 = "u v r s", r_ppHzCount)
			{
				static cvar_t *r_ppHzCount = NULL, *r_ppHzN[8];
				int k;
				if (!r_ppHzCount) {
					r_ppHzCount = ri.Cvar_Get("r_ppHzCount", "0", CVAR_TEMP);
					for (k = 0; k < 8; k++) {
						r_ppHzN[k] = ri.Cvar_Get(va("r_ppHz%d", k), "0 0 0 0", CVAR_TEMP);
					}
				}
				hzSpots = r_ppHzCount->integer > 8 ? 8 : r_ppHzCount->integer;
				for (k = 0; k < 8; k++) {
					vec4_t sp = {0, 0, 0, 0};
					if (k < hzSpots) {
						sscanf(r_ppHzN[k]->string, "%f %f %f %f", &sp[0], &sp[1], &sp[2], &sp[3]);
						sp[3] *= r_ppHeatAmount->value;
					}
					GLSL_SetUniformVec4(&tr.heatHazeShader, UNIFORM_HZMHAZE0 + k, sp);
				}
			}

			if (heat > 0.001f || muzHeat > 0.001f || hzSpots > 0)
			{
				vec4_t muz;

				FBO_t *hzDst = tr.globalFogFbo ? tr.globalFogFbo : tr.screenScratchFbo;   // colour-only alias: depth is sampled below
				qboolean hzDepth = (tr.globalFogFbo && tr.renderDepthImage && muzHeat > 0.001f) ? qtrue : qfalse;

				VectorSet4(muz, muzX, muzY, (float)glConfig.vidWidth / (float)(glConfig.vidHeight > 0 ? glConfig.vidHeight : 1), hzDepth ? 1.0f : 0.0f);
				FBO_SetHzmParams(muz);
				GL_BindToTMU(hzDepth ? R_MsaaDepthMinMaxOr(tr.renderDepthImage) : tr.whiteImage, TB_LEVELSMAP);

				color[0] = heat;
				color[1] = backEnd.refdef.floatTime;
				color[2] = muzHeat;
				color[3] = muzR;

				FBO_Blit(srcFbo, srcBox, NULL, hzDst, srcBox, &tr.heatHazeShader, color, 0);
				FBO_FastBlit(hzDst, srcBox, srcFbo, srcBox, GL_COLOR_BUFFER_BIT, GL_NEAREST);
				FBO_SetHzmParams(NULL);
			}
		}
	}

	// HZM eawire-108 [main 2026-12-19] no lens drops on the converted EA disc maps (maps/coop_ea_*): the disc draws none, and
	// under the 1_11 snow they read as soft discs in the sky (blob68 bisect). Stock snow maps and Frontline keep them.
	if (r_ppRainDrops->integer && !(tr.world && Q_stricmpn(tr.world->name, "maps/coop_ea_", 13) == 0))
	{
		float wet = r_ppRainWet->value * r_ppRainAmount->value;

		if (wet < 0.0f) wet = 0.0f;
		if (wet > 1.0f) wet = 1.0f;

		// gl1 skips the pass entirely below this, so the lens is untouched when it is not raining
		if (wet > 0.003f)
		{
			float h = (srcBox && srcBox[3]) ? (float)srcBox[3] : (float)glConfig.vidHeight;
			float w = (srcBox && srcBox[2]) ? (float)srcBox[2] : (float)glConfig.vidWidth;

			color[0] = wet;
			color[1] = backEnd.refdef.floatTime;      // seconds; gl1 feeds the same clock
			color[2] = (h > 0.0f) ? (w / h) : 1.0f;   // aspect
			color[3] = 1.0f;
			// HZM [omahawater] Omaha: it never rains there, the view is wetted by shells that burst in the water, again and
			// again. The rain's beads creep a hundredth of the picture a second and all fade as one: they stood in the sky as
			// a fixed pattern of round spots. 2 = drops of their own that run, tear and dry one by one (raindrops_fp)
			// The rain itself draws the same drops now: its beads lit up a dark map as a dotted screen that hardly moved (t1l2).
			// Rain falls into an upturned face: few drops when looking level, three times as many when looking up, hardly any
			// looking down (more than that costs more than the beads did). Eased, so a quick look up lets them come instead of switching them on.
			color[3] = 2.0f;     // 3 = the same with a stronger lens (raindrops_fp)
			if (!(tr.world && HZM_WaterWetOmahaMap(tr.world->baseName))) {
				static float s_look = 0.22f, s_time = 0.0f;
				float        up     = backEnd.refdef.viewaxis[0][2];     // the sine of the pitch, up > 0
				float        want   = (up > 0.0f) ? 0.22f + 0.38f * Q_min(up / 0.60f, 1.0f) : Q_max(0.22f + 0.30f * up, 0.04f);
				float        dt     = backEnd.refdef.floatTime - s_time;

				if (dt < 0.0f || dt > 1.0f) {
					s_look = want;     // a new map, a demo that jumped
				} else {
					s_look += (want - s_look) * Q_min(dt * 2.5f, 1.0f);
				}
				s_time    = backEnd.refdef.floatTime;
				if (r_ppRainDrops->integer == 2) {
					color[3] = 1.0f;     // the old beads, to compare
				} else {
					color[0] *= s_look;
					color[3] = 3.0f;
				}
			}

			FBO_Blit(srcFbo, srcBox, NULL, tr.screenScratchFbo, srcBox, &tr.rainDropsShader, color, 0);
			FBO_FastBlit(tr.screenScratchFbo, srcBox, srcFbo, srcBox, GL_COLOR_BUFFER_BIT, GL_NEAREST);
		}
	}

	// ---- low health: desaturate + luminance-proportional red vignette, with a heartbeat pulse.
	// The ramp, the 0.35 onset floor at the threshold and the beat rate are gl1's exactly
	// (renderergl1 tr_postprocess_gl1.c), so the effect reads identically on both renderers.
	{
		static cvar_t *r_ppLowHealth = NULL, *r_ppHealthFrac = NULL, *r_ppLowHealthStart = NULL;
		static cvar_t *r_ppLowHealthAmount = NULL, *r_ppLowHealthBeat = NULL;

		if (!r_ppLowHealth) {
			r_ppLowHealth       = ri.Cvar_Get("r_ppLowHealth",       "1",    CVAR_ARCHIVE);
			r_ppHealthFrac      = ri.Cvar_Get("r_ppHealthFrac",      "1",    0);   // cgame-published
			r_ppLowHealthStart  = ri.Cvar_Get("r_ppLowHealthStart",  "0.5",  CVAR_ARCHIVE);
			r_ppLowHealthAmount = ri.Cvar_Get("r_ppLowHealthAmount", "1",    CVAR_ARCHIVE);
			r_ppLowHealthBeat   = ri.Cvar_Get("r_ppLowHealthBeat",   "0.25", CVAR_ARCHIVE);
		}

		if (r_ppLowHealth->integer)
		{
			float frac  = r_ppHealthFrac->value;
			float start = r_ppLowHealthStart->value;
			float amt   = r_ppLowHealthAmount->value;

			if (start < 0.05f) start = 0.05f;

			if (frac < start)
			{
				float ramp = (start - frac) / start;
				float hurt, depth, beatRate;

				if (ramp < 0.0f) ramp = 0.0f;
				if (ramp > 1.0f) ramp = 1.0f;

				hurt = (0.35f + 0.65f * ramp) * amt;
				if (hurt > 1.0f) hurt = 1.0f;

				depth = r_ppLowHealthBeat->value;
				if (depth < 0.0f) depth = 0.0f;
				if (depth > 1.0f) depth = 1.0f;
				beatRate = 1.8f + hurt * 1.6f;
				hurt *= (1.0f - depth) + depth * (float)sin(backEnd.refdef.time * 0.001f * beatRate);

				if (hurt < 0.0f) hurt = 0.0f;
				if (hurt > 1.0f) hurt = 1.0f;

				if (hurt > 0.001f)
				{
					VectorSet4(color, hurt, 0.0f, 0.0f, 1.0f);
					FBO_Blit(srcFbo, srcBox, NULL, tr.screenScratchFbo, srcBox, &tr.lowHealthShader, color, 0);
					FBO_FastBlit(tr.screenScratchFbo, srcBox, srcFbo, srcBox, GL_COLOR_BUFFER_BIT, GL_NEAREST);
				}
			}
		}
	}

	// ---- DIZZY / concussed double vision (HZM, bug-1203).
	// Origin: while chasing the stuck "ghost of my first person view" bug the user said
	// "its actually kinda cool and would be good for a dizzy effect if you get shot" - so this
	// is that, on purpose and under control. The accidental version was a portal-visibility
	// leak drawing a real entity twice (fixed in tr_main.c); this one is a deliberate screen
	// pass, so it is bounded, decays with health, and always clears.
	//
	// Look: one semi-transparent copy of the frame, offset from centre, SWAYING on a slow
	// lissajous so it drifts rather than sitting still - a static duplicate reads as a render
	// bug, a moving one reads as concussion. Brightness is preserved by weighting base and
	// ghost to sum to 1, so the screen never washes out however strong the effect gets.
	//
	// Driven by BOTH signals cgame already publishes: r_ppHealthFrac (1 = full health) below
	// r_ppDizzyStart, and coop_dbnoView which pins it near maximum while downed but not out.
	{
		static cvar_t *r_ppDizzy = NULL, *r_ppDizzyAmount = NULL, *r_ppDizzyStart = NULL;
		static cvar_t *r_ppDizzyMaxPix = NULL, *r_ppDizzyRate = NULL;
		static cvar_t *r_ppHealthFracD = NULL, *r_ppDbnoView = NULL;

		if (!r_ppDizzy) {
			r_ppDizzy       = ri.Cvar_Get("r_ppDizzy",       "1",    CVAR_ARCHIVE);
			r_ppDizzyAmount = ri.Cvar_Get("r_ppDizzyAmount", "1",    CVAR_ARCHIVE);
			r_ppDizzyStart  = ri.Cvar_Get("r_ppDizzyStart",  "0.8",  CVAR_ARCHIVE);
			r_ppDizzyMaxPix = ri.Cvar_Get("r_ppDizzyMaxPix", "22",   CVAR_ARCHIVE);
			r_ppDizzyRate   = ri.Cvar_Get("r_ppDizzyRate",   "0.9",  CVAR_ARCHIVE);
			r_ppHealthFracD = ri.Cvar_Get("r_ppHealthFrac",  "1",    0);   // cgame-published
			r_ppDbnoView    = ri.Cvar_Get("coop_dbnoView",   "0",    0);   // cgame-published
		}

		if (r_ppDizzy->integer && tr.screenScratchFbo)
		{
			// shared with the injury chromatic aberration in RB_HZMExtraFx - see RB_HZMDizzyAmount
			float dz    = RB_HZMDizzyAmount();
			float frac  = r_ppHealthFracD->value;
			float start = r_ppDizzyStart->value;

			(void)frac; (void)start;

			if (dz > 0.01f)
			{
				float t     = backEnd.refdef.time * 0.001f * r_ppDizzyRate->value;
				float amp   = r_ppDizzyMaxPix->value * dz;
				// lissajous: x and y on different periods so the ghost traces a slow wander
				// instead of a straight line back and forth.
				float dx    = (float)sin(t)        * amp;
				float dy    = (float)cos(t * 0.7f) * amp * 0.5f;
				// ghost opacity tops out below half so the real frame always dominates
				float w     = 0.42f * dz;
				ivec4_t ghostBox;

				VectorSet4(ghostBox, srcBox[0] + (int)dx, srcBox[1] + (int)dy, srcBox[2], srcBox[3]);

				// base frame at (1 - w)...
				VectorSet4(color, 1.0f - w, 1.0f - w, 1.0f - w, 1.0f);
				FBO_Blit(srcFbo, srcBox, NULL, tr.screenScratchFbo, srcBox, NULL, color, 0);
				// ...plus the offset ghost at w, additive. Weights sum to 1 -> no brightness shift.
				VectorSet4(color, w, w, w, 1.0f);
				FBO_Blit(srcFbo, ghostBox, NULL, tr.screenScratchFbo, srcBox, NULL, color,
				         GLS_SRCBLEND_ONE | GLS_DSTBLEND_ONE);

				FBO_FastBlit(tr.screenScratchFbo, srcBox, srcFbo, srcBox, GL_COLOR_BUFFER_BIT, GL_NEAREST);
			}
		}
	}

	// ---- suppression: desaturate + peripheral blur + tunnel vignette while pinned down
	{
		static cvar_t *r_ppSuppression = NULL, *r_ppSuppress = NULL, *r_ppSuppressAmount = NULL;

		if (!r_ppSuppression) {
			r_ppSuppression    = ri.Cvar_Get("r_ppSuppression",    "1", CVAR_ARCHIVE);
			r_ppSuppress       = ri.Cvar_Get("r_ppSuppress",       "0", 0);   // cgame-published, decaying
			r_ppSuppressAmount = ri.Cvar_Get("r_ppSuppressAmount", "1", CVAR_ARCHIVE);
		}

		if (r_ppSuppression->integer)
		{
			float sup = r_ppSuppress->value * r_ppSuppressAmount->value;

			if (sup < 0.0f) sup = 0.0f;
			if (sup > 1.0f) sup = 1.0f;

			if (sup > 0.001f)
			{
				VectorSet4(color, sup, 0.0f, 0.0f, 1.0f);
				FBO_Blit(srcFbo, srcBox, NULL, tr.screenScratchFbo, srcBox, &tr.suppressionShader, color, 0);
				FBO_FastBlit(tr.screenScratchFbo, srcBox, srcFbo, srcBox, GL_COLOR_BUFFER_BIT, GL_NEAREST);
			}
		}

		// ---- HZM coop [user 08-02] ON-HIT BLOOD -------------------------------------------
		// Requested alongside the suppression work: "we need light blood effects on screen when
		// you get shot". Suppression is the sustained under-fire state; this is the sharp cue for
		// the instant a round lands on you. Deliberately LAST in the chain so the splats sit on
		// top of the suppression desaturate rather than being washed out by it.
		// r_ppHit is cgame-published and decays there (same contract as r_ppSuppress, which is
		// why it is registered with no CVAR_ARCHIVE - it is state, not a setting).
		{
			static cvar_t *r_ppHitBlood = NULL, *r_ppHit = NULL, *r_ppHitAmount = NULL;

			if (!r_ppHitBlood) {
				r_ppHitBlood  = ri.Cvar_Get("r_ppHitBlood",  "1", CVAR_ARCHIVE);
				r_ppHit       = ri.Cvar_Get("r_ppHit",       "0", 0);   // cgame-published, decaying
				r_ppHitAmount = ri.Cvar_Get("r_ppHitAmount", "1", CVAR_ARCHIVE);
			}

			if (r_ppHitBlood->integer)
			{
				float hit = r_ppHit->value * r_ppHitAmount->value;

				if (hit < 0.0f) hit = 0.0f;
				if (hit > 1.0f) hit = 1.0f;

				if (hit > 0.001f)
				{
					VectorSet4(color, hit, 0.0f, 0.0f, 1.0f);
					FBO_Blit(srcFbo, srcBox, NULL, tr.screenScratchFbo, srcBox, &tr.hitBloodShader, color, 0);
					FBO_FastBlit(tr.screenScratchFbo, srcBox, srcFbo, srcBox, GL_COLOR_BUFFER_BIT, GL_NEAREST);
				}
			}
		}
	}
}

/*
=============
RB_HZMSsao

HZM gl2 SSAO BLACK-SCREEN FIX (bug-1177 follow-up).

This pass used to live inside RB_DrawSurfs, nested in the block gated on
`r_depthPrepass->integer || isShadowView`, and additionally inside that block's `if (!isShadowView)`
arm. The AO COMPOSITE in RB_PostProcess, however, was gated only on the cvars plus NULL-ness of
the buffers. With r_depthPrepass 0 - which is what the gl2 sandbox archives - generation therefore
never ran for the main view while the composite still ran every frame.

That is fatal rather than merely inert, because tr.screenSsaoImage is created with pic = NULL:
R_CreateImage2 allocates storage with a NULL upload and only uploads `if (pic)`, so the texture is
driver zero-fill = pure BLACK. The composite is a multiply (GLS_SRCBLEND_DST_COLOR |
GLS_DSTBLEND_ZERO, i.e. dst_rgb = dst_rgb * src_rgb), so every pixel of the frame was multiplied by
0 and the presented image was uniformly black - with no crash and no GL error to point at it.
(ssao_fp.glsl clamps its result to a floor of 1 - intensity, so the shader mathematically cannot
output black: a black screen was always proof the pass had not run at all.)

The fix is the same one that already makes DoF work at r_depthPrepass 0: take our OWN depth
snapshot instead of relying on the prepass block to have made one. Every full-size FBO has
tr.renderDepthImage bound as its DEPTH attachment and the AO passes render into quarter-size
colour targets, so the snapshot is also what keeps this off a rendering feedback loop.

Placement: called from RB_PostProcess after the MSAA resolve (so tr.renderDepthImage holds
RESOLVED depth) and immediately before the AO composite, which is the head of the post chain -
generate then consume, in that order, within one frame. That matches gl1's SSAO -> DoF -> bloom
ordering.
=============
*/
void RB_HZMSsao(FBO_t *srcFbo, ivec4_t srcBox)
{
	vec4_t  quadVerts[4];
	vec2_t  texCoords[4];
	vec4_t  ssaoParams;
	vec4_t  viewInfo;
	vec4_t  srcTexCoords;
	FBO_t  *oldFbo;
	int     blurIdx;
	float   aoRad, aoInt, aoBias;

	// HZM gl2 (bug-1177): r_ppSSAO is CVAR_LATCH, so ->integer is the same value R_InitImages read
	// when it decided whether to allocate - gate and allocation cannot desync. The explicit NULL
	// tests are belt-and-braces: tr is Com_Memset to 0 in R_Init, so an unallocated resource is
	// reliably NULL rather than garbage.
	if (!(r_ssao->integer || (r_ppSSAO && r_ppSSAO->integer)))
		return;

	// HZM fl-linear-eng [nij31 NB60, user 2026-12-10] converted disc maps: no AO (the disc draws one pass, t0 x v0)
	if (R_HZM_IsDiscMap())
		return;

	if (!srcFbo || !tr.hdrDepthImage || !tr.hdrDepthFbo || !tr.renderDepthImage
	    || !tr.screenSsaoImage || !tr.screenSsaoFbo
	    || !tr.quarterImage[0] || !tr.quarterImage[1]
	    || !tr.quarterFbo[0] || !tr.quarterFbo[1])
		return;

	// no world = no meaningful depth to occlude against
	if (backEnd.refdef.rdflags & RDF_NOWORLDMODEL)
		return;

	oldFbo = glState.currentFBO;

	VectorSet4(viewInfo, backEnd.viewParms.zFar / r_znear->value, backEnd.viewParms.zFar, 0.0, 0.0);

	// snapshot the (already MSAA-resolved) scene depth into a sampleable colour target. This is
	// the whole reason the pass no longer needs r_depthPrepass - see RB_HZMDof, same move.
	VectorSet4(srcTexCoords, 0.0f, 0.0f, 1.0f, 1.0f);
	FBO_BlitFromTexture(tr.renderDepthImage, srcTexCoords, NULL, tr.hdrDepthFbo, NULL, NULL, NULL, 0);

	// clamp to the coop_postfx.urc slider ranges (plus headroom) so a hand-edited cvar
	// cannot push the shader somewhere degenerate
	aoRad  = r_ppSSAORadius    ? r_ppSSAORadius->value    : 16.0f;
	aoInt  = r_ppSSAOIntensity ? r_ppSSAOIntensity->value : 1.0f;
	aoBias = r_ppSSAOBias      ? r_ppSSAOBias->value      : 0.5f;
	if (aoRad  < 1.0f)  aoRad  = 1.0f;  else if (aoRad  > 64.0f) aoRad  = 64.0f;
	if (aoInt  < 0.0f)  aoInt  = 0.0f;  else if (aoInt  > 4.0f)  aoInt  = 4.0f;
	if (aoBias < 0.01f) aoBias = 0.01f; else if (aoBias > 8.0f)  aoBias = 8.0f;
	VectorSet4(ssaoParams, aoRad, aoInt, aoBias, 0.0f);
	// HZM gl2 [dismember C3] r_ppSSAOFalloff (default 1): the steepness weighting in ssao_fp (no grey ring round a body
	// lying on the ground). .w carries the AO target's width (the shader turns a tap's offset into world units); 0 = the
	// old full-weight taps, byte for byte.
	if (r_ppSSAOFalloff && r_ppSSAOFalloff->integer)
		ssaoParams[3] = (float)tr.quarterImage[0]->width;

	// depthBlurShader[0]/[1] are compiled WITH USE_DEPTH (edge-preserving, tr_glsl.c),
	// [2]/[3] without - exactly gl1's ssaoBlurProgram-vs-blurProgram choice. The shadow-blur
	// pass in RB_DrawSurfs also uses [0]/[1] and is deliberately NOT retargeted: this toggle is
	// an SSAO control only, same scope as on gl1.
	blurIdx = (r_ppSSAODepthAware && !r_ppSSAODepthAware->integer) ? 2 : 0;

	viewInfo[2] = 1.0f / ((float)(tr.quarterImage[0]->width)  * tan(backEnd.viewParms.fovX * M_PI / 360.0f) * 2.0f);
	viewInfo[3] = 1.0f / ((float)(tr.quarterImage[0]->height) * tan(backEnd.viewParms.fovY * M_PI / 360.0f) * 2.0f);
	viewInfo[3] *= (float)backEnd.viewParms.viewportHeight / (float)backEnd.viewParms.viewportWidth;

	FBO_Bind(tr.quarterFbo[0]);

	qglViewport(0, 0, tr.quarterFbo[0]->width, tr.quarterFbo[0]->height);
	qglScissor(0, 0, tr.quarterFbo[0]->width, tr.quarterFbo[0]->height);

	VectorSet4(quadVerts[0], -1,  1, 0, 1);
	VectorSet4(quadVerts[1],  1,  1, 0, 1);
	VectorSet4(quadVerts[2],  1, -1, 0, 1);
	VectorSet4(quadVerts[3], -1, -1, 0, 1);

	texCoords[0][0] = 0; texCoords[0][1] = 1;
	texCoords[1][0] = 1; texCoords[1][1] = 1;
	texCoords[2][0] = 1; texCoords[2][1] = 0;
	texCoords[3][0] = 0; texCoords[3][1] = 0;

	GL_State( GLS_DEPTHTEST_DISABLE );

	GLSL_BindProgram(&tr.ssaoShader);

	GL_BindToTMU(tr.hdrDepthImage, TB_COLORMAP);

	GLSL_SetUniformVec4(&tr.ssaoShader, UNIFORM_VIEWINFO, viewInfo);
	GLSL_SetUniformVec4(&tr.ssaoShader, UNIFORM_HZMPARAMS, ssaoParams);
	{
		// HZM gl2 [dismember C3] r_ppSSAOFalloff: the view frustum (to rebuild view-space points) and the steepness ramp
		vec4_t ft;
		VectorSet4(ft, tan(backEnd.viewParms.fovX * M_PI / 360.0f), tan(backEnd.viewParms.fovY * M_PI / 360.0f),
		           r_ppSSAOFalloffLo ? r_ppSSAOFalloffLo->value : 0.15f, r_ppSSAOFalloffHi ? r_ppSSAOFalloffHi->value : 0.6f);
		if (ft[2] < 0.0f)
			ft[2] = 0.0f;
		if (ft[3] <= ft[2] + 0.01f)
			ft[3] = ft[2] + 0.01f;
		GLSL_SetUniformVec4(&tr.ssaoShader, UNIFORM_HZMSKYTAN, ft);
	}

	// HZM gl2 [2026-09-27] r_hzmFogAO (bug-3084, docs/proposals/fog_lod_pop_2026-09-27 plan piece A): hand ssao_fp
	// the forward fog's own inputs so it can fade the occlusion by the fog fraction the surface already got. Only
	// when the FORWARD fog is live: on the screen-space fog path RB_GlobalFog runs after this composite and fogs the
	// AO-darkened pixel itself, so fading here would double-count. An all-zero upload (the default) is a no-op in
	// the shader. Uploaded every call so the per-program uniform cache can never carry a stale enable.
	{
		vec4_t fogColor, fogParams;

		VectorSet4(fogColor,  0.0f, 0.0f, 0.0f, 0.0f);
		VectorSet4(fogParams, 0.0f, 0.0f, 0.0f, 0.0f);

		if (r_hzmFogAO && r_hzmFogAO->integer && rb_globalFog.active && R_UseForwardGlobalFog()
		    && rb_globalFog.end > rb_globalFog.start)
		{
			fogColor[3]  = r_globalFogScale ? r_globalFogScale->value : 1.0f;
			fogParams[0] = rb_globalFog.projMat10;
			fogParams[1] = rb_globalFog.projMat14;
			fogParams[2] = rb_globalFog.start;
			fogParams[3] = 1.0f / (rb_globalFog.end - rb_globalFog.start);
		}

		GLSL_SetUniformVec4(&tr.ssaoShader, UNIFORM_GLOBALFOGCOLOR,  fogColor);
		GLSL_SetUniformVec4(&tr.ssaoShader, UNIFORM_GLOBALFOGPARAMS, fogParams);
	}

	RB_InstantQuad2(quadVerts, texCoords);


	viewInfo[2] = 1.0f / (float)(tr.quarterImage[0]->width);
	viewInfo[3] = 1.0f / (float)(tr.quarterImage[0]->height);

	FBO_Bind(tr.quarterFbo[1]);

	qglViewport(0, 0, tr.quarterFbo[1]->width, tr.quarterFbo[1]->height);
	qglScissor(0, 0, tr.quarterFbo[1]->width, tr.quarterFbo[1]->height);

	GLSL_BindProgram(&tr.depthBlurShader[blurIdx]);

	GL_BindToTMU(tr.quarterImage[0],  TB_COLORMAP);
	GL_BindToTMU(tr.hdrDepthImage, TB_LIGHTMAP);

	GLSL_SetUniformVec4(&tr.depthBlurShader[blurIdx], UNIFORM_VIEWINFO, viewInfo);

	RB_InstantQuad2(quadVerts, texCoords);


	FBO_Bind(tr.screenSsaoFbo);

	qglViewport(0, 0, tr.screenSsaoFbo->width, tr.screenSsaoFbo->height);
	qglScissor(0, 0, tr.screenSsaoFbo->width, tr.screenSsaoFbo->height);

	GLSL_BindProgram(&tr.depthBlurShader[blurIdx + 1]);

	GL_BindToTMU(tr.quarterImage[1],  TB_COLORMAP);
	GL_BindToTMU(tr.hdrDepthImage, TB_LIGHTMAP);

	GLSL_SetUniformVec4(&tr.depthBlurShader[blurIdx + 1], UNIFORM_VIEWINFO, viewInfo);

	RB_InstantQuad2(quadVerts, texCoords);

	// tr.screenSsaoFbo now holds AO produced from THIS frame's depth. Only now may the composite
	// multiply the frame by it - see backEndState_t::ssaoValid.
	backEnd.ssaoValid = qtrue;

	// restore what the raw qglViewport/qglScissor calls above trampled (mirrors RB_DrawSurfs'
	// FBO_Bind(oldFbo) + SetViewportAndScissor(), which is static to tr_backend.c)
	FBO_Bind(oldFbo);
	GL_SetProjectionMatrix( backEnd.viewParms.projectionMatrix );
	qglViewport( backEnd.viewParms.viewportX, backEnd.viewParms.viewportY,
		backEnd.viewParms.viewportWidth, backEnd.viewParms.viewportHeight );
	qglScissor( backEnd.viewParms.viewportX, backEnd.viewParms.viewportY,
		backEnd.viewParms.viewportWidth, backEnd.viewParms.viewportHeight );
}

/*
=============
RB_HZMDof

HZM gl2 POST-FX PORT (bug-1157): renderergl1's depth of field, driven by the same
r_ppDoF / r_ppDoFFocus / r_ppDoFRange / r_ppDoFIntensity levers.

gl1's recipe (tr_postprocess_gl1.c): blur the scene at half res, then composite it back over the
sharp frame with per-pixel alpha = circle of confusion from depth, letting the fixed-function
blender do the mix. Ported straight across, with two gl2-specific details:

  * DEPTH MUST BE A COPY. Every full-size FBO here (renderFbo, msaaResolveFbo, screenScratchFbo,
    sunRaysFbo) has tr.renderDepthImage bound as its DEPTH attachment, and this pass renders INTO
    one of them - sampling the original while doing so is a rendering feedback loop and the fetched
    depth is undefined. So the depth is first blitted into tr.hdrDepthImage (a colour R32F target),
    exactly as the SSAO path does, and the shader samples that. gl1 solves the same problem with
    its own glCopyTexSubImage2D into s.sceneDepth.
  * tr.hdrDepthImage is only allocated upstream for shadow blur / SSAO, so tr_image.c now also
    allocates it when r_ppDoF is set (both of those ship off here).

Placement: gl1's order is SSAO -> DoF -> bloom -> god rays -> grade, so the caller runs this
immediately before RB_HZMBloom.
=============
*/
void RB_HZMDof(FBO_t *srcFbo, ivec4_t srcBox)
{
	if (tr.hzmLensPostSkip) {
		return;   // HZM coop [scopes1025] the scope picture-in-picture composited this frame (the view is already out-of-focus by design)
	}
	static cvar_t *r_ppDoFFocus = NULL, *r_ppDoFRange = NULL, *r_ppDoFIntensity = NULL;
	ivec4_t quarterBox;
	vec4_t  srcTexCoords;
	vec2_t  dir;
	vec4_t  color, params;
	float   zNear, zFar;

	if (!r_ppDoFFocus) {
		// same names and defaults as renderergl1 tr_init.c
		r_ppDoFFocus     = ri.Cvar_Get("r_ppDoFFocus",     "0",    CVAR_ARCHIVE);
		r_ppDoFRange     = ri.Cvar_Get("r_ppDoFRange",     "1200", CVAR_ARCHIVE);
		r_ppDoFIntensity = ri.Cvar_Get("r_ppDoFIntensity", "0.5",  CVAR_ARCHIVE);
	}

	if (!r_ppDoF || !r_ppDoF->integer)
		return;

	// HZM fl-linear-eng [nij31 NB60, user 2026-12-10] converted disc maps: no depth of field (the disc has none)
	if (R_HZM_IsDiscMap())
		return;

	if (!srcFbo || !tr.quarterFbo[0] || !tr.quarterFbo[1] || !tr.hdrDepthFbo || !tr.hdrDepthImage)
		return;

	// gl1's fallbacks, so the two renderers agree even when a cvar is out of range
	zNear = r_znear->value;
	if (zNear <= 0.1f)
		zNear = 4.0f;

	zFar = backEnd.viewParms.zFar;
	if (zFar <= 1.0f)
		zFar = 2048.0f;

	VectorSet4(quarterBox, 0, 0, tr.quarterFbo[0]->width, tr.quarterFbo[0]->height);

	// 1) snapshot the scene depth into a sampleable colour target (see the feedback-loop note)
	VectorSet4(srcTexCoords, 0.0f, 0.0f, 1.0f, 1.0f);
	FBO_BlitFromTexture(tr.renderDepthImage, srcTexCoords, NULL, tr.hdrDepthFbo, NULL, NULL, NULL, 0);

	// 2) half-res copy of the scene, then the same separable Gaussian bloom uses
	//    (HZM gl2 MSAA P2b: the linear resolve when there is one, so out-of-focus highlights keep their energy)
	FBO_Blit(R_MsaaLinearSource(srcFbo), srcBox, NULL, tr.quarterFbo[0], quarterBox, NULL, NULL, 0);

	VectorSet2(dir, 1.0f, 0.0f);
	FBO_Blit(tr.quarterFbo[0], quarterBox, dir, tr.quarterFbo[1], quarterBox, &tr.bloomBlurShader, NULL, 0);

	VectorSet2(dir, 0.0f, 1.0f);
	FBO_Blit(tr.quarterFbo[1], quarterBox, dir, tr.quarterFbo[0], quarterBox, &tr.bloomBlurShader, NULL, 0);

	// 3) composite over the sharp frame, alpha = circle of confusion.
	//    FBO_Blit binds the colour to TB_COLORMAP itself and never touches TB_LIGHTMAP, so the
	//    depth bound here survives into the draw.
	GL_BindToTMU(tr.hdrDepthImage, TB_LIGHTMAP);

	VectorSet4(color, zNear, zFar, r_ppDoFFocus->value, r_ppDoFRange->value);
	VectorSet4(params, r_ppDoFIntensity->value, 0.0f, 0.0f, 0.0f);
	FBO_SetHzmParams(params);

	FBO_Blit(tr.quarterFbo[0], quarterBox, NULL, srcFbo, srcBox, &tr.dofShader, color,
		GLS_SRCBLEND_SRC_ALPHA | GLS_DSTBLEND_ONE_MINUS_SRC_ALPHA);

	// HZM gl2 MSAA (plan P2b.1): on the shader-resolve path bloom reads the LINEAR copy (R_MsaaLinearSource), which
	// this composite used to miss - so bloom bloomed the sharp, pre-DoF frame, while the legacy path blooms the frame
	// AFTER this composite (the extra soft glow around sky gaps and bright edges, HALO m3l2 3071 vs legacy 1696).
	// Composite the same blur, with the same circle of confusion, into the linear copy too. Off the new path, or
	// with the HOME bypass, R_MsaaLinearSource returns srcFbo and nothing extra runs (bypass stays today's image).
	{
		FBO_t *lin = R_MsaaLinearSource(srcFbo);

		if (lin && lin != srcFbo)
		{
			GL_BindToTMU(tr.hdrDepthImage, TB_LIGHTMAP);
			FBO_Blit(tr.quarterFbo[0], quarterBox, NULL, lin, srcBox, &tr.dofShader, color,
				GLS_SRCBLEND_SRC_ALPHA | GLS_DSTBLEND_ONE_MINUS_SRC_ALPHA);
		}
	}

	FBO_SetHzmParams(NULL);
}

/*
=============
RB_HZMExtraFx

HZM gl2 NEW POST-FX (bug-1158): cinematic-look additions with no gl1 equivalent - underwater/
slime/lava screen distortion, frost-on-lens while it snows, chromatic aberration, film grain.
Called from RB_PostProcess after RB_HZMScreenFx's gl1-parity chain (FXAA/sharpen/heat-haze/rain/
low-health/suppression), so the environmental effects (underwater, frost) sit alongside rain -
same round-trip-through-tr.screenScratchFbo pattern - and the two pure image-grade effects
(chromatic aberration, grain) run last, over everything including the vignettes, matching how a
real lens/sensor artifact would sit on top of the whole image.

Underwater and frost share their cgame-side publish idiom with rain (cg_view.c: r_ppRainWet is
the existing pattern; r_ppUnderwater and r_ppFrostAmt are new eased 0..1 signals published right
alongside it, off the SAME precip/content detection cgame already computes for its own FOV-warp
and rain gating - no new detection logic, only new publishes).
=============
*/
void RB_HZMExtraFx(FBO_t *srcFbo, ivec4_t srcBox)
{
	static cvar_t *r_ppUnderwaterFx = NULL, *r_ppUnderwater = NULL, *r_ppUnderwaterAmt = NULL;
	// [UNDERWATER VOLUME v3, 2026-09-03]
	static cvar_t *r_ppUnderwaterVis = NULL, *r_ppUnderwaterBlur = NULL;
	static cvar_t *r_ppUnderwaterParticles = NULL, *r_ppUnderwaterShafts = NULL;
	static cvar_t *r_ppUnderwaterRipple = NULL, *r_ppUnderwaterSilt = NULL;
	static cvar_t *r_ppUnderwaterSiltBoost = NULL, *r_ppUnderwaterDebug = NULL;
	// [user 2026-09-06, bug-2507] AIR RAMP: cgame-published 0..1 (1 = full air), goes to the
	// shader in u_Color.w. The heart pulse phase is integrated HERE, not computed as t*bpm in
	// the shader: bpm moves with air, and sin(t*bpm) with an absolute t of hundreds of seconds
	// slews the phase by radians per bpm (TRAPS, procedural motion: integrate phase, never
	// time*frequency). It rides the fractional part of u_ViewInfo.w, whose integer part is the
	// debug mode - tested with > N.5 in the shader, so a fraction below 0.5 never changes it.
	static cvar_t *r_ppUnderwaterAir = NULL;
	static float   s_uwHeartPhase = 0.0f;
	static int     s_uwHeartMs = 0;
	static int     s_uwLastActive = -100000, s_uwNextLog = 0;
	static cvar_t *r_ppBloodFx = NULL, *r_ppBlood = NULL, *r_ppBloodAmt = NULL;
	// [2026-09-03 bug-2360 rebuild] the blood pass now needs an AGE rather than absolute level
	// time, plus three artist knobs. r_ppBloodAmt is deliberately NOT repurposed: it is already
	// archived at "1.0" in omconfig.cfg:4340, so changing its default would have no effect on any
	// existing install - the intended look has to be the look the shader produces at 1.0.
	static cvar_t *r_ppBloodRefract = NULL, *r_ppBloodRun = NULL, *r_ppBloodScale = NULL;
	static float   s_bloodPrev  = 0.0f;
	static float   s_bloodEpoch = 0.0f;
	static int     s_bloodMark  = 0;
	static cvar_t *r_ppFrost = NULL, *r_ppFrostAmt = NULL;
	static cvar_t *r_ppChromaticAberration = NULL, *r_ppChromaticAberrationAmount = NULL;
	static cvar_t *r_ppFilmGrain = NULL, *r_ppFilmGrainAmount = NULL;
	static cvar_t *r_ppDizzyChroma = NULL;
	vec4_t color;
	float aberr;

	if (!r_ppUnderwaterFx) {
		r_ppUnderwaterFx              = ri.Cvar_Get("r_ppUnderwaterFx",              "1",   CVAR_ARCHIVE);
		r_ppUnderwater                = ri.Cvar_Get("r_ppUnderwater",                "0",   0);   // cgame-published
		r_ppUnderwaterAir             = ri.Cvar_Get("r_ppUnderwaterAir",             "1", 0);   // cgame-published [bug-2507]
		// [user 2026-09-02, bug-2355] artist scalar for the murk, so the underwater look can be tuned
		// live instead of through a renderer rebuild. 1.0 = as authored in underwater_fp.glsl; the
		// shader clamps the PRODUCT, not this, so values above 1 legitimately deepen the water.
		r_ppUnderwaterAmt             = ri.Cvar_Get("r_ppUnderwaterAmt",             "1.0", CVAR_ARCHIVE);
		// [user 2026-09-03] UNDERWATER VOLUME v3 dials. Every one is read every frame, so the
		// whole look is tunable live from the console with no rebuild and no map reload.
		//   Vis        - reference distance in GAME UNITS at which green transmittance falls to
		//                37%. Lower = thicker water. 900 is tuned for the Omaha ramp beat: bodies
		//                at 100-400 units stay readable while the far seabed goes solid, which is
		//                also what keeps the unfinished underwater geometry off screen (bug-2320).
		//   Blur       - scale on the depth-scaled scatter blur. 1.0 = 9 texels at 1080p, at full
		//                murk. 0 skips 12 taps outright (the shader branch is uniform).
		//   Particles  - mote brightness/density scale. 0 = none.
		//   Shafts     - light-shaft shimmer scale. 0 = none.
		//   Ripple     - refraction scale. 1.0 = the v2 amplitude, unchanged.
		//   Silt       - the water colour, as r g b. Grey-green and silt-laden: the Channel off
		//                Normandy, not the Caribbean.
		//   SiltBoost  - multiplies that colour, so brightness can move without touching hue.
		//   Debug      - 1 per-channel absorption, 2 murk, 3 distance ramp, 4 RAW DEPTH (the
		//                sampler test); 1-4 also add a 1 Hz log line.
		r_ppUnderwaterVis             = ri.Cvar_Get("r_ppUnderwaterVis",             "900", CVAR_ARCHIVE);
		r_ppUnderwaterBlur            = ri.Cvar_Get("r_ppUnderwaterBlur",            "1.0", CVAR_ARCHIVE);
		r_ppUnderwaterParticles       = ri.Cvar_Get("r_ppUnderwaterParticles",       "1.0", CVAR_ARCHIVE);
		r_ppUnderwaterShafts          = ri.Cvar_Get("r_ppUnderwaterShafts",          "1.0", CVAR_ARCHIVE);
		r_ppUnderwaterRipple          = ri.Cvar_Get("r_ppUnderwaterRipple",          "1.0", CVAR_ARCHIVE);
		r_ppUnderwaterSilt            = ri.Cvar_Get("r_ppUnderwaterSilt",            "0.075 0.155 0.135", CVAR_ARCHIVE);
		r_ppUnderwaterSiltBoost       = ri.Cvar_Get("r_ppUnderwaterSiltBoost",       "1.0", CVAR_ARCHIVE);
		r_ppUnderwaterDebug           = ri.Cvar_Get("r_ppUnderwaterDebug",           "0",   0);
		// [user 2026-09-02, bug-2360] blood thrown onto the camera. r_ppBlood is published by the
		// cgame from the script-pokeable coop_lensBlood, exactly like coop_lensSplash - the script
		// pokes an amount, the client owns the decay, and the renderer only ever reads a 0..1.
		r_ppBloodFx                   = ri.Cvar_Get("r_ppBloodFx",                   "1",   CVAR_ARCHIVE);
		r_ppBlood                     = ri.Cvar_Get("r_ppBlood",                     "0",   0);   // cgame-published
		r_ppBloodAmt                  = ri.Cvar_Get("r_ppBloodAmt",                  "1.0", CVAR_ARCHIVE);
		// None of these three exists in any shipped config yet, so unlike r_ppBloodAmt the C
		// default here IS what every install gets on first run - and it therefore has to be the
		// look that is wanted, not a round number. refract/run 1.0 = the shader as authored.
		// scale 0.55 = the drop size the RENDER picked: at 1.0 the largest drop is a 189 px
		// radius on a 3440x1440 frame, 26% of its height, and it reads as red gel rather than
		// blood on glass. The measured ladder is in the SIZE note in bloodspatter_fp.glsl.
		r_ppBloodRefract              = ri.Cvar_Get("r_ppBloodRefract",              "1.0",  CVAR_ARCHIVE);
		r_ppBloodRun                  = ri.Cvar_Get("r_ppBloodRun",                  "1.0",  CVAR_ARCHIVE);
		r_ppBloodScale                = ri.Cvar_Get("r_ppBloodScale",                "0.55", CVAR_ARCHIVE);
		r_ppFrost                     = ri.Cvar_Get("r_ppFrost",                     "0",   CVAR_ARCHIVE);   // [user 08-07] frost removed; cgame no longer publishes r_ppFrostAmt
		r_ppFrostAmt                  = ri.Cvar_Get("r_ppFrostAmt",                  "0",   0);   // cgame-published
		r_ppChromaticAberration       = ri.Cvar_Get("r_ppChromaticAberration",       "0",   CVAR_ARCHIVE);   // opt-in
		r_ppChromaticAberrationAmount = ri.Cvar_Get("r_ppChromaticAberrationAmount", "0.35", CVAR_ARCHIVE);
		r_ppFilmGrain                 = ri.Cvar_Get("r_ppFilmGrain",                 "0",   CVAR_ARCHIVE);   // opt-in
		r_ppFilmGrainAmount           = ri.Cvar_Get("r_ppFilmGrainAmount",           "0.35", CVAR_ARCHIVE);
		r_ppDizzyChroma               = ri.Cvar_Get("r_ppDizzyChroma",               "0.6",  CVAR_ARCHIVE);
	}

	if (!srcFbo || !tr.screenScratchFbo)
		return;

	// [user 2026-09-03] UNDERWATER VOLUME v3. The pass now READS THE DEPTH BUFFER, so the water
	// behaves like a volume with things at different distances inside it instead of a filter over
	// the whole picture. Three structural notes, all load-bearing:
	//
	//  * THIS IS THE ONE BLIT IN THIS FUNCTION THAT DOES NOT GO TO tr.screenScratchFbo, AND THAT
	//    IS DELIBERATE. Do not tidy it back into line with the blood / frost / chromab / grain
	//    blits below. Those four do not sample depth; this one does. tr.screenScratchFbo has
	//    tr.renderDepthImage bound as its DEPTH attachment (tr_fbo.c:314-317), and rendering into
	//    an FBO while sampling one of its own attachments is a rendering feedback loop with an
	//    undefined fetch. tr.globalFogFbo is the colour-only alias of the SAME colour image that
	//    exists for exactly this reason (tr_fbo.c:320-329), which is why the FastBlit back still
	//    reads the right pixels. RB_GlobalFog is the worked example.
	//    (It is also why this pass does NOT copy depth into tr.hdrDepthImage the way RB_HZMDof
	//    has to: DoF composites INTO srcFbo, we do not, so we get the depth for one bind.)
	//
	//  * The projection terms come from rb_viewProj, NOT rb_globalFog. rb_globalFog only latches
	//    them when farplane fog is active - six early returns sit above its assignment - so on an
	//    unfogged map it holds the LAST FOGGED MAP's matrix. See viewProjLatch_t in tr_local.h.
	//
	//  * The depth SAMPLER is assigned at program-init in tr_glsl.c and re-asserted here. An
	//    unassigned sampler defaults to unit 0 = the scene colour, which produces a
	//    plausible-looking wrong answer rather than a visible failure. smp= in the marker below
	//    reports the state as it ARRIVED (read before the re-assert), so the log can tell you the
	//    init line went missing even though the picture still looks right.
	if (r_ppUnderwaterFx->integer && r_ppUnderwater->value > 0.001f)
	{
		FBO_t   *uwDst;
		vec4_t   viewInfo, absorb, silt, params;
		float    vis, farClamp, blurPx;
		float    s0 = 0.075f, s1 = 0.155f, s2 = 0.135f;
		float    centerZw = -1.0f, centerDist = -1.0f;
		float    air, bpm, dtHeart;
		qboolean depthOk, announce;
		int      smpUnit, now;

		now      = ri.Milliseconds();
		announce = (now - s_uwLastActive > 5000) ? qtrue : qfalse;

		// [bug-2507] air 0..1, and the heart phase in cycles, integrated at bpm(air) =
		// 55 + 75*(1 - air) - the same formula the script's one-shot heartbeat uses, so picture
		// and audio agree without a per-beat message. Phase restarts on each submersion.
		air = r_ppUnderwaterAir->value;
		if (air < 0.0f) { air = 0.0f; } else if (air > 1.0f) { air = 1.0f; }
		bpm = 55.0f + 75.0f * (1.0f - air);
		if (announce || s_uwHeartMs == 0) { s_uwHeartMs = now; s_uwHeartPhase = 0.0f; }
		dtHeart = (now - s_uwHeartMs) * 0.001f;
		s_uwHeartMs = now;
		if (dtHeart < 0.0f) { dtHeart = 0.0f; } else if (dtHeart > 0.1f) { dtHeart = 0.1f; }
		s_uwHeartPhase += dtHeart * bpm / 60.0f;
		s_uwHeartPhase -= (float)(int)s_uwHeartPhase;   // keep in [0,1) so the fraction packs cleanly

		// Destination: the colour-only alias when we have it. If it is somehow absent we fall
		// back to screenScratchFbo, and that fallback is SAFE only because of the two steps
		// below, both of which must stay true together:
		//   (1) depthOk requires tr.globalFogFbo, so we bind tr.whiteImage rather than
		//       tr.renderDepthImage, and
		//   (2) with u_ViewInfo.z = 0 the shader never samples u_LevelsMap at all.
		// So no attachment of the bound draw FBO is ever sampled. Break either step and this
		// becomes the feedback loop the alias exists to avoid.
		uwDst   = tr.globalFogFbo ? tr.globalFogFbo : tr.screenScratchFbo;
		depthOk = (tr.globalFogFbo && tr.renderDepthImage && rb_viewProj.valid) ? qtrue : qfalse;

		vis = r_ppUnderwaterVis->value;
		if (vis < 32.0f) {
			vis = 32.0f;   // below this the absorption saturates inside the near plane
		}
		farClamp = vis * 6.0f;   // six e-foldings of green: T_g = 0.0025, i.e. solid silt

		// silt colour as a string so it can be dialled live. Any parse failure falls back to the
		// authored value rather than to whatever sscanf managed to fill in.
		if (sscanf(r_ppUnderwaterSilt->string, "%f %f %f", &s0, &s1, &s2) != 3) {
			s0 = 0.075f;
			s1 = 0.155f;
			s2 = 0.135f;
		}
		// blur radius in TEXELS of the SOURCE FBO - which is the space u_InvTexRes is in
		// (tr_fbo.c:601-602 divides by src->width/height), not the space glConfig.vidWidth is in.
		// Normalised so the look is resolution-independent: 9 texels at 1080p and the same
		// apparent softness at 1440p/4K. srcFbo is non-NULL - the function returns above if not.
		blurPx = r_ppUnderwaterBlur->value * 9.0f * ((float)srcFbo->height / 1080.0f);
		if (blurPx < 0.0f) {
			blurPx = 0.0f;
		}

		// ---- INDEPENDENT DEPTH CHECK, done BEFORE the pass so the log describes what the shader
		// is about to read. Same idiom as RB_GlobalFog debug block: bind srcFbo, read the raw
		// window depth at screen centre off the real depth attachment, rebind. qglReadPixels
		// stalls the pipe, so this runs once per SUBMERSION (about once per 17-second beat) and
		// otherwise only under r_ppUnderwaterDebug.
		if (announce || r_ppUnderwaterDebug->integer)
		{
			FBO_t *oldFbo = glState.currentFBO;

			FBO_Bind(srcFbo);
			qglReadPixels(srcBox[0] + srcBox[2] / 2, srcBox[1] + srcBox[3] / 2, 1, 1,
				GL_DEPTH_COMPONENT, GL_FLOAT, &centerZw);
			FBO_Bind(oldFbo);

			if (depthOk && centerZw >= 0.0f)
			{
				float denom = rb_viewProj.projMat10 + (2.0f * centerZw - 1.0f);

				if (denom > -1e-6f) {
					denom = -1e-6f;
				}

				centerDist = rb_viewProj.projMat14 / denom;

				if (centerDist < 0.0f) {
					centerDist = 0.0f;
				}
				if (centerDist > farClamp) {
					centerDist = farClamp;
				}
			}
		}

		// ---- READ THE SAMPLER BEFORE REPAIRING IT. This ordering is the whole diagnostic: it
		// reports the unit u_LevelsMap arrived pointing at, so a missing tr_glsl.c init line is
		// visible in the log even though the very next call papers over it for this frame.
		//   1  correct (TB_LEVELSMAP).
		//   0  the tr_glsl.c GLSL_SetUniformInt(UNIFORM_LEVELSMAP, ...) line is gone - put it back.
		//  -1  the shader has no u_LevelsMap declaration at all - depth cannot work, fix the GLSL.
		smpUnit = GLSL_GetUniformIntValue(&tr.underwaterShader, UNIFORM_LEVELSMAP);
		GLSL_SetUniformInt(&tr.underwaterShader, UNIFORM_LEVELSMAP, TB_LEVELSMAP);

		VectorSet4(viewInfo, rb_viewProj.projMat10, rb_viewProj.projMat14,
			depthOk ? 1.0f : 0.0f, (float)r_ppUnderwaterDebug->integer + s_uwHeartPhase * 0.499f);

		// per-channel extinction, 1/units. The RATIOS are fixed so the hue stays put while
		// r_ppUnderwaterVis moves the visibility: red 3.1x green (absorbed first and hardest),
		// blue 1.9x (silt scatters and absorbs blue - the Channel is green, not tropical).
		VectorSet4(absorb, 3.10f / vis, 1.00f / vis, 1.90f / vis, farClamp);
		VectorSet4(silt, s0, s1, s2, r_ppUnderwaterSiltBoost->value);
		VectorSet4(params, blurPx, r_ppUnderwaterParticles->value,
			r_ppUnderwaterShafts->value, r_ppUnderwaterRipple->value);

		// u_Color.w was a literal 1.0f (documented unused) - [bug-2507] it now carries AIR, and
		// the shader derives lack = 1 - w, so the default 1.0 changes nothing.
		VectorSet4(color, r_ppUnderwater->value, backEnd.refdef.floatTime, r_ppUnderwaterAmt->value, air);

		// FBO_Blit binds the colour on TB_COLORMAP itself and pushes only MVP / COLOR / INVTEXRES /
		// HZMPARAMS / AUTOEXPOSUREMINMAX / TONEMINAVGMAXLINEAR (tr_fbo.c:592-611). TMU1 and
		// UNIFORM_VIEWINFO / FOGDISTANCE / FOGCOLORMASK are untouched, so everything set here
		// survives into the draw. GLSL_SetUniform* are DSA (qglProgramUniform*EXT), addressed to
		// the named program, so setting them before FBO_Blit's internal bind is correct. Same
		// contract RB_GlobalFog and RB_HZMDof both rely on.
		// FBO_SetHzmParams is NOT automatic - FBO_BlitFromTexture pushes a file-static that the
		// last effect left behind unless we bracket the blit, exactly as RB_HZMDof does.
		GL_BindToTMU(depthOk ? R_MsaaDepthMinMaxOr(tr.renderDepthImage) : tr.whiteImage, TB_LEVELSMAP);   // HZM MSAA P2b
		GLSL_SetUniformVec4(&tr.underwaterShader, UNIFORM_VIEWINFO,     viewInfo);
		GLSL_SetUniformVec4(&tr.underwaterShader, UNIFORM_FOGDISTANCE,  absorb);
		GLSL_SetUniformVec4(&tr.underwaterShader, UNIFORM_FOGCOLORMASK, silt);
		{
			// HZM [omahawater] under Omaha's surface inside a blood cloud: a red-brown haze by the cloud's density at the
			// eye (tr_hzm_water.c RB_HZMWaterBloodNear, 0 off Omaha and with r_hzmWaterBlood 0; underwater_fp step 6b)
			extern float RB_HZMWaterBloodNear( void );
			vec4_t bloodEye;
			VectorSet4(bloodEye, 0.0f, 0.0f, 0.0f, RB_HZMWaterBloodNear());
			GLSL_SetUniformVec4(&tr.underwaterShader, UNIFORM_HZMBLOOD0, bloodEye);
		}
		FBO_SetHzmParams(params);

		FBO_Blit(srcFbo, srcBox, NULL, uwDst, srcBox, &tr.underwaterShader, color, 0);

		FBO_SetHzmParams(NULL);

		FBO_FastBlit(uwDst, srcBox, srcFbo, srcBox, GL_COLOR_BUFFER_BIT, GL_NEAREST);

		// ^~^~^ MARKER. One line per SUBMERSION, not per frame: the pass has to have been idle
		// for 5s to re-announce. That gives a log census exactly one row for the Omaha ramp beat
		// (and one per swim), which is the whole point - three systems were mis-diagnosed as
		// absent today purely because they printed nothing.
		//
		// THE THREE FIELDS THAT PROVE THE PASS IS REALLY DEPTH-DRIVEN, and each proves a
		// different link in the chain, which is why none of them can be dropped:
		//   depth=      the PROJECTION latch (rb_viewProj.valid) and the FBO alias exist
		//   smp=        the SAMPLER points at the depth image and not at the scene colour
		//   centerDist= the DEPTH BUFFER holds real geometry, reconstructed on the CPU from the
		//               same two projection terms, so it is an independent check and not an echo
		if (announce)
		{
			ri.Printf(PRINT_ALL,
				"^~^~^ UWFX v3 enter amt=%.3f depth=%d smp=%d vis=%.0f blurpx=%.2f part=%.2f "
				"shaft=%.2f silt=%.3f %.3f %.3f P10=%.4f P14=%.1f centerZw=%.7f centerDist=%.1f air=%.2f\n",
				r_ppUnderwater->value, depthOk ? 1 : 0, smpUnit, vis, blurPx,
				r_ppUnderwaterParticles->value, r_ppUnderwaterShafts->value,
				s0, s1, s2, rb_viewProj.projMat10, rb_viewProj.projMat14,
				centerZw, centerDist, air);
		}

		s_uwLastActive = now;

		// r_ppUnderwaterDebug additionally logs at 1 Hz, with the three transmittances worked out
		// at the centre distance. Red must always be the smallest of the three and the gap must
		// widen with distance; three equal numbers mean absorption is not working.
		if (r_ppUnderwaterDebug->integer && now >= s_uwNextLog)
		{
			ri.Printf(PRINT_ALL,
				"^~^~^ UWFX debug centerZw=%.7f centerDist=%.1f T=%.3f %.3f %.3f murk=%.3f air=%.2f bpm=%.0f\n",
				centerZw, centerDist,
				exp(-(3.10f / vis) * centerDist),
				exp(-(1.00f / vis) * centerDist),
				exp(-(1.90f / vis) * centerDist),
				1.0 - exp(-(1.00f / vis) * centerDist), air, bpm);

			s_uwNextLog = now + 1000;
		}
	}

	// [bug-2360] blood on the lens. AFTER the underwater pass on purpose: if you are hit at the ramp
	// and then thrown into the water, the blood is on the glass and the water is between you and the
	// world, so the water must not tint the blood - it sits on top of it.
	if (r_ppBloodFx->integer && r_ppBlood->value > 0.001f)
	{
		float  now     = (float)backEnd.refdef.floatTime;
		float  bh      = (srcBox && srcBox[3]) ? (float)srcBox[3] : (float)glConfig.vidHeight;
		float  bw      = (srcBox && srcBox[2]) ? (float)srcBox[2] : (float)glConfig.vidWidth;
		float  bAspect = (bh > 0.0f) ? (bw / bh) : 1.7778f;
		float  age;
		vec4_t bparams;

		// [2026-09-03] THE AGE EPOCH. The shader used to receive backEnd.refdef.floatTime and
		// drive its runs off it - which is ABSOLUTE LEVEL TIME (tr_local.h, tr.refdef.time/1000).
		// Measured: only 3 of the 14 old drops had a meaningful run coefficient, they were the
		// three LARGEST, and by 300 s of uptime all three had been pushed off the TOP of the
		// screen (they ran up), taking any-trace coverage from 15.49% to 8.04%. So the effect
		// silently lost exactly the drops that were meant to dominate, and it looked different
		// every session depending on how long the map had been up.
		//
		// r_ppBlood only ever RISES when the script pokes it - cg_view.c raises on a poke and
		// then decays monotonically - so a rise IS the landing event. Stamp an epoch there and
		// hand the shader an AGE. floatTime going backwards means the map changed, so re-stamp on
		// that too. All of this is renderer-side on purpose: it keeps this a renderer-only ship.
		if (r_ppBlood->value > s_bloodPrev + 0.0005f || now < s_bloodEpoch) {
			s_bloodEpoch = now;
			s_bloodMark  = 0;
		}
		s_bloodPrev = r_ppBlood->value;

		age = now - s_bloodEpoch;
		if (age < 0.0f) { age = 0.0f; }

		// One marker per blood event, in the CLIENT log. Its ABSENCE is also the detector for a
		// half-applied patch: no LENSBLOOD line means this hunk did not land and the shader is
		// running on its own fallback path.
		if (!s_bloodMark) {
			s_bloodMark = 1;
			ri.Printf(PRINT_ALL,
				"^~^~^ LENSBLOOD amt=%.3f master=%.2f aspect=%.3f refract=%.2f run=%.2f scale=%.2f uw=%.2f\n",
				r_ppBlood->value, r_ppBloodAmt->value, bAspect, r_ppBloodRefract->value,
				r_ppBloodRun->value, r_ppBloodScale->value, r_ppUnderwater->value);
		}

		// u_Color.y is now AGE, not floatTime. u_Color.w carries the submersion so the shader can
		// kill the specular and sluice the film while you are under. Nothing else reads either.
		VectorSet4(color, r_ppBlood->value, age, r_ppBloodAmt->value, r_ppUnderwater->value);

		// aspect + the three knobs ride the spare vec4. Set before the blit and cleared after,
		// the same discipline RB_HZMDoF uses at tr_postprocess.c:1390/1395 - shaders that do not
		// declare u_HzmParams resolve it to -1 and the set is a no-op (tr_fbo.c:506-513, :611).
		VectorSet4(bparams, bAspect, r_ppBloodRefract->value, r_ppBloodRun->value,
			r_ppBloodScale->value);
		FBO_SetHzmParams(bparams);
		FBO_Blit(srcFbo, srcBox, NULL, tr.screenScratchFbo, srcBox, &tr.bloodSpatterShader, color, 0);
		FBO_SetHzmParams(NULL);
		FBO_FastBlit(tr.screenScratchFbo, srcBox, srcFbo, srcBox, GL_COLOR_BUFFER_BIT, GL_NEAREST);
	}

	if (r_ppFrost->integer && r_ppFrostAmt->value > 0.001f)
	{
		VectorSet4(color, r_ppFrostAmt->value, backEnd.refdef.floatTime, 0.0f, 1.0f);
		FBO_Blit(srcFbo, srcBox, NULL, tr.screenScratchFbo, srcBox, &tr.frostShader, color, 0);
		FBO_FastBlit(tr.screenScratchFbo, srcBox, srcFbo, srcBox, GL_COLOR_BUFFER_BIT, GL_NEAREST);
	}

	// [user 07-28 / bug-1233] Chromatic aberration has TWO independent sources that share one blit:
	//   * r_ppChromaticAberration - the flat artistic look, opt-in, off by default.
	//   * r_ppDizzyChroma         - injury. Colour fringing rises with the SAME 0..1 hurt factor that
	//                               drives the dizzy double-vision, so the two effects stay in lockstep
	//                               as the player bleeds down toward DBNO instead of drifting apart.
	// The injury term is deliberately NOT gated behind r_ppChromaticAberration: that cvar means "I want
	// aberration all the time", and requiring it would force an always-on fringe just to get the injury
	// cue. They sum, so someone running both gets base fringing that worsens as they get hurt.
	aberr = 0.0f;
	if (r_ppChromaticAberration->integer) {
		aberr = r_ppChromaticAberrationAmount->value;
	}
	if (r_ppDizzyChroma->value > 0.0001f) {
		aberr += RB_HZMDizzyAmount() * r_ppDizzyChroma->value;
	}
	if (aberr > 2.0f) {
		aberr = 2.0f;   // past ~2 the channels separate far enough to read as a broken frame, not an injury
	}

	if (aberr > 0.0001f)
	{
		VectorSet4(color, aberr * 0.02f, 0.0f, 0.0f, 1.0f);
		FBO_Blit(srcFbo, srcBox, NULL, tr.screenScratchFbo, srcBox, &tr.chromabShader, color, 0);
		FBO_FastBlit(tr.screenScratchFbo, srcBox, srcFbo, srcBox, GL_COLOR_BUFFER_BIT, GL_NEAREST);
	}

	if (r_ppFilmGrain->integer && r_ppFilmGrainAmount->value > 0.0001f)
	{
		VectorSet4(color, r_ppFilmGrainAmount->value, backEnd.refdef.floatTime, 0.0f, 1.0f);
		FBO_Blit(srcFbo, srcBox, NULL, tr.screenScratchFbo, srcBox, &tr.filmgrainShader, color, 0);
		FBO_FastBlit(tr.screenScratchFbo, srcBox, srcFbo, srcBox, GL_COLOR_BUFFER_BIT, GL_NEAREST);
	}
}

// HZM coop - visual filters (r_ppFilter 1..HZM_NUM_FILTERS, r_ppFilterStrength). The client's KP* / KP/ and
// the `filter` command set r_ppFilter; names in qcommon/hzm_filters.h. Same look as gl1's FILTER_FS.
void RB_HZMFilter(FBO_t *srcFbo, ivec4_t srcBox)
{
	static cvar_t *r_ppFilter = NULL, *r_ppFilterStrength = NULL;
	vec4_t         color;
	float          aspect;

	if (!r_ppFilter) {
		r_ppFilter         = ri.Cvar_Get("r_ppFilter",         "0", 0);
		r_ppFilterStrength = ri.Cvar_Get("r_ppFilterStrength", "1", CVAR_ARCHIVE);
	}
	if (r_ppFilter->integer <= 0 || r_ppFilter->integer > 13 || // [v1.10.62] HZM_NUM_FILTERS
	    !srcFbo || !tr.screenScratchFbo
	    || !tr.hzmFilterShader.program || r_ppFilterStrength->value <= 0.0f) {
		return;
	}
	aspect = (srcBox[3] > 0) ? (float)srcBox[2] / (float)srcBox[3] : 1.7778f;
	VectorSet4(color, (float)r_ppFilter->integer, backEnd.refdef.floatTime, r_ppFilterStrength->value, aspect);
	{
		// HZM coop [v1.10.59] a photo / tiled render's tile: the vignette and grain belong to the whole picture
		vec4_t vi = {0.0f, 0.0f, 1.0f, 0.0f};
		if (r_photoTiles && r_photoTiles->integer > 1) {
			int pn = r_photoTiles->integer;
			vi[0] = (float)r_photoTileX->integer;
			vi[1] = (float)(pn - 1 - r_photoTileY->integer);
			vi[2] = 1.0f / pn;
		}
		GLSL_BindProgram(&tr.hzmFilterShader);
		GLSL_SetUniformVec4(&tr.hzmFilterShader, UNIFORM_VIEWINFO, vi);
	}
	FBO_Blit(srcFbo, srcBox, NULL, tr.screenScratchFbo, srcBox, &tr.hzmFilterShader, color, 0);
	FBO_FastBlit(tr.screenScratchFbo, srcBox, srcFbo, srcBox, GL_COLOR_BUFFER_BIT, GL_NEAREST);
}
