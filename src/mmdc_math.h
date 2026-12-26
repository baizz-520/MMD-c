// mmdc-c - pure C11 vector / quaternion / matrix helpers (column-major GL matrices)
#ifndef MMDC_MATH_H
#define MMDC_MATH_H

#include <math.h>
#include <stddef.h>
#include <stdint.h>

#define MC_PI 3.14159265358979323846f
static inline float mc_radians(float d) { return d * (MC_PI / 180.0f); }
static inline float mc_clampf(float v, float a, float b) { return v < a ? a : (v > b ? b : v); }
static inline float mc_lerpf(float a, float b, float t) { return a + (b - a) * t; }

typedef struct Vec2 { float x, y; } Vec2;
typedef struct Vec3 { float x, y, z; } Vec3;
typedef struct Vec4 { float x, y, z, w; } Vec4;
typedef struct Quat { float x, y, z, w; } Quat;
typedef struct Mat4 { float m[16]; } Mat4;

static inline Vec3 v3(float x, float y, float z) { Vec3 r; r.x = x; r.y = y; r.z = z; return r; }
static inline Vec3 v3_zero(void) { return v3(0, 0, 0); }
static inline Vec3 v3_add(Vec3 a, Vec3 b) { return v3(a.x + b.x, a.y + b.y, a.z + b.z); }
static inline Vec3 v3_sub(Vec3 a, Vec3 b) { return v3(a.x - b.x, a.y - b.y, a.z - b.z); }
static inline Vec3 v3_neg(Vec3 a) { return v3(-a.x, -a.y, -a.z); }
static inline Vec3 v3_mul(Vec3 a, float s) { return v3(a.x * s, a.y * s, a.z * s); }
static inline Vec3 v3_div(Vec3 a, float s) { return v3(a.x / s, a.y / s, a.z / s); }
static inline Vec3 v3_mulv(Vec3 a, Vec3 b) { return v3(a.x * b.x, a.y * b.y, a.z * b.z); }
static inline float v3_dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static inline Vec3 v3_cross(Vec3 a, Vec3 b) { return v3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x); }
static inline float v3_len(Vec3 a) { return sqrtf(v3_dot(a, a)); }
static inline Vec3 v3_norm(Vec3 a) { float l = v3_len(a); return l < 1e-12f ? v3_zero() : v3_mul(a, 1.0f / l); }
static inline Vec3 v3_lerp(Vec3 a, Vec3 b, float t) { return v3_add(a, v3_mul(v3_sub(b, a), t)); }

static inline Quat q_ident(void) { Quat q = { 0, 0, 0, 1 }; return q; }
static inline Quat q4(float x, float y, float z, float w) { Quat q = { x, y, z, w }; return q; }
static inline Quat q_mul(Quat a, Quat b) {
    return q4(a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
              a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
              a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
              a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z);
}
static inline Quat q_conj(Quat q) { return q4(-q.x, -q.y, -q.z, q.w); }
static inline float q_normv(Quat q) { return sqrtf(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w); }
static inline Quat q_normalize(Quat q) { float n = q_normv(q); if (n < 1e-12f) return q_ident(); return q4(q.x / n, q.y / n, q.z / n, q.w / n); }
static inline Quat q_axis_angle(Vec3 axis, float ang) { float s = sinf(ang * 0.5f), c = cosf(ang * 0.5f); return q4(axis.x * s, axis.y * s, axis.z * s, c); }
static inline Vec3 q_rot(Quat q, Vec3 v) {
    Vec3 u = v3(q.x, q.y, q.z);
    Vec3 t = v3_mul(v3_cross(u, v), 2.0f);
    return v3_add(v3_add(v, v3_mul(t, q.w)), v3_cross(u, t));
}
static inline float q_dot(Quat a, Quat b) { return a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w; }
static inline Quat q_slerp(Quat a, Quat b, float t) {
    float d = q_dot(a, b);
    if (d < 0) { b = q4(-b.x, -b.y, -b.z, -b.w); d = -d; }
    if (d > 0.9995f) return q_normalize(q4(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t, a.w + (b.w - a.w) * t));
    if (d > 1.0f) d = 1.0f;
    float theta = acosf(d), s = sinf(theta);
    if (fabsf(s) < 1e-7f) return q_normalize(q4(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t, a.w + (b.w - a.w) * t));
    float wa = sinf((1.0f - t) * theta) / s, wb = sinf(t * theta) / s;
    return q4(a.x * wa + b.x * wb, a.y * wa + b.y * wb, a.z * wa + b.z * wb, a.w * wa + b.w * wb);
}
static inline Vec3 q_rotvec(Quat q) {
    if (q.w < 0) { q.x = -q.x; q.y = -q.y; q.z = -q.z; q.w = -q.w; }
    float s = sqrtf(q.x * q.x + q.y * q.y + q.z * q.z);
    if (s < 1e-7f) return v3(q.x * 2.0f, q.y * 2.0f, q.z * 2.0f);
    float ang = 2.0f * atan2f(s, q.w);
    return v3(q.x / s * ang, q.y / s * ang, q.z / s * ang);
}
static inline Quat q_from_rotvec(Vec3 r) {
    float ang = sqrtf(r.x * r.x + r.y * r.y + r.z * r.z);
    if (ang < 1e-8f) return q_ident();
    return q_axis_angle(v3(r.x / ang, r.y / ang, r.z / ang), ang);
}
// Euler radians, applied Rz * Ry * Rx
static inline Quat q_from_euler_xyz(Vec3 e) {
    return q_mul(q_mul(q_axis_angle(v3(0, 0, 1), e.z), q_axis_angle(v3(0, 1, 0), e.y)), q_axis_angle(v3(1, 0, 0), e.x));
}
static inline Vec3 q_to_euler_xyz(Quat q) {
    q = q_normalize(q);
    float x = q.x, y = q.y, z = q.z, w = q.w;
    float m00 = 1 - 2 * (y * y + z * z), m10 = 2 * (x * y + w * z), m20 = 2 * (x * z - w * y);
    float m21 = 2 * (y * z + w * x), m22 = 1 - 2 * (x * x + y * y);
    Vec3 e;
    float sy = -m20;
    if (sy > 1) sy = 1;
    if (sy < -1) sy = -1;
    e.y = asinf(sy);
    if (fabsf(sy) < 0.99999f) { e.x = atan2f(m21, m22); e.z = atan2f(m10, m00); }
    else { e.x = atan2f(-2 * (y * z - w * x), 1 - 2 * (x * x + z * z)); e.z = 0; }
    return e;
}

