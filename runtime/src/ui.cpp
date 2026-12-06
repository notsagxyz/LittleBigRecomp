// Diálogos del sistema dibujados por el runtime (diseño y fuente propios).
//
// La fuente es un bitmap de 5x7 hecho a mano para este proyecto. Al crear el atlas se agranda
// 4 veces con Scale2x (dos pasadas), que redondea las diagonales; con filtrado bilineal queda
// legible a cualquier resolución interna.
#include "ui.h"
#include "ge.h"
#include <algorithm>
#include <vector>

namespace rt::ui {

// ---------------- fuente ----------------
// 95 ASCII imprimibles (32..126) + especiales: ™ (2 celdas), cruz, círculo, cuadrado, triángulo.
static const char* const kFont[][7] = {
    {".....", ".....", ".....", ".....", ".....", ".....", "....."}, // ' '
    {"..#..", "..#..", "..#..", "..#..", "..#..", ".....", "..#.."}, // !
    {".#.#.", ".#.#.", ".....", ".....", ".....", ".....", "....."}, // "
    {".#.#.", ".#.#.", "#####", ".#.#.", "#####", ".#.#.", ".#.#."}, // #
    {"..#..", ".####", "#.#..", ".###.", "..#.#", "####.", "..#.."}, // $
    {"##...", "##..#", "...#.", "..#..", ".#...", "#..##", "...##"}, // %
    {".##..", "#..#.", "#.#..", ".#...", "#.#.#", "#..#.", ".##.#"}, // &
    {"..#..", "..#..", ".#...", ".....", ".....", ".....", "....."}, // '
    {"...#.", "..#..", ".#...", ".#...", ".#...", "..#..", "...#."}, // (
    {".#...", "..#..", "...#.", "...#.", "...#.", "..#..", ".#..."}, // )
    {".....", "..#..", "#.#.#", ".###.", "#.#.#", "..#..", "....."}, // *
    {".....", "..#..", "..#..", "#####", "..#..", "..#..", "....."}, // +
    {".....", ".....", ".....", ".....", ".##..", "..#..", ".#..."}, // ,
    {".....", ".....", ".....", "#####", ".....", ".....", "....."}, // -
    {".....", ".....", ".....", ".....", ".....", ".##..", ".##.."}, // .
    {".....", "....#", "...#.", "..#..", ".#...", "#....", "....."}, // /
    {".###.", "#...#", "#..##", "#.#.#", "##..#", "#...#", ".###."}, // 0
    {"..#..", ".##..", "..#..", "..#..", "..#..", "..#..", ".###."}, // 1
    {".###.", "#...#", "....#", "...#.", "..#..", ".#...", "#####"}, // 2
    {"#####", "...#.", "..#..", "...#.", "....#", "#...#", ".###."}, // 3
    {"...#.", "..##.", ".#.#.", "#..#.", "#####", "...#.", "...#."}, // 4
    {"#####", "#....", "####.", "....#", "....#", "#...#", ".###."}, // 5
    {"..##.", ".#...", "#....", "####.", "#...#", "#...#", ".###."}, // 6
    {"#####", "....#", "...#.", "..#..", ".#...", ".#...", ".#..."}, // 7
    {".###.", "#...#", "#...#", ".###.", "#...#", "#...#", ".###."}, // 8
    {".###.", "#...#", "#...#", ".####", "....#", "...#.", ".##.."}, // 9
    {".....", ".##..", ".##..", ".....", ".##..", ".##..", "....."}, // :
    {".....", ".##..", ".##..", ".....", ".##..", "..#..", ".#..."}, // ;
    {"...#.", "..#..", ".#...", "#....", ".#...", "..#..", "...#."}, // <
    {".....", ".....", "#####", ".....", "#####", ".....", "....."}, // =
    {".#...", "..#..", "...#.", "....#", "...#.", "..#..", ".#..."}, // >
    {".###.", "#...#", "....#", "...#.", "..#..", ".....", "..#.."}, // ?
    {".###.", "#...#", "....#", ".##.#", "#.#.#", "#.#.#", ".###."}, // @
    {".###.", "#...#", "#...#", "#####", "#...#", "#...#", "#...#"}, // A
    {"####.", "#...#", "#...#", "####.", "#...#", "#...#", "####."}, // B
    {".###.", "#...#", "#....", "#....", "#....", "#...#", ".###."}, // C
    {"###..", "#..#.", "#...#", "#...#", "#...#", "#..#.", "###.."}, // D
    {"#####", "#....", "#....", "####.", "#....", "#....", "#####"}, // E
    {"#####", "#....", "#....", "####.", "#....", "#....", "#...."}, // F
    {".###.", "#...#", "#....", "#.###", "#...#", "#...#", ".####"}, // G
    {"#...#", "#...#", "#...#", "#####", "#...#", "#...#", "#...#"}, // H
    {".###.", "..#..", "..#..", "..#..", "..#..", "..#..", ".###."}, // I
    {"..###", "...#.", "...#.", "...#.", "...#.", "#..#.", ".##.."}, // J
    {"#...#", "#..#.", "#.#..", "##...", "#.#..", "#..#.", "#...#"}, // K
    {"#....", "#....", "#....", "#....", "#....", "#....", "#####"}, // L
    {"#...#", "##.##", "#.#.#", "#.#.#", "#...#", "#...#", "#...#"}, // M
    {"#...#", "#...#", "##..#", "#.#.#", "#..##", "#...#", "#...#"}, // N
    {".###.", "#...#", "#...#", "#...#", "#...#", "#...#", ".###."}, // O
    {"####.", "#...#", "#...#", "####.", "#....", "#....", "#...."}, // P
    {".###.", "#...#", "#...#", "#...#", "#.#.#", "#..#.", ".##.#"}, // Q
    {"####.", "#...#", "#...#", "####.", "#.#..", "#..#.", "#...#"}, // R
    {".####", "#....", "#....", ".###.", "....#", "....#", "####."}, // S
    {"#####", "..#..", "..#..", "..#..", "..#..", "..#..", "..#.."}, // T
    {"#...#", "#...#", "#...#", "#...#", "#...#", "#...#", ".###."}, // U
    {"#...#", "#...#", "#...#", "#...#", "#...#", ".#.#.", "..#.."}, // V
    {"#...#", "#...#", "#...#", "#.#.#", "#.#.#", "#.#.#", ".#.#."}, // W
    {"#...#", "#...#", ".#.#.", "..#..", ".#.#.", "#...#", "#...#"}, // X
    {"#...#", "#...#", ".#.#.", "..#..", "..#..", "..#..", "..#.."}, // Y
    {"#####", "....#", "...#.", "..#..", ".#...", "#....", "#####"}, // Z
    {".###.", ".#...", ".#...", ".#...", ".#...", ".#...", ".###."}, // [
    {".....", "#....", ".#...", "..#..", "...#.", "....#", "....."}, // backslash
    {".###.", "...#.", "...#.", "...#.", "...#.", "...#.", ".###."}, // ]
    {"..#..", ".#.#.", "#...#", ".....", ".....", ".....", "....."}, // ^
    {".....", ".....", ".....", ".....", ".....", ".....", "#####"}, // _
    {".#...", "..#..", "...#.", ".....", ".....", ".....", "....."}, // `
    {".....", ".....", ".###.", "....#", ".####", "#...#", ".####"}, // a
    {"#....", "#....", "#.##.", "##..#", "#...#", "#...#", "####."}, // b
    {".....", ".....", ".###.", "#....", "#....", "#...#", ".###."}, // c
    {"....#", "....#", ".##.#", "#..##", "#...#", "#...#", ".####"}, // d
    {".....", ".....", ".###.", "#...#", "#####", "#....", ".###."}, // e
    {"..##.", ".#..#", ".#...", "###..", ".#...", ".#...", ".#..."}, // f
    {".....", ".####", "#...#", "#...#", ".####", "....#", ".###."}, // g
    {"#....", "#....", "#.##.", "##..#", "#...#", "#...#", "#...#"}, // h
    {"..#..", ".....", ".##..", "..#..", "..#..", "..#..", ".###."}, // i
    {"...#.", ".....", "..##.", "...#.", "...#.", "#..#.", ".##.."}, // j
    {"#....", "#....", "#..#.", "#.#..", "##...", "#.#..", "#..#."}, // k
    {".##..", "..#..", "..#..", "..#..", "..#..", "..#..", ".###."}, // l
    {".....", ".....", "##.#.", "#.#.#", "#.#.#", "#...#", "#...#"}, // m
    {".....", ".....", "#.##.", "##..#", "#...#", "#...#", "#...#"}, // n
    {".....", ".....", ".###.", "#...#", "#...#", "#...#", ".###."}, // o
    {".....", ".....", "####.", "#...#", "####.", "#....", "#...."}, // p
    {".....", ".....", ".##.#", "#..##", ".####", "....#", "....#"}, // q
    {".....", ".....", "#.##.", "##..#", "#....", "#....", "#...."}, // r
    {".....", ".....", ".###.", "#....", ".###.", "....#", "####."}, // s
    {".#...", ".#...", "###..", ".#...", ".#...", ".#..#", "..##."}, // t
    {".....", ".....", "#...#", "#...#", "#...#", "#..##", ".##.#"}, // u
    {".....", ".....", "#...#", "#...#", "#...#", ".#.#.", "..#.."}, // v
    {".....", ".....", "#...#", "#...#", "#.#.#", "#.#.#", ".#.#."}, // w
    {".....", ".....", "#...#", ".#.#.", "..#..", ".#.#.", "#...#"}, // x
    {".....", ".....", "#...#", "#...#", ".####", "....#", ".###."}, // y
    {".....", ".....", "#####", "...#.", "..#..", ".#...", "#####"}, // z
    {"...#.", "..#..", "..#..", ".#...", "..#..", "..#..", "...#."}, // {
    {"..#..", "..#..", "..#..", "..#..", "..#..", "..#..", "..#.."}, // |
    {".#...", "..#..", "..#..", "...#.", "..#..", "..#..", ".#..."}, // }
    {".....", ".....", ".#...", "#.#.#", "...#.", ".....", "....."}, // ~
    {"#####", "..#..", "..#..", "..#..", ".....", ".....", "....."}, // 95: ™ (T)
    {"#...#", "##.##", "#.#.#", "#...#", ".....", ".....", "....."}, // 96: ™ (M)
    {".....", "#...#", ".#.#.", "..#..", ".#.#.", "#...#", "....."}, // 97: cruz
    {".....", ".###.", "#...#", "#...#", "#...#", ".###.", "....."}, // 98: círculo
    {".....", "#####", "#...#", "#...#", "#...#", "#####", "....."}, // 99: cuadrado
    {".....", "..#..", ".#.#.", ".#.#.", "#...#", "#####", "....."}, // 100: triángulo
};
constexpr int kGlyphs = sizeof kFont / sizeof kFont[0];
constexpr int kCellW = 8, kCellH = 11, kCols = 16, kUp = 4;   // celda base y factor del atlas
constexpr int kTM_T = 95, kTM_M = 96, kCross = 97, kCircle = 98;

// Minúsculas con descendente: 9 filas (la línea base es la fila 6).
struct Desc { char c; const char* rows[9]; };
static const Desc kDesc[] = {
    {'g', {".....", ".....", ".####", "#...#", "#...#", "#...#", ".####", "....#", ".###."}},
    {'j', {"...#.", ".....", "..##.", "...#.", "...#.", "...#.", "...#.", "#..#.", ".##.."}},
    {'p', {".....", ".....", "####.", "#...#", "#...#", "#...#", "####.", "#....", "#...."}},
    {'q', {".....", ".....", ".####", "#...#", "#...#", "#...#", ".####", "....#", "....#"}},
    {'y', {".....", ".....", "#...#", "#...#", "#...#", "#...#", ".####", "....#", ".###."}},
    {',', {".....", ".....", ".....", ".....", ".....", ".##..", ".##..", "..#..", ".#..."}},
};

static ge::Texture g_atlas;

// Scale2x sobre una imagen binaria.
static std::vector<uint8_t> scale2x(const std::vector<uint8_t>& s, int w, int h) {
    std::vector<uint8_t> d((size_t)w * h * 4);
    auto at = [&](int x, int y) -> uint8_t { return (x < 0 || y < 0 || x >= w || y >= h) ? 0 : s[(size_t)y * w + x]; };
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            uint8_t P = at(x, y), A = at(x, y - 1), B = at(x + 1, y), C = at(x - 1, y), D = at(x, y + 1);
            uint8_t e0 = (C == A && C != D && A != B) ? A : P;
            uint8_t e1 = (A == B && A != C && B != D) ? B : P;
            uint8_t e2 = (D == C && D != B && C != A) ? C : P;
            uint8_t e3 = (B == D && B != A && D != C) ? D : P;
            size_t o = (size_t)(2 * y) * (2 * w) + 2 * x;
            d[o] = e0; d[o + 1] = e1; d[o + 2 * w] = e2; d[o + 2 * w + 1] = e3;
        }
    return d;
}

