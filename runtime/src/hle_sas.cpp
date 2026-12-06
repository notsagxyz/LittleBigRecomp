// sceSasCore: el sintetizador por software de la PSP. 32 voces que leen ADPCM "VAG" (o PCM de
// 16 bits, o ruido) desde la memoria del juego, con pitch, envolvente ADSR y volumen por lado.
// El juego llama a __sceSasCore una vez por "grain" (LBP: 2048 muestras) y envía el resultado
// por sceAudio. Implementación propia; el comportamiento sigue lo documentado del hardware
// (ADPCM de la familia PS, alturas de envolvente de 0 a 0x40000000).
// Falta: reverb (el envío de efecto se ignora; se mezcla solo la señal seca).
#include "kernel.h"
#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace rt {
using namespace k;

namespace {

constexpr uint32_t ERR_SAS_INVALID_GRAIN   = 0x80420001;
constexpr uint32_t ERR_SAS_INVALID_MAXVOICES = 0x80420002;
constexpr uint32_t ERR_SAS_INVALID_OUTMODE = 0x80420003;
constexpr uint32_t ERR_SAS_INVALID_RATE    = 0x80420004;
constexpr uint32_t ERR_SAS_INVALID_VOICE   = 0x80420010;
constexpr uint32_t ERR_SAS_INVALID_ADSR_CURVE = 0x80420013;
constexpr uint32_t ERR_SAS_INVALID_PARAM   = 0x80420014;
constexpr uint32_t ERR_SAS_INVALID_SIZE    = 0x8042001A;
constexpr uint32_t ERR_SAS_INVALID_PITCH   = 0x80420016;
constexpr uint32_t ERR_SAS_INVALID_VOLUME  = 0x80420018;
constexpr uint32_t ERR_SAS_VOICE_PAUSED    = 0x80420019;

constexpr int kVoices = 32;
constexpr int64_t kEnvMax = 0x40000000;
constexpr int kPitchOne = 0x1000;

enum Curve { LinInc = 0, LinDec = 1, LinBent = 2, ExpDec = 3, ExpInc = 4, Direct = 5 };
enum Phase { Off, Attack, Decay, Sustain, Release };
enum Kind { None, Vag, Pcm, Noise };

// Decodificador ADPCM de la familia PS: bloques de 16 bytes, 28 muestras de 4 bits.
// byte 0: filtro (bits 4-6) y desplazamiento (bits 0-3); byte 1: banderas
// (bit 0 fin de tramo, bit 1 repetir, bit 2 inicio del bucle; 7 = fin de datos).
struct VagDec {
    uint32_t addr = 0, size = 0;
    bool loop = false;
    uint32_t cur = 0;           // bloque siguiente (offset en bytes)
    int32_t loop_at = -1;
    int16_t buf[28]; int pos = 28;
    int32_t h1 = 0, h2 = 0;
    bool end = false;

    void start(uint32_t a, uint32_t s, bool l) { addr = a; size = s; loop = l; reset(); }
    void reset() { cur = 0; loop_at = -1; pos = 28; h1 = h2 = 0; end = false; }

