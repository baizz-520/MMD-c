#ifndef MMDC_RENDERER_H
#define MMDC_RENDERER_H
#include "mmdc_gl.h"
#include "mmdc_gpu.h"
#include "mmdc_pmx.h"
#include "mmdc_pack.h"

typedef struct CameraState { float targetX, targetY, targetZ, yawDeg, pitchDeg, distance, fovYDeg; } CameraState;
typedef struct ModelBounds { float minX, minY, minZ, maxX, maxY, maxZ; } ModelBounds;
typedef struct TextureInfo { GLuint id; int loaded, hasAlpha; float opaqueCoverage; int width, height; } TextureInfo;
typedef struct ModelUniforms {
    GLint modelView, projection, texture, sphereMap, toonRamp, hasSphere, sphereMode, flatShade;
    GLint diffuse, specular, specularStrength, rimStrength, lightDir, fillDir, rimDir, materialKind, hdrBoost, sphereStrength;
    GLint shadowMap, lightVP, shadowTexel, shadowTaps, shadowStrength;
} ModelUniforms;

typedef struct Renderer {
    const PmxModel *model;
    GLuint programModel, programBackground, programOutline, programResolve, programShadow, programBright, programBlur;
    GLuint vao, vbo, ebo, bgVao, whiteTexture, rampGeneric, rampFlat;
    ModelUniforms u;
    GLint bgResolution;
    GLint outModelView, outProjection, outViewport, outPixels, outColor;
    GLint resolveColor, resolveExtent, resolveBloomTex, resolveBloomStrength;
    GLint shadowView, shadowProj, brightTex, brightTexel, blurTex, blurDir, blurRadius;
    GpuCaps caps; GpuProfile profile; GpuTier requestedTier;
    GLuint msaaFbo, msaaColorRb, msaaDepthRb, resolveFbo, resolveTex, resolveDepthRb, shadowFbo, shadowTex;
    int shadowMapSize;
    GLuint bloomFbo[2], bloomTex[2]; int bloomW, bloomH, bloomRadius, bloomActive;
    int fbWidth, fbHeight, offscreenReady;
    TextureInfo *textures, *sphereTextures; int textureCount;
    float *morphWeights; int morphCount, morphCap;
    float *vertexScratch; int vertexFloatCount;
    int morphDirty, externalVertices;
    ModelBounds bounds;
    int viewportWidth, viewportHeight;
    const MdcPack *pack;
} Renderer;

void renderer_init_defaults(Renderer *r);
int renderer_init(Renderer *r, const PmxModel *model, const wchar_t *assetDir, char *err, size_t errCap);
void renderer_shutdown(Renderer *r);
int renderer_set_quality(Renderer *r, GpuTier requested, char *report, size_t reportCap);
void renderer_set_morph_weights(Renderer *r, const float *weights, int count);
void renderer_set_pack(Renderer *r, const MdcPack *pack);
void renderer_set_skinned_vertices(Renderer *r, const float *interleaved, int floatCount);
void renderer_render(Renderer *r, const CameraState *camera, int width, int height, int wireframe, int outline);
int renderer_save_png(Renderer *r, const wchar_t *path, int width, int height, char *err, size_t errCap);
#endif
