// Controles (SDL3): teclado y mandos -> sceCtrl. Ver input.h y notes/Plan/Controles.md.
//
// - Asignación por POSICIÓN (SDL_GAMEPAD_BUTTON_SOUTH/EAST/WEST/NORTH), no por la letra impresa:
//   el botón de abajo es ✕ en cualquier mando (Xbox, GameSir, Nintendo, PlayStation).
// - Hotplug: SDL_EVENT_GAMEPAD_ADDED/REMOVED con el juego corriendo; todos los mandos se suman.
// - GameSir X5 Lite: se reconoce por el VID USB de GameSir (0x3537) o por el nombre.
// - Remapeo: F6 o el botón Home/Guide abre un asistente que pide cada botón de la PSP.
#include "input.h"
#include "rt.h"
#include "ui.h"
#include "ge.h"
#include "touch.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <sstream>
#include <vector>

namespace rt::input {

namespace {

struct Psp { const char* key; const char* label; uint32_t bit; };
constexpr Psp kPsp[] = {
    {"cross", "Cruz (X)", CROSS}, {"circle", "Circulo (O)", CIRCLE}, {"square", "Cuadrado", SQUARE},
    {"triangle", "Triangulo", TRIANGLE}, {"l", "L", LTRIG}, {"r", "R", RTRIG}, {"start", "START", START},
    {"select", "SELECT", SELECT}, {"up", "Arriba", UP}, {"down", "Abajo", DOWN}, {"left", "Izquierda", LEFT},
    {"right", "Derecha", RIGHT},
};
constexpr int kN = sizeof(kPsp) / sizeof(kPsp[0]);

enum Kind { Button, AxisPos, AxisNeg };
struct PadBind { int kind, code; bool operator==(const PadBind& o) const { return kind == o.kind && code == o.code; } };

struct Map {
    std::vector<PadBind> pad[kN];
    std::vector<int> keys[kN];
    std::vector<int> stick[4];  // teclas del analógico: arriba, abajo, izquierda, derecha (WASD)
    std::vector<int> turbo;     // avance rápido mientras se mantiene (Tab)
    int turbo_speed = 4;
    int deadzone = 20;          // % del recorrido del stick
    bool right_stick = false;   // analógico de la PSP desde el stick derecho
};

Map defaults() {
    Map m;
    auto P = [&](int i, std::initializer_list<PadBind> b) { m.pad[i] = b; };
    auto K = [&](int i, std::initializer_list<int> k) { m.keys[i] = k; };
    P(0, {{Button, SDL_GAMEPAD_BUTTON_SOUTH}}); P(1, {{Button, SDL_GAMEPAD_BUTTON_EAST}});
    P(2, {{Button, SDL_GAMEPAD_BUTTON_WEST}});  P(3, {{Button, SDL_GAMEPAD_BUTTON_NORTH}});
    P(4, {{Button, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER}, {AxisPos, SDL_GAMEPAD_AXIS_LEFT_TRIGGER}});
    P(5, {{Button, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER}, {AxisPos, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER}});
    P(6, {{Button, SDL_GAMEPAD_BUTTON_START}}); P(7, {{Button, SDL_GAMEPAD_BUTTON_BACK}});
    P(8, {{Button, SDL_GAMEPAD_BUTTON_DPAD_UP}}); P(9, {{Button, SDL_GAMEPAD_BUTTON_DPAD_DOWN}});
    P(10, {{Button, SDL_GAMEPAD_BUTTON_DPAD_LEFT}}); P(11, {{Button, SDL_GAMEPAD_BUTTON_DPAD_RIGHT}});
    // Teclado de PC: WASD mueve (analógico), botones en la mano derecha (K salta), flechas = cruceta.
    K(0, {SDL_SCANCODE_K, SDL_SCANCODE_SPACE}); K(1, {SDL_SCANCODE_L}); K(2, {SDL_SCANCODE_J}); K(3, {SDL_SCANCODE_I});
    K(4, {SDL_SCANCODE_Q}); K(5, {SDL_SCANCODE_E}); K(6, {SDL_SCANCODE_RETURN, SDL_SCANCODE_AC_BACK}); K(7, {SDL_SCANCODE_BACKSPACE, SDL_SCANCODE_RSHIFT});
    K(8, {SDL_SCANCODE_UP}); K(9, {SDL_SCANCODE_DOWN}); K(10, {SDL_SCANCODE_LEFT}); K(11, {SDL_SCANCODE_RIGHT});
    m.stick[0] = {SDL_SCANCODE_W}; m.stick[1] = {SDL_SCANCODE_S}; m.stick[2] = {SDL_SCANCODE_A}; m.stick[3] = {SDL_SCANCODE_D};
    m.turbo = {SDL_SCANCODE_TAB};
    return m;
}
Map& map() { static Map m = defaults(); return m; }

struct Pad { SDL_JoystickID id; SDL_Gamepad* g; bool gamesir; std::string name; };
std::vector<Pad> g_pads;
bool g_ready = false;

constexpr int kAxisPress = 16384;   // gatillo o eje a mitad de recorrido = botón apretado

// ---- asistente de remapeo ----
struct Remap {
    bool on = false;
    int step = 0;
    uint64_t step_start = 0;
    Map backup;
} g_rm;

bool is_gamesir(SDL_Gamepad* g, const char* name) {
    if (SDL_GetGamepadVendor(g) == 0x3537) return true;
    std::string n = name ? name : "";
    std::transform(n.begin(), n.end(), n.begin(), ::tolower);
    return n.find("gamesir") != std::string::npos;
}

const char* pad_kind(SDL_Gamepad* g, bool gamesir) {
    if (gamesir) return "GameSir (Xbox)";
    switch (SDL_GetGamepadType(g)) {
        case SDL_GAMEPAD_TYPE_XBOX360: return "Xbox 360";
        case SDL_GAMEPAD_TYPE_XBOXONE: return "Xbox";
        case SDL_GAMEPAD_TYPE_PS3: case SDL_GAMEPAD_TYPE_PS4: case SDL_GAMEPAD_TYPE_PS5: return "PlayStation";
        case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO:
        case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR: return "Switch";
        default: return "genérico";
    }
}

void add_pad(SDL_JoystickID id) {
    for (auto& p : g_pads) if (p.id == id) return;
    SDL_Gamepad* g = SDL_OpenGamepad(id);
    if (!g) { LOGW("input", "no se pudo abrir el mando %u: %s", (unsigned)id, SDL_GetError()); return; }
    const char* name = SDL_GetGamepadName(g);
    Pad p{id, g, is_gamesir(g, name), name ? name : "Mando"};
    g_pads.push_back(p);
    touch::set_gamepads((int)g_pads.size());
    LOGI("input", "mando conectado: \"%s\" VID %04X PID %04X tipo %s (%zu en total)", p.name.c_str(),
         SDL_GetGamepadVendor(g), SDL_GetGamepadProduct(g), pad_kind(g, p.gamesir), g_pads.size());
    ui::toast_text(std::string("Mando ") + pad_kind(g, p.gamesir) + " conectado");
}

void remove_pad(SDL_JoystickID id) {
    for (size_t i = 0; i < g_pads.size(); i++) {
        if (g_pads[i].id != id) continue;
        LOGI("input", "mando desconectado: \"%s\"", g_pads[i].name.c_str());
        ui::toast_text(g_pads[i].gamesir ? "GameSir X5 Lite desconectado" : "Mando desconectado");
        SDL_CloseGamepad(g_pads[i].g);
        g_pads.erase(g_pads.begin() + i);
        touch::set_gamepads((int)g_pads.size());
        return;
    }
}

bool pad_bind_down(SDL_Gamepad* g, const PadBind& b) {
    switch (b.kind) {
        case Button: return SDL_GetGamepadButton(g, (SDL_GamepadButton)b.code);
        case AxisPos: return SDL_GetGamepadAxis(g, (SDL_GamepadAxis)b.code) > kAxisPress;
        case AxisNeg: return SDL_GetGamepadAxis(g, (SDL_GamepadAxis)b.code) < -kAxisPress;
    }
    return false;
}

// ---- nombres para lbp.ini ----
std::string bind_name(const PadBind& b) {
    if (b.kind == Button) { const char* s = SDL_GetGamepadStringForButton((SDL_GamepadButton)b.code); return s ? s : "?"; }
    const char* s = SDL_GetGamepadStringForAxis((SDL_GamepadAxis)b.code);
    return std::string(s ? s : "?") + (b.kind == AxisPos ? "+" : "-");
}
bool parse_bind(std::string s, PadBind& out) {
    if (s.empty()) return false;
    char last = s.back();
    if (last == '+' || last == '-') {
        s.pop_back();
        SDL_GamepadAxis a = SDL_GetGamepadAxisFromString(s.c_str());
        if (a == SDL_GAMEPAD_AXIS_INVALID) return false;
        out = {last == '+' ? AxisPos : AxisNeg, a};
        return true;
    }
    SDL_GamepadButton b = SDL_GetGamepadButtonFromString(s.c_str());
    if (b == SDL_GAMEPAD_BUTTON_INVALID) return false;
    out = {Button, b};
    return true;
}
std::vector<std::string> split(const std::string& v) {
    std::vector<std::string> out; std::stringstream ss(v); std::string t;
    while (std::getline(ss, t, ',')) { while (!t.empty() && t.front() == ' ') t.erase(0, 1); while (!t.empty() && t.back() == ' ') t.pop_back(); if (!t.empty()) out.push_back(t); }
    return out;
}

// ---- remapeo ----
void remap_show() {
    std::string body = std::string("Pulsa el boton o tecla para:\n\n") + kPsp[g_rm.step].label +
                       "\n\n(" + std::to_string(g_rm.step + 1) + " de " + std::to_string(kN) +
                       ")   F5 / Home: dejar como esta   Esc: cancelar";
    ui::panel("Configurar controles", body);
}
void remap_next() {
    if (++g_rm.step >= kN) {
        g_rm.on = false;
        ui::panel_close();
        ui::toast_text("Controles guardados");
        LOGI("input", "remapeo terminado");
        ge::config_save();
        return;
    }
    g_rm.step_start = SDL_GetTicks();
    remap_show();
}
void remap_assign_pad(PadBind b) {
    Map& m = map();
    for (auto& v : m.pad) v.erase(std::remove(v.begin(), v.end(), b), v.end());
    m.pad[g_rm.step] = {b};
    LOGI("input", "remapeo: %s <- mando %s", kPsp[g_rm.step].key, bind_name(b).c_str());
    remap_next();
}
void remap_assign_key(int sc) {
    Map& m = map();
    for (auto& v : m.keys) v.erase(std::remove(v.begin(), v.end(), sc), v.end());
    for (auto& v : m.stick) v.erase(std::remove(v.begin(), v.end(), sc), v.end());
    m.turbo.erase(std::remove(m.turbo.begin(), m.turbo.end(), sc), m.turbo.end());
    m.keys[g_rm.step] = {sc};
    LOGI("input", "remapeo: %s <- tecla %s", kPsp[g_rm.step].key, SDL_GetScancodeName((SDL_Scancode)sc));
    remap_next();
}

} // namespace

void init() {
    if (g_ready) return;
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    if (!SDL_WasInit(SDL_INIT_GAMEPAD) && !SDL_InitSubSystem(SDL_INIT_GAMEPAD)) {
        LOGW("input", "SDL gamepad: %s", SDL_GetError());
        return;
    }
    g_ready = true;
    int n = 0;
    SDL_JoystickID* ids = SDL_GetGamepads(&n);
    for (int i = 0; i < n; i++) add_pad(ids[i]);
    SDL_free(ids);
    if (!n) LOGI("input", "sin mandos conectados (teclado activo; se detectan al enchufarlos)");
    if (getenv("LBP_TEST_REMAP")) start_remap();   // diagnóstico: ver el asistente sin teclado
}

void handle_event(const SDL_Event& e) {
    if (touch::handle_event(e)) return;
    switch (e.type) {
        case SDL_EVENT_GAMEPAD_ADDED: add_pad(e.gdevice.which); return;
        case SDL_EVENT_GAMEPAD_REMOVED: remove_pad(e.gdevice.which); return;
        default: break;
    }
    if (!g_rm.on) {
        if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat && e.key.scancode == SDL_SCANCODE_ESCAPE) {
            if (skip_videos()) ui::toast_text("Video salteado");
            return;
        }
        if ((e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && e.gbutton.button == SDL_GAMEPAD_BUTTON_GUIDE) ||
            (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat && e.key.scancode == SDL_SCANCODE_F6))
            start_remap();
        return;
    }
    // asistente activo
    if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat) {
        if (e.key.scancode == SDL_SCANCODE_ESCAPE) {
            map() = g_rm.backup; g_rm.on = false; ui::panel_close(); ui::toast_text("Remapeo cancelado");
            return;
        }
        if (e.key.scancode == SDL_SCANCODE_F6) { remap_next(); return; }
        if (e.key.scancode >= SDL_SCANCODE_F1 && e.key.scancode <= SDL_SCANCODE_F12) return;
        remap_assign_key(e.key.scancode);
    } else if (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
        if (e.gbutton.button == SDL_GAMEPAD_BUTTON_GUIDE) { remap_next(); return; }
        remap_assign_pad({Button, e.gbutton.button});
    } else if (e.type == SDL_EVENT_GAMEPAD_AXIS_MOTION && std::abs((int)e.gaxis.value) > 24000) {
        remap_assign_pad({e.gaxis.value > 0 ? AxisPos : AxisNeg, e.gaxis.axis});
    }
}

