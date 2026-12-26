// mmdc-c - pure C11 Win32 + OpenGL 3.3 MMD viewer (default: white-bg static preview)
#include "mmdc_animator.h"
#include "mmdc_renderer.h"
#include "mmdc_gl.h"
#include "mmdc_common.h"
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>
#include <commdlg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <math.h>

/* Public build: no machine-specific asset paths. Put models under models/ or pass --model.
 * --selftest picks up dance.vmd / face.vmd only if they exist in the current directory
 * (otherwise the VMD loop portion is skipped cleanly); motions are never bundled. */
static const wchar_t *kDefaultModel = L"";
static const wchar_t *kDefaultDance = L"dance.vmd";
static const wchar_t *kDefaultFace = L"face.vmd";
static const char *kPresetNames[] = { "笑い", "まばたき", "ウィンク", "びっくり", "悲しむ", "怒り目", "真面目", "困る", "にこり", "てへぺろ" };

typedef struct AppState {
    Renderer *renderer; Animator *animator; PmxModel *model; HWND hwnd; HDC hdc; HGLRC glrc;
    CameraState camera, initialCamera, baseCamera; float *morphWeights; int morphCount, activeMorph; int presets[10];
    int autoRotate, autoMorph, wireframe, outline, playing, physicsEnabled, loopPlayback, allowOversize, running, titleDirty, portrait;
    int dragging, panning, lastMouseX, lastMouseY, width, height, fpsFrames;
    double autoMorphTimer, fps, fpsTimer; unsigned autoMorphCursor; GpuTier requestedTier; wchar_t exprName[128];
    wchar_t pendingScreenshot[2048], exeDir[1024], screenshotsDir[1200], exePath[1024];
} AppState;
static AppState g;
static char g_err[512];
static int g_distSet, g_panned, g_autoDistance = 1, g_explicitSize;
static int g_yawSet, g_pitchSet, g_targetYSet;

static void get_work_area(RECT *w) {
    if (!SystemParametersInfoW(SPI_GETWORKAREA, 0, w, 0)) { w->left = 0; w->top = 0; w->right = 1920; w->bottom = 1080; }
}
// Largest 16:9 (landscape) or 9:16 (portrait) client area that fits the desktop work area.
static void fit_client_to_work(int portrait, int *outW, int *outH) {
    RECT w; get_work_area(&w); int aw = (w.right - w.left) - 24, ah = (w.bottom - w.top) - 64;
    if (aw < 320) aw = w.right - w.left; if (ah < 240) ah = w.bottom - w.top;
    double aspect = portrait ? 9.0 / 16.0 : 16.0 / 9.0;
    int ch = ah, cw = (int)(ch * aspect + 0.5);
    if (cw > aw) { cw = aw; ch = (int)(cw / aspect + 0.5); }
    *outW = cw; *outH = ch;
}
// Aspect-aware auto framing: 16:9/landscape keeps the original height-fit;
// portrait fits the widest sleeves horizontally as well, so the figure stays
// large and centered in a 9:16 frame instead of becoming tiny or cropped.
static void auto_fit_camera(int recenter) {
    if (!g.renderer) return;
    ModelBounds b = g.renderer->bounds; float H = b.maxY - b.minY, W = b.maxX - b.minX; if (H < 1.0f) H = 1.0f; if (W < 1.0f) W = 1.0f;
    float th = tanf(mc_radians(g.camera.fovYDeg) * 0.5f); if (th < 0.01f) th = 0.01f;
    float fitH = (H * 0.5f) / th * 1.16f, fitW = (W * 0.5f) / th * 1.16f;
    float aspect = (float)g.width / (float)(g.height > 0 ? g.height : 1); if (aspect < 0.05f) aspect = 0.5625f;
    float fitDist = fitH > (fitW / aspect) ? fitH : (fitW / aspect);
    if (g_autoDistance) g.camera.distance = fitDist;
    if (recenter && !g_panned) {
        g.camera.targetX = (b.minX + b.maxX) * 0.5f; g.camera.targetZ = (b.minZ + b.maxZ) * 0.5f;
        if (!g_targetYSet) g.camera.targetY = (b.minY + b.maxY) * 0.5f;
    }
}
static void reset_camera(void) {
    g.camera = g.baseCamera; g_panned = 0; g_autoDistance = g_distSet ? 0 : 1;
    auto_fit_camera(1); g.initialCamera = g.camera;
    printf("[camera] reset (%s)\n", g.portrait ? "portrait" : "landscape");
}
static void toggle_orientation(void) {
    if (!g.hwnd) return; int newPortrait = !g.portrait, cw = 0, ch = 0; fit_client_to_work(newPortrait, &cw, &ch);
    RECT work; get_work_area(&work); RECT wr = { 0, 0, cw, ch }; AdjustWindowRect(&wr, WS_OVERLAPPEDWINDOW, FALSE);
    int ww = wr.right - wr.left, wh = wr.bottom - wr.top, x = work.left + ((work.right - work.left) - ww) / 2, y = work.top + ((work.bottom - work.top) - wh) / 2;
    g.portrait = newPortrait; g.width = cw; g.height = ch; if (!g_distSet) g_autoDistance = 1;
    SetWindowPos(g.hwnd, NULL, x, y, ww, wh, SWP_NOZORDER | SWP_NOACTIVATE);
    auto_fit_camera(1); g.initialCamera = g.camera; g.titleDirty = 1;
    printf("[view] orientation %s (%dx%d)%s\n", newPortrait ? "portrait / 竖屏" : "landscape / 横屏", cw, ch, g_distSet ? " (fixed --dist)" : "");
}

