// mmdc-c - pure C11 OpenGL 3.3 NPR renderer
#include "mmdc_renderer.h"
#include "mmdc_common.h"
#include "mmdc_shaders.h"
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <float.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"

static char *shader_log(GLuint obj, int isProg) {
    GLint len = 0; if (isProg) glp_GetProgramiv(obj, GL_INFO_LOG_LENGTH, &len); else glp_GetShaderiv(obj, GL_INFO_LOG_LENGTH, &len);
    if (len <= 1) return mc_xstrdup("");
    char *buf = (char *)mc_xcalloc((size_t)len + 1); GLsizei written = 0;
    if (isProg) glp_GetProgramInfoLog(obj, len, &written, buf); else glp_GetShaderInfoLog(obj, len, &written, buf); return buf;
}
static GLuint compile_shader(GLenum type, const char *src, char *err, size_t cap) {
    GLuint s = glp_CreateShader(type); if (!s) { _snprintf(err, cap, "glCreateShader failed"); return 0; }
    glp_ShaderSource(s, 1, &src, NULL); glp_CompileShader(s); GLint ok = 0; glp_GetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) { char *log = shader_log(s, 0); _snprintf(err, cap, "shader compile: %s", log); free(log); glp_DeleteShader(s); return 0; } return s;
}
static GLuint link_program(const char *vs, const char *fs, char *err, size_t cap) {
    GLuint v = compile_shader(GL_VERTEX_SHADER, vs, err, cap); if (!v) return 0;
    GLuint f = compile_shader(GL_FRAGMENT_SHADER, fs, err, cap); if (!f) { glp_DeleteShader(v); return 0; }
    GLuint p = glp_CreateProgram(); glp_AttachShader(p, v); glp_AttachShader(p, f); glp_LinkProgram(p); glp_DeleteShader(v); glp_DeleteShader(f);
    GLint ok = 0; glp_GetProgramiv(p, GL_LINK_STATUS, &ok); if (!ok) { char *log = shader_log(p, 1); _snprintf(err, cap, "link: %s", log); free(log); glp_DeleteProgram(p); return 0; } return p;
}
static int read_file_bytes(const wchar_t *path, uint8_t **out, size_t *outSz) {
    HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL); if (h == INVALID_HANDLE_VALUE) return 0;
    LARGE_INTEGER sz; if (!GetFileSizeEx(h, &sz) || sz.QuadPart < 0 || sz.QuadPart > (1LL << 30)) { CloseHandle(h); return 0; }
    size_t n = (size_t)sz.QuadPart; uint8_t *b = (uint8_t *)mc_xmalloc(n ? n : 1); size_t done = 0;
    while (done < n) { DWORD chunk = (DWORD)((n - done > (16u << 20)) ? (16u << 20) : (n - done)), got = 0; if (!ReadFile(h, b + done, chunk, &got, NULL) || !got) { CloseHandle(h); free(b); return 0; } done += got; }
    CloseHandle(h); *out = b; *outSz = n; return 1;
}
static float clamp01(float v) { return v < 0 ? 0 : (v > 1 ? 1 : v); }
static void compute_bounds(Renderer *r) {
    memset(&r->bounds, 0, sizeof r->bounds); if (!r->model || r->model->vertexCount == 0) return;
    r->bounds.minX = r->bounds.minY = r->bounds.minZ = FLT_MAX; r->bounds.maxX = r->bounds.maxY = r->bounds.maxZ = -FLT_MAX;
    for (int i = 0; i < r->model->vertexCount; ++i) { Vec3 p = r->model->vertices[i].position; if (p.x < r->bounds.minX) r->bounds.minX = p.x; if (p.y < r->bounds.minY) r->bounds.minY = p.y; if (p.z < r->bounds.minZ) r->bounds.minZ = p.z; if (p.x > r->bounds.maxX) r->bounds.maxX = p.x; if (p.y > r->bounds.maxY) r->bounds.maxY = p.y; if (p.z > r->bounds.maxZ) r->bounds.maxZ = p.z; }
}

