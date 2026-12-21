// sceAudio: los 8 canales normales y el canal Output2 (el que usa el audio de los videos Bink).
// Cada canal es un stream del anfitrión (audio_out.h). Ritmo igual al hardware: un envío bloqueante
// espera mientras haya más de un buffer pendiente. Lo pendiente se mide con la cola real del
// dispositivo; sin dispositivo (mute), con el reloj.
#include "kernel.h"
#include "audio_out.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

namespace rt {
using namespace k;

constexpr uint32_t ERR_AUDIO_CH_NOT_INIT = 0x80260001;
constexpr uint32_t ERR_AUDIO_CH_BUSY     = 0x80260002;
constexpr uint32_t ERR_AUDIO_INVALID_CH  = 0x80260003;
constexpr uint32_t ERR_AUDIO_NO_CH       = 0x80260008;

struct Chan {
    bool reserved = false;
    uint32_t samples = 0, fmt = 0;   // fmt 0x10 = mono
    int rate = 44100;
    int stream = -1;
    uint64_t busy_until = 0;         // sin dispositivo: cuándo termina lo encolado
    int vol_l = 0x8000, vol_r = 0x8000;
    uint64_t submitted = 0, underruns = 0;
    uint64_t t_open = 0, last_out = 0, max_gap = 0;   // diagnóstico (Output2)
};
static std::array<Chan, 8> g_ch;
static Chan g_out2;
static std::vector<int16_t> g_tmp;

static uint64_t dur_us(const Chan& ch, uint32_t frames) { return (uint64_t)frames * 1000000ull / ch.rate; }

// Colchón del anfitrión: además de lo que el juego cree encolado, se mantienen ~46 ms en la cola
// del dispositivo para absorber los tirones del planificador del sistema operativo. El juego no
// lo ve (se descuenta de lo pendiente), así que el ritmo y la latencia que percibe son los del hardware.
constexpr uint32_t kCushionFrames = 2048;

// Microsegundos de audio encolados que todavía no sonaron (según el juego).
static uint64_t pending_us(const Chan& ch, uint64_t now) {
    if (audio::active() && ch.stream >= 0 && speed() == 1) {
        uint32_t q = audio::queued(ch.stream);
        return dur_us(ch, q > kCushionFrames ? q - kCushionFrames : 0);
    }
    return ch.busy_until > now ? ch.busy_until - now : 0;
}
// El hardware acepta un buffer mientras reproduce otro.
static bool has_room(const Chan& ch, uint64_t now) { return pending_us(ch, now) <= dur_us(ch, ch.samples); }

static void open_stream(Chan& ch, const char* name) {
    if (ch.stream < 0) ch.stream = audio::open(ch.rate, name);
}
static void close_stream(Chan& ch) {
    if (ch.stream >= 0) audio::close(ch.stream);
    ch.stream = -1;
}

// Copia el buffer de la PSP (mono o estéreo) aplicando el volumen (0x8000 = 1.0) y lo envía.
static void submit(Chan& ch, uint32_t buf, int vl, int vr) {
    uint64_t now = now_us();
    ch.busy_until = std::max(now, ch.busy_until) + dur_us(ch, ch.samples);
    if (!buf || ch.stream < 0 || speed() > 1) return;   // avance rápido: sin sonido
    // Diagnóstico: la cola del dispositivo se vació antes de este envío (corte audible).
    if (audio::active() && ch.submitted++ > 16 && audio::queued(ch.stream) == 0 && ch.underruns++ < 20)
        LOGI("audio", "corte en stream %d (envío %llu)", ch.stream, (unsigned long long)ch.submitted);
    g_tmp.resize(ch.samples * 2);
    const int16_t* src = (const int16_t*)ptr(buf);
    bool mono = ch.fmt == 0x10;
    for (uint32_t i = 0; i < ch.samples; i++) {
        int l = mono ? src[i] : src[2 * i], r = mono ? src[i] : src[2 * i + 1];
        g_tmp[2 * i]     = (int16_t)std::clamp((l * vl) >> 15, -32768, 32767);
        g_tmp[2 * i + 1] = (int16_t)std::clamp((r * vr) >> 15, -32768, 32767);
    }
    audio::push(ch.stream, g_tmp.data(), ch.samples);
}

static void output_blocking(Chan& ch, uint32_t buf, int vl, int vr) {
    for (;;) {
        uint64_t now = now_us();
        if (has_room(ch, now)) break;
        block_for_us(WaitKind::Audio, pending_us(ch, now) - dur_us(ch, ch.samples), false);
    }
    submit(ch, buf, vl, vr);
}

static void sceAudioChReserve(PspCtx* c) {
    int ch = (int)A(c, 0);
    uint32_t samples = A(c, 1), fmt = A(c, 2);
    if (ch < 0) { for (int i = 7; i >= 0; i--) if (!g_ch[i].reserved) { ch = i; break; } if (ch < 0) return RET(c, ERR_AUDIO_NO_CH); }
    if (ch > 7) return RET(c, ERR_AUDIO_INVALID_CH);
    if (g_ch[ch].reserved) return RET(c, ERR_AUDIO_NO_CH);
    Chan& k = g_ch[ch];
    k = Chan{};
    k.reserved = true; k.samples = samples; k.fmt = fmt;
    open_stream(k, ("ch" + std::to_string(ch)).c_str());
    LOGI("audio", "canal %d: %u muestras, %s", ch, samples, fmt == 0x10 ? "mono" : "estéreo");
    RET(c, (uint32_t)ch);
}
static void sceAudioChRelease(PspCtx* c) {
    if (A(c, 0) >= 8) return RET(c, ERR_AUDIO_INVALID_CH);
    if (!g_ch[A(c, 0)].reserved) return RET(c, ERR_AUDIO_CH_NOT_INIT);
    close_stream(g_ch[A(c, 0)]);
    g_ch[A(c, 0)].reserved = false;
    RET(c, 0);
}
static void sceAudioSetChannelDataLen(PspCtx* c) { if (A(c, 0) >= 8) return RET(c, ERR_AUDIO_INVALID_CH); g_ch[A(c, 0)].samples = A(c, 1); RET(c, 0); }
static void sceAudioChangeChannelConfig(PspCtx* c) { if (A(c, 0) >= 8) return RET(c, ERR_AUDIO_INVALID_CH); g_ch[A(c, 0)].fmt = A(c, 1); RET(c, 0); }
static void sceAudioChangeChannelVolume(PspCtx* c) {
    if (A(c, 0) >= 8) return RET(c, ERR_AUDIO_INVALID_CH);
    g_ch[A(c, 0)].vol_l = (int)A(c, 1); g_ch[A(c, 0)].vol_r = (int)A(c, 2);
    RET(c, 0);
}
static void sceAudioOutputBlocking(PspCtx* c) {
    if (A(c, 0) >= 8) return RET(c, ERR_AUDIO_INVALID_CH);
    Chan& ch = g_ch[A(c, 0)];
    if (!ch.reserved) return RET(c, ERR_AUDIO_CH_NOT_INIT);
    output_blocking(ch, A(c, 2), (int)A(c, 1), (int)A(c, 1));
    RET(c, ch.samples);
}
static void sceAudioOutputPannedBlocking(PspCtx* c) {
    if (A(c, 0) >= 8) return RET(c, ERR_AUDIO_INVALID_CH);
    Chan& ch = g_ch[A(c, 0)];
    if (!ch.reserved) return RET(c, ERR_AUDIO_CH_NOT_INIT);
    output_blocking(ch, A(c, 3), (int)A(c, 1), (int)A(c, 2));
    RET(c, ch.samples);
}
static void sceAudioOutputPanned(PspCtx* c) {
    if (A(c, 0) >= 8) return RET(c, ERR_AUDIO_INVALID_CH);
    Chan& ch = g_ch[A(c, 0)];
    if (!ch.reserved) return RET(c, ERR_AUDIO_CH_NOT_INIT);
    if (!has_room(ch, now_us())) return RET(c, ERR_AUDIO_CH_BUSY);
    submit(ch, A(c, 3), (int)A(c, 1), (int)A(c, 2));
    RET(c, ch.samples);
}
static void sceAudioGetChannelRestLength(PspCtx* c) {
    if (A(c, 0) >= 8) return RET(c, ERR_AUDIO_INVALID_CH);
    const Chan& ch = g_ch[A(c, 0)];
    RET(c, (uint32_t)(pending_us(ch, now_us()) * ch.rate / 1000000));
}

bool audio_out2_reserved() { return g_out2.reserved; }
static uint32_t g_out2_gen = 0;   // sube con cada reserva de Output2 (un video nuevo)
uint32_t audio_out2_generation() { return g_out2_gen; }
// Microsegundos de audio del video que ya sonaron (enviados menos lo pendiente); -1 si todavía no hay.
int64_t audio_out2_played_us() {
    if (!g_out2.reserved || !g_out2.submitted) return -1;
    uint64_t sent = g_out2.submitted * (uint64_t)g_out2.samples * 1000000ull / g_out2.rate;
    uint64_t pend = pending_us(g_out2, now_us());
    return sent > pend ? (int64_t)(sent - pend) : 0;
}
// Diagnóstico: si el audio del video lleva más de 300 ms sin envíos, muestra en qué espera cada hilo (una vez por hueco).
// Diagnóstico LBP_FIND_COUNTER: busca en la RAM contadores que suben uno por cuadro mientras suena
// un video (foto al empezar, comparación al liberar el canal).
static const bool g_find_counter = getenv("LBP_FIND_COUNTER") != nullptr;
static std::vector<uint32_t> g_snap;
static uint32_t g_snap_flips = 0, g_flip_count = 0, g_video_frames = 0, g_video_addr = 0;
static void counter_snapshot() {
    g_snap.resize((0x0A000000 - 0x08800000) / 4);
    memcpy(g_snap.data(), ptr(0x08800000), g_snap.size() * 4);
    g_snap_flips = g_flip_count; g_video_frames = 0; g_video_addr = 0;
}
static void counter_compare() {
    uint32_t d = g_flip_count - g_snap_flips;
    LOGI("contador", "video en %08X de %u cuadros; %u cuadros del juego desde el inicio", g_video_addr, g_video_frames, d);
    int n = 0;
    for (size_t i = 0; i < g_snap.size() && n < 40; i++) {
        uint32_t o = g_snap[i], v = r32(0x08800000 + (uint32_t)i * 4);
        int32_t inc = (int32_t)(v - o);
        bool near_frames = inc > 0 && (uint32_t)std::abs(inc - (int)d) <= 3;
        bool half = inc > 0 && (uint32_t)std::abs(inc - (int)d / 2) <= 3;
        if (near_frames || (half && g_video_frames && (v + 4 >= g_video_frames / 2 && v <= g_video_frames + 4))) {
            float fo, fv; memcpy(&fo, &o, 4); memcpy(&fv, &v, 4);
            LOGI("contador", "%08X: %u -> %u (+%d)%s", 0x08800000 + (uint32_t)i * 4, o, v, inc, near_frames ? "  = cuadros del juego" : "");
            n++;
        }
    }
    // valores en punto flotante que avanzaron como tiempo de juego (segundos) o como cuadros
    for (size_t i = 0; i < g_snap.size() && n < 80; i++) {
        uint32_t o = g_snap[i], v = r32(0x08800000 + (uint32_t)i * 4);
        float fo, fv; memcpy(&fo, &o, 4); memcpy(&fv, &v, 4);
        if (!(fv == fv) || !(fo == fo) || fv - fo <= 0) continue;
        float df = fv - fo;
        if (std::fabs(df - (float)d) < 2.0f || std::fabs(df - (float)d / 60.0f) < 0.05f || std::fabs(df - (float)d / 30.0f) < 0.05f) {
            LOGI("contador", "%08X: float %.4f -> %.4f (+%.4f)", 0x08800000 + (uint32_t)i * 4, fo, fv, df);
            n++;
        }
    }
}

void audio_out2_check() {
    audio::pump();
    g_flip_count++;
    if (g_find_counter && g_out2.reserved && !g_video_frames)
        if (uint32_t v = find_video()) { g_video_addr = v; g_video_frames = r32(v + 8); }
    static const bool watch = getenv("LBP_WATCH_VIDEO") != nullptr; static bool watching = false;
    if (watch && !watching && g_out2.reserved && g_out2.submitted > 8) if (uint32_t v = find_video()) { watching = true; video_watch_start(v); }
    static uint64_t dumped_for = 0;
    if (!g_out2.reserved || !g_out2.last_out || dumped_for == g_out2.last_out) return;
    if (now_us() - g_out2.last_out < 300000) return;
    dumped_for = g_out2.last_out;
    LOGI("audio", "Output2 sin envíos hace %.0f ms:", (now_us() - g_out2.last_out) / 1e3);
    k::dump_threads();
}

static void sceAudioOutput2Reserve(PspCtx* c) {
    if (g_out2.reserved) return RET(c, ERR_AUDIO_NO_CH);
    g_out2 = Chan{};
    g_out2.reserved = true; g_out2.samples = A(c, 0);
    open_stream(g_out2, "out2");
    g_out2.t_open = now_us();
    g_out2_gen++;
    LOGI("audio", "Output2 reservado (video Bink): %u muestras", g_out2.samples);
    if (g_find_counter) counter_snapshot();
    RET(c, 0);
}
static void sceAudioOutput2Release(PspCtx* c) {
    if (!g_out2.reserved) return RET(c, ERR_AUDIO_CH_NOT_INIT);
    // el hardware deja sonar lo encolado; el stream se cierra igual (quedan ~2 buffers)
    close_stream(g_out2);
    if (g_find_counter) counter_compare();
    LOGI("audio", "Output2 liberado: %llu envíos = %.2f s de audio en %.2f s; cortes %llu; hueco máx entre envíos %.0f ms",
         (unsigned long long)g_out2.submitted, g_out2.submitted * g_out2.samples / 44100.0, (now_us() - g_out2.t_open) / 1e6,
         (unsigned long long)g_out2.underruns, g_out2.max_gap / 1e3);
    g_out2.reserved = false;
    RET(c, 0);
}
static void sceAudioOutput2ChangeLength(PspCtx* c) { g_out2.samples = A(c, 0); RET(c, 0); }
static void sceAudioOutput2OutputBlocking(PspCtx* c) {
    if (!g_out2.reserved) return RET(c, ERR_AUDIO_CH_NOT_INIT);
    { uint64_t n = now_us(); if (g_out2.last_out) g_out2.max_gap = std::max(g_out2.max_gap, n - g_out2.last_out); g_out2.last_out = n; }
    output_blocking(g_out2, A(c, 1), (int)A(c, 0), (int)A(c, 0));
    RET(c, g_out2.samples);
}
static void sceAudioOutput2GetRestSample(PspCtx* c) {
    if (!g_out2.reserved) return RET(c, ERR_AUDIO_CH_NOT_INIT);
    RET(c, (uint32_t)(pending_us(g_out2, now_us()) * g_out2.rate / 1000000));
}

void register_atrac_handlers();
void register_sas_handlers();

void register_audio_handlers() {
#define R(fn) k::hle_register(#fn, fn)
    R(sceAudioChReserve); R(sceAudioChRelease); R(sceAudioSetChannelDataLen); R(sceAudioChangeChannelConfig);
    R(sceAudioChangeChannelVolume); R(sceAudioOutputBlocking); R(sceAudioOutputPannedBlocking); R(sceAudioOutputPanned);
    R(sceAudioGetChannelRestLength); R(sceAudioOutput2Reserve); R(sceAudioOutput2Release); R(sceAudioOutput2ChangeLength);
    R(sceAudioOutput2OutputBlocking); R(sceAudioOutput2GetRestSample);
#undef R
    register_sas_handlers();
    register_atrac_handlers();
}

} // namespace rt
