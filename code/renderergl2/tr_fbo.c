/*
===========================================================================
Copyright (C) 2006 Kirk Barnes
Copyright (C) 2006-2008 Robert Beckebans <trebor_7@users.sourceforge.net>

This file is part of XreaL source code.

XreaL source code is free software; you can redistribute it
and/or modify it under the terms of the GNU General Public License as
published by the Free Software Foundation; either version 2 of the License,
or (at your option) any later version.

XreaL source code is distributed in the hope that it will be
useful, but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with XreaL source code; if not, write to the Free Software
Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA  02110-1301  USA
===========================================================================
*/
// tr_fbo.c
#include "tr_local.h"

#include "tr_dsa.h"

/*
=============
R_CheckFBO
=============
*/
qboolean R_CheckFBO(const FBO_t * fbo)
{
	GLenum code = qglCheckNamedFramebufferStatusEXT(fbo->frameBuffer, GL_FRAMEBUFFER);

	if(code == GL_FRAMEBUFFER_COMPLETE)
		return qtrue;

	// an error occurred
	switch (code)
	{
		case GL_FRAMEBUFFER_UNSUPPORTED:
			ri.Printf(PRINT_WARNING, "R_CheckFBO: (%s) Unsupported framebuffer format\n", fbo->name);
			break;

		case GL_FRAMEBUFFER_INCOMPLETE_ATTACHMENT:
			ri.Printf(PRINT_WARNING, "R_CheckFBO: (%s) Framebuffer incomplete attachment\n", fbo->name);
			break;

		case GL_FRAMEBUFFER_INCOMPLETE_MISSING_ATTACHMENT:
			ri.Printf(PRINT_WARNING, "R_CheckFBO: (%s) Framebuffer incomplete, missing attachment\n", fbo->name);
			break;

		case GL_FRAMEBUFFER_INCOMPLETE_DRAW_BUFFER:
			ri.Printf(PRINT_WARNING, "R_CheckFBO: (%s) Framebuffer incomplete, missing draw buffer\n", fbo->name);
			break;

		case GL_FRAMEBUFFER_INCOMPLETE_READ_BUFFER:
			ri.Printf(PRINT_WARNING, "R_CheckFBO: (%s) Framebuffer incomplete, missing read buffer\n", fbo->name);
			break;

		case GL_FRAMEBUFFER_INCOMPLETE_MULTISAMPLE:
			ri.Printf(PRINT_WARNING, "R_CheckFBO: (%s) Framebuffer incomplete multisample\n", fbo->name);
			break;

		default:
			ri.Printf(PRINT_WARNING, "R_CheckFBO: (%s) unknown error 0x%X\n", fbo->name, code);
			break;
	}

	return qfalse;
}

/*
============
FBO_Create
============
*/
FBO_t          *FBO_Create(const char *name, int width, int height)
{
	FBO_t          *fbo;

	if(strlen(name) >= MAX_QPATH)
	{
		ri.Error(ERR_DROP, "FBO_Create: \"%s\" is too long", name);
	}

	if(width <= 0 || width > glRefConfig.maxRenderbufferSize)
	{
		ri.Error(ERR_DROP, "FBO_Create: bad width %i", width);
	}

	if(height <= 0 || height > glRefConfig.maxRenderbufferSize)
	{
		ri.Error(ERR_DROP, "FBO_Create: bad height %i", height);
	}

	if(tr.numFBOs == MAX_FBOS)
	{
		ri.Error(ERR_DROP, "FBO_Create: MAX_FBOS hit");
	}

	fbo = tr.fbos[tr.numFBOs] = ri.Hunk_Alloc(sizeof(*fbo), h_low);
	Q_strncpyz(fbo->name, name, sizeof(fbo->name));
	fbo->index = tr.numFBOs++;
	fbo->width = width;
	fbo->height = height;

	qglGenFramebuffers(1, &fbo->frameBuffer);

	return fbo;
}