static GLuint compile_model_program(Renderer *r, char *err, size_t cap) {
    r->programModel = link_program(kModelVertexShader, kModelFragmentShader, err, cap); if (!r->programModel) return 0;
    ModelUniforms *u = &r->u; GLuint p = r->programModel;
    u->modelView = glp_GetUniformLocation(p, "uModelView"); u->projection = glp_GetUniformLocation(p, "uProjection"); u->texture = glp_GetUniformLocation(p, "uTexture"); u->sphereMap = glp_GetUniformLocation(p, "uSphereMap"); u->toonRamp = glp_GetUniformLocation(p, "uToonRamp"); u->hasSphere = glp_GetUniformLocation(p, "uHasSphere"); u->sphereMode = glp_GetUniformLocation(p, "uSphereMode"); u->flatShade = glp_GetUniformLocation(p, "uFlatShade"); u->diffuse = glp_GetUniformLocation(p, "uDiffuse"); u->specular = glp_GetUniformLocation(p, "uSpecular"); u->specularStrength = glp_GetUniformLocation(p, "uSpecularStrength"); u->rimStrength = glp_GetUniformLocation(p, "uRimStrength"); u->lightDir = glp_GetUniformLocation(p, "uLightDir"); u->fillDir = glp_GetUniformLocation(p, "uFillDir"); u->rimDir = glp_GetUniformLocation(p, "uRimDir"); u->materialKind = glp_GetUniformLocation(p, "uMaterialKind"); u->hdrBoost = glp_GetUniformLocation(p, "uHdrBoost"); u->sphereStrength = glp_GetUniformLocation(p, "uSphereStrength"); u->shadowMap = glp_GetUniformLocation(p, "uShadowMap"); u->lightVP = glp_GetUniformLocation(p, "uLightVP"); u->shadowTexel = glp_GetUniformLocation(p, "uShadowTexel"); u->shadowTaps = glp_GetUniformLocation(p, "uShadowTaps"); u->shadowStrength = glp_GetUniformLocation(p, "uShadowStrength"); return 1;
}
static void probe_gpu_caps(Renderer *r) {
    memset(&r->caps, 0, sizeof r->caps); const GLubyte *v = glGetString(GL_VENDOR), *rn = glGetString(GL_RENDERER);
    _snprintf(r->caps.vendor, sizeof r->caps.vendor, "%s", v ? (const char *)v : ""); _snprintf(r->caps.renderer, sizeof r->caps.renderer, "%s", rn ? (const char *)rn : "");
    GLint x = 0; glGetIntegerv(GL_MAX_SAMPLES, &x); r->caps.max_samples = x > 0 ? x : 0; x = 0; glGetIntegerv(GL_MAX_TEXTURE_SIZE, &x); r->caps.max_tex_size = x > 0 ? x : 2048;
    char exts[16384]; exts[0] = 0; GLint n = 0; glGetIntegerv(GL_NUM_EXTENSIONS, &n);
    if (glp_GetStringi && n > 0) for (GLint i = 0; i < n; ++i) { const GLubyte *e = glp_GetStringi(GL_EXTENSIONS, (GLuint)i); if (e) { size_t l = strlen(exts); _snprintf(exts + l, sizeof exts - l, "%s ", (const char *)e); } }
    const char *legacy = (const char *)glGetString(GL_EXTENSIONS); if (legacy) { size_t l = strlen(exts); _snprintf(exts + l, sizeof exts - l, "%s", legacy); }
    r->caps.has_r11f_rt = 1; r->caps.has_rgba16f_rt = 1;
    if (strstr(exts, "GL_EXT_texture_filter_anisotropic")) { r->caps.has_aniso = 1; GLfloat mf = 1; glGetFloatv(0x84FF, &mf); r->caps.max_aniso = mf > 0 ? mf : 1; }
    gpu_classify(&r->caps);
}
static int load_texture_data(Renderer *r, const unsigned char *fileBytes, size_t sz, TextureInfo *out, const char *label) {
    memset(out, 0, sizeof *out);
    int w = 0, h = 0, comp = 0; stbi_set_flip_vertically_on_load(0); unsigned char *pix = stbi_load_from_memory(fileBytes, (int)sz, &w, &h, &comp, 4);
    if (!pix) { printf("  [tex] FAILED %s (%s)\n", label, stbi_failure_reason() ? stbi_failure_reason() : "unknown"); return 0; }
    size_t total = (size_t)w * (size_t)h, semi = 0, opaque = 0; for (size_t i = 0; i < total; ++i) { unsigned char a = pix[i * 4 + 3]; if (a < 250) semi++; if (a > 128) opaque++; }
    out->hasAlpha = semi > 0; out->opaqueCoverage = total ? (float)opaque / (float)total : 1.0f; out->width = w; out->height = h;
    GLuint id = 0; glGenTextures(1, &id); glBindTexture(GL_TEXTURE_2D, id); glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, pix); glp_GenerateMipmap(GL_TEXTURE_2D);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    if (r->caps.has_aniso) glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, r->caps.max_aniso < 8.0f ? r->caps.max_aniso : 8.0f);
    glBindTexture(GL_TEXTURE_2D, 0); stbi_image_free(pix); out->id = id; out->loaded = 1;
    printf("  [tex] OK %s (%dx%d, %s, opaque %.1f%%)\n", label, w, h, out->hasAlpha ? "RGBA" : "opaque", out->opaqueCoverage * 100.0f); return 1;
}
static int load_texture(Renderer *r, const wchar_t *path, TextureInfo *out, const char *label) {
    uint8_t *bytes = NULL; size_t sz = 0;
    if (!read_file_bytes(path, &bytes, &sz)) { printf("  [tex] MISSING %s\n", label); return 0; }
    int ok = load_texture_data(r, bytes, sz, out, label); free(bytes); return ok;
}
static int load_texture_packed(Renderer *r, const char *modelPath, TextureInfo *out, const char *label) {
    size_t sz = 0; const uint8_t *bytes = pack_find(r->pack, MDC_ENTRY_TEXTURE, modelPath, &sz);
    if (!bytes || !sz) { printf("  [tex] MISSING from pack: %s\n", label); return 0; }
    return load_texture_data(r, bytes, sz, out, label);
}

static void destroy_color_fbos(Renderer *r) {
    if (r->msaaFbo) { glp_DeleteFramebuffers(1, &r->msaaFbo); r->msaaFbo = 0; } if (r->msaaColorRb) { glp_DeleteRenderbuffers(1, &r->msaaColorRb); r->msaaColorRb = 0; } if (r->msaaDepthRb) { glp_DeleteRenderbuffers(1, &r->msaaDepthRb); r->msaaDepthRb = 0; }
    if (r->resolveFbo) { glp_DeleteFramebuffers(1, &r->resolveFbo); r->resolveFbo = 0; } if (r->resolveTex) { glDeleteTextures(1, &r->resolveTex); r->resolveTex = 0; } if (r->resolveDepthRb) { glp_DeleteRenderbuffers(1, &r->resolveDepthRb); r->resolveDepthRb = 0; } r->offscreenReady = 0;
}
static void destroy_shadow_fbo(Renderer *r) { if (r->shadowFbo) { glp_DeleteFramebuffers(1, &r->shadowFbo); r->shadowFbo = 0; } if (r->shadowTex) { glDeleteTextures(1, &r->shadowTex); r->shadowTex = 0; } r->shadowMapSize = 0; }
static void destroy_bloom_fbos(Renderer *r) { for (int i = 0; i < 2; ++i) { if (r->bloomFbo[i]) { glp_DeleteFramebuffers(1, &r->bloomFbo[i]); r->bloomFbo[i] = 0; } if (r->bloomTex[i]) { glDeleteTextures(1, &r->bloomTex[i]); r->bloomTex[i] = 0; } } r->bloomW = r->bloomH = 0; r->bloomActive = 0; }
static void destroy_fbos(Renderer *r) { destroy_color_fbos(r); destroy_shadow_fbo(r); destroy_bloom_fbos(r); r->fbWidth = r->fbHeight = 0; }

