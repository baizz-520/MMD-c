#include "mmdc_gl.h"
#include <stdio.h>
#include <string.h>

#define MMD_GL_DEF(ret, name, params) PFN_glp_##name glp_##name = NULL;
MMD_GL_FUNCTIONS(MMD_GL_DEF)
#undef MMD_GL_DEF

int mmdc_load_gl(char *missing, size_t cap) {
    if (missing && cap) missing[0] = 0;
    HMODULE opengl = GetModuleHandleW(L"opengl32.dll");
    if (!opengl) opengl = LoadLibraryW(L"opengl32.dll");
    if (!opengl) { if (missing && cap) _snprintf(missing, cap, "opengl32.dll"); return 0; }
    int ok = 1;
    #define MMD_GL_LOAD(ret, name, params) do { \
        const char *procName = "gl" #name; FARPROC p = wglGetProcAddress(procName); \
        if (!p || p == (FARPROC)1 || p == (FARPROC)2 || p == (FARPROC)3 || p == (FARPROC)-1) p = GetProcAddress(opengl, procName); \
        if (p) glp_##name = (PFN_glp_##name)p; else { ok = 0; if (missing && cap) { size_t l = strlen(missing); _snprintf(missing + l, cap - l, "%s%s", l ? ", " : "", procName); } } \
    } while (0);
    MMD_GL_FUNCTIONS(MMD_GL_LOAD)
    #undef MMD_GL_LOAD
    return ok;
}