/*
=================
FBO_CreateBuffer
=================
*/
void FBO_CreateBuffer(FBO_t *fbo, int format, int index, int multisample)
{
	uint32_t *pRenderBuffer;
	GLenum attachment;
	qboolean absent;

	switch(format)
	{
		case GL_RGB:
		case GL_RGBA:
		case GL_RGB8:
		case GL_RGBA8:
		case GL_RGB16F_ARB:
		case GL_RGBA16F_ARB:
		case GL_RGB32F_ARB:
		case GL_RGBA32F_ARB:
			fbo->colorFormat = format;
			pRenderBuffer = &fbo->colorBuffers[index];
			attachment = GL_COLOR_ATTACHMENT0 + index;
			break;

		case GL_DEPTH_COMPONENT:
		case GL_DEPTH_COMPONENT16_ARB:
		case GL_DEPTH_COMPONENT24_ARB:
		case GL_DEPTH_COMPONENT32_ARB:
			fbo->depthFormat = format;
			pRenderBuffer = &fbo->depthBuffer;
			attachment = GL_DEPTH_ATTACHMENT;
			break;

		case GL_STENCIL_INDEX:
		case GL_STENCIL_INDEX1:
		case GL_STENCIL_INDEX4:
		case GL_STENCIL_INDEX8:
		case GL_STENCIL_INDEX16:
			fbo->stencilFormat = format;
			pRenderBuffer = &fbo->stencilBuffer;
			attachment = GL_STENCIL_ATTACHMENT;
			break;

		case GL_DEPTH_STENCIL:
		case GL_DEPTH24_STENCIL8:
			fbo->packedDepthStencilFormat = format;
			pRenderBuffer = &fbo->packedDepthStencilBuffer;
			attachment = 0; // special for stencil and depth
			break;

		default:
			ri.Printf(PRINT_WARNING, "FBO_CreateBuffer: invalid format %d\n", format);
			return;
	}

	absent = *pRenderBuffer == 0;
	if (absent) {
		qglGenRenderbuffers(1, pRenderBuffer);

		// workaround AMD Windows driver requiring bind to create renderbuffer
		GL_BindRenderbuffer(*pRenderBuffer);
	}

	if (multisample && glRefConfig.framebufferMultisample)
		qglNamedRenderbufferStorageMultisampleEXT(*pRenderBuffer, multisample, format, fbo->width, fbo->height);
	else
		qglNamedRenderbufferStorageEXT(*pRenderBuffer, format, fbo->width, fbo->height);

	if(absent)
	{
		if (attachment == 0)
		{
			qglNamedFramebufferRenderbufferEXT(fbo->frameBuffer, GL_DEPTH_ATTACHMENT,   GL_RENDERBUFFER, *pRenderBuffer);
			qglNamedFramebufferRenderbufferEXT(fbo->frameBuffer, GL_STENCIL_ATTACHMENT, GL_RENDERBUFFER, *pRenderBuffer);
		}
		else
		{
			qglNamedFramebufferRenderbufferEXT(fbo->frameBuffer, attachment, GL_RENDERBUFFER, *pRenderBuffer);
		}
	}
}


/*
=================
FBO_AttachImage
=================
*/
void FBO_AttachImage(FBO_t *fbo, image_t *image, GLenum attachment, GLuint cubemapside)
{
	GLenum target = GL_TEXTURE_2D;
	int index;

	if (image->flags & IMGFLAG_CUBEMAP)
		target = GL_TEXTURE_CUBE_MAP_POSITIVE_X_ARB + cubemapside;
	else if (image->flags & IMGFLAG_MULTISAMPLE)
		target = GL_TEXTURE_2D_MULTISAMPLE;   // HZM gl2 MSAA (plan P2a): the new path's scene textures

	qglNamedFramebufferTexture2DEXT(fbo->frameBuffer, attachment, target, image->texnum, 0);
	index = attachment - GL_COLOR_ATTACHMENT0;
	if (index >= 0 && index <= 15)
		fbo->colorImage[index] = image;
}


/*
============
FBO_Bind
============
*/
void FBO_Bind(FBO_t * fbo)
{
	if (!glRefConfig.framebufferObject)
	{
		ri.Printf(PRINT_WARNING, "FBO_Bind() called without framebuffers enabled!\n");
		return;
	}

	if (glState.currentFBO == fbo)
		return;
		
	if (r_logFile->integer)
	{
		// don't just call LogComment, or we will get a call to va() every frame!
		GLimp_LogComment(va("--- FBO_Bind( %s ) ---\n", fbo ? fbo->name : "NULL"));
	}

	GL_BindFramebuffer(GL_FRAMEBUFFER, fbo ? fbo->frameBuffer : 0);
	glState.currentFBO = fbo;
}

