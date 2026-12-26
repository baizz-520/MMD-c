#include "mmdc_vmd.h"
#include "mmdc_common.h"
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

float vmd_ease(const VmdCurve *c, float t) {
    if (t <= 0) return 0; if (t >= 1) return 1;
    float x1 = c->x1, y1 = c->y1, x2 = c->x2, y2 = c->y2;
    if (x1 == 0 && y1 == 0 && x2 == 0 && y2 == 0) return t;
    x1 = mc_clampf(x1, 0, 1); x2 = mc_clampf(x2, 0, 1); y1 = mc_clampf(y1, 0, 1); y2 = mc_clampf(y2, 0, 1);
    float lo = 0, hi = 1, s = t;
    for (int i = 0; i < 24; ++i) {
        s = (lo + hi) * 0.5f; float u = 1 - s;
        float bx = 3 * u * u * s * x1 + 3 * u * s * s * x2 + s * s * s;
        if (bx < t) lo = s; else hi = s;
    }
    float u = 1 - s;
    return mc_clampf(3 * u * u * s * y1 + 3 * u * s * s * y2 + s * s * s, 0, 1);
}

char *vmd_decode_sjis(const uint8_t *data, size_t maxLen) {
    size_t n = 0; while (n < maxLen && data[n]) ++n;
    if (!n) return mc_xstrdup("");
    wchar_t buf[128]; int wn = MultiByteToWideChar(932, 0, (const char *)data, (int)n, buf, 128);
    if (wn > 0) { buf[wn < 127 ? wn : 127] = 0; return mc_wcs_to_utf8(buf); }
    return mc_xstrndup((const char *)data, n);
}

typedef struct RV { const uint8_t *d; size_t size, pos; int fail; } RV;
static size_t rem(RV *r) { return r->size - r->pos; }
static int need(RV *r, size_t n) { if (r->fail || n > rem(r)) { r->fail = 1; return 0; } return 1; }
static uint8_t u8(RV *r) { if (!need(r, 1)) return 0; return r->d[r->pos++]; }
static uint32_t u32(RV *r) { if (!need(r, 4)) return 0; uint32_t v = (uint32_t)r->d[r->pos] | ((uint32_t)r->d[r->pos + 1] << 8) | ((uint32_t)r->d[r->pos + 2] << 16) | ((uint32_t)r->d[r->pos + 3] << 24); r->pos += 4; return v; }
static float f32(RV *r) { uint32_t b = u32(r); float f; memcpy(&f, &b, 4); return f; }
static Vec3 v3r(RV *r) { Vec3 v; v.x = f32(r); v.y = f32(r); v.z = f32(r); return v; }
static void skip(RV *r, size_t n) { if (need(r, n)) r->pos += n; }
static char *sjisAt(RV *r, size_t n) { if (!need(r, n)) return mc_xstrdup(""); char *s = vmd_decode_sjis(r->d + r->pos, n); r->pos += n; return s; }
static VmdCurve mkCurve(const uint8_t *raw, int ix1, int iy1, int ix2, int iy2) { VmdCurve c; c.x1 = raw[ix1] / 127.0f; c.y1 = raw[iy1] / 127.0f; c.x2 = raw[ix2] / 127.0f; c.y2 = raw[iy2] / 127.0f; return c; }

