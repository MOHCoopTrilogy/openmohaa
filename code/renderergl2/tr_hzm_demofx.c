/*
===========================================================================
HZM coop [demo-fx] demo editor #4 (depth of field, motion blur) and #8 (see-through outlines), gl2 only.

The client publishes the demo's settings each frame in the ROM cvar demo_fx (cl_demofx.cpp CL_DemoFx_Frame),
empty when no demo plays or everything is off:
    "dof dofStrength dofFocus  mblur mblurStrength  sub subN  haveTarget tx ty tz"
  dofFocus     > 0 = a manual focus distance (units); 0 = auto: the target point when there is one (the path's
               followed player / look-at point), else the nearest thing around the screen centre (in the shader)
  sub / subN   F10 renders with motion blur: this frame is sub-frame `sub` of `subN` (the client steps the demo
               clock in sub-frames and captures every subN-th); the frames are averaged into one (RB_HzmDemoFxAccum)
These passes read nothing of the player's own lens (r_dofBlur, r_ppDoF, r_ppMotionBlur, the free camera's
neutralised injury / scope cvars): their own cvars only, so the free camera's lens state never reaches them.

Outlines: the cgame marks outlined players / AI with RF_HZM_XRAY (+ RF_HZM_XRAYAXIS for the Axis), demo playback
only (cg_demofx.c). FRONT END (R_HzmXrayRenderView, before the main view): those entities - and whatever hangs off
them: helmets, guns - drawn alone into their own FBO, each in its team's flat colour (tr_shade.c, VPF_HZMXRAY),
with their own depth. BACK END (RB_HzmDemoFxLdr, after the filter, before the picture-in-picture corner): an edge
of that mask over the picture, and a faint fill where the scene's depth hides the player (through walls).
===========================================================================
*/

#include "tr_local.h"
#include "tr_fbo.h"
#include "tr_postprocess.h"

qboolean R_CheckFBO(const FBO_t *fbo);                    // tr_fbo.c (no header declares it)
FBO_t   *FBO_Create(const char *name, int width, int height);

#define XRAY_ZFAR 16384.0f   // the mask view has no world to bound its far plane

static cvar_t *s_fxCv;

static struct {
	qboolean on;          // demo_fx parsed this frame
	qboolean dof, mblur;
	float    dofStr, dofFocus, mbStr;
	int      sub, subN;
	qboolean xray;        // the mask view rendered this frame
	float    focusDist;   // resolved in the front end (target point - eye), 0 = shader auto focus
} s_fx;

/*
==================
shaders (full-screen, tonemap_vp's var_TexCoords; no double quotes - plain C strings)
==================
*/
const char *hzmDemoDof_fp =
	"uniform sampler2D u_TextureMap;\n"       // blurred scene, quarter res
	"uniform sampler2D u_ScreenDepthMap;\n"   // scene depth copy
	"uniform vec4 u_Color;\n"                 // zNear zFar focus range
	"uniform vec4 u_HzmParams;\n"             // mix
	"varying vec2 var_TexCoords;\n"
	"float lin(float d) { return (u_Color.x * u_Color.y) / (u_Color.y - d * (u_Color.y - u_Color.x)); }\n"
	"void main()\n"
	"{\n"
	"	float fd = u_Color.z;\n"
	"	if (fd <= 0.0) {\n"                     // auto: the nearest thing around the centre (a subject in front of a wall)
	"		fd = lin(texture2D(u_ScreenDepthMap, vec2(0.5, 0.5)).r);\n"
	"		fd = min(fd, lin(texture2D(u_ScreenDepthMap, vec2(0.47, 0.5)).r));\n"
	"		fd = min(fd, lin(texture2D(u_ScreenDepthMap, vec2(0.53, 0.5)).r));\n"
	"		fd = min(fd, lin(texture2D(u_ScreenDepthMap, vec2(0.5, 0.45)).r));\n"
	"		fd = min(fd, lin(texture2D(u_ScreenDepthMap, vec2(0.5, 0.55)).r));\n"
	"		fd = max(fd, 16.0);\n"
	"	}\n"
	"	float raw = texture2D(u_ScreenDepthMap, var_TexCoords).r;\n"
	"	float d = lin(raw);\n"
	"	float range = max(24.0, fd * u_Color.w);\n"
	"	float coc = clamp(abs(d - fd) / range, 0.0, 1.0) * u_HzmParams.x;\n"
	"	if (raw < 0.3) coc = 0.0;\n"             // the depth-hacked first-person weapon: never out of focus
	"	gl_FragColor = vec4(texture2D(u_TextureMap, var_TexCoords).rgb, coc);\n"
	"}\n";