void update() {
    // diagnóstico: LBP_SKIP_VIDEO_AT=N salta el video que se esté viendo a los N segundos
    static const double skip_at = getenv("LBP_SKIP_VIDEO_AT") ? atof(getenv("LBP_SKIP_VIDEO_AT")) : -1;
    static bool skipped = false;
    if (skip_at >= 0 && !skipped && now_us() > skip_at * 1e6) { skipped = true; LOGI("input", "LBP_SKIP_VIDEO_AT: %d videos", skip_videos()); }
    // avance rápido mientras se mantiene la tecla (Tab)
    if (SDL_WasInit(SDL_INIT_VIDEO)) {
        const bool* k = SDL_GetKeyboardState(nullptr);
        bool t = false;
        for (int sc : map().turbo) t = t || k[sc];
        t = t && !g_rm.on;
        static bool prev = false;   // solo al cambiar: así LBP_SPEED (diagnóstico) no se pisa
        if (t != prev) {
            prev = t;
            set_speed(t ? std::max(2, map().turbo_speed) : 1);
            LOGI("input", "avance rápido %s", t ? "activado" : "desactivado");
        }
    }
    if (g_rm.on && SDL_GetTicks() - g_rm.step_start > 10000) remap_next();   // sin respuesta: se deja como está
}

