// Controles táctiles (ver touch.h y notes/Plan/Controles.md).
//
// Todo se mide en píxeles de la pantalla final (W x H del swapchain) a partir del lado corto (H), así
// el tamaño físico es parecido en cualquier teléfono. Las figuras son texturas generadas acá (círculo,
// anillo, símbolos △○✕□, flecha); los rótulos usan la fuente de ui.cpp.
#include "touch.h"
#include "input.h"
#include "ge.h"
#include "ui.h"
#include "rt.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>
#include <map>
#include <mutex>
#include <vector>

namespace rt::touch {
using namespace rt::input;

namespace {

// ---- opciones ----
#ifdef __ANDROID__
int g_mode = 2;          // 0 apagado, 1 siempre, 2 automático (se oculta con mando)
#else
int g_mode = 0;          // en PC solo si se pide (touch=1): el mouse hace de dedo para probar
#endif
int g_opacity = 55;      // %
int g_size = 100;        // % del tamaño base

// ---- estado (los eventos llegan en el hilo de la ventana; el juego lee desde el suyo) ----
std::mutex g_mu;
float g_W = 1280, g_H = 720;     // último tamaño de pantalla dibujado
int g_pads = 0;
uint64_t g_last_touch_ms = 0;    // para mostrarlos de nuevo al tocar con un mando conectado

enum Kind { None, Stick, Dpad, Face, Rect };
struct Finger {
    Kind kind = None;
    float x = 0, y = 0;          // posición actual
    float ox = 0, oy = 0;        // centro del stick (flotante: donde se apoyó el dedo)
    uint32_t bits = 0;           // botones que aprieta este dedo
};
std::map<SDL_FingerID, Finger> g_fingers;

// ---- disposición (se recalcula con el tamaño de pantalla) ----
struct Layout {
    float u;                       // unidad = alto * tamaño
    float stick_x, stick_y, stick_r, knob_r;
    float dpad_x, dpad_y, dpad_r;
    float face_x, face_y, face_off, face_r;
    struct Box { float x0, y0, x1, y1; uint32_t bit; const char* label; } boxes[4];
};
Layout layout(float W, float H) {
    Layout L;
    float u = H * g_size / 100.0f;
    L.u = u;
    L.stick_r = 0.14f * u; L.knob_r = 0.065f * u;
    L.stick_x = 0.06f * u + L.stick_r + 0.02f * W; L.stick_y = H - 0.05f * u - L.stick_r;
    L.dpad_r = 0.11f * u;
    L.dpad_x = L.stick_x; L.dpad_y = L.stick_y - L.stick_r - 0.08f * u - L.dpad_r;
    L.face_r = 0.058f * u; L.face_off = 0.105f * u;
    L.face_x = W - 0.02f * W - 0.06f * u - L.face_off - L.face_r; L.face_y = H - 0.08f * u - L.face_off - L.face_r;
    float bw = 0.20f * u, bh = 0.085f * u, m = 0.03f * u;
    L.boxes[0] = {m + 0.02f * W, m, m + 0.02f * W + bw, m + bh, LTRIG, "L"};
    L.boxes[1] = {W - m - 0.02f * W - bw, m, W - m - 0.02f * W, m + bh, RTRIG, "R"};
    float sw = 0.17f * u, sh = 0.065f * u, gap = 0.04f * u;
    L.boxes[2] = {W / 2 - gap / 2 - sw, H - m - sh, W / 2 - gap / 2, H - m, SELECT, "SELECT"};
    L.boxes[3] = {W / 2 + gap / 2, H - m - sh, W / 2 + gap / 2 + sw, H - m, START, "START"};
    return L;
}

// Botones de la cara: arriba △, derecha ○, abajo ✕, izquierda □.
const float kFaceDx[4] = {0, 1, 0, -1}, kFaceDy[4] = {-1, 0, 1, 0};
const uint32_t kFaceBit[4] = {TRIANGLE, CIRCLE, CROSS, SQUARE};

uint32_t face_hit(const Layout& L, float x, float y) {
    float best = 1e9f; int bi = -1;
    for (int i = 0; i < 4; i++) {
        float dx = x - (L.face_x + kFaceDx[i] * L.face_off), dy = y - (L.face_y + kFaceDy[i] * L.face_off);
        float d = dx * dx + dy * dy;
        if (d < best) { best = d; bi = i; }
    }
    float reach = L.face_off + L.face_r * 1.6f;
    float cx = x - L.face_x, cy = y - L.face_y;
    if (bi < 0 || cx * cx + cy * cy > reach * reach) return 0;
    return kFaceBit[bi];
}
uint32_t dpad_hit(const Layout& L, float x, float y, bool started_here) {
    float dx = x - L.dpad_x, dy = y - L.dpad_y, r = std::sqrt(dx * dx + dy * dy);
    if (!started_here && r > L.dpad_r * 1.4f) return 0;
    if (r < L.dpad_r * 0.2f) return 0;          // centro muerto
    uint32_t b = 0;
    float t = 0.38f * r;                        // diagonales: ~22° alrededor de cada eje
    if (dx > t) b |= RIGHT; if (dx < -t) b |= LEFT;
    if (dy > t) b |= DOWN;  if (dy < -t) b |= UP;
    return b;
}
const Layout::Box* box_hit(const Layout& L, float x, float y) {
    for (auto& b : L.boxes) {
        float px = (b.x1 - b.x0) * 0.2f, py = (b.y1 - b.y0) * 0.35f;
        if (x >= b.x0 - px && x <= b.x1 + px && y >= b.y0 - py && y <= b.y1 + py) return &b;
    }
    return nullptr;
}
bool in_stick_zone(const Layout& L, float x, float y) {
    return x < g_W * 0.45f && y > L.dpad_y + L.dpad_r * 1.2f;
}

bool visible_locked() {
    if (g_mode == 0) return false;
    if (g_mode == 1) return true;
    return g_pads == 0 || SDL_GetTicks() - g_last_touch_ms < 8000;
}

void finger_update(Finger& f, bool first) {
    Layout L = layout(g_W, g_H);
    switch (f.kind) {
        case Dpad: f.bits = dpad_hit(L, f.x, f.y, true); break;
        case Face: { uint32_t b = face_hit(L, f.x, f.y); if (b || first) f.bits = b; break; }   // al salirse queda el último
        case Rect: { const Layout::Box* b = box_hit(L, f.x, f.y); f.bits = b ? b->bit : 0; break; }
        default: break;
    }
}

// ---- figuras (texturas generadas una vez) ----
enum Shape { SDisc, SRing, STri, SCirc, SCross, SSquare, SArrow, SPill, SCount };
ge::Texture g_tex[SCount];

float seg_dist(float px, float py, float ax, float ay, float bx, float by) {
    float vx = bx - ax, vy = by - ay, wx = px - ax, wy = py - ay;
    float t = std::clamp((wx * vx + wy * vy) / (vx * vx + vy * vy), 0.0f, 1.0f);
    float dx = wx - t * vx, dy = wy - t * vy;
    return std::sqrt(dx * dx + dy * dy);
}
// Cobertura de cada figura en coordenadas -1..1 (4x4 muestras por texel: bordes suaves).
float shape_cov(int s, float x, float y) {
    float r = std::sqrt(x * x + y * y);
    const float lw = 0.13f;   // grosor de los trazos
    switch (s) {
        case SDisc: return r <= 0.96f;
        case SRing: return r <= 0.96f && r >= 0.84f;
        case SCirc: return std::fabs(r - 0.55f) <= lw / 2;
        case SCross: return seg_dist(x, y, -0.5f, -0.5f, 0.5f, 0.5f) <= lw / 2 || seg_dist(x, y, -0.5f, 0.5f, 0.5f, -0.5f) <= lw / 2;
        case SSquare: { float m = std::max(std::fabs(x), std::fabs(y)); return std::fabs(m - 0.45f) <= lw / 2; }
        case STri: {
            const float ax = 0, ay = -0.55f, bx = 0.58f, by = 0.45f, cx = -0.58f, cy = 0.45f;
            return std::min({seg_dist(x, y, ax, ay, bx, by), seg_dist(x, y, bx, by, cx, cy), seg_dist(x, y, cx, cy, ax, ay)}) <= lw / 2;
        }
        case SArrow: {   // flecha hacia arriba, rellena
            if (y < -0.6f || y > 0.45f) return 0;
            float half = (y + 0.6f) / 1.05f * 0.6f;
            return std::fabs(x) <= half;
        }
        case SPill: {    // rectángulo redondeado, relación 2:1 (x en -1..1, y en -0.5..0.5 de la textura)
            float ax = std::max(std::fabs(x) - 0.5f, 0.0f), ay = std::fabs(y) * 2;   // y -1..1 -> 0..1 alto
            return std::sqrt(ax * ax * 4 + ay * ay) <= 0.98f;
        }
    }
    return 0;
}
void build_shapes() {
    static bool done = false;
    if (done) return;
    done = true;
    for (int s = 0; s < SCount; s++) {
        ge::Texture& t = g_tex[s];
        t.w = 128; t.h = s == SPill ? 64 : 128;
        t.rgba.assign((size_t)t.w * t.h, 0);
        for (uint32_t py = 0; py < t.h; py++) for (uint32_t px = 0; px < t.w; px++) {
            float cov = 0;
            for (int sy = 0; sy < 4; sy++) for (int sx = 0; sx < 4; sx++) {
                float x = ((px + (sx + 0.5f) / 4) / t.w) * 2 - 1;
                float y = ((py + (sy + 0.5f) / 4) / t.h) * 2 - 1;
                if (s == SPill) y *= 0.5f;
                cov += shape_cov(s, x, y);
            }
            uint32_t a = (uint32_t)std::lround(cov / 16 * 255);
            t.rgba[(size_t)py * t.w + px] = 0x00FFFFFFu | a << 24;
        }
        t.hash = 0x70C4000000000000ull + s;   // identidad fija para el caché del backend
        t.id = 0xFFF00 + s; t.version = 1;
    }
}

constexpr uint32_t rgba(uint32_t r, uint32_t g, uint32_t b, uint32_t a) { return r | g << 8 | b << 16 | a << 24; }

struct Painter {
    ge::Pass& p; float W, H;
    void sprite(Shape s, float cx, float cy, float hw, float hh, uint32_t col, float rot = 0) {
        ge::Draw d{};
        d.pipe.topo = 2; d.pipe.blend = 1; d.pipe.blend_src = 2; d.pipe.blend_dst = 3; d.pipe.color_mask = 0x7;
        d.pc.flags = 1 | 2; d.pc.tex_func = 0;
        d.tex = &g_tex[s]; d.tex_linear = 1; d.tex_clamp_u = d.tex_clamp_v = 1;
        d.first = (uint32_t)p.verts.size(); d.count = 6;
        d.scissor[0] = 0; d.scissor[1] = 0; d.scissor[2] = (int)W; d.scissor[3] = (int)H;
        float c = std::cos(rot), sn = std::sin(rot);
        auto v = [&](float lx, float ly, float u, float vv) {
            ge::Vtx o{};
            float x = cx + lx * c - ly * sn, y = cy + lx * sn + ly * c;
            o.pos[0] = x / W * 2 - 1; o.pos[1] = y / H * 2 - 1; o.pos[2] = 0; o.pos[3] = 1;
            o.uv[0] = u; o.uv[1] = vv; o.col = col; o.fog = 1;
            p.verts.push_back(o);
        };
        v(-hw, -hh, 0, 0); v(hw, -hh, 1, 0); v(-hw, hh, 0, 1);
        v(hw, -hh, 1, 0); v(hw, hh, 1, 1); v(-hw, hh, 0, 1);
        p.draws.push_back(d);
    }
};

void draw_overlay(ge::Pass& p, uint32_t W, uint32_t H) {
    std::lock_guard<std::mutex> lk(g_mu);
    g_W = (float)W; g_H = (float)H;
    if (!visible_locked()) return;
    build_shapes();
    Layout L = layout(g_W, g_H);
    uint32_t held = 0; const Finger* stick = nullptr;
    for (auto& [id, f] : g_fingers) { held |= f.bits; if (f.kind == Stick) stick = &f; }
    const uint32_t A = (uint32_t)(g_opacity * 255 / 100);
    auto col = [&](bool on, uint32_t r, uint32_t g, uint32_t b) { return rgba(r, g, b, on ? std::min(255u, A + 90) : A); };
    const uint32_t base = rgba(20, 22, 30, A * 2 / 3);
    Painter P{p, g_W, g_H};

    // stick: base fija (o donde se apoyó el dedo) y perilla
    float sx = stick ? stick->ox : L.stick_x, sy = stick ? stick->oy : L.stick_y;
    P.sprite(SDisc, sx, sy, L.stick_r, L.stick_r, base);
    P.sprite(SRing, sx, sy, L.stick_r, L.stick_r, col(stick, 230, 232, 240));
    float kx = sx, ky = sy;
    if (stick) {
        float dx = stick->x - sx, dy = stick->y - sy, r = std::sqrt(dx * dx + dy * dy);
        float k = r > L.stick_r ? L.stick_r / r : 1;
        kx += dx * k; ky += dy * k;
    }
    P.sprite(SDisc, kx, ky, L.knob_r, L.knob_r, col(stick, 230, 232, 240));

    // cruceta: cuatro flechas
    P.sprite(SDisc, L.dpad_x, L.dpad_y, L.dpad_r * 1.05f, L.dpad_r * 1.05f, base);
    const uint32_t dbit[4] = {UP, RIGHT, DOWN, LEFT};
    for (int i = 0; i < 4; i++) {
        float ax = L.dpad_x + kFaceDx[i] * L.dpad_r * 0.58f, ay = L.dpad_y + kFaceDy[i] * L.dpad_r * 0.58f;
        P.sprite(SArrow, ax, ay, L.dpad_r * 0.36f, L.dpad_r * 0.36f, col(held & dbit[i], 230, 232, 240), i * 1.5707963f);
    }

    // △○✕□ con los colores de la PSP
    const Shape sym[4] = {STri, SCirc, SCross, SSquare};
    const uint32_t sc[4][3] = {{80, 220, 170}, {255, 105, 105}, {130, 170, 255}, {240, 140, 210}};
    for (int i = 0; i < 4; i++) {
        float bx = L.face_x + kFaceDx[i] * L.face_off, by = L.face_y + kFaceDy[i] * L.face_off;
        bool on = held & kFaceBit[i];
        P.sprite(SDisc, bx, by, L.face_r, L.face_r, on ? rgba(60, 64, 80, std::min(255u, A + 90)) : base);
        P.sprite(SRing, bx, by, L.face_r, L.face_r, col(on, 200, 204, 214));
        P.sprite(sym[i], bx, by, L.face_r * 0.8f, L.face_r * 0.8f, col(on, sc[i][0], sc[i][1], sc[i][2]));
    }

    // L, R, SELECT, START
    for (auto& b : L.boxes) {
        bool on = held & b.bit;
        float cx = (b.x0 + b.x1) / 2, cy = (b.y0 + b.y1) / 2, hw = (b.x1 - b.x0) / 2, hh = (b.y1 - b.y0) / 2;
        P.sprite(SPill, cx, cy, hw, hh, on ? rgba(60, 64, 80, std::min(255u, A + 90)) : base);
        ui::overlay_text(p, b.label, cx, cy, hh * 0.75f, col(on, 230, 232, 240), g_W, g_H);
    }
}

uint16_t stick_value(const Finger& f) {
    Layout L = layout(g_W, g_H);
    float dx = (f.x - f.ox) / L.stick_r, dy = (f.y - f.oy) / L.stick_r;
    float r = std::sqrt(dx * dx + dy * dy);
    if (r > 1) { dx /= r; dy /= r; r = 1; }
    if (r < 0.12f) return 0x8080;   // zona muerta
    float k = (r - 0.12f) / 0.88f / r;
    dx *= k; dy *= k;
    auto to8 = [](float v) { return (uint16_t)std::clamp((int)std::lround(128 + v * 127.5f), 0, 255); };
    return (uint16_t)(to8(dx) | to8(dy) << 8);
}

} // namespace

// ---- dibujo compartido (menú de inicio) ----
// Rectángulo redondeado en 9 partes con la textura del disco: esquinas = cuartos del disco, bordes y
// centro = su interior estirado. Un solo draw.
void round_rect(ge::Pass& p, float x0, float y0, float x1, float y1, float r, uint32_t col, float W, float H) {
    build_shapes();
    r = std::min({r, (x1 - x0) / 2, (y1 - y0) / 2});
    ge::Draw d{};
    d.pipe.topo = 2; d.pipe.blend = 1; d.pipe.blend_src = 2; d.pipe.blend_dst = 3; d.pipe.color_mask = 0x7;
    d.pc.flags = 1 | 2; d.pc.tex_func = 0;
    d.tex = &g_tex[SDisc]; d.tex_linear = 1; d.tex_clamp_u = d.tex_clamp_v = 1;
    d.first = (uint32_t)p.verts.size();
    d.scissor[0] = 0; d.scissor[1] = 0; d.scissor[2] = (int)W; d.scissor[3] = (int)H;
    // el disco llega a 0.96 del radio: se compensa para que el borde quede justo en x0/x1
    const float e = 0.02f;
    const float xs[4] = {x0, x0 + r, x1 - r, x1}, ys[4] = {y0, y0 + r, y1 - r, y1};
    const float us[4] = {e, 0.5f, 0.5f, 1 - e};
    auto v = [&](float x, float y, float u, float vv) {
        ge::Vtx o{};
        o.pos[0] = x / W * 2 - 1; o.pos[1] = y / H * 2 - 1; o.pos[2] = 0; o.pos[3] = 1;
        o.uv[0] = u; o.uv[1] = vv; o.col = col; o.fog = 1;
        p.verts.push_back(o);
    };
    for (int j = 0; j < 3; j++) for (int i = 0; i < 3; i++) {
        if (xs[i + 1] <= xs[i] || ys[j + 1] <= ys[j]) continue;
        v(xs[i], ys[j], us[i], us[j]); v(xs[i + 1], ys[j], us[i + 1], us[j]); v(xs[i], ys[j + 1], us[i], us[j + 1]);
        v(xs[i + 1], ys[j], us[i + 1], us[j]); v(xs[i + 1], ys[j + 1], us[i + 1], us[j + 1]); v(xs[i], ys[j + 1], us[i], us[j + 1]);
    }
    d.count = (uint32_t)p.verts.size() - d.first;
    if (d.count) p.draws.push_back(d);
}

void disc(ge::Pass& p, float cx, float cy, float r, uint32_t col, float W, float H) {
    build_shapes();
    Painter{p, W, H}.sprite(SDisc, cx, cy, r, r, col);
}

// Flecha rellena; rot en radianes (0 = hacia arriba).
void arrow(ge::Pass& p, float cx, float cy, float size, float rot, uint32_t col, float W, float H) {
    build_shapes();
    Painter{p, W, H}.sprite(SArrow, cx, cy, size, size, col, rot);
}

void init() {
    if (g_mode == 1) {
        // PC: el mouse genera eventos táctiles (un dedo) para probar los controles
        SDL_SetHint(SDL_HINT_MOUSE_TOUCH_EVENTS, "1");
    }
    ge::g_screen_overlay = draw_overlay;
}

int mode() { std::lock_guard<std::mutex> lk(g_mu); return g_mode; }
void set_mode(int m) {
    std::lock_guard<std::mutex> lk(g_mu);
    g_mode = std::clamp(m, 0, 2);
#ifndef __ANDROID__
    SDL_SetHint(SDL_HINT_MOUSE_TOUCH_EVENTS, g_mode == 1 ? "1" : "0");
#endif
    g_fingers.clear();
}

void set_gamepads(int n) { std::lock_guard<std::mutex> lk(g_mu); g_pads = n; }

bool handle_event(const SDL_Event& e) {
    if (e.type != SDL_EVENT_FINGER_DOWN && e.type != SDL_EVENT_FINGER_MOTION && e.type != SDL_EVENT_FINGER_UP &&
        e.type != SDL_EVENT_FINGER_CANCELED)
        return false;
    std::lock_guard<std::mutex> lk(g_mu);
    if (g_mode == 0) return true;
    const SDL_FingerID id = e.tfinger.fingerID;
    const float x = e.tfinger.x * g_W, y = e.tfinger.y * g_H;
    if (e.type == SDL_EVENT_FINGER_UP || e.type == SDL_EVENT_FINGER_CANCELED) { g_fingers.erase(id); return true; }
    if (e.type == SDL_EVENT_FINGER_DOWN) {
        bool was_hidden = !visible_locked();
        g_last_touch_ms = SDL_GetTicks();
        if (was_hidden) return true;          // el primer toque solo los muestra
        Layout L = layout(g_W, g_H);
        Finger f; f.x = x; f.y = y;
        if (box_hit(L, x, y)) f.kind = Rect;
        else if (dpad_hit(L, x, y, false)) f.kind = Dpad;
        else if (face_hit(L, x, y)) f.kind = Face;
        else if (in_stick_zone(L, x, y)) {
            f.kind = Stick;
            // stick flotante: el centro queda donde se apoyó el dedo (dentro de la pantalla)
            f.ox = std::clamp(x, L.stick_r, g_W - L.stick_r); f.oy = std::clamp(y, L.stick_r, g_H - L.stick_r);
        }
        if (f.kind == None) return true;
        finger_update(f, true);
        g_fingers[id] = f;
        return true;
    }
    auto it = g_fingers.find(id);   // movimiento
    if (it == g_fingers.end()) return true;
    g_last_touch_ms = SDL_GetTicks();
    it->second.x = x; it->second.y = y;
    finger_update(it->second, false);
    return true;
}

uint32_t buttons() {
    std::lock_guard<std::mutex> lk(g_mu);
    uint32_t b = 0;
    for (auto& [id, f] : g_fingers) b |= f.bits;
    return b;
}

bool analog(uint16_t& out) {
    std::lock_guard<std::mutex> lk(g_mu);
    for (auto& [id, f] : g_fingers)
        if (f.kind == Stick) { out = stick_value(f); return true; }
    return false;
}

bool config_set(const std::string& k, const std::string& v) {
    int iv = atoi(v.c_str());
    if (k == "touch") { g_mode = v == "auto" ? 2 : (iv ? 1 : 0); return true; }
    if (k == "touch_opacity") { g_opacity = std::clamp(iv, 10, 100); return true; }
    if (k == "touch_size") { g_size = std::clamp(iv, 50, 200); return true; }
    return false;
}

std::string config_lines() {
    return "# Controles táctiles: touch = auto (se ocultan con un mando), 1 (siempre; en PC el mouse hace de dedo) o 0.\n"
           "touch=" + std::string(g_mode == 2 ? "auto" : g_mode == 1 ? "1" : "0") + "\n"
           "touch_opacity=" + std::to_string(g_opacity) + "\n"
           "touch_size=" + std::to_string(g_size) + "\n";
}

}