const char *hzmDemoBlur_fp =
	"uniform sampler2D u_TextureMap;\n"
	"uniform sampler2D u_ScreenDepthMap;\n"
	"uniform vec4 u_ViewInfo;\n"              // zNear zFar tanX tanY (this frame)
	"uniform vec3 u_ViewForward;\n"           // this frame's forward / left / up in the previous frame's view basis
	"uniform vec3 u_ViewLeft;\n"
	"uniform vec3 u_ViewUp;\n"
	"uniform vec3 u_ViewOrigin;\n"            // this frame's eye - the previous one, in the previous basis
	"uniform vec4 u_Color;\n"                 // shutter, max length (uv), previous tanX, previous tanY
	"varying vec2 var_TexCoords;\n"
	"void main()\n"
	"{\n"
	"	float raw = texture2D(u_ScreenDepthMap, var_TexCoords).r;\n"
	"	float z = (u_ViewInfo.x * u_ViewInfo.y) / (u_ViewInfo.y - raw * (u_ViewInfo.y - u_ViewInfo.x));\n"
	"	vec2 ndc = var_TexCoords * 2.0 - 1.0;\n"
	"	vec3 p = u_ViewForward * z + u_ViewLeft * (-ndc.x * u_ViewInfo.z * z) + u_ViewUp * (ndc.y * u_ViewInfo.w * z) + u_ViewOrigin;\n"
	"	vec2 v = vec2(0.0);\n"
	"	if (raw >= 0.3 && p.x > 1.0) {\n"        // not the first-person weapon, and in front of the old eye
	"		vec2 old = vec2(-p.y / (p.x * u_Color.z), p.z / (p.x * u_Color.w));\n"
	"		v = (ndc - old) * 0.5 * u_Color.x;\n"
	"		float l = length(v);\n"
	"		if (l > u_Color.y) v *= u_Color.y / l;\n"
	"	}\n"
	"	if (dot(v, v) < 0.0000001) { gl_FragColor = texture2D(u_TextureMap, var_TexCoords); return; }\n"
	"	vec4 sum = vec4(0.0);\n"
	"	for (int i = 0; i < 12; i++) {\n"
	"		float t = float(i) / 11.0 - 0.5;\n"
	"		sum += texture2D(u_TextureMap, clamp(var_TexCoords + v * t, vec2(0.0), vec2(1.0)));\n"
	"	}\n"
	"	gl_FragColor = sum / 12.0;\n"
	"}\n";

