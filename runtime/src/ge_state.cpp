// Frontend de la GE: guarda el estado de los registros, decodifica vértices (morph, skinning),
// los transforma e ilumina en CPU, arma primitivas y prepara texturas. Entrega al backend
// triángulos en coordenadas de recorte del framebuffer destino.
//
// La transformación se hace en CPU a propósito: el backend queda reducido a rasterizar y mezclar,
// es idéntico en PC y Android, y el resultado es fácil de verificar.
#include "ge.h"
#include "ui.h"
#include <chrono>
#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <filesystem>
#include <cstdio>
#include <string>

namespace rt::ge {


static uint32_t R[256];             // último dato de cada comando
static float g_world[12], g_view[12], g_proj[16], g_tgen[12], g_bone[8][12];
static int g_world_n, g_view_n, g_proj_n, g_tgen_n, g_bone_n;
static float g_morph[8] = {1};
static uint8_t g_clut[1024];
static Pass g_pass;
static uint64_t g_pass_serial = 1;
static uint64_t g_prims_total = 0;

static float f24(uint32_t d) { uint32_t u = d << 8; float f; memcpy(&f, &u, 4); return f; }
static uint32_t vram_addr(uint32_t a) { return 0x04000000u | (a & 0x001FFFF0u); }

// ---------------- Vértices ----------------
struct VIn {
    float pos[3] = {0, 0, 0};
    float uv[2] = {0, 0};
    float nrm[3] = {0, 0, 0};
    float col[4] = {1, 1, 1, 1};
    float w[8] = {0};
    bool has_col = false;
};

struct VFmt {
    int tc, col, nrm, pos, wt, idx, nw, nm;
    bool through;
    int size = 0, tcoff = 0, coloff = 0, nrmoff = 0, posoff = 0, woff = 0;
};

static int align_to(int v, int a) { return (v + a - 1) & ~(a - 1); }

static VFmt parse_vtype(uint32_t vt) {
    VFmt f{};
    f.tc = vt & 3; f.col = (vt >> 2) & 7; f.nrm = (vt >> 5) & 3; f.pos = (vt >> 7) & 3;
    f.wt = (vt >> 9) & 3; f.idx = (vt >> 11) & 3; f.nw = ((vt >> 14) & 7) + 1; f.nm = ((vt >> 18) & 7) + 1;
    f.through = (vt >> 23) & 1;
    static const int tcs[4] = {0, 1, 2, 4}, cs[8] = {0, 0, 0, 0, 2, 2, 2, 4}, ns[4] = {0, 1, 2, 4};
    int maxal = 1, o = 0;
    if (f.wt) { int s = tcs[f.wt]; o = align_to(o, s); f.woff = o; o += s * f.nw; maxal = std::max(maxal, s); }
    if (f.tc) { int s = tcs[f.tc]; o = align_to(o, s); f.tcoff = o; o += s * 2; maxal = std::max(maxal, s); }
    if (f.col) { int s = cs[f.col]; o = align_to(o, s); f.coloff = o; o += s; maxal = std::max(maxal, s); }
    if (f.nrm) { int s = ns[f.nrm]; o = align_to(o, s); f.nrmoff = o; o += s * 3; maxal = std::max(maxal, s); }
    if (f.pos) { int s = ns[f.pos]; o = align_to(o, s); f.posoff = o; o += s * 3; maxal = std::max(maxal, s); }
    f.size = align_to(o, maxal);
    return f;
}

static void decode_one(const VFmt& f, const uint8_t* p, VIn& v) {
    auto s8 = [&](int o) { return (float)(int8_t)p[o]; };
    auto u8 = [&](int o) { return (float)p[o]; };
    auto s16 = [&](int o) { int16_t x; memcpy(&x, p + o, 2); return (float)x; };
    auto u16 = [&](int o) { uint16_t x; memcpy(&x, p + o, 2); return (float)x; };
    auto fl = [&](int o) { float x; memcpy(&x, p + o, 4); return x; };
    for (int i = 0; f.wt && i < f.nw; i++)
        v.w[i] = f.wt == 1 ? u8(f.woff + i) / 128.0f : f.wt == 2 ? u16(f.woff + 2 * i) / 32768.0f : fl(f.woff + 4 * i);
    for (int i = 0; f.tc && i < 2; i++) {
        if (f.through) v.uv[i] = f.tc == 1 ? u8(f.tcoff + i) : f.tc == 2 ? u16(f.tcoff + 2 * i) : fl(f.tcoff + 4 * i);
        else v.uv[i] = f.tc == 1 ? u8(f.tcoff + i) / 128.0f : f.tc == 2 ? u16(f.tcoff + 2 * i) / 32768.0f : fl(f.tcoff + 4 * i);
    }
    if (f.col) {
        v.has_col = true;
        uint32_t c;
        switch (f.col) {
            case 4: { uint16_t x; memcpy(&x, p + f.coloff, 2); v.col[0] = (x & 31) / 31.f; v.col[1] = ((x >> 5) & 63) / 63.f; v.col[2] = ((x >> 11) & 31) / 31.f; v.col[3] = 1; break; }
            case 5: { uint16_t x; memcpy(&x, p + f.coloff, 2); v.col[0] = (x & 31) / 31.f; v.col[1] = ((x >> 5) & 31) / 31.f; v.col[2] = ((x >> 10) & 31) / 31.f; v.col[3] = (float)(x >> 15); break; }
            case 6: { uint16_t x; memcpy(&x, p + f.coloff, 2); for (int i = 0; i < 4; i++) v.col[i] = ((x >> (4 * i)) & 15) / 15.f; break; }
            default: memcpy(&c, p + f.coloff, 4); for (int i = 0; i < 4; i++) v.col[i] = ((c >> (8 * i)) & 0xFF) / 255.f; break;
        }
    }
    for (int i = 0; f.nrm && i < 3; i++)
        v.nrm[i] = f.nrm == 1 ? s8(f.nrmoff + i) / 128.0f : f.nrm == 2 ? s16(f.nrmoff + 2 * i) / 32768.0f : fl(f.nrmoff + 4 * i);
    for (int i = 0; f.pos && i < 3; i++) {
        if (f.through) v.pos[i] = f.pos == 1 ? s8(f.posoff + i) : f.pos == 2 ? (i == 2 ? u16(f.posoff + 4) : s16(f.posoff + 2 * i)) : fl(f.posoff + 4 * i);
        else v.pos[i] = f.pos == 1 ? s8(f.posoff + i) / 128.0f : f.pos == 2 ? s16(f.posoff + 2 * i) / 32768.0f : fl(f.posoff + 4 * i);
    }
}

// Decodifica un vértice aplicando morph (mezcla de nm cuadros consecutivos).
static VIn decode_vertex(const VFmt& f, uint32_t addr) {
    VIn v;
    if (f.nm <= 1) { decode_one(f, ptr(addr), v); return v; }
    VIn acc; memset(acc.pos, 0, sizeof acc.pos); memset(acc.uv, 0, sizeof acc.uv); memset(acc.nrm, 0, sizeof acc.nrm); memset(acc.col, 0, sizeof acc.col);
    for (int m = 0; m < f.nm; m++) {
        VIn t; decode_one(f, ptr(addr + (uint32_t)(m * f.size)), t);
        float k = g_morph[m];
        for (int i = 0; i < 3; i++) { acc.pos[i] += k * t.pos[i]; acc.nrm[i] += k * t.nrm[i]; }
        for (int i = 0; i < 2; i++) acc.uv[i] += k * t.uv[i];
        for (int i = 0; i < 4; i++) acc.col[i] += k * t.col[i];
        if (m == 0) { memcpy(acc.w, t.w, sizeof t.w); acc.has_col = t.has_col; }
    }
    return acc;
}

// Matrices 4x3 de la GE: columnas (m0..m2), (m3..m5), (m6..m8), traslación (m9..m11).
static void mul43(const float* m, const float* v, float w, float* o) {
    for (int i = 0; i < 3; i++) o[i] = m[i] * v[0] + m[3 + i] * v[1] + m[6 + i] * v[2] + m[9 + i] * w;
}
static void mul44(const float* m, const float* v, float* o) {
    for (int i = 0; i < 4; i++) o[i] = m[i] * v[0] + m[4 + i] * v[1] + m[8 + i] * v[2] + m[12 + i] * v[3];
}

static void unpack_rgb(uint32_t c, float* o) { for (int i = 0; i < 3; i++) o[i] = ((c >> (8 * i)) & 0xFF) / 255.f; }

// Iluminación por vértice (espacio de mundo), equivalente en flotante a la del hardware.
static void light_vertex(const float* wpos, const float* wnrm_in, VIn& v) {
    float n[3] = {wnrm_in[0], wnrm_in[1], wnrm_in[2]};
    if (R[0x51] & 1) for (float& x : n) x = -x;                          // normal invertida
    float nl = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    if (nl > 0) for (float& x : n) x /= nl;
    // Sin color de vértice, la GE usa el color de material ambiente como "color de vértice"
    // también para las actualizaciones de material (v.col ya trae ese color).
    const uint32_t mu = R[0x53] & 7;
    float mamb[4], mdif[4], mspc[4], mem[4], amb[4];
    unpack_rgb(R[0x55], mamb); mamb[3] = (R[0x58] & 0xFF) / 255.f;
    unpack_rgb(R[0x56], mdif); unpack_rgb(R[0x57], mspc); unpack_rgb(R[0x54], mem);
    unpack_rgb(R[0x5C], amb); amb[3] = (R[0x5D] & 0xFF) / 255.f;
    if (mu & 1) memcpy(mamb, v.col, sizeof mamb);
    if (mu & 2) memcpy(mdif, v.col, 3 * sizeof(float));
    if (mu & 4) memcpy(mspc, v.col, 3 * sizeof(float));
    float spec_exp = f24(R[0x5B]);
    float out[4] = {mem[0] + mamb[0] * amb[0], mem[1] + mamb[1] * amb[1], mem[2] + mamb[2] * amb[2], mamb[3] * amb[3]};
    float spec[3] = {0, 0, 0};
    for (int l = 0; l < 4; l++) {
        if (!(R[0x18 + l] & 1)) continue;
        uint32_t lt = R[0x5F + l];
        int comp = lt & 3, type = (lt >> 8) & 3;
        float lp[3] = {f24(R[0x63 + 3 * l]), f24(R[0x64 + 3 * l]), f24(R[0x65 + 3 * l])};
        float L[3]; float att = 1, spot = 1;
        if (type == 0) { memcpy(L, lp, sizeof L); }
        else {
            for (int i = 0; i < 3; i++) L[i] = lp[i] - wpos[i];
            float d = std::sqrt(L[0] * L[0] + L[1] * L[1] + L[2] * L[2]);
            float ka = f24(R[0x7B + 3 * l]), kb = f24(R[0x7C + 3 * l]), kc = f24(R[0x7D + 3 * l]);
            float den = ka + kb * d + kc * d * d;
            att = den > 0 ? std::min(1.0f, 1.0f / den) : 0.0f;
            if (d > 0) for (float& x : L) x /= d;
        }
        float ll = std::sqrt(L[0] * L[0] + L[1] * L[1] + L[2] * L[2]);
        if (ll > 0) for (float& x : L) x /= ll;
        if (type >= 2) {
            float sd[3] = {f24(R[0x6F + 3 * l]), f24(R[0x70 + 3 * l]), f24(R[0x71 + 3 * l])};
            float sl = std::sqrt(sd[0] * sd[0] + sd[1] * sd[1] + sd[2] * sd[2]);
            float dp = sl > 0 ? -(sd[0] * L[0] + sd[1] * L[1] + sd[2] * L[2]) / sl : 0;
            spot = dp >= f24(R[0x8B + l]) ? std::pow(std::max(dp, 0.0f), f24(R[0x87 + l])) : 0.0f;
        }
        float lac[3], ldc[3], lsc[3];
        unpack_rgb(R[0x8F + 3 * l], lac); unpack_rgb(R[0x90 + 3 * l], ldc); unpack_rgb(R[0x91 + 3 * l], lsc);
        float k = att * spot;
        for (int i = 0; i < 3; i++) out[i] += lac[i] * mamb[i] * k;
        float df = n[0] * L[0] + n[1] * L[1] + n[2] * L[2];
        if (comp == 2) df = df > 0 ? std::pow(df, spec_exp) : 0.0f;  // difusa "potenciada"
        if (df > 0) for (int i = 0; i < 3; i++) out[i] += ldc[i] * mdif[i] * df * k;
        if (comp == 1 && df >= 0) {
            float H[3] = {L[0], L[1], L[2] + 1.0f};
            float hl = std::sqrt(H[0] * H[0] + H[1] * H[1] + H[2] * H[2]);
            if (hl > 0) for (float& x : H) x /= hl;
            float sf = n[0] * H[0] + n[1] * H[1] + n[2] * H[2];
            if (sf > 0) { sf = std::pow(sf, spec_exp); for (int i = 0; i < 3; i++) spec[i] += lsc[i] * mspc[i] * sf * k; }
        }
    }
    for (int i = 0; i < 3; i++) out[i] += spec[i];   // color secundario sumado (sin canal aparte)
    for (int i = 0; i < 4; i++) v.col[i] = std::clamp(out[i], 0.0f, 1.0f);
}

static uint32_t pack_col(const float* c) {
    uint32_t o = 0;
    for (int i = 0; i < 4; i++) o |= (uint32_t)std::lround(std::clamp(c[i], 0.0f, 1.0f) * 255.f) << (8 * i);
    return o;
}

// ---------------- Texturas ----------------
static std::unordered_map<uint64_t, std::unique_ptr<Texture>> g_tex;
static uint32_t g_tex_next_id = 1;
static uint64_t g_frame = 0;

// ---- Trazado de un cuadro (F9 o LBP_GE_TRACE=N): estado de cada dibujo + texturas en PNG ----
static FILE* g_trace = nullptr;
static int g_trace_req = 0;   // cuadros que faltan trazar
static std::string g_trace_dir;
static std::unordered_map<uint32_t, bool> g_trace_tex;
static uint32_t g_trace_draw = 0;

void trace_next_frame(int frames) { g_trace_req = std::max(g_trace_req, frames); }
static void trace_frame_boundary() {
    static long env_frame = getenv("LBP_GE_TRACE") ? atol(getenv("LBP_GE_TRACE")) : -1;
    if (g_trace) { fclose(g_trace); g_trace = nullptr; LOGI("ge", "trazado guardado en %s.txt", g_trace_dir.c_str()); }
    if (!g_trace_req && (long)g_frame != env_frame) return;
    if (g_trace_req) g_trace_req--;
    static int n = 0; while (std::filesystem::exists("ge_trace_" + std::string(n < 10 ? "00" : n < 100 ? "0" : "") + std::to_string(n) + ".txt")) n++;
    char name[64]; snprintf(name, sizeof name, "ge_trace_%03d", n++);
    g_trace_dir = name;
    std::filesystem::create_directories(g_trace_dir);
    g_trace = fopen((g_trace_dir + ".txt").c_str(), "w");
    g_trace_tex.clear(); g_trace_draw = 0;
    backend_request_screenshot(g_trace_dir + ".png");
    if (g_trace) fprintf(g_trace, "# cuadro %llu. Columnas: n prim cant through fb  tex(id addr fmt wxh func)  ztest func zwrite  zmin zmax  blend src dst eq fixA fixB  atest ref  cmask  bbox  minz maxz(regs)\n", (unsigned long long)g_frame);
}
static void trace_texture(const Texture* t, uint32_t addr, int fmt) {
    if (g_trace_tex[t->id]) return;
    g_trace_tex[t->id] = true;
    std::vector<uint32_t> img(t->rgba.size());
    for (uint32_t y = 0; y < t->h; y++) for (uint32_t x = 0; x < t->w; x++) {
        uint32_t c = t->rgba[(size_t)y * t->w + x], a = c >> 24;
        uint32_t bg = ((x / 8 + y / 8) & 1) ? 0xC0 : 0x80, o = 0;
        for (int k = 0; k < 3; k++) { uint32_t ch = (c >> (8 * k)) & 0xFF; o |= ((ch * a + bg * (255 - a)) / 255) << (8 * k); }
        img[(size_t)y * t->w + x] = o;
    }
    char fn[160]; snprintf(fn, sizeof fn, "%s/tex%04u_%08X_f%d_%ux%u.png", g_trace_dir.c_str(), t->id, addr, fmt, t->w, t->h);
    write_png(fn, img.data(), t->w, t->h, t->w);
}

static uint64_t fnv(const uint8_t* p, size_t n, uint64_t h = 1469598103934665603ull) {
    // FNV-1a por palabras de 8 bytes (rápido y suficiente para detectar cambios)
    size_t i = 0;
    for (; i + 8 <= n; i += 8) { uint64_t w; memcpy(&w, p + i, 8); h = (h ^ w) * 1099511628211ull; }
    for (; i < n; i++) h = (h ^ p[i]) * 1099511628211ull;
    return h;
}

static uint32_t c5650(uint16_t x) { uint32_t r = x & 31, g = (x >> 5) & 63, b = (x >> 11) & 31; return (r << 3 | r >> 2) | (g << 2 | g >> 4) << 8 | (b << 3 | b >> 2) << 16 | 0xFF000000u; }
static uint32_t c5551(uint16_t x) { uint32_t r = x & 31, g = (x >> 5) & 31, b = (x >> 10) & 31; return (r << 3 | r >> 2) | (g << 3 | g >> 2) << 8 | (b << 3 | b >> 2) << 16 | ((x >> 15) ? 0xFF000000u : 0); }
static uint32_t c4444(uint16_t x) { uint32_t o = 0; for (int i = 0; i < 4; i++) { uint32_t c = (x >> (4 * i)) & 15; o |= (c << 4 | c) << (8 * i); } return o; }
static uint32_t conv16(int fmt, uint16_t x) { return fmt == 0 ? c5650(x) : fmt == 1 ? c5551(x) : c4444(x); }

static uint32_t clut_lookup(uint32_t index) {
    uint32_t cf = R[0xC5];
    int fmt = cf & 3, shift = (cf >> 2) & 31;
    uint32_t mask = (cf >> 8) & 0xFF, start = ((cf >> 16) & 31) << 4;
    uint32_t i = ((index >> shift) & mask) | start;
    if (fmt == 3) { uint32_t v; memcpy(&v, g_clut + (i & 255) * 4, 4); return v; }
    uint16_t v; memcpy(&v, g_clut + (i & 511) * 2, 2);
    return conv16(fmt, v);
}

static void dxt_color(uint16_t c0, uint16_t c1, uint32_t* pal, bool dxt1) {
    pal[0] = c5650(c0) ; pal[1] = c5650(c1);
    auto mix = [](uint32_t a, uint32_t b, int wa, int wb, int d) {
        uint32_t o = 0;
        for (int i = 0; i < 3; i++) o |= (uint32_t)((((a >> (8 * i)) & 0xFF) * wa + ((b >> (8 * i)) & 0xFF) * wb) / d) << (8 * i);
        return o | 0xFF000000u;
    };
    if (!dxt1 || c0 > c1) { pal[2] = mix(pal[0], pal[1], 2, 1, 3); pal[3] = mix(pal[0], pal[1], 1, 2, 3); }
    else { pal[2] = mix(pal[0], pal[1], 1, 1, 2); pal[3] = 0; }
}

static Texture* get_texture() {
    uint32_t addr = (R[0xA0] & 0xFFFFF0) | ((R[0xA8] << 8) & 0x0F000000);
    uint32_t bw = R[0xA8] & 0x7FF;
    int w = 1 << (R[0xB8] & 0xF), h = 1 << ((R[0xB8] >> 8) & 0xF);
    w = std::min(w, 512); h = std::min(h, 512);
    int fmt = R[0xC3] & 0xF;
    bool swz = R[0xC2] & 1;
    static const int bpp_x2[11] = {4, 4, 4, 8, 1, 2, 4, 8, 1, 2, 2}; // bytes por píxel * 2
    if (fmt > 10) return nullptr;
    if (bw == 0) bw = w;
    uint32_t bytes = (uint32_t)((uint64_t)bw * h * bpp_x2[fmt] / 2);
    if (fmt >= 8) bytes = (uint32_t)(((w + 3) / 4) * ((h + 3) / 4) * (fmt == 8 ? 8 : 16));
    const uint8_t* src = ptr(addr);
    uint64_t key = ((uint64_t)addr << 32) ^ ((uint64_t)fmt << 24) ^ ((uint64_t)w << 12) ^ (uint64_t)h ^ ((uint64_t)bw << 40) ^ ((uint64_t)swz << 63);
    auto& slot = g_tex[key];
    if (!slot) { slot = std::make_unique<Texture>(); slot->id = g_tex_next_id++; }
    Texture* t = slot.get();
    // El hash completo de los datos se calcula una vez por cuadro: antes se recorría la textura entera en
    // cada dibujo que la usaba (lo más caro de traducir un cuadro en el teléfono). Dentro del mismo cuadro
    // se verifican 32 muestras de 8 bytes repartidas por el contenido, por si la CPU la cambió entre dibujos.
    auto sample_hash = [&]() {
        uint64_t s = 1469598103934665603ull;
        if (bytes >= 8) for (uint32_t i = 0; i < 32; i++) { uint64_t v; memcpy(&v, src + (uint64_t)(bytes - 8) * i / 31, 8); s = (s ^ v) * 1099511628211ull; }
        return s;
    };
    uint64_t smp = sample_hash();
    if (t->hash_frame != g_frame || t->sample != smp) {
        t->data_hash = fnv(src, bytes);
        t->hash_frame = g_frame;
        t->sample = smp;
    }
    uint64_t hsh = t->data_hash;
    if (fmt >= 4 && fmt <= 7) hsh = fnv(g_clut, sizeof g_clut, hsh ^ R[0xC5]);
    if (t->hash == hsh && t->w == (uint32_t)w && t->h == (uint32_t)h) return t;
    if (t->pass_serial == g_pass_serial) flush();   // el pase en curso usa el contenido viejo
    t->hash = hsh; t->w = w; t->h = h; t->version++;
    t->rgba.assign((size_t)w * h, 0);
    // Desentrelazado ("swizzle"): bloques de 16 bytes x 8 filas.
    std::vector<uint8_t> lin;
    const uint8_t* data = src;
    uint32_t pitch = (uint32_t)((uint64_t)bw * bpp_x2[fmt] / 2);
    if (swz && fmt < 8) {
        lin.assign((size_t)pitch * h + 16 * 8, 0);
        uint32_t bxs = pitch / 16, n = 0;
        for (int by = 0; by < (h + 7) / 8; by++)
            for (uint32_t bx = 0; bx < bxs; bx++)
                for (int r = 0; r < 8; r++, n += 16) {
                    int y = by * 8 + r;
                    if (y < h) memcpy(&lin[(size_t)y * pitch + bx * 16], src + n, 16);
                }
        data = lin.data();
    }
    for (int y = 0; y < h && fmt < 8; y++) {
        const uint8_t* row = data + (size_t)y * pitch;
        for (int x = 0; x < w; x++) {
            uint32_t c;
            switch (fmt) {
                case 0: case 1: case 2: { uint16_t v; memcpy(&v, row + 2 * x, 2); c = conv16(fmt, v); break; }
                case 3: memcpy(&c, row + 4 * x, 4); break;
                case 4: c = clut_lookup((row[x / 2] >> ((x & 1) * 4)) & 15); break;
                case 5: c = clut_lookup(row[x]); break;
                case 6: { uint16_t v; memcpy(&v, row + 2 * x, 2); c = clut_lookup(v); break; }
                default: { uint32_t v; memcpy(&v, row + 4 * x, 4); c = clut_lookup(v); break; }
            }
            t->rgba[(size_t)y * w + x] = c;
        }
    }
    if (fmt >= 8) {
        // DXT de la PSP: los índices van antes que los colores dentro de cada bloque.
        const uint8_t* b = src;
        for (int by = 0; by < (h + 3) / 4; by++)
            for (int bx = 0; bx < (w + 3) / 4; bx++) {
                const uint8_t* blk = b; b += fmt == 8 ? 8 : 16;
                const uint8_t* cb = fmt == 8 ? blk : blk;  // DXT1: [idx u32][c0 u16][c1 u16]
                uint32_t idx; uint16_t c0, c1;
                memcpy(&idx, cb, 4); memcpy(&c0, cb + 4, 2); memcpy(&c1, cb + 6, 2);
                uint32_t pal[4]; dxt_color(c0, c1, pal, fmt == 8);
                for (int py = 0; py < 4; py++) for (int px = 0; px < 4; px++) {
                    int x = bx * 4 + px, y = by * 4 + py;
                    if (x >= w || y >= h) continue;
                    uint32_t c = pal[(idx >> (2 * (py * 4 + px))) & 3];
                    if (fmt == 9) { uint64_t a; memcpy(&a, blk + 8, 8); uint32_t av = (a >> (4 * (py * 4 + px))) & 15; c = (c & 0xFFFFFF) | ((av << 4 | av) << 24); }
                    else if (fmt == 10) {
                        const uint8_t* ab = blk + 8; uint8_t a0 = ab[6], a1 = ab[7];
                        uint64_t bits = 0; memcpy(&bits, ab, 6);
                        uint32_t ai = (bits >> (3 * (py * 4 + px))) & 7, av;
                        if (ai == 0) av = a0; else if (ai == 1) av = a1;
                        else if (a0 > a1) av = ((8 - ai) * a0 + (ai - 1) * a1) / 7;
                        else av = ai == 6 ? 0 : ai == 7 ? 255 : ((6 - ai) * a0 + (ai - 1) * a1) / 5;
                        c = (c & 0xFFFFFF) | (av << 24);
                    }
                    t->rgba[(size_t)y * w + x] = c;
                }
            }
    }
    return t;
}

// ---------------- Pases ----------------
static uint32_t cur_fb() { return vram_addr(R[0x9C]); }

// Destinos que dibujó la GPU: su contenido no está en la RAM emulada, solo en la GPU. Si el juego
// después los usa como textura (efectos por render a textura, p. ej. el vapor de las nubes), se toma
// la imagen de la GPU. Se guarda un hash de la VRAM al dibujar: si la CPU escribe ahí después
// (una textura común en la misma dirección), el hash cambia y el destino deja de valer.
struct RtInfo { uint32_t stride, fmt; uint64_t frame; uint64_t ram_hash; };
static std::unordered_map<uint32_t, RtInfo> g_rts;
static uint64_t rt_ram_hash(uint32_t fb) { return fnv(ptr(fb), 1024); }

void flush() {
    if (!g_pass.draws.empty()) {
        g_rts[g_pass.fb] = RtInfo{g_pass.stride, g_pass.fmt, g_frame, rt_ram_hash(g_pass.fb)};
        backend_submit(g_pass);
    }
    g_pass.draws.clear(); g_pass.verts.clear();
    g_pass_serial++;
}

static void begin_draw() {
    uint32_t fb = cur_fb(), stride = R[0x9D] & 0x7FC, fmt = R[0xD2] & 3;
    if (stride == 0) stride = 512;
    if (g_pass.fb != fb || g_pass.stride != stride || g_pass.fmt != fmt) {
        flush();
        g_pass.fb = fb; g_pass.stride = stride; g_pass.fmt = fmt; g_pass.zb = vram_addr(R[0x9E]);
    }
}


static void emit_prim(int prim, std::vector<Vtx>& vs, std::vector<float>& sx, std::vector<float>& sy, bool through);

// Dibuja un PRIM: decodifica, transforma y arma la geometría del pase.
// Direcciones de vértices e índices: se resuelven al recibir VADDR/IADDR (con BASE y el offset de ese
// momento) y cada PRIM las deja apuntando después de lo que leyó, así el PRIM siguiente continúa ahí.
static uint32_t g_vaddr = 0, g_iaddr = 0;

static void do_prim(uint32_t data) {
    int prim = (data >> 16) & 7;
    uint32_t count = data & 0xFFFF;
    if (!count) return;
    g_prims_total++;
    begin_draw();
    VFmt f = parse_vtype(R[0x12]);
    const uint32_t vaddr = g_vaddr, iaddr = g_iaddr;
    if (f.idx) g_iaddr += count * (f.idx == 1 ? 1u : f.idx == 2 ? 2u : 4u);
    else g_vaddr += count * (uint32_t)f.size * (uint32_t)f.nm;
    if (!f.pos) return;
    const bool through = f.through;
    const bool clear = R[0xD3] & 1;
    const bool texen = (R[0x1E] & 1) && !clear;
    const bool lighting = (R[0x17] & 1) && !through && f.nrm;
    const bool depth_clamp = backend_depth_clamp();
    auto tt0 = std::chrono::steady_clock::now();
    Texture* tex = texen ? get_texture() : nullptr;
    g_prof_tex_us += (uint64_t)std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - tt0).count();
    if (tex) tex->pass_serial = g_pass_serial;
    float tw = tex ? (float)tex->w : 1, th = tex ? (float)tex->h : 1;

