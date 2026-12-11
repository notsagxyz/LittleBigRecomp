#include "gpu.h"
#include "audio_out.h"
#include "kernel.h"
#include "ge.h"
#include <chrono>
#include <map>
#include <vector>
#include <filesystem>

namespace rt::gpu {

struct List {
    int id;
    uint32_t pc, stall;
    int cbid;
    uint32_t arg;
    bool done = false;
    std::vector<uint32_t> stack; // CALL: (retpc, base, offset)
};

static std::map<int, List> g_lists;
static int g_next_id = 1;
static uint32_t g_base = 0, g_offset = 0;
static uint32_t g_sig_fn = 0, g_sig_arg = 0, g_fin_fn = 0, g_fin_arg = 0;
static uint64_t g_hist[256] = {};
static uint64_t g_prims = 0, g_lists_total = 0;

uint32_t rel(uint32_t data) { return ((((g_base & 0x000F0000u) << 8) | data) + g_offset) & 0x0FFFFFFFu; }

}
namespace rt::ge { uint32_t gpu_rel(uint32_t data) { return rt::gpu::rel(data); } }
namespace rt::gpu {

static bool valid_addr(uint32_t a) {
    a &= 0x0FFFFFFFu;
    return (a >= 0x08000000u && a < 0x0A000000u) || (a >= 0x04000000u && a < 0x04800000u);
}

static const bool g_ge_off = getenv("LBP_GE_OFF") != nullptr;   // diagnóstico: recorre listas sin dibujar

static void run_impl(List& l);
static uint64_t g_prof_ge_us = 0;   // medición: tiempo traduciendo listas del GE a Vulkan (µs reales)
static void run(List& l) {
    auto t0 = std::chrono::steady_clock::now();
    run_impl(l);
    g_prof_ge_us += (uint64_t)std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count();
}
static void run_impl(List& l) {
    while (!l.done) {
        if (l.stall && (l.pc & 0x0FFFFFFF) == (l.stall & 0x0FFFFFFF)) return;
        if (!valid_addr(l.pc)) { LOGE("ge", "lista %d: pc inválido 0x%08X, se aborta", l.id, l.pc); l.done = true; return; }
        uint32_t cmd = r32(l.pc);
        uint32_t op = cmd >> 24, data = cmd & 0xFFFFFF;
        g_hist[op]++;
        uint32_t next = l.pc + 4;
        switch (op) {
            case 0x04: g_prims++; if (!g_ge_off) ge::exec(cmd, l.pc); break;
            case 0x08: next = rel(data); break;
            case 0x0A: l.stack.push_back(next); l.stack.push_back(g_base); l.stack.push_back(g_offset); next = rel(data); break;
            case 0x0B:
                if (l.stack.size() >= 3) { g_offset = l.stack.back(); l.stack.pop_back(); g_base = l.stack.back(); l.stack.pop_back(); next = l.stack.back(); l.stack.pop_back(); }
                break;
            case 0x10: g_base = data; break;
            case 0x13: g_offset = data << 8; break;
            case 0x14: g_offset = l.pc; break;
            case 0x0E: { // SIGNAL: el siguiente comando debe ser END
                uint32_t behavior = data >> 16;
                if (g_sig_fn && (behavior >= 1 && behavior <= 3)) rt::k::run_interrupt(g_sig_fn, data & 0xFFFF, g_sig_arg);
                break;
            }
            case 0x0F: { // FINISH
                uint32_t nextcmd = r32(next);
                if (nextcmd >> 24 == 0x0C) next += 4;
                l.done = true;
                if (g_fin_fn) rt::k::run_interrupt(g_fin_fn, (uint32_t)l.id, g_fin_arg);
                break;
            }
            case 0x0C: break; // END suelto
            default: if (!g_ge_off) ge::exec(cmd, l.pc); break;
        }
        l.pc = next;
    }
}

uint32_t enqueue(uint32_t list, uint32_t stall, int cbid, uint32_t arg, bool head) {
    (void)head;
    int id = g_next_id++;
    g_lists_total++;
    auto& l = g_lists[id] = List{id, list & 0x0FFFFFFF, stall & 0x0FFFFFFF, cbid, arg};
    LOGT("ge", "EnQueue id=%d list=0x%08X stall=0x%08X", id, list, stall);
    run(l);
    if (l.done) g_lists.erase(id);
    k::resched();
    return (uint32_t)id;
}

uint32_t update_stall(int id, uint32_t stall) {
    auto it = g_lists.find(id);
    if (it == g_lists.end()) return 0;
    it->second.stall = stall & 0x0FFFFFFF;
    run(it->second);
    if (it->second.done) g_lists.erase(it);
    k::resched();
    return 0;
}

uint32_t list_sync(int id, int mode) {
    auto it = g_lists.find(id);
    if (it == g_lists.end()) return 0;           // completada
    return mode == 1 ? 3u : 0u;                  // detenida en el stall
}

uint32_t draw_sync(int mode) { return (mode == 1 && !g_lists.empty()) ? 3u : 0u; }

uint32_t set_callback(uint32_t sf, uint32_t sa, uint32_t ff, uint32_t fa) {
    g_sig_fn = sf; g_sig_arg = sa; g_fin_fn = ff; g_fin_arg = fa;
    LOGI("ge", "SetCallback signal=0x%08X finish=0x%08X", sf, ff);
    return 0;
}

// ---- volcado del framebuffer a BMP (para verificar en fase 2 sin ventana) ----
static void write_bmp(const std::string& path, uint32_t fb, uint32_t stride, uint32_t fmt) {
    const int W = 480, H = 272;
    std::vector<uint8_t> px(W * H * 3);
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
        uint8_t r = 0, g = 0, b = 0;
        if (fmt == 3) { uint32_t v = r32(fb + 4 * (y * stride + x)); r = v & 0xFF; g = (v >> 8) & 0xFF; b = (v >> 16) & 0xFF; }
        else {
            uint16_t v; memcpy(&v, ptr(fb + 2 * (y * stride + x)), 2);
            if (fmt == 0) { r = (v & 31) << 3; g = ((v >> 5) & 63) << 2; b = ((v >> 11) & 31) << 3; }
            else if (fmt == 1) { r = (v & 31) << 3; g = ((v >> 5) & 31) << 3; b = ((v >> 10) & 31) << 3; }
            else { r = (v & 15) << 4; g = ((v >> 4) & 15) << 4; b = ((v >> 8) & 15) << 4; }
        }
        uint8_t* o = &px[((H - 1 - y) * W + x) * 3]; o[0] = b; o[1] = g; o[2] = r;
    }
    FILE* f = fopen(path.c_str(), "wb");
    if (!f) return;
    uint32_t size = 54 + (uint32_t)px.size();
    uint8_t h[54] = {'B', 'M'};
    memcpy(h + 2, &size, 4); uint32_t off = 54; memcpy(h + 10, &off, 4);
    uint32_t hs = 40; memcpy(h + 14, &hs, 4); int32_t w = W, hh = H; memcpy(h + 18, &w, 4); memcpy(h + 22, &hh, 4);
    uint16_t planes = 1, bpp = 24; memcpy(h + 26, &planes, 2); memcpy(h + 28, &bpp, 2);
    fwrite(h, 1, 54, f); fwrite(px.data(), 1, px.size(), f); fclose(f);
}