void start_remap() {
    if (g_rm.on) return;
    g_rm.on = true; g_rm.step = 0; g_rm.backup = map(); g_rm.step_start = SDL_GetTicks();
    LOGI("input", "remapeo iniciado");
    remap_show();
}
bool remapping() { return g_rm.on; }

uint32_t buttons() {
    if (g_rm.on) return 0;      // el juego no ve lo que se pulsa al configurar
    const Map& m = map();
    uint32_t b = 0;
    if (SDL_WasInit(SDL_INIT_VIDEO)) {
        const bool* k = SDL_GetKeyboardState(nullptr);
        for (int i = 0; i < kN; i++) for (int sc : m.keys[i]) if (k[sc]) b |= kPsp[i].bit;
    }
    for (auto& p : g_pads)
        for (int i = 0; i < kN; i++)
            for (auto& bd : m.pad[i]) if (pad_bind_down(p.g, bd)) { b |= kPsp[i].bit; break; }
    b |= touch::buttons();
    return b;
}

uint16_t analog() {
    if (g_rm.on) return 0x8080;
    const Map& m = map();
    float dz = std::clamp(m.deadzone, 0, 90) / 100.0f;
    for (auto& p : g_pads) {
        SDL_GamepadAxis ax = m.right_stick ? SDL_GAMEPAD_AXIS_RIGHTX : SDL_GAMEPAD_AXIS_LEFTX;
        SDL_GamepadAxis ay = m.right_stick ? SDL_GAMEPAD_AXIS_RIGHTY : SDL_GAMEPAD_AXIS_LEFTY;
        float x = SDL_GetGamepadAxis(p.g, ax) / 32767.0f, y = SDL_GetGamepadAxis(p.g, ay) / 32767.0f;
        float r = std::sqrt(x * x + y * y);
        if (r <= dz) continue;
        // zona muerta radial con reescalado: fuera de la zona muerta el recorrido es 0..1 completo
        float s = std::min(1.0f, (r - dz) / (1 - dz)) / r;
        x *= s; y *= s;
        auto to8 = [](float v) { return (uint16_t)std::clamp((int)std::lround(128 + v * 127.5f), 0, 255); };
        return (uint16_t)(to8(x) | (to8(y) << 8));
    }
    { uint16_t t; if (touch::analog(t) && t != 0x8080) return t; }
    // teclado (WASD): recorrido completo, diagonales normalizadas
    if (SDL_WasInit(SDL_INIT_VIDEO)) {
        const bool* k = SDL_GetKeyboardState(nullptr);
        auto any = [&](const std::vector<int>& v) { for (int sc : v) if (k[sc]) return true; return false; };
        float x = (any(m.stick[3]) ? 1.0f : 0.0f) - (any(m.stick[2]) ? 1.0f : 0.0f);
        float y = (any(m.stick[1]) ? 1.0f : 0.0f) - (any(m.stick[0]) ? 1.0f : 0.0f);
        if (x != 0 || y != 0) {
            if (x != 0 && y != 0) { x *= 0.7071f; y *= 0.7071f; }
            auto to8 = [](float v) { return (uint16_t)std::clamp((int)std::lround(128 + v * 127.5f), 0, 255); };
            return (uint16_t)(to8(x) | (to8(y) << 8));
        }
    }
    return 0x8080;
}