    // Viewport y offset de pantalla
    float vsx = f24(R[0x42]), vsy = f24(R[0x43]), vsz = f24(R[0x44]);
    float vcx = f24(R[0x45]), vcy = f24(R[0x46]), vcz = f24(R[0x47]);
    float ofx = (R[0x4C] & 0xFFFF) / 16.0f, ofy = (R[0x4D] & 0xFFFF) / 16.0f;
    float W = (float)g_pass.stride, H = (float)kTargetH;
    float su = f24(R[0x48]), sv = f24(R[0x49]), ou = f24(R[0x4A]), ov = f24(R[0x4B]);
    int uvgen = R[0xC0] & 3, uvproj = (R[0xC0] >> 8) & 3;
    bool fog = (R[0x1F] & 1) && !through && !clear;
    float fog_end = f24(R[0xCD]), fog_slope = f24(R[0xCE]);

    std::vector<Vtx> out(count);
    std::vector<float> sx(count), sy(count);
    for (uint32_t i = 0; i < count; i++) {
        uint32_t idx = i;
        if (f.idx == 1) idx = *ptr(iaddr + i);
        else if (f.idx == 2) { uint16_t x; memcpy(&x, ptr(iaddr + 2 * i), 2); idx = x; }
        else if (f.idx == 3) idx = r32(iaddr + 4 * i);
        VIn v = decode_vertex(f, vaddr + idx * (uint32_t)f.size * (uint32_t)f.nm);
        if (!v.has_col) { unpack_rgb(R[0x55], v.col); v.col[3] = (R[0x58] & 0xFF) / 255.f; }
        Vtx& o = out[i];
        o.fog = 1.0f;
        if (through) {
            sx[i] = v.pos[0]; sy[i] = v.pos[1];
            float z = v.pos[2] / 65535.0f;
            o.pos[0] = sx[i] / W * 2 - 1; o.pos[1] = sy[i] / H * 2 - 1; o.pos[2] = z; o.pos[3] = 1;
            o.uv[0] = v.uv[0] / tw; o.uv[1] = v.uv[1] / th;
        } else {
            float mp[3] = {v.pos[0], v.pos[1], v.pos[2]}, mn[3] = {v.nrm[0], v.nrm[1], v.nrm[2]};
            if (f.wt) {   // skinning con hasta 8 matrices de huesos
                float sp[3] = {0, 0, 0}, sn[3] = {0, 0, 0};
                for (int b = 0; b < f.nw; b++) {
                    if (v.w[b] == 0) continue;
                    float tp[3], tn[3]; mul43(g_bone[b], v.pos, 1, tp); mul43(g_bone[b], v.nrm, 0, tn);
                    for (int k = 0; k < 3; k++) { sp[k] += tp[k] * v.w[b]; sn[k] += tn[k] * v.w[b]; }
                }
                memcpy(mp, sp, sizeof mp); memcpy(mn, sn, sizeof mn);
            }
            float wp[3], wn[3], vp[3], clip[4];
            mul43(g_world, mp, 1, wp); mul43(g_world, mn, 0, wn);
            mul43(g_view, wp, 1, vp);
            float vp4[4] = {vp[0], vp[1], vp[2], 1};
            mul44(g_proj, vp4, clip);
            if (lighting) light_vertex(wp, wn, v);
            // Pantalla (lineal en coordenadas de recorte, para que el recorte de Vulkan sea correcto):
            // sx = (x/w)*vsx + vcx - ofx  ->  X = (x*vsx + w*(vcx-ofx)) / W*2 - w
            float cw = clip[3];
            float X = clip[0] * vsx + cw * (vcx - ofx), Y = clip[1] * vsy + cw * (vcy - ofy), Z = clip[2] * vsz + cw * vcz;
            o.pos[0] = X / W * 2 - cw; o.pos[1] = Y / H * 2 - cw; o.pos[2] = Z / 65535.0f; o.pos[3] = cw;
            // La PSP no descarta geometría por profundidad. Sin depthClamp (varias GPU Mali) Vulkan
            // recortaría lo que queda fuera de [0, w] y desaparecerían partes de la escena: se ajusta por vértice.
            if (!depth_clamp && cw > 0) o.pos[2] = std::min(std::max(o.pos[2], 0.0f), cw);
            if (cw != 0) { sx[i] = X / cw; sy[i] = Y / cw; } else { sx[i] = sy[i] = 0; }
            // Coordenadas de textura
            if (uvgen == 0) { o.uv[0] = v.uv[0] * su + ou; o.uv[1] = v.uv[1] * sv + ov; }
            else if (uvgen == 1) {
                float s[3] = {0, 0, 0};
                if (uvproj == 0) memcpy(s, mp, sizeof s);
                else if (uvproj == 1) { s[0] = v.uv[0]; s[1] = v.uv[1]; }
                else { memcpy(s, mn, sizeof s); if (uvproj == 2) { float l = std::sqrt(s[0]*s[0]+s[1]*s[1]+s[2]*s[2]); if (l > 0) for (float& q : s) q /= l; } }
                float st[3]; mul43(g_tgen, s, 1, st);
                float q = st[2] != 0 ? st[2] : 1;
                o.uv[0] = st[0] / q; o.uv[1] = st[1] / q;
            } else {
                // Mapa de entorno: coordenadas a partir de dos luces y la normal
                int l0 = R[0xC1] & 3, l1 = (R[0xC1] >> 8) & 3;
                float n[3] = {wn[0], wn[1], wn[2]}; float nl = std::sqrt(n[0]*n[0]+n[1]*n[1]+n[2]*n[2]); if (nl > 0) for (float& q : n) q /= nl;
                auto ldir = [&](int l, float* L) { L[0] = f24(R[0x63 + 3*l]); L[1] = f24(R[0x64 + 3*l]); L[2] = f24(R[0x65 + 3*l]);
                    float ll = std::sqrt(L[0]*L[0]+L[1]*L[1]+L[2]*L[2]); if (ll > 0) for (int k = 0; k < 3; k++) L[k] /= ll; };
                float A[3], B[3]; ldir(l0, A); ldir(l1, B);
                o.uv[0] = (n[0]*A[0]+n[1]*A[1]+n[2]*A[2] + 1) * 0.5f; o.uv[1] = (n[0]*B[0]+n[1]*B[1]+n[2]*B[2] + 1) * 0.5f;
            }
            if (fog) o.fog = std::clamp((vp[2] + fog_end) * fog_slope, 0.0f, 1.0f);
        }
        o.col = pack_col(v.col);
    }
    emit_prim(prim, out, sx, sy, through);