static uint64_t g_pf_prev_idle = 0, g_pf_prev_present = 0;   // para el trabajo por cuadro (se reponen al reiniciar los contadores)
void on_flip(uint32_t fb, uint32_t width, uint32_t fmt, uint64_t n) {
    static uint64_t last_us = 0;
    static const bool dump = getenv("LBP_DUMP_FRAMES") != nullptr;
    auto p0 = std::chrono::steady_clock::now();
    ge::present(fb, width, fmt);
    g_prof_present_us += (uint64_t)std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - p0).count();
    if (dump && (n <= 3 || n % 60 == 0)) {
        std::filesystem::create_directories("frames");
        char name[64];
        if (ge::backend_active()) {
            snprintf(name, sizeof name, "frames/frame_%05llu.png", (unsigned long long)n);
            ge::backend_screenshot(name);
        } else {
            snprintf(name, sizeof name, "frames/frame_%05llu.bmp", (unsigned long long)n);
            write_bmp(name, fb, width, fmt);
        }
    }
    // Volcado periódico (hilos y llamadas, ~70 líneas): frena el juego cerca de 1 s y cortaba la voz de
    // los videos, así que solo con --log debug.
    if (n % 600 == 0 && rt::g_log_level >= rt::Lv::Debug) { rt::k::dump_threads(); rt::hle_dump_calls(); }
    rt::audio_out2_check();
    rt::census_tick();
    {
        // Trabajo real del cuadro (sin la espera ociosa ni presentar, que espera el vsync) → Android
        static uint64_t prev_us = 0;
        uint64_t& prev_idle = g_pf_prev_idle; uint64_t& prev_present = g_pf_prev_present;
        uint64_t t = now_us(), idle = g_prof_idle_us, pres = g_prof_present_us;
        if (prev_us && idle >= prev_idle && pres >= prev_present) {
            uint64_t span = t - prev_us, wait = (idle - prev_idle) + (pres - prev_present);
            rt::perf_frame(span > wait ? span - wait : 0, ge::g_video.fps_unlock ? 16667 : 33333);
        }
        prev_us = t; prev_idle = idle; prev_present = pres;
    }
    if (n % 60 == 0) {
        uint64_t now = now_us();
        double fps = last_us ? 60e6 / (double)(now - last_us) : 0;
        uint64_t last_span_us = last_us ? now - last_us : 0;
        last_us = now;
        // ocioso = el planificador no tenía nada que correr; presentar = acquire/submit/present (vsync)
        // juego = el resto (código del juego recompilado, HLE, audio)
        double ms = last_span_us / 60e3;
        LOGI("display", "flip %llu fb=0x%08X fmt=%u  %.1f fps  listas=%llu prims=%llu  ocioso %.1f  presentar %.1f  GE %.1f (texturas %.1f)  juego %.1f ms/cuadro  %s",
             (unsigned long long)n, fb, fmt, fps, (unsigned long long)g_lists_total, (unsigned long long)g_prims,
             g_prof_idle_us / 60e3, g_prof_present_us / 60e3, g_prof_ge_us / 60e3, rt::ge::g_prof_tex_us / 60e3,
             ms - (g_prof_idle_us + g_prof_present_us + g_prof_ge_us) / 60e3, rt::perf_status().c_str());
        g_prof_idle_us = g_prof_present_us = g_prof_ge_us = 0; rt::ge::g_prof_tex_us = 0; g_pf_prev_idle = g_pf_prev_present = 0;
    }
}