    void decode_block() {
        static const int f0[5] = {0, 60, 115, 98, 122}, f1[5] = {0, 0, -52, -55, -60};
        if (cur + 16 > size) { finish(); return; }
        const uint8_t* b = ptr(addr + cur);
        int shift = b[0] & 0x0F, filt = (b[0] >> 4) & 7, flags = b[1];
        if (flags == 7) { finish(); return; }
        if (flags & 4) loop_at = (int32_t)cur;
        if (filt > 4) filt = 0;
        if (shift > 12) shift = 9;
        for (int i = 0; i < 28; i++) {
            int nib = (b[2 + i / 2] >> ((i & 1) * 4)) & 0xF;
            int32_t s = (int32_t)(int16_t)(nib << 12) >> shift;
            s += (h1 * f0[filt] + h2 * f1[filt]) >> 6;
            s = std::clamp(s, -32768, 32767);
            h2 = h1; h1 = s;
            buf[i] = (int16_t)s;
        }
        pos = 0;
        cur += 16;
        if (flags & 1) {                       // fin de tramo: repetir o terminar después de este bloque
            if (loop || (flags & 2)) cur = loop_at >= 0 ? (uint32_t)loop_at : 0;
            else cur = size;                   // el bloque actual todavía suena
        }
    }
    void finish() { end = true; for (auto& s : buf) s = 0; pos = 0; }
    int16_t next() {
        if (end) return 0;
        if (pos >= 28) { decode_block(); if (end) return 0; }
        return buf[pos++];
    }
};

struct Envelope {
    int rate[4] = {(int)kEnvMax, 0, 0, (int)kEnvMax};   // ataque, decaimiento, sostén, relajación
    int curve[4] = {LinInc, ExpDec, LinDec, ExpDec};
    int64_t sustain_level = kEnvMax;
    int64_t h = 0;
    Phase phase = Off;

    void key_on() { h = 0; phase = Attack; }
    void key_off() { if (phase != Off) phase = Release; }

    // Aplica la curva `c` con velocidad `r` a la altura actual.
    static int64_t step(int64_t h, int c, int64_t r) {
        switch (c) {
            case LinInc: return h + r;
            case LinDec: return h - r;
            case LinBent: return h + (h < kEnvMax * 3 / 4 ? r : r / 4);
            case ExpDec: return h - std::max<int64_t>(1, (h * (r >> 8)) >> 22) ;
            case ExpInc: return h + std::max<int64_t>(1, ((kEnvMax - h) * (r >> 8)) >> 22);
            case Direct: return r;
        }
        return h;
    }
    void tick() {
        switch (phase) {
            case Off: break;
            case Attack:
                h = step(h, curve[0], rate[0]);
                if (h >= kEnvMax || curve[0] == Direct) { h = std::min(h, kEnvMax); phase = Decay; }
                break;
            case Decay:
                h = step(h, curve[1], rate[1]);
                if (h <= sustain_level) { h = sustain_level; phase = Sustain; }
                break;
            case Sustain:
                h = std::clamp<int64_t>(step(h, curve[2], rate[2]), 0, kEnvMax);
                break;
            case Release:
                h = step(h, curve[3], rate[3]);
                if (h <= 0 || curve[3] == Direct) { h = 0; phase = Off; }
                break;
        }
        h = std::clamp<int64_t>(h, 0, kEnvMax);
    }
};

struct Voice {
    Kind kind = None;
    bool on = false, paused = false;
    VagDec vag;
    uint32_t pcm_addr = 0; int pcm_size = 0, pcm_loop = -1, pcm_pos = 0;
    int noise_freq = 0; uint32_t noise_lfsr = 1; int noise_count = 0; int16_t noise_val = 0;
    int pitch = kPitchOne;
    int vol_l = 0, vol_r = 0, eff_l = 0, eff_r = 0;
    Envelope env;
    uint32_t frac = 0; int16_t s0 = 0, s1 = 0;   // interpolación lineal entre s0 y s1
    bool data_end = false;