const char *hzmDemoOutline_fp =
	"uniform sampler2D u_TextureMap;\n"       // the mask: team colour, alpha = covered
	"uniform sampler2D u_ScreenDepthMap;\n"   // scene depth copy
	"uniform sampler2D u_ShadowMap;\n"        // the mask's own depth
	"uniform vec4 u_ViewInfo;\n"              // zNear, scene zFar, mask zFar
	"uniform vec4 u_Color;\n"                 // texel x, texel y, thickness (px), fill alpha
	"varying vec2 var_TexCoords;\n"
	"float lin(float d, float f) { return (u_ViewInfo.x * f) / (f - d * (f - u_ViewInfo.x)); }\n"
	"void main()\n"
	"{\n"
	"	vec4 m = texture2D(u_TextureMap, var_TexCoords);\n"
	"	if (m.a > 0.5) {\n"
	"		float ds = texture2D(u_ScreenDepthMap, var_TexCoords).r;\n"
	"		float zm = lin(texture2D(u_ShadowMap, var_TexCoords).r, u_ViewInfo.z);\n"
	"		float zs = lin(ds, u_ViewInfo.y);\n"
	"		if (ds >= 0.3 && zm > zs + 6.0) gl_FragColor = vec4(m.rgb, u_Color.w);\n"   // hidden: the faint fill
	"		else gl_FragColor = vec4(0.0);\n"
	"		return;\n"
	"	}\n"
	"	vec4 hit = vec4(0.0);\n"
	"	for (int r = 1; r <= 2; r++) {\n"
	"		float rad = u_Color.z * float(r) * 0.5;\n"
	"		for (int i = 0; i < 8; i++) {\n"
	"			float a = float(i) * 0.785398;\n"
	"			vec4 s = texture2D(u_TextureMap, var_TexCoords + vec2(cos(a), sin(a)) * rad * u_Color.xy);\n"
	"			if (s.a > 0.5) hit = s;\n"
	"		}\n"
	"	}\n"
	"	gl_FragColor = vec4(hit.rgb, hit.a * 0.95);\n"
	"}\n";

const char *hzmDemoAccum_fp =
	"uniform sampler2D u_TextureMap;\n"
	"uniform vec4 u_Color;\n"
	"varying vec2 var_TexCoords;\n"
	"void main() { gl_FragColor = vec4(texture2D(u_TextureMap, var_TexCoords).rgb, u_Color.a); }\n";

/*
==================
front end
==================
*/

// 0 = not outlined, 1 = Allies, 2 = Axis: the entity itself or what it hangs off (helmet, gun: 4 levels)
int R_HzmXrayTeam(const trRefEntity_t *ent, const trRefEntity_t *ents, int num)
{
	const trRefEntity_t *e = ent;
	int                  k, p;

	for (k = 0; k < 5; k++) {
		if (e->e.renderfx & RF_HZM_XRAY) {
			return (e->e.renderfx & RF_HZM_XRAYAXIS) ? 2 : 1;
		}
		p = e->e.parentEntity;
		if (p < 0 || p == ENTITYNUM_NONE || p >= num || &ents[p] == e) {
			break;
		}
		e = &ents[p];
	}
	return 0;
}

static qboolean R_HzmXrayEnsureFbo(void)
{
	int w, h;

	if (tr.hzmXrayFbo) {
		return qtrue;
	}
	if (!glRefConfig.framebufferObject || tr.sceneWidth <= 0 || tr.sceneHeight <= 0) {
		return qfalse;
	}
	w = tr.sceneWidth;
	h = tr.sceneHeight;
	tr.hzmXrayColor = R_CreateImage("*hzmDemoXray", NULL, w, h, IMGTYPE_COLORALPHA, IMGFLAG_NO_COMPRESSION | IMGFLAG_CLAMPTOEDGE, GL_RGBA8);
	tr.hzmXrayDepth = R_CreateImage("*hzmDemoXrayDepth", NULL, w, h, IMGTYPE_COLORALPHA, IMGFLAG_NO_COMPRESSION | IMGFLAG_CLAMPTOEDGE, GL_DEPTH_COMPONENT24);
	tr.hzmXrayFbo   = FBO_Create("_hzmDemoXray", w, h);
	FBO_AttachImage(tr.hzmXrayFbo, tr.hzmXrayColor, GL_COLOR_ATTACHMENT0, 0);
	FBO_AttachImage(tr.hzmXrayFbo, tr.hzmXrayDepth, GL_DEPTH_ATTACHMENT, 0);
	R_CheckFBO(tr.hzmXrayFbo);
	return qtrue;
}