static int cmpBoneKey(const void *a, const void *b) { uint32_t fa = ((const VmdBoneKey *)a)->frame, fb = ((const VmdBoneKey *)b)->frame; return fa < fb ? -1 : (fa > fb ? 1 : 0); }
static int cmpMorphKey(const void *a, const void *b) { uint32_t fa = ((const VmdMorphKey *)a)->frame, fb = ((const VmdMorphKey *)b)->frame; return fa < fb ? -1 : (fa > fb ? 1 : 0); }
static int findOrAddBone(VmdMotion *m, const char *name) {
    for (int i = 0; i < m->boneTrackCount; ++i) if (strcmp(m->boneTracks[i].name, name) == 0) return i;
    VmdBoneTrack t; memset(&t, 0, sizeof t); t.name = mc_xstrdup(name);
    MC_PUSH(m->boneTracks, m->boneTrackCount, m->boneTrackCap, t, VmdBoneTrack); return m->boneTrackCount - 1;
}
static int findOrAddMorph(VmdMotion *m, char *name) {
    for (int i = 0; i < m->morphTrackCount; ++i) if (strcmp(m->morphTracks[i].name, name) == 0) { free(name); return i; }
    VmdMorphTrack t; memset(&t, 0, sizeof t); t.name = name;
    MC_PUSH(m->morphTracks, m->morphTrackCount, m->morphTrackCap, t, VmdMorphTrack); return m->morphTrackCount - 1;
}

