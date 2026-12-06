/* Soporte del VFPU para el código generado por psprecomp: acceso por bits a los registros
 * vectoriales, funciones trigonométricas en las unidades del hardware (cuartos de vuelta),
 * conversiones y cargas/almacenamientos no alineados (lvl/lvr/svl/svr). */
#pragma once
#include "psp_ctx.h"
#include <float.h>
#include <math.h>

static inline uint32_t VU(PspCtx* c, int r) { uint32_t u; memcpy(&u, &c->v[r], 4); return u; }
static inline void VSU(PspCtx* c, int r, uint32_t u) { memcpy(&c->v[r], &u, 4); }
static inline float VF_BITS(uint32_t u) { float f; memcpy(&f, &u, 4); return f; }
static inline uint32_t VF_U(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }

/* Saturación del prefijo de destino: [0,1] y [-1,1]. NaN pasa sin cambios. */
static inline float VSAT0(float v) { return v <= 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }
static inline float VSAT1(float v) { return v < -1.0f ? -1.0f : (v > 1.0f ? 1.0f : v); }

/* vsin/vcos trabajan en cuartos de vuelta: vsin(1) = sin(pi/2). Se reduce el ángulo módulo 4
 * antes de convertir para conservar precisión con ángulos grandes. */
static inline float vfpu_sin(float a) {
    if (!isfinite(a)) return NAN;
    float r = fmodf(a, 4.0f);
    return (float)sin((double)r * 1.5707963267948966);
}
static inline float vfpu_cos(float a) {
    if (!isfinite(a)) return NAN;
    float r = fmodf(a, 4.0f);
    return (float)cos((double)r * 1.5707963267948966);
}
static inline float vfpu_asin(float a) { return (float)(asin((double)a) * 0.6366197723675814); }
/* El hardware ignora el signo en vsqrt/vrsq. */
static inline float vfpu_sqrt(float a) { return sqrtf(fabsf(a)); }
static inline float vfpu_rsqrt(float a) { return 1.0f / sqrtf(fabsf(a)); }

/* Orden del min/max del VFPU: denormales = 0, NaN según signo y magnitud. */
static inline int32_t vfpu_order_key(float f) {
    uint32_t u = VF_U(f), mag = u & 0x7FFFFFFFu;
    if (mag < 0x00800000u) mag = 0;
    return (u & 0x80000000u) ? -(int32_t)mag : (int32_t)mag;
}
static inline float vfpu_min(float a, float b) { return vfpu_order_key(a) < vfpu_order_key(b) ? a : b; }
static inline float vfpu_max(float a, float b) { return vfpu_order_key(a) > vfpu_order_key(b) ? a : b; }

static inline float vfpu_sgn(float a) {
    uint32_t u = VF_U(a);
    if ((u & 0x7F800000u) == 0) return 0.0f;
    return (u >> 31) ? -1.0f : 1.0f;
}

/* Conversión flotante -> entero con escala 2^imm, saturada; NaN da 0x7FFFFFFF. */
static inline uint32_t vfpu_f2i_sat(double v, int mode) {
    if (v != v) return 0x7FFFFFFFu;
    if (v > 2147483647.0) return 0x7FFFFFFFu;
    if (v <= -2147483648.0) return 0x80000000u;
    double r;
    switch (mode) {
    case 0: r = nearbyint(v); break; /* al par más cercano */
    case 1: r = trunc(v); break;
    case 2: r = ceil(v); break;
    default: r = floor(v); break;
    }
    if (r > 2147483647.0) return 0x7FFFFFFFu;
    return (uint32_t)(int32_t)r;
}
static inline uint32_t vfpu_f2in(float s, float m) { return vfpu_f2i_sat((double)s * m, 0); }
static inline uint32_t vfpu_f2iz(float s, float m) { return vfpu_f2i_sat((double)s * m, 1); }
static inline uint32_t vfpu_f2iu(float s, float m) { return vfpu_f2i_sat((double)s * m, 2); }
static inline uint32_t vfpu_f2id(float s, float m) { return vfpu_f2i_sat((double)s * m, 3); }

/* Medio flotante IEEE <-> flotante. */
static inline float vfpu_h2f(uint16_t h) {
    uint32_t s = (uint32_t)(h & 0x8000) << 16, e = (h >> 10) & 0x1F, m = h & 0x3FF, u;
    if (e == 0) {
        if (m == 0) u = s;
        else { e = 127 - 15 + 1; while (!(m & 0x400)) { m <<= 1; e--; } m &= 0x3FF; u = s | (e << 23) | (m << 13); }
    } else if (e == 31) u = s | 0x7F800000u | (m << 13);
    else u = s | ((e + 127 - 15) << 23) | (m << 13);
    return VF_BITS(u);
}
static inline uint16_t vfpu_f2h(float f) {
    uint32_t u = VF_U(f), s = (u >> 16) & 0x8000;
    int32_t e = (int32_t)((u >> 23) & 0xFF) - 127 + 15;
    uint32_t m = u & 0x7FFFFF;
    if (((u >> 23) & 0xFF) == 0xFF) return (uint16_t)(s | 0x7C00 | (m ? 0x200 | (m >> 13) : 0));
    if (e >= 31) return (uint16_t)(s | 0x7C00);
    if (e <= 0) {
        if (e < -10) return (uint16_t)s;
        m |= 0x800000;
        return (uint16_t)(s | (m >> (14 - e)));
    }
    return (uint16_t)(s | (e << 10) | (m >> 13));
}

/* lvl.q / lvr.q / svl.q / svr.q: cuádruplas no alineadas a 16 bytes. */
static inline void vfpu_lvl(PspCtx* c, uint32_t a, int r0, int r1, int r2, int r3) {
    int r[4] = {r0, r1, r2, r3}, off = (a >> 2) & 3;
    for (int i = 0; i <= off; i++) VSU(c, r[3 - i], LW(c, (a & ~3u) - 4 * i));
}
static inline void vfpu_lvr(PspCtx* c, uint32_t a, int r0, int r1, int r2, int r3) {
    int r[4] = {r0, r1, r2, r3}, off = (a >> 2) & 3;
    for (int i = 0; i <= 3 - off; i++) VSU(c, r[i], LW(c, (a & ~3u) + 4 * i));
}
static inline void vfpu_svl(PspCtx* c, uint32_t a, int r0, int r1, int r2, int r3) {
    int r[4] = {r0, r1, r2, r3}, off = (a >> 2) & 3;
    for (int i = 0; i <= off; i++) SW(c, (a & ~3u) - 4 * i, VU(c, r[3 - i]));
}
static inline void vfpu_svr(PspCtx* c, uint32_t a, int r0, int r1, int r2, int r3) {
    int r[4] = {r0, r1, r2, r3}, off = (a >> 2) & 3;
    for (int i = 0; i <= 3 - off; i++) SW(c, (a & ~3u) + 4 * i, VU(c, r[i]));
}