/*
R_HzmDemoFxFrame - from RE_RenderScene (world scenes, before any view): read demo_fx, render the outline mask.
mainParms is the main view's complete parms; it is not changed.
*/
void R_HzmDemoFxFrame(const viewParms_t *mainParms)
{
	viewParms_t xr;
	vec3_t      tgt;
	int         dof, mb, sub, subN, have, i;
	float       dofStr, dofFocus, mbStr;

	Com_Memset(&s_fx, 0, sizeof(s_fx));
	if (!s_fxCv) {
		s_fxCv = ri.Cvar_Get("demo_fx", "", CVAR_ROM);
	}
	if (s_fxCv->string[0]
	    && sscanf(s_fxCv->string, "%d %f %f %d %f %d %d %d %f %f %f", &dof, &dofStr, &dofFocus, &mb, &mbStr, &sub, &subN, &have,
	              &tgt[0], &tgt[1], &tgt[2]) == 11) {
		s_fx.on       = qtrue;
		s_fx.dof      = dof ? qtrue : qfalse;
		s_fx.dofStr   = Com_Clamp(0.05f, 1.0f, dofStr);
		s_fx.dofFocus = dofFocus;
		s_fx.mblur    = mb ? qtrue : qfalse;
		s_fx.mbStr    = Com_Clamp(0.05f, 1.0f, mbStr);
		s_fx.subN     = subN < 1 ? 1 : (subN > 16 ? 16 : subN);
		s_fx.sub      = sub < 0 ? 0 : (sub >= s_fx.subN ? s_fx.subN - 1 : sub);
		if (dofFocus > 0.0f) {
			s_fx.focusDist = dofFocus;
		} else if (have) {
			s_fx.focusDist = Distance(tgt, tr.refdef.vieworg);
			if (s_fx.focusDist < 16.0f) {
				s_fx.focusDist = 16.0f;
			}
		}
	}

	// outlines: only when the cgame marked something (it does so during demo playback only)
	for (i = 0; i < tr.refdef.num_entities; i++) {
		if (tr.refdef.entities[i].e.renderfx & RF_HZM_XRAY) {
			break;
		}
	}
	if (i == tr.refdef.num_entities || !R_HzmXrayEnsureFbo()) {
		return;
	}
	xr                       = *mainParms;
	xr.targetFbo             = tr.hzmXrayFbo;
	xr.targetFboLayer        = 0;
	xr.targetFboCubemapIndex = 0;
	xr.isPortal              = qfalse;
	xr.flags                 = VPF_NOVIEWMODEL | VPF_NOCUBEMAPS | VPF_HZMXRAY;
	if (xr.viewportX + xr.viewportWidth > tr.hzmXrayFbo->width || xr.viewportY + xr.viewportHeight > tr.hzmXrayFbo->height) {
		return;
	}
	R_RenderView(&xr);
	s_fx.xray = qtrue;
}

float R_HzmXrayZFar(void)
{
	return XRAY_ZFAR;
}

/*
==================
back end
==================
*/

// the team colour of the surface being drawn into the mask view (tr_shade.c)
void RB_HzmXrayDrawTess(shaderCommands_t *input)
{
	shaderProgram_t *sp = &tr.textureColorShader;
	vec4_t           color;
	int              team = 1;

	if (backEnd.currentEntity && backEnd.currentEntity != &tr.worldEntity) {
		team = R_HzmXrayTeam(backEnd.currentEntity, backEnd.refdef.entities, backEnd.refdef.num_entities);
	}
	if (!team) {
		return;
	}
	if (team == 2) {
		VectorSet4(color, 1.0f, 0.32f, 0.26f, 1.0f);   // Axis red
	} else {
		VectorSet4(color, 0.35f, 0.66f, 1.0f, 1.0f);   // Allies blue
	}
	GL_BindToTMU(tr.whiteImage, TB_COLORMAP);
	GL_Cull(CT_TWO_SIDED);
	GL_State(GLS_DEPTHMASK_TRUE);
	GLSL_BindProgram(sp);
	GLSL_SetUniformMat4(sp, UNIFORM_MODELVIEWPROJECTIONMATRIX, glState.modelviewProjection);
	GLSL_SetUniformVec4(sp, UNIFORM_COLOR, color);
	GLSL_SetUniformInt(sp, UNIFORM_ALPHATEST, 0);
	R_DrawElements(input->numIndexes, input->firstIndex);
}

