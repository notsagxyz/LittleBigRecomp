/* Contexto de CPU de la PSP compartido entre el código generado (C) y el runtime (C++).
 * Todo lo que el C generado necesita está acá, como funciones inline o declaraciones. */
#pragma once
#include <stdint.h>
#include <string.h>
#include <math.h>

#ifdef __cplusplus
extern "C" {
#define restrict __restrict
#endif

typedef union { float f; uint32_t u; int32_t i; } PspFReg;

typedef struct PspCtx {
    uint32_t r[32];
    uint32_t hi, lo;
    PspFReg f[32];
    uint32_t fcr31;          /* bit 23 = condición, bits 0-1 = modo de redondeo */
    float v[128];            /* VFPU: 8 matrices 4x4 */
    uint32_t vcr[16];        /* VFPU control: prefijos (0-2), CC (3), ... */
    uint8_t* mem;            /* base del espacio de direcciones emulado (512 MB reservados) */
    uint32_t cur_func;       /* última función que entró (diagnóstico) */
    void* thread;            /* hilo PSP dueño de este contexto (runtime) */
} PspCtx;

/* ---- Memoria: los espejos (0x4xxxxxxx sin caché, 0x8xxxxxxx kernel) caen en la misma base ---- */
#define PSP_ADDR_MASK 0x1FFFFFFFu
static inline uint8_t* psp_ptr(PspCtx* c, uint32_t a) { return c->mem + (a & PSP_ADDR_MASK); }
static inline uint32_t LW(PspCtx* c, uint32_t a) { uint32_t v; memcpy(&v, psp_ptr(c, a), 4); return v; }
static inline uint32_t LH(PspCtx* c, uint32_t a) { uint16_t v; memcpy(&v, psp_ptr(c, a), 2); return v; }
static inline uint32_t LB(PspCtx* c, uint32_t a) { return *psp_ptr(c, a); }
static inline void SW(PspCtx* c, uint32_t a, uint32_t v) { memcpy(psp_ptr(c, a), &v, 4); }
static inline void SH(PspCtx* c, uint32_t a, uint16_t v) { memcpy(psp_ptr(c, a), &v, 2); }
static inline void SB(PspCtx* c, uint32_t a, uint8_t v) { *psp_ptr(c, a) = v; }

/* lwl/lwr/swl/swr little-endian */
static inline uint32_t LWL(PspCtx* c, uint32_t a, uint32_t old) {
    uint32_t sh = (a & 3) * 8, w = LW(c, a & ~3u);
    return (old & (0x00FFFFFFu >> sh)) | (w << (24 - sh));
}
static inline uint32_t LWR(PspCtx* c, uint32_t a, uint32_t old) {
    uint32_t sh = (a & 3) * 8, w = LW(c, a & ~3u);
    return (old & ~(0xFFFFFFFFu >> sh)) | (w >> sh);
}
static inline void SWL(PspCtx* c, uint32_t a, uint32_t v) {
    uint32_t sh = (a & 3) * 8, w = LW(c, a & ~3u);
    SW(c, a & ~3u, (w & ~(0xFFFFFFFFu >> (24 - sh))) | (v >> (24 - sh)));
}
static inline void SWR(PspCtx* c, uint32_t a, uint32_t v) {
    uint32_t sh = (a & 3) * 8, w = LW(c, a & ~3u);
    SW(c, a & ~3u, (w & ~(0xFFFFFFFFu << sh)) | (v << sh));
}

/* ---- Enteros / Allegrex ---- */
#define ROTR32(x, n) (((n) & 31) ? (((x) >> ((n) & 31)) | ((x) << (32 - ((n) & 31)))) : (x))
#define CLZ32(x) ((x) ? (uint32_t)__builtin_clz(x) : 32u)
#define SMAX(a, b) ((int32_t)(a) > (int32_t)(b) ? (a) : (b))
#define SMIN(a, b) ((int32_t)(a) < (int32_t)(b) ? (a) : (b))
#define WSBH(x) ((((x) & 0x00FF00FFu) << 8) | (((x) >> 8) & 0x00FF00FFu))
#define BSWAP32(x) __builtin_bswap32(x)
#define BITREV32(x) __builtin_bitreverse32(x)
#define MACC(c, v) do { int64_t acc_ = (int64_t)(((uint64_t)(c)->hi << 32) | (c)->lo); acc_ += (v); (c)->lo = (uint32_t)acc_; (c)->hi = (uint32_t)((uint64_t)acc_ >> 32); } while (0)
#define MACCU(c, v) do { uint64_t acc_ = ((uint64_t)(c)->hi << 32) | (c)->lo; acc_ += (uint64_t)(v); (c)->lo = (uint32_t)acc_; (c)->hi = (uint32_t)(acc_ >> 32); } while (0)

static inline void psp_div(PspCtx* c, uint32_t a, uint32_t b) {
    int32_t x = (int32_t)a, y = (int32_t)b;
    if (y == 0) { c->lo = x < 0 ? 1u : 0xFFFFFFFFu; c->hi = a; }
    else if (x == INT32_MIN && y == -1) { c->lo = 0x80000000u; c->hi = 0; }
    else { c->lo = (uint32_t)(x / y); c->hi = (uint32_t)(x % y); }
}
static inline void psp_divu(PspCtx* c, uint32_t a, uint32_t b) {
    if (b == 0) { c->lo = 0xFFFFFFFFu; c->hi = a; }
    else { c->lo = a / b; c->hi = a % b; }
}

/* ---- FPU ---- */
#define FCC(c) (((c)->fcr31 >> 23) & 1u)
#define FCC_SET(c, v) ((c)->fcr31 = ((c)->fcr31 & ~(1u << 23)) | ((v) ? (1u << 23) : 0u))
static inline int32_t f2i_sat(double d) {
    if (d != d) return 0x7FFFFFFF;
    if (d >= 2147483647.0) return 0x7FFFFFFF;
    if (d <= -2147483648.0) return (int32_t)0x80000000;
    return (int32_t)d;
}
#define F2I_TRUNC(x) f2i_sat(truncf(x))
#define F2I_ROUND(x) f2i_sat(nearbyintf(x))
#define F2I_CEIL(x) f2i_sat(ceilf(x))
#define F2I_FLOOR(x) f2i_sat(floorf(x))
static inline int32_t F2I_MODE(PspCtx* c, float x) {
    switch (c->fcr31 & 3) {
        case 0: return F2I_ROUND(x);
        case 1: return F2I_TRUNC(x);
        case 2: return F2I_CEIL(x);
        default: return F2I_FLOOR(x);
    }
}

/* ---- Entradas al runtime ---- */
void hle_call(PspCtx* c, unsigned import_index);
void rt_call_indirect(PspCtx* c, uint32_t from_pc, uint32_t target);
void rt_jump_indirect(PspCtx* c, uint32_t from_pc, uint32_t target);
void rt_bad_branch(PspCtx* c, uint32_t from_pc, uint32_t target);
void rt_unknown(PspCtx* c, uint32_t pc, uint32_t insn);
void rt_syscall(PspCtx* c, uint32_t pc, uint32_t code);
void rt_break(PspCtx* c, uint32_t pc);
void vfpu_unimpl(PspCtx* c, uint32_t pc, uint32_t insn);

/* Preempción: un temporizador del host levanta psp_preempt_flag ~cada 1 ms; los saltos hacia
 * atrás del código generado lo consultan y, si está levantado, el runtime atiende vblanks y
 * hilos despertados por tiempo (como lo haría una interrupción en el hardware). */
extern volatile int psp_preempt_flag;
void rt_preempt(PspCtx* c);
#define PREEMPT_CHECK(c) do { if (__builtin_expect(psp_preempt_flag, 0)) rt_preempt(c); } while (0)

// Ganchos por función (runtime/src/core.cpp, rt_func_hook): ajustes del runtime que corren al entrar
// a una función del juego antes de su cuerpo (p. ej. escalar constantes por cuadro a 60 fps).
extern uint8_t psp_hook[1u << 20];
void rt_func_hook(PspCtx* c, uint32_t a);
#ifndef FUNC_ENTER
#define FUNC_ENTER(c, a) do { uint32_t fi_ = (((a) - 0x08800000u) >> 2) & 0xFFFFFu; (c)->cur_func = (a); \
    if (__builtin_expect(psp_hook[fi_], 0)) rt_func_hook((c), (a)); } while (0)
#endif

#ifdef __cplusplus
}
#endif