static int build_color_fbos(Renderer *r, int w, int h, int hdrMode, int samples) {
    destroy_color_fbos(r); GLenum ifmt = hdrMode == 2 ? GL_R11F_G11F_B10F : (hdrMode == 1 ? GL_RGBA16F : GL_RGBA8), fmt = hdrMode == 2 ? GL_RGB : GL_RGBA, typ = hdrMode == 2 ? GL_UNSIGNED_INT_10F_11F_11F_REV : (hdrMode == 1 ? GL_HALF_FLOAT : GL_UNSIGNED_BYTE);
    while (glGetError() != GL_NO_ERROR) {}
    glGenTextures(1, &r->resolveTex); glBindTexture(GL_TEXTURE_2D, r->resolveTex); glTexImage2D(GL_TEXTURE_2D, 0, (GLint)ifmt, w, h, 0, fmt, typ, NULL); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glp_GenFramebuffers(1, &r->resolveFbo); glp_BindFramebuffer(GL_FRAMEBUFFER, r->resolveFbo); glp_FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, r->resolveTex, 0);
    if (samples < 2) { glp_GenRenderbuffers(1, &r->resolveDepthRb); glp_BindRenderbuffer(GL_RENDERBUFFER, r->resolveDepthRb); glp_RenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, w, h); glp_FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, r->resolveDepthRb); }
    int ok = glp_CheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE && glGetError() == GL_NO_ERROR;
    if (ok && samples >= 2) {
        glp_GenFramebuffers(1, &r->msaaFbo); glp_BindFramebuffer(GL_FRAMEBUFFER, r->msaaFbo);
        glp_GenRenderbuffers(1, &r->msaaColorRb); glp_BindRenderbuffer(GL_RENDERBUFFER, r->msaaColorRb); glp_RenderbufferStorageMultisample(GL_RENDERBUFFER, samples, ifmt, w, h); glp_FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, r->msaaColorRb);
        glp_GenRenderbuffers(1, &r->msaaDepthRb); glp_BindRenderbuffer(GL_RENDERBUFFER, r->msaaDepthRb); glp_RenderbufferStorageMultisample(GL_RENDERBUFFER, samples, GL_DEPTH_COMPONENT24, w, h); glp_FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, r->msaaDepthRb);
        ok = glp_CheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE && glGetError() == GL_NO_ERROR;
        if (!ok) { while (glGetError() != GL_NO_ERROR) {} glp_BindRenderbuffer(GL_RENDERBUFFER, r->msaaDepthRb); glp_RenderbufferStorageMultisample(GL_RENDERBUFFER, samples, GL_DEPTH_COMPONENT16, w, h); ok = glp_CheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE; }
    }
    glp_BindFramebuffer(GL_FRAMEBUFFER, 0); glp_BindRenderbuffer(GL_RENDERBUFFER, 0); glBindTexture(GL_TEXTURE_2D, 0); if (!ok) { destroy_color_fbos(r); return 0; } return 1;
}
static int build_shadow_fbo(Renderer *r, int size) {
    destroy_shadow_fbo(r); while (glGetError() != GL_NO_ERROR) {}
    glGenTextures(1, &r->shadowTex); glBindTexture(GL_TEXTURE_2D, r->shadowTex); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_NONE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, size, size, 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, NULL);
    glp_GenFramebuffers(1, &r->shadowFbo); glp_BindFramebuffer(GL_FRAMEBUFFER, r->shadowFbo); const GLenum none = GL_NONE; glp_DrawBuffers(1, &none); glReadBuffer(GL_NONE); glp_FramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, r->shadowTex, 0);
    int ok = glp_CheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE && glGetError() == GL_NO_ERROR; glp_BindFramebuffer(GL_FRAMEBUFFER, 0); glBindTexture(GL_TEXTURE_2D, 0); if (!ok) { destroy_shadow_fbo(r); return 0; } r->shadowMapSize = size; return 1;
}
static int build_bloom_fbos(Renderer *r, int width, int height, int blurRadius) {
    destroy_bloom_fbos(r); int bw = width / 2 > 1 ? width / 2 : 1, bh = height / 2 > 1 ? height / 2 : 1, ok = 1;
    for (int i = 0; i < 2 && ok; ++i) {
        while (glGetError() != GL_NO_ERROR) {}
        glGenTextures(1, &r->bloomTex[i]); glBindTexture(GL_TEXTURE_2D, r->bloomTex[i]); glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA16F, bw, bh, 0, GL_RGBA, GL_HALF_FLOAT, NULL); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glp_GenFramebuffers(1, &r->bloomFbo[i]); glp_BindFramebuffer(GL_FRAMEBUFFER, r->bloomFbo[i]); glp_FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, r->bloomTex[i], 0); if (glp_CheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE || glGetError() != GL_NO_ERROR) ok = 0;
    }
    glp_BindFramebuffer(GL_FRAMEBUFFER, 0); glBindTexture(GL_TEXTURE_2D, 0); if (!ok) { destroy_bloom_fbos(r); return 0; } r->bloomW = bw; r->bloomH = bh; r->bloomRadius = blurRadius; return 1;
}
static int rebuild_render_targets(Renderer *r, int width, int height) {
    if (width < 1 || height < 1) return 0; destroy_fbos(r);
    if (r->profile.shadow_size >= 256) { if (!build_shadow_fbo(r, r->profile.shadow_size)) r->profile.shadow_size = 0; }
    int ok = 0, wantSamples = r->profile.msaa_samples; int wantHdr = r->profile.use_hdr_f16 != 0; r->profile.hdr_mode = 0;
    if (wantHdr) {
        int tries[4] = { wantSamples, wantSamples > 4 ? 4 : (wantSamples > 2 ? 2 : 0), wantSamples > 4 ? 2 : 0, 0 }, prev = -1;
        for (int k = 0; k < 4 && !ok; ++k) { int ms = tries[k]; if (ms == prev) continue; prev = ms; if (r->caps.has_rgba16f_rt && build_color_fbos(r, width, height, 1, ms)) { r->profile.msaa_samples = ms; r->profile.hdr_mode = 1; ok = 1; break; } }
        if (!ok) r->profile.use_hdr_f16 = 0;
    }
    if (!ok) { int ms = r->profile.msaa_samples; if (build_color_fbos(r, width, height, 0, ms)) { r->profile.hdr_mode = 0; ok = 1; } else if (ms > 0 && build_color_fbos(r, width, height, 0, 0)) { r->profile.msaa_samples = 0; r->profile.hdr_mode = 0; ok = 1; } else destroy_color_fbos(r); }
    destroy_bloom_fbos(r);
    if (ok && r->profile.hdr_mode > 0 && r->profile.tier >= GPU_ULTRA && r->profile.tier <= GPU_MEDIUM) r->bloomActive = build_bloom_fbos(r, width, height, r->profile.tier == GPU_MEDIUM ? 2 : 4);
    r->offscreenReady = ok; if (ok) { r->fbWidth = width; r->fbHeight = height; } else r->fbWidth = r->fbHeight = 0; return ok;
}
int renderer_set_quality(Renderer *r, GpuTier requested, char *report, size_t reportCap) {
    r->requestedTier = requested; r->profile = gpu_build_profile(&r->caps, requested); if (r->fbWidth > 0 && r->fbHeight > 0) rebuild_render_targets(r, r->fbWidth, r->fbHeight);
    if (report && reportCap) { const char *target = r->profile.hdr_mode == 1 ? "RGBA16F" : "RGBA8"; const char *film = r->profile.film_radius_px == 0 ? "direct" : (r->profile.film_radius_px >= 2 ? "5x5 Gaussian" : "3x3 Gaussian");
        _snprintf(report, reportCap, "requested=%s -> %s | MSAA %dx | target %s | shadow %dpx / %d taps | film %s | aniso %.0fx | %s [%s]", gpu_tier_name(requested), gpu_tier_name(r->profile.tier), r->profile.msaa_samples, target, r->profile.shadow_size, r->profile.shadow_taps, film, r->caps.has_aniso ? (r->caps.max_aniso < 8.0f ? r->caps.max_aniso : 8.0f) : 1.0f, r->caps.renderer, r->caps.vendor); }
    return 1;
}

void renderer_init_defaults(Renderer *r) { memset(r, 0, sizeof *r); r->requestedTier = GPU_AUTO; }

