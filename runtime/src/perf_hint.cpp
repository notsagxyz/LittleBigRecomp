// Aviso de rendimiento a Android (ADPF, "Performance Hint"): se le dice al sistema cuánto debe durar
// el trabajo de cada cuadro y cuánto duró de verdad. Sin esto, cuando el juego espera el vblank el
// gobernador ve el procesador a medias, le baja la frecuencia (o pasa el hilo a un núcleo chico) y el
// mismo trabajo tarda el doble: el juego queda clavado en 30 fps por un rato "de la nada".
// API de Android 13 (33); se busca con dlsym porque la app arranca desde Android 8.
#include "rt.h"
#ifdef __ANDROID__
#include <dlfcn.h>
#include <sched.h>
#include <unistd.h>
#include <cstdint>

namespace {
struct Mgr; struct Sess;
using GetMgrFn = Mgr* (*)();
using CreateFn = Sess* (*)(Mgr*, const int32_t*, size_t, int64_t);
using UpdTargetFn = int (*)(Sess*, int64_t);
using ReportFn = int (*)(Sess*, int64_t);
using PreferEffFn = int (*)(Sess*, bool);
Sess* g_sess = nullptr;
UpdTargetFn g_upd = nullptr;
ReportFn g_report = nullptr;
int64_t g_target_ns = 0;
bool g_tried = false;

void init(int64_t target_ns) {
    g_tried = true;
    void* lib = dlopen("libandroid.so", RTLD_NOW);
    if (!lib) { LOGI("perf", "sin libandroid: no se avisa el rendimiento"); return; }
    auto get_mgr = (GetMgrFn)dlsym(lib, "APerformanceHint_getManager");
    auto create = (CreateFn)dlsym(lib, "APerformanceHint_createSession");
    g_upd = (UpdTargetFn)dlsym(lib, "APerformanceHint_updateTargetWorkDuration");
    g_report = (ReportFn)dlsym(lib, "APerformanceHint_reportActualWorkDuration");
    auto prefer_eff = (PreferEffFn)dlsym(lib, "APerformanceHint_setPreferPowerEfficiency");
    if (!get_mgr || !create || !g_upd || !g_report) { LOGI("perf", "Android sin Performance Hint (necesita 13 o más)"); return; }
    Mgr* m = get_mgr();
    int32_t tid = (int32_t)gettid();
    g_sess = m ? create(m, &tid, 1, target_ns) : nullptr;
    if (!g_sess) { LOGI("perf", "Performance Hint: el sistema no dio sesión"); return; }
    if (prefer_eff) prefer_eff(g_sess, false);
    g_target_ns = target_ns;
    LOGI("perf", "Performance Hint activo para el hilo del juego (%d), objetivo %.1f ms", tid, target_ns / 1e6);
}
}  // namespace

void rt::perf_frame(uint64_t work_us, uint64_t target_us) {
    int64_t target_ns = (int64_t)target_us * 1000;
    if (!g_tried) init(target_ns);
    if (!g_sess) return;
    if (target_ns != g_target_ns) { g_upd(g_sess, target_ns); g_target_ns = target_ns; }
    if (work_us > 0 && work_us < 1000000) g_report(g_sess, (int64_t)work_us * 1000);
}
int rt::perf_cpu() { return sched_getcpu(); }
#else
void rt::perf_frame(uint64_t, uint64_t) {}
int rt::perf_cpu() { return -1; }
#endif

// Estado para el registro: frecuencia actual del núcleo del hilo y margen térmico (0 = frío, 1 = el
// sistema empieza a limitar). Sirve para distinguir "el juego pide más" de "el teléfono se calentó".
#ifdef __ANDROID__
#include <cstdio>
namespace {
using AcqFn = void* (*)();
using HeadFn = float (*)(void*, int);
void* g_thermal = nullptr;
HeadFn g_headroom = nullptr;
bool g_th_tried = false;
}
std::string rt::perf_status() {
    if (!g_th_tried) {
        g_th_tried = true;
        if (void* lib = dlopen("libandroid.so", RTLD_NOW)) {
            auto acq = (AcqFn)dlsym(lib, "AThermal_acquireManager");
            g_headroom = (HeadFn)dlsym(lib, "AThermal_getThermalHeadroom");
            if (acq && g_headroom) g_thermal = acq();
        }
    }
    int cpu = sched_getcpu();
    char path[96], out[64];
    snprintf(path, sizeof path, "/sys/devices/system/cpu/cpu%d/cpufreq/scaling_cur_freq", cpu);
    long khz = 0;
    if (FILE* f = fopen(path, "r")) { if (fscanf(f, "%ld", &khz) != 1) khz = 0; fclose(f); }
    float head = g_thermal ? g_headroom(g_thermal, 0) : -1.0f;
    snprintf(out, sizeof out, "cpu %d a %.2f GHz  térmico %.2f", cpu, khz / 1e6, head);
    return out;
}
#else
std::string rt::perf_status() { return "cpu -"; }
#endif