static void build_atlas() {
    if (!g_atlas.rgba.empty()) return;
    int rows = (kGlyphs + kCols - 1) / kCols;
    int w = kCols * kCellW, h = rows * kCellH;
    std::vector<uint8_t> bits((size_t)w * h, 0);
    for (int g = 0; g < kGlyphs; g++) {
        int cx = (g % kCols) * kCellW + 1, cy = (g / kCols) * kCellH + 1;
        const char* const* rows = kFont[g];
        int nrows = 7;
        for (auto& d : kDesc) if (g == d.c - 32) { rows = d.rows; nrows = 9; }
        for (int y = 0; y < nrows; y++)
            for (int x = 0; x < 5; x++)
                if (rows[y][x] == '#') bits[(size_t)(cy + y) * w + cx + x] = 1;
    }
    auto b2 = scale2x(bits, w, h);
    auto b4 = scale2x(b2, w * 2, h * 2);
    g_atlas.w = w * kUp; g_atlas.h = h * kUp;
    g_atlas.rgba.resize(b4.size());
    for (size_t i = 0; i < b4.size(); i++) g_atlas.rgba[i] = b4[i] ? 0xFFFFFFFFu : 0x00FFFFFFu;
    g_atlas.id = 0xFFFFFFFFu; g_atlas.version = 1; g_atlas.hash = 1;
}

