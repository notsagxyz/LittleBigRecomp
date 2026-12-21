// Menú de inicio (ver launcher.h). Se dibuja con el mismo pase de pantalla que los controles
// táctiles, sobre la ventana completa, antes de que corra una sola instrucción del juego.
// Textos en inglés (solo ASCII: así el ancho del texto se calcula exacto para alinearlo).
#include "launcher.h"
#include "rt.h"
#include "ge.h"
#include "input.h"
#include "touch.h"
#include "ui.h"
#include <SDL3/SDL.h>
#ifdef __ANDROID__
#include <jni.h>
#endif
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <atomic>
#include <mutex>
#include <thread>

namespace rt::launcher {

namespace {

enum Item { Resolution, Fps, Play };

// Bits de sceCtrl
constexpr uint32_t kUp = 0x10, kRight = 0x20, kDown = 0x40, kLeft = 0x80, kStart = 0x8, kCross = 0x4000;
constexpr float kPi = 3.14159265f;

#ifdef __ANDROID__
constexpr int kMaxScale = 4;   // más que esto en un teléfono no se nota y cuesta mucho
#else
constexpr int kMaxScale = ge::kMaxRenderScale;
#endif

struct Row { Item item; float x0, y0, x1, y1; float chip_x0, chip_x1; };

const Item kItems[] = {Resolution, Fps, Play};
constexpr int kCount = 3;
int g_sel = kCount - 1;
bool g_play = false;
std::vector<Row> g_rows;      // dónde quedó cada fila en el último dibujo (píxeles de pantalla)
// Crédito: toca y abre el perfil de GitHub del autor.
constexpr const char* kCreditText = "Port by Notsag";
constexpr const char* kCreditUrl = "https://github.com/notsagxyz";
float g_credit[4] = {0, 0, 0, 0};   // x0, y0, x1, y1 en píxeles de pantalla
float g_upd[4] = {0, 0, 0, 0};      // botón de actualizar (solo cuando hay una versión nueva)

#ifdef __ANDROID__
// Actualización desde el menú: la hace Updater.java (GitHub + instalador del sistema); acá se le pregunta
// el estado por JNI a los métodos estáticos de GameActivity.
enum UpdState { kChecking = 0, kUpToDate = 1, kAvailable = 2, kDownloading = 3, kInstalling = 4, kFailed = 5 };
struct Jni {
    JNIEnv* e = nullptr; jclass c = nullptr;
    Jni() {
        e = (JNIEnv*)SDL_GetAndroidJNIEnv();
        jobject act = (jobject)SDL_GetAndroidActivity();
        if (e && act) { c = e->GetObjectClass(act); e->DeleteLocalRef(act); }
    }
    ~Jni() { if (e && c) e->DeleteLocalRef(c); }
    bool ok() {
        if (e && e->ExceptionCheck()) { e->ExceptionClear(); return false; }
        return e && c;
    }
    int get_int(const char* name) {
        if (!ok()) return kUpToDate;
        jmethodID m = e->GetStaticMethodID(c, name, "()I");
        int r = (m && ok()) ? e->CallStaticIntMethod(c, m) : kUpToDate;
        return ok() ? r : kUpToDate;
    }
    std::string get_str(const char* name) {
        if (!ok()) return "";
        jmethodID m = e->GetStaticMethodID(c, name, "()Ljava/lang/String;");
        if (!m || !ok()) return "";
        auto s = (jstring)e->CallStaticObjectMethod(c, m);
        if (!ok() || !s) return "";
        const char* u = e->GetStringUTFChars(s, nullptr);
        std::string r = u ? u : "";
        if (u) e->ReleaseStringUTFChars(s, u);
        e->DeleteLocalRef(s);
        return r;
    }
    void call(const char* name, const char* arg = nullptr) {
        if (!ok()) return;
        jmethodID m = e->GetStaticMethodID(c, name, arg ? "(Ljava/lang/String;)V" : "()V");
        if (!m || !ok()) return;
        if (arg) { jstring s = e->NewStringUTF(arg); e->CallStaticVoidMethod(c, m, s); e->DeleteLocalRef(s); }
        else e->CallStaticVoidMethod(c, m);
        ok();
    }
};
#endif
// Logo de GitHub (octicon "mark-github", licencia MIT), 32x32: opacidad de 0 (" ") a 8 ("@").
constexpr const char* kGitHubIcon[32] = {
    "           -+*#@@#*+-           ",
    "        .+@@@@@@@@@@@@+.        ",
    "       =@@@@@@@@@@@@@@@@=       ",
    "     .*@@@@@@@@@@@@@@@@@@*      ",
    "    .#@@@@@@@@@@@@@@@@@@@@#.    ",
    "   .#@@@@@@@@@@@@@@@@@@@@@@#.   ",
    "   #@@@*=*@@@@@@@@@@@@#=*@@@*   ",
    "  +@@@@-  :#@@@#*#@@#:  :@@@@=  ",
    " .@@@@@.    :.     .    .@@@@@. ",
    " +@@@@@:                .@@@@@= ",
    " @@@@@@-                :@@@@@# ",
    "-@@@@@#.                 #@@@@@:",
    "+@@@@@-                  -@@@@@=",
    "*@@@@@                    @@@@@*",
    "#@@@@#                    #@@@@#",
    "@@@@@#                    *@@@@@",
    "@@@@@#                    #@@@@#",
    "#@@@@@.                   @@@@@*",
    "*@@@@@-                  :@@@@@+",
    "=@@@@@*                  *@@@@@=",
    "-@@@@@@-                -@@@@@@:",
    " @@@@@@@=              =@@@@@@# ",
    " =@@+-#@@#=.        .=#@@@@@@@- ",
    " .@@@:.#@@@@*      +@@@@@@@@@#  ",
    "  =@@@..@@@@:      :@@@@@@@@@-  ",
    "   #@@+ :==-        @@@@@@@@*   ",
    "   .#@@-            @@@@@@@*    ",
    "    .#@@#+==        @@@@@@*     ",
    "     .#@@@@@        @@@@@*      ",
    "      .+@@@@        @@@#-       ",
    "        .+@@        @@=         ",
    "          ..        ..          ",
    
};
float g_W = 1, g_H = 1;

constexpr uint32_t rgba(uint32_t r, uint32_t g, uint32_t b, uint32_t a = 255) { return r | g << 8 | b << 16 | a << 24; }
constexpr uint32_t kAccent = rgba(255, 190, 60);

const char* label(Item it) { return it == Resolution ? "Resolution" : it == Fps ? "Frame rate" : "PLAY"; }

std::string value(Item it) {
    const auto& v = ge::g_video;
    if (it == Resolution) {
        int s = v.render_scale;
        return std::to_string(s) + "x   " + std::to_string(480 * s) + "x" + std::to_string(272 * s);
    }
    if (it == Fps) return v.fps_unlock ? "60 FPS" : "30 FPS";
    return "";
}

const char* describe(Item it) {
    switch (it) {
#ifdef __ANDROID__
        case Resolution: return "Higher looks sharper but needs a faster phone. 1x is the original PSP size.";
#else
        case Resolution: return "Higher looks sharper but needs a faster GPU. 1x is the original PSP size.";
#endif
        case Fps: return "30 FPS matches the original PSP. 60 FPS is smoother.";
        default: return "Your settings are saved for next time.";
    }
}

void change(Item it, int dir) {
    auto& v = ge::g_video;
    if (it == Resolution) {
        int s = v.render_scale + dir;
        if (s < 1) s = kMaxScale; else if (s > kMaxScale) s = 1;
        v.render_scale = s;
        ge::backend_apply_options();
    } else if (it == Fps) {
        v.fps_unlock = !v.fps_unlock;
    }
}

// Ancho del texto de la fuente de ui.cpp (5x7 en celdas de 6) para un alto h.
float text_w(const std::string& s, float h) { return s.empty() ? 0 : (6.0f * s.size() - 1) * h / 7.0f; }

void draw(ge::Pass& p, uint32_t Wi, uint32_t Hi) {
    const float W = (float)Wi, H = (float)Hi;
    g_W = W; g_H = H;
    auto rect = [&](float x0, float y0, float x1, float y1, uint32_t c) { ui::overlay_rect(p, x0, y0, x1, y1, c, W, H); };
    auto rrect = [&](float x0, float y0, float x1, float y1, float r, uint32_t c) { touch::round_rect(p, x0, y0, x1, y1, r, c, W, H); };
    auto text = [&](const std::string& s, float cx, float cy, float h, uint32_t c) { ui::overlay_text(p, s, cx, cy, h, c, W, H); };
    auto text_l = [&](const std::string& s, float x, float cy, float h, uint32_t c) { text(s, x + text_w(s, h) / 2, cy, h, c); };
    // sombra suave: varias capas transparentes cada vez más grandes
    auto shadow = [&](float x0, float y0, float x1, float y1, float r, float spread) {
        for (int i = 3; i >= 1; i--) {
            float g = spread * i / 3;
            rrect(x0 - g, y0 - g + spread * 0.6f, x1 + g, y1 + g + spread * 0.6f, r + g, rgba(0, 0, 0, 34));
        }
    };

    // ---- fondo: degradé vertical y dos manchas de luz ----
    const int bands = 64;
    for (int i = 0; i < bands; i++) {
        float t = (float)i / (bands - 1);
        rect(0, H * i / bands, W, H * (i + 1) / bands + 1,
             rgba((uint32_t)(14 + 18 * t), (uint32_t)(18 + 30 * t), (uint32_t)(36 + 44 * t)));
    }
    for (int i = 0; i < 4; i++) {
        float k = 1.0f - i * 0.2f;
        touch::disc(p, W * 0.92f, H * 0.05f, H * 0.75f * k, rgba(255, 170, 60, 10), W, H);
        touch::disc(p, W * 0.06f, H * 1.0f, H * 0.85f * k, rgba(70, 150, 255, 12), W, H);
    }

    // ---- título ----
    const float th = H * 0.085f, ty = H * 0.14f;
    text("LittleBigPlanet", W / 2 + H * 0.005f, ty + H * 0.007f, th, rgba(0, 0, 0, 110));
    text("LittleBigPlanet", W / 2, ty, th, rgba(255, 255, 255));
    const float sh = H * 0.026f;
    text("N A T I V E    P O R T", W / 2, ty + th * 0.95f, sh, kAccent);

    // ---- panel de opciones ----
    const float pw = std::min(W * 0.80f, H * 1.55f), pad = H * 0.026f;
    const float rh = H * 0.115f, gap = H * 0.018f;
    const float px0 = (W - pw) / 2, px1 = px0 + pw, py0 = H * 0.30f;
    const float py1 = py0 + pad * 2 + rh * 2 + gap;
    shadow(px0, py0, px1, py1, H * 0.04f, H * 0.02f);
    rrect(px0, py0, px1, py1, H * 0.04f, rgba(255, 255, 255, 16));

    g_rows.clear();
    float y = py0 + pad;
    for (int i = 0; i < 2; i++) {
        const Item it = kItems[i];
        const bool sel = g_sel == i;
        const float x0 = px0 + pad, x1 = px1 - pad, y1 = y + rh, cy = y + rh / 2;
        rrect(x0, y, x1, y1, rh * 0.28f, sel ? rgba(255, 255, 255, 38) : rgba(255, 255, 255, 10));
        if (sel) rrect(x0 + rh * 0.12f, y + rh * 0.24f, x0 + rh * 0.12f + H * 0.008f, y1 - rh * 0.24f, H * 0.004f, kAccent);
        text_l(label(it), x0 + rh * 0.36f, cy, rh * 0.30f, sel ? rgba(255, 255, 255) : rgba(200, 208, 225));
        // valor en una "píldora" con flechas
        const float ch = rh * 0.66f, cw = std::max(pw * 0.38f, ch * 5);
        const float cx1 = x1 - rh * 0.18f, cx0 = cx1 - cw;
        rrect(cx0, cy - ch / 2, cx1, cy + ch / 2, ch / 2, rgba(0, 0, 0, sel ? 90 : 60));
        const uint32_t ac = sel ? kAccent : rgba(130, 140, 165);
        touch::arrow(p, cx0 + ch * 0.48f, cy, ch * 0.2f, -kPi / 2, ac, W, H);
        touch::arrow(p, cx1 - ch * 0.48f, cy, ch * 0.2f, kPi / 2, ac, W, H);
        text(value(it), (cx0 + cx1) / 2, cy, rh * 0.27f, rgba(255, 255, 255));
        g_rows.push_back({it, x0, y, x1, y1, cx0, cx1});
        y = y1 + gap;
    }

    // ---- descripción de lo elegido ----
    const float dy = py1 + H * 0.05f;
    text(describe(kItems[g_sel]), W / 2, dy, H * 0.024f, rgba(165, 176, 202));

    // ---- botón JUGAR ----
    {
        const bool sel = g_sel == 2;
        const float bw = std::min(pw * 0.42f, H * 0.7f), bh = H * 0.12f;
        const float bx0 = (W - bw) / 2, bx1 = bx0 + bw, by0 = dy + H * 0.06f, by1 = by0 + bh;
        shadow(bx0, by0, bx1, by1, bh / 2, H * 0.018f);
        if (sel) rrect(bx0 - H * 0.007f, by0 - H * 0.007f, bx1 + H * 0.007f, by1 + H * 0.007f, bh / 2 + H * 0.007f, rgba(255, 255, 255, 235));
        rrect(bx0, by0, bx1, by1, bh / 2, sel ? kAccent : rgba(214, 156, 46));
        rrect(bx0 + bh * 0.1f, by0 + bh * 0.06f, bx1 - bh * 0.1f, by0 + bh * 0.42f, bh * 0.3f, rgba(255, 255, 255, 40));   // brillo
        const float fh = bh * 0.36f, tw = text_w("PLAY", fh), icon = fh * 0.55f;
        const float total = icon * 2 + fh * 0.5f + tw, lx = W / 2 - total / 2;
        touch::arrow(p, lx + icon, (by0 + by1) / 2, icon, kPi / 2, rgba(50, 30, 0), W, H);
        text_l("PLAY", lx + icon * 2 + fh * 0.5f, (by0 + by1) / 2, fh, rgba(50, 30, 0));
        g_rows.push_back({Play, bx0, by0, bx1, by1, 0, 0});
    }

    // ---- ayuda ----
#ifdef __ANDROID__
    const char* hint = "Tap the arrows to change a setting, or use a controller";
#else
    const char* hint = "Up/Down: select     Left/Right: change     Enter or X: play     Esc: quit";
#endif
    text(hint, W / 2, H * 0.95f, H * 0.022f, rgba(115, 128, 158));

    // ---- actualización (arriba a la izquierda, solo si hay una versión nueva en GitHub) ----
    g_upd[0] = g_upd[1] = g_upd[2] = g_upd[3] = 0;
#ifdef __ANDROID__
    {
        Jni j;
        const int st = j.get_int("updateState");
        std::string label;
        if (st == kAvailable) label = "Update available: " + j.get_str("updateTag");
        else if (st == kDownloading) label = "Downloading update  " + std::to_string(j.get_int("updateProgress")) + "%";
        else if (st == kInstalling) label = "Installing update...";
        else if (st == kFailed) label = "Update failed, tap to retry";
        if (!label.empty()) {
            const float ch = H * 0.026f, m = H * 0.04f, px = ch * 0.8f, py = ch * 0.55f;
            const float x0 = m, x1 = x0 + text_w(label, ch) + px * 2, y0 = m + ch / 2 - ch / 2 - py, y1 = y0 + ch + py * 2;
            const bool tappable = st == kAvailable || st == kFailed;
            rrect(x0, y0, x1, y1, (y1 - y0) / 2, tappable ? kAccent : rgba(255, 255, 255, 30));
            text(label, (x0 + x1) / 2, (y0 + y1) / 2, ch, tappable ? rgba(50, 30, 0) : rgba(255, 255, 255));
            if (tappable) { const float pad = H * 0.02f; g_upd[0] = x0 - pad; g_upd[1] = y0 - pad; g_upd[2] = x1 + pad; g_upd[3] = y1 + pad; }
        }
    }
#endif

    // ---- crédito (arriba a la derecha, se puede tocar) ----
    {
        const float ch = H * 0.026f, cw = text_w(kCreditText, ch), m = H * 0.04f;
        const float x1 = W - m, x0 = x1 - cw, cy = m + ch / 2;
        // logo de GitHub a la izquierda del texto, dibujado por tramos de igual opacidad
        const float is = ch * 1.5f, px = is / 32, ix0 = x0 - is - ch * 0.5f, iy0 = cy - is / 2;
        static const char kLevels[] = " .:-=+*#@";
        for (int r = 0; r < 32; r++) {
            const char* row = kGitHubIcon[r];
            for (int c = 0; c < 32;) {
                int e = c + 1;
                while (e < 32 && row[e] == row[c]) e++;
                const int lvl = (int)(strchr(kLevels, row[c]) - kLevels);
                if (lvl > 0) rect(ix0 + c * px, iy0 + r * px, ix0 + e * px, iy0 + (r + 1) * px, (kAccent & 0xFFFFFFu) | (uint32_t)(lvl * 255 / 8) << 24);
                c = e;
            }
        }
        text_l(kCreditText, x0, cy, ch, kAccent);
        rect(x0, cy + ch * 0.7f, x1, cy + ch * 0.7f + std::max(1.0f, H * 0.002f), kAccent);   // subrayado: es un enlace
        const float pad = H * 0.03f;   // zona de toque más grande que el texto
        g_credit[0] = ix0 - pad; g_credit[1] = cy - ch / 2 - pad; g_credit[2] = x1 + pad; g_credit[3] = cy + ch / 2 + pad;
    }
}

// Toque o clic en (x, y) píxeles de pantalla.
void tap(float x, float y) {
#ifdef __ANDROID__
    if (x >= g_upd[0] && x <= g_upd[2] && y >= g_upd[1] && y <= g_upd[3] && g_upd[2] > 0) {
        LOGI("launcher", "actualizando");
        Jni().call("updateStart");
        return;
    }
#endif
    if (x >= g_credit[0] && x <= g_credit[2] && y >= g_credit[1] && y <= g_credit[3]) {
        LOGI("launcher", "abriendo %s", kCreditUrl);
        SDL_OpenURL(kCreditUrl);
        return;
    }
    for (size_t i = 0; i < g_rows.size(); i++) {
        const Row& r = g_rows[i];
        if (x < r.x0 || x > r.x1 || y < r.y0 || y > r.y1) continue;
        g_sel = (int)i;
        if (r.item == Play) { g_play = true; return; }
        change(r.item, x >= r.chip_x0 && x < (r.chip_x0 + r.chip_x1) / 2 ? -1 : +1);
        return;
    }
}

bool on_event(const SDL_Event& e) {
    switch (e.type) {
        case SDL_EVENT_FINGER_DOWN:
            if (e.tfinger.touchID != SDL_MOUSE_TOUCHID) tap(e.tfinger.x * g_W, e.tfinger.y * g_H);
            return true;
        case SDL_EVENT_FINGER_MOTION: case SDL_EVENT_FINGER_UP: case SDL_EVENT_FINGER_CANCELED:
            return true;
        case SDL_EVENT_MOUSE_BUTTON_DOWN: {
            if (e.button.which == SDL_TOUCH_MOUSEID || e.button.button != SDL_BUTTON_LEFT) return true;
            SDL_Window* w = SDL_GetWindowFromID(e.button.windowID);
            int ww = 1, wh = 1;
            if (w) SDL_GetWindowSize(w, &ww, &wh);
            tap(e.button.x / std::max(ww, 1) * g_W, e.button.y / std::max(wh, 1) * g_H);
            return true;
        }
        case SDL_EVENT_KEY_DOWN:
            if (e.key.scancode == SDL_SCANCODE_ESCAPE) { LOGI("launcher", "salida desde el menú"); std::exit(0); }
            return false;
        default: return false;
    }
}

} // namespace

void run() {
    if (!ge::backend_active()) return;
    g_sel = kCount - 1;   // "PLAY" ya elegido: con un botón se arranca
    g_play = false;

    auto prev_overlay = ge::g_screen_overlay;
    ge::g_screen_overlay = draw;
    ge::g_event_hook = on_event;
    LOGI("launcher", "menú de inicio");
#ifdef __ANDROID__
    static bool checked = false;   // una vez por arranque
    if (!checked) { checked = true; Jni().call("updateCheck", kAppVersion); }
#endif

    // Lo que esté apretado al abrir (p. ej. Enter del lanzador) no cuenta hasta soltarlo.
    uint32_t prev = ~0u;
    uint64_t hold_ms = 0;
    while (!g_play) {
        ge::backend_present(0x04000000u, 512, 3);   // VRAM vacía (negra) + el menú encima
        if (!ge::g_video.vsync) SDL_Delay(8);
        uint32_t b = input::buttons();
        uint16_t a = input::analog();
        const int ax = (a & 0xFF) - 128, ay = (a >> 8) - 128;
        if (ay < -80) b |= kUp;
        if (ay > 80) b |= kDown;
        if (ax < -80) b |= kLeft;
        if (ax > 80) b |= kRight;
        if (prev == ~0u) { prev = b; continue; }
        const uint64_t now = SDL_GetTicks();
        uint32_t pressed = b & ~prev;
        // repetición al mantener la cruceta
        const uint32_t dirs = b & (kUp | kDown | kLeft | kRight);
        if (dirs && (pressed & dirs)) hold_ms = now + 400;
        else if (dirs && now >= hold_ms) { pressed |= dirs; hold_ms = now + 110; }
        prev = b;
        if (pressed & kUp) g_sel = (g_sel + kCount - 1) % kCount;
        if (pressed & kDown) g_sel = (g_sel + 1) % kCount;
        const Item it = kItems[g_sel];
        if (pressed & kLeft) change(it, -1);
        if (pressed & kRight) change(it, +1);
        if (pressed & kStart) g_play = true;
        if (pressed & kCross) { if (it == Play) g_play = true; else change(it, +1); }
    }

    ge::g_event_hook = nullptr;
    ge::g_screen_overlay = prev_overlay;
    ge::config_save();
    LOGI("launcher", "jugar: %dx, %d fps", ge::g_video.render_scale, ge::g_video.fps_unlock ? 60 : 30);
}

}

