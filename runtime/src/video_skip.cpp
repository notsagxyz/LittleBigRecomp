// Saltar video (Esc). Los videos de LBP son Bink y los reproduce el propio código del juego.
// Su estado de reproducción vive en la RAM con esta forma (verificado en LBP):
//   +0 ancho, +4 alto, +8 cuadros totales, +12 cuadro actual, +16 último cuadro mostrado,
//   +20 velocidad (p. ej. 2997), +24 divisor (100) -> 29,97 cuadros por segundo.
// Saltar = llevar el cuadro actual al final: el reproductor termina como al final normal del video.
// (Cortar las lecturas del archivo no sirve: el juego reintenta y vuelve a empezar el video.)
#include "rt.h"

namespace rt {

int skip_videos() {
    int n = 0;
    for (uint32_t a = 0x08800000; a < 0x0A000000 - 32; a += 4) {
        uint32_t w = r32(a), h = r32(a + 4);
        if (w < 64 || w > 1024 || h < 64 || h > 1024 || (w & 15)) continue;
        uint32_t frames = r32(a + 8), cur = r32(a + 12), last = r32(a + 16), rate = r32(a + 20), div = r32(a + 24);
        if (frames < 2 || frames > 1000000 || cur == 0 || cur >= frames || last > frames) continue;
        if (!div || rate < div * 10 || rate > div * 60 || (last != cur && last + 1 != cur)) continue;
        LOGI("video", "saltar video %ux%u en %08X: cuadro %u de %u (%.2f fps)", w, h, a, cur, frames, (double)rate / div);
        w32(a + 12, frames);
        w32(a + 16, frames);
        n++;
    }
    return n;
}

}

namespace rt {
// Primer video Bink en reproducción (misma forma que en skip_videos); 0 si no hay.
uint32_t find_video() {
    for (uint32_t a = 0x08800000; a < 0x0A000000 - 32; a += 4) {
        uint32_t w = r32(a), h = r32(a + 4);
        if (w < 64 || w > 1024 || h < 64 || h > 1024 || (w & 15)) continue;
        uint32_t frames = r32(a + 8), cur = r32(a + 12), last = r32(a + 16), rate = r32(a + 20), div = r32(a + 24);
        if (frames < 2 || frames > 1000000 || cur == 0 || cur >= frames || last > frames) continue;
        if (!div || rate < div * 10 || rate > div * 60 || (last != cur && last + 1 != cur)) continue;
        return a;
    }
    return 0;
}
}
