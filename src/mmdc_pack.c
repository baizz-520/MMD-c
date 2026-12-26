#include "mmdc_pack.h"
#include "mmdc_common.h"
#include "mmdc_pmx.h"
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---------------- compact SHA-256 ---------------- */
typedef struct { uint32_t h[8]; uint64_t bits; uint8_t buf[64]; size_t used; } Sha256;
static inline uint32_t rotr32(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }
static void sha_block(Sha256 *s, const uint8_t *p) {
    static const uint32_t K[64] = {
        0x428a2f98u,0x71374491u,0xb5c0fbcfu,0xe9b5dba5u,0x3956c25bu,0x59f111f1u,0x923f82a4u,0xab1c5ed5u,0xd807aa98u,0x12835b01u,0x243185beu,0x550c7dc3u,0x72be5d74u,0x80deb1feu,0x9bdc06a7u,0xc19bf174u,
        0xe49b69c1u,0xefbe4786u,0x0fc19dc6u,0x240ca1ccu,0x2de92c6fu,0x4a7484aau,0x5cb0a9dcu,0x76f988dau,0x983e5152u,0xa831c66du,0xb00327c8u,0xbf597fc7u,0xc6e00bf3u,0xd5a79147u,0x06ca6351u,0x14292967u,
        0x27b70a85u,0x2e1b2138u,0x4d2c6dfcu,0x53380d13u,0x650a7354u,0x766a0abbu,0x81c2c92eu,0x92722c85u,0xa2bfe8a1u,0xa81a664bu,0xc24b8b70u,0xc76c51a3u,0xd192e819u,0xd6990624u,0xf40e3585u,0x106aa070u,
        0x19a4c116u,0x1e376c08u,0x2748774cu,0x34b0bcb5u,0x391c0cb3u,0x4ed8aa4au,0x5b9cca4fu,0x682e6ff3u,0x748f82eeu,0x78a5636fu,0x84c87814u,0x8cc70208u,0x90befffau,0xa4506cebu,0xbef9a3f7u,0xc67178f2u };
    uint32_t w[64];
    for (int i = 0; i < 16; ++i) w[i] = ((uint32_t)p[i * 4] << 24) | ((uint32_t)p[i * 4 + 1] << 16) | ((uint32_t)p[i * 4 + 2] << 8) | p[i * 4 + 3];
    for (int i = 16; i < 64; ++i) { uint32_t a = w[i - 15], b = w[i - 2]; w[i] = w[i - 16] + (rotr32(a, 7) ^ rotr32(a, 18) ^ (a >> 3)) + w[i - 7] + (rotr32(b, 17) ^ rotr32(b, 19) ^ (b >> 10)); }
    uint32_t a = s->h[0], b = s->h[1], c = s->h[2], d = s->h[3], e = s->h[4], f = s->h[5], g = s->h[6], h = s->h[7];
    for (int i = 0; i < 64; ++i) { uint32_t S1 = rotr32(e, 6) ^ rotr32(e, 11) ^ rotr32(e, 25), ch = (e & f) ^ (~e & g), t1 = h + S1 + ch + K[i] + w[i], S0 = rotr32(a, 2) ^ rotr32(a, 13) ^ rotr32(a, 22), maj = (a & b) ^ (a & c) ^ (b & c), t2 = S0 + maj; h = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2; }
    s->h[0] += a; s->h[1] += b; s->h[2] += c; s->h[3] += d; s->h[4] += e; s->h[5] += f; s->h[6] += g; s->h[7] += h;
}
static void sha256(const uint8_t *p, size_t n, uint8_t out[32]) {
    Sha256 s; s.h[0] = 0x6a09e667u; s.h[1] = 0xbb67ae85u; s.h[2] = 0x3c6ef372u; s.h[3] = 0xa54ff53au; s.h[4] = 0x510e527fu; s.h[5] = 0x9b05688cu; s.h[6] = 0x1f83d9abu; s.h[7] = 0x5be0cd19u; s.bits = 0; s.used = 0;
    for (size_t i = 0; i < n; ++i) { s.buf[s.used++] = p[i]; if (s.used == 64) { sha_block(&s, s.buf); s.bits += 512; s.used = 0; } }
    s.bits += (uint64_t)s.used * 8; s.buf[s.used++] = 0x80;
    if (s.used > 56) { while (s.used < 64) s.buf[s.used++] = 0; sha_block(&s, s.buf); s.used = 0; }
    while (s.used < 56) s.buf[s.used++] = 0;
    for (int i = 0; i < 8; ++i) s.buf[56 + i] = (uint8_t)(s.bits >> (56 - i * 8));
    sha_block(&s, s.buf);
    for (int i = 0; i < 8; ++i) { out[i * 4] = (uint8_t)(s.h[i] >> 24); out[i * 4 + 1] = (uint8_t)(s.h[i] >> 16); out[i * 4 + 2] = (uint8_t)(s.h[i] >> 8); out[i * 4 + 3] = (uint8_t)s.h[i]; }
}