    int16_t fetch() {
        switch (kind) {
            case Vag: { int16_t s = vag.next(); if (vag.end) data_end = true; return s; }
            case Pcm: {
                if (pcm_pos >= pcm_size) {
                    if (pcm_loop >= 0 && pcm_loop < pcm_size) pcm_pos = pcm_loop; else { data_end = true; return 0; }
                }
                { int16_t s; memcpy(&s, ptr(pcm_addr + 2 * pcm_pos++), 2); return s; }
            }
            case Noise: {
                // LFSR de 15 bits; freq (0-63) elige cada cuántas muestras cambia el valor.
                if (--noise_count <= 0) {
                    noise_count = std::max(1, 64 - noise_freq);
                    uint32_t bit = ((noise_lfsr >> 0) ^ (noise_lfsr >> 1)) & 1;
                    noise_lfsr = (noise_lfsr >> 1) | (bit << 14);
                    noise_val = (noise_lfsr & 1) ? 0x3FFF : -0x3FFF;
                }
                return noise_val;
            }
            default: return 0;
        }
    }
    void key_on() {
        on = true; paused = false; data_end = false;
        vag.reset(); pcm_pos = 0; noise_count = 0;
        frac = 0; s0 = 0; s1 = fetch();
        env.key_on();
    }
    bool ended() const { return !on || env.phase == Off; }
};

struct Sas {
    uint32_t grain = 256, max_voices = 32, outmode = 0, rate = 44100;
    std::array<Voice, kVoices> v;
    std::vector<int32_t> mix;
    int rev_type = 0, rev_delay = 0, rev_fb = 0, rev_vol_l = 0, rev_vol_r = 0;
    uint32_t rev_von = 0;
} g;

Voice* voice(PspCtx* c, int arg = 1) {
    uint32_t n = A(c, arg);
    return n < kVoices ? &g.v[n] : nullptr;
}

void mix_grain() {
    g.mix.assign(g.grain * 2, 0);
    for (Voice& vc : g.v) {
        if (!vc.on || vc.paused || vc.kind == None) continue;
        for (uint32_t i = 0; i < g.grain; i++) {
            if (vc.env.phase == Off) { vc.on = false; break; }
            int s = vc.s0 + (((vc.s1 - vc.s0) * (int)vc.frac) >> 12);
            vc.frac += (uint32_t)vc.pitch;
            while (vc.frac >= (uint32_t)kPitchOne) { vc.frac -= kPitchOne; vc.s0 = vc.s1; vc.s1 = vc.fetch(); }
            // altura 0..2^30 -> factor 0..2^15
            int64_t a = (int64_t)s * (vc.env.h >> 15) >> 15;
            g.mix[2 * i]     += (int32_t)((a * vc.vol_l) >> 12);
            g.mix[2 * i + 1] += (int32_t)((a * vc.vol_r) >> 12);
            vc.env.tick();
            if (vc.data_end && vc.s0 == 0 && vc.s1 == 0) { vc.on = false; vc.env.phase = Off; vc.env.h = 0; break; }
        }
    }
}

} // namespace

static void __sceSasInit(PspCtx* c) {
    uint32_t grain = A(c, 1), maxv = A(c, 2), mode = A(c, 3), rate = A(c, 4);
    if (grain < 0x40 || grain > 0x800 || (grain & 0x1F)) return RET(c, ERR_SAS_INVALID_GRAIN);
    if (maxv < 1 || maxv > kVoices) return RET(c, ERR_SAS_INVALID_MAXVOICES);
    if (mode > 1) return RET(c, ERR_SAS_INVALID_OUTMODE);
    if (rate != 44100) return RET(c, ERR_SAS_INVALID_RATE);
    g = Sas{};
    g.grain = grain; g.max_voices = maxv; g.outmode = mode; g.rate = rate;
    LOGI("sas", "init grain=%u voces=%u modo=%u rate=%u", grain, maxv, mode, rate);
    RET(c, 0);
}