/*
============
FBO_Init
============
*/
void FBO_Init(void)
{
	int             i;
	int             hdrFormat, multisample = 0;

	ri.Printf(PRINT_ALL, "------- FBO_Init -------\n");

	if(!glRefConfig.framebufferObject)
		return;

	tr.numFBOs = 0;

	GL_CheckErrors();

	R_IssuePendingRenderCommands();

	hdrFormat = GL_RGBA8;
	if (r_hdr->integer && glRefConfig.textureFloat)
		hdrFormat = GL_RGBA16F_ARB;

	// HZM gl2 MSAA (plan P2a, ME-F1): this block is today's legacy code verbatim - including the write-back that
	// turns an unsupported value into an archived 0. The new path (r_msaaOverride numeric, tr_msaa.c) never reads
	// or writes r_ext_framebuffer_multisample: its count is tr.msaaSamples, decided by R_DecideMsaa.
	if (!tr.msaaNewPath)
	{
		if (glRefConfig.framebufferMultisample)
			qglGetIntegerv(GL_MAX_SAMPLES, &multisample);

		if (r_ext_framebuffer_multisample->integer < multisample)
			multisample = r_ext_framebuffer_multisample->integer;

		if (multisample < 2 || !glRefConfig.framebufferBlit)
			multisample = 0;

		if (multisample != r_ext_framebuffer_multisample->integer)
			ri.Cvar_SetValue("r_ext_framebuffer_multisample", (float)multisample);
	}
	
	// HZM render scale (r_renderScale): the world scene + post chain render into tr.sceneFbo at
	// SCENE size (tr.renderImage was sized to round(vid * scale) in R_CreateBuiltinImages), while
	// tr.renderFbo is the DISPLAY-size target that carries the 2D/HUD and the present. Only create
	// these if we need to resolve MSAA or do HDR; otherwise render straight to the screen
	// (tr.sceneFbo = tr.renderFbo = NULL) and render scale is a no-op.
	if (multisample && glRefConfig.framebufferMultisample)
	{
		tr.sceneFbo = FBO_Create("_scene", tr.renderImage->width, tr.renderImage->height);
		FBO_CreateBuffer(tr.sceneFbo, hdrFormat, 0, multisample);
		FBO_CreateBuffer(tr.sceneFbo, GL_DEPTH_COMPONENT24, 0, multisample);
		R_CheckFBO(tr.sceneFbo);

		tr.msaaResolveFbo = FBO_Create("_msaaResolve", tr.renderImage->width, tr.renderImage->height);
		FBO_AttachImage(tr.msaaResolveFbo, tr.renderImage, GL_COLOR_ATTACHMENT0, 0);
		FBO_AttachImage(tr.msaaResolveFbo, tr.renderDepthImage, GL_DEPTH_ATTACHMENT, 0);
		R_CheckFBO(tr.msaaResolveFbo);
	}
	else if (R_MsaaInitSceneFbos(hdrFormat))
	{
		// HZM gl2 MSAA (plan P2a): the new path at >= 2 samples - sceneFbo is the multisample-TEXTURE target and
		// msaaResolveFbo its single-sample resolve (renderImage + renderDepthImage), as on the legacy path. At 0,
		// or after the F9 fallback, it returns qfalse and the MSAA-0 branch below runs unchanged. Legacy: qfalse.
	}
	else if (r_hdr->integer)
	{
		tr.sceneFbo = FBO_Create("_scene", tr.renderImage->width, tr.renderImage->height);
		FBO_AttachImage(tr.sceneFbo, tr.renderImage, GL_COLOR_ATTACHMENT0, 0);
		FBO_AttachImage(tr.sceneFbo, tr.renderDepthImage, GL_DEPTH_ATTACHMENT, 0);
		R_CheckFBO(tr.sceneFbo);
	}

	// The display target. When the scene is scaled (and we have a scene FBO), renderFbo is a
	// separate DISPLAY-size RGBA8 FBO with its own depth (for RDF_NOWORLDMODEL / RDF_HUD 3D that
	// still render at display size), plus a display-size scratch that the final resample / RCAS
	// ping through. At scale 1.0 renderFbo simply ALIASES sceneFbo, so every renderFbo reference in
	// the 2D / present / screenshot / MSAA-resolve paths keeps its exact meaning (byte-identical).
	// HZM gl2 MSAA (plan P2a, MH-C12): the new path at >= 2 samples splits the same way (tr.displaySplit), so the
	// HUD/2D and the present are never multisampled; its display scratch exists only when scaled (RCAS). With
	// displaySplit 0 this is exactly the render-scale condition (both display images exist whenever it is scaled).
	if ((tr.renderScaleActive || tr.displaySplit) && tr.sceneFbo && tr.displayImage)
	{
		tr.renderFbo = FBO_Create("_render", tr.displayImage->width, tr.displayImage->height);
		FBO_AttachImage(tr.renderFbo, tr.displayImage, GL_COLOR_ATTACHMENT0, 0);
		FBO_CreateBuffer(tr.renderFbo, GL_DEPTH_COMPONENT24, 0, 0);
		R_CheckFBO(tr.renderFbo);

		if (tr.displayScratchImage)
		{
			tr.displayScratchFbo = FBO_Create("_displayScratch", tr.displayScratchImage->width, tr.displayScratchImage->height);
			FBO_AttachImage(tr.displayScratchFbo, tr.displayScratchImage, GL_COLOR_ATTACHMENT0, 0);
			R_CheckFBO(tr.displayScratchFbo);
		}
	}
	else
	{
		tr.renderFbo = tr.sceneFbo;
	}

	// clear render buffer
	// this fixes the corrupt screen bug with r_hdr 1 on older hardware
	if (tr.renderFbo)
	{
		GL_BindFramebuffer(GL_FRAMEBUFFER, tr.renderFbo->frameBuffer);
		qglClear( GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT );
	}
	// HZM render scale: also clear the scene FBO when it is a distinct buffer from renderFbo.
	if (tr.sceneFbo && tr.sceneFbo != tr.renderFbo)
	{
		GL_BindFramebuffer(GL_FRAMEBUFFER, tr.sceneFbo->frameBuffer);
		qglClear( GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT );
	}

	if (tr.screenScratchImage)
	{
		tr.screenScratchFbo = FBO_Create("screenScratch", tr.screenScratchImage->width, tr.screenScratchImage->height);
		FBO_AttachImage(tr.screenScratchFbo, tr.screenScratchImage, GL_COLOR_ATTACHMENT0, 0);
		FBO_AttachImage(tr.screenScratchFbo, tr.renderDepthImage, GL_DEPTH_ATTACHMENT, 0);
		R_CheckFBO(tr.screenScratchFbo);

		// HZM gl2 fog parity: colour-only alias of the same scratch image. The global-fog
		// post pass SAMPLES tr.renderDepthImage, and every other full-size FBO (renderFbo,
		// msaaResolveFbo, screenScratchFbo, sunRaysFbo) has that very image bound as its
		// depth attachment - rendering into one of those while sampling it is a rendering
		// feedback loop and the fetched depth is undefined. Writing through this alias
		// instead keeps the destination colour identical (same image) with no depth
		// attachment, so the depth fetch is always well defined.
		tr.globalFogFbo = FBO_Create("globalFog", tr.screenScratchImage->width, tr.screenScratchImage->height);
		FBO_AttachImage(tr.globalFogFbo, tr.screenScratchImage, GL_COLOR_ATTACHMENT0, 0);
		R_CheckFBO(tr.globalFogFbo);
	}

	if (tr.sunRaysImage)
	{
		tr.sunRaysFbo = FBO_Create("_sunRays", tr.renderDepthImage->width, tr.renderDepthImage->height);
		FBO_AttachImage(tr.sunRaysFbo, tr.sunRaysImage, GL_COLOR_ATTACHMENT0, 0);
		FBO_AttachImage(tr.sunRaysFbo, tr.renderDepthImage, GL_DEPTH_ATTACHMENT, 0);
		R_CheckFBO(tr.sunRaysFbo);
	}

	if (MAX_DRAWN_PSHADOWS && tr.pshadowMaps[0])
	{
		for( i = 0; i < MAX_DRAWN_PSHADOWS; i++)
		{
			tr.pshadowFbos[i] = FBO_Create(va("_shadowmap%d", i), tr.pshadowMaps[i]->width, tr.pshadowMaps[i]->height);
			// FIXME: this next line wastes 16mb with 16x512x512 sun shadow maps, skip if OpenGL 4.3+ or ARB_framebuffer_no_attachments
			FBO_CreateBuffer(tr.pshadowFbos[i], GL_RGBA8, 0, 0);
			FBO_AttachImage(tr.pshadowFbos[i], tr.pshadowMaps[i], GL_DEPTH_ATTACHMENT, 0);
			R_CheckFBO(tr.pshadowFbos[i]);
		}
	}

	if (tr.sunShadowDepthImage[0])
	{
		// HZM gl2 (plan P1b, r_shadowFboDummy, flags 0, read at R_Init; 1 = today). The RGBA8 renderbuffer below
		// is a full-size colour DUMMY nothing ever reads (r_shadowDebug blits the depth textures): at
		// r_shadowMapSize 4096 that is 4 x 64 MiB = 256 MiB of VRAM. At 0 the cascade FBOs are depth-only, with
		// DrawBuffer/ReadBuffer NONE so they are complete on strict drivers. Kept on Intel (the reason for the
		// FIXME), and re-added on any FBO whose completeness check fails without it.
		qboolean shadowDummy = (qboolean)( !r_shadowFboDummy || r_shadowFboDummy->integer || glRefConfig.intelGraphics );

		for (i = 0; i < 4; i++)
		{
			tr.sunShadowFbo[i] = FBO_Create("_sunshadowmap", tr.sunShadowDepthImage[i]->width, tr.sunShadowDepthImage[i]->height);
			// FIXME: this next line wastes 16mb with 4x1024x1024 sun shadow maps, skip if OpenGL 4.3+ or ARB_framebuffer_no_attachments
			// This at least gets sun shadows working on older GPUs (Intel)
			if (shadowDummy)
			{
				FBO_CreateBuffer(tr.sunShadowFbo[i], GL_RGBA8, 0, 0);
				FBO_AttachImage(tr.sunShadowFbo[i], tr.sunShadowDepthImage[i], GL_DEPTH_ATTACHMENT, 0);
				R_CheckFBO(tr.sunShadowFbo[i]);
			}
			else
			{
				FBO_AttachImage(tr.sunShadowFbo[i], tr.sunShadowDepthImage[i], GL_DEPTH_ATTACHMENT, 0);
				GL_BindFramebuffer(GL_FRAMEBUFFER, tr.sunShadowFbo[i]->frameBuffer);
				qglDrawBuffer(GL_NONE);
				R_GfxReadBuffer(GL_NONE);
				if (!R_CheckFBO(tr.sunShadowFbo[i]))
				{
					ri.Printf(PRINT_ALL, "^~^~^ GFX shadow FBO %d incomplete without its colour dummy - re-adding it\n", i);
					qglDrawBuffer(GL_COLOR_ATTACHMENT0);
					R_GfxReadBuffer(GL_COLOR_ATTACHMENT0);
					FBO_CreateBuffer(tr.sunShadowFbo[i], GL_RGBA8, 0, 0);
					R_CheckFBO(tr.sunShadowFbo[i]);
				}
			}
		}
		if (!shadowDummy)
		{
			ri.Printf(PRINT_ALL, "^~^~^ GFX shadow FBOs depth-only (r_shadowFboDummy 0): %d x %dx%d colour dummies not allocated\n",
				4, tr.sunShadowDepthImage[0]->width, tr.sunShadowDepthImage[0]->height);
		}
	}

	if (tr.screenShadowImage)
	{
		tr.screenShadowFbo = FBO_Create("_screenshadow", tr.screenShadowImage->width, tr.screenShadowImage->height);
		FBO_AttachImage(tr.screenShadowFbo, tr.screenShadowImage, GL_COLOR_ATTACHMENT0, 0);
		R_CheckFBO(tr.screenShadowFbo);
	}

	// HZM gl2 shadow hardening (r_shadowHarden 1 at R_Init, plan SE#5 / E3): the cascade depth maps and the
	// screen mask were created with NULL data and never cleared until first rendered. Clear depth to 1.0 (no
	// caster) and the mask to white (lit), with both write masks forced on - they are GL state that survives
	// R_Init, because a map load keeps the context. Five clears per init.
	if (r_shadowHarden && r_shadowHarden->integer)
	{
		// glClear honours the scissor test, and GL_SetDefaultState (run just before, in InitOpenGL) ENABLES it
		// with whatever rectangle the last frame left - a display-sized rect would clear only part of a 4096^2
		// cascade. Disable it for these clears and restore it exactly.
		GLboolean scissorWasOn = GL_FALSE;
		qglGetBooleanv(GL_SCISSOR_TEST, &scissorWasOn);
		qglDisable(GL_SCISSOR_TEST);
		GL_State(GLS_DEPTHMASK_TRUE);
		qglColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
		qglClearDepth(1.0f);
		for (i = 0; i < 4; i++)
		{
			if (tr.sunShadowFbo[i])
			{
				GL_BindFramebuffer(GL_FRAMEBUFFER, tr.sunShadowFbo[i]->frameBuffer);
				qglClear(GL_DEPTH_BUFFER_BIT);
			}
		}
		if (tr.screenShadowFbo)
		{
			GL_BindFramebuffer(GL_FRAMEBUFFER, tr.screenShadowFbo->frameBuffer);
			qglClearColor(1.0f, 1.0f, 1.0f, 1.0f);
			qglClear(GL_COLOR_BUFFER_BIT);
			qglClearColor(0.0f, 0.0f, 0.0f, 1.0f);
		}
		if (scissorWasOn)
		{
			qglEnable(GL_SCISSOR_TEST);
		}
	}

	if (tr.textureScratchImage[0])
	{
		for (i = 0; i < 2; i++)
		{
			tr.textureScratchFbo[i] = FBO_Create(va("_texturescratch%d", i), tr.textureScratchImage[i]->width, tr.textureScratchImage[i]->height);
			FBO_AttachImage(tr.textureScratchFbo[i], tr.textureScratchImage[i], GL_COLOR_ATTACHMENT0, 0);
			R_CheckFBO(tr.textureScratchFbo[i]);
		}
	}

	if (tr.calcLevelsImage)
	{
		tr.calcLevelsFbo = FBO_Create("_calclevels", tr.calcLevelsImage->width, tr.calcLevelsImage->height);
		FBO_AttachImage(tr.calcLevelsFbo, tr.calcLevelsImage, GL_COLOR_ATTACHMENT0, 0);
		R_CheckFBO(tr.calcLevelsFbo);
	}

	if (tr.targetLevelsImage)
	{
		tr.targetLevelsFbo = FBO_Create("_targetlevels", tr.targetLevelsImage->width, tr.targetLevelsImage->height);
		FBO_AttachImage(tr.targetLevelsFbo, tr.targetLevelsImage, GL_COLOR_ATTACHMENT0, 0);
		R_CheckFBO(tr.targetLevelsFbo);
	}

	if (tr.quarterImage[0])
	{
		for (i = 0; i < 2; i++)
		{
			tr.quarterFbo[i] = FBO_Create(va("_quarter%d", i), tr.quarterImage[i]->width, tr.quarterImage[i]->height);
			FBO_AttachImage(tr.quarterFbo[i], tr.quarterImage[i], GL_COLOR_ATTACHMENT0, 0);
			R_CheckFBO(tr.quarterFbo[i]);
		}
	}

	// HZM exposure-aware bloom (r_ppBloomMode 1): colour-only FBOs over the 16F bloomImage pair.
	if (tr.bloomImage[0])
	{
		for (i = 0; i < 2; i++)
		{
			tr.bloomFbo[i] = FBO_Create(va("_bloom%d", i), tr.bloomImage[i]->width, tr.bloomImage[i]->height);
			FBO_AttachImage(tr.bloomFbo[i], tr.bloomImage[i], GL_COLOR_ATTACHMENT0, 0);
			R_CheckFBO(tr.bloomFbo[i]);
		}
	}

	if (tr.hdrDepthImage)
	{
		tr.hdrDepthFbo = FBO_Create("_hdrDepth", tr.hdrDepthImage->width, tr.hdrDepthImage->height);
		FBO_AttachImage(tr.hdrDepthFbo, tr.hdrDepthImage, GL_COLOR_ATTACHMENT0, 0);
		R_CheckFBO(tr.hdrDepthFbo);
	}

	// HZM water extras [2026-11-13]: the colour snapshot target (tr_hzm_water.c); an incomplete FBO leaves the shore edge off
	if (tr.hzmWaterColorImage)
	{
		tr.hzmWaterColorFbo = FBO_Create("_hzmWaterColor", tr.hzmWaterColorImage->width, tr.hzmWaterColorImage->height);
		FBO_AttachImage(tr.hzmWaterColorFbo, tr.hzmWaterColorImage, GL_COLOR_ATTACHMENT0, 0);
		if (!R_CheckFBO(tr.hzmWaterColorFbo))
			tr.hzmWaterColorFbo = NULL;
	}

	if (tr.screenSsaoImage)
	{
		tr.screenSsaoFbo = FBO_Create("_screenssao", tr.screenSsaoImage->width, tr.screenSsaoImage->height);
		FBO_AttachImage(tr.screenSsaoFbo, tr.screenSsaoImage, GL_COLOR_ATTACHMENT0, 0);
		R_CheckFBO(tr.screenSsaoFbo);
	}

	if (tr.renderCubeImage)
	{
		tr.renderCubeFbo = FBO_Create("_renderCubeFbo", tr.renderCubeImage->width, tr.renderCubeImage->height);
		FBO_AttachImage(tr.renderCubeFbo, tr.renderCubeImage, GL_COLOR_ATTACHMENT0, 0);
		FBO_CreateBuffer(tr.renderCubeFbo, GL_DEPTH_COMPONENT24_ARB, 0, 0);
		R_CheckFBO(tr.renderCubeFbo);
	}

	R_HZM_FireMaskInit();   // HZM smoke&fire: the fire mask (own FBO on the scene depth) - after every scene target exists

	GL_CheckErrors();

	GL_BindFramebuffer(GL_FRAMEBUFFER, 0);
	glState.currentFBO = NULL;
}

