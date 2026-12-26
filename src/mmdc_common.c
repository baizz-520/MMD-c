#include "mmdc_common.h"
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <wchar.h>

void *mc_xmalloc(size_t n) { void *p = malloc(n ? n : 1); if (!p) { fprintf(stderr, "mmdc-c: out of memory (%zu)\n", n); exit(1); } return p; }
void *mc_xcalloc(size_t n) { void *p = calloc(1, n ? n : 1); if (!p) { fprintf(stderr, "mmdc-c: out of memory (%zu)\n", n); exit(1); } return p; }
void *mc_xrealloc(void *p, size_t n) { void *q = realloc(p, n ? n : 1); if (!q) { fprintf(stderr, "mmdc-c: out of memory (%zu)\n", n); exit(1); } return q; }
char *mc_xstrdup(const char *s) { if (!s) s = ""; size_t n = strlen(s) + 1; char *r = (char *)mc_xmalloc(n); memcpy(r, s, n); return r; }
char *mc_xstrndup(const char *s, size_t n) { char *r = (char *)mc_xmalloc(n + 1); if (n) memcpy(r, s, n); r[n] = 0; return r; }

char *mc_wcs_to_utf8(const wchar_t *w) {
    if (!w) return mc_xstrdup("");
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, NULL, 0, NULL, NULL);
    if (n <= 0) return mc_xstrdup("");
    char *r = (char *)mc_xmalloc((size_t)n); WideCharToMultiByte(CP_UTF8, 0, w, -1, r, n, NULL, NULL); return r;
}
wchar_t *mc_utf8_to_wcs(const char *s) {
    if (!s) s = "";
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0);
    if (n <= 0) n = 1;
    wchar_t *r = (wchar_t *)mc_xmalloc((size_t)n * sizeof(wchar_t)); MultiByteToWideChar(CP_UTF8, 0, s, -1, r, n); return r;
}
void mc_path_dir(const wchar_t *path, wchar_t *out, size_t cap) {
    wcsncpy(out, path, cap - 1); out[cap - 1] = 0;
    wchar_t *a = wcsrchr(out, L'\\'); wchar_t *b = wcsrchr(out, L'/');
    if (b > a) a = b;
    if (a) *a = 0;
}
void mc_path_join(wchar_t *out, size_t cap, const wchar_t *a, const wchar_t *b) {
    if (b[0] && (b[1] == L':')) { wcsncpy(out, b, cap - 1); out[cap - 1] = 0; return; }
    _snwprintf(out, cap, L"%ls%ls%ls", a, (a[0] && a[wcslen(a) - 1] != L'\\' && a[wcslen(a) - 1] != L'/') ? L"\\" : L"", b);
}
