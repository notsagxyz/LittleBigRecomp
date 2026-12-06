// Salida de audio en PC con SDL3: un SDL_AudioStream por canal, todos atados al mismo
// dispositivo (SDL los mezcla y remuestrea). Opcionalmente vuelca cada stream a un WAV.
#include "audio_out.h"
#include "rt.h"
#include <SDL3/SDL.h>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace rt::audio {

namespace {
struct Stream {
    bool used = false;
    int rate = 44100;
    SDL_AudioStream* s = nullptr;
    FILE* wav = nullptr;
    uint32_t wav_bytes = 0;
    bool draining = false;   // cerrado por el juego: se destruye cuando termina de sonar lo encolado
};
SDL_AudioDeviceID g_dev = 0;
Stream g_st[16];
const bool g_dump = getenv("LBP_DUMP_AUDIO") != nullptr;

void wav_header(FILE* f, int rate, uint32_t bytes) {
    auto u32 = [&](uint32_t v) { fwrite(&v, 4, 1, f); };
    auto u16 = [&](uint16_t v) { fwrite(&v, 2, 1, f); };
    fseek(f, 0, SEEK_SET);
    fwrite("RIFF", 1, 4, f); u32(36 + bytes); fwrite("WAVEfmt ", 1, 8, f);
    u32(16); u16(1); u16(2); u32(rate); u32(rate * 4); u16(4); u16(16);
    fwrite("data", 1, 4, f); u32(bytes);
}
void wav_close(Stream& st) {
    if (!st.wav) return;
    wav_header(st.wav, st.rate, st.wav_bytes);
    fclose(st.wav);
    st.wav = nullptr;
}
}

bool init(bool mute) {
    if (mute) { LOGI("audio", "sin sonido (mute): el ritmo lo marca el reloj"); return false; }
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) { LOGW("audio", "SDL audio: %s", SDL_GetError()); return false; }
    SDL_AudioSpec spec{SDL_AUDIO_S16, 2, 44100};
    g_dev = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec);
    if (!g_dev) { LOGW("audio", "no hay dispositivo de audio: %s", SDL_GetError()); return false; }
    SDL_AudioSpec got{}; int frames = 0;
    SDL_GetAudioDeviceFormat(g_dev, &got, &frames);
    LOGI("audio", "dispositivo abierto: %d Hz, %d canales, buffer de %d cuadros", got.freq, got.channels, frames);
    return true;
}

void shutdown() {
    for (int i = 0; i < 16; i++) if (g_st[i].used) close(i);
    if (g_dev) { SDL_CloseAudioDevice(g_dev); g_dev = 0; }
}

bool active() { return g_dev != 0; }

int open(int rate, const char* name) {
    pump();
    for (int i = 0; i < 16; i++) {
        Stream& st = g_st[i];
        if (st.used) continue;
        st = Stream{};
        st.used = true; st.rate = rate;
        if (g_dev) {
            SDL_AudioSpec src{SDL_AUDIO_S16, 2, rate};
            st.s = SDL_CreateAudioStream(&src, nullptr);
            if (st.s && !SDL_BindAudioStream(g_dev, st.s)) { SDL_DestroyAudioStream(st.s); st.s = nullptr; }
            if (!st.s) LOGW("audio", "stream %s: %s", name, SDL_GetError());
        }
        if (g_dump) {
            std::string fn = std::string("audio_") + name + "_" + std::to_string(i) + ".wav";
            st.wav = fopen(fn.c_str(), "wb");
            if (st.wav) wav_header(st.wav, rate, 0);
        }
        return i;
    }
    return -1;
}

static void destroy(Stream& st) {
    if (st.s) SDL_DestroyAudioStream(st.s);  // también lo desata del dispositivo
    wav_close(st);
    st = Stream{};
}

// Destruye los streams cerrados que ya terminaron de sonar.
void pump() {
    for (Stream& st : g_st)
        if (st.used && st.draining && (!st.s || SDL_GetAudioStreamQueued(st.s) <= 0)) destroy(st);
}

// Como en el hardware, lo que ya estaba encolado termina de sonar (si no, se perdía el final de
// cada frase de los videos: el colchón más el último buffer, hasta ~0,14 s).
void close(int id) {
    if (id < 0 || id >= 16 || !g_st[id].used || g_st[id].draining) return;
    Stream& st = g_st[id];
    wav_close(st);
    if (st.s && SDL_GetAudioStreamQueued(st.s) > 0) { SDL_FlushAudioStream(st.s); st.draining = true; return; }
    destroy(st);
}

void push(int id, const int16_t* stereo, uint32_t frames) {
    if (id < 0 || id >= 16 || !g_st[id].used || !frames) return;
    Stream& st = g_st[id];
    if (st.s) SDL_PutAudioStreamData(st.s, stereo, (int)(frames * 4));
    if (st.wav) { fwrite(stereo, 4, frames, st.wav); st.wav_bytes += frames * 4; 
        if ((st.wav_bytes >> 18) != ((st.wav_bytes - frames * 4) >> 18)) { wav_header(st.wav, st.rate, st.wav_bytes); fseek(st.wav, 0, SEEK_END); }
    }
}

uint32_t queued(int id) {
    if (id < 0 || id >= 16 || !g_st[id].s) return 0;
    int b = SDL_GetAudioStreamQueued(g_st[id].s);
    return b > 0 ? (uint32_t)b / 4 : 0;
}

}