static void __sceSasCore(PspCtx* c) {
    mix_grain();
    int16_t* out = (int16_t*)ptr(A(c, 1));
    for (uint32_t i = 0; i < g.grain * 2; i++) out[i] = (int16_t)std::clamp(g.mix[i], -32768, 32767);
    RET(c, 0);
}
static void __sceSasCoreWithMix(PspCtx* c) {
    mix_grain();
    int16_t* io = (int16_t*)ptr(A(c, 1));
    int lv = (int)A(c, 2), rv = (int)A(c, 3);
    static uint32_t ncalls = 0;
    if (ncalls++ % 300 == 0) {
        int pin = 0, psas = 0;
        for (uint32_t i = 0; i < 2 * g.grain; i++) { pin = std::max(pin, std::abs((int)io[i])); psas = std::max(psas, std::abs(g.mix[i])); }
        LOGI("sas", "CoreWithMix #%u buf=0x%08X vol=%d/%d pico entrada=%d pico SAS=%d", ncalls, A(c, 1), lv, rv, pin, psas);
    }
    for (uint32_t i = 0; i < g.grain; i++) {
        io[2 * i]     = (int16_t)std::clamp(g.mix[2 * i]     + ((io[2 * i]     * lv) >> 12), -32768, 32767);
        io[2 * i + 1] = (int16_t)std::clamp(g.mix[2 * i + 1] + ((io[2 * i + 1] * rv) >> 12), -32768, 32767);
    }
    RET(c, 0);
}