static int read_all(const wchar_t *path, uint8_t **out, size_t *outSize) {
    HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL); if (h == INVALID_HANDLE_VALUE) return 0;
    LARGE_INTEGER sz; if (!GetFileSizeEx(h, &sz) || sz.QuadPart < 0 || sz.QuadPart > (1LL << 31)) { CloseHandle(h); return 0; }
    size_t n = (size_t)sz.QuadPart; uint8_t *b = (uint8_t *)mc_xmalloc(n ? n : 1); size_t done = 0;
    while (done < n) { DWORD c = (DWORD)((n - done > (16u << 20)) ? (16u << 20) : (n - done)), got = 0; if (!ReadFile(h, b + done, c, &got, NULL) || !got) { CloseHandle(h); free(b); return 0; } done += got; }
    CloseHandle(h); *out = b; *outSize = n; return 1;
}
static int write_all(const wchar_t *path, const uint8_t *data, size_t n, char *err, size_t cap) {
    HANDLE h = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL); if (h == INVALID_HANDLE_VALUE) { if (err && cap) _snprintf(err, cap, "cannot create pack (Win32 error %lu)", (unsigned long)GetLastError()); return 0; }
    size_t done = 0; while (done < n) { DWORD c = (DWORD)((n - done > (16u << 20)) ? (16u << 20) : (n - done)), wr = 0; if (!WriteFile(h, data + done, c, &wr, NULL) || !wr) { CloseHandle(h); if (err && cap) _snprintf(err, cap, "write pack failed (Win32 error %lu)", (unsigned long)GetLastError()); return 0; } done += wr; }
    CloseHandle(h); return 1;
}
static void norm_name(const char *in, char *out, size_t cap) {
    char tmp[1024]; size_t n = 0; if (!in) in = "";
    while (*in == '.' && (in[1] == '\\' || in[1] == '/')) in += 2;
    while (*in == '\\' || *in == '/') in++;
    for (; *in && n + 1 < sizeof tmp; ++in) tmp[n++] = (*in == '/') ? '\\' : *in; tmp[n] = 0;
    _snprintf(out, cap, "%s", tmp);
}
static int name_eq_ci(const char *a, const char *b) {
    for (;; ++a, ++b) { int ca = tolower((unsigned char)*a), cb = tolower((unsigned char)*b); if (ca != cb) return 0; if (!ca) return 1; }
}
static const char *base_name(const char *p) { const char *b = p; for (; *p; ++p) if (*p == '\\' || *p == '/') b = p + 1; return b; }