// ---------------- "Preparando el juego" ----------------
namespace rt::launcher {
namespace {
std::mutex g_pm;
float g_pfrac = 0;
std::string g_ptitle, g_pdetail;

void draw_progress(ge::Pass& p, uint32_t Wi, uint32_t Hi) {
    const float W = (float)Wi, H = (float)Hi;
    auto rect = [&](float x0, float y0, float x1, float y1, uint32_t c) { ui::overlay_rect(p, x0, y0, x1, y1, c, W, H); };
    auto rrect = [&](float x0, float y0, float x1, float y1, float r, uint32_t c) { touch::round_rect(p, x0, y0, x1, y1, r, c, W, H); };
    auto text = [&](const std::string& s, float cx, float cy, float h, uint32_t c) { ui::overlay_text(p, s, cx, cy, h, c, W, H); };
    float frac; std::string title, detail;
    { std::lock_guard<std::mutex> l(g_pm); frac = g_pfrac; title = g_ptitle; detail = g_pdetail; }
    const int bands = 64;
    for (int i = 0; i < bands; i++) {
        float t = (float)i / bands;
        rect(0, H * t, W, H * (t + 1.0f / bands) + 1, rgba((uint32_t)(28 + 40 * t), (uint32_t)(20 + 22 * t), (uint32_t)(52 + 40 * t)));
    }
    const float u = H / 100.0f;
    text(title, W / 2, H * 0.36f, 7 * u, rgba(255, 248, 231));
    const float bw = std::min(W * 0.62f, 140 * u), bh = 4.2f * u, bx = (W - bw) / 2, by = H * 0.52f;
    rrect(bx, by, bx + bw, by + bh, bh / 2, rgba(0, 0, 0, 90));
    if (frac > 0) rrect(bx, by, bx + std::max(bh, bw * std::min(frac, 1.0f)), by + bh, bh / 2, kAccent);
    text(std::to_string((int)(frac * 100 + 0.5f)) + "%", W / 2, by + bh + 6 * u, 4 * u, rgba(255, 248, 231, 220));
    text(detail, W / 2, by + bh + 13 * u, 3.4f * u, rgba(255, 248, 231, 160));
}
}  // namespace

bool run_task(const std::string& title, const std::function<bool(const Progress&)>& task) {
    { std::lock_guard<std::mutex> l(g_pm); g_ptitle = title; g_pfrac = 0; g_pdetail.clear(); }
    Progress report = [](float f, const std::string& d) { std::lock_guard<std::mutex> l(g_pm); g_pfrac = f; if (!d.empty()) g_pdetail = d; };
    std::atomic<int> result{-1};
    std::thread worker([&] { result = task(report) ? 1 : 0; });
    if (ge::backend_active()) {
        auto prev_overlay = ge::g_screen_overlay;
        ge::g_screen_overlay = draw_progress;
        while (result < 0) {
            ge::backend_present(0x04000000u, 512, 3);
            SDL_Delay(16);
            SDL_Event e;
            while (SDL_PollEvent(&e)) if (e.type == SDL_EVENT_QUIT) std::exit(0);
        }
        ge::g_screen_overlay = prev_overlay;
    }
    worker.join();
    return result == 1;
}
}  // namespace rt::launcher
