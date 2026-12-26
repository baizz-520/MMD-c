// mmdc-c - self-contained single-file model pack (MMDCPACK v1), inspired by robin.pack
// Layout: 64-byte header + entry table + 16-byte-aligned blobs.
// Integrity: SHA-256 of the whole file with header.sha256 zeroed.
#ifndef MMDC_PACK_H
#define MMDC_PACK_H
#include "mmdc_math.h"

#define MDC_PACK_MAGIC "MMDCPACK"
#define MDC_PACK_VERSION 1u
#define MDC_PACK_NAME_MAX 160
enum { MDC_ENTRY_MODEL = 1, MDC_ENTRY_TEXTURE = 2, MDC_ENTRY_VMD = 3 };

typedef struct MdcPackHeader {
    char magic[8];
    uint32_t version, headerSize, entryCount, reserved;
    uint64_t fileSize;
    uint8_t sha256[32];
} MdcPackHeader;
typedef struct MdcPackEntry {
    uint32_t type, flags;
    uint64_t offset, size;
    char name[MDC_PACK_NAME_MAX];
} MdcPackEntry;
typedef struct MdcPack {
    uint8_t *data;
    size_t size;
    const MdcPackHeader *hdr;
    const MdcPackEntry *entries;
    uint32_t entryCount;
} MdcPack;

int pack_open(const wchar_t *path, MdcPack *p, char *err, size_t errCap);
void pack_free(MdcPack *p);
const uint8_t *pack_find(const MdcPack *p, uint32_t type, const char *name, size_t *outSize);
int pack_create(const wchar_t *pmxPath, const wchar_t *outPath, char *err, size_t errCap);
int pack_print_info(const wchar_t *path, char *err, size_t errCap);
#endif
