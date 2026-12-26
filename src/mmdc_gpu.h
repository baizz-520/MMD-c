// mmdc-c - adaptive GPU tiers (Ultra/High/Medium/Low), pure C port of gpu_profile.h
#ifndef MMDC_GPU_H
#define MMDC_GPU_H
#include <ctype.h>
#include <stdio.h>
#include <string.h>

typedef enum GpuTier { GPU_AUTO = 0, GPU_ULTRA = 1, GPU_HIGH = 2, GPU_MEDIUM = 3, GPU_LOW = 4 } GpuTier;
typedef struct GpuCaps {
    char vendor[256], renderer[256];
    int max_samples, max_tex_size;
    int has_r11f_rt, has_rgba16f_rt, has_aniso;
    float max_aniso;
    int is_mobile, is_integrated, is_software;
} GpuCaps;
typedef struct GpuProfile {
    GpuTier tier;
    int msaa_samples, use_hdr_f16, hdr_mode, shadow_size, shadow_taps, film_radius_px;
    float max_dpr;
} GpuProfile;

static inline int gpu_contains_ci(const char *h, const char *needle) {
    if (!needle || !needle[0]) return 0; size_t nl = strlen(needle); if (!h) return 0; size_t hl = strlen(h);
    for (size_t i = 0; i + nl <= hl; ++i) { size_t k = 0; while (k < nl && tolower((unsigned char)h[i + k]) == tolower((unsigned char)needle[k])) k++; if (k == nl) return 1; } return 0;
}
static inline int gpu_has_any(const char *s, const char *const *kw) { for (int i = 0; kw[i]; ++i) if (gpu_contains_ci(s, kw[i])) return 1; return 0; }
static inline void gpu_classify(GpuCaps *c) {
    static const char *const SW[] = { "swiftshader", "llvmpipe", "software", "basic render", "softpipe", NULL };
    static const char *const MOBR[] = { "adreno", "mali", "immortalis", "maleoon", "powervr", "apple a", "apple gpu", "xclipse", NULL };
    static const char *const MOBV[] = { "huawei", "qualcomm", "arm", NULL };
    static const char *const IGPU[] = { "intel", "uhd", "iris", "vega", "radeon(tm) graphics", "radeon graphics", "780m", "680m", "890m", "760m", "660m", "880m", "apple m", NULL };
    c->is_software = gpu_has_any(c->renderer, SW); c->is_mobile = gpu_has_any(c->renderer, MOBR) || gpu_has_any(c->vendor, MOBV); c->is_integrated = gpu_has_any(c->renderer, IGPU) || gpu_contains_ci(c->vendor, "intel");
}
static inline GpuTier gpu_auto_tier(const GpuCaps *c) {
    static const char *const FAST[] = { "apple m", "iris", "arc", "780m", "680m", "890m", "760m", "880m", NULL };
    static const char *const DGPU[] = { "nvidia", "geforce", "rtx", "gtx", "quadro", "radeon rx", "radeon pro", "firepro", "arc(tm) a", "arc(tm) b", "arc a", "arc b", NULL };
    int hdr = c->has_r11f_rt || c->has_rgba16f_rt;
    if (c->is_software) return GPU_LOW;
    if (c->is_mobile) return (hdr && c->max_samples >= 4 && c->max_tex_size >= 4096) ? GPU_MEDIUM : GPU_LOW;
    if (gpu_has_any(c->renderer, DGPU)) return (hdr && c->max_samples >= 4 && c->max_tex_size >= 4096) ? GPU_ULTRA : GPU_HIGH;
    if (c->is_integrated) return gpu_has_any(c->renderer, FAST) ? GPU_HIGH : GPU_MEDIUM;
    return GPU_MEDIUM;
}
static inline GpuProfile gpu_build_profile(const GpuCaps *c, GpuTier req) {
    static const GpuProfile presets[5] = {
        { GPU_AUTO, 0, 0, 0, 512, 4, 0, 1.0f }, { GPU_ULTRA, 8, 1, 2, 4096, 16, 2, 2.0f }, { GPU_HIGH, 4, 1, 2, 2048, 16, 1, 2.0f },
        { GPU_MEDIUM, 2, 1, 2, 1024, 8, 1, 1.5f }, { GPU_LOW, 0, 0, 0, 512, 4, 0, 1.0f }
    };
    GpuTier t = req == GPU_AUTO ? gpu_auto_tier(c) : req; if (t < GPU_ULTRA || t > GPU_LOW) t = GPU_LOW;
    GpuProfile p = presets[(int)t];
    if (t == GPU_ULTRA && (c->max_samples < 8 || c->is_mobile)) p.msaa_samples = 4;
    if (!c->has_r11f_rt && !c->has_rgba16f_rt) p.use_hdr_f16 = 0;
    if (p.msaa_samples > c->max_samples) p.msaa_samples = c->max_samples;
    if (p.msaa_samples == 1) p.msaa_samples = 0;
    if (p.shadow_size > c->max_tex_size) p.shadow_size = c->max_tex_size;
    if (p.shadow_size < 256) p.shadow_size = 256;
    p.hdr_mode = p.use_hdr_f16 ? 1 : 0; return p;
}
static inline const char *gpu_tier_name(GpuTier t) { static const char *const N[5] = { "Auto", "Ultra", "High", "Medium", "Low" }; return (t >= GPU_AUTO && t <= GPU_LOW) ? N[(int)t] : "Auto"; }
static inline GpuTier gpu_parse_tier(const char *s) {
    if (gpu_contains_ci(s, "ultra")) return GPU_ULTRA; if (gpu_contains_ci(s, "high")) return GPU_HIGH; if (gpu_contains_ci(s, "med")) return GPU_MEDIUM; if (gpu_contains_ci(s, "low")) return GPU_LOW; return GPU_AUTO;
}
#endif