static void print_help(void) {
    printf("\n---------- mmdc-c controls ----------\n");
    printf("  Left drag orbit / Right drag pan / Wheel zoom\n  P toggle portrait (9:16) / landscape (16:9) window | R reset camera\n  Space play-pause VMD | , . step frame | V load VMD | U unload | L loop | B physics\n  T auto-rotate | F5..F8 GPU Ultra/High/Medium/Low | F wireframe | O outline\n  1..9,0 expression presets | [ ] cycle vertex morph | G slideshow | X clear | S/F12 screenshot | H help | Esc quit\n  CLI: --portrait | --landscape | --orientation portrait|landscape | --size WxH | --screenshot out.png\n-------------------------------------------------------\n");
}
static void update_title(void) {
    if (!g.hwnd || !g.model) return; wchar_t title[512], modelName[256], tier[32]; wchar_t *mn = mc_utf8_to_wcs(g.model->name); wcsncpy(modelName, mn, 255); modelName[255] = 0; free(mn);
    wchar_t *tn = mc_utf8_to_wcs(g.renderer ? gpu_tier_name(g.renderer->profile.tier) : "Auto"); wcsncpy(tier, tn, 31); tier[31] = 0; free(tn);
    if (g.animator && anim_has_motion(g.animator)) _snwprintf(title, 512, L"mmdc-c  |  %ls  |  F %03u/%03u  |  %ls%s%s  |  %ls  |  %ls  |  %.0f FPS", modelName, (unsigned)anim_frame(g.animator), (unsigned)anim_max_frame(g.animator), g.playing ? L"PLAY" : L"PAUSED", g.physicsEnabled ? L"" : L"  noPhy", g.loopPlayback ? L"" : L"  once", tier, g.portrait ? L"竖屏" : L"横屏", g.fps);
    else { wchar_t morph[128] = L"素颜"; if (g.activeMorph >= 0 && g.activeMorph < g.model->morphCount) { wchar_t *m = mc_utf8_to_wcs(g.model->morphs[g.activeMorph].name); wcsncpy(morph, m, 127); morph[127] = 0; free(m); } _snwprintf(title, 512, L"mmdc-c  |  %ls  |  %ls  |  %ls  |  %ls  |  %.0f FPS", modelName, morph, tier, g.portrait ? L"竖屏" : L"横屏", g.fps); }
    SetWindowTextW(g.hwnd, title); g.titleDirty = 0;
}
static int find_morph(const PmxModel *m, const char *name) { for (int i = 0; i < m->morphCount; ++i) if (strcmp(m->morphs[i].name, name) == 0 || (m->morphs[i].nameEn[0] && strcmp(m->morphs[i].nameEn, name) == 0)) return i; return -1; }
static void apply_solo_morph(int index) {
    if (!g.model) return; for (int i = 0; i < g.morphCount; ++i) g.morphWeights[i] = 0;
    if (index >= 0 && index < g.model->morphCount) { g.morphWeights[index] = 1; g.activeMorph = index; } else g.activeMorph = -1;
    if (g.animator) anim_set_manual_morphs(g.animator, g.morphWeights, g.morphCount); g.titleDirty = 1;
    if (g.activeMorph >= 0) printf("[morph] #%d %s\n", g.activeMorph, g.model->morphs[g.activeMorph].name); else printf("[morph] neutral\n");
}
static void cycle_vertex_morph(int step) {
    if (!g.model || g.morphCount <= 0) return; int i = g.activeMorph; if (i < 0) i = step > 0 ? -1 : 0;
    for (int n = 0; n < g.morphCount; ++n) { i = (i + step + g.morphCount) % g.morphCount; if (g.model->morphs[i].type == 1) { apply_solo_morph(i); return; } }
}
static void capture_request(void) {
    SYSTEMTIME st; GetLocalTime(&st); wchar_t name[128]; _snwprintf(name, 128, L"mmdc_capture_%04d%02d%02d_%02d%02d%02d.png", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    _snwprintf(g.pendingScreenshot, 2048, L"%ls%ls", g.screenshotsDir, name);
}
static void apply_tier(GpuTier t) { if (!g.renderer) return; char report[768]; renderer_set_quality(g.renderer, t, report, sizeof report); printf("[gpu] %s\n", report); g.titleDirty = 1; }
static int append_motion(const wchar_t *path) {
    if (!g.animator) return 0; char info[1024], err[512]; if (!anim_add_vmd(g.animator, path, info, sizeof info, err, sizeof err)) { printf("[vmd] failed: %s\n", err); return 0; }
    printf("[vmd] loaded:\n%s\n", info); anim_reset(g.animator); g.playing = anim_has_motion(g.animator); g.titleDirty = 1; return 1;
}
static void load_motion_dialog(void) {
    if (!g.animator) return; wchar_t buf[2048] = {0}; OPENFILENAMEW ofn; memset(&ofn, 0, sizeof ofn); ofn.lStructSize = sizeof ofn; ofn.hwndOwner = g.hwnd; ofn.lpstrFilter = L"VMD Motion (*.vmd)\0*.vmd\0All Files (*.*)\0*.*\0"; ofn.lpstrFile = buf; ofn.nMaxFile = 2048; ofn.lpstrTitle = L"mmdc-c - load VMD motion (append dance / face)"; ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR; if (GetOpenFileNameW(&ofn)) append_motion(buf);
}

static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_CLOSE: DestroyWindow(hwnd); return 0;
        case WM_DESTROY: g.running = 0; PostQuitMessage(0); return 0;
        case WM_SIZE: if (g.renderer) { int w = LOWORD(lp), h = HIWORD(lp); if (w > 0 && h > 0) { g.width = w; g.height = h; } } return 0;
        case WM_GETMINMAXINFO: if (g.allowOversize) { MINMAXINFO *mi = (MINMAXINFO *)lp; if (mi->ptMaxTrackSize.x < 12000) mi->ptMaxTrackSize.x = 12000; if (mi->ptMaxTrackSize.y < 12000) mi->ptMaxTrackSize.y = 12000; if (mi->ptMaxSize.x < 12000) mi->ptMaxSize.x = 12000; if (mi->ptMaxSize.y < 12000) mi->ptMaxSize.y = 12000; return 0; } break;
        case WM_ERASEBKGND: return 1;
        case WM_DROPFILES: { HDROP d = (HDROP)wp; UINT n = DragQueryFileW(d, 0xFFFFFFFF, NULL, 0); for (UINT i = 0; i < n; ++i) { wchar_t p[2048]; if (DragQueryFileW(d, i, p, 2048)) { const wchar_t *dot = wcsrchr(p, L'.'); if (dot && _wcsicmp(dot, L".vmd") == 0) append_motion(p); } } DragFinish(d); return 0; }
        case WM_PAINT: { PAINTSTRUCT ps; BeginPaint(hwnd, &ps); EndPaint(hwnd, &ps); return 0; }
        case WM_LBUTTONDOWN: g.dragging = 1; g.lastMouseX = (short)LOWORD(lp); g.lastMouseY = (short)HIWORD(lp); SetCapture(hwnd); SetFocus(hwnd); return 0;
        case WM_LBUTTONUP: g.dragging = 0; if (!g.panning) ReleaseCapture(); return 0;
        case WM_RBUTTONDOWN: g.panning = 1; g.lastMouseX = (short)LOWORD(lp); g.lastMouseY = (short)HIWORD(lp); SetCapture(hwnd); SetFocus(hwnd); return 0;
        case WM_RBUTTONUP: g.panning = 0; if (!g.dragging) ReleaseCapture(); return 0;
        case WM_CAPTURECHANGED: g.dragging = 0; g.panning = 0; return 0;
        case WM_MOUSEMOVE: {
            int x = (short)LOWORD(lp), y = (short)HIWORD(lp), dx = x - g.lastMouseX, dy = y - g.lastMouseY; g.lastMouseX = x; g.lastMouseY = y;
            if (g.dragging) { g.camera.yawDeg -= dx * 0.35f; g.camera.pitchDeg = mc_clampf(g.camera.pitchDeg + dy * 0.30f, -85, 85); }
            else if (g.panning) { g_panned = 1; float yaw = mc_radians(g.camera.yawDeg), pitch = mc_radians(g.camera.pitchDeg); Vec3 right = v3(cosf(yaw), 0, -sinf(yaw)), up = v3(-sinf(yaw) * sinf(pitch), cosf(pitch), -cosf(yaw) * sinf(pitch)); float sc = g.camera.distance * tanf(mc_radians(g.camera.fovYDeg) * 0.5f) * 2.0f / (float)(g.height > 1 ? g.height : 1); Vec3 delta = v3_add(v3_mul(right, -dx * sc), v3_mul(up, dy * sc)); g.camera.targetX += delta.x; g.camera.targetY += delta.y; g.camera.targetZ += delta.z; }
            return 0;
        }
        case WM_MOUSEWHEEL: { short d = (short)HIWORD(wp); g_autoDistance = 0; g.camera.distance = mc_clampf(g.camera.distance * expf(-(float)d / 120.0f * 0.12f), 1.5f, 300.0f); return 0; }
        case WM_KEYDOWN: {
            if (!g.model) return 0; if (lp & (1 << 30)) return 0; int key = (int)wp;
            if (key == VK_ESCAPE) { DestroyWindow(hwnd); return 0; }
            if (key >= VK_F5 && key <= VK_F8) { apply_tier((GpuTier)(GPU_ULTRA + (key - VK_F5))); return 0; }
            if (key == 'R') { reset_camera(); return 0; }
            if (key == 'P') { toggle_orientation(); return 0; }
            if (key == 'F') { g.wireframe = !g.wireframe; printf("[view] wireframe %s\n", g.wireframe ? "on" : "off"); return 0; }
            if (key == 'O') { g.outline = !g.outline; printf("[view] cel outline %s\n", g.outline ? "on" : "off"); return 0; }
            if (key == 'H') { print_help(); return 0; }
            if (key == 'T') { g.autoRotate = !g.autoRotate; return 0; }
            if (key == 'V') { load_motion_dialog(); return 0; }
            if (key == 'U') { if (g.animator) { anim_clear_motion(g.animator); g.playing = 0; printf("[vmd] unloaded\n"); g.titleDirty = 1; } return 0; }
            if (key == 'L') { g.loopPlayback = !g.loopPlayback; anim_set_loop(g.animator, g.loopPlayback); printf("[play] loop %s\n", g.loopPlayback ? "on" : "off"); g.titleDirty = 1; return 0; }
            if (key == 'B') { g.physicsEnabled = !g.physicsEnabled; anim_set_physics_enabled(g.animator, g.physicsEnabled); printf("[physics] secondary physics %s\n", g.physicsEnabled ? "on" : "off"); g.titleDirty = 1; return 0; }
            if (key == 'S' || key == VK_F12) { capture_request(); return 0; }
            if (key == 'G') { g.autoMorph = !g.autoMorph; g.autoMorphTimer = 0; g.autoMorphCursor = 0; if (g.autoMorph && g.presets[0] >= 0) apply_solo_morph(g.presets[0]); return 0; }
            if (key == 'X') { g.autoMorph = 0; apply_solo_morph(-1); return 0; }
            if (key == '[') { g.autoMorph = 0; cycle_vertex_morph(-1); return 0; }
            if (key == ']') { g.autoMorph = 0; cycle_vertex_morph(1); return 0; }
            if (key == VK_SPACE) { if (g.animator && anim_has_motion(g.animator)) { if (g.playing) g.playing = 0; else { if (!g.loopPlayback && anim_at_end(g.animator)) anim_reset(g.animator); g.playing = 1; } printf("[play] %s\n", g.playing ? "play" : "pause"); g.titleDirty = 1; } else printf("[play] no VMD motion loaded (press V or drop a .vmd)\n"); return 0; }
            if (key == VK_OEM_COMMA || key == VK_OEM_PERIOD) { if (g.animator && anim_has_motion(g.animator)) { g.playing = 0; float target = mc_clampf(anim_frame(g.animator) + (key == VK_OEM_PERIOD ? 1.0f : -1.0f), 0, (float)anim_max_frame(g.animator)); anim_seek(g.animator, target / 30.0f); printf("[play] frame %.1f / %u\n", anim_frame(g.animator), (unsigned)anim_max_frame(g.animator)); g.titleDirty = 1; } return 0; }
            int preset = -1; if (key >= '1' && key <= '9') preset = key - '1'; else if (key == '0') preset = 9;
            if (preset >= 0 && g.presets[preset] >= 0) { g.autoMorph = 0; if (g.activeMorph == g.presets[preset]) apply_solo_morph(-1); else apply_solo_morph(g.presets[preset]); }
            return 0;
        }
        default: break;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

typedef HGLRC (WINAPI *PFN_wglCreateContextAttribsARB)(HDC, HGLRC, const int *);
static int create_gl_context(HWND hwnd) {
    g.hdc = GetDC(hwnd); PIXELFORMATDESCRIPTOR pfd; memset(&pfd, 0, sizeof pfd); pfd.nSize = sizeof pfd; pfd.nVersion = 1; pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER; pfd.iPixelType = PFD_TYPE_RGBA; pfd.cColorBits = 32; pfd.cDepthBits = 24; pfd.cStencilBits = 8; pfd.iLayerType = PFD_MAIN_PLANE;
    int pf = ChoosePixelFormat(g.hdc, &pfd); if (!pf || !SetPixelFormat(g.hdc, pf, &pfd)) { printf("SetPixelFormat failed\n"); return 0; }
    HGDIOBJ old = GetCurrentObject(g.hdc, OBJ_FONT); (void)old;
    HGLRC legacy = wglCreateContext(g.hdc); if (!legacy || !wglMakeCurrent(g.hdc, legacy)) { printf("legacy GL context failed\n"); return 0; }
    PFN_wglCreateContextAttribsARB createAttribs = (PFN_wglCreateContextAttribsARB)wglGetProcAddress("wglCreateContextAttribsARB");
    if (createAttribs) { int attribs[] = { 0x2091, 3, 0x2092, 3, 0x9126, 1, 0 }; HGLRC core = createAttribs(g.hdc, NULL, attribs); if (core) { wglMakeCurrent(NULL, NULL); wglDeleteContext(legacy); if (!wglMakeCurrent(g.hdc, core)) { printf("wglMakeCurrent core failed\n"); return 0; } g.glrc = core; } else { g.glrc = legacy; printf("[gl] core 3.3 context unavailable, using compatibility context\n"); } } else { g.glrc = legacy; printf("[gl] wglCreateContextAttribsARB unavailable\n"); }
    char missing[1024]; if (!mmdc_load_gl(missing, sizeof missing)) { printf("[gl] missing functions: %s\n", missing); return 0; }
    return 1;
}

static wchar_t *g_cliVmds[16]; static int g_cliVmdCount;
static wchar_t g_screenshotPath[2048]; static int g_hasScreenshot; static float g_cliTime = -1.0f; static int g_cliPaused, g_tierSweep, g_listMorphs, g_selftest;
wchar_t g_modelOverride[2048];
static MdcPack g_modelPack;
int mmdc_run_selftest(const wchar_t *modelPath, const wchar_t *dance, const wchar_t *face);

static int file_exists_w(const wchar_t *p) { DWORD a = GetFileAttributesW(p); return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY); }
static int find_ext_recursive(const wchar_t *dir, const wchar_t *ext, int wantToon, wchar_t *out, size_t cap, int depth) {
    wchar_t pat[1400]; _snwprintf(pat, 1400, L"%ls\\*.%ls", dir, ext);
    WIN32_FIND_DATAW fd; HANDLE h = FindFirstFileW(pat, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
                if (!wantToon || wcsstr(fd.cFileName, L"TOON") || wcsstr(fd.cFileName, L"toon") || wcsstr(fd.cFileName, L"Toon")) {
                    _snwprintf(out, cap, L"%ls\\%ls", dir, fd.cFileName); FindClose(h); return 1;
                }
            }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    if (depth <= 0) return 0;
    _snwprintf(pat, 1400, L"%ls\\*", dir); h = FindFirstFileW(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return 0;
    do {
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && wcscmp(fd.cFileName, L".") && wcscmp(fd.cFileName, L"..")) {
            wchar_t sub[1400]; _snwprintf(sub, 1400, L"%ls\\%ls", dir, fd.cFileName);
            if (find_ext_recursive(sub, ext, wantToon, out, cap, depth - 1)) { FindClose(h); return 1; }
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h); return 0;
}
static int resolve_model_path(wchar_t *out, size_t cap) {
    if (g_modelOverride[0]) { wcsncpy(out, g_modelOverride, cap - 1); out[cap - 1] = 0; return file_exists_w(out); }
    wchar_t base[1024] = {0}; mc_path_dir(g.exeDir, base, 1024);
    wchar_t roots[2][1100]; _snwprintf(roots[0], 1100, L"%ls\\models", base); _snwprintf(roots[1], 1100, L"%ls\\models", g.exeDir);
    static const wchar_t *prefPack[] = { L"Columbina\\少女无眼TOON.mdcpack", L"少女无眼TOON.mdcpack", L"Columbina.mdcpack" };
    static const wchar_t *prefPmx[] = { L"Columbina\\少女无眼TOON.pmx", L"少女无眼TOON.pmx", L"Columbina\\Columbina_TOON.pmx" };
    for (int r = 0; r < 2; ++r) for (size_t i = 0; i < sizeof(prefPack) / sizeof(prefPack[0]); ++i) { wchar_t p[1600]; _snwprintf(p, 1600, L"%ls\\%ls", roots[r], prefPack[i]); if (file_exists_w(p)) { wcsncpy(out, p, cap - 1); out[cap - 1] = 0; return 1; } }
    for (int r = 0; r < 2; ++r) for (size_t i = 0; i < sizeof(prefPmx) / sizeof(prefPmx[0]); ++i) { wchar_t p[1600]; _snwprintf(p, 1600, L"%ls\\%ls", roots[r], prefPmx[i]); if (file_exists_w(p)) { wcsncpy(out, p, cap - 1); out[cap - 1] = 0; return 1; } }
    for (int pass = 0; pass < 2; ++pass) for (int r = 0; r < 2; ++r) { DWORD a = GetFileAttributesW(roots[r]); if (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY)) { if (find_ext_recursive(roots[r], L"mdcpack", pass == 0 ? 1 : 0, out, cap, 5) || find_ext_recursive(roots[r], L"pmx", pass == 0 ? 1 : 0, out, cap, 5)) return 1; } }
    if (file_exists_w(kDefaultModel)) { wcsncpy(out, kDefaultModel, cap - 1); out[cap - 1] = 0; return 1; }
    if (!g_hasScreenshot && !g_tierSweep && !g_listMorphs && !g_selftest) {
        wchar_t buf[2048] = {0}; OPENFILENAMEW ofn; memset(&ofn, 0, sizeof ofn); ofn.lStructSize = sizeof ofn; ofn.lpstrFilter = L"MMD Models (*.mdcpack;*.pmx)\0*.mdcpack;*.pmx\0PMX Model (*.pmx)\0*.pmx\0MMDCPACK (*.mdcpack)\0*.mdcpack\0All Files (*.*)\0*.*\0"; ofn.lpstrFile = buf; ofn.nMaxFile = 2048; ofn.lpstrTitle = L"mmdc-c - 选择模型（.mdcpack 单文件包 / .pmx）"; ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
        if (GetOpenFileNameW(&ofn)) { wcsncpy(out, buf, cap - 1); out[cap - 1] = 0; return 1; }
    }
    return 0;
}