static void __sceSasSetVoice(PspCtx* c) {
    Voice* v = voice(c); if (!v) return RET(c, ERR_SAS_INVALID_VOICE);
    uint32_t addr = A(c, 2); int size = (int)A(c, 3); uint32_t loop = A(c, 4);
    if (size <= 0 || (size & 0xF)) return RET(c, ERR_SAS_INVALID_SIZE);
    if (loop > 1) return RET(c, ERR_SAS_INVALID_PARAM);
    v->kind = Vag;
    v->vag.start(addr, (uint32_t)size, loop != 0);
    RET(c, 0);
}
static void __sceSasSetVoicePCM(PspCtx* c) {
    Voice* v = voice(c); if (!v) return RET(c, ERR_SAS_INVALID_VOICE);
    int size = (int)A(c, 3), loop = (int)A(c, 4);
    if (size <= 0 || size > 0x10000) return RET(c, ERR_SAS_INVALID_SIZE);
    v->kind = Pcm; v->pcm_addr = A(c, 2); v->pcm_size = size; v->pcm_loop = loop; v->pcm_pos = 0;
    RET(c, 0);
}
static void __sceSasSetNoise(PspCtx* c) {
    Voice* v = voice(c); if (!v) return RET(c, ERR_SAS_INVALID_VOICE);
    if (A(c, 2) > 0x3F) return RET(c, ERR_SAS_INVALID_PARAM);
    v->kind = Noise; v->noise_freq = (int)A(c, 2);
    RET(c, 0);
}
static void __sceSasSetPitch(PspCtx* c) {
    Voice* v = voice(c); if (!v) return RET(c, ERR_SAS_INVALID_VOICE);
    int p = (int)A(c, 2);
    if (p < 1 || p > 0x4000) return RET(c, ERR_SAS_INVALID_PITCH);
    v->pitch = p;
    RET(c, 0);
}
static void __sceSasSetVolume(PspCtx* c) {
    Voice* v = voice(c); if (!v) return RET(c, ERR_SAS_INVALID_VOICE);
    int l = (int)A(c, 2), r = (int)A(c, 3), el = (int)A(c, 4), er = (int)A(c, 5);
    for (int x : {l, r, el, er}) if (x < -0x1000 || x > 0x1000) return RET(c, ERR_SAS_INVALID_VOLUME);
    v->vol_l = l; v->vol_r = r; v->eff_l = el; v->eff_r = er;
    RET(c, 0);
}
static void __sceSasSetADSR(PspCtx* c) {
    Voice* v = voice(c); if (!v) return RET(c, ERR_SAS_INVALID_VOICE);
    uint32_t flag = A(c, 2);
    for (int i = 0; i < 4; i++) {
        if (!(flag & (1u << i))) continue;
        int r = (int)c->r[7 + i];  // a3, t0, t1, t2
        if (r < 0) return RET(c, ERR_SAS_INVALID_PARAM);
        v->env.rate[i] = r;
    }
    RET(c, 0);
}
static void __sceSasSetADSRmode(PspCtx* c) {
    Voice* v = voice(c); if (!v) return RET(c, ERR_SAS_INVALID_VOICE);
    uint32_t flag = A(c, 2);
    for (int i = 0; i < 4; i++) {
        if (!(flag & (1u << i))) continue;
        int m = (int)c->r[7 + i];
        if (m < 0 || m > Direct) return RET(c, ERR_SAS_INVALID_ADSR_CURVE);
        v->env.curve[i] = m;
    }
    RET(c, 0);
}
static void __sceSasSetSL(PspCtx* c) {
    Voice* v = voice(c); if (!v) return RET(c, ERR_SAS_INVALID_VOICE);
    v->env.sustain_level = (int64_t)A(c, 2);
    RET(c, 0);
}
// ADSR en el formato compacto de la SPU (dos palabras de 16 bits).
static int64_t spu_rate(int r, bool decreasing, bool exp) {
    // velocidad 0 = la más rápida; cada 4 pasos la mitad de rápido.
    if (r >= 0x7F) return 0;
    int shift = 11 - (r >> 2);
    int64_t step = (decreasing ? -8 + (r & 3) : 7 - (r & 3));
    int64_t per = shift >= 0 ? (std::abs(step) << shift) : std::max<int64_t>(1, std::abs(step) >> -shift);
    (void)exp;
    return per << 15;   // escala de 0x7FFF (SPU) a 0x40000000
}
static void __sceSasSetSimpleADSR(PspCtx* c) {
    Voice* v = voice(c); if (!v) return RET(c, ERR_SAS_INVALID_VOICE);
    uint32_t e1 = A(c, 2), e2 = A(c, 3);
    Envelope& e = v->env;
    bool aexp = e1 & 0x8000;
    e.curve[0] = aexp ? LinBent : LinInc;
    e.rate[0] = (int)std::min<int64_t>(spu_rate((e1 >> 8) & 0x7F, false, aexp), kEnvMax);
    e.curve[1] = ExpDec;
    e.rate[1] = (int)std::min<int64_t>(spu_rate(((e1 >> 4) & 0xF) << 2, true, true), kEnvMax);
    e.sustain_level = ((int64_t)(e1 & 0xF) + 1) * (kEnvMax / 16);
    bool sdec = e2 & 0x4000, sexp = e2 & 0x8000;
    e.curve[2] = sdec ? (sexp ? ExpDec : LinDec) : (sexp ? LinBent : LinInc);
    e.rate[2] = (int)std::min<int64_t>(spu_rate((e2 >> 6) & 0x7F, sdec, sexp), kEnvMax);
    bool rexp = e2 & 0x20;
    e.curve[3] = rexp ? ExpDec : LinDec;
    e.rate[3] = (int)std::min<int64_t>(spu_rate((e2 & 0x1F) << 2, true, rexp), kEnvMax);
    RET(c, 0);
}
static void __sceSasSetKeyOn(PspCtx* c) {
    Voice* v = voice(c); if (!v) return RET(c, ERR_SAS_INVALID_VOICE);
    static int logged = 0;
    if (logged < 12) {
        logged++;
        const Envelope& e = v->env;
        LOGD("sas", "keyon v%u pitch=%04X vol=%d/%d adsr=%X/%X/%X/%X curvas=%d/%d/%d/%d SL=%llX vag=%08X+%u loop=%d",
             A(c, 1), v->pitch, v->vol_l, v->vol_r, e.rate[0], e.rate[1], e.rate[2], e.rate[3],
             e.curve[0], e.curve[1], e.curve[2], e.curve[3], (unsigned long long)e.sustain_level, v->vag.addr, v->vag.size, v->vag.loop);
    }
    if (v->paused) return RET(c, ERR_SAS_VOICE_PAUSED);
    v->key_on();
    RET(c, 0);
}
static void __sceSasSetKeyOff(PspCtx* c) {
    Voice* v = voice(c); if (!v) return RET(c, ERR_SAS_INVALID_VOICE);
    if (v->paused) return RET(c, ERR_SAS_VOICE_PAUSED);
    v->env.key_off();
    RET(c, 0);
}
static void __sceSasSetPause(PspCtx* c) {
    uint32_t mask = A(c, 1); bool p = A(c, 2) != 0;
    for (int i = 0; i < kVoices; i++) if (mask & (1u << i)) g.v[i].paused = p;
    RET(c, 0);
}
static void __sceSasGetPauseFlag(PspCtx* c) {
    uint32_t m = 0;
    for (int i = 0; i < kVoices; i++) if (g.v[i].paused) m |= 1u << i;
    RET(c, m);
}
static void __sceSasGetEndFlag(PspCtx* c) {
    uint32_t m = 0;
    for (int i = 0; i < kVoices; i++) if (g.v[i].ended()) m |= 1u << i;
    RET(c, m);
}
static void __sceSasGetEnvelopeHeight(PspCtx* c) {
    Voice* v = voice(c); if (!v) return RET(c, ERR_SAS_INVALID_VOICE);
    RET(c, (uint32_t)v->env.h);
}
static void __sceSasGetAllEnvelopeHeights(PspCtx* c) {
    for (int i = 0; i < kVoices; i++) w32(A(c, 1) + 4 * i, (uint32_t)g.v[i].env.h);
    RET(c, 0);
}
static void __sceSasGetGrain(PspCtx* c) { RET(c, g.grain); }
static void __sceSasSetGrain(PspCtx* c) {
    uint32_t gr = A(c, 1);
    if (gr < 0x40 || gr > 0x800 || (gr & 0x1F)) return RET(c, ERR_SAS_INVALID_GRAIN);
    g.grain = gr; RET(c, 0);
}
static void __sceSasGetOutputmode(PspCtx* c) { RET(c, g.outmode); }
static void __sceSasSetOutputmode(PspCtx* c) { if (A(c, 1) > 1) return RET(c, ERR_SAS_INVALID_OUTMODE); g.outmode = A(c, 1); RET(c, 0); }
// Reverb: se guardan los parámetros; el efecto todavía no se aplica.
static void __sceSasRevType(PspCtx* c) { g.rev_type = (int)A(c, 1); RET(c, 0); }
static void __sceSasRevParam(PspCtx* c) { g.rev_delay = (int)A(c, 1); g.rev_fb = (int)A(c, 2); RET(c, 0); }
static void __sceSasRevEVOL(PspCtx* c) { g.rev_vol_l = (int)A(c, 1); g.rev_vol_r = (int)A(c, 2); RET(c, 0); }
static void __sceSasRevVON(PspCtx* c) { g.rev_von = A(c, 1) | (A(c, 2) << 1); RET(c, 0); }

void register_sas_handlers() {
#define R(fn) k::hle_register(#fn, fn)
    R(__sceSasInit); R(__sceSasCore); R(__sceSasCoreWithMix); R(__sceSasSetVoice); R(__sceSasSetVoicePCM);
    R(__sceSasSetNoise); R(__sceSasSetPitch); R(__sceSasSetVolume); R(__sceSasSetADSR); R(__sceSasSetADSRmode);
    R(__sceSasSetSL); R(__sceSasSetSimpleADSR); R(__sceSasSetKeyOn); R(__sceSasSetKeyOff); R(__sceSasSetPause);
    R(__sceSasGetPauseFlag); R(__sceSasGetEndFlag); R(__sceSasGetEnvelopeHeight); R(__sceSasGetAllEnvelopeHeights);
    R(__sceSasGetGrain); R(__sceSasSetGrain); R(__sceSasGetOutputmode); R(__sceSasSetOutputmode);
    R(__sceSasRevType); R(__sceSasRevParam); R(__sceSasRevEVOL); R(__sceSasRevVON);
#undef R
}

} // namespace rt