int pack_open(const wchar_t *path, MdcPack *p, char *err, size_t errCap) {
    memset(p, 0, sizeof *p); uint8_t *data = NULL; size_t sz = 0;
    if (!read_all(path, &data, &sz)) { if (err && errCap) _snprintf(err, errCap, "cannot open pack file"); return 0; }
    if (sz < sizeof(MdcPackHeader)) { free(data); if (err && errCap) _snprintf(err, errCap, "pack too small"); return 0; }
    const MdcPackHeader *h = (const MdcPackHeader *)data;
    if (memcmp(h->magic, MDC_PACK_MAGIC, 8) != 0 || h->version != MDC_PACK_VERSION || h->headerSize != sizeof(MdcPackHeader) || h->fileSize != sz) { free(data); if (err && errCap) _snprintf(err, errCap, "bad pack header/version/size"); return 0; }
    if (h->entryCount == 0 || h->entryCount > 4096) { free(data); if (err && errCap) _snprintf(err, errCap, "bad pack entry count"); return 0; }
    size_t tocEnd = sizeof(MdcPackHeader) + (size_t)h->entryCount * sizeof(MdcPackEntry); if (tocEnd > sz) { free(data); if (err && errCap) _snprintf(err, errCap, "pack TOC out of range"); return 0; }
    const MdcPackEntry *ents = (const MdcPackEntry *)(data + sizeof(MdcPackHeader));
    for (uint32_t i = 0; i < h->entryCount; ++i) { const MdcPackEntry *e = &ents[i]; if (e->offset > sz || e->size > sz - e->offset || e->offset < tocEnd) { free(data); if (err && errCap) _snprintf(err, errCap, "pack entry #%u out of range", i); return 0; } if (!memchr(e->name, 0, MDC_PACK_NAME_MAX)) { free(data); if (err && errCap) _snprintf(err, errCap, "pack entry #%u name not terminated", i); return 0; } }
    uint8_t saved[32]; memcpy(saved, h->sha256, 32); memset(data + offsetof(MdcPackHeader, sha256), 0, 32); uint8_t digest[32]; sha256(data, sz, digest); memcpy(data + offsetof(MdcPackHeader, sha256), saved, 32);
    if (memcmp(digest, saved, 32) != 0) { free(data); if (err && errCap) _snprintf(err, errCap, "pack SHA-256 mismatch (corrupted or modified)"); return 0; }
    p->data = data; p->size = sz; p->hdr = h; p->entries = ents; p->entryCount = h->entryCount; return 1;
}
void pack_free(MdcPack *p) { if (!p) return; free(p->data); memset(p, 0, sizeof *p); }
const uint8_t *pack_find(const MdcPack *p, uint32_t type, const char *name, size_t *outSize) {
    if (!p || !p->data) return NULL;
    if (!name) { for (uint32_t i = 0; i < p->entryCount; ++i) { const MdcPackEntry *e = &p->entries[i]; if (!type || e->type == type) { if (outSize) *outSize = (size_t)e->size; return p->data + e->offset; } } return NULL; }
    char norm[512]; norm_name(name, norm, sizeof norm);
    for (int pass = 0; pass < 2; ++pass) { const char *want = pass == 0 ? norm : base_name(norm); for (uint32_t i = 0; i < p->entryCount; ++i) { const MdcPackEntry *e = &p->entries[i]; if (type && e->type != type) continue; if (name_eq_ci(e->name, want)) { if (outSize) *outSize = (size_t)e->size; return p->data + e->offset; } } }
    return NULL;
}

