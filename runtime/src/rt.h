// Runtime interno (C++). Declaraciones compartidas entre módulos.
#pragma once
#include <atomic>
#include "psp_ctx.h"
#include "psp_runtime_tables.h"
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace rt {

// ---------- Log ----------
enum class Lv { Error, Warn, Info, Debug, Trace };
extern Lv g_log_level;
void log(Lv lv, const char* tag, const char* fmt, ...) __attribute__((format(printf, 3, 4)));
bool log_mirror(const char* path);   // además escribe el registro en `path` (se vacía al abrir)
inline constexpr const char* kAppVersion = "0.1.2";   // igual a versionName de android/AndroidManifest.xml
#define LOGE(tag, ...) ::rt::log(::rt::Lv::Error, tag, __VA_ARGS__)
#define LOGW(tag, ...) ::rt::log(::rt::Lv::Warn, tag, __VA_ARGS__)
#define LOGI(tag, ...) ::rt::log(::rt::Lv::Info, tag, __VA_ARGS__)
#define LOGD(tag, ...) do { if (::rt::g_log_level >= ::rt::Lv::Debug) ::rt::log(::rt::Lv::Debug, tag, __VA_ARGS__); } while (0)
#define LOGT(tag, ...) do { if (::rt::g_log_level >= ::rt::Lv::Trace) ::rt::log(::rt::Lv::Trace, tag, __VA_ARGS__); } while (0)
[[noreturn]] void fatal(PspCtx* c, const char* fmt, ...) __attribute__((format(printf, 2, 3)));

// ---------- Memoria ----------
extern uint8_t* g_mem;
constexpr uint32_t kUserBase = 0x08800000, kUserEnd = 0x0A000000;
constexpr uint32_t kVolatileBase = 0x08400000, kVolatileSize = 0x400000;
constexpr uint32_t kVramBase = 0x04000000, kVramSize = 0x200000;
bool mem_init();
inline uint8_t* ptr(uint32_t a) { return g_mem + (a & PSP_ADDR_MASK); }
inline uint32_t r32(uint32_t a) { uint32_t v; memcpy(&v, ptr(a), 4); return v; }
inline void w32(uint32_t a, uint32_t v) { memcpy(ptr(a), &v, 4); }
inline void w64(uint32_t a, uint64_t v) { memcpy(ptr(a), &v, 8); }
inline uint64_t r64(uint32_t a) { uint64_t v; memcpy(&v, ptr(a), 8); return v; }
std::string cstr(uint32_t a, size_t max = 1024);

// Asignador de la partición de usuario (bloques)
uint32_t mem_alloc(uint32_t size, int type, uint32_t addr, uint32_t align = 0x100); // type 0=low 1=high 2=addr
void mem_free(uint32_t addr);
uint32_t mem_free_total();
uint32_t mem_free_max();

// ---------- Funciones recompiladas ----------
PspFunc find_func(uint32_t addr);
// Tabla de funciones en uso: la compilada con el ejecutable o la que armó TinyCC en el dispositivo.
void set_func_table(const PspFuncEntry* t, unsigned n);
void call_psp(PspCtx* c, uint32_t addr); // llama una función PSP con el contexto dado

// ---------- Tiempo ----------
extern uint64_t g_prof_idle_us, g_prof_present_us;   // medición: espera ociosa del planificador y tiempo en presentar (µs reales)
void perf_frame(uint64_t work_us, uint64_t target_us);   // Android: avisa al sistema cuánto trabajo llevó el cuadro (ADPF)
int perf_cpu();                                          // núcleo en el que corre el hilo (-1 fuera de Android)
std::string perf_status();                               // núcleo, su frecuencia y margen térmico (registro)
bool fps60_active();     // 60 fps en efecto ahora
uint64_t now_us(); // reloj virtual del sistema en microsegundos (acelerado en avance rápido)
uint64_t real_us(); // reloj real
void set_speed(int s); // 1 = normal; >1 = avance rápido
int speed();

// ---------- Fibras ----------
struct Fiber;
Fiber* fiber_main();
Fiber* fiber_create(void (*fn)(void*), void* arg, size_t stack);
void fiber_switch(Fiber* to);
void fiber_destroy(Fiber* f);

// ---------- Kernel ----------
void kernel_init();
uint32_t kernel_start_main(uint32_t entry, uint32_t gp, const std::string& argp);
[[noreturn]] void kernel_run();
PspCtx* current_ctx();
std::string current_thread_name();
void kernel_vblank_tick();   // llamado por el scheduler cada ~16.68 ms
uint32_t display_vcount();
void display_frame_done();   // tras el flip (dumps, estadísticas)

// ---------- HLE ----------
void hle_init();
bool overrides_selftest();
void hooks_init();          // core.cpp: ganchos por función (ajustes a 60 fps); tras cargar la imagen
void hle_dump_calls();
void watchdog_start();
void preempt_timer_start();
extern std::atomic<uint64_t> g_hle_count;
extern uint32_t (*g_input_buttons)();   // botones de la PSP (lo alimenta la capa de entrada)
extern uint16_t (*g_input_analog)();    // analógico de la PSP: x | y << 8, centro 0x80
const char* nid_name(uint32_t nid);

// ---------- IO / ISO ----------
bool iso_open(const std::string& path);
bool load_image_from_iso(uint8_t* dst);   // eboot.cpp: imagen del juego desde el EBOOT del ISO
bool eboot_elf_from_iso(std::vector<uint8_t>& elf);   // eboot.cpp: el ejecutable descifrado (entrada del recompilador)
// Android: deja cargado el código del juego (lo compila en el teléfono la primera vez). game_build.cpp
bool game_prepare(const std::string& libdir, const std::string& datadir);
void io_set_memstick_dir(const std::string& dir);
int skip_videos();       // "saltar video" (Esc): devuelve cuántos videos había en reproducción
uint32_t find_video();   // dirección del estado del primer video Bink en reproducción (0 si no hay)
void video_watch_start(uint32_t addr);   // diagnóstico (LBP_WATCH_VIDEO): quién avanza el cuadro del video
void census_start();     // F7: cuenta las funciones que corren durante 3 s (census_<fps>_<n>.txt)
void census_tick();      // una vez por cuadro
void joints_dump();      // F8: vuelca las uniones del mundo físico (joints_<fps>_<n>.txt)
extern float g_joint_gain60;   // ganancia de los resortes a 60 fps (8/√2)
void joint_gain_cycle();       // tecla 9: prueba otras ganancias

// Utilidades de argumentos/retorno para handlers HLE
inline uint32_t A(PspCtx* c, int i) { return c->r[4 + i]; }
inline void RET(PspCtx* c, uint32_t v) { c->r[2] = v; }
inline void RET64(PspCtx* c, uint64_t v) { c->r[2] = (uint32_t)v; c->r[3] = (uint32_t)(v >> 32); }

} // namespace rt