    // Estado de pixel
    Draw d{};
    d.first = 0; d.count = 0;
    PipeKey& k = d.pipe;
    PushConsts& pc = d.pc;
    k.topo = prim == 0 ? 0 : (prim <= 2 ? 1 : 2);
    if (clear) {
        uint32_t cm = R[0xD3];
        pc.flags = 1u << 5;
        k.color_mask = ((cm >> 8) & 1 ? 0x7 : 0) | ((cm >> 9) & 1 ? 0x8 : 0);
        k.depth_test = 1; k.depth_func = 1; k.depth_write = (cm >> 10) & 1;
        if ((cm >> 9) & 1 && !out.empty()) {   // borra también el stencil, con el alfa del color
            k.stencil = 1; k.st_func = 1; k.st_fail = k.st_zfail = k.st_zpass = 2;
            d.st_ref = out.back().col >> 24; d.st_cmask = 0xFF; d.st_wmask = 0xFF;
        }
    } else {
        if (tex) {
            pc.flags |= 1;
            if (R[0xC9] & 0x100) pc.flags |= 2;
            if (R[0xC9] & 0x10000) pc.flags |= 4;
            pc.tex_func = R[0xC9] & 7;
            d.tex = tex;
            {   // ¿la textura es un destino de render de la GPU?
                uint32_t ta = (R[0xA0] & 0xFFFFF0) | ((R[0xA8] << 8) & 0x0F000000);
                if ((ta & 0x0F800000) == 0x04000000) {
                    uint32_t key = vram_addr(ta);
                    if (key == g_pass.fb && !g_pass.draws.empty()) flush();   // lee lo ya dibujado en este pase
                    auto it = g_rts.find(key);
                    if (it != g_rts.end() && it->second.fmt == (R[0xC3] & 0xF) && g_frame - it->second.frame <= 120 &&
                        it->second.ram_hash == rt_ram_hash(key)) {
                        d.rt_fb = key; d.rt_w = (uint16_t)tex->w; d.rt_h = (uint16_t)tex->h;
                    }
                }
            }
            d.tex_linear = (R[0xC6] >> 8) & 1;
            d.tex_clamp_u = R[0xC7] & 1; d.tex_clamp_v = (R[0xC7] >> 8) & 1;
        }
        if (R[0x22] & 1) { pc.flags |= 8; pc.alpha_test = R[0xDB] & 0xFFFFFF; }
        if (fog) pc.flags |= 16;
        if (R[0x27] & 1) { pc.flags |= 64; pc.color_test = R[0xD8] & 3; pc.color_ref = R[0xD9] & 0xFFFFFF; pc.color_mask = R[0xDA] & 0xFFFFFF; }
        if (R[0x21] & 1) {
            k.blend = 1; k.blend_src = R[0xDF] & 0xF; k.blend_dst = (R[0xDF] >> 4) & 0xF; k.blend_eq = (R[0xDF] >> 8) & 7;
            for (int i = 0; i < 3; i++) { pc.blend_fix_a[i] = ((R[0xE0] >> (8 * i)) & 0xFF) / 255.f; pc.blend_fix_b[i] = ((R[0xE1] >> (8 * i)) & 0xFF) / 255.f; }
            pc.blend_fix_a[3] = pc.blend_fix_b[3] = 1;
            auto kind = [](uint32_t c) -> uint8_t { c &= 0xFFFFFF; return c == 0xFFFFFF ? 1 : c == 0 ? 2 : 0; };
            k.fix_a = kind(R[0xE0]); k.fix_b = kind(R[0xE1]);
            if (k.blend_src == 10 && k.fix_a == 0) pc.flags |= 128;   // FIXA arbitrario: se multiplica en el shader
        }
        if (!through && (R[0x23] & 1)) { k.depth_test = 1; k.depth_func = R[0xDE] & 7; k.depth_write = !(R[0xE7] & 1); }
        else if (through && (R[0x23] & 1)) { k.depth_test = 1; k.depth_func = R[0xDE] & 7; k.depth_write = !(R[0xE7] & 1); }
        uint32_t mrgb = R[0xE8] & 0xFFFFFF, ma = R[0xE9] & 0xFF;
        k.color_mask = ((mrgb & 0xFF) != 0xFF ? 1 : 0) | (((mrgb >> 8) & 0xFF) != 0xFF ? 2 : 0) | (((mrgb >> 16) & 0xFF) != 0xFF ? 4 : 0) | (ma != 0xFF ? 8 : 0);
        // Stencil: LBP marca cada superficie con un número y dibuja las pegatinas solo donde coincide.
        // La máscara de escritura es la del alfa (bits a 1 = protegidos). En 565 no hay stencil.
        if ((R[0x24] & 1) && g_pass.fmt != 0) {
            k.stencil = 1; k.st_func = R[0xDC] & 7;
            k.st_fail = R[0xDD] & 7; k.st_zfail = (R[0xDD] >> 8) & 7; k.st_zpass = (R[0xDD] >> 16) & 7;
            d.st_ref = (R[0xDC] >> 8) & 0xFF; d.st_cmask = (R[0xDC] >> 16) & 0xFF; d.st_wmask = ~ma & 0xFF;
        }
        pc.env_color = R[0xCA] & 0xFFFFFF;
        pc.fog_color = R[0xCF] & 0xFFFFFF;
    }
    d.scissor[0] = R[0xD4] & 0x3FF; d.scissor[1] = (R[0xD4] >> 10) & 0x3FF;
    d.scissor[2] = (R[0xD5] & 0x3FF) + 1; d.scissor[3] = ((R[0xD5] >> 10) & 0x3FF) + 1;
    // Une con el dibujo anterior si el estado es idéntico
    uint32_t added = (uint32_t)out.size();
    if (!added) return;
    if (g_trace) {
        float zmin = 1e9f, zmax = -1e9f, x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f;
        for (uint32_t i = 0; i < added; i++) {
            const Vtx& v = out[i];
            if (v.pos[3] > 0) { float z = v.pos[2] / v.pos[3]; zmin = std::min(zmin, z); zmax = std::max(zmax, z); }
        }
        for (size_t i = 0; i < sx.size(); i++) { x0 = std::min(x0, sx[i]); x1 = std::max(x1, sx[i]); y0 = std::min(y0, sy[i]); y1 = std::max(y1, sy[i]); }
        float u0 = 1e9f, u1 = -1e9f, v0 = 1e9f, v1 = -1e9f;
        for (const Vtx& q : out) { u0 = std::min(u0, q.uv[0]); u1 = std::max(u1, q.uv[0]); v0 = std::min(v0, q.uv[1]); v1 = std::max(v1, q.uv[1]); }
        uint32_t taddr = (R[0xA0] & 0xFFFFF0) | ((R[0xA8] << 8) & 0x0F000000);
        fprintf(g_trace, "%5u p%d n%-4u %s fb%06X  tex(%s%u %08X f%u %ux%u fn%u)  z(%d f%d w%d) %.4f %.4f  bl(%d %d %d %d %06X %06X)  at(%d %06X)  cm%X  [%.0f,%.0f]-[%.0f,%.0f]  zr %u %u  st(%u %06X %06X) cl%06X  vt%06X L%d mu%u c%08X tf%06X  mat(e%06X a%06X d%06X s%06X amb%06X) lt%u%u%u%u  uv[%.3f,%.3f]-[%.3f,%.3f] tm(%.3f %.3f %.3f %.3f) uvg%X\n",
                g_trace_draw++, prim, count, through ? "TH" : "3D", g_pass.fb & 0xFFFFFF,
                tex ? "" : "-", tex ? tex->id : 0, tex ? taddr : 0, R[0xC3] & 0xF, tex ? tex->w : 0, tex ? tex->h : 0, R[0xC9] & 7,
                k.depth_test, k.depth_func, k.depth_write, zmin, zmax,
                k.blend, k.blend_src, k.blend_dst, k.blend_eq, R[0xE0] & 0xFFFFFF, R[0xE1] & 0xFFFFFF,
                (R[0x22] & 1) ? (int)(pc.alpha_test & 7) : -1, (pc.alpha_test >> 8) & 0xFFFF, k.color_mask, x0, y0, x1, y1,
                R[0xD6] & 0xFFFF, R[0xD7] & 0xFFFF, R[0x24] & 1, R[0xDC] & 0xFFFFFF, R[0xDD] & 0xFFFFFF, clear ? (R[0xD3] & 0xFFFFFF) : 0, R[0x12] & 0xFFFFFF, (int)lighting, R[0x53] & 7, out[0].col, R[0xC9] & 0xFFFFFF, R[0x54] & 0xFFFFFF, R[0x55] & 0xFFFFFF, R[0x56] & 0xFFFFFF, R[0x57] & 0xFFFFFF, R[0x5C] & 0xFFFFFF, R[0x18] & 1, R[0x19] & 1, R[0x1A] & 1, R[0x1B] & 1, u0, v0, u1, v1, su, sv, ou, ov, R[0xC0] & 0xFFFF);
        if (tex) trace_texture(tex, taddr, R[0xC3] & 0xF);
    }
    d.first = (uint32_t)g_pass.verts.size(); d.count = added;
    g_pass.verts.insert(g_pass.verts.end(), out.begin(), out.end());
    if (!g_pass.draws.empty()) {
        Draw& p = g_pass.draws.back();
        if (p.pipe == d.pipe && memcmp(&p.pc, &d.pc, sizeof d.pc) == 0 && p.tex == d.tex && p.rt_fb == d.rt_fb && p.tex_linear == d.tex_linear &&
            p.tex_clamp_u == d.tex_clamp_u && p.tex_clamp_v == d.tex_clamp_v && memcmp(p.scissor, d.scissor, sizeof d.scissor) == 0 &&
            p.st_ref == d.st_ref && p.st_cmask == d.st_cmask && p.st_wmask == d.st_wmask &&
            p.first + p.count == d.first) { p.count += d.count; return; }
    }
    g_pass.draws.push_back(d);
}

