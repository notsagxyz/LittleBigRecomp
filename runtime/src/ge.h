// Interfaz entre el frontend de la GE (estado, vértices, texturas: todo en CPU) y el backend
// de rasterizado (Vulkan). El frontend entrega triángulos/líneas ya transformados a
// coordenadas de recorte del framebuffer destino, más el estado de pixel necesario.
#pragma once
union SDL_Event;
#include "rt.h"
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace rt::ge {

// Alto lógico (en píxeles de la PSP) de todo destino de render. El ancho es el stride.
constexpr uint32_t kTargetH = 512;

// Vértice listo para rasterizar. pos: coordenadas de recorte (x,y en NDC del framebuffer * w).
struct Vtx {
    float pos[4];
    float uv[2];      // normalizadas (0..1 = textura completa)
    uint32_t col;     // RGBA8 (R en el byte bajo)
    float fog;        // 1 = sin niebla
};

// Estado de fixed-function que define un pipeline de Vulkan.
struct PipeKey {
    uint8_t topo = 2;            // 0 puntos 1 líneas 2 triángulos
    uint8_t blend = 0;           // 1 = mezcla activa
    uint8_t blend_src = 0, blend_dst = 0, blend_eq = 0;  // factores/ecuación de la GE
    uint8_t fix_a = 0, fix_b = 0; // FIXA/FIXB: 0 color arbitrario, 1 blanco (ONE), 2 negro (ZERO)
    uint8_t depth_test = 0, depth_func = 0, depth_write = 0;
    uint8_t color_mask = 0xF;    // bits RGBA que SE ESCRIBEN
    // Stencil (en la PSP vive en el alfa del framebuffer; acá, en el stencil de Vulkan).
    // Funciones y operaciones con la numeración de la GE; ref y máscaras son estado dinámico (Draw).
    uint8_t stencil = 0, st_func = 1, st_fail = 0, st_zfail = 0, st_zpass = 0;
    uint8_t pad[3] = {0, 0, 0};
    bool operator==(const PipeKey& o) const { return memcmp(this, &o, sizeof *this) == 0; }
};

// Constantes por dibujo (push constants; el shader de fragmentos las interpreta).
struct PushConsts {
    uint32_t flags;        // bit0 textura, bit1 alfa de textura, bit2 doblar color, bit3 alpha test,
                           // bit4 niebla, bit5 modo clear, bit6 color test, bit7 multiplicar por FIXA
    uint32_t tex_func;     // 0 modulate 1 decal 2 blend 3 replace 4 add
    uint32_t alpha_test;   // func | ref<<8 | mask<<16
    uint32_t env_color;    // RGBA8
    uint32_t fog_color;    // RGB8
    uint32_t color_test;   // func (los 2 bits bajos)
    uint32_t color_ref;
    uint32_t color_mask;
    float blend_fix_a[4];  // colores fijos de mezcla cuando la GE usa FIXA/FIXB
    float blend_fix_b[4];
};

// Textura decodificada a RGBA8 (la cachea el frontend; el backend la sube cuando cambia).
struct Texture {
    uint32_t w = 0, h = 0;
    std::vector<uint32_t> rgba;
    uint64_t hash = 0;      // para detectar cambios
    uint32_t id = 0;        // identificador estable para el backend
    uint64_t version = 0;   // se incrementa cuando cambia el contenido
    uint64_t pass_serial = 0; // último pase que la usó (si cambia dentro del pase, se corta el pase)
    uint64_t hash_frame = ~0ull; // cuadro en que se calculó el hash completo (dentro del mismo cuadro alcanza con muestras)
    uint64_t sample = 0;         // hash de muestras del contenido al calcular el hash completo
    uint64_t data_hash = 0;      // hash completo de los datos (sin la CLUT)
    uint64_t miss_frame = 0;   // backend: último cuadro en que esta dirección trajo contenido nuevo
    uint32_t miss_streak = 0;  // cuadros seguidos con contenido nuevo (>= 3: video, va sin caché)
    void* backend = nullptr;
};

struct Draw {
    PipeKey pipe;
    PushConsts pc{};
    Texture* tex = nullptr;
    uint8_t tex_linear = 0, tex_clamp_u = 0, tex_clamp_v = 0;
    uint32_t first = 0, count = 0;   // en el arreglo de vértices del pase
    int scissor[4] = {0, 0, 0, 0};   // x0, y0, x1, y1 (exclusivo) en píxeles de la PSP
    uint8_t st_ref = 0, st_cmask = 0xFF, st_wmask = 0xFF;
    // Render a textura: la textura vive en un destino que dibujó la GPU (fb = clave del destino).
    // El backend copia de ese destino la región rt_w x rt_h (en píxeles de la PSP) y la usa como textura.
    uint32_t rt_fb = 0; uint16_t rt_w = 0, rt_h = 0;
};

// Un pase = todos los dibujos consecutivos sobre el mismo framebuffer.
struct Pass {
    uint32_t fb = 0, stride = 0, fmt = 0, zb = 0;
    std::vector<Vtx> verts;
    std::vector<Draw> draws;
};

// ---- Opciones de video (las lee el backend; se cambian en caliente) ----
struct VideoOptions {
    int render_scale = 2;      // resolución interna: 1 = nativa 480x272, N = N veces
    bool vsync = true;
    bool linear_present = true; // filtro bilineal al escalar a la ventana
    bool keep_aspect = true;    // 16:9 con bandas negras
    bool fullscreen = false;
    bool fps_unlock = false;
    std::string gpu_driver;    // Android: driver de GPU propio (carpeta en files/drivers), "" = el del sistema   // F5: el juego da vuelta cada vblank (60) en vez de cada 2 (30). Experimental.
};
extern VideoOptions g_video;
constexpr int kMaxRenderScale = 8;

// Dibujo sobre la pantalla final (controles táctiles): si está puesto, el backend lo llama en cada
// presentación con un pase vacío del tamaño de la pantalla (fb = kScreenFb, stride = W).
constexpr uint32_t kScreenFb = 0xFFFFFFF0u;
extern void (*g_screen_overlay)(Pass& p, uint32_t W, uint32_t H);
// Si está puesto, recibe primero cada evento de SDL (menú de inicio); true = lo consumió.
extern bool (*g_event_hook)(const ::SDL_Event& e);

// ---- Backend (vk_backend.cpp) ----
bool backend_init(const char* title);        // ventana + Vulkan; false si no hay GPU (sigue sin video)
bool backend_active();
void backend_submit(Pass& p);                // rasteriza un pase sobre su framebuffer
void backend_present(uint32_t fb, uint32_t stride, uint32_t fmt);  // muestra el framebuffer
void backend_apply_options();                // aplica cambios de g_video (escala, vsync, pantalla completa)
bool backend_screenshot(const std::string& path_png);  // guarda lo último presentado (resolución interna)
void backend_request_screenshot(const std::string& path_png);  // captura tras el próximo present
void backend_pump_events();                  // eventos de ventana (cierre, teclado)
void backend_shutdown();
const std::string& backend_error();          // primer error de Vulkan ("" si no hubo)
bool backend_depth_clamp();
const std::string& backend_driver_name();    // driver propio en uso ("" = el del sistema)
const std::string& backend_driver_note();    // aviso sobre el driver para el menú ("" si no hay)                  // la GPU recorta la profundidad (depthClamp); si no, se emula
void report_vk_error();                      // Android: avisa una vez con el error y dónde está el registro

// ---- Frontend (ge_state.cpp) ----
void exec(uint32_t cmd, uint32_t pc);        // comandos de estado y dibujo (no los de flujo)
void flush();                                // envía el pase actual al backend
void present(uint32_t fb, uint32_t stride, uint32_t fmt);
void trace_next_frame(int frames = 1);   // F9/F12: 1 cuadro; F10: secuencia (ge_trace_NNN.txt + .png + texturas)
uint64_t prims_total();
extern uint64_t g_prof_tex_us;   // medición: tiempo buscando/convirtiendo texturas (µs reales)
uint32_t gpu_rel(uint32_t data);             // gpu.cpp: dirección relativa con BASE + OFFSET

// ---- Utilidades ----
bool write_png(const std::string& path, const uint32_t* rgba, uint32_t w, uint32_t h, uint32_t stride_px);
}

namespace rt::ge {
void config_load(const std::string& path);
void config_save();
void backend_hook_input();                   // teclado -> botones de la PSP (se suma a lo que haya)
}
