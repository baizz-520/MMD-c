#ifndef MMDC_COMMON_H
#define MMDC_COMMON_H
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void *mc_xmalloc(size_t n);
void *mc_xcalloc(size_t n);
void *mc_xrealloc(void *p, size_t n);
char *mc_xstrdup(const char *s);
char *mc_xstrndup(const char *s, size_t n);
char *mc_wcs_to_utf8(const wchar_t *w);
wchar_t *mc_utf8_to_wcs(const char *s);
void mc_path_dir(const wchar_t *path, wchar_t *out, size_t cap);
void mc_path_join(wchar_t *out, size_t cap, const wchar_t *a, const wchar_t *b);

#endif