/*
============
FBO_Shutdown
============
*/
void FBO_Shutdown(void)
{
	int             i, j;
	FBO_t          *fbo;

	ri.Printf(PRINT_ALL, "------- FBO_Shutdown -------\n");

	if(!glRefConfig.framebufferObject)
		return;

	FBO_Bind(NULL);

	for(i = 0; i < tr.numFBOs; i++)
	{
		fbo = tr.fbos[i];

		for(j = 0; j < glRefConfig.maxColorAttachments; j++)
		{
			if(fbo->colorBuffers[j])
				qglDeleteRenderbuffers(1, &fbo->colorBuffers[j]);
		}

		if(fbo->depthBuffer)
			qglDeleteRenderbuffers(1, &fbo->depthBuffer);

		if(fbo->stencilBuffer)
			qglDeleteRenderbuffers(1, &fbo->stencilBuffer);

		if(fbo->frameBuffer)
			qglDeleteFramebuffers(1, &fbo->frameBuffer);
	}
}

/*
============
R_FBOList_f
============
*/
void R_FBOList_f(void)
{
	int             i;
	FBO_t          *fbo;

	if(!glRefConfig.framebufferObject)
	{
		ri.Printf(PRINT_ALL, "GL_EXT_framebuffer_object is not available.\n");
		return;
	}

	ri.Printf(PRINT_ALL, "             size       name\n");
	ri.Printf(PRINT_ALL, "----------------------------------------------------------\n");

	for(i = 0; i < tr.numFBOs; i++)
	{
		fbo = tr.fbos[i];

		ri.Printf(PRINT_ALL, "  %4i: %4i %4i %s\n", i, fbo->width, fbo->height, fbo->name);
	}

	ri.Printf(PRINT_ALL, " %i FBOs\n", tr.numFBOs);
}

