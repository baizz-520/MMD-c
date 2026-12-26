#include "mmdc_pmx.h"
#include "mmdc_common.h"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <stdarg.h>

typedef struct Reader { const uint8_t *d; size_t size, pos; int failed; } Reader;
static int r_need(Reader *r, size_t n) { if (r->failed || n > r->size - r->pos) { r->failed = 1; return 0; } return 1; }
static uint8_t r_u8(Reader *r) { if (!r_need(r, 1)) return 0; return r->d[r->pos++]; }
static int8_t r_i8(Reader *r) { return (int8_t)r_u8(r); }
static uint16_t r_u16(Reader *r) { if (!r_need(r, 2)) return 0; uint16_t v = (uint16_t)(r->d[r->pos] | (r->d[r->pos + 1] << 8)); r->pos += 2; return v; }
static int16_t r_i16(Reader *r) { return (int16_t)r_u16(r); }
static uint32_t r_u32(Reader *r) { if (!r_need(r, 4)) return 0; uint32_t v = (uint32_t)r->d[r->pos] | ((uint32_t)r->d[r->pos + 1] << 8) | ((uint32_t)r->d[r->pos + 2] << 16) | ((uint32_t)r->d[r->pos + 3] << 24); r->pos += 4; return v; }
static int32_t r_i32(Reader *r) { return (int32_t)r_u32(r); }
static float r_f32(Reader *r) { uint32_t b = r_u32(r); float f; memcpy(&f, &b, 4); return f; }
static Vec3 r_vec3(Reader *r) { Vec3 v; v.x = r_f32(r); v.y = r_f32(r); v.z = r_f32(r); return v; }
static void r_skip(Reader *r, size_t n) { if (r_need(r, n)) r->pos += n; }
static int32_t r_idx(Reader *r, int sz) {
    if (sz == 1) return r_i8(r); if (sz == 2) return r_i16(r); if (sz == 4) return r_i32(r); r->failed = 1; return -1;
}
static uint32_t r_vidx(Reader *r, int sz) {
    if (sz == 1) return r_u8(r); if (sz == 2) return r_u16(r); if (sz == 4) return r_u32(r); r->failed = 1; return 0;
}
static int r_count(Reader *r, int32_t c, const char *what, char *err, size_t errCap) {
    if (r->failed || c < 0 || c > 100000000) { _snprintf(err, errCap, "invalid %s count %d", what, (int)c); return -1; }
    return c;
}
static char *r_text(Reader *r, uint8_t enc) {
    int32_t len = r_i32(r);
    if (r->failed || len < 0 || (size_t)len > r->size - r->pos) { r->failed = 1; return mc_xstrdup(""); }
    const uint8_t *raw = r->d + r->pos; r->pos += (size_t)len;
    if (enc == 0) {
        int wlen = len / 2;
        if (wlen == 0) return mc_xstrdup("");
        wchar_t *w = (wchar_t *)mc_xcalloc((size_t)(wlen + 1) * sizeof(wchar_t));
        for (int i = 0; i < wlen; ++i) w[i] = (wchar_t)(uint16_t)(raw[2 * i] | (raw[2 * i + 1] << 8));
        char *u = mc_wcs_to_utf8(w); free(w); return u;
    }
    return mc_xstrndup((const char *)raw, (size_t)len);
}

static void warn(PmxModel *m, const char *fmt, ...) {
    char buf[512]; va_list ap; va_start(ap, fmt); vsnprintf(buf, sizeof buf, fmt, ap); va_end(ap);
    MC_PUSH(m->warnings, m->warningCount, m->warningCap, mc_xstrdup(buf), char *);
}

static int read_file(const wchar_t *path, uint8_t **out, size_t *outSize, char *err, size_t errCap) {
    HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) { _snprintf(err, errCap, "cannot open PMX (Win32 error %lu)", (unsigned long)GetLastError()); return 0; }
    LARGE_INTEGER sz; if (!GetFileSizeEx(h, &sz) || sz.QuadPart < 0 || sz.QuadPart > (1LL << 30)) { CloseHandle(h); _snprintf(err, errCap, "cannot read PMX size"); return 0; }
    *outSize = (size_t)sz.QuadPart; *out = (uint8_t *)mc_xmalloc(*outSize ? *outSize : 1);
    size_t done = 0;
    while (done < *outSize) {
        DWORD got = 0, chunk = (DWORD)((*outSize - done > (16u << 20)) ? (16u << 20) : (*outSize - done));
        if (!ReadFile(h, *out + done, chunk, &got, NULL) || got == 0) { CloseHandle(h); _snprintf(err, errCap, "read PMX failed (Win32 error %lu)", (unsigned long)GetLastError()); return 0; }
        done += got;
    }
    CloseHandle(h); return 1;
}

