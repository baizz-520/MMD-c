// mmdc-pack: pure C11 tool for MMDCPACK v1 (single-file local model packs)
#include "mmdc_pack.h"
#include "mmdc_common.h"
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>
#include <stdio.h>
#include <string.h>

static void usage(void) {
    printf("mmdc-pack (pure C11) - MMDCPACK v1 single-file model pack\n");
    printf("  mmdc-pack create <model.pmx> <out.mdcpack>   pack PMX + referenced textures (SHA-256)\n");
    printf("  mmdc-pack info   <file.mdcpack>              verify integrity and list contents\n");
    printf("  mmdc-pack verify <file.mdcpack>              verify integrity (exit 0/1)\n");
    printf("Only pack models you legally own / are authorized to use. Do not redistribute restricted models.\n");
}
int main(void) {
    SetConsoleOutputCP(CP_UTF8); int argc = 0; LPWSTR *argv = CommandLineToArgvW(GetCommandLineW(), &argc); char err[512]; int rc = 1;
    if (argc < 2) { usage(); LocalFree(argv); return 1; }
    if (!wcscmp(argv[1], L"--help") || !wcscmp(argv[1], L"-h")) { usage(); rc = 0; }
    else if (!wcscmp(argv[1], L"create") && argc >= 4) { rc = pack_create(argv[2], argv[3], err, sizeof err) ? 0 : (printf("[pack] error: %s\n", err), 1); }
    else if (!wcscmp(argv[1], L"info") && argc >= 3) { rc = pack_print_info(argv[2], err, sizeof err) ? 0 : (printf("[pack] error: %s\n", err), 1); }
    else if (!wcscmp(argv[1], L"verify") && argc >= 3) { MdcPack p; if (pack_open(argv[2], &p, err, sizeof err)) { printf("OK %ls (%u entries, %zu bytes, SHA-256 verified)\n", argv[2], p.entryCount, p.size); pack_free(&p); rc = 0; } else { printf("FAIL %ls: %s\n", argv[2], err); rc = 1; } }
    else { usage(); rc = 1; }
    LocalFree(argv); return rc;
}