// UTF-8 -> índices de glifo (los acentos se aproximan a la letra base).
static void to_glyphs(const std::string& s, std::vector<int>& out) {
    static const char kLatin1[] = "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYPsaaaaaaaceeeeiiiidnooooo/ouuuuypy";
    for (size_t i = 0; i < s.size();) {
        uint32_t c = (uint8_t)s[i], n = 1;
        if (c >= 0xF0) { c &= 7; n = 4; } else if (c >= 0xE0) { c &= 15; n = 3; } else if (c >= 0xC0) { c &= 31; n = 2; }
        for (uint32_t k = 1; k < n && i + k < s.size(); k++) c = (c << 6) | ((uint8_t)s[i + k] & 0x3F);
        i += n;
        if (c == '\n') { out.push_back(-1); continue; }
        if (c == '\t') c = ' ';
        if (c >= 32 && c < 127) out.push_back((int)c - 32);
        else if (c == 0x2122) { out.push_back(kTM_T); out.push_back(kTM_M); }
        else if (c >= 0xC0 && c <= 0xFF) out.push_back(kLatin1[c - 0xC0] - 32);
        else if (c == 0xBF) out.push_back('?' - 32);
        else if (c == 0xA1) out.push_back('!' - 32);
        else if (c == 0xA9) out.push_back('c' - 32);
        else if (c == 0xAE) out.push_back('r' - 32);
        else if (c == 0xAB || c == 0xBB || c == 0x201C || c == 0x201D) out.push_back('"' - 32);
        else if (c == 0x2018 || c == 0x2019) out.push_back('\'' - 32);
        else if (c == 0x2013 || c == 0x2014) out.push_back('-' - 32);
        else if (c == 0x2026) { for (int k = 0; k < 3; k++) out.push_back('.' - 32); }
        else if (c >= 32) out.push_back('?' - 32);
    }
}