void dump_stats() {
    static const char* names[256] = {};
    names[0x00] = "NOP"; names[0x01] = "VADDR"; names[0x02] = "IADDR"; names[0x04] = "PRIM"; names[0x05] = "BEZIER"; names[0x06] = "SPLINE";
    names[0x08] = "JUMP"; names[0x0A] = "CALL"; names[0x0B] = "RET"; names[0x0C] = "END"; names[0x0E] = "SIGNAL"; names[0x0F] = "FINISH";
    names[0x10] = "BASE"; names[0x12] = "VERTEXTYPE"; names[0x13] = "OFFSETADDR"; names[0x14] = "ORIGIN"; names[0x15] = "REGION1"; names[0x16] = "REGION2";
    names[0x1E] = "TEXTUREMAPENABLE"; names[0x9C] = "FRAMEBUFPTR"; names[0x9D] = "FRAMEBUFWIDTH"; names[0xC2] = "TEXMODE"; names[0xC3] = "TEXFORMAT";
    names[0xD2] = "FRAMEBUFPIXFORMAT"; names[0xD3] = "CLEARMODE"; names[0xEB] = "TRANSFERSTART";
    LOGI("ge", "--- comandos GE usados (op: cantidad) ---");
    for (int i = 0; i < 256; i++) if (g_hist[i]) LOGI("ge", "  0x%02X %-18s %llu", i, names[i] ? names[i] : "", (unsigned long long)g_hist[i]);
}

} // namespace rt::gpu
