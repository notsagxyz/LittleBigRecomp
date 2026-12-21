// Salida de audio del sistema anfitrión. Cada canal de la PSP (sceAudio) es un "stream" de PCM
// estéreo de 16 bits; el anfitrión los mezcla y los convierte a la frecuencia del dispositivo.
// En PC se implementa con SDL3 (audio_sdl.cpp); en Android, con Oboe detrás de esta misma interfaz.
#pragma once
#include <cstdint>

namespace rt::audio {

// Abre el dispositivo. Con mute (o si no hay dispositivo) no suena nada y active() es falso:
// entonces sceAudio marca el ritmo con el reloj en lugar de la cola del dispositivo.
bool init(bool mute);
void shutdown();
bool active();

// Streams: rate en Hz; name solo sirve para el volcado a WAV (LBP_DUMP_AUDIO=1).
int  open(int rate, const char* name);
void close(int id);
// frames estéreo intercalados (L, R).
void push(int id, const int16_t* stereo, uint32_t frames);
// Cuadros que todavía no llegaron al dispositivo.
uint32_t queued(int id);
// Libera los streams cerrados que ya terminaron de sonar (se llama una vez por cuadro).
void pump();

}

namespace rt {
// El canal Output2 está reservado: lo usa el audio de los videos Bink (hle_audio.cpp).
bool audio_out2_reserved();
int64_t audio_out2_played_us();
uint32_t audio_out2_generation();   // cambia con cada video nuevo   // audio del video ya sonado (µs), -1 si no hay
void audio_out2_check();
}