// ---------------- estado ----------------
static MsgBox g_box;
static bool g_open = false;
static int g_choice = 1;          // 1 sí, 0 no
static bool g_armed = false;      // hasta soltar todo lo que estaba apretado al abrir
static uint32_t g_prev = 0;
static int g_frames = 0;
static int g_toast_frames = 0;      // cuadros que le quedan al aviso
static std::string g_toast_text;

struct Words { const char *yes, *no, *ok, *back, *enter; };
static const Words& words(int lang) {
    static const Words en{"Yes", "No", "OK", "Back", "Enter"}, fr{"Oui", "Non", "OK", "Retour", "Valider"},
        es{"S\xC3\xAD", "No", "Aceptar", "Volver", "Aceptar"}, de{"Ja", "Nein", "OK", "Zur\xC3\xBC" "ck", "OK"},
        it{"S\xC3\xAC", "No", "OK", "Indietro", "Conferma"}, nl{"Ja", "Nee", "OK", "Terug", "OK"},
        pt{"Sim", "N\xC3\xA3o", "OK", "Voltar", "Confirmar"};
    switch (lang) { case 2: return fr; case 3: return es; case 4: return de; case 5: return it; case 6: return nl; case 7: return pt; default: return en; }
}

void toast(ToastKind kind, uint32_t language) {
    (void)kind;
    static const char* kSaved[8] = {"Saved", "Saved", "Sauvegardé", "Guardado", "Gespeichert", "Salvato", "Opgeslagen", "Salvo"};
    g_toast_text = kSaved[language < 8 ? language : 1];
    g_toast_frames = 75;
}
void toast_text(const std::string& text) { g_toast_text = text; g_toast_frames = 120; }