int pack_create(const wchar_t *pmxPath, const wchar_t *outPath, char *err, size_t errCap) {
    if (err && errCap) err[0] = 0;
    int ok = 0;
    uint8_t *pmxBytes = NULL; size_t pmxSize = 0; if (!read_all(pmxPath, &pmxBytes, &pmxSize)) { if (err && errCap) _snprintf(err, errCap, "cannot read PMX file"); return 0; }
    PmxModel m; if (!pmx_load(&m, pmxPath, err, errCap)) { free(pmxBytes); return 0; }
    wchar_t baseDir[1024]; mc_path_dir(pmxPath, baseDir, 1024);
    MdcPackEntry *ents = NULL; uint8_t **blobs = NULL; size_t *sizes = NULL; int count = 0, cap = 0;
    #define ADD_ENTRY(t, nm, dat, ln) do { \
        if (count >= cap) { cap = cap ? cap * 2 : 24; ents = (MdcPackEntry *)mc_xrealloc(ents, (size_t)cap * sizeof *ents); blobs = (uint8_t **)mc_xrealloc(blobs, (size_t)cap * sizeof *blobs); sizes = (size_t *)mc_xrealloc(sizes, (size_t)cap * sizeof *sizes); } \
        memset(&ents[count], 0, sizeof ents[count]); ents[count].type = (t); _snprintf(ents[count].name, MDC_PACK_NAME_MAX, "%s", (nm)); blobs[count] = (uint8_t *)(dat); sizes[count] = (ln); count++; \
    } while (0)
    char *modelName = mc_wcs_to_utf8(pmxPath); const char *bm = base_name(modelName); char modelEntry[MDC_PACK_NAME_MAX]; _snprintf(modelEntry, sizeof modelEntry, "%s", bm); ADD_ENTRY(MDC_ENTRY_MODEL, modelEntry, pmxBytes, pmxSize);
    int tc = m.textureCount; uint8_t *used = (uint8_t *)mc_xcalloc((size_t)(tc ? tc : 1)); int *idxOf = (int *)mc_xmalloc((size_t)(tc ? tc : 1) * sizeof(int)); for (int i = 0; i < tc; ++i) idxOf[i] = -1;
    for (int mi = 0; mi < m.materialCount; ++mi) {
        const PmxMaterial *mat = &m.materials[mi];
        if (mat->textureIndex >= 0 && mat->textureIndex < tc) used[mat->textureIndex] = 1;
        if (mat->sphereIndex >= 0 && mat->sphereIndex < tc && mat->sphereMode != 0) used[mat->sphereIndex] = 1;
        if (mat->toonFlag == 0 && mat->toonIndex >= 0 && mat->toonIndex < tc) used[mat->toonIndex] = 1;
    }
    char seen[64][512]; int seenCount = 0; int missing = 0, added = 0;
    for (int i = 0; i < tc; ++i) {
        if (!used[i]) continue; char norm[512]; norm_name(m.texturePaths[i], norm, sizeof norm); if (!norm[0]) continue;
        int dup = 0; for (int k = 0; k < seenCount; ++k) if (name_eq_ci(seen[k], norm)) { dup = 1; break; } if (dup) continue; if (seenCount < 64) _snprintf(seen[seenCount++], 512, "%s", norm);
        wchar_t *rel = mc_utf8_to_wcs(norm);
        // Resolve texture relative to the PMX directory. Texture packs in PMX normally use backslashes.
        wchar_t full[1500]; if (rel[0] && rel[1] == L':') wcsncpy(full, rel, 1499); else _snwprintf(full, 1500, L"%ls\\%ls", baseDir, rel); free(rel);
        uint8_t *tb = NULL; size_t ts = 0; if (!read_all(full, &tb, &ts)) { printf("[pack] warning: missing referenced texture %s (skipped)\n", norm); missing++; continue; }
        idxOf[i] = count; ADD_ENTRY(MDC_ENTRY_TEXTURE, norm, tb, ts); added++;
    }
    uint64_t tocEnd = (sizeof(MdcPackHeader) + (uint64_t)count * sizeof(MdcPackEntry) + 15u) & ~(uint64_t)15u; uint64_t off = tocEnd;
    for (int i = 0; i < count; ++i) { ents[i].offset = off; ents[i].size = sizes[i]; off = (off + sizes[i] + 15u) & ~(uint64_t)15u; }
    uint64_t total = off; if (total > (1ULL << 31)) { if (err && errCap) _snprintf(err, errCap, "pack too large"); goto fail; }
    uint8_t *buf = (uint8_t *)mc_xcalloc((size_t)total); MdcPackHeader *h = (MdcPackHeader *)buf; memcpy(h->magic, MDC_PACK_MAGIC, 8); h->version = MDC_PACK_VERSION; h->headerSize = sizeof(MdcPackHeader); h->entryCount = (uint32_t)count; h->fileSize = total;
    memcpy(buf + sizeof(MdcPackHeader), ents, (size_t)count * sizeof(MdcPackEntry)); for (int i = 0; i < count; ++i) memcpy(buf + ents[i].offset, blobs[i], sizes[i]);
    sha256(buf, (size_t)total, h->sha256); ok = write_all(outPath, buf, (size_t)total, err, errCap);
    if (ok) { char *outU = mc_wcs_to_utf8(outPath); printf("[pack] created %s | entries: 1 model + %d textures (%d missing skipped) | %llu bytes | SHA-256 verified on load\n", outU, added, missing, (unsigned long long)total); free(outU); }
    free(buf);
fail:
    for (int i = 0; i < count; ++i) if (ents[i].type != MDC_ENTRY_MODEL) free(blobs[i]); else if (blobs[i] != pmxBytes) free(blobs[i]);
    free(pmxBytes); free(ents); free(blobs); free(sizes); free(used); free(idxOf); free(modelName); pmx_free(&m); return ok;
    #undef ADD_ENTRY
}

int pack_print_info(const wchar_t *path, char *err, size_t errCap) {
    MdcPack p; if (!pack_open(path, &p, err, errCap)) return 0;
    printf("pack: %ls\n  magic=%s version=%u size=%zu bytes entries=%u sha256=OK\n", path, MDC_PACK_MAGIC, p.hdr->version, p.size, p.entryCount);
    const char *tn[4] = { "?", "MODEL", "TEXTURE", "VMD" };
    for (uint32_t i = 0; i < p.entryCount; ++i) { const MdcPackEntry *e = &p.entries[i]; printf("  #%02u %-7s %8llu bytes  offset=%llu  %s\n", i, e->type < 4 ? tn[e->type] : "?", (unsigned long long)e->size, (unsigned long long)e->offset, e->name); }
    pack_free(&p); return 1;
}
