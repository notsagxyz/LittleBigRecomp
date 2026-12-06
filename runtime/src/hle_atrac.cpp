// sceAtrac3plus: reproducción de ATRAC3 / ATRAC3+ (la música de LBP es ATRAC3+ por streaming).
// El decodificador de audio es el de FFmpeg (libavcodec, LGPL 2.1, solo atrac3/atrac3p); el
// resto (contenedor RIFF, streaming, bucles, la API de la PSP) es propio.
//
// Modelo de streaming: el juego reserva un buffer (LBP: 128 KB) y lo va rellenando con el archivo
// cuando la biblioteca se lo pide (GetStreamDataInfo -> lee del archivo -> AddStreamData). Acá cada
// byte que el juego entrega se copia a una imagen propia del archivo completo, así que decodificar
// y volver al inicio del bucle no dependen de cómo el juego reutiliza su buffer circular. Cuando ya
// llegó el archivo entero, se le informa "todo cargado" (-1 frames restantes) y deja de alimentar.
#include "kernel.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/channel_layout.h>
}

namespace rt {
using namespace k;

namespace {

constexpr uint32_t ERR_API_FAIL          = 0x80630002;
constexpr uint32_t ERR_NO_ATRACID        = 0x80630003;
constexpr uint32_t ERR_BAD_ATRACID       = 0x80630005;
constexpr uint32_t ERR_UNKNOWN_FORMAT    = 0x80630006;
constexpr uint32_t ERR_NO_DATA           = 0x80630010;
constexpr uint32_t ERR_SIZE_TOO_SMALL    = 0x80630011;
constexpr uint32_t ERR_BAD_SAMPLE        = 0x80630015;
constexpr uint32_t ERR_ADD_DATA_TOO_BIG  = 0x80630018;
constexpr uint32_t ERR_NO_LOOP_INFO      = 0x80630021;
constexpr uint32_t ERR_SECOND_BUFFER_NOT_NEEDED = 0x80630022;
constexpr uint32_t ERR_BUFFER_IS_EMPTY   = 0x80630023;
constexpr uint32_t ERR_ALL_DATA_DECODED  = 0x80630024;
constexpr uint32_t ERR_AA3_INVALID_DATA  = 0x80631003;

constexpr int kMaxIds = 6;

struct Atrac {
    bool used = false;
    bool plus = true;               // ATRAC3+ (o ATRAC3)
    int channels = 2, rate = 44100, frame_bytes = 0, spf = 2048;
    std::vector<uint8_t> extradata;
    // archivo
    uint32_t file_size = 0, data_off = 0, data_size = 0;
    int64_t total = 0, offset = 0;  // muestras totales y retardo inicial (bloque fact)
    int loop_start = -1, loop_end = -1;
    int loop_num = 0;
    std::vector<uint8_t> img, have; // imagen del archivo y qué bytes ya llegaron
    // buffer del juego
    uint32_t buf = 0, buf_size = 0, recv = 0, write_off = 0, last_writable = 0;
    uint32_t reset_pos = 0;
    // reproducción
    int64_t cur = 0;                // próxima muestra de salida
    bool finished = false;
    AVCodecContext* ctx = nullptr;
    int decoded = -1;               // frame que está en pcm
    std::vector<int16_t> pcm;