static bool g_panel = false;
static std::string g_panel_title, g_panel_body;
void panel(const std::string& title, const std::string& body) { g_panel = true; g_panel_title = title; g_panel_body = body; }
void panel_close() { g_panel = false; }

void open(const MsgBox& m) {
    g_box = m; g_open = true; g_armed = false; g_frames = 0;
    g_choice = m.default_no ? 0 : 1;
    g_prev = g_input_buttons();
}
void close() { g_open = false; }
bool is_open() { return g_open; }

Result update() {
    if (!g_open) return Result::Pending;
    constexpr uint32_t CROSS = 0x4000, CIRCLE = 0x2000, LEFT = 0x80, RIGHT = 0x20;
    uint32_t b = g_input_buttons();
    uint32_t pressed = b & ~g_prev;
    g_prev = b;
    if (!g_armed) { if (!(b & (CROSS | CIRCLE))) g_armed = true; return Result::Pending; }
    uint32_t okb = g_box.swap ? CROSS : CIRCLE, cancelb = g_box.swap ? CIRCLE : CROSS;
    if (g_box.yesno) {
        if (pressed & LEFT) g_choice = 1;
        if (pressed & RIGHT) g_choice = 0;
    }
    if ((pressed & cancelb) && g_box.cancel) return Result::Cancel;
    if ((pressed & okb) && (g_box.yesno || g_box.ok)) return g_choice ? Result::Yes : Result::No;
    return Result::Pending;
}