int pmx_load_mem(PmxModel *m, const uint8_t *input, size_t inputSize, char *err, size_t errCap) {
    memset(m, 0, sizeof *m); if (errCap) err[0] = 0;
    const uint8_t *bytes = input; size_t size = inputSize;
    if (!bytes || size == 0) { if (err && errCap) _snprintf(err, errCap, "empty PMX input"); return 0; }
    Reader rr = { bytes, size, 0, 0 }; Reader *r = &rr;
    int ok = 0;
    #define FAIL(msg) do { _snprintf(err, errCap, "%s (offset %zu)", msg, r->pos); goto done; } while (0)
    #define NEED(cond, msg) do { if (!(cond) || r->failed) FAIL(msg); } while (0)

    if (size < 4) FAIL("PMX truncated");
    { if (memcmp(bytes, "PMX ", 4) != 0) FAIL("not a PMX file (bad magic)"); r->pos = 4; }
    m->version = r_f32(r);
    int gcount = r_u8(r); if (gcount < 8) FAIL("PMX global settings too short");
    uint8_t g[16] = {0}; for (int i = 0; i < gcount; ++i) { uint8_t b = r_u8(r); if (i < 16) g[i] = b; }
    m->encoding = g[0]; m->additionalUVCount = g[1];
    int vsz = g[2], tsz = g[3], msz = g[4], bsz = g[5], mosz = g[6], rsz = g[7];
    int sizesOk = (vsz == 1 || vsz == 2 || vsz == 4) && (m->encoding <= 1);
    for (int k = 0; k < 5; ++k) { int s = tsz; if (k == 1) s = msz; if (k == 2) s = bsz; if (k == 3) s = mosz; if (k == 4) s = rsz; if (s != 1 && s != 2 && s != 4) sizesOk = 0; }
    if (!sizesOk) FAIL("unsupported PMX index/encoding size");
    m->name = r_text(r, m->encoding); m->nameEn = r_text(r, m->encoding); m->comment = r_text(r, m->encoding); m->commentEn = r_text(r, m->encoding);
    NEED(!r->failed, "PMX header text truncated");

    int vc = r_count(r, r_i32(r), "vertex", err, errCap); if (vc < 0 || vc > 5000000) FAIL("invalid vertex count");
    m->vertices = (PmxVertex *)mc_xcalloc((size_t)(vc ? vc : 1) * sizeof(PmxVertex)); m->vertexCount = vc;
    for (int i = 0; i < vc; ++i) {
        PmxVertex *v = &m->vertices[i];
        v->position = r_vec3(r); v->normal = r_vec3(r); v->uv.x = r_f32(r); v->uv.y = r_f32(r);
        r_skip(r, (size_t)m->additionalUVCount * 16u);
        v->weightType = r_u8(r); v->bones[0] = v->bones[1] = v->bones[2] = v->bones[3] = -1;
        switch (v->weightType) {
            case 0: v->bones[0] = r_idx(r, bsz); v->weights[0] = 1.0f; break;
            case 1: v->bones[0] = r_idx(r, bsz); v->bones[1] = r_idx(r, bsz); v->weights[0] = r_f32(r); v->weights[1] = 1.0f - v->weights[0]; break;
            case 2: case 4: for (int k = 0; k < 4; ++k) v->bones[k] = r_idx(r, bsz); for (int k = 0; k < 4; ++k) v->weights[k] = r_f32(r); break;
            case 3: v->bones[0] = r_idx(r, bsz); v->bones[1] = r_idx(r, bsz); v->weights[0] = r_f32(r); v->weights[1] = 1.0f - v->weights[0]; r_skip(r, 36); break;
            default: _snprintf(err, errCap, "unsupported vertex weight type %u at vertex %d", v->weightType, i); goto done;
        }
        v->edgeScale = r_f32(r); if (r->failed) FAIL("PMX vertex data truncated");
    }
    int ic = r_count(r, r_i32(r), "face index", err, errCap); if (ic < 0 || (ic % 3) != 0 || ic > 100000000) FAIL("invalid face index count");
    m->indices = (uint32_t *)mc_xmalloc((size_t)(ic ? ic : 1) * sizeof(uint32_t)); m->indexCount = ic;
    for (int i = 0; i < ic; ++i) { uint32_t vi = r_vidx(r, vsz); if (r->failed || vi >= (uint32_t)vc) FAIL("face index out of range"); m->indices[i] = vi; }
    int tc = r_count(r, r_i32(r), "texture", err, errCap); if (tc < 0) FAIL("invalid texture count");
    if (tc) { m->texturePaths = (char **)mc_xmalloc((size_t)tc * sizeof(char *)); m->textureCount = tc; for (int i = 0; i < tc; ++i) m->texturePaths[i] = r_text(r, m->encoding); }
    int mc = r_count(r, r_i32(r), "material", err, errCap); if (mc < 0) FAIL("invalid material count");
    m->materials = (PmxMaterial *)mc_xcalloc((size_t)(mc ? mc : 1) * sizeof(PmxMaterial)); m->materialCount = mc;
    for (int i = 0; i < mc; ++i) {
        PmxMaterial *mat = &m->materials[i];
        mat->name = r_text(r, m->encoding); mat->nameEn = r_text(r, m->encoding);
        for (int k = 0; k < 4; ++k) mat->diffuse[k] = r_f32(r);
        for (int k = 0; k < 3; ++k) mat->specular[k] = r_f32(r);
        mat->specularStrength = r_f32(r); for (int k = 0; k < 3; ++k) mat->ambient[k] = r_f32(r);
        mat->drawFlags = r_u8(r); for (int k = 0; k < 4; ++k) mat->edgeColor[k] = r_f32(r); mat->edgeSize = r_f32(r);
        mat->textureIndex = r_idx(r, tsz); mat->sphereIndex = r_idx(r, tsz); mat->sphereMode = r_u8(r); mat->toonFlag = r_u8(r);
        mat->toonIndex = mat->toonFlag == 0 ? r_idx(r, tsz) : (int32_t)r_u8(r);
        mat->memo = r_text(r, m->encoding); mat->indexCount = r_i32(r); if (r->failed) FAIL("PMX material truncated");
    }
    { size_t running = 0; for (int i = 0; i < mc; ++i) { PmxMaterial *mat = &m->materials[i]; mat->indexOffset = (int32_t)running; if (mat->indexCount < 0) mat->indexCount = 0; if (running > (size_t)ic || (size_t)mat->indexCount > (size_t)ic - running) { warn(m, "material \"%s\" index range clipped", mat->name); mat->indexCount = (int32_t)((size_t)ic - running); } running += (size_t)mat->indexCount; } }
    int bc = r_count(r, r_i32(r), "bone", err, errCap); if (bc < 0 || bc > 2000000) FAIL("invalid bone count");
    m->bones = (PmxBone *)mc_xcalloc((size_t)(bc ? bc : 1) * sizeof(PmxBone)); m->boneCount = bc;
    for (int i = 0; i < bc; ++i) {
        PmxBone *b = &m->bones[i]; b->tailBone = b->inheritParent = b->ikTarget = -1;
        b->name = r_text(r, m->encoding); b->nameEn = r_text(r, m->encoding); b->position = r_vec3(r);
        b->parent = r_idx(r, bsz); b->layer = r_i32(r); b->flags = r_u16(r);
        if (b->flags & 0x0001) { b->tailIsBone = 1; b->tailBone = r_idx(r, bsz); } else b->tailOffset = r_vec3(r);
        if (b->flags & 0x0180) { b->hasInherit = 1; b->inheritParent = r_idx(r, bsz); b->inheritRate = r_f32(r); }
        if (b->flags & 0x0400) { b->hasFixedAxis = 1; b->fixedAxis = r_vec3(r); }
        if (b->flags & 0x0800) { b->hasLocalAxis = 1; b->localX = r_vec3(r); b->localZ = r_vec3(r); }
        if (b->flags & 0x2000) r_i32(r);
        if (b->flags & 0x0020) {
            b->hasIk = 1; b->ikTarget = r_idx(r, bsz); b->ikLoopCount = r_i32(r); b->ikLimit = r_f32(r);
            int lc = r_count(r, r_i32(r), "IK link", err, errCap); if (lc < 0 || lc > 100000) FAIL("invalid IK link count");
            b->ikLinkCount = lc; b->ikLinks = (PmxIkLink *)mc_xcalloc((size_t)(lc ? lc : 1) * sizeof(PmxIkLink));
            for (int l = 0; l < lc; ++l) { PmxIkLink *ln = &b->ikLinks[l]; ln->bone = r_idx(r, bsz); ln->hasLimit = r_u8(r) != 0; if (ln->hasLimit) { ln->limitMin = r_vec3(r); ln->limitMax = r_vec3(r); } }
        }
        if (r->failed) FAIL("PMX bone truncated");
    }
    int moc = r_count(r, r_i32(r), "morph", err, errCap); if (moc < 0 || moc > 2000000) FAIL("invalid morph count");
    m->morphs = (PmxMorph *)mc_xcalloc((size_t)(moc ? moc : 1) * sizeof(PmxMorph)); m->morphCount = moc;
    for (int i = 0; i < moc; ++i) {
        PmxMorph *mo = &m->morphs[i]; mo->name = r_text(r, m->encoding); mo->nameEn = r_text(r, m->encoding); mo->panel = r_u8(r); mo->type = r_u8(r);
        int oc = r_count(r, r_i32(r), "morph offset", err, errCap); if (oc < 0 || oc > 5000000) FAIL("invalid morph offset count");
        if (mo->type == 1) mo->vertexOffsets = (PmxVertMorphOffset *)mc_xmalloc((size_t)(oc ? oc : 1) * sizeof(PmxVertMorphOffset));
        if (mo->type == 8) mo->materialOffsets = (PmxMatMorphOffset *)mc_xcalloc((size_t)(oc ? oc : 1) * sizeof(PmxMatMorphOffset));
        for (int j = 0; j < oc; ++j) {
            switch (mo->type) {
                case 0: case 9: r_idx(r, mosz); r_f32(r); break;
                case 1: { uint32_t vi = r_vidx(r, vsz); Vec3 off = r_vec3(r); if (!r->failed && vi < (uint32_t)m->vertexCount) { mo->vertexOffsets[mo->vertexCount].vertexIndex = vi; mo->vertexOffsets[mo->vertexCount].offset = off; mo->vertexCount++; } break; }
                case 2: r_idx(r, bsz); r_skip(r, 28); break;
                case 3: case 4: case 5: case 6: case 7: r_vidx(r, vsz); r_skip(r, 16); break;
                case 8: { PmxMatMorphOffset *o = &mo->materialOffsets[mo->materialCount++]; o->materialIndex = r_idx(r, msz); o->operation = r_u8(r); for (int k = 0; k < 4; ++k) o->diffuse[k] = r_f32(r); for (int k = 0; k < 3; ++k) o->specular[k] = r_f32(r); o->specularStrength = r_f32(r); for (int k = 0; k < 3; ++k) o->ambient[k] = r_f32(r); for (int k = 0; k < 4; ++k) o->edgeColor[k] = r_f32(r); o->edgeSize = r_f32(r); for (int k = 0; k < 4; ++k) o->texTint[k] = r_f32(r); for (int k = 0; k < 4; ++k) o->sphereTint[k] = r_f32(r); for (int k = 0; k < 4; ++k) o->toonTint[k] = r_f32(r); break; }
                case 10: r_idx(r, rsz); r_skip(r, 25); break;
                default: _snprintf(err, errCap, "unsupported morph type %u", mo->type); goto done;
            }
            if (r->failed) FAIL("PMX morph truncated");
        }
    }
    // Optional trailing sections: display frames, rigid bodies, joints. If damaged, keep the model for display.
    {
        int fc = r_i32(r); if (r->failed || fc < 0 || fc > 100000000) { r->failed = 0; warn(m, "optional display-frame section unreadable; kept display data"); goto optional_done; }
        for (int i = 0; i < fc; ++i) {
            char *a = r_text(r, m->encoding); char *b = r_text(r, m->encoding); free(a); free(b); r_u8(r);
            int ec = r_i32(r); if (r->failed || ec < 0 || ec > 100000000) { r->failed = 0; warn(m, "optional display-frame section unreadable; kept display data"); goto optional_done; }
            for (int j = 0; j < ec; ++j) { uint8_t kind = r_u8(r); r_idx(r, kind == 0 ? bsz : mosz); if (r->failed) break; }
            if (r->failed) break;
        }
        if (r->failed) { r->failed = 0; warn(m, "optional display-frame section unreadable; kept display data"); goto optional_done; }
        m->displayFrameCount = fc;
        int rc = r_i32(r); if (r->failed || rc < 0 || rc > 2000000) { r->failed = 0; warn(m, "optional rigid-body section unreadable"); goto optional_done; }
        m->rigidBodies = (PmxRigidBody *)mc_xcalloc((size_t)(rc ? rc : 1) * sizeof(PmxRigidBody)); m->rigidBodyCount = rc;
        for (int i = 0; i < rc; ++i) {
            PmxRigidBody *rb = &m->rigidBodies[i]; rb->name = r_text(r, m->encoding); rb->nameEn = r_text(r, m->encoding); rb->boneIndex = r_idx(r, bsz);
            rb->group = r_u8(r); rb->nonCollisionMask = r_u16(r); rb->shape = r_u8(r); rb->size = r_vec3(r); rb->position = r_vec3(r); rb->rotation = r_vec3(r);
            rb->mass = r_f32(r); rb->linearDamping = r_f32(r); rb->angularDamping = r_f32(r); rb->restitution = r_f32(r); rb->friction = r_f32(r); rb->physicsMode = r_u8(r);
            if (r->failed) { r->failed = 0; m->rigidBodyCount = i; warn(m, "rigid-body section truncated at #%d", i); goto optional_done; }
        }
        int jc = r_i32(r); if (r->failed || jc < 0 || jc > 2000000) { r->failed = 0; warn(m, "optional joint section unreadable"); goto optional_done; }
        m->joints = (PmxJoint *)mc_xcalloc((size_t)(jc ? jc : 1) * sizeof(PmxJoint)); m->jointCount = jc;
        for (int i = 0; i < jc; ++i) {
            PmxJoint *jt = &m->joints[i]; jt->name = r_text(r, m->encoding); jt->nameEn = r_text(r, m->encoding); jt->type = r_u8(r); jt->rigidA = r_idx(r, rsz); jt->rigidB = r_idx(r, rsz);
            jt->position = r_vec3(r); jt->rotation = r_vec3(r); jt->posMin = r_vec3(r); jt->posMax = r_vec3(r); jt->rotMin = r_vec3(r); jt->rotMax = r_vec3(r); jt->springPos = r_vec3(r); jt->springRot = r_vec3(r);
            if (r->failed) { r->failed = 0; m->jointCount = i; warn(m, "joint section truncated at #%d", i); goto optional_done; }
        }
        if (r->pos < r->size) warn(m, "%zu trailing bytes ignored", r->size - r->pos);
    }
optional_done:
    ok = 1;
done:
    if (!ok) { pmx_free(m); if (errCap && !err[0]) _snprintf(err, errCap, "PMX parse failed"); }
    return ok;
    #undef FAIL
    #undef NEED
}