bool config_set(const std::string& key, const std::string& value) {
    Map& m = map();
    auto keys = [&](std::vector<int>& out) {
        out.clear();
        for (auto& t : split(value)) {
            SDL_Scancode sc = SDL_GetScancodeFromName(t.c_str());
            if (sc != SDL_SCANCODE_UNKNOWN) out.push_back(sc); else LOGW("input", "lbp.ini: %s: tecla desconocida \"%s\"", key.c_str(), t.c_str());
        }
        return true;
    };
    static const char* kStick[4] = {"key_stick_up", "key_stick_down", "key_stick_left", "key_stick_right"};
    for (int d = 0; d < 4; d++) if (key == kStick[d]) return keys(m.stick[d]);
    if (key == "key_turbo") return keys(m.turbo);
    if (key == "turbo_speed") { m.turbo_speed = std::clamp(atoi(value.c_str()), 2, 16); return true; }
    if (key == "pad_deadzone") { m.deadzone = atoi(value.c_str()); return true; }
    if (key == "pad_stick") { m.right_stick = value == "right"; return true; }
    for (int i = 0; i < kN; i++) {
        if (key == std::string("pad_") + kPsp[i].key) {
            m.pad[i].clear();
            for (auto& t : split(value)) { PadBind b; if (parse_bind(t, b)) m.pad[i].push_back(b); else LOGW("input", "lbp.ini: %s: no conozco \"%s\"", key.c_str(), t.c_str()); }
            return true;
        }
        if (key == std::string("key_") + kPsp[i].key) {
            return keys(m.keys[i]);
        }
    }
    return false;
}