// Convierte la primitiva de la GE a lista de triángulos/líneas/puntos, con descarte de caras
// y sombreado plano. `vs` se reemplaza por la lista resultante.
static void emit_prim(int prim, std::vector<Vtx>& vs, std::vector<float>& sx, std::vector<float>& sy, bool through) {
    std::vector<Vtx> o;
    const bool flat = !(R[0x50] & 1);
    const bool cull = (R[0x1D] & 1) && !through && !(R[0xD3] & 1);
    const int cullmode = R[0x9B] & 1;
    auto tri = [&](uint32_t a, uint32_t b, uint32_t c, bool rev) {
        if (cull) {
            float area = (sx[b] - sx[a]) * (sy[c] - sy[a]) - (sx[c] - sx[a]) * (sy[b] - sy[a]);
            if (rev) area = -area;
            // Modo 0 (CW) deja las caras con área negativa en pantalla (y hacia abajo); 1 (CCW) las positivas.
            if (cullmode == 0 ? area >= 0 : area <= 0) return;
        }
        Vtx A = vs[a], B = vs[b], C = vs[c];
        if (flat) A.col = B.col = C.col;
        o.push_back(A); o.push_back(B); o.push_back(C);
    };
    size_t n = vs.size();
    switch (prim) {
        case 0: o = vs; break;
        case 1: for (size_t i = 0; i + 1 < n; i += 2) { o.push_back(vs[i]); o.push_back(vs[i + 1]); } break;
        case 2: for (size_t i = 0; i + 1 < n; i++) { o.push_back(vs[i]); o.push_back(vs[i + 1]); } break;
        case 3: for (size_t i = 0; i + 2 < n; i += 3) tri((uint32_t)i, (uint32_t)i + 1, (uint32_t)i + 2, false); break;
        case 4: for (size_t i = 0; i + 2 < n; i++) tri((uint32_t)i, (uint32_t)i + 1, (uint32_t)i + 2, i & 1); break;
        case 5: for (size_t i = 1; i + 1 < n; i++) tri(0, (uint32_t)i, (uint32_t)i + 1, false); break;
        case 6:
            // Rectángulos: dos vértices (esquinas opuestas); color, z y niebla del segundo.
            for (size_t i = 0; i + 1 < n; i += 2) {
                const Vtx& a = vs[i]; const Vtx& b = vs[i + 1];
                auto corner = [&](const Vtx& px, const Vtx& py) {
                    Vtx v = b;
                    v.pos[0] = px.pos[0] / px.pos[3] * b.pos[3]; v.pos[1] = py.pos[1] / py.pos[3] * b.pos[3];
                    v.uv[0] = px.uv[0]; v.uv[1] = py.uv[1];
                    return v;
                };
                Vtx tl = corner(a, a), tr = corner(b, a), bl = corner(a, b), br = corner(b, b);
                o.push_back(tl); o.push_back(tr); o.push_back(bl);
                o.push_back(tr); o.push_back(br); o.push_back(bl);
            }
            break;
    }
    vs.swap(o);
}