int pmx_load(PmxModel *m, const wchar_t *path, char *err, size_t errCap) {
    uint8_t *raw = NULL; size_t rawSize = 0;
    if (!read_file(path, &raw, &rawSize, err, errCap)) return 0;
    int ok = pmx_load_mem(m, raw, rawSize, err, errCap);
    free(raw); return ok;
}

void pmx_free(PmxModel *m) {
    if (!m) return;
    free(m->name); free(m->nameEn); free(m->comment); free(m->commentEn);
    free(m->vertices); free(m->indices);
    for (int i = 0; i < m->textureCount; ++i) free(m->texturePaths[i]); free(m->texturePaths);
    for (int i = 0; i < m->materialCount; ++i) { free(m->materials[i].name); free(m->materials[i].nameEn); free(m->materials[i].memo); } free(m->materials);
    for (int i = 0; i < m->boneCount; ++i) { free(m->bones[i].name); free(m->bones[i].nameEn); free(m->bones[i].ikLinks); } free(m->bones);
    for (int i = 0; i < m->morphCount; ++i) { free(m->morphs[i].name); free(m->morphs[i].nameEn); free(m->morphs[i].vertexOffsets); free(m->morphs[i].materialOffsets); } free(m->morphs);
    for (int i = 0; i < m->rigidBodyCount; ++i) { free(m->rigidBodies[i].name); free(m->rigidBodies[i].nameEn); } free(m->rigidBodies);
    for (int i = 0; i < m->jointCount; ++i) { free(m->joints[i].name); free(m->joints[i].nameEn); } free(m->joints);
    for (int i = 0; i < m->warningCount; ++i) free(m->warnings[i]); free(m->warnings);
    memset(m, 0, sizeof *m);
}
