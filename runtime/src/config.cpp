// Opciones persistentes del usuario (lbp.ini, formato clave=valor) y escritor PNG mínimo.
#include "ge.h"
#include "input.h"
#include "touch.h"
#include <fstream>
#include <sstream>

namespace rt::ge {

static std::string g_cfg_path = "lbp.ini";

void config_load(const std::string& path) {
    g_cfg_path = path;
    std::ifstream f(path);
    std::string line;
    while (std::getline(f, line)) {
        auto eq = line.find('=');
        if (eq == std::string::npos || line[0] == '#' || line[0] == ';') continue;
        std::string k = line.substr(0, eq), v = line.substr(eq + 1);
        while (!v.empty() && (v.back() == '\r' || v.back() == ' ')) v.pop_back();
        int iv = atoi(v.c_str());
        if (k == "render_scale") g_video.render_scale = std::max(1, std::min(iv, kMaxRenderScale));
        else if (k == "vsync") g_video.vsync = iv != 0;
        else if (k == "linear_present") g_video.linear_present = iv != 0;
        else if (k == "keep_aspect") g_video.keep_aspect = iv != 0;
        else if (k == "fullscreen") g_video.fullscreen = iv != 0;
        else if (k == "fps") g_video.fps_unlock = iv >= 60;
        else if (k == "gpu_driver") g_video.gpu_driver = v;
        else if (!touch::config_set(k, v)) input::config_set(k, v);
    }
}

void config_save() {
    std::ofstream f(g_cfg_path);
    f << "# Opciones de video (se guardan solas al cambiarlas en el juego)\n"
      << "# render_scale: resolución interna, 1 = nativa 480x272 ... " << kMaxRenderScale << " = " << 480 * kMaxRenderScale << "x" << 272 * kMaxRenderScale << "\n"
      << "render_scale=" << g_video.render_scale << "\n"
      << "vsync=" << g_video.vsync << "\n"
      << "linear_present=" << g_video.linear_present << "\n"
      << "keep_aspect=" << g_video.keep_aspect << "\n"
      << "fullscreen=" << g_video.fullscreen << "\n"
      << "# fps: 30 (original) o 60\n"
      << "fps=" << (g_video.fps_unlock ? 60 : 30) << "\n"
      << "# gpu_driver: driver de GPU propio (vacío = el del sistema)\n"
      << "gpu_driver=" << g_video.gpu_driver << "\n"
      << "\n" << touch::config_lines()
      << "\n" << input::config_lines();
}

// ---- PNG sin compresión (bloques "stored" de deflate): sin dependencias ----
static uint32_t crc_table[256];
static uint32_t crc32(const uint8_t* p, size_t n, uint32_t c = 0xFFFFFFFFu) {
    if (!crc_table[1])
        for (uint32_t i = 0; i < 256; i++) { uint32_t x = i; for (int k = 0; k < 8; k++) x = x & 1 ? 0xEDB88320u ^ (x >> 1) : x >> 1; crc_table[i] = x; }
    for (size_t i = 0; i < n; i++) c = crc_table[(c ^ p[i]) & 0xFF] ^ (c >> 8);
    return c;
}

bool write_png(const std::string& path, const uint32_t* rgba, uint32_t w, uint32_t h, uint32_t stride_px) {
    std::vector<uint8_t> raw;
    raw.reserve((size_t)(w * 3 + 1) * h);
    for (uint32_t y = 0; y < h; y++) {
        raw.push_back(0);
        for (uint32_t x = 0; x < w; x++) { uint32_t c = rgba[(size_t)y * stride_px + x]; raw.push_back(c & 0xFF); raw.push_back((c >> 8) & 0xFF); raw.push_back((c >> 16) & 0xFF); }
    }
    std::vector<uint8_t> z = {0x78, 0x01};
    uint32_t a = 1, b = 0;
    for (uint8_t v : raw) { a = (a + v) % 65521; b = (b + a) % 65521; }
    for (size_t off = 0; off < raw.size() || off == 0;) {
        size_t n = std::min<size_t>(65535, raw.size() - off);
        bool last = off + n >= raw.size();
        z.push_back(last ? 1 : 0); z.push_back(n & 0xFF); z.push_back(n >> 8); z.push_back(~n & 0xFF); z.push_back((~n >> 8) & 0xFF);
        z.insert(z.end(), raw.begin() + off, raw.begin() + off + n);
        off += n;
        if (last) break;
    }
    uint32_t ad = (b << 16) | a;
    for (int i = 3; i >= 0; i--) z.push_back((ad >> (8 * i)) & 0xFF);
    FILE* f = fopen(path.c_str(), "wb");
    if (!f) return false;
    auto be32 = [&](uint32_t v) { uint8_t q[4] = {(uint8_t)(v >> 24), (uint8_t)(v >> 16), (uint8_t)(v >> 8), (uint8_t)v}; fwrite(q, 1, 4, f); };
    auto chunk = [&](const char* type, const uint8_t* d, size_t n) {
        be32((uint32_t)n); fwrite(type, 1, 4, f); if (n) fwrite(d, 1, n, f);
        uint32_t c = crc32((const uint8_t*)type, 4); c = crc32(d, n, c); be32(c ^ 0xFFFFFFFFu);
    };
    static const uint8_t sig[8] = {0x89, 'P', 'N', 'G', 13, 10, 26, 10};
    fwrite(sig, 1, 8, f);
    uint8_t ihdr[13] = {(uint8_t)(w >> 24), (uint8_t)(w >> 16), (uint8_t)(w >> 8), (uint8_t)w,
                        (uint8_t)(h >> 24), (uint8_t)(h >> 16), (uint8_t)(h >> 8), (uint8_t)h, 8, 2, 0, 0, 0};
    chunk("IHDR", ihdr, 13);
    chunk("IDAT", z.data(), z.size());
    chunk("IEND", nullptr, 0);
    fclose(f);
    return true;
}

} // namespace rt::ge