    bool all_loaded() const { return recv >= file_size; }
    int64_t end_sample() const { return total - 1; }
    bool looping() const { return loop_start >= 0 && loop_num != 0; }
    int64_t limit() const { return looping() ? loop_end : end_sample(); }
    uint32_t frame_pos(int f) const { return data_off + (uint32_t)f * frame_bytes; }
    int frame_of(int64_t sample) const { return (int)((sample + offset) / spf); }
    int frames() const { return (int)(data_size / frame_bytes); }
    bool frame_ready(int f) const {
        if (f < 0 || f >= frames()) return false;
        uint32_t p = frame_pos(f);
        return have[p] && have[p + frame_bytes - 1];
    }
};
std::array<Atrac, kMaxIds> g_at;
std::vector<uint8_t> g_pkt;

Atrac* get(PspCtx* c) {
    uint32_t id = A(c, 0);
    if (id >= kMaxIds) return nullptr;
    return g_at[id].used ? &g_at[id] : nullptr;
}

uint32_t rd32(const uint8_t* p) { uint32_t v; memcpy(&v, p, 4); return v; }
uint16_t rd16(const uint8_t* p) { uint16_t v; memcpy(&v, p, 2); return v; }

// Lee la cabecera RIFF/WAVE que está al principio del buffer.
uint32_t parse_riff(Atrac& a, const uint8_t* p, uint32_t n) {
    if (n < 12 || memcmp(p, "RIFF", 4) || memcmp(p + 8, "WAVE", 4)) return ERR_UNKNOWN_FORMAT;
    a.file_size = rd32(p + 4) + 8;
    bool fmt = false;
    for (uint32_t o = 12; o + 8 <= n;) {
        uint32_t sz = rd32(p + o + 4);
        const uint8_t* d = p + o + 8;
        if (!memcmp(p + o, "fmt ", 4) && o + 8 + 16 <= n) {
            uint16_t tag = rd16(d);
            a.channels = rd16(d + 2); a.rate = (int)rd32(d + 4); a.frame_bytes = rd16(d + 12);
            static const uint8_t at3p_guid[16] = {0xBF, 0xAA, 0x23, 0xE9, 0x58, 0xCB, 0x71, 0x44, 0xA1, 0x19, 0xFF, 0xFA, 0x01, 0xE4, 0xCE, 0x62};
            if (tag == 0xFFFE && sz >= 40 && !memcmp(d + 24, at3p_guid, 16)) a.plus = true;
            else if (tag == 0x270) { a.plus = false; if (sz >= 32) a.extradata.assign(d + 18, d + 32); }
            else return ERR_UNKNOWN_FORMAT;
            fmt = true;
        } else if (!memcmp(p + o, "fact", 4) && sz >= 4) {
            a.total = rd32(d);
            if (sz >= 8) a.offset = rd32(d + 4);
        } else if (!memcmp(p + o, "smpl", 4) && sz >= 36) {
            if (rd32(d + 28) > 0 && sz >= 60) { a.loop_start = (int)rd32(d + 36 + 8); a.loop_end = (int)rd32(d + 36 + 12); }
        } else if (!memcmp(p + o, "data", 4)) {
            a.data_off = o + 8; a.data_size = sz;
            break;
        }
        o += 8 + ((sz + 1) & ~1u);
    }
    if (!fmt || !a.data_off || a.frame_bytes <= 0) return ERR_UNKNOWN_FORMAT;
    a.spf = a.plus ? 2048 : 1024;
    a.data_size = std::min(a.data_size, a.file_size - a.data_off);
    if (a.total <= 0) a.total = (int64_t)a.frames() * a.spf - a.offset;
    // Los puntos de bucle del bloque smpl cuentan el retardo inicial: pasarlos a muestras de salida.
    if (a.loop_start >= 0) {
        a.loop_start = (int)std::max<int64_t>(0, a.loop_start - a.offset);
        a.loop_end = (int)std::min<int64_t>(a.total - 1, a.loop_end - a.offset);
        if (a.loop_end <= a.loop_start) a.loop_start = a.loop_end = -1;
    }
    return 0;
}

bool open_codec(Atrac& a) {
    const AVCodec* codec = avcodec_find_decoder(a.plus ? AV_CODEC_ID_ATRAC3P : AV_CODEC_ID_ATRAC3);
    if (!codec) return false;
    a.ctx = avcodec_alloc_context3(codec);
    a.ctx->sample_rate = a.rate;
    av_channel_layout_default(&a.ctx->ch_layout, a.channels);
    a.ctx->block_align = a.frame_bytes;
    if (!a.extradata.empty()) {
        a.ctx->extradata = (uint8_t*)av_mallocz(a.extradata.size() + AV_INPUT_BUFFER_PADDING_SIZE);
        memcpy(a.ctx->extradata, a.extradata.data(), a.extradata.size());
        a.ctx->extradata_size = (int)a.extradata.size();
    }
    if (avcodec_open2(a.ctx, codec, nullptr) < 0) { avcodec_free_context(&a.ctx); return false; }
    return true;
}

void release(Atrac& a) {
    if (a.ctx) avcodec_free_context(&a.ctx);
    a = Atrac{};
}

// Copia n bytes del buffer del juego (desde src) a la imagen, a partir de la posición pos del archivo.
void receive(Atrac& a, uint32_t src, uint32_t pos, uint32_t n) {
    if (pos >= a.file_size) return;
    n = std::min(n, a.file_size - pos);
    memcpy(a.img.data() + pos, ptr(src), n);
    memset(a.have.data() + pos, 1, n);
}

// Decodifica el frame f en a.pcm (intercalado, 16 bits). Falso si faltan datos o el códec falla.
bool decode_frame(Atrac& a, int f) {
    auto run = [&](int fr, bool keep) {
        g_pkt.assign(a.frame_bytes + AV_INPUT_BUFFER_PADDING_SIZE, 0);
        memcpy(g_pkt.data(), a.img.data() + a.frame_pos(fr), a.frame_bytes);
        AVPacket* pkt = av_packet_alloc();
        pkt->data = g_pkt.data(); pkt->size = a.frame_bytes;
        int r = avcodec_send_packet(a.ctx, pkt);
        av_packet_free(&pkt);
        AVFrame* frame = av_frame_alloc();
        bool got = r >= 0 && avcodec_receive_frame(a.ctx, frame) >= 0;
        if (got && keep) {
            int ch = a.channels, n = frame->nb_samples;
            a.pcm.assign((size_t)a.spf * ch, 0);
            n = std::min(n, a.spf);
            for (int c = 0; c < ch; c++) {
                const float* s = (const float*)frame->extended_data[std::min(c, frame->ch_layout.nb_channels - 1)];
                for (int i = 0; i < n; i++)
                    a.pcm[(size_t)i * ch + c] = (int16_t)std::clamp((int)std::lrint(s[i] * 32768.0f), -32768, 32767);
            }
        }
        av_frame_free(&frame);
        return got || !keep;
    };
    if (!a.frame_ready(f)) return false;
    if (a.decoded != f - 1) {
        // salto (inicio, bucle o reposicionamiento): reiniciar el códec y cebar con el frame anterior
        avcodec_flush_buffers(a.ctx);
        if (f > 0 && a.frame_ready(f - 1)) run(f - 1, false);
    }
    if (!run(f, true)) { a.pcm.assign((size_t)a.spf * a.channels, 0); }
    a.decoded = f;
    return true;
}

int remain_frames(const Atrac& a) {
    if (a.all_loaded()) return -1;
    uint32_t consumed = a.frame_pos(std::max(0, a.frame_of(a.cur)));
    return a.recv > consumed ? (int)((a.recv - consumed) / a.frame_bytes) : 0;
}

uint32_t next_samples(const Atrac& a) {
    if (a.finished) return 0;
    int64_t raw = a.cur + a.offset;
    int64_t in_frame = a.spf - raw % a.spf;
    return (uint32_t)std::max<int64_t>(0, std::min<int64_t>(in_frame, a.limit() - a.cur + 1));
}

uint32_t set_data(Atrac& a, uint32_t buf, uint32_t size) {
    const uint8_t* p = ptr(buf);
    if (uint32_t e = parse_riff(a, p, size)) return e;
    if (!open_codec(a)) return ERR_API_FAIL;
    a.img.assign(a.file_size, 0);
    a.have.assign(a.file_size, 0);
    a.buf = buf; a.buf_size = size;
    a.recv = std::min(size, a.file_size);
    receive(a, buf, 0, a.recv);
    a.write_off = a.all_loaded() ? 0 : a.recv % size;
    a.used = true;
    LOGI("atrac", "%s %d ch %d Hz, frame %d B, %lld muestras (retardo %lld), bucle %d-%d, archivo %u B, buffer %u B",
         a.plus ? "ATRAC3+" : "ATRAC3", a.channels, a.rate, a.frame_bytes, (long long)a.total, (long long)a.offset,
         a.loop_start, a.loop_end, a.file_size, size);
    return 0;
}

} // namespace

static void sceAtracSetDataAndGetID(PspCtx* c) {
    int id = -1;
    for (int i = 0; i < kMaxIds; i++) if (!g_at[i].used) { id = i; break; }
    if (id < 0) return RET(c, ERR_NO_ATRACID);
    if (A(c, 1) < 0x100) return RET(c, ERR_SIZE_TOO_SMALL);
    uint32_t e = set_data(g_at[id], A(c, 0), A(c, 1));
    if (e) { release(g_at[id]); LOGW("atrac", "SetData falló: %08X", e); return RET(c, e); }
    RET(c, (uint32_t)id);
}
static void sceAtracSetAA3DataAndGetID(PspCtx* c) {
    LOGW("atrac", "contenedor AA3/OMA todavía no soportado");
    RET(c, ERR_AA3_INVALID_DATA);
}
static void sceAtracReleaseAtracID(PspCtx* c) {
    Atrac* a = get(c); if (!a) return RET(c, ERR_BAD_ATRACID);
    release(*a);
    RET(c, 0);
}

static void sceAtracDecodeData(PspCtx* c) {
    Atrac* a = get(c); if (!a) return RET(c, ERR_BAD_ATRACID);
    uint32_t out = A(c, 1), p_samples = A(c, 2), p_finish = A(c, 3), p_remain = A(c, 4);
    auto put = [&](uint32_t n, uint32_t fin) {
        if (p_samples) w32(p_samples, n);
        if (p_finish) w32(p_finish, fin);
        if (p_remain) w32(p_remain, (uint32_t)remain_frames(*a));
    };
    if (a->finished) { put(0, 1); return RET(c, ERR_ALL_DATA_DECODED); }
    int f = a->frame_of(a->cur);
    if (f != a->decoded && !decode_frame(*a, f)) { put(0, 0); return RET(c, ERR_BUFFER_IS_EMPTY); }
    uint32_t n = next_samples(*a);
    int64_t i0 = (a->cur + a->offset) - (int64_t)f * a->spf;
    if (out && n) memcpy(ptr(out), a->pcm.data() + i0 * a->channels, (size_t)n * a->channels * 2);
    a->cur += n;
    if (a->cur > a->limit()) {
        if (a->looping()) { a->cur = a->loop_start; if (a->loop_num > 0) a->loop_num--; LOGD("atrac", "vuelta al inicio del bucle (%d)", a->loop_start); }
        else a->finished = true;
    }
    LOGD("atrac", "decode cur=%lld n=%u fin=%d remain=%d", (long long)a->cur, n, a->finished, remain_frames(*a));
    put(n, a->finished ? 1 : 0);
    RET(c, 0);
}

static void sceAtracGetRemainFrame(PspCtx* c) {
    Atrac* a = get(c); if (!a) return RET(c, ERR_BAD_ATRACID);
    if (A(c, 1)) w32(A(c, 1), (uint32_t)remain_frames(*a));
    RET(c, 0);
}
static void sceAtracGetNextSample(PspCtx* c) {
    Atrac* a = get(c); if (!a) return RET(c, ERR_BAD_ATRACID);
    if (A(c, 1)) w32(A(c, 1), next_samples(*a));
    RET(c, 0);
}
static void sceAtracGetSoundSample(PspCtx* c) {
    Atrac* a = get(c); if (!a) return RET(c, ERR_BAD_ATRACID);
    if (A(c, 1)) w32(A(c, 1), (uint32_t)a->end_sample());
    if (A(c, 2)) w32(A(c, 2), (uint32_t)a->loop_start);
    if (A(c, 3)) w32(A(c, 3), (uint32_t)a->loop_end);
    RET(c, 0);
}
static void sceAtracSetLoopNum(PspCtx* c) {
    Atrac* a = get(c); if (!a) return RET(c, ERR_BAD_ATRACID);
    if (a->loop_start < 0) return RET(c, ERR_NO_LOOP_INFO);
    a->loop_num = (int)A(c, 1);
    RET(c, 0);
}
static void sceAtracGetLoopStatus(PspCtx* c) {
    Atrac* a = get(c); if (!a) return RET(c, ERR_BAD_ATRACID);
    if (A(c, 1)) w32(A(c, 1), (uint32_t)a->loop_num);
    if (A(c, 2)) w32(A(c, 2), a->loop_start >= 0 ? 1 : 0);
    RET(c, 0);
}

// Dónde debe escribir el juego el próximo trozo del archivo.
static void sceAtracGetStreamDataInfo(PspCtx* c) {
    Atrac* a = get(c); if (!a) return RET(c, ERR_BAD_ATRACID);
    uint32_t writable = 0;
    if (!a->all_loaded()) {
        uint32_t consumed = a->frame_pos(std::max(0, a->frame_of(a->cur)));
        uint32_t used = a->recv > consumed ? a->recv - consumed : 0;
        uint32_t free = used < a->buf_size ? a->buf_size - used : 0;
        writable = std::min({free, a->buf_size - a->write_off, a->file_size - a->recv});
    }
    a->last_writable = writable;
    LOGD("atrac", "streaminfo ptr=%08X writable=%u pos=%u", a->buf + a->write_off, writable, a->recv);
    if (A(c, 1)) w32(A(c, 1), a->buf + a->write_off);
    if (A(c, 2)) w32(A(c, 2), writable);
    if (A(c, 3)) w32(A(c, 3), a->recv);
    RET(c, 0);
}
static void sceAtracAddStreamData(PspCtx* c) {
    Atrac* a = get(c); if (!a) return RET(c, ERR_BAD_ATRACID);
    uint32_t n = A(c, 1);
    if (n > a->last_writable) return RET(c, ERR_ADD_DATA_TOO_BIG);
    receive(*a, a->buf + a->write_off, a->recv, n);
    a->recv += n; a->last_writable -= n;
    a->write_off = (a->write_off + n) % a->buf_size;
    RET(c, 0);
}
static void sceAtracGetSecondBufferInfo(PspCtx* c) {
    Atrac* a = get(c); if (!a) return RET(c, ERR_BAD_ATRACID);
    if (A(c, 1)) w32(A(c, 1), 0);
    if (A(c, 2)) w32(A(c, 2), 0);
    RET(c, ERR_SECOND_BUFFER_NOT_NEEDED);   // la imagen propia hace innecesario el segundo buffer
}

// Reposicionamiento: el juego escribe el archivo desde el frame anterior al pedido (para cebar el códec).
static void sceAtracGetBufferInfoForResetting(PspCtx* c) {
    Atrac* a = get(c); if (!a) return RET(c, ERR_BAD_ATRACID);
    int64_t sample = (int32_t)A(c, 1);
    uint32_t info = A(c, 2);
    if (sample < 0 || sample > a->end_sample()) return RET(c, ERR_BAD_SAMPLE);
    int f = std::max(0, a->frame_of(sample) - 1);
    a->reset_pos = a->frame_pos(f);
    uint32_t writable = a->all_loaded() ? 0 : std::min(a->buf_size, a->file_size - a->reset_pos);
    w32(info + 0, a->buf); w32(info + 4, writable);
    w32(info + 8, std::min<uint32_t>(writable, (uint32_t)a->frame_bytes * 2)); w32(info + 12, a->reset_pos);
    for (int i = 16; i < 32; i += 4) w32(info + i, 0);
    RET(c, 0);
}
static void sceAtracResetPlayPosition(PspCtx* c) {
    Atrac* a = get(c); if (!a) return RET(c, ERR_BAD_ATRACID);
    int64_t sample = (int32_t)A(c, 1);
    uint32_t n1 = A(c, 2);
    if (sample < 0 || sample > a->end_sample()) return RET(c, ERR_BAD_SAMPLE);
    if (!a->all_loaded() && n1) {
        receive(*a, a->buf, a->reset_pos, n1);
        a->recv = a->reset_pos + n1;
        a->write_off = n1 % a->buf_size;
    }
    a->cur = sample; a->finished = false; a->decoded = -1;
    RET(c, 0);
}
static void sceAtracGetInternalErrorInfo(PspCtx* c) {
    Atrac* a = get(c); if (!a) return RET(c, ERR_BAD_ATRACID);
    if (A(c, 1)) w32(A(c, 1), 0);
    RET(c, 0);
}

void register_atrac_handlers() {
#define R(fn) k::hle_register(#fn, fn)
    R(sceAtracSetDataAndGetID); R(sceAtracSetAA3DataAndGetID); R(sceAtracReleaseAtracID); R(sceAtracDecodeData);
    R(sceAtracGetRemainFrame); R(sceAtracGetNextSample); R(sceAtracGetStreamDataInfo); R(sceAtracAddStreamData);
    R(sceAtracGetSecondBufferInfo); R(sceAtracGetBufferInfoForResetting); R(sceAtracResetPlayPosition);
    R(sceAtracGetSoundSample); R(sceAtracSetLoopNum); R(sceAtracGetLoopStatus); R(sceAtracGetInternalErrorInfo);
#undef R
}

} // namespace rt