static inline Mat4 m4_zero(void) { Mat4 r; for (int i = 0; i < 16; ++i) r.m[i] = 0; return r; }
static inline Mat4 m4_identity(void) { Mat4 r = m4_zero(); r.m[0] = r.m[5] = r.m[10] = r.m[15] = 1; return r; }
static inline Mat4 m4_perspective(float fovy, float aspect, float n, float f) {
    Mat4 r = m4_zero(); float t = 1.0f / tanf(fovy * 0.5f);
    r.m[0] = t / aspect; r.m[5] = t; r.m[10] = (f + n) / (n - f); r.m[11] = -1; r.m[14] = (2 * f * n) / (n - f); return r;
}
static inline Mat4 m4_ortho(float l, float r_, float b, float t, float n, float f) {
    Mat4 r = m4_zero(); r.m[0] = 2 / (r_ - l); r.m[5] = 2 / (t - b); r.m[10] = -2 / (f - n);
    r.m[12] = -(r_ + l) / (r_ - l); r.m[13] = -(t + b) / (t - b); r.m[14] = -(f + n) / (f - n); r.m[15] = 1; return r;
}
static inline Mat4 m4_look_at(Vec3 eye, Vec3 center, Vec3 up) {
    Vec3 f = v3_norm(v3_sub(center, eye)), s = v3_norm(v3_cross(f, up)), u = v3_cross(s, f);
    Mat4 r = m4_identity();
    r.m[0] = s.x; r.m[4] = s.y; r.m[8] = s.z; r.m[12] = -v3_dot(s, eye);
    r.m[1] = u.x; r.m[5] = u.y; r.m[9] = u.z; r.m[13] = -v3_dot(u, eye);
    r.m[2] = -f.x; r.m[6] = -f.y; r.m[10] = -f.z; r.m[14] = v3_dot(f, eye);
    return r;
}
static inline Mat4 m4_mul(Mat4 a, Mat4 b) {
    Mat4 r = m4_zero();
    for (int c = 0; c < 4; ++c) for (int row = 0; row < 4; ++row) {
        float sum = 0; for (int k = 0; k < 4; ++k) sum += a.m[k * 4 + row] * b.m[c * 4 + k]; r.m[c * 4 + row] = sum;
    }
    return r;
}

// ---- generic dynamic array helpers (C macros) ----
#define MC_GROW(arr, count, cap, type) do { \
    if ((count) >= (cap)) { (cap) = (cap) ? (cap) * 2 : 16; void *mc_pp = realloc((arr), (size_t)(cap) * sizeof(type)); \
        if (!mc_pp) { fprintf(stderr, "mmdc-c: out of memory\n"); exit(1); } (arr) = (type *)mc_pp; } \
} while (0)
#define MC_PUSH(arr, count, cap, val, type) do { MC_GROW(arr, count, cap, type); (arr)[(count)++] = (val); } while (0)

#endif