// ---------------- dibujo ----------------
namespace {
struct Builder {
    ge::Pass pass;
    float W, H;
    uint32_t alpha_mul = 255;
    void vtx(float x, float y, float u, float v, uint32_t col) {
        ge::Vtx o{};
        o.pos[0] = x / W * 2 - 1; o.pos[1] = y / H * 2 - 1; o.pos[2] = 0; o.pos[3] = 1;
        o.uv[0] = u; o.uv[1] = v; o.fog = 1;
        uint32_t a = ((col >> 24) * alpha_mul) / 255;
        o.col = (col & 0xFFFFFF) | (a << 24);
        pass.verts.push_back(o);
    }
    void quad(float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1, uint32_t col) {
        vtx(x0, y0, u0, v0, col); vtx(x1, y0, u1, v0, col); vtx(x0, y1, u0, v1, col);
        vtx(x1, y0, u1, v0, col); vtx(x1, y1, u1, v1, col); vtx(x0, y1, u0, v1, col);
    }
    void begin(bool textured) {
        ge::Draw d{};
        d.pipe.topo = 2; d.pipe.blend = 1; d.pipe.blend_src = 2; d.pipe.blend_dst = 3; d.pipe.color_mask = 0x7;
        if (textured) { d.pc.flags = 1 | 2; d.pc.tex_func = 0; d.tex = &g_atlas; d.tex_linear = 1; d.tex_clamp_u = d.tex_clamp_v = 1; }
        d.first = (uint32_t)pass.verts.size();
        d.scissor[0] = 0; d.scissor[1] = 0; d.scissor[2] = (int)W; d.scissor[3] = (int)H;
        pass.draws.push_back(d);
    }
    void end() { auto& d = pass.draws.back(); d.count = (uint32_t)pass.verts.size() - d.first; }
    void rect(float x0, float y0, float x1, float y1, uint32_t col) { quad(x0, y0, x1, y1, 0, 0, 1, 1, col); }
    void frame(float x0, float y0, float x1, float y1, float t, uint32_t col) {
        rect(x0, y0, x1, y0 + t, col); rect(x0, y1 - t, x1, y1, col);
        rect(x0, y0 + t, x0 + t, y1 - t, col); rect(x1 - t, y0 + t, x1, y1 - t, col);
    }
    // Texto: u = tamaño de un píxel de la fuente en píxeles de la PSP.
    void glyph(int g, float x, float y, float u, uint32_t col) {
        float aw = (float)g_atlas.w, ah = (float)g_atlas.h;
        int cx = (g % kCols) * kCellW, cy = (g / kCols) * kCellH;
        quad(x - u, y - u, x - u + kCellW * u, y - u + kCellH * u,
             cx * kUp / aw, cy * kUp / ah, (cx + kCellW) * kUp / aw, (cy + kCellH) * kUp / ah, col);
    }
    void text(const std::vector<int>& gs, float x, float y, float u, uint32_t col) {
        for (int g : gs) { if (g >= 0) glyph(g, x, y, u, col); x += 6 * u; }
    }
};

constexpr uint32_t rgba(uint32_t r, uint32_t g, uint32_t b, uint32_t a = 255) { return r | g << 8 | b << 16 | a << 24; }
float text_w(const std::vector<int>& gs, float u) { return gs.empty() ? 0 : (6.0f * gs.size() - 1) * u; }
std::vector<int> G(const std::string& s) { std::vector<int> v; to_glyphs(s, v); return v; }

// Corta en líneas que entren en `maxw`, respetando los saltos de línea del texto.
std::vector<std::vector<int>> wrap(const std::vector<int>& gs, float u, float maxw) {
    std::vector<std::vector<int>> lines;
    size_t maxc = std::max<size_t>(1, (size_t)((maxw + u) / (6 * u)));
    std::vector<int> cur;
    size_t i = 0;
    auto push = [&] { while (!cur.empty() && cur.back() == 0) cur.pop_back(); lines.push_back(cur); cur.clear(); };
    while (i < gs.size()) {
        if (gs[i] == -1) { push(); i++; continue; }
        size_t j = i;   // palabra [i, j)
        while (j < gs.size() && gs[j] != 0 && gs[j] != -1) j++;
        size_t wl = j - i;
        size_t need = cur.empty() ? wl : cur.size() + 1 + wl;
        if (!cur.empty() && need > maxc) push();
        if (!cur.empty()) cur.push_back(0);
        for (size_t k = i; k < j; k++) { if (cur.size() >= maxc) push(); cur.push_back(gs[k]); }
        i = j;
        while (i < gs.size() && gs[i] == 0) i++;
    }
    if (!cur.empty()) push();
    return lines;
}
} // namespace