// HZM gl2 post-FX (bug-1151): a spare vec4 the ported gl1 stages can feed through the standard
// FBO_Blit path. Several of those shaders need more scalars than UNIFORM_COLOR holds (heat haze
// wants heat/time/muzzleHeat/muzzleRadius AND the muzzle screen point). Pushed unconditionally,
// exactly like UNIFORM_AUTOEXPOSUREMINMAX below - shaders that do not declare u_HzmParams simply
// resolve to location -1 and the set is a no-op.
static vec4_t s_hzmBlitParams = { 0.0f, 0.0f, 0.0f, 0.0f };

void FBO_SetHzmParams(const vec4_t p)
{
	if (p) { VectorCopy4(p, s_hzmBlitParams); }
	else { VectorSet4(s_hzmBlitParams, 0.0f, 0.0f, 0.0f, 0.0f); }
}

// HZM smoke&fire: read the spare vec4 back, so a pass that sets it for one blit can restore it exactly
void FBO_GetHzmParams(vec4_t out)
{
	VectorCopy4(s_hzmBlitParams, out);
}

void FBO_BlitFromTexture(struct image_s *src, vec4_t inSrcTexCorners, vec2_t inSrcTexScale, FBO_t *dst, ivec4_t inDstBox, struct shaderProgram_s *shaderProgram, vec4_t inColor, int blend)
{
	ivec4_t dstBox;
	vec4_t color;
	vec4_t quadVerts[4];
	vec2_t texCoords[4];
	vec2_t invTexRes;
	FBO_t *oldFbo = glState.currentFBO;
	mat4_t projection;
	int width, height;

	if (!src)
	{
		ri.Printf(PRINT_WARNING, "Tried to blit from a NULL texture!\n");
		return;
	}

	width  = dst ? dst->width  : glConfig.vidWidth;
	height = dst ? dst->height : glConfig.vidHeight;

	if (inSrcTexCorners)
	{
		VectorSet2(texCoords[0], inSrcTexCorners[0], inSrcTexCorners[1]);
		VectorSet2(texCoords[1], inSrcTexCorners[2], inSrcTexCorners[1]);
		VectorSet2(texCoords[2], inSrcTexCorners[2], inSrcTexCorners[3]);
		VectorSet2(texCoords[3], inSrcTexCorners[0], inSrcTexCorners[3]);
	}
	else
	{
		VectorSet2(texCoords[0], 0.0f, 1.0f);
		VectorSet2(texCoords[1], 1.0f, 1.0f);
		VectorSet2(texCoords[2], 1.0f, 0.0f);
		VectorSet2(texCoords[3], 0.0f, 0.0f);
	}

	// framebuffers are 0 bottom, Y up.
	if (inDstBox)
	{
		dstBox[0] = inDstBox[0];
		dstBox[1] = height - inDstBox[1] - inDstBox[3];
		dstBox[2] = inDstBox[0] + inDstBox[2];
		dstBox[3] = height - inDstBox[1];
	}
	else
	{
		VectorSet4(dstBox, 0, height, width, 0);
	}

	if (inSrcTexScale)
	{
		VectorCopy2(inSrcTexScale, invTexRes);
	}
	else
	{
		VectorSet2(invTexRes, 1.0f, 1.0f);
	}

	if (inColor)
	{
		VectorCopy4(inColor, color);
	}
	else
	{
		VectorCopy4(colorWhite, color);
	}

	if (!shaderProgram)
	{
		shaderProgram = &tr.textureColorShader;
	}

	FBO_Bind(dst);

	qglViewport( 0, 0, width, height );
	qglScissor( 0, 0, width, height );

	Mat4Ortho(0, width, height, 0, 0, 1, projection);

	GL_Cull( CT_TWO_SIDED );

	GL_BindToTMU(src, TB_COLORMAP);

	VectorSet4(quadVerts[0], dstBox[0], dstBox[1], 0.0f, 1.0f);
	VectorSet4(quadVerts[1], dstBox[2], dstBox[1], 0.0f, 1.0f);
	VectorSet4(quadVerts[2], dstBox[2], dstBox[3], 0.0f, 1.0f);
	VectorSet4(quadVerts[3], dstBox[0], dstBox[3], 0.0f, 1.0f);

	invTexRes[0] /= src->width;
	invTexRes[1] /= src->height;

	GL_State( blend );

	GLSL_BindProgram(shaderProgram);
	
	GLSL_SetUniformMat4(shaderProgram, UNIFORM_MODELVIEWPROJECTIONMATRIX, projection);
	GLSL_SetUniformVec4(shaderProgram, UNIFORM_COLOR, color);
	GLSL_SetUniformVec2(shaderProgram, UNIFORM_INVTEXRES, invTexRes);
	GLSL_SetUniformVec4(shaderProgram, UNIFORM_HZMPARAMS, s_hzmBlitParams);
	GLSL_SetUniformVec2(shaderProgram, UNIFORM_AUTOEXPOSUREMINMAX, tr.refdef.autoExposureMinMax);
	GLSL_SetUniformVec3(shaderProgram, UNIFORM_TONEMINAVGMAXLINEAR, tr.refdef.toneMinAvgMaxLinear);

	RB_InstantQuad2(quadVerts, texCoords);

	FBO_Bind(oldFbo);
}