static qboolean RB_HzmDemoDepthCopy(void)
{
	vec4_t tc;

	if (!tr.hdrDepthFbo || !tr.hdrDepthImage || !tr.renderDepthImage) {
		return qfalse;
	}
	VectorSet4(tc, 0.0f, 0.0f, 1.0f, 1.0f);
	FBO_BlitFromTexture(tr.renderDepthImage, tc, NULL, tr.hdrDepthFbo, NULL, NULL, NULL, 0);
	return qtrue;
}

static float RB_ZNear(void)
{
	return r_znear->value > 0.1f ? r_znear->value : 4.0f;
}

static float RB_ZFar(void)
{
	return backEnd.viewParms.zFar > 1.0f ? backEnd.viewParms.zFar : 2048.0f;
}

static void RB_HzmDemoDof(FBO_t *srcFbo, ivec4_t srcBox)
{
	ivec4_t quarterBox;
	vec2_t  dir;
	vec4_t  color, params;
	int     i, passes;

	if (!tr.hzmDemoDofShader.program || !tr.quarterFbo[0] || !tr.quarterFbo[1]) {
		return;
	}
	VectorSet4(quarterBox, 0, 0, tr.quarterFbo[0]->width, tr.quarterFbo[0]->height);
	FBO_Blit(srcFbo, srcBox, NULL, tr.quarterFbo[0], quarterBox, NULL, NULL, 0);
	passes = 1 + (int)(s_fx.dofStr * 3.0f + 0.5f);   // stronger = wider blur
	for (i = 0; i < passes; i++) {
		VectorSet2(dir, 1.0f, 0.0f);
		FBO_Blit(tr.quarterFbo[0], quarterBox, dir, tr.quarterFbo[1], quarterBox, &tr.bloomBlurShader, NULL, 0);
		VectorSet2(dir, 0.0f, 1.0f);
		FBO_Blit(tr.quarterFbo[1], quarterBox, dir, tr.quarterFbo[0], quarterBox, &tr.bloomBlurShader, NULL, 0);
	}
	GL_BindToTMU(tr.hdrDepthImage, TB_LIGHTMAP);
	// range = the in-focus depth band as a fraction of the focus distance: strength 1 = shallow, 0.1 = deep
	VectorSet4(color, RB_ZNear(), RB_ZFar(), s_fx.focusDist, 1.05f - s_fx.dofStr);
	VectorSet4(params, 0.55f + 0.45f * s_fx.dofStr, 0.0f, 0.0f, 0.0f);
	FBO_SetHzmParams(params);
	FBO_Blit(tr.quarterFbo[0], quarterBox, NULL, srcFbo, srcBox, &tr.hzmDemoDofShader, color,
	         GLS_SRCBLEND_SRC_ALPHA | GLS_DSTBLEND_ONE_MINUS_SRC_ALPHA);
	FBO_SetHzmParams(NULL);
}