int renderer_init(Renderer *r, const PmxModel *model, const wchar_t *assetDir, char *err, size_t errCap) {
    r->model = model; compute_bounds(r); probe_gpu_caps(r); r->requestedTier = GPU_AUTO; r->profile = gpu_build_profile(&r->caps, r->requestedTier); r->fbWidth = r->fbHeight = 0; r->offscreenReady = 0;
    if (!(r->programModel = 0, compile_model_program(r, err, errCap))) return 0;
    if (!(r->programBackground = link_program(kBackgroundVertexShader, kBackgroundFragmentShader, err, errCap))) return 0; r->bgResolution = glp_GetUniformLocation(r->programBackground, "uResolution");
    if (!(r->programResolve = link_program(kResolveVertexShader, kResolveFragmentShader, err, errCap))) return 0;
    r->resolveColor = glp_GetUniformLocation(r->programResolve, "uColorTex"); r->resolveExtent = glp_GetUniformLocation(r->programResolve, "uFilmExtent"); r->resolveBloomTex = glp_GetUniformLocation(r->programResolve, "uBloomTex"); r->resolveBloomStrength = glp_GetUniformLocation(r->programResolve, "uBloomStrength");
    if (!(r->programShadow = link_program(kShadowVertexShader, kShadowFragmentShader, err, errCap))) return 0; r->shadowView = glp_GetUniformLocation(r->programShadow, "uModelView"); r->shadowProj = glp_GetUniformLocation(r->programShadow, "uProjection");
    if (!(r->programBright = link_program(kPostVertexShader, kBrightFragmentShader, err, errCap))) return 0; r->brightTex = glp_GetUniformLocation(r->programBright, "uTex"); r->brightTexel = glp_GetUniformLocation(r->programBright, "uTexel");
    if (!(r->programBlur = link_program(kPostVertexShader, kBlurFragmentShader, err, errCap))) return 0; r->blurTex = glp_GetUniformLocation(r->programBlur, "uTex"); r->blurDir = glp_GetUniformLocation(r->programBlur, "uDir"); r->blurRadius = glp_GetUniformLocation(r->programBlur, "uRadius");
    if (!(r->programOutline = link_program(kOutlineVertexShader, kOutlineFragmentShader, err, errCap))) return 0; r->outModelView = glp_GetUniformLocation(r->programOutline, "uModelView"); r->outProjection = glp_GetUniformLocation(r->programOutline, "uProjection"); r->outViewport = glp_GetUniformLocation(r->programOutline, "uViewport"); r->outPixels = glp_GetUniformLocation(r->programOutline, "uOutlinePx"); r->outColor = glp_GetUniformLocation(r->programOutline, "uOutlineColor");
    { unsigned char white[4] = { 255, 255, 255, 255 }; glGenTextures(1, &r->whiteTexture); glBindTexture(GL_TEXTURE_2D, r->whiteTexture); glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, white); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT); }
    {
        enum { N = 64 }; unsigned char ramp[N * 4];
        for (int j = 0; j < N; ++j) {
            float v = ((float)j + 0.5f) / (float)N, lit = 1.0f - v;
            float t1 = mc_clampf((lit - 0.36f) / (0.43f - 0.36f), 0, 1), shadowW = 1.0f - (t1 * t1 * (3 - 2 * t1));
            float t2 = mc_clampf((lit - 0.54f) / (0.60f - 0.54f), 0, 1), lightW = t2 * t2 * (3 - 2 * t2);
            float r = 0.80f + (1.000f - 0.80f) * lightW, g = 0.83f + (0.992f - 0.83f) * lightW, b = 0.94f + (0.978f - 0.94f) * lightW;
            r += (0.60f - r) * shadowW; g += (0.64f - g) * shadowW; b += (0.84f - b) * shadowW;
            ramp[j * 4] = (unsigned char)(mc_clampf(r, 0, 1) * 255.0f + 0.5f); ramp[j * 4 + 1] = (unsigned char)(mc_clampf(g, 0, 1) * 255.0f + 0.5f); ramp[j * 4 + 2] = (unsigned char)(mc_clampf(b, 0, 1) * 255.0f + 0.5f); ramp[j * 4 + 3] = 255;
        }
        glGenTextures(1, &r->rampGeneric); glBindTexture(GL_TEXTURE_2D, r->rampGeneric); glPixelStorei(GL_UNPACK_ALIGNMENT, 1); glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, N, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, ramp); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        unsigned char white[4] = { 255, 255, 255, 255 }; glGenTextures(1, &r->rampFlat); glBindTexture(GL_TEXTURE_2D, r->rampFlat); glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, white); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE); glBindTexture(GL_TEXTURE_2D, 0);
    }
    int tc = model->textureCount; r->textureCount = tc; r->textures = (TextureInfo *)mc_xcalloc((size_t)(tc ? tc : 1) * sizeof(TextureInfo)); r->sphereTextures = (TextureInfo *)mc_xcalloc((size_t)(tc ? tc : 1) * sizeof(TextureInfo));
    printf("[textures]\n");
    for (int i = 0; i < tc; ++i) {
        wchar_t *rel = mc_utf8_to_wcs(model->texturePaths[i]); for (wchar_t *ch = rel; *ch; ++ch) if (*ch == L'/') *ch = L'\\';
        wchar_t full[1024]; if (!assetDir || !assetDir[0] || (rel[0] && rel[1] == L':')) wcsncpy(full, rel, 1023); else _snwprintf(full, 1024, L"%ls\\%ls", assetDir, rel); full[1023] = 0;
        if (r->pack) load_texture_packed(r, model->texturePaths[i], &r->textures[i], model->texturePaths[i]); else load_texture(r, full, &r->textures[i], model->texturePaths[i]); free(rel);
    }
    for (int mi = 0; mi < model->materialCount; ++mi) { const PmxMaterial *mat = &model->materials[mi]; if (mat->sphereIndex >= 0 && mat->sphereIndex < tc && mat->sphereMode != 0 && !r->sphereTextures[mat->sphereIndex].loaded) { wchar_t *rel = mc_utf8_to_wcs(model->texturePaths[mat->sphereIndex]); for (wchar_t *ch = rel; *ch; ++ch) if (*ch == L'/') *ch = L'\\'; wchar_t full[1024]; if (!assetDir || !assetDir[0] || (rel[0] && rel[1] == L':')) wcsncpy(full, rel, 1023); else _snwprintf(full, 1024, L"%ls\\%ls", assetDir, rel); full[1023] = 0; char lab[260]; _snprintf(lab, sizeof lab, "sphere:%s", model->texturePaths[mat->sphereIndex]); if (r->pack) load_texture_packed(r, model->texturePaths[mat->sphereIndex], &r->sphereTextures[mat->sphereIndex], lab); else load_texture(r, full, &r->sphereTextures[mat->sphereIndex], lab); free(rel); } }
    glp_GenVertexArrays(1, &r->vao); glp_BindVertexArray(r->vao); glp_GenBuffers(1, &r->vbo); glp_BindBuffer(GL_ARRAY_BUFFER, r->vbo); glp_GenBuffers(1, &r->ebo); glp_BindBuffer(GL_ELEMENT_ARRAY_BUFFER, r->ebo);
    glp_BufferData(GL_ELEMENT_ARRAY_BUFFER, (GLsizeiptr)((size_t)model->indexCount * sizeof(uint32_t)), model->indices, GL_STATIC_DRAW);
    GLsizei stride = (GLsizei)(8 * sizeof(float)); glp_EnableVertexAttribArray(0); glp_VertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, (const void *)0); glp_EnableVertexAttribArray(1); glp_VertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride, (const void *)(3 * sizeof(float))); glp_EnableVertexAttribArray(2); glp_VertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, stride, (const void *)(6 * sizeof(float))); glp_BindVertexArray(0);
    glp_GenVertexArrays(1, &r->bgVao);
    r->vertexFloatCount = model->vertexCount * 8; r->vertexScratch = (float *)mc_xcalloc((size_t)(r->vertexFloatCount ? r->vertexFloatCount : 1) * sizeof(float));
    for (int i = 0; i < model->vertexCount; ++i) { const PmxVertex *v = &model->vertices[i]; float *d = &r->vertexScratch[i * 8]; d[0] = v->position.x; d[1] = v->position.y; d[2] = v->position.z; d[3] = v->normal.x; d[4] = v->normal.y; d[5] = v->normal.z; d[6] = v->uv.x; d[7] = v->uv.y; }
    glp_BindBuffer(GL_ARRAY_BUFFER, r->vbo); glp_BufferData(GL_ARRAY_BUFFER, (GLsizeiptr)((size_t)r->vertexFloatCount * sizeof(float)), r->vertexScratch, GL_DYNAMIC_DRAW); r->externalVertices = 0; r->morphDirty = 0;
    r->morphCount = model->morphCount; r->morphWeights = (float *)mc_xcalloc((size_t)(r->morphCount ? r->morphCount : 1) * sizeof(float));
    return 1;
}
void renderer_shutdown(Renderer *r) {
    destroy_fbos(r); if (r->whiteTexture) { glDeleteTextures(1, &r->whiteTexture); r->whiteTexture = 0; } if (r->rampGeneric) { glDeleteTextures(1, &r->rampGeneric); r->rampGeneric = 0; } if (r->rampFlat) { glDeleteTextures(1, &r->rampFlat); r->rampFlat = 0; }
    for (int i = 0; i < r->textureCount; ++i) { if (r->textures[i].id) glDeleteTextures(1, &r->textures[i].id); if (r->sphereTextures[i].id) glDeleteTextures(1, &r->sphereTextures[i].id); }
    free(r->textures); free(r->sphereTextures); free(r->vertexScratch); free(r->morphWeights); r->textures = r->sphereTextures = NULL; r->vertexScratch = r->morphWeights = NULL; r->textureCount = 0;
    if (r->vbo) glp_DeleteBuffers(1, &r->vbo); if (r->ebo) glp_DeleteBuffers(1, &r->ebo); if (r->vao) glp_DeleteVertexArrays(1, &r->vao); if (r->bgVao) glp_DeleteVertexArrays(1, &r->bgVao);
    if (r->programModel) glp_DeleteProgram(r->programModel); if (r->programBackground) glp_DeleteProgram(r->programBackground); if (r->programOutline) glp_DeleteProgram(r->programOutline); if (r->programResolve) glp_DeleteProgram(r->programResolve); if (r->programShadow) glp_DeleteProgram(r->programShadow); if (r->programBright) glp_DeleteProgram(r->programBright); if (r->programBlur) glp_DeleteProgram(r->programBlur);
    memset(r, 0, sizeof *r);
}
void renderer_set_morph_weights(Renderer *r, const float *weights, int count) { if (!r->model) return; int n = count < r->morphCount ? count : r->morphCount; for (int i = 0; i < n; ++i) { float w = clamp01(weights[i]); if (w != r->morphWeights[i]) { r->morphWeights[i] = w; r->morphDirty = 1; } } }
void renderer_set_pack(Renderer *r, const MdcPack *pack) { r->pack = pack; }
void renderer_set_skinned_vertices(Renderer *r, const float *interleaved, int floatCount) {
    if (!r->model || !r->vbo) return; if (floatCount != r->vertexFloatCount) return;
    glp_BindBuffer(GL_ARRAY_BUFFER, r->vbo); glp_BufferData(GL_ARRAY_BUFFER, (GLsizeiptr)((size_t)floatCount * sizeof(float)), interleaved, GL_DYNAMIC_DRAW); r->externalVertices = 1; r->morphDirty = 0;
}

