# Audio y videos (fase 3)

Volver a [[00 Inicio]] · [[Plan general]]

## Qué usa LittleBigPlanet
- **Videos: Bink** (`USRDIR/movies/*.bik`, 93 archivos). **Los decodifica el propio código del juego** (hilos "Bink thread" y "Bink audio thread"), así que no hace falta sceMpeg ni un decodificador nuestro. La intro ya se ve y suena.
- **sceAudio**:
  - canales 4–7, reservados al arrancar;
  - canal **Output2**, que usa el audio de los videos.
- **sceSasCore**: el sintetizador, para efectos y sonidos de la interfaz.
  - Grain de 2048 muestras, 32 voces, solo voces VAG con ADSR.
  - Sale por el canal 6, en buffers de 256 muestras.
- **sceAtrac3plus**: música del nivel, **ATRAC3+** estéreo, 44,1 kHz, bloques de 744 bytes, por streaming (buffer de 128 KB con *loop*). Ver más abajo.

## Salida (`audio_out.h`)
- Interfaz del anfitrión: `open`, `push`, `queued`, `close`, con un stream por canal de la PSP.
  - PC: `audio_sdl.cpp`, un `SDL_AudioStream` por canal, atado al dispositivo; SDL mezcla y remuestrea.
  - Android: Oboe detrás de la misma interfaz (fase 4).
- **El ritmo lo marca el dispositivo.** Un envío bloqueante espera mientras quede más de un buffer pendiente, igual que el hardware.
  - Lo pendiente se mide con la cola real del dispositivo. Así la velocidad del juego queda atada al reloj de audio y no se acumula deriva.
  - **Colchón de 2048 cuadros (~46 ms)**: se mantiene en la cola sin que el juego lo vea, porque se descuenta de lo pendiente.
  - Sin colchón había un corte cada ~2 s, porque los buffers del SAS son de 5,8 ms. Con colchón quedan solo los cortes del volcado de diagnóstico cada 600 cuadros.
- `--mute` o `LBP_MUTE=1`: sin dispositivo; el ritmo lo marca el reloj.
- `LBP_DUMP_AUDIO=1`: vuelca cada stream a `audio_<canal>_<id>.wav`.

## SAS (`hle_sas.cpp`)
- **ADPCM de la familia PS**:
  - bloques de 16 bytes con 28 muestras;
  - filtros 0–4;
  - banderas: 1 fin de tramo, 2 repetir, 4 inicio del bucle, 7 fin de datos.
- **Pitch**: `0x1000` equivale a 44,1 kHz; interpolación lineal.
- **Envolvente**:
  - altura de 0 a `0x40000000`, con un paso por muestra;
  - curvas: lineal (sube o baja), "bent", exponencial (sube o baja) y directa.
  - Calibración con los valores reales del juego: un ataque lineal de `0x1ECF3` dura ~190 ms y `0x1EB6DECF` es instantáneo, así que la escala por muestra es coherente.
- **Volumen** de −0x1000 a 0x1000 por lado.
- También hay voces PCM y de ruido, `SetSimpleADSR` (formato SPU), pausa y alturas de envolvente.
- **Verificación sin oído**: correlación entre muestras vecinas de 0,81 a 0,99 en la salida, que es audio coherente (el ruido daría ≈0). Los niveles van de −25 a −50 dB, sin saturación.

## ATRAC3+ (`hle_atrac.cpp`)
- **Decodificador: FFmpeg 9.1**, solo `atrac3p`, `atrac3` y `atrac3pal`, como bibliotecas estáticas `libavcodec` + `libavutil`.
  - Licencia **LGPL 2.1**. Al enlazarlo estático, quien distribuya la app tiene que permitir volver a enlazarla con otra versión de FFmpeg; para uso personal no cambia nada. Si hace falta, se puede pasar a `.so`/`.dll`.
  - Se compila con `tools/build_ffmpeg.sh`: descarga la fuente oficial (no está en el repo), corre `configure` mínimo y `mingw32-make`, y deja todo en `build/ffmpeg-pc/install`. CMake lo busca en `FFMPEG_ROOT`.
  - Trampas de Windows que resuelve el script:
    - `TMPDIR` con barras normales;
    - `/c/...` pasa a `C:/...` para el make nativo;
    - `make install` se corta con rutas largas, así que copia a mano.
- **Lo propio**: contenedor RIFF, streaming, bucles y la API de la PSP.
- **Streaming**:
  - cada byte que el juego entrega (`SetData` + `AddStreamData`) se copia a una **imagen propia del archivo**, así que decodificar y volver al inicio del bucle no dependen de cómo el juego reutiliza su buffer circular;
  - `GetStreamDataInfo` informa el espacio contiguo libre en el buffer del juego;
  - con el archivo completo informa "todo cargado" (−1 frames restantes), y el juego deja de alimentar.
- **Retardo del códec**: el bloque `fact` trae 2062 muestras de retardo inicial, que se descartan. **Los puntos del bloque `smpl` cuentan ese retardo**: el fin del bucle (3 528 335) era mayor que la última muestra hasta restarlo. Sin esa corrección la música se cortaba al final en vez de volver al bucle.
- **Saltos** (inicio, bucle, reposicionamiento): se reinicia el códec y se ceba con el frame anterior.
- **Verificado en el juego**:
  - el nivel arranca la música a ~110 s;
  - ritmo de 20–21 frames/s, que es tiempo real (2048 muestras por frame);
  - 14 recargas del streaming hasta tener el archivo entero;
  - a los 242 s vuelve al inicio del bucle y sigue;
  - salida a −30 dB con correlación 0,995 (audio tonal), mezclada por el juego en el mismo canal del SAS.
  - Durante la voz del tutorial (`02_tut_vo.bik`) el juego pausa la música a propósito.
- El contenedor AA3/OMA (`SetAA3DataAndGetID`) no está soportado; LBP no lo usa.

## Pendiente
- [ ] Reverb del SAS: el juego configura `RevType`, `RevEVOL` y `RevVON`; hoy se mezcla solo la señal seca.
- [ ] Escuchar la costura del bucle (el offset de Sony puede diferir unas centenas de muestras del de FFmpeg).
- [ ] Escucharlo en vivo y ajustar las curvas exponenciales de la envolvente si algo suena raro.
- [ ] Bajar el costo del volcado periódico de diagnóstico, que produce un corte cada ~22 s.

## Música dentro del nivel (2026-12-06)
El juego decodifica la música con ATRAC3+ y la pasa a `__sceSasCoreWithMix`, que suma encima los efectos y voces de la SAS (volumen 1179/4096). La mezcla funciona: cuando entra la música, el pico del buffer de entrada llega a ~9000. Pero según el usuario la música empieza recién después de un buen rato de tutorial; al principio el buffer llega casi en silencio (pico 45). Pendiente: averiguar qué retrasa el arranque (¿el streaming de `AddStreamData`?, ¿un evento del juego?).