void draw(uint32_t fb, uint32_t stride, uint32_t fmt) {
    if ((!g_open && !g_panel && g_toast_frames <= 0) || !ge::backend_active()) return;
    build_atlas();
    Builder B;
    B.pass.fb = fb; B.pass.stride = stride ? stride : 512; B.pass.fmt = fmt;
    B.W = (float)B.pass.stride; B.H = (float)ge::kTargetH;
    if (g_panel) {   // panel del runtime (remapeo): título y texto centrados
        const float PX0 = 56, PX1 = 424, pad = 14, u = 1.5f, lh = 10 * u;
        auto title = G(g_panel_title);
        auto lines = wrap(G(g_panel_body), u, PX1 - PX0 - 2 * pad);
        float ph = pad + 22 + lines.size() * lh + pad;
        float py0 = (272 - ph) / 2, py1 = py0 + ph;
        B.begin(false);
        B.rect(0, 0, 480, 272, rgba(0, 0, 0, 170));
        B.rect(PX0, py0, PX1, py1, rgba(22, 26, 34, 240));
        B.rect(PX0, py0, PX1, py0 + 3, rgba(240, 176, 48));
        B.frame(PX0, py0, PX1, py1, 1, rgba(200, 208, 220, 160));
        B.end();
        B.begin(true);
        B.text(title, 240 - text_w(title, 2.0f) / 2, py0 + pad, 2.0f, rgba(240, 176, 48));
        float ty = py0 + pad + 26;
        for (auto& l : lines) { B.text(l, 240 - text_w(l, u) / 2, ty, u, rgba(240, 242, 246)); ty += lh; }
        B.end();
    }
    if (g_toast_frames > 0) {   // aviso en la esquina inferior derecha, con desvanecido
        g_toast_frames--;
        B.alpha_mul = (uint32_t)std::min(255, g_toast_frames * 16);
        auto gl = G(g_toast_text);
        float u = 1.25f, w = text_w(gl, u) + 24, x1 = 470, x0 = x1 - w, y0 = 238, y1 = 260;
        B.begin(false);
        B.rect(x0, y0, x1, y1, rgba(22, 26, 34, 220));
        B.rect(x0, y0, x0 + 3, y1, rgba(240, 176, 48));
        B.end();
        B.begin(true);
        B.text(gl, x0 + 14, y0 + 7, u, rgba(240, 242, 246));
        B.end();
        B.alpha_mul = 255;
    }
    if (!g_open) { ge::backend_submit(B.pass); return; }
    g_frames++;
    B.alpha_mul = (uint32_t)std::min(255, g_frames * 32);   // aparición gradual (~8 cuadros)
    const Words& w = words(g_box.language);

    // Medidas: panel centrado en 480x272.
    const float PX0 = 36, PX1 = 444, pad = 16;
    float u = 2.0f;
    auto body = G(g_box.text);
    std::vector<std::vector<int>> lines;
    for (float tryu : {2.0f, 1.5f, 1.25f, 1.0f}) {
        u = tryu;
        lines = wrap(body, u, PX1 - PX0 - 2 * pad);
        if (lines.size() * (10 * u) <= 150) break;
    }
    const float lh = 10 * u;
    const bool buttons = g_box.yesno || g_box.ok;
    float ph = pad + lines.size() * lh + (buttons ? 34 : 6) + 22;
    float py0 = std::max(8.0f, (272 - ph) / 2), py1 = py0 + ph;

    // Fondos (sin textura)
    B.begin(false);
    B.rect(0, 0, 480, 272, rgba(0, 0, 0, 150));
    B.rect(PX0, py0, PX1, py1, rgba(22, 26, 34, 235));
    B.rect(PX0, py0, PX1, py0 + 3, rgba(240, 176, 48));
    B.frame(PX0, py0, PX1, py1, 1, rgba(200, 208, 220, 160));
    B.rect(PX0 + pad, py1 - 24, PX1 - pad, py1 - 23, rgba(200, 208, 220, 70));
    float by = py0 + pad + lines.size() * lh + 8;
    struct Btn { float x0, x1; bool sel; std::vector<int> label; };
    std::vector<Btn> btns;
    if (buttons) {
        std::vector<std::vector<int>> labels;
        if (g_box.yesno) { labels.push_back(G(w.yes)); labels.push_back(G(w.no)); }
        else labels.push_back(G(g_box.ok_label.empty() ? w.ok : g_box.ok_label));
        const float bw = 96, gap = 16;
        float total = labels.size() * bw + (labels.size() - 1) * gap, x = 240 - total / 2;
        for (size_t i = 0; i < labels.size(); i++, x += bw + gap) {
            bool sel = g_box.yesno ? ((i == 0) == (g_choice == 1)) : true;
            btns.push_back({x, x + bw, sel, labels[i]});
            B.rect(x, by, x + bw, by + 20, sel ? rgba(240, 176, 48, 230) : rgba(60, 66, 80, 200));
            if (!sel) B.frame(x, by, x + bw, by + 20, 1, rgba(200, 208, 220, 90));
        }
    }
    B.end();

    // Texto
    B.begin(true);
    float ty = py0 + pad;
    for (auto& l : lines) { B.text(l, 240 - text_w(l, u) / 2, ty, u, rgba(240, 242, 246)); ty += lh; }
    for (auto& b : btns) {
        float bu = 1.5f;
        B.text(b.label, (b.x0 + b.x1) / 2 - text_w(b.label, bu) / 2, by + 10 - 3.5f * bu, bu, b.sel ? rgba(20, 22, 28) : rgba(230, 232, 238));
    }
    // Indicaciones de botones abajo a la derecha
    float hu = 1.25f, hy = py1 - 17, hx = PX1 - pad;
    auto hint = [&](int icon, uint32_t icol, const std::string& label) {
        auto gl = G(label);
        hx -= text_w(gl, hu);
        B.text(gl, hx, hy, hu, rgba(210, 214, 222));
        hx -= 6 * hu + 4;
        B.glyph(icon, hx, hy, hu, icol);
        hx -= 12;
    };
    int okicon = g_box.swap ? kCross : kCircle, cancelicon = g_box.swap ? kCircle : kCross;
    uint32_t okcol = g_box.swap ? rgba(140, 170, 255) : rgba(255, 120, 120), cancelcol = g_box.swap ? rgba(255, 120, 120) : rgba(140, 170, 255);
    if (g_box.cancel) hint(cancelicon, cancelcol, g_box.cancel_label.empty() ? w.back : g_box.cancel_label);
    if (buttons) hint(okicon, okcol, w.enter);
    B.end();

    ge::backend_submit(B.pass);
}

} // namespace rt::ui

namespace rt::ui {
// Texto centrado en (cx, cy) con alto aproximado h, para dibujos en pantalla (controles táctiles).
void overlay_text(ge::Pass& p, const std::string& s, float cx, float cy, float h, uint32_t col, float W, float H) {
    if (!ge::backend_active()) return;
    build_atlas();
    Builder B;
    B.pass = std::move(p);
    B.W = W; B.H = H;
    auto gs = G(s);
    float u = h / 7.0f;
    B.begin(true);
    B.text(gs, cx - text_w(gs, u) / 2, cy - 3.5f * u, u, col);
    B.end();
    p = std::move(B.pass);
}
}

namespace rt::ui {
// Rectángulo liso (sin textura) para dibujos en pantalla.
void overlay_rect(ge::Pass& p, float x0, float y0, float x1, float y1, uint32_t col, float W, float H) {
    if (!ge::backend_active()) return;
    Builder B;
    B.pass = std::move(p);
    B.W = W; B.H = H;
    B.begin(false);
    B.rect(x0, y0, x1, y1, col);
    B.end();
    p = std::move(B.pass);
}
}