void FBO_Blit(FBO_t *src, ivec4_t inSrcBox, vec2_t srcTexScale, FBO_t *dst, ivec4_t dstBox, struct shaderProgram_s *shaderProgram, vec4_t color, int blend)
{
	vec4_t srcTexCorners;

	if (!src)
	{
		ri.Printf(PRINT_WARNING, "Tried to blit from a NULL FBO!\n");
		return;
	}

	if (inSrcBox)
	{
		srcTexCorners[0] =  inSrcBox[0]                / (float)src->width;
		srcTexCorners[1] = (inSrcBox[1] + inSrcBox[3]) / (float)src->height;
		srcTexCorners[2] = (inSrcBox[0] + inSrcBox[2]) / (float)src->width;
		srcTexCorners[3] =  inSrcBox[1]                / (float)src->height;
	}
	else
	{
		VectorSet4(srcTexCorners, 0.0f, 0.0f, 1.0f, 1.0f);
	}

	FBO_BlitFromTexture(src->colorImage[0], srcTexCorners, srcTexScale, dst, dstBox, shaderProgram, color, blend | GLS_DEPTHTEST_DISABLE);
}

void FBO_FastBlit(FBO_t *src, ivec4_t srcBox, FBO_t *dst, ivec4_t dstBox, int buffers, int filter)
{
	ivec4_t srcBoxFinal, dstBoxFinal;
	GLuint srcFb, dstFb;

	if (!glRefConfig.framebufferBlit)
	{
		FBO_Blit(src, srcBox, NULL, dst, dstBox, NULL, NULL, 0);
		return;
	}

	srcFb = src ? src->frameBuffer : 0;
	dstFb = dst ? dst->frameBuffer : 0;

	if (!srcBox)
	{
		int width =  src ? src->width  : glConfig.vidWidth;
		int height = src ? src->height : glConfig.vidHeight;

		VectorSet4(srcBoxFinal, 0, 0, width, height);
	}
	else
	{
		VectorSet4(srcBoxFinal, srcBox[0], srcBox[1], srcBox[0] + srcBox[2], srcBox[1] + srcBox[3]);
	}

	if (!dstBox)
	{
		int width  = dst ? dst->width  : glConfig.vidWidth;
		int height = dst ? dst->height : glConfig.vidHeight;

		qglScissor(0, 0, width, height);

		VectorSet4(dstBoxFinal, 0, 0, width, height);
	}
	else
	{
		ivec4_t scissorBox;

		Vector4Copy(dstBox, scissorBox);

		if (scissorBox[2] < 0)
		{
			scissorBox[0] += scissorBox[2];
			scissorBox[2] = abs(scissorBox[2]);
		}

		if (scissorBox[3] < 0)
		{
			scissorBox[1] += scissorBox[3];
			scissorBox[3] = abs(scissorBox[3]);
		}

		qglScissor(scissorBox[0], scissorBox[1], scissorBox[2], scissorBox[3]);

		VectorSet4(dstBoxFinal, dstBox[0], dstBox[1], dstBox[0] + dstBox[2], dstBox[1] + dstBox[3]);
	}

	GL_BindFramebuffer(GL_READ_FRAMEBUFFER, srcFb);
	GL_BindFramebuffer(GL_DRAW_FRAMEBUFFER, dstFb);
	qglBlitFramebuffer(srcBoxFinal[0], srcBoxFinal[1], srcBoxFinal[2], srcBoxFinal[3],
	                      dstBoxFinal[0], dstBoxFinal[1], dstBoxFinal[2], dstBoxFinal[3],
						  buffers, filter);

	GL_BindFramebuffer(GL_FRAMEBUFFER, 0);
	glState.currentFBO = NULL;
}
