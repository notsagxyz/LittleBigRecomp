// Despacho HLE: cada import del EBOOT (por NID) se enlaza al arrancar con su handler por nombre.
#include <algorithm>
#include <cstring>
#include "kernel.h"
#include <map>
#include <string>
#include <vector>

struct NidName { uint32_t nid; const char* name; };
extern const NidName g_nid_names[];
extern const unsigned g_nid_name_count;

namespace rt {

static std::map<std::string, k::HleFn>& handlers() { static std::map<std::string, k::HleFn> h; return h; }
static std::vector<k::HleFn> g_bound;
static std::vector<const char*> g_names;
static std::vector<uint64_t> g_calls;
static std::vector<bool> g_warned;

const char* nid_name(uint32_t nid) {
    static std::map<uint32_t, const char*> m;
    if (m.empty()) for (unsigned i = 0; i < g_nid_name_count; i++) m[g_nid_names[i].nid] = g_nid_names[i].name;
    auto it = m.find(nid);
    return it == m.end() ? nullptr : it->second;
}

void k::hle_register(const char* name, HleFn fn) { handlers()[name] = fn; }

void register_sys_handlers();
void register_io_handlers();
void register_audio_handlers();
void register_savedata_handlers();

void hle_init() {
    k::register_handlers();
    register_sys_handlers();
    register_io_handlers();
    register_audio_handlers();
    register_savedata_handlers();
    // alias: misma semántica que otra función
    handlers()["sceKernelCpuResumeIntrWithSync"] = handlers()["sceKernelCpuResumeIntr"];
    g_bound.assign(psp_import_count, nullptr);
    g_names.assign(psp_import_count, nullptr);
    g_calls.assign(psp_import_count, 0);
    g_warned.assign(psp_import_count, false);
    unsigned bound = 0;
    for (unsigned i = 0; i < psp_import_count; i++) {
        const char* n = nid_name(psp_imports[i].nid);
        g_names[i] = n;
        if (n) { auto it = handlers().find(n); if (it != handlers().end()) { g_bound[i] = it->second; bound++; } }
    }
    LOGI("hle", "imports enlazados: %u de %u", bound, psp_import_count);
}

} // namespace rt

using namespace rt;
extern "C" void hle_call(PspCtx* c, unsigned idx) {
    g_calls[idx]++;
    rt::g_hle_count.fetch_add(1, std::memory_order_relaxed);
    if (k::HleFn f = g_bound[idx]) {
        LOGT("hle", "%s(%08X, %08X, %08X, %08X) desde 0x%08X", g_names[idx], c->r[4], c->r[5], c->r[6], c->r[7], c->cur_func);
        f(c);
        k::poll();
        return;
    }
    if (!g_warned[idx]) {
        g_warned[idx] = true;
        LOGW("hle", "sin implementar: %s::%s (NID 0x%08X) a0=%08X a1=%08X a2=%08X -> 0  [desde 0x%08X]",
             psp_imports[idx].lib, g_names[idx] ? g_names[idx] : "?", psp_imports[idx].nid, c->r[4], c->r[5], c->r[6], c->cur_func);
    }
    c->r[2] = 0;
}

namespace rt {
// Diagnóstico: llamadas al sistema desde el último volcado (las más frecuentes primero).
void hle_dump_calls() {
    static std::vector<uint64_t> last;
    if (last.size() != g_calls.size()) last.assign(g_calls.size(), 0);
    std::vector<std::pair<uint64_t, size_t>> v;
    for (size_t i = 0; i < g_calls.size(); i++) if (g_calls[i] != last[i]) v.push_back({g_calls[i] - last[i], i});
    std::sort(v.rbegin(), v.rend());
    for (size_t k = 0; k < v.size() && k < 25; k++)
        LOGI("llamadas", "%8llu %s", (unsigned long long)v[k].first, g_names[v[k].second] ? g_names[v[k].second] : "?");
    last = g_calls;
    // Totales de audio (diagnóstico de la fase 3).
    std::string line;
    for (size_t i = 0; i < g_calls.size(); i++) {
        const char* n = g_names[i];
        if (!n || !g_calls[i]) continue;
        if (strncmp(n, "__sceSas", 8) && strncmp(n, "sceAtrac", 8) && strncmp(n, "sceAudio", 8)) continue;
        line += std::string(n) + "=" + std::to_string(g_calls[i]) + " ";
    }
    if (!line.empty()) LOGI("audio", "totales: %s", line.c_str());
}
}