int vmd_load(VmdMotion *m, const wchar_t *path, char *err, size_t errCap) {
    memset(m, 0, sizeof *m); if (errCap) err[0] = 0;
    HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) { _snprintf(err, errCap, "cannot open VMD (Win32 error %lu)", (unsigned long)GetLastError()); return 0; }
    LARGE_INTEGER li; if (!GetFileSizeEx(h, &li) || li.QuadPart < 0 || li.QuadPart > (1LL << 30)) { CloseHandle(h); _snprintf(err, errCap, "bad VMD size"); return 0; }
    size_t sz = (size_t)li.QuadPart; uint8_t *b = (uint8_t *)mc_xmalloc(sz ? sz : 1); DWORD got = 0; size_t done = 0;
    while (done < sz) { DWORD chunk = (DWORD)((sz - done > (16u << 20)) ? (16u << 20) : (sz - done)); if (!ReadFile(h, b + done, chunk, &got, NULL) || !got) break; done += got; }
    CloseHandle(h); if (done != sz) { free(b); _snprintf(err, errCap, "read VMD failed"); return 0; }
    if (sz < 50) { free(b); _snprintf(err, errCap, "VMD file too short"); return 0; }
    m->header = vmd_decode_sjis(b, 30); m->modelName = vmd_decode_sjis(b + 30, 20);
    if (!strstr(m->header, "Vocaloid Motion Data")) { free(b); _snprintf(err, errCap, "not a valid VMD (bad header)"); vmd_free(m); return 0; }
    RV rr = { b, sz, 50, 0 }; RV *r = &rr; int ok = 0;
    uint32_t bc = u32(r); if (r->fail || rem(r) < (size_t)bc * 111u) { _snprintf(err, errCap, "VMD bone keys exceed file size"); goto done; }
    m->boneKeyCount = (int)bc;
    for (uint32_t i = 0; i < bc; ++i) {
        RV tmp = { b, sz, r->pos, 0 }; char *name = sjisAt(&tmp, 15); r->pos += 15;
        VmdBoneKey k; memset(&k, 0, sizeof k); k.frame = u32(r); k.translation = v3r(r); k.rotation.x = f32(r); k.rotation.y = f32(r); k.rotation.z = f32(r); k.rotation.w = f32(r); k.rotation = q_normalize(k.rotation);
        if (!need(r, 64)) { free(name); break; }
        const uint8_t *raw = b + r->pos; r->pos += 64;
        k.cx = mkCurve(raw, 0, 4, 8, 12); k.cy = mkCurve(raw, 1, 5, 9, 13); k.cz = mkCurve(raw, 17, 6, 10, 14); k.cr = mkCurve(raw, 18, 7, 11, 15);
        int ti = findOrAddBone(m, name); free(name);
        MC_PUSH(m->boneTracks[ti].keys, m->boneTracks[ti].count, m->boneTracks[ti].cap, k, VmdBoneKey);
        if (k.frame > m->maxFrame) m->maxFrame = k.frame;
    }
    if (r->fail) { _snprintf(err, errCap, "VMD bone data truncated"); goto done; }
    for (int i = 0; i < m->boneTrackCount; ++i) qsort(m->boneTracks[i].keys, (size_t)m->boneTracks[i].count, sizeof(VmdBoneKey), cmpBoneKey);
    uint32_t moc = u32(r); if (r->fail || rem(r) < (size_t)moc * 23u) { _snprintf(err, errCap, "VMD morph keys exceed file size"); goto done; }
    m->morphKeyCount = (int)moc;
    for (uint32_t i = 0; i < moc; ++i) {
        char *name = sjisAt(r, 15); VmdMorphKey k; k.frame = u32(r); k.weight = f32(r); if (r->fail) { free(name); break; }
        int ti = findOrAddMorph(m, name); MC_PUSH(m->morphTracks[ti].keys, m->morphTracks[ti].count, m->morphTracks[ti].cap, k, VmdMorphKey);
        if (k.frame > m->maxFrame) m->maxFrame = k.frame;
    }
    if (r->fail) { _snprintf(err, errCap, "VMD morph data truncated"); goto done; }
    for (int i = 0; i < m->morphTrackCount; ++i) qsort(m->morphTracks[i].keys, (size_t)m->morphTracks[i].count, sizeof(VmdMorphKey), cmpMorphKey);
    // optional camera / light sections
    if (rem(r) >= 4) { uint32_t cc = u32(r); m->cameraKeyCount = (int)cc; if (cc > 10000000u || rem(r) < (size_t)cc * 61u) { m->cameraKeyCount = 0; ok = 1; goto done; } skip(r, (size_t)cc * 61u); }
    if (rem(r) >= 4) { uint32_t lc = u32(r); m->lightKeyCount = (int)lc; if (lc > 10000000u || rem(r) < (size_t)lc * 28u) { m->lightKeyCount = 0; ok = 1; goto done; } skip(r, (size_t)lc * 28u); }
    if (rem(r) >= 4) { uint32_t sc = u32(r); m->selfShadowKeyCount = (int)sc; if (rem(r) >= (size_t)sc * 9u) skip(r, (size_t)sc * 9u); else if (rem(r) >= (size_t)sc * 5u) skip(r, (size_t)sc * 5u); else { ok = 1; goto done; } }
    if (rem(r) >= 4) {
        uint32_t pc = u32(r); m->propertyKeyCount = (int)pc; if (pc > 1000000u) { ok = 1; goto done; }
        for (uint32_t i = 0; i < pc; ++i) {
            if (rem(r) < 9) break; uint32_t frame = u32(r); u8(r); uint32_t ic = u32(r);
            if (ic > 100000u || rem(r) < (size_t)ic * 21u) break;
            for (uint32_t j = 0; j < ic; ++j) { char *name = sjisAt(r, 20); int en = u8(r) != 0; VmdIkState s; s.frame = frame; s.boneName = name; s.enabled = en; MC_PUSH(m->ikStates, m->ikCount, m->ikCap, s, VmdIkState); if (frame > m->maxFrame) m->maxFrame = frame; }
        }
    }
    ok = 1;
done:
    free(b);
    if (!ok) { if (errCap && !err[0]) _snprintf(err, errCap, "VMD parse failed"); vmd_free(m); }
    return ok;
}
void vmd_free(VmdMotion *m) {
    if (!m) return; free(m->header); free(m->modelName);
    for (int i = 0; i < m->boneTrackCount; ++i) { free(m->boneTracks[i].name); free(m->boneTracks[i].keys); } free(m->boneTracks);
    for (int i = 0; i < m->morphTrackCount; ++i) { free(m->morphTracks[i].name); free(m->morphTracks[i].keys); } free(m->morphTracks);
    for (int i = 0; i < m->ikCount; ++i) free(m->ikStates[i].boneName); free(m->ikStates);
    memset(m, 0, sizeof *m);
}