static int classify_kind(const char *n) {
    if (strstr(n, "白目") || strstr(n, "睫眉")) return 6;
    if (strstr(n, "目")) return 4;
    if (strstr(n, "颜") || strstr(n, "顏") || strstr(n, "口") || strstr(n, "齿") || strstr(n, "齒")) return 5;
    if (strstr(n, "髮") || strstr(n, "髪")) return 2;
    if (strstr(n, "饰") || strcmp(n, "带") == 0) return 3;
    if (strstr(n, "肌")) return 1;
    return 0;
}
static Vec3 to_view_dir(Mat4 view, Vec3 w) {
    return v3_norm(v3(view.m[0] * w.x + view.m[4] * w.y + view.m[8] * w.z, view.m[1] * w.x + view.m[5] * w.y + view.m[9] * w.z, view.m[2] * w.x + view.m[6] * w.y + view.m[10] * w.z));
}

void renderer_render(Renderer *r, const CameraState *camera, int width, int height, int wireframe, int outline) {
    if (!r->model || width <= 0 || height <= 0) return; r->viewportWidth = width; r->viewportHeight = height;
    if (!r->offscreenReady || r->fbWidth != width || r->fbHeight != height) { rebuild_render_targets(r, width, height); if (!r->offscreenReady) glp_BindFramebuffer(GL_FRAMEBUFFER, 0); }
    float aspect = (float)width / (float)height, yaw = mc_radians(camera->yawDeg), pitch = mc_radians(camera->pitchDeg);
    Vec3 target = v3(camera->targetX, camera->targetY, camera->targetZ); Vec3 dir = v3(sinf(yaw) * cosf(pitch), sinf(pitch), cosf(yaw) * cosf(pitch)); Vec3 eye = v3_add(target, v3_mul(dir, camera->distance));
    Mat4 view = m4_look_at(eye, target, v3(0, 1, 0)); Mat4 flipZ = m4_identity(); flipZ.m[10] = -1.0f; Mat4 modelView = m4_mul(view, flipZ); Mat4 projection = m4_perspective(mc_radians(camera->fovYDeg), aspect, 0.25f, 500.0f);
    Vec3 lightWorld = v3_norm(v3(-0.35f, 0.55f, 0.78f)); Vec3 lightView = to_view_dir(view, lightWorld); Vec3 fillView = to_view_dir(view, v3_norm(v3(0.62f, 0.15f, 0.55f))); Vec3 rimView = to_view_dir(view, v3_norm(v3(0.55f, 0.35f, -0.75f)));
    const ModelBounds *b = &r->bounds; float cx = (b->minX + b->maxX) * 0.5f, cy = (b->minY + b->maxY) * 0.5f, cz = -(b->minZ + b->maxZ) * 0.5f; float bx = b->maxX - b->minX, by = b->maxY - b->minY, bz = b->maxZ - b->minZ; float radius = fmaxf(6.0f, 0.5f * sqrtf(bx * bx + by * by + bz * bz) + 1.5f);
    Vec3 centerW = v3(cx, cy, cz); Vec3 lightEye = v3_add(centerW, v3_mul(lightWorld, radius * 2.0f)); Mat4 lightViewMat = m4_look_at(lightEye, centerW, v3(0, 1, 0)); Mat4 lightProjMat = m4_ortho(-radius, radius, -radius, radius, 0.2f, radius * 4.0f + 2.0f); Mat4 lightModelView = m4_mul(lightViewMat, flipZ); Mat4 lightVP = m4_mul(lightProjMat, lightViewMat);
    const PmxModel *m = r->model; int matCount = m->materialCount;
    typedef struct EffMat { float diffuse[4]; int blend; int texIndex; } EffMat; EffMat *eff = (EffMat *)mc_xcalloc((size_t)(matCount ? matCount : 1) * sizeof(EffMat)); int *matKind = (int *)mc_xcalloc((size_t)(matCount ? matCount : 1) * sizeof(int));
    for (int mi = 0; mi < matCount; ++mi) {
        const PmxMaterial *mat = &m->materials[mi]; for (int c = 0; c < 4; ++c) eff[mi].diffuse[c] = mat->diffuse[c];
        for (int mo = 0; mo < m->morphCount && mo < r->morphCount; ++mo) {
            float w = r->morphWeights[mo]; if (w == 0) continue; const PmxMorph *mo_ = &m->morphs[mo]; if (mo_->type != 8) continue;
            for (int oi = 0; oi < mo_->materialCount; ++oi) { const PmxMatMorphOffset *o = &mo_->materialOffsets[oi]; if (o->materialIndex != mi) continue; for (int c = 0; c < 4; ++c) { if (o->operation == 0) eff[mi].diffuse[c] *= (1.0f - w) + o->diffuse[c] * w; else eff[mi].diffuse[c] += o->diffuse[c] * w; } }
        }
        for (int c = 0; c < 4; ++c) eff[mi].diffuse[c] = fmaxf(0, eff[mi].diffuse[c]); eff[mi].diffuse[3] = clamp01(eff[mi].diffuse[3]);
        TextureInfo *tex = NULL; if (mat->textureIndex >= 0 && mat->textureIndex < r->textureCount) { TextureInfo *t = &r->textures[mat->textureIndex]; if (t->loaded) tex = t; }
        eff[mi].texIndex = mat->textureIndex; eff[mi].blend = eff[mi].diffuse[3] < 0.999f || (tex && tex->loaded && tex->hasAlpha); matKind[mi] = classify_kind(mat->name);
    }
    int shadowActive = (r->shadowMapSize > 0 && r->shadowTex != 0 && r->profile.shadow_taps > 0); ModelUniforms *u = &r->u;
    if (shadowActive) {
        glp_BindFramebuffer(GL_FRAMEBUFFER, r->shadowFbo); glViewport(0, 0, r->shadowMapSize, r->shadowMapSize); glDisable(GL_BLEND); glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LESS); glDepthMask(GL_TRUE); glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE); glDisable(GL_CULL_FACE); while (glGetError() != GL_NO_ERROR) {} glClearDepth(1.0); glClear(GL_DEPTH_BUFFER_BIT);
        glp_UseProgram(r->programShadow); glp_UniformMatrix4fv(r->shadowView, 1, GL_FALSE, lightModelView.m); glp_UniformMatrix4fv(r->shadowProj, 1, GL_FALSE, lightProjMat.m); glp_BindVertexArray(r->vao);
        for (int mi = 0; mi < matCount; ++mi) { const PmxMaterial *mat = &m->materials[mi]; if (mat->indexCount <= 0 || eff[mi].diffuse[3] < 0.03f || (size_t)mat->indexOffset + (size_t)mat->indexCount > (size_t)m->indexCount) continue; glDrawElements(GL_TRIANGLES, mat->indexCount, GL_UNSIGNED_INT, (const void *)(uintptr_t)((size_t)mat->indexOffset * sizeof(uint32_t))); }
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    }
    GLuint targetFbo = 0; if (r->offscreenReady) targetFbo = (r->profile.msaa_samples >= 2 && r->msaaFbo) ? r->msaaFbo : r->resolveFbo;
    glp_BindFramebuffer(GL_FRAMEBUFFER, targetFbo); glViewport(0, 0, width, height); glDisable(GL_DEPTH_TEST); glDisable(GL_CULL_FACE); glDisable(GL_BLEND); glDepthMask(GL_TRUE); glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    if (r->offscreenReady) glClearColor(0, 0, 0, 0); else glClearColor(1, 1, 1, 1); glClearDepth(1.0); glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LEQUAL); glEnable(GL_BLEND); glp_BlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA); glPolygonMode(GL_FRONT_AND_BACK, wireframe ? GL_LINE : GL_FILL);
    glp_UseProgram(r->programModel); glp_UniformMatrix4fv(u->modelView, 1, GL_FALSE, modelView.m); glp_UniformMatrix4fv(u->projection, 1, GL_FALSE, projection.m); glp_Uniform3f(u->lightDir, lightView.x, lightView.y, lightView.z); glp_Uniform3f(u->fillDir, fillView.x, fillView.y, fillView.z); glp_Uniform3f(u->rimDir, rimView.x, rimView.y, rimView.z); glp_Uniform1f(u->hdrBoost, r->profile.hdr_mode > 0 ? 1.0f : 0.0f);
    glp_Uniform1i(u->texture, 0); glp_Uniform1i(u->sphereMap, 1); glp_Uniform1i(u->toonRamp, 2); glp_Uniform1i(u->shadowMap, 3); glp_UniformMatrix4fv(u->lightVP, 1, GL_FALSE, lightVP.m); glp_Uniform2f(u->shadowTexel, shadowActive ? 1.0f / (float)r->shadowMapSize : 0, shadowActive ? 1.0f / (float)r->shadowMapSize : 0); glp_Uniform1i(u->shadowTaps, shadowActive ? r->profile.shadow_taps : 0); glp_Uniform1f(u->shadowStrength, shadowActive ? 1.0f : 0.0f); glp_BindVertexArray(r->vao);
    GLuint skinRampId = 0, hairRampId = 0;
    for (int i = 0; i < m->textureCount && i < r->textureCount; ++i) { const char *p = m->texturePaths[i]; if (!skinRampId && r->textures[i].loaded && strstr(p, "skin") && strstr(p, ".bmp")) skinRampId = r->textures[i].id; if (!hairRampId && r->textures[i].loaded && strstr(p, "hair") && strstr(p, ".bmp")) hairRampId = r->textures[i].id; }
    glp_ActiveTexture(GL_TEXTURE3); glBindTexture(GL_TEXTURE_2D, shadowActive ? r->shadowTex : r->whiteTexture); glp_ActiveTexture(GL_TEXTURE2); glBindTexture(GL_TEXTURE_2D, r->rampGeneric); glp_ActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, r->whiteTexture); glp_ActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, r->whiteTexture);
    if (outline && !wireframe) {
        glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LEQUAL); glDepthMask(GL_TRUE); glEnable(GL_BLEND); glp_BlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA); glEnable(GL_CULL_FACE); glCullFace(GL_FRONT); glFrontFace(GL_CW);
        glp_UseProgram(r->programOutline); glp_UniformMatrix4fv(r->outModelView, 1, GL_FALSE, modelView.m); glp_UniformMatrix4fv(r->outProjection, 1, GL_FALSE, projection.m); glp_Uniform2f(r->outViewport, (float)width, (float)height); glp_BindVertexArray(r->vao);
        float resScale = sqrtf(fmaxf(0.5f, (float)height / 800.0f));
        for (int mi = 0; mi < matCount; ++mi) {
            const PmxMaterial *mat = &m->materials[mi]; if ((mat->drawFlags & 0x10) == 0 || mat->edgeSize <= 0 || mat->indexCount <= 0 || eff[mi].diffuse[3] < 0.05f || (size_t)mat->indexOffset + (size_t)mat->indexCount > (size_t)m->indexCount) continue;
            if (eff[mi].blend && eff[mi].texIndex >= 0 && eff[mi].texIndex < r->textureCount) { const TextureInfo *t = &r->textures[eff[mi].texIndex]; if (t->loaded && t->hasAlpha && t->opaqueCoverage < 0.15f) continue; }
            int okind = matKind[mi]; if (okind == 4 || okind == 6) continue;
            float px = fmaxf(0.32f, fminf(mat->edgeSize, 2.0f) * 0.72f * resScale); glp_Uniform1f(r->outPixels, px);
            float inkR = 0.14f, inkG = 0.16f, inkB = 0.34f; if (okind == 5) { inkR = 0.40f; inkG = 0.22f; inkB = 0.24f; } else if (okind == 1) { inkR = 0.36f; inkG = 0.22f; inkB = 0.22f; } else if (okind == 2) { inkR = 0.20f; inkG = 0.12f; inkB = 0.26f; } else if (okind == 3) { inkR = 0.20f; inkG = 0.16f; inkB = 0.31f; }
            glp_Uniform4f(r->outColor, inkR, inkG, inkB, clamp01(mat->edgeColor[3] * eff[mi].diffuse[3])); glDrawElements(GL_TRIANGLES, mat->indexCount, GL_UNSIGNED_INT, (const void *)(uintptr_t)((size_t)mat->indexOffset * sizeof(uint32_t)));
        }
        glCullFace(GL_BACK); glDisable(GL_CULL_FACE);
        glp_UseProgram(r->programModel); glp_UniformMatrix4fv(u->modelView, 1, GL_FALSE, modelView.m); glp_UniformMatrix4fv(u->projection, 1, GL_FALSE, projection.m); glp_Uniform3f(u->lightDir, lightView.x, lightView.y, lightView.z); glp_Uniform3f(u->fillDir, fillView.x, fillView.y, fillView.z); glp_Uniform3f(u->rimDir, rimView.x, rimView.y, rimView.z); glp_Uniform1f(u->hdrBoost, r->profile.hdr_mode > 0 ? 1.0f : 0.0f);
        glp_Uniform1i(u->texture, 0); glp_Uniform1i(u->sphereMap, 1); glp_Uniform1i(u->toonRamp, 2); glp_Uniform1i(u->shadowMap, 3); glp_UniformMatrix4fv(u->lightVP, 1, GL_FALSE, lightVP.m); glp_Uniform2f(u->shadowTexel, shadowActive ? 1.0f / (float)r->shadowMapSize : 0, shadowActive ? 1.0f / (float)r->shadowMapSize : 0); glp_Uniform1i(u->shadowTaps, shadowActive ? r->profile.shadow_taps : 0); glp_Uniform1f(u->shadowStrength, shadowActive ? 1.0f : 0.0f);
        glp_ActiveTexture(GL_TEXTURE3); glBindTexture(GL_TEXTURE_2D, shadowActive ? r->shadowTex : r->whiteTexture); glp_ActiveTexture(GL_TEXTURE2); glBindTexture(GL_TEXTURE_2D, r->rampGeneric); glp_ActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, r->whiteTexture); glp_ActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, r->whiteTexture);
    }
    for (int pass = 0; pass < 2; ++pass) {
        int blendingPass = pass == 1; if (!blendingPass) glDisable(GL_BLEND); else glEnable(GL_BLEND);
        for (int mi = 0; mi < matCount; ++mi) {
            const PmxMaterial *mat = &m->materials[mi]; if (mat->indexCount <= 0 || (eff[mi].blend != 0) != (blendingPass != 0)) continue; if ((size_t)mat->indexOffset + (size_t)mat->indexCount > (size_t)m->indexCount) continue;
            const TextureInfo *tex = NULL; GLuint texId = r->whiteTexture; int overlay = 0;
            if (eff[mi].texIndex >= 0 && eff[mi].texIndex < r->textureCount && r->textures[eff[mi].texIndex].loaded) { tex = &r->textures[eff[mi].texIndex]; texId = tex->id; overlay = tex->hasAlpha && tex->opaqueCoverage < 0.05f && eff[mi].diffuse[3] > 0.5f; }
            glp_ActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, texId);
            int useSphere = mat->sphereIndex >= 0 && mat->sphereIndex < r->textureCount && r->sphereTextures[mat->sphereIndex].loaded && mat->sphereMode >= 1 && mat->sphereMode <= 3;
            if (useSphere) { glp_ActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, r->sphereTextures[mat->sphereIndex].id); glp_Uniform1i(u->hasSphere, 1); glp_Uniform1i(u->sphereMode, (GLint)mat->sphereMode); glp_Uniform1f(u->sphereStrength, mat->sphereMode == 2 ? 0.75f : (mat->sphereMode == 1 ? 0.85f : 1.0f)); } else { glp_Uniform1i(u->hasSphere, 0); glp_Uniform1i(u->sphereMode, 0); }
            glp_ActiveTexture(GL_TEXTURE0);
            int kind = matKind[mi]; int isFace = kind == 5, isEye = kind == 4 || kind == 6, isHair = kind == 2, isSkin = kind == 1;
            GLuint rampId = r->rampGeneric; int flatShade = 0;
            if (mat->toonFlag == 0 && mat->toonIndex >= 0 && mat->toonIndex < r->textureCount && r->textures[mat->toonIndex].loaded) rampId = r->textures[mat->toonIndex].id;
            else if (isEye) { flatShade = 1; rampId = r->rampFlat; }
            else if (isFace && skinRampId) rampId = skinRampId; else if (isHair && hairRampId) rampId = hairRampId; else if (isSkin && skinRampId) rampId = skinRampId;
            if (isEye) flatShade = 1;
            glp_ActiveTexture(GL_TEXTURE2); glBindTexture(GL_TEXTURE_2D, rampId); glp_ActiveTexture(GL_TEXTURE0);
            float rimStrength = 0.10f; if (isEye) rimStrength = 0.0f; else if (isFace || isSkin) rimStrength = 0.045f; else if (isHair) rimStrength = 0.12f; else if (kind == 3) rimStrength = 0.12f;
            float shadowScale = 1.0f; if (isFace || isSkin || isEye) shadowScale = 0.0f; else if (isHair) shadowScale = 0.72f; else if (kind == 3) shadowScale = 0.85f;
            glp_Uniform4f(u->diffuse, eff[mi].diffuse[0], eff[mi].diffuse[1], eff[mi].diffuse[2], eff[mi].diffuse[3]); glp_Uniform3f(u->specular, mat->specular[0], mat->specular[1], mat->specular[2]); glp_Uniform1f(u->specularStrength, mat->specularStrength); glp_Uniform1i(u->flatShade, flatShade); glp_Uniform1i(u->materialKind, kind); glp_Uniform1f(u->rimStrength, rimStrength); glp_Uniform1f(u->shadowStrength, shadowActive ? shadowScale : 0.0f);
            if (overlay) { glEnable(GL_POLYGON_OFFSET_FILL); glPolygonOffset(-1.0f, -1.0f); glDepthMask(GL_FALSE); } else glDepthMask(GL_TRUE);
            glDrawElements(GL_TRIANGLES, mat->indexCount, GL_UNSIGNED_INT, (const void *)(uintptr_t)((size_t)mat->indexOffset * sizeof(uint32_t)));
            if (overlay) { glDisable(GL_POLYGON_OFFSET_FILL); glDepthMask(GL_TRUE); }
        }
    }
    glPolygonMode(GL_FRONT_AND_BACK, GL_FILL); glp_BindVertexArray(0); glp_UseProgram(0); free(eff); free(matKind);
    if (r->offscreenReady) {
        if (r->profile.msaa_samples >= 2 && r->msaaFbo) { glp_BindFramebuffer(GL_READ_FRAMEBUFFER, r->msaaFbo); glp_BindFramebuffer(GL_DRAW_FRAMEBUFFER, r->resolveFbo); glReadBuffer(GL_COLOR_ATTACHMENT0); glp_BlitFramebuffer(0, 0, width, height, 0, 0, width, height, GL_COLOR_BUFFER_BIT, GL_NEAREST); }
        if (r->bloomActive && r->bloomTex[0] && r->programBright && r->programBlur) {
            glDisable(GL_DEPTH_TEST); glDisable(GL_CULL_FACE); glDisable(GL_BLEND); glp_BindVertexArray(r->bgVao);
            glp_BindFramebuffer(GL_FRAMEBUFFER, r->bloomFbo[0]); glViewport(0, 0, r->bloomW, r->bloomH); glp_UseProgram(r->programBright); glp_ActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, r->resolveTex); glp_Uniform1i(r->brightTex, 0); glp_Uniform2f(r->brightTexel, 1.0f / (float)width, 1.0f / (float)height); glDrawArrays(GL_TRIANGLES, 0, 3);
            glp_UseProgram(r->programBlur); glp_Uniform1i(r->blurTex, 0); glp_Uniform1i(r->blurRadius, r->bloomRadius); glp_BindFramebuffer(GL_FRAMEBUFFER, r->bloomFbo[1]); glBindTexture(GL_TEXTURE_2D, r->bloomTex[0]); glp_Uniform2f(r->blurDir, 1.0f / (float)r->bloomW, 0.0f); glDrawArrays(GL_TRIANGLES, 0, 3);
            glp_BindFramebuffer(GL_FRAMEBUFFER, r->bloomFbo[0]); glBindTexture(GL_TEXTURE_2D, r->bloomTex[1]); glp_Uniform2f(r->blurDir, 0.0f, 1.0f / (float)r->bloomH); glDrawArrays(GL_TRIANGLES, 0, 3); glBindTexture(GL_TEXTURE_2D, 0); glp_UseProgram(0);
        }
        glp_BindFramebuffer(GL_FRAMEBUFFER, 0); glViewport(0, 0, width, height); glDisable(GL_DEPTH_TEST); glDisable(GL_CULL_FACE); glDisable(GL_BLEND); glp_UseProgram(r->programResolve); glp_ActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, r->resolveTex); glp_Uniform1i(r->resolveColor, 0); glp_ActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, (r->bloomActive && r->bloomTex[0]) ? r->bloomTex[0] : r->whiteTexture); glp_Uniform1i(r->resolveBloomTex, 1);
        glp_Uniform1f(r->resolveBloomStrength, (r->bloomActive && r->bloomTex[0]) ? (r->profile.tier == GPU_MEDIUM ? 0.06f : 0.09f) : 0.0f); glp_Uniform1f(r->resolveExtent, (float)r->profile.film_radius_px); glp_ActiveTexture(GL_TEXTURE0); glp_BindVertexArray(r->bgVao); glDrawArrays(GL_TRIANGLES, 0, 3); glp_BindVertexArray(0); glBindTexture(GL_TEXTURE_2D, 0); glp_ActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, 0); glp_ActiveTexture(GL_TEXTURE0); glp_UseProgram(0);
    }
}
typedef struct PngCtx { HANDLE file; } PngCtx;
static void png_write_cb(void *ctx, void *data, int size) { PngCtx *c = (PngCtx *)ctx; DWORD wr = 0; WriteFile(c->file, data, (DWORD)size, &wr, NULL); }
int renderer_save_png(Renderer *r, const wchar_t *path, int width, int height, char *err, size_t errCap) {
    (void)r; if (width <= 0 || height <= 0) { if (err && errCap) _snprintf(err, errCap, "invalid image size"); return 0; }
    unsigned char *pixels = (unsigned char *)mc_xmalloc((size_t)width * (size_t)height * 4); glFinish(); glPixelStorei(GL_PACK_ALIGNMENT, 1); glReadBuffer(GL_BACK); glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    HANDLE h = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL); if (h == INVALID_HANDLE_VALUE) { if (err && errCap) _snprintf(err, errCap, "cannot create PNG (Win32 error %lu)", (unsigned long)GetLastError()); free(pixels); return 0; }
    PngCtx ctx = { h }; stbi_flip_vertically_on_write(1); int ok = stbi_write_png_to_func(png_write_cb, &ctx, width, height, 4, pixels, width * 4); CloseHandle(h); free(pixels);
    if (!ok) { if (err && errCap) _snprintf(err, errCap, "PNG encode failed"); return 0; } return 1;
}