std::string config_lines() {
    const Map& m = map();
    std::ostringstream o;
    o << "# Controles (F6 o Home en el mando: asistente de remapeo). Mando por posición: a = abajo, b = derecha,\n"
      << "# x = izquierda, y = arriba; ejes con + o - (lefttrigger+). Teclas con su nombre de SDL.\n"
      << "pad_deadzone=" << m.deadzone << "\n"
      << "pad_stick=" << (m.right_stick ? "right" : "left") << "\n";
    for (int i = 0; i < kN; i++) {
        o << "pad_" << kPsp[i].key << "=";
        for (size_t j = 0; j < m.pad[i].size(); j++) o << (j ? "," : "") << bind_name(m.pad[i][j]);
        o << "\n";
    }
    for (int i = 0; i < kN; i++) {
        o << "key_" << kPsp[i].key << "=";
        for (size_t j = 0; j < m.keys[i].size(); j++) o << (j ? "," : "") << SDL_GetScancodeName((SDL_Scancode)m.keys[i][j]);
        o << "\n";
    }
    auto keyline = [&](const char* name, const std::vector<int>& v) {
        o << name << "=";
        for (size_t j = 0; j < v.size(); j++) o << (j ? "," : "") << SDL_GetScancodeName((SDL_Scancode)v[j]);
        o << "\n";
    };
    o << "# analógico con el teclado (WASD)\n";
    keyline("key_stick_up", m.stick[0]); keyline("key_stick_down", m.stick[1]);
    keyline("key_stick_left", m.stick[2]); keyline("key_stick_right", m.stick[3]);
    o << "# avance rápido mientras se mantiene la tecla; turbo_speed = cuántas veces más rápido (2-16)\n";
    keyline("key_turbo", m.turbo);
    o << "turbo_speed=" << m.turbo_speed << "\n";
    return o.str();
}