// ---------------- Transferencias de bloque ----------------
static void do_transfer() {
    uint32_t src = (R[0xB2] & 0xFFFFF0) | ((R[0xB3] & 0xFF0000) << 8), sw = R[0xB3] & 0x7F8;
    uint32_t dst = (R[0xB4] & 0xFFFFF0) | ((R[0xB5] & 0xFF0000) << 8), dw = R[0xB5] & 0x7F8;
    uint32_t sx = R[0xEB] & 0x3FF, sy = (R[0xEB] >> 10) & 0x3FF, dx = R[0xEC] & 0x3FF, dy = (R[0xEC] >> 10) & 0x3FF;
    uint32_t w = (R[0xEE] & 0x3FF) + 1, h = ((R[0xEE] >> 10) & 0x3FF) + 1;
    uint32_t bpp = (R[0xEA] & 1) ? 4 : 2;
    flush();
    for (uint32_t y = 0; y < h; y++)
        memmove(ptr(dst + ((dy + y) * dw + dx) * bpp), ptr(src + ((sy + y) * sw + sx) * bpp), w * bpp);
}

// ---------------- Comandos ----------------
void exec(uint32_t cmd, uint32_t pc) {
    (void)pc;
    uint32_t op = cmd >> 24, data = cmd & 0xFFFFFF;
    switch (op) {
        case 0x01: R[op] = data; g_vaddr = gpu_rel(data); return;
        case 0x02: R[op] = data; g_iaddr = gpu_rel(data); return;
        case 0x04: R[op] = data; do_prim(data); return;
        case 0x05: case 0x06: {   // curvas Bézier/spline: no implementadas aún
            static bool warned = false; if (!warned) { warned = true; LOGW("ge", "curvas Bézier/spline sin implementar"); }
            return;
        }
        case 0x2A: g_bone_n = data & 0x7F; return;
        case 0x2B: { int i = g_bone_n++; if (i < 96) g_bone[i / 12][i % 12] = f24(data); return; }
        case 0x3A: g_world_n = data & 0xF; return;
        case 0x3B: if (g_world_n < 12) g_world[g_world_n++] = f24(data); return;
        case 0x3C: g_view_n = data & 0xF; return;
        case 0x3D: if (g_view_n < 12) g_view[g_view_n++] = f24(data); return;
        case 0x3E: g_proj_n = data & 0xF; return;
        case 0x3F: if (g_proj_n < 16) g_proj[g_proj_n++] = f24(data); return;
        case 0x40: g_tgen_n = data & 0xF; return;
        case 0x41: if (g_tgen_n < 12) g_tgen[g_tgen_n++] = f24(data); return;
        case 0x2C: case 0x2D: case 0x2E: case 0x2F: case 0x30: case 0x31: case 0x32: case 0x33:
            g_morph[op - 0x2C] = f24(data); R[op] = data; return;
        case 0xC4: {  // LOADCLUT
            uint32_t addr = (R[0xB0] & 0xFFFFF0) | ((R[0xB1] << 8) & 0x0F000000);
            uint32_t bytes = std::min<uint32_t>((data & 0x3F) * 32, sizeof g_clut);
            if (addr) memcpy(g_clut, ptr(addr), bytes);
            R[op] = data; return;
        }
        case 0xEA: R[op] = data; do_transfer(); return;
        case 0x9C: case 0x9D: case 0xD2:
            R[op] = data; return;   // el cambio de framebuffer se detecta al dibujar
        default: R[op] = data; return;
    }
}

void present(uint32_t fb, uint32_t stride, uint32_t fmt) {
    flush();
    g_frame++;
    trace_frame_boundary();
    // Avance rápido: el juego genera cuadros más rápido que el monitor; se muestran como mucho
    // ~60 por segundo reales (con vsync, presentar todos frenaría el avance).
    static uint64_t last_shown = 0;
    if (speed() > 1 && real_us() - last_shown < 16000) { backend_pump_events(); return; }
    last_shown = real_us();
    ui::draw(vram_addr(fb), stride, fmt);   // diálogos del sistema encima del cuadro del juego
    backend_present(vram_addr(fb), stride, fmt);
}

uint64_t prims_total() { return g_prims_total; }
uint64_t g_prof_tex_us = 0;

} // namespace rt::ge
