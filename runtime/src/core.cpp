// Núcleo del runtime: log, memoria, fibras, búsqueda de funciones y errores del código generado.
#include "rt.h"
#include "audio_out.h"
#include "kernel.h"
#include "ge.h"
#include "ui.h"
#include <cstdarg>
#include <cstdlib>
#include <chrono>
#include <map>
#include <atomic>
#include <mutex>
#include <vector>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <timeapi.h>
#else
#include <sys/mman.h>
#endif
#ifdef __ANDROID__
#include <android/log.h>
#endif

namespace rt {

Lv g_log_level = Lv::Info;
static FILE* g_logf = nullptr;
static FILE* g_logmirror = nullptr;   // copia del registro que el usuario puede ver y mandar (Android: Descargas)

bool log_mirror(const char* path) {
    if (g_logmirror) fclose(g_logmirror);
    g_logmirror = fopen(path, "w");
    return g_logmirror != nullptr;
}

void log(Lv lv, const char* tag, const char* fmt, ...) {
    static const char* L = "EWIDT";
    char buf[2048];
    va_list ap; va_start(ap, fmt); vsnprintf(buf, sizeof buf, fmt, ap); va_end(ap);
    double t = now_us() / 1e6;
    if (!g_logf) g_logf = fopen("runtime.log", "w");
#ifdef __ANDROID__
    static const int kPrio[] = {ANDROID_LOG_ERROR, ANDROID_LOG_WARN, ANDROID_LOG_INFO, ANDROID_LOG_DEBUG, ANDROID_LOG_VERBOSE};
    if (lv <= Lv::Info) __android_log_print(kPrio[(int)lv], "LBP", "%-8s %s", tag, buf);
#else
    if (lv <= Lv::Info) fprintf(stderr, "[%9.3f] %c %-8s %s\n", t, L[(int)lv], tag, buf);
#endif
    if (g_logf) { fprintf(g_logf, "[%9.3f] %c %-8s %s\n", t, L[(int)lv], tag, buf); if (lv <= Lv::Warn) fflush(g_logf); }
    if (g_logmirror && lv <= Lv::Info) { fprintf(g_logmirror, "[%9.3f] %c %-8s %s\n", t, L[(int)lv], tag, buf); fflush(g_logmirror); }
}

[[noreturn]] void fatal(PspCtx* c, const char* fmt, ...) {
    char buf[1024];
    va_list ap; va_start(ap, fmt); vsnprintf(buf, sizeof buf, fmt, ap); va_end(ap);
    LOGE("FATAL", "%s", buf);
    if (c) {
        LOGE("FATAL", "hilo=%s func=0x%08X ra=0x%08X sp=0x%08X", current_thread_name().c_str(), c->cur_func, c->r[31], c->r[29]);
        static const char* N[32] = {"zr","at","v0","v1","a0","a1","a2","a3","t0","t1","t2","t3","t4","t5","t6","t7","s0","s1","s2","s3","s4","s5","s6","s7","t8","t9","k0","k1","gp","sp","fp","ra"};
        for (int i = 0; i < 32; i += 4)
            LOGE("FATAL", "%s=%08X %s=%08X %s=%08X %s=%08X", N[i], c->r[i], N[i+1], c->r[i+1], N[i+2], c->r[i+2], N[i+3], c->r[i+3]);
    }
    if (g_logf) fflush(g_logf);
    std::exit(1);
}

// ---------- Memoria ----------
uint8_t* g_mem = nullptr;

#ifdef PSP_GAME_DYNAMIC
static const PspFuncEntry* g_ftab = nullptr;   // Android: la pone game_build.cpp al cargar libgame.so
static unsigned g_fcount = 0;
#else
static const PspFuncEntry* g_ftab = psp_func_table;
static unsigned g_fcount = psp_func_count;
#endif
void set_func_table(const PspFuncEntry* t, unsigned n) { g_ftab = t; g_fcount = n; }

// Función generada que contiene una dirección del host (para reportar fallos con precisión).
static uint32_t psp_func_at_host(const void* pc) {
    static std::vector<std::pair<uintptr_t, uint32_t>> v;
    if (v.empty()) {
        for (uint32_t i = 0; i < g_fcount; i++) v.push_back({(uintptr_t)g_ftab[i].fn, g_ftab[i].addr});
        std::sort(v.begin(), v.end());
    }
    auto it = std::upper_bound(v.begin(), v.end(), std::make_pair((uintptr_t)pc, UINT32_MAX));
    if (it == v.begin()) return 0;
    --it;
    if ((uintptr_t)pc - it->first > 0x100000) return 0; // demasiado lejos: no es código generado
    return it->second;
}

#ifdef _WIN32
static LONG WINAPI crash_handler(EXCEPTION_POINTERS* ep) {
    auto* er = ep->ExceptionRecord;
    // El manejador vectorizado ve las excepciones de primera oportunidad de todo el proceso:
    // drivers y DLLs del sistema lanzan (y atrapan) excepciones C++/SEH propias. Solo son fatales
    // los fallos de hardware dentro de nuestro ejecutable (código generado y runtime).
    switch (er->ExceptionCode) {
        case EXCEPTION_ACCESS_VIOLATION: case EXCEPTION_ILLEGAL_INSTRUCTION: case EXCEPTION_INT_DIVIDE_BY_ZERO:
        case EXCEPTION_STACK_OVERFLOW: case EXCEPTION_PRIV_INSTRUCTION: case EXCEPTION_ARRAY_BOUNDS_EXCEEDED: break;
        default: return EXCEPTION_CONTINUE_SEARCH;
    }
    {
        auto base = (uintptr_t)GetModuleHandleW(nullptr);
        auto* nt = (IMAGE_NT_HEADERS*)(base + ((IMAGE_DOS_HEADER*)base)->e_lfanew);
        uintptr_t pc = (uintptr_t)er->ExceptionAddress;
        if (pc < base || pc >= base + nt->OptionalHeader.SizeOfImage) return EXCEPTION_CONTINUE_SEARCH;
    }
    PspCtx* c = current_ctx();
    if (uint32_t pf = psp_func_at_host(er->ExceptionAddress))
        LOGE("FATAL", "el fallo ocurrió dentro de f_%08X (host %p)", pf, er->ExceptionAddress);
    LOGE("FATAL", "rva del fallo: 0x%llX (llvm-symbolizer --obj lbp_runtime.exe --adjust-vma)", (unsigned long long)((uintptr_t)er->ExceptionAddress - (uintptr_t)GetModuleHandleW(nullptr)));
    if (er->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && er->NumberParameters >= 2) {
        uintptr_t a = (uintptr_t)er->ExceptionInformation[1];
        if (a >= (uintptr_t)g_mem && a < (uintptr_t)g_mem + 0x20000000)
            fatal(c, "acceso inválido a memoria PSP 0x%08X (%s) en host %p",
                  (unsigned)(a - (uintptr_t)g_mem), er->ExceptionInformation[0] ? "escritura" : "lectura", er->ExceptionAddress);
        fatal(c, "acceso inválido a memoria del host %p en %p", (void*)a, er->ExceptionAddress);
    }
    fatal(c, "excepción 0x%08lX en %p", er->ExceptionCode, er->ExceptionAddress);
}
#endif

bool mem_init() {
#ifdef _WIN32
    AddVectoredExceptionHandler(1, crash_handler);
    SetUnhandledExceptionFilter([](EXCEPTION_POINTERS* ep) -> LONG {
        LOGE("FATAL", "excepción no atrapada 0x%08lX en %p", ep->ExceptionRecord->ExceptionCode, ep->ExceptionRecord->ExceptionAddress);
        return EXCEPTION_EXECUTE_HANDLER;
    });
#endif
    const size_t kSpace = 0x20000000; // 512 MB de espacio de direcciones
#ifdef _WIN32
    g_mem = (uint8_t*)VirtualAlloc(nullptr, kSpace, MEM_RESERVE, PAGE_NOACCESS);
    if (!g_mem) return false;
    auto commit = [](uint32_t a, uint32_t sz) { return VirtualAlloc(g_mem + a, sz, MEM_COMMIT, PAGE_READWRITE) != nullptr; };
#else
    g_mem = (uint8_t*)mmap(nullptr, kSpace, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (g_mem == MAP_FAILED) return false;
    auto commit = [](uint32_t a, uint32_t sz) { return mprotect(g_mem + a, sz, PROT_READ | PROT_WRITE) == 0; };
#endif
    return commit(0x00010000, 0x4000)          // scratchpad 16 KB
        && commit(kVramBase, 0x800000)         // VRAM 2 MB + espejos
        && commit(0x08000000, 0x4000000);      // RAM (kernel + usuario), 64 MB
}

std::string cstr(uint32_t a, size_t max) {
    if (!a) return "(null)";
    std::string s;
    for (size_t i = 0; i < max; i++) { char ch = (char)*ptr(a + (uint32_t)i); if (!ch) break; s += ch; }
    return s;
}

// Asignador de bloques: lista ordenada de rangos libres en la partición de usuario.
static std::map<uint32_t, uint32_t> g_free = {{kUserBase, kUserEnd - kUserBase}}; // addr -> size
static std::map<uint32_t, uint32_t> g_used;

static void reserve_range(uint32_t a, uint32_t sz) {
    for (auto it = g_free.begin(); it != g_free.end(); ++it) {
        uint32_t fa = it->first, fs = it->second;
        if (a >= fa && a + sz <= fa + fs) {
            g_free.erase(it);
            if (a > fa) g_free[fa] = a - fa;
            if (a + sz < fa + fs) g_free[a + sz] = fa + fs - (a + sz);
            g_used[a] = sz;
            return;
        }
    }
}

uint32_t mem_alloc(uint32_t size, int type, uint32_t addr, uint32_t align) {
    size = (size + 0xFF) & ~0xFFu;
    if (type == 2) {
        for (auto& [fa, fs] : g_free) if (addr >= fa && addr + size <= fa + fs) { reserve_range(addr, size); return addr; }
        return 0;
    }
    if (type == 1) {
        for (auto it = g_free.rbegin(); it != g_free.rend(); ++it) {
            uint32_t a = (it->first + it->second - size) & ~(align - 1);
            if (a >= it->first) { reserve_range(a, size); return a; }
        }
    } else {
        for (auto& [fa, fs] : g_free) {
            uint32_t a = (fa + align - 1) & ~(align - 1);
            if (a + size <= fa + fs) { reserve_range(a, size); return a; }
        }
    }
    return 0;
}

void mem_free(uint32_t addr) {
    auto it = g_used.find(addr);
    if (it == g_used.end()) return;
    uint32_t sz = it->second;
    g_used.erase(it);
    g_free[addr] = sz;
    // unir con vecinos
    auto cur = g_free.find(addr);
    if (cur != g_free.begin()) { auto prev = std::prev(cur); if (prev->first + prev->second == cur->first) { prev->second += cur->second; g_free.erase(cur); cur = prev; } }
    auto next = std::next(cur);
    if (next != g_free.end() && cur->first + cur->second == next->first) { cur->second += next->second; g_free.erase(next); }
}

uint32_t mem_free_total() { uint32_t t = 0; for (auto& [a, s] : g_free) t += s; return t; }
uint32_t mem_free_max() { uint32_t m = 0; for (auto& [a, s] : g_free) m = std::max(m, s); return m; }

// ---------- Tiempo ----------
// Reloj virtual: avanza `speed` veces más rápido que el real (avance rápido con Tab). Todo el tiempo
// del juego (vblank, esperas, audio sin dispositivo) sale de acá, así que acelerarlo acelera el juego.
static std::atomic<int> g_speed{1};
void set_speed(int s) { g_speed = std::max(1, s); }
int speed() { return g_speed; }
uint64_t real_us() {
    static auto t0 = std::chrono::steady_clock::now();
    return (uint64_t)std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count();
}
uint64_t now_us() {
    static std::mutex m;
    static uint64_t last_real = 0, virt = 0;
    std::lock_guard<std::mutex> lk(m);
    uint64_t r = real_us();
    virt += (r - last_real) * (uint64_t)g_speed.load();
    last_real = r;
    return virt;
}

// ---------- Fibras ----------
#ifdef _WIN32
struct Fiber { void* h; };
Fiber* fiber_main() { static Fiber f{ConvertThreadToFiber(nullptr)}; return &f; }
Fiber* fiber_create(void (*fn)(void*), void* arg, size_t stack) {
    auto f = new Fiber{CreateFiberEx(64 * 1024, stack, FIBER_FLAG_FLOAT_SWITCH, (LPFIBER_START_ROUTINE)fn, arg)};
    return f;
}
void fiber_switch(Fiber* to) { SwitchToFiber(to->h); }
void fiber_destroy(Fiber* f) { DeleteFiber(f->h); delete f; }
#elif defined(__aarch64__)
// arm64 (Android): cambio de contexto propio. Se guardan solo los registros que el ABI (AAPCS64)
// obliga a preservar entre llamadas: x19-x30 y d8-d15; el resto ya lo dio por perdido quien llamó.
// Cada fibra guarda su sp; el marco de 160 bytes queda en su propia pila.
extern "C" void lbp_ctx_switch(void** save_sp, void* load_sp);
extern "C" void lbp_fiber_entry();
asm(R"(
    .text
    .global lbp_ctx_switch
    .type lbp_ctx_switch, %function
lbp_ctx_switch:
    sub  sp, sp, #160
    stp  x19, x20, [sp, #0]
    stp  x21, x22, [sp, #16]
    stp  x23, x24, [sp, #32]
    stp  x25, x26, [sp, #48]
    stp  x27, x28, [sp, #64]
    stp  x29, x30, [sp, #80]
    stp  d8,  d9,  [sp, #96]
    stp  d10, d11, [sp, #112]
    stp  d12, d13, [sp, #128]
    stp  d14, d15, [sp, #144]
    mov  x2, sp
    str  x2, [x0]
    mov  sp, x1
    ldp  x19, x20, [sp, #0]
    ldp  x21, x22, [sp, #16]
    ldp  x23, x24, [sp, #32]
    ldp  x25, x26, [sp, #48]
    ldp  x27, x28, [sp, #64]
    ldp  x29, x30, [sp, #80]
    ldp  d8,  d9,  [sp, #96]
    ldp  d10, d11, [sp, #112]
    ldp  d12, d13, [sp, #128]
    ldp  d14, d15, [sp, #144]
    add  sp, sp, #160
    ret
    .size lbp_ctx_switch, .-lbp_ctx_switch

    .global lbp_fiber_entry
    .type lbp_fiber_entry, %function
lbp_fiber_entry:
    mov  x0, x20
    blr  x19
    brk  #0
    .size lbp_fiber_entry, .-lbp_fiber_entry
)");
struct Fiber { void* sp = nullptr; void* mem = nullptr; size_t size = 0; };
static thread_local Fiber* g_cur_fiber = nullptr;
Fiber* fiber_main() {
    static thread_local Fiber f;
    if (!g_cur_fiber) g_cur_fiber = &f;
    return &f;
}
Fiber* fiber_create(void (*fn)(void*), void* arg, size_t stack) {
    const size_t page = 4096;
    stack = (std::max<size_t>(stack, 64 * 1024) + page - 1) & ~(page - 1);
    auto f = new Fiber;
    f->size = stack + page;   // + página de guarda abajo
    f->mem = mmap(nullptr, f->size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (f->mem == MAP_FAILED) { LOGE("fiber", "sin memoria para una pila de %zu B", stack); std::abort(); }
    mprotect(f->mem, page, PROT_NONE);
    uint8_t* top = (uint8_t*)f->mem + f->size;
    uint64_t* frame = (uint64_t*)(top - 160);
    memset(frame, 0, 160);
    frame[0] = (uint64_t)(uintptr_t)fn;    // x19
    frame[1] = (uint64_t)(uintptr_t)arg;   // x20
    frame[11] = (uint64_t)(uintptr_t)&lbp_fiber_entry;   // x30: ret de lbp_ctx_switch salta acá
    f->sp = frame;
    return f;
}
void fiber_switch(Fiber* to) {
    if (!g_cur_fiber) fiber_main();
    Fiber* from = g_cur_fiber;
    if (from == to) return;
    g_cur_fiber = to;
    lbp_ctx_switch(&from->sp, to->sp);
}
void fiber_destroy(Fiber* f) {
    if (f->mem) munmap(f->mem, f->size);
    delete f;
}
#else
#error "fibras: implementar para esta plataforma"
#endif

// ---------- Funciones recompiladas ----------
PspFunc find_func(uint32_t addr) {
    addr &= PSP_ADDR_MASK;
    const PspFuncEntry* b = g_ftab;
    const PspFuncEntry* e = g_ftab + g_fcount;
    auto it = std::lower_bound(b, e, addr, [](const PspFuncEntry& x, uint32_t a) { return x.addr < a; });
    return (it != e && it->addr == addr) ? it->fn : nullptr;
}

void call_psp(PspCtx* c, uint32_t addr) {
    PspFunc f = find_func(addr);
    if (!f) fatal(c, "llamada a función no recompilada 0x%08X", addr);
    f(c);
}

} // namespace rt

// ---------- Entradas desde el código generado ----------
using namespace rt;
extern "C" {

void rt_call_indirect(PspCtx* c, uint32_t from, uint32_t t) {
    PspFunc f = find_func(t);
    if (!f) fatal(c, "jalr en 0x%08X a 0x%08X: no es una función conocida (agregarla como semilla y regenerar)", from, t);
    f(c);
}
void rt_jump_indirect(PspCtx* c, uint32_t from, uint32_t t) {
    PspFunc f = find_func(t);
    if (!f) fatal(c, "jr en 0x%08X a 0x%08X: destino desconocido (¿tabla de saltos no detectada?)", from, t);
    f(c);
}
void rt_bad_branch(PspCtx* c, uint32_t from, uint32_t t) { fatal(c, "rama no resoluble en 0x%08X -> 0x%08X", from, t); }
void rt_unknown(PspCtx* c, uint32_t pc, uint32_t insn) { fatal(c, "instrucción no soportada 0x%08X en 0x%08X", insn, pc); }
void rt_syscall(PspCtx* c, uint32_t pc, uint32_t code) { fatal(c, "syscall directo 0x%X en 0x%08X", code, pc); }
void rt_break(PspCtx* c, uint32_t pc) { fatal(c, "break en 0x%08X", pc); }
void vfpu_unimpl(PspCtx* c, uint32_t pc, uint32_t insn) { fatal(c, "VFPU sin implementar: 0x%08X en 0x%08X", insn, pc); }

}

// ---------- Perro guardián (diagnóstico) ----------
// Si pasan 3 s sin ninguna llamada al sistema, el código del juego está girando en un bucle sin
// ceder (p. ej. esperando una variable que cambia en una interrupción). Se muestrea la dirección
// de ejecución del hilo principal para ubicar la función PSP exacta.
#include <atomic>
#include <thread>
namespace rt {
std::atomic<uint64_t> g_hle_count{0};
void watchdog_start() {
#ifdef _WIN32
    HANDLE main_thread = nullptr;
    DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &main_thread, 0, FALSE, DUPLICATE_SAME_ACCESS);
    std::thread([main_thread] {
        uint64_t last = 0; int idle = 0;
        for (;;) {
            Sleep(1000);
            uint64_t n = g_hle_count.load();
            if (n != last) { last = n; idle = 0; continue; }
            if (++idle < 3) continue;
            std::map<uint32_t, int> hits;
            PspCtx* c = current_ctx();
            for (int i = 0; i < 64; i++) {
                SuspendThread(main_thread);
                CONTEXT ctx{}; ctx.ContextFlags = CONTEXT_CONTROL;
                if (GetThreadContext(main_thread, &ctx)) hits[psp_func_at_host((void*)ctx.Rip)]++;
                ResumeThread(main_thread);
                Sleep(5);
            }
            LOGE("watchdog", "%d s sin llamadas al sistema; el hilo %s gira en:", idle, current_thread_name().c_str());
            for (auto& [f, k] : hits) LOGE("watchdog", "  f_%08X  %d/64 muestras", f, k);
            if (c) LOGE("watchdog", "  ra=0x%08X sp=0x%08X v0=%08X a0=%08X s0=%08X s1=%08X", c->r[31], c->r[29], c->r[2], c->r[4], c->r[16], c->r[17]);
            if (g_logf) fflush(g_logf);
            std::_Exit(3);
        }
    }).detach();
#endif
}
}

// ---------- Preempción ----------
extern "C" volatile int psp_preempt_flag = 0;
extern "C" void rt_preempt(PspCtx* c) {
    (void)c;
    psp_preempt_flag = 0;
    rt::k::poll();
}
namespace rt {
// Temporizador del host: ~1 kHz, como la granularidad de los temporizadores del kernel de la PSP.
void preempt_timer_start() {
#ifdef _WIN32
    timeBeginPeriod(1);
#endif
    std::thread([] {
        for (;;) {
            std::this_thread::sleep_for(std::chrono::microseconds(1000));
            psp_preempt_flag = 1;
        }
    }).detach();
}
}


// ---- Ganchos por función (FUNC_ENTER llama a rt_func_hook si psp_hook[índice] != 0) ----
extern "C" uint8_t psp_hook[1u << 20] = {};

namespace {
constexpr uint32_t hook_idx(uint32_t a) { return ((a - 0x08800000u) >> 2) & 0xFFFFFu; }
// Impulso hacia arriba del salto sostenido (0.0057; constante en 0x08BB1FD8, el objeto lo copia en +0x8C
// al crearse). f_0891013C lo aplica en CADA tick mientras queda tiempo de impulso (+0x84, en segundos):
// a 60 fps son el doble de ticks, así que el impulso por tick va a la mitad para que el total sea igual.
constexpr uint32_t kJumpBoostK = 0x08BB1FD8u, kJumpBoostField = 0x8Cu;
float g_jump_boost_k = 0;
uint32_t g_watch = 0, g_watch_val = 0, g_watch_prev = 0; int g_watch_logs = 0;
std::vector<uint32_t> g_census;   // censo de funciones (F7), ver census_start
bool g_census_on = false;

// Videos Bink a 60 fps: f_0895AF70 (una vez por cuadro del juego, desde f_089E87F4) avanza el video un
// cuadro por llamada. A 60 el video corría al doble y el juego lo cerraba a la mitad (cortando la voz
// del narrador). Se deja pasar la llamada solo si el cuadro real del video (+0xC del estado Bink) va
// atrasado respecto del reloj; si no, recibe un objeto falso con +0xAD != 0 y sale sin hacer nada.
constexpr uint32_t kVideoUpdate = 0x0895AF70u, kBinkHandle = 0x08BE97F8u;

// Resortes de las uniones a 60 fps: al preparar cada unión (f_08A0938C, f_08A097BC) el juego guarda en +0x94
// el exceso de estiramiento multiplicado por 8 (constante en 0x08BA9EE4). Ese empuje se aplica una vez por
// cuadro, así que a 60 el resorte corregía el doble por segundo: el exceso en reposo quedaba a la mitad y las
// teclas de piano se hundían la mitad y no sonaban. A 60 esas dos funciones ven 8/√2 (g_joint_gain60); el resto de las que usan la
// constante (0x088288BC, 0x088299DC, 0x0882BCF0, 0x08908960) siguen viendo 8.
constexpr uint32_t kJointGain = 0x08BA9EE4u;
constexpr uint32_t kJointPrep[] = {0x08A0938Cu, 0x08A097BCu};
constexpr uint32_t kJointGainOthers[] = {0x088288BCu, 0x088299DCu, 0x0882BCF0u, 0x08908960u};
}  // namespace (se reabre abajo)
// 8/√2: con 4 (la mitad) las teclas se hundían bien pero la luz de su interruptor quedaba trabada (la tecla
// ya no rebotaba como a 30); con 8/√2 se comportan igual que a 30 (probado por el usuario).
float rt::g_joint_gain60 = 5.656854f;   // la tecla 9 lo cambia para probar
void rt::joint_gain_cycle() {
    static const float kVals[] = {5.0f, 5.656854f, 6.0f, 6.5f, 7.0f};
    int i = 0; while (i < 5 && kVals[i] != g_joint_gain60) i++;
    g_joint_gain60 = kVals[(i + 1) % 5];
    char t[64]; snprintf(t, sizeof t, "Resorte a 60: %g", g_joint_gain60);
    LOGI("uniones", "%s", t); ui::toast_text(t);
}
namespace {
void set_joint_gain(float v) { uint32_t b; memcpy(&b, &v, 4); w32(kJointGain, b); }
void arm_joint_hooks() {
    for (uint32_t a : kJointPrep) psp_hook[hook_idx(a)] = 1;
    for (uint32_t a : kJointGainOthers) psp_hook[hook_idx(a)] = 1;
}
uint32_t g_video_dummy = 0, g_video_handle = 0, g_video_f0 = 0;
uint64_t g_video_t0 = 0;

}

namespace rt {
void hooks_init() {
    memcpy(&g_jump_boost_k, ptr(kJumpBoostK), 4);
    psp_hook[hook_idx(0x0891013Cu)] = 1;
    g_video_dummy = mem_alloc(0x100, 1, 0);
    memset(ptr(g_video_dummy), 0, 0x100);
    *ptr(g_video_dummy + 0xAD) = 1;
    psp_hook[hook_idx(kVideoUpdate)] = 1;
    arm_joint_hooks();
}
}

extern "C" void rt_func_hook(PspCtx* c, uint32_t a) {
    if (g_census_on) g_census[hook_idx(a)]++;
    switch (a) {
    case 0x0891013Cu: {   // impulso del salto sostenido (a0 = objeto)
        float k = rt::fps60_active() ? g_jump_boost_k * 0.5f : g_jump_boost_k;
        uint32_t b; memcpy(&b, &k, 4);
        w32(c->r[4] + kJumpBoostField, b);
        break;
    }
    case 0x08A0938Cu: case 0x08A097BCu:   // preparar unión: ganancia del resorte según los fps
        set_joint_gain(rt::fps60_active() ? rt::g_joint_gain60 : 8.0f);
        break;
    case 0x088288BCu: case 0x088299DCu: case 0x0882BCF0u: case 0x08908960u:
        set_joint_gain(8.0f);
        break;
    case kVideoUpdate: {   // avance del video Bink (a0 = gestor de video)
        uint32_t bink = r32(kBinkHandle);
        if (!bink || !rt::ge::g_video.fps_unlock) break;
        uint32_t cur = r32(bink + 12), rate = r32(bink + 20), div = r32(bink + 24);
        uint64_t now = rt::now_us();
        // Video nuevo: otro gestor, el cuadro retrocede, cambia el total o se reservó de nuevo el audio del
        // video. El juego reutiliza el mismo gestor, así que sin esto el segundo video corría al doble a
        // 60 fps (el reloj seguía el del anterior) y el juego descartaba partes de la voz.
        static uint32_t last_cur = 0, last_total = 0, last_gen = 0;
        uint32_t total = r32(bink + 8), gen = rt::audio_out2_generation();
        bool fresh = bink != g_video_handle || cur < g_video_f0 || cur < last_cur || total != last_total || gen != last_gen;
        last_cur = cur; last_total = total; last_gen = gen;
        if (fresh) {
            g_video_handle = bink; g_video_t0 = now; g_video_f0 = cur;
            LOGI("video", "video %08X: %u cuadros, desde el cuadro %u, %.2f fps (avance al ritmo del reloj)", bink, r32(bink + 8), cur, div ? (double)rate / div : 0.0);
        }
        if (!rate || !div) break;
        // cuadros que el video ya debería haber avanzado según el reloj (29,97 por segundo)
        uint64_t due = (now - g_video_t0) * rate / ((uint64_t)div * 1000000u);
        bool hold = (uint64_t)(cur - g_video_f0) > due;
        if (hold) c->r[4] = g_video_dummy;   // va adelantado: este cuadro no avanza
        static uint64_t last_log = 0;
        if (now - last_log >= 1000000) {
            last_log = now;
            int64_t played = rt::audio_out2_played_us();
            LOGD("video", "cuadro %u  reloj %llu  audio %.1f cuadros (%.2f s)", cur - g_video_f0, (unsigned long long)due,
                 played < 0 ? -1.0 : played * (double)rate / ((double)div * 1e6), played / 1e6);
        }
        break;
    }
    default: break;
    }
    // Diagnóstico LBP_WATCH_VIDEO: "punto de observación" pobre sobre el cuadro actual del video.
    // Con el gancho en todas las funciones, cuando el valor cambia se informa la función recién
    // entrada, la anterior y el ra (lugar del llamador).
    if (g_watch) {
        uint32_t v = r32(g_watch);
        if (v != g_watch_val) {
            LOGI("watch", "cuadro %u -> %u: al entrar a %08X (ra=%08X), función anterior %08X", g_watch_val, v, a, c->r[31], g_watch_prev);
            g_watch_val = v;
            if (++g_watch_logs >= 16) { g_watch = 0; memset(psp_hook, 0, sizeof psp_hook); psp_hook[hook_idx(0x0891013Cu)] = 1; }
        }
        g_watch_prev = a;
    }
}

void rt::video_watch_start(uint32_t addr) {
    g_watch = addr + 12; g_watch_val = r32(g_watch); g_watch_logs = 0;
    memset(psp_hook, 1, sizeof psp_hook);
    LOGI("watch", "observando el cuadro del video en %08X (vale %u)", addr, g_watch_val);
}

// ---- Censo de funciones (F7): durante 3 s cuenta cuántas veces se entra a cada función del juego y lo
// guarda en census_<fps>_<n>.txt. Sirve para comparar 30 y 60 fps haciendo lo mismo (qué corre en uno y no en el otro).
namespace {


uint64_t g_census_end = 0;
int g_census_n = 0;
void restore_hooks() {
    memset(psp_hook, 0, sizeof psp_hook);
    psp_hook[hook_idx(0x0891013Cu)] = 1;
    psp_hook[hook_idx(kVideoUpdate)] = 1;
    arm_joint_hooks();
}
}

void rt::census_start() {
    if (g_census_on) return;
    g_census.assign(1u << 20, 0);
    memset(psp_hook, 1, sizeof psp_hook);
    g_census_on = true;
    g_census_end = now_us() + 5000000;
    LOGI("censo", "grabando 5 s (%d fps)", fps60_active() ? 60 : 30);
    ui::toast_text(std::string("Grabando 5 s a ") + (fps60_active() ? "60" : "30") + " fps...");
}

void rt::census_tick() {
    if (!g_census_on || now_us() < g_census_end) return;
    g_census_on = false;
    restore_hooks();
    char name[64];
    snprintf(name, sizeof name, "census_%d_%d.txt", fps60_active() ? 60 : 30, ++g_census_n);
    if (FILE* f = fopen(name, "w")) {
        for (uint32_t i = 0; i < g_census.size(); i++)
            if (g_census[i]) fprintf(f, "%08X %u\n", 0x08800000u + i * 4, g_census[i]);
        fclose(f);
    }
    LOGI("censo", "guardado %s", name);
    ui::toast_text(std::string("Guardado: ") + name);
}

// ---- Volcado de uniones (F8): guarda cada unión del mundo físico (listas en mundo+0x2010, 4 de 0xC bytes:
// +4 inicio, +8 fin de un arreglo de punteros) con sus campos y los de sus dos cuerpos, en joints_<fps>_<n>.txt.
void rt::joints_dump() {
    static int n = 0;
    const uint32_t world = 0x08BED610u;
    char name[64];
    snprintf(name, sizeof name, "joints_%d_%d.txt", fps60_active() ? 60 : 30, ++n);
    FILE* f = fopen(name, "w");
    if (!f) return;
    auto dumpf = [&](uint32_t base, uint32_t from, uint32_t to) {
        for (uint32_t o = from; o < to; o += 4) { uint32_t u = r32(base + o); float x; memcpy(&x, &u, 4);
            if (u > 0x08800000u && u < 0x0A000000u) fprintf(f, " %02X=p%08X", o, u); else fprintf(f, " %02X=%g", o, x); }
    };
    int count = 0;
    for (int l = 0; l < 4; l++) {
        uint32_t b = r32(world + 0x2010 + l * 12 + 4), e = r32(world + 0x2010 + l * 12 + 8);
        if (!b || e < b || e - b > 0x4000) continue;
        for (uint32_t p = b; p < e; p += 4) {
            uint32_t j = r32(p);
            if (!j) continue;
            fprintf(f, "J lista%d %08X vt=%08X:", l, j, r32(j));
            dumpf(j, 4, 0xB8);
            fprintf(f, "\n");
            for (int k = 1; k <= 2; k++) { uint32_t body = r32(j + 4 * k);
                if (body < 0x08800000u || body >= 0x0A000000u) continue;
                fprintf(f, "  B%d %08X:", k, body); dumpf(body, 0, 0x100); fprintf(f, "\n"); }
            count++;
        }
    }
    // Contactos activos: arreglo en mundo+0x571C (0xB0 bytes cada uno), cantidad en mundo+0x2820.
    {
        uint32_t arr = r32(world + 0x571C), cnt = r32(world + 0x2820);
        if (arr && cnt < 4096) for (uint32_t i = 0; i < cnt; i++) {
            uint32_t ct = arr + i * 0xB0;
            fprintf(f, "C %u A=%08X B=%08X:", i, r32(ct + 4), r32(ct + 8));
            dumpf(ct, 0x0C, 0xB0);
            fprintf(f, "\n");
        }
        fprintf(f, "contactos %u\n", cnt);
    }
    fclose(f);
    LOGI("uniones", "guardado %s (%d uniones)", name, count);
    ui::toast_text(std::string("Guardado: ") + name);
}