// ---------------- prueba sin hardware ----------------
int selftest() {
    int fails = 0;
    auto check = [&](bool ok, const char* what) { printf("  %s %s\n", ok ? "ok   " : "FALLA", what); if (!ok) fails++; };
    auto pump = [] { SDL_UpdateJoysticks(); SDL_Event e; while (SDL_PollEvent(&e)) handle_event(e); };
    if (!SDL_Init(SDL_INIT_GAMEPAD)) { printf("SDL_Init: %s\n", SDL_GetError()); return 1; }
    init();
    printf("prueba de controles (mando virtual):\n");
    size_t before = g_pads.size();

    SDL_VirtualJoystickDesc d;
    SDL_INIT_INTERFACE(&d);
    d.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    d.naxes = SDL_GAMEPAD_AXIS_COUNT; d.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    d.axis_mask = (1u << SDL_GAMEPAD_AXIS_COUNT) - 1; d.button_mask = (1u << SDL_GAMEPAD_BUTTON_COUNT) - 1;
    d.vendor_id = 0x3537; d.product_id = 0x1000; d.name = "GameSir-X5 Lite (virtual)";
    SDL_JoystickID id = SDL_AttachVirtualJoystick(&d);
    pump();
    check(g_pads.size() == before + 1, "hotplug: el mando aparece con el juego corriendo");
    check(!g_pads.empty() && g_pads.back().gamesir, "se reconoce como GameSir X5 Lite (VID 0x3537)");
    SDL_Joystick* j = SDL_GetJoystickFromID(id);

    SDL_SetJoystickVirtualButton(j, SDL_GAMEPAD_BUTTON_SOUTH, true); pump();
    check(buttons() == CROSS, "botón de abajo -> Cruz");
    SDL_SetJoystickVirtualButton(j, SDL_GAMEPAD_BUTTON_SOUTH, false);
    SDL_SetJoystickVirtualButton(j, SDL_GAMEPAD_BUTTON_EAST, true); pump();
    check(buttons() == CIRCLE, "botón de la derecha -> Círculo");
    SDL_SetJoystickVirtualButton(j, SDL_GAMEPAD_BUTTON_EAST, false);
    SDL_SetJoystickVirtualAxis(j, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, 32767); pump();
    check(buttons() == LTRIG, "gatillo izquierdo -> L");
    SDL_SetJoystickVirtualAxis(j, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, 0);
    SDL_SetJoystickVirtualButton(j, SDL_GAMEPAD_BUTTON_DPAD_UP, true); pump();
    check(buttons() == UP, "cruceta arriba -> Arriba");
    SDL_SetJoystickVirtualButton(j, SDL_GAMEPAD_BUTTON_DPAD_UP, false);

    SDL_SetJoystickVirtualAxis(j, SDL_GAMEPAD_AXIS_LEFTX, 32767); SDL_SetJoystickVirtualAxis(j, SDL_GAMEPAD_AXIS_LEFTY, 0); pump();
    check((analog() & 0xFF) == 255 && (analog() >> 8) == 128, "stick a la derecha -> analógico x=255 y=128");
    SDL_SetJoystickVirtualAxis(j, SDL_GAMEPAD_AXIS_LEFTX, 3000); pump();
    check(analog() == 0x8080, "dentro de la zona muerta -> centro");
    SDL_SetJoystickVirtualAxis(j, SDL_GAMEPAD_AXIS_LEFTX, 0); pump();

    // remapeo: Cruz pasa al botón de arriba; Triángulo lo pierde para no duplicar
    Map saved = map();
    start_remap();
    SDL_SetJoystickVirtualButton(j, SDL_GAMEPAD_BUTTON_NORTH, true); pump();
    check(g_rm.on && g_rm.step == 1, "remapeo: el asistente avanza al pulsar");
    SDL_SetJoystickVirtualButton(j, SDL_GAMEPAD_BUTTON_NORTH, false); pump();
    g_rm.on = false; ui::panel_close();
    SDL_SetJoystickVirtualButton(j, SDL_GAMEPAD_BUTTON_NORTH, true); pump();
    check(buttons() == CROSS, "remapeo: botón de arriba -> Cruz, sin duplicar Triángulo");
    SDL_SetJoystickVirtualButton(j, SDL_GAMEPAD_BUTTON_NORTH, false); pump();
    std::string lines = config_lines();
    Map remapped = map();
    map() = defaults();
    std::stringstream ss(lines); std::string line;
    while (std::getline(ss, line)) { auto eq = line.find('='); if (line[0] != '#' && eq != std::string::npos) config_set(line.substr(0, eq), line.substr(eq + 1)); }
    bool same = true;
    for (int i = 0; i < kN; i++) same = same && map().pad[i] == remapped.pad[i] && map().keys[i] == remapped.keys[i];
    check(same, "lbp.ini: guardar y volver a leer da la misma asignación");
    map() = saved;

    SDL_DetachVirtualJoystick(id); pump();
    check(g_pads.size() == before, "hotplug: el mando se va al desconectarlo");
    check(buttons() == 0 && analog() == 0x8080, "sin mando: nada apretado");
    printf("%s\n", fails ? "HAY FALLAS" : "todo bien");
    SDL_Quit();
    return fails ? 1 : 0;
}

} // namespace rt::input
