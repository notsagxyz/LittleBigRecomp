// Implementaciones nativas de funciones del juego listadas en psprecomp/overrides.txt.
// Cada una respeta la convención de llamada de MIPS (argumentos en a0..a3, resultado en v0).
#include "rt.h"

using namespace rt;

extern "C" {

// 0x08AF3740: transformación MD5 de un bloque. Ensamblador escrito a mano que salta a una tabla
// de "funciones de ronda" con jalr/jr calculados. Las constantes K se leen de la propia tabla
// del juego (0x08BC9DF0) para ser idénticos al original.
void ovr_08AF3740(PspCtx* c) {
    static const uint8_t kRot[4][4] = {{7, 12, 17, 22}, {5, 9, 14, 20}, {4, 11, 16, 23}, {6, 10, 15, 21}};
    const uint32_t st = c->r[4], blk = c->r[5], ktab = 0x08BC9DF0u;
    uint32_t m[16];
    for (int i = 0; i < 16; i++) m[i] = r32(blk + 4 * i);
    uint32_t a = r32(st), b = r32(st + 4), cc = r32(st + 8), d = r32(st + 12);
    for (int i = 0; i < 64; i++) {
        int round = i / 16;
        uint32_t f; int g;
        switch (round) {
            case 0: f = (b & cc) | (~b & d); g = i; break;
            case 1: f = (d & b) | (~d & cc); g = (5 * i + 1) & 15; break;
            case 2: f = b ^ cc ^ d; g = (3 * i + 5) & 15; break;
            default: f = cc ^ (b | ~d); g = (7 * i) & 15; break;
        }
        uint32_t t = a + f + r32(ktab + 4 * i) + m[g];
        int s = kRot[round][i & 3];
        a = d; d = cc; cc = b;
        b = b + ((t << s) | (t >> (32 - s)));
    }
    w32(st, r32(st) + a); w32(st + 4, r32(st + 4) + b);
    w32(st + 8, r32(st + 8) + cc); w32(st + 12, r32(st + 12) + d);
}

}

namespace rt {
// Verificación al arrancar: MD5("") = d41d8cd98f00b204e9800998ecf8427e, usando memoria de la PSP
// (scratchpad) y la tabla K del juego.
bool overrides_selftest() {
    const uint32_t st = 0x00010000u, blk = 0x00010010u;
    w32(st, 0x67452301u); w32(st + 4, 0xEFCDAB89u); w32(st + 8, 0x98BADCFEu); w32(st + 12, 0x10325476u);
    for (int i = 0; i < 16; i++) w32(blk + 4 * i, 0);
    w32(blk, 0x80u);
    PspCtx c{}; c.mem = g_mem; c.r[4] = st; c.r[5] = blk;
    ovr_08AF3740(&c);
    const uint8_t want[16] = {0xd4,0x1d,0x8c,0xd9,0x8f,0x00,0xb2,0x04,0xe9,0x80,0x09,0x98,0xec,0xf8,0x42,0x7e};
    bool ok = memcmp(ptr(st), want, 16) == 0;
    if (ok) LOGI("ovr", "autoprueba MD5 correcta"); else LOGE("ovr", "autoprueba MD5 FALLÓ");
    return ok;
}
}