static int run_mode(void) {
    wchar_t modelPath[2048];
    if (!resolve_model_path(modelPath, 2048)) {
        wchar_t base[1024] = {0}; mc_path_dir(g.exeDir, base, 1024);
        printf("[model] 未找到模型。请把从原作者合法获取的 PMX 文件夹或 .mdcpack 单文件放到 %ls\\models\\ 下，\n        或使用 --model \"路径\\模型.pmx|.mdcpack\"，或直接启动后在弹出的对话框里选择。\n", base);
        return 1;
    }
    { const wchar_t *dot = wcsrchr(modelPath, L'.'); int isPack = (dot && !_wcsicmp(dot, L".mdcpack"));
    if (g_selftest) { if (isPack) { printf("[selftest] single-file .mdcpack is for viewing; run --selftest with the original .pmx\n"); return 2; } return mmdc_run_selftest(modelPath, kDefaultDance, kDefaultFace); }
    PmxModel model; char err[512];
    if (isPack) {
        if (!pack_open(modelPath, &g_modelPack, err, sizeof err)) { printf("[pack] failed: %s\n", err); return 1; }
        size_t pmxSize = 0; const uint8_t *pmxData = pack_find(&g_modelPack, MDC_ENTRY_MODEL, NULL, &pmxSize);
        if (!pmxData || !pmxSize || !pmx_load_mem(&model, pmxData, pmxSize, err, sizeof err)) { printf("[pack] model entry failed: %s\n", err); return 1; }
        printf("[model] loaded from MMDCPACK v1: %ls | %u entries, %zu bytes, SHA-256 verified\n", modelPath, g_modelPack.entryCount, g_modelPack.size);
    } else if (!pmx_load(&model, modelPath, err, sizeof err)) { printf("[model] failed: %s\n", err); return 1; }
    printf("[model] %s | vertices %d, triangles %d, materials %d, bones %d, morphs %d, rigid bodies %d, joints %d\n", model.name, model.vertexCount, model.indexCount / 3, model.materialCount, model.boneCount, model.morphCount, model.rigidBodyCount, model.jointCount);
    if (g_listMorphs) { for (int i = 0; i < model.morphCount; ++i) printf("  #%d %s (%s) type=%u weight=%s\n", i, model.morphs[i].name, model.morphs[i].nameEn, model.morphs[i].type, model.morphs[i].vertexCount ? "vertex" : "material/other"); pmx_free(&model); return 0; }
    Animator anim; anim_init(&anim, &model); printf("[physics] %s\n", anim.physicsInfo);
    g.animator = &anim; g.model = &model;
    for (int i = 0; i < g_cliVmdCount; ++i) if (!append_motion(g_cliVmds[i])) { anim_free(&anim); pmx_free(&model); return 2; }
    g.model = &model; g.animator = &anim; g.morphCount = model.morphCount; g.morphWeights = (float *)mc_xcalloc((size_t)(g.morphCount ? g.morphCount : 1) * sizeof(float));
    for (int i = 0; i < 10; ++i) g.presets[i] = find_morph(&model, kPresetNames[i]);
    anim_set_loop(&anim, g.loopPlayback); anim_set_physics_enabled(&anim, g.physicsEnabled);
    if (g.exprName[0]) { char *en = mc_wcs_to_utf8(g.exprName); int ix = find_morph(&model, en); if (ix >= 0) apply_solo_morph(ix); else printf("[morph] expression not found: %s\n", en); free(en); }
    if (g_cliTime >= 0.0f && anim_has_motion(&anim)) anim_seek(&anim, g_cliTime);
    g.allowOversize = 1;
    WNDCLASSEXW wc; memset(&wc, 0, sizeof wc); wc.cbSize = sizeof wc; wc.style = CS_HREDRAW | CS_VREDRAW; wc.lpfnWndProc = wnd_proc; wc.hInstance = GetModuleHandleW(NULL); wc.hCursor = LoadCursorW(NULL, IDC_ARROW); wc.lpszClassName = L"mmdc-c-window"; wc.hbrBackground = NULL; RegisterClassExW(&wc);
    int interactive = (!g_hasScreenshot && !g_tierSweep);
    RECT rc = { 0, 0, g.width, g.height }; AdjustWindowRect(&rc, WS_OVERLAPPEDWINDOW, FALSE); int ww = rc.right - rc.left, wh = rc.bottom - rc.top, wx = CW_USEDEFAULT, wy = CW_USEDEFAULT;
    if (interactive) { RECT work; get_work_area(&work); wx = work.left + ((work.right - work.left) - ww) / 2; wy = work.top + ((work.bottom - work.top) - wh) / 2; if (wx < work.left) wx = work.left; if (wy < work.top) wy = work.top; }
    g.hwnd = CreateWindowExW(WS_EX_ACCEPTFILES, L"mmdc-c-window", L"mmdc-c", WS_OVERLAPPEDWINDOW, wx, wy, ww, wh, NULL, NULL, wc.hInstance, NULL);
    if (!g.hwnd) { printf("CreateWindow failed\n"); return 3; }
    if (!g_hasScreenshot && !g_tierSweep) { ShowWindow(g.hwnd, SW_SHOW); UpdateWindow(g.hwnd); DragAcceptFiles(g.hwnd, TRUE); }
    if (!create_gl_context(g.hwnd)) return 4;
    printf("[gpu] %s | %s\n", glGetString(GL_RENDERER), glGetString(GL_VERSION));
    Renderer renderer; renderer_init_defaults(&renderer); g.renderer = &renderer; if (isPack) renderer_set_pack(&renderer, &g_modelPack);
    wchar_t assetDir[1024]; mc_path_dir(modelPath, assetDir, 1024);
    if (!renderer_init(&renderer, &model, assetDir, err, sizeof err)) { printf("[renderer] init failed: %s\n", err); return 5; }
    apply_tier(g.requestedTier);
    if (!g_yawSet) g.camera.yawDeg = g.baseCamera.yawDeg; if (!g_pitchSet) g.camera.pitchDeg = g.baseCamera.pitchDeg;
    g_autoDistance = g_distSet ? 0 : 1; auto_fit_camera(1);
    g.initialCamera = g.camera; g.running = 1; update_title();
    printf("[view] orientation=%s | window %dx%d | P toggles portrait(9:16)/landscape(16:9)\n", g.portrait ? "portrait(9:16)" : "landscape(16:9)", g.width, g.height);
    if (g_tierSweep) {
        const char *names[5] = { "Auto", "Ultra", "High", "Medium", "Low" }; const GpuTier tiers[5] = { GPU_AUTO, GPU_ULTRA, GPU_HIGH, GPU_MEDIUM, GPU_LOW };
        CreateDirectoryW(g.screenshotsDir, NULL);
        for (int i = 0; i < 5; ++i) {
            char report[768]; renderer_set_quality(&renderer, tiers[i], report, sizeof report); printf("[tier-sweep] requested=%s | %s\n", names[i], report);
            anim_update(&anim, 0.0f); renderer_set_morph_weights(&renderer, anim.finalWeights, anim.morphCount); renderer_set_skinned_vertices(&renderer, anim.skinner.data, anim.model->vertexCount * 8); renderer_render(&renderer, &g.camera, g.width, g.height, g.wireframe, g.outline); glFinish();
            wchar_t path[1200]; _snwprintf(path, 1200, L"%lstier_%hs.png", g.screenshotsDir, gpu_tier_name(renderer.profile.tier));
            char err2[256]; if (!renderer_save_png(&renderer, path, g.width, g.height, err2, sizeof err2)) printf("[tier-sweep] save failed: %s\n", err2); else printf("[tier-sweep] saved %ls (%dx%d)\n", path, g.width, g.height);
        }
        char report[768]; renderer_set_quality(&renderer, GPU_AUTO, report, sizeof report); printf("[tier-sweep] requested=Auto | %s\n", report);
    } else if (g_hasScreenshot || g_cliPaused || g_cliTime >= 0) {
        g.playing = 0; anim_update(&anim, 0.0f); renderer_set_morph_weights(&renderer, anim.finalWeights, anim.morphCount); renderer_set_skinned_vertices(&renderer, anim.skinner.data, anim.model->vertexCount * 8); renderer_render(&renderer, &g.camera, g.width, g.height, g.wireframe, g.outline); glFinish();
        if (g_hasScreenshot) { if (!renderer_save_png(&renderer, g_screenshotPath, g.width, g.height, err, sizeof err)) { printf("[screenshot] save failed: %s\n", err); return 6; } printf("[screenshot] saved %ls (%dx%d)\n", g_screenshotPath, g.width, g.height); }
    }
    if (g_tierSweep || g_hasScreenshot) { renderer_shutdown(&renderer); wglMakeCurrent(NULL, NULL); if (g.glrc) wglDeleteContext(g.glrc); ReleaseDC(g.hwnd, g.hdc); DestroyWindow(g.hwnd); anim_free(&anim); pmx_free(&model); return 0; }
    if (!anim_has_motion(&anim)) g.playing = 0;
    // If paused at startup via --paused with VMD, keep playback paused; otherwise motion playback starts automatically.
    if (anim_has_motion(&anim) && !g_cliPaused && g_cliTime < 0) g.playing = 1;
    LARGE_INTEGER freq, last; QueryPerformanceFrequency(&freq); QueryPerformanceCounter(&last);
    while (g.running) {
        MSG msg; while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) { if (msg.message == WM_QUIT) g.running = 0; TranslateMessage(&msg); DispatchMessageW(&msg); }
        if (!g.running) break;
        LARGE_INTEGER now; QueryPerformanceCounter(&now); float dt = (float)((double)(now.QuadPart - last.QuadPart) / (double)freq.QuadPart); last = now; if (dt > 0.1f) dt = 0.1f; if (dt <= 0) dt = 0.001f;
        if (g.autoRotate) g.camera.yawDeg = fmodf(g.camera.yawDeg + 12.0f * dt, 360.0f);
        if (g.autoMorph) { g.autoMorphTimer += dt; if (g.autoMorphTimer >= 2.0) { g.autoMorphTimer = 0; int tries = 0; do { g.autoMorphCursor = (g.autoMorphCursor + 1) % (unsigned)(g.morphCount > 0 ? g.morphCount : 1); ++tries; } while (tries < g.morphCount && model.morphs[g.autoMorphCursor].type != 1); apply_solo_morph((int)g.autoMorphCursor); } }
        if (g.playing && anim_has_motion(&anim)) anim_update(&anim, dt); else anim_update(&anim, 0.0f);
        g.fpsTimer += dt; g.fpsFrames++; if (g.fpsTimer >= 0.5) { g.fps = g.fpsFrames / g.fpsTimer; g.fpsTimer = 0; g.fpsFrames = 0; g.titleDirty = 1; }
        RECT cr; GetClientRect(g.hwnd, &cr); int cw = cr.right - cr.left, ch = cr.bottom - cr.top; if (cw > 0 && ch > 0) { g.width = cw; g.height = ch; }
        if (g_autoDistance) auto_fit_camera(0);
        renderer_set_morph_weights(&renderer, anim.finalWeights, anim.morphCount); renderer_set_skinned_vertices(&renderer, anim.skinner.data, anim.model->vertexCount * 8); renderer_render(&renderer, &g.camera, g.width, g.height, g.wireframe, g.outline);
        if (g.pendingScreenshot[0]) { if (renderer_save_png(&renderer, g.pendingScreenshot, g.width, g.height, err, sizeof err)) printf("[screenshot] saved %ls\n", g.pendingScreenshot); else printf("[screenshot] save failed: %s\n", err); g.pendingScreenshot[0] = 0; }
        if (g.titleDirty) update_title();
        SwapBuffers(g.hdc);
    }
    renderer_shutdown(&renderer); wglMakeCurrent(NULL, NULL); if (g.glrc) wglDeleteContext(g.glrc); ReleaseDC(g.hwnd, g.hdc); anim_free(&anim); pmx_free(&model); return 0;
    }
}