static void RB_HzmDemoBlur(FBO_t *srcFbo, ivec4_t srcBox)
{
	static vec3_t   prevOrg, prevAxis[3];
	static float    prevTx, prevTy;
	static qboolean prevValid;
	static int      prevCount = -1;
	shaderProgram_t *sp = &tr.hzmDemoBlurShader;
	vec3_t           f, l, u, o, d;
	vec4_t           info, color;
	float            tx, ty, shutter;
	int              k;

	if (!sp->program || !tr.screenScratchFbo) {
		return;
	}
	tx = (float)tan(DEG2RAD(backEnd.refdef.fov_x) * 0.5f);
	ty = (float)tan(DEG2RAD(backEnd.refdef.fov_y) * 0.5f);
	// a cut (a seek, a camera jump, a new map, the effect just switched on): no smear across it
	if (!prevValid || prevCount != tr.frameCount - 1 || Distance(prevOrg, backEnd.refdef.vieworg) > 160.0f
	    || DotProduct(prevAxis[0], backEnd.refdef.viewaxis[0]) < 0.8f || tx < 0.0001f || ty < 0.0001f) {
		goto keep;
	}
	for (k = 0; k < 3; k++) {
		f[k] = DotProduct(backEnd.refdef.viewaxis[0], prevAxis[k]);
		l[k] = DotProduct(backEnd.refdef.viewaxis[1], prevAxis[k]);
		u[k] = DotProduct(backEnd.refdef.viewaxis[2], prevAxis[k]);
	}
	VectorSubtract(backEnd.refdef.vieworg, prevOrg, d);
	for (k = 0; k < 3; k++) {
		o[k] = DotProduct(d, prevAxis[k]);
	}
	// sub-frames already spread the shutter in an F10 render: the smear only bridges the gap between them
	shutter = s_fx.mbStr / (float)s_fx.subN;
	VectorSet4(info, RB_ZNear(), RB_ZFar(), tx, ty);
	VectorSet4(color, shutter, 0.06f, prevTx, prevTy);
	GLSL_BindProgram(sp);
	GLSL_SetUniformVec4(sp, UNIFORM_VIEWINFO, info);
	GLSL_SetUniformVec3(sp, UNIFORM_VIEWFORWARD, f);
	GLSL_SetUniformVec3(sp, UNIFORM_VIEWLEFT, l);
	GLSL_SetUniformVec3(sp, UNIFORM_VIEWUP, u);
	GLSL_SetUniformVec3(sp, UNIFORM_VIEWORIGIN, o);
	GL_BindToTMU(tr.hdrDepthImage, TB_LIGHTMAP);
	FBO_Blit(srcFbo, srcBox, NULL, tr.screenScratchFbo, srcBox, sp, color, 0);
	FBO_FastBlit(tr.screenScratchFbo, srcBox, srcFbo, srcBox, GL_COLOR_BUFFER_BIT, GL_NEAREST);
keep:
	VectorCopy(backEnd.refdef.vieworg, prevOrg);
	VectorCopy(backEnd.refdef.viewaxis[0], prevAxis[0]);
	VectorCopy(backEnd.refdef.viewaxis[1], prevAxis[1]);
	VectorCopy(backEnd.refdef.viewaxis[2], prevAxis[2]);
	prevTx    = tx;
	prevTy    = ty;
	prevValid = qtrue;
	prevCount = tr.frameCount;
}

/*
RB_HzmDemoFxHdr - depth of field and motion blur, right after the player's own DoF (HDR, before bloom and the tone map)
*/
void RB_HzmDemoFxHdr(FBO_t *srcFbo, ivec4_t srcBox)
{
	if (!s_fx.on || !srcFbo || (backEnd.refdef.rdflags & RDF_NOWORLDMODEL) || (!s_fx.dof && !s_fx.mblur)) {
		return;
	}
	if (!RB_HzmDemoDepthCopy()) {
		return;
	}
	if (s_fx.mblur) {
		RB_HzmDemoBlur(srcFbo, srcBox);
	}
	if (s_fx.dof) {
		RB_HzmDemoDof(srcFbo, srcBox);
	}
}

