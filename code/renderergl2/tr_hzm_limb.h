// HZM coop - limb segments (C0), see tr_hzm_limb.cpp
#pragma once
#ifdef __cplusplus
extern "C" {
#endif
int       R_LimbMaskFor(const trRefEntity_t *ent);
shader_t *R_LimbCapShader(void);
qboolean  R_LimbIsCapPass(const shader_t *s);
qboolean  R_LimbSurfaceHasCap(skelHeaderGame_t *skel, skelSurfaceGame_t *sf, int mask);
int       R_LimbEmit(skelHeaderGame_t *skel, skelSurfaceGame_t *sf, int mask, qboolean capPass, unsigned int baseVertex,
                     unsigned int baseIndex);
void      R_LimbShutdown(void);
#ifdef __cplusplus
}
#endif