int main(void) {
    SetProcessDPIAware(); SetConsoleOutputCP(CP_UTF8);
    memset(&g, 0, sizeof g); g.camera = (CameraState){ 0.0f, 11.0f, 0.0f, 0.0f, 0.0f, 47.0f, 30.0f }; g.width = 0; g.height = 0; g.loopPlayback = 1; g.physicsEnabled = 1; g.outline = 1; g.requestedTier = GPU_AUTO; g.portrait = -1; g.activeMorph = -1;
    wchar_t exe[1024]; GetModuleFileNameW(NULL, exe, 1024); wcscpy(g.exePath, exe); mc_path_dir(exe, g.exeDir, 1024);
    { wchar_t base[1024]; mc_path_dir(g.exeDir, base, 1024); if (g.exeDir[0]) _snwprintf(g.screenshotsDir, 1200, L"%ls\\screenshots\\", base); else wcscpy(g.screenshotsDir, L"screenshots\\"); }
    int argc = 0; LPWSTR *argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    for (int i = 1; i < argc; ++i) {
        const wchar_t *a = argv[i];
        #define NEXT() ((i + 1 < argc) ? argv[++i] : L"")
        if (!wcscmp(a, L"--help") || !wcscmp(a, L"-h")) { print_help(); return 0; }
        else if (!wcscmp(a, L"--selftest")) g_selftest = 1;
        else if (!wcscmp(a, L"--tier-sweep")) g_tierSweep = 1;
        else if (!wcscmp(a, L"--list-morphs")) g_listMorphs = 1;
        else if (!wcscmp(a, L"--paused")) g_cliPaused = 1;
        else if (!wcscmp(a, L"--no-loop")) g.loopPlayback = 0;
        else if (!wcscmp(a, L"--no-physics")) g.physicsEnabled = 0;
        else if (!wcscmp(a, L"--wireframe")) g.wireframe = 1;
        else if (!wcscmp(a, L"--no-outline")) g.outline = 0;
        else if (!wcscmp(a, L"--spin")) g.autoRotate = 1;
        else if (!wcscmp(a, L"--portrait") || !wcscmp(a, L"--vertical")) g.portrait = 1;
        else if (!wcscmp(a, L"--landscape") || !wcscmp(a, L"--horizontal")) g.portrait = 0;
        else if (!wcscmp(a, L"--orientation")) { const wchar_t *v = NEXT(); g.portrait = (_wcsicmp(v, L"portrait") == 0 || _wcsicmp(v, L"vertical") == 0) ? 1 : 0; }
        else if (!wcscmp(a, L"--vmd")) { if (g_cliVmdCount < 16) g_cliVmds[g_cliVmdCount++] = _wcsdup(NEXT()); }
        else if (!wcscmp(a, L"--model")) { wcsncpy(g_modelOverride, NEXT(), 2047); }
        else if (!wcscmp(a, L"--expr")) { wcsncpy(g.exprName, NEXT(), 127); }
        else if (!wcscmp(a, L"--quality")) g.requestedTier = gpu_parse_tier(mc_wcs_to_utf8(NEXT()));
        else if (!wcscmp(a, L"--time")) g_cliTime = (float)_wtof(NEXT());
        else if (!wcscmp(a, L"--yaw")) { g.camera.yawDeg = (float)_wtof(NEXT()); g_yawSet = 1; }
        else if (!wcscmp(a, L"--pitch")) { g.camera.pitchDeg = (float)_wtof(NEXT()); g_pitchSet = 1; }
        else if (!wcscmp(a, L"--dist")) { g.camera.distance = (float)_wtof(NEXT()); g_distSet = 1; }
        else if (!wcscmp(a, L"--target-y")) { g.camera.targetY = (float)_wtof(NEXT()); g_targetYSet = 1; }
        else if (!wcscmp(a, L"--fov")) g.camera.fovYDeg = (float)_wtof(NEXT());
        else if (!wcscmp(a, L"--size")) { int w = 0, h = 0; if (swscanf_s(NEXT(), L"%dx%d", &w, &h) == 2 && w > 0 && h > 0) { g.width = w; g.height = h; g_explicitSize = 1; } }
        else if (!wcscmp(a, L"--screenshot")) { const wchar_t *p = NEXT(); if (wcslen(p) > 1 && p[1] == L':' ) wcsncpy(g_screenshotPath, p, 2047); else _snwprintf(g_screenshotPath, 2048, L"%ls%ls", g.screenshotsDir, p); g_hasScreenshot = 1; }
        #undef NEXT
    }
    {
        RECT work; get_work_area(&work); int workPortrait = (work.bottom - work.top) > (work.right - work.left);
        if (g.portrait < 0) g.portrait = g_explicitSize ? (g.height > g.width) : workPortrait;
        if (!g_explicitSize) {
            if (g_hasScreenshot || g_tierSweep) { if (g.portrait) { g.width = 1080; g.height = 1920; } else { g.width = 1920; g.height = 1080; } }
            else fit_client_to_work(g.portrait, &g.width, &g.height);
        }
        if (g.width <= 0) g.width = g.portrait ? 1080 : 1920; if (g.height <= 0) g.height = g.portrait ? 1920 : 1080;
        g.baseCamera = g.camera;
    }
    int rc = run_mode(); LocalFree(argv); return rc;
}