/*
RB_HzmDemoFxLdr - the outlines, after the tone map, screen effects and the filter (true team colours), before the corner
*/
void RB_HzmDemoFxLdr(FBO_t *srcFbo, ivec4_t srcBox)
{
	vec4_t info, color;
	float  th;

	if (!s_fx.xray || !srcFbo || !tr.hzmXrayFbo || !tr.hzmDemoOutlineShader.program) {
		return;
	}
	s_fx.xray = qfalse;
	if (!RB_HzmDemoDepthCopy()) {
		return;
	}
	th = (float)srcBox[3] / 720.0f * 2.0f;
	if (th < 1.5f) {
		th = 1.5f;
	}
	VectorSet4(info, RB_ZNear(), RB_ZFar(), XRAY_ZFAR, 0.0f);
	VectorSet4(color, 1.0f / (float)tr.hzmXrayFbo->width, 1.0f / (float)tr.hzmXrayFbo->height, th, 0.22f);
	GLSL_BindProgram(&tr.hzmDemoOutlineShader);
	GLSL_SetUniformVec4(&tr.hzmDemoOutlineShader, UNIFORM_VIEWINFO, info);
	GL_BindToTMU(tr.hdrDepthImage, TB_LIGHTMAP);
	GL_BindToTMU(tr.hzmXrayDepth, TB_SHADOWMAP);
	FBO_Blit(tr.hzmXrayFbo, srcBox, NULL, srcFbo, srcBox, &tr.hzmDemoOutlineShader, color,
	         GLS_SRCBLEND_SRC_ALPHA | GLS_DSTBLEND_ONE_MINUS_SRC_ALPHA);
}

/*
RB_HzmDemoFxAccum - F10 render sub-frames: a running average, so the captured last sub-frame is the mean of all of them.
Last in the post chain (after the corner); the 2D HUD drawn after it stays sharp.
*/
void RB_HzmDemoFxAccum(FBO_t *srcFbo, ivec4_t srcBox)
{
	vec4_t color;
	int    fmt;

	if (!s_fx.on || s_fx.subN <= 1 || !srcFbo || !tr.hzmDemoAccumShader.program || (backEnd.refdef.rdflags & RDF_NOWORLDMODEL)) {
		return;
	}
	if (!tr.hzmAccumFbo || tr.hzmAccumFbo->width != srcFbo->width || tr.hzmAccumFbo->height != srcFbo->height) {
		if (tr.hzmAccumFbo) {
			return;   // allocated once per renderer start; a size change waits for the next vid_restart
		}
		fmt = glRefConfig.textureFloat ? GL_RGBA16F_ARB : GL_RGBA8;
		tr.hzmAccumImage = R_CreateImage("*hzmDemoAccum", NULL, srcFbo->width, srcFbo->height, IMGTYPE_COLORALPHA,
		                                 IMGFLAG_NO_COMPRESSION | IMGFLAG_CLAMPTOEDGE, fmt);
		tr.hzmAccumFbo = FBO_Create("_hzmDemoAccum", srcFbo->width, srcFbo->height);
		FBO_AttachImage(tr.hzmAccumFbo, tr.hzmAccumImage, GL_COLOR_ATTACHMENT0, 0);
		R_CheckFBO(tr.hzmAccumFbo);
	}
	VectorSet4(color, 1.0f, 1.0f, 1.0f, 1.0f / (float)(s_fx.sub + 1));
	if (s_fx.sub == 0) {
		FBO_Blit(srcFbo, srcBox, NULL, tr.hzmAccumFbo, srcBox, &tr.hzmDemoAccumShader, color, 0);
	} else {
		FBO_Blit(srcFbo, srcBox, NULL, tr.hzmAccumFbo, srcBox, &tr.hzmDemoAccumShader, color,
		         GLS_SRCBLEND_SRC_ALPHA | GLS_DSTBLEND_ONE_MINUS_SRC_ALPHA);
	}
	VectorSet4(color, 1.0f, 1.0f, 1.0f, 1.0f);
	FBO_Blit(tr.hzmAccumFbo, srcBox, NULL, srcFbo, srcBox, &tr.hzmDemoAccumShader, color, 0);
}
