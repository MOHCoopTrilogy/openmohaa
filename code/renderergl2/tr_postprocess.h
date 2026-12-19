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

#ifndef TR_POSTPROCESS_H
#define TR_POSTPROCESS_H

#include "tr_fbo.h"

void RB_ToneMap(FBO_t *hdrFbo, ivec4_t hdrBox, FBO_t *ldrFbo, ivec4_t ldrBox, int autoExposure, qboolean skipLevels);
void RB_ToneMapMeasureLevels(FBO_t *hdrFbo, ivec4_t hdrBox);   // HZM: auto-exposure measure, split so mode-1 bloom can run it early
qboolean RB_HZMDiscRampBind(void);       // HZM fl-linear-eng [.107]: the disc's display ramp bound on TB_SPECULARMAP (qtrue = apply it)
void     RB_HZMDiscLinearPass(FBO_t *fbo);   // HZM fl-linear-eng [.107]: the linear transform without the tone pass (pp 0 / hdr 0)
qboolean RB_HZMDiscLinear(void);         // HZM fl-linear-eng: a converted disc map on the linear path (also gates the tone pass, .107)
qboolean RB_HZMToneUsesGrade(void);      // HZM: is the ACES grade (tonemap_hzm) the active tone pass this frame?
qboolean RB_HZMNightGradeActive(void);   // HZM: is the non-archived coop night grade layer non-identity?
void RB_GlobalFog(FBO_t *srcFbo, ivec4_t srcBox, FBO_t *dstFbo, ivec4_t dstBox);
void RB_HZMSsao(FBO_t *srcFbo, ivec4_t srcBox);    // HZM gl1-parity SSAO GENERATION (r_ppSSAO); head of the post chain, before the AO composite
void RB_HZMBloom(FBO_t *srcFbo, ivec4_t srcBox);   // HZM gl1-parity bloom (r_ppBloom), runs before the tone stage
void RB_HZMZoneMix(FBO_t *srcFbo, ivec4_t srcBox);   // HZM coop: the original's per-zone bloom mix (r_ppZoneMix, 0 = off)
void RB_HZMDof(FBO_t *srcFbo, ivec4_t srcBox);     // HZM gl1-parity depth of field (r_ppDoF), runs before bloom
void RB_HZMScreenFx(FBO_t *srcFbo, ivec4_t srcBox); // HZM gl1-parity FXAA + sharpen + rain-on-lens, after the tone stage
void RB_HZMExtraFx(FBO_t *srcFbo, ivec4_t srcBox);  // HZM NEW: underwater, frost, chromatic aberration, film grain - after RB_HZMScreenFx
void RB_HZMFilter(FBO_t *srcFbo, ivec4_t srcBox);   // HZM coop - visual filters (r_ppFilter), after the scope
void RB_HZMScope(FBO_t *srcFbo, ivec4_t srcBox);    // HZM coop [bug-3462] modern scope optics, last in the chain (tr_hzm_scope.c)
void RB_HZMScopeLive(qboolean live);                // HZM coop [bug-3462] publishes r_ppScopeLive on change
void RB_HzmDemoFxHdr(FBO_t *srcFbo, ivec4_t srcBox);     // HZM coop [demo-fx] demo depth of field + motion blur (tr_hzm_demofx.c)
void RB_HzmDemoFxLdr(FBO_t *srcFbo, ivec4_t srcBox);     // HZM coop [demo-fx] demo outlines
void RB_HzmDemoFxAccum(FBO_t *srcFbo, ivec4_t srcBox);   // HZM coop [demo-fx] F10 sub-frame average
void RB_HzmPipComposite(FBO_t *dst, qboolean toneMap);   // HZM coop [demo-pip] the corner view, last of the post chain
void RB_HZMLensComposite(FBO_t *srcFbo, ivec4_t srcBox);               // HZM coop [scopes1025] HDR composite, top of the post chain
void R_HzmLensPublishLive(qboolean live);                              // HZM coop [scopes1025] publishes r_ppScopePipLive on change
qboolean R_HzmLensStateSelected(void);                                  // HZM coop [scopehold] cgame chose the picture-in-picture scope (raise / lower included)
qboolean R_HzmLensStateWantsPip(void);                                  // HZM coop [scopes1025] r_ppScopeState carries a lens fov
void RB_BokehBlur(FBO_t *src, ivec4_t srcBox, FBO_t *dst, ivec4_t dstBox, float blur);
void RB_SunRays(FBO_t *srcFbo, ivec4_t srcBox, FBO_t *dstFbo, ivec4_t dstBox);
void RB_GaussianBlur(FBO_t *srcFbo, FBO_t *dstFbo, float blur);
void RB_RenderScaleResample(FBO_t *src);   // HZM render scale + FSR 1: resample SCENE -> DISPLAY, then optional RCAS

#endif
