// Android: el APK no lleva código del juego. La primera vez, el teléfono traduce el ejecutable del ISO
// del usuario a C (psprecomp, incluido como biblioteca), lo compila con el Clang que viene en el APK
// (libllvm.so, un ejecutable con clang y lld juntos) usando todos los núcleos, lo enlaza en
// libgame.so y lo carga con dlopen. Lo compilado queda guardado: las veces siguientes arranca directo.
#include "rt.h"
#include "launcher.h"
#ifdef PSP_GAME_DYNAMIC
#include <dlfcn.h>
#include <fcntl.h>
#include <cerrno>
#include <sys/wait.h>
#include <unistd.h>
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <thread>
#include <chrono>

extern "C" {
const PspFuncEntry* psp_func_table_p = nullptr;
const unsigned* psp_func_count_p = nullptr;
const PspImport* psp_imports_p = nullptr;
const unsigned* psp_import_count_p = nullptr;
const uint32_t *psp_entry_p = nullptr, *psp_gp_p = nullptr, *psp_image_base_p = nullptr, *psp_image_size_p = nullptr,
               *psp_mem_size_p = nullptr;
int psprecomp_run(const char* elf_path, const char* out_dir, const char* overrides, void (*log_fn)(const char*));
}
extern char** environ;

namespace fs = std::filesystem;

namespace {
struct Embedded { const char* name; const char* text; };
const Embedded kEmbedded[] = {
#include "device_headers.inc"
};

// Identifica lo que entra a la compilación: si cambia (cabeceras, reemplazos, opciones, versión de
// Clang), el juego se recompila; una actualización de la app que no toca nada de esto no recompila.
const char* kCompilerId = "llvm-23.1.7 -O2 -fno-strict-aliasing -fPIC v1";
uint64_t build_id() {
    uint64_t h = 1469598103934665603ull;
    auto mix = [&](const char* s) { for (; *s; s++) h = (h ^ (uint8_t)*s) * 1099511628211ull; h = (h ^ 0xFF) * 1099511628211ull; };
    mix(kCompilerId);
    for (auto& e : kEmbedded) { mix(e.name); mix(e.text); }
    return h;
}

void psprecomp_log(const char* m) { LOGI("recomp", "%s", m); }

bool write_file(const fs::path& p, const void* data, size_t n) {
    FILE* f = fopen(p.c_str(), "wb");
    if (!f) return false;
    bool ok = fwrite(data, 1, n, f) == n;
    return fclose(f) == 0 && ok;
}
std::string read_text(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(f), {});
}

// Corre el compilador (argv[0] elige la herramienta: "clang" o "ld.lld"); devuelve el código de salida.
// La salida de errores va a `log`, que se muestra si falla.
int run_tool(const std::string& exe, const std::vector<std::string>& args, const fs::path& log) {
    std::vector<char*> argv;
    for (auto& a : args) argv.push_back(const_cast<char*>(a.c_str()));
    argv.push_back(nullptr);
    // fork + exec (posix_spawn recién existe desde Android 9). En el hijo solo llamadas seguras.
    pid_t pid = fork();
    if (pid == 0) {
        int fd = open(log.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (fd >= 0) { dup2(fd, 2); close(fd); }
        int nul = open("/dev/null", O_WRONLY);
        if (nul >= 0) { dup2(nul, 1); close(nul); }
        execve(exe.c_str(), argv.data(), environ);
        _exit(127);
    }
    if (pid < 0) { LOGE("build", "no se pudo ejecutar %s: %s", exe.c_str(), strerror(errno)); return -1; }
    int st = 0;
    waitpid(pid, &st, 0);
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

void log_tail(const fs::path& log) {
    std::string s = read_text(log);
    if (s.size() > 1500) s = s.substr(s.size() - 1500);
    if (!s.empty()) LOGE("build", "%s", s.c_str());
}

bool build(const std::string& libdir, const fs::path& dir, const std::vector<uint8_t>& elf, const rt::launcher::Progress& progress) {
    const std::string cc = libdir + "/libllvm.so";
    const fs::path gen = dir / "gen", sys = gen / "sys", obj = dir / "obj";
    std::error_code ec;
    fs::remove_all(gen, ec); fs::remove_all(obj, ec);
    fs::create_directories(sys); fs::create_directories(obj);

    // 1. Traducir el ejecutable a C
    progress(0.02f, "Translating the game code...");
    if (!write_file(dir / "eboot.elf", elf.data(), elf.size())) return false;
    std::string overrides;
    for (auto& e : kEmbedded) {
        bool system = !strcmp(e.name, "stdint.h") || !strcmp(e.name, "string.h") || !strcmp(e.name, "math.h") || !strcmp(e.name, "float.h");
        if (!strcmp(e.name, "overrides.txt")) { overrides = e.text; continue; }
        if (!write_file((system ? sys : gen) / e.name, e.text, strlen(e.text))) return false;
    }
    int nfiles = psprecomp_run((dir / "eboot.elf").c_str(), gen.c_str(), overrides.c_str(), psprecomp_log);
    fs::remove(dir / "eboot.elf", ec);
    if (nfiles <= 0) { LOGE("build", "la traducción falló"); return false; }

    // 2. Compilar cada archivo en paralelo (mismas opciones que la versión de siempre)
    std::vector<std::string> srcs;
    for (int i = 0; i < nfiles; i++) { char n[32]; snprintf(n, sizeof n, "funcs_%03d.c", i); srcs.push_back(n); }
    srcs.push_back("func_table.c");
    srcs.push_back("imports.c");
    std::atomic<size_t> next{0}, done{0};
    std::atomic<bool> failed{false};
    const unsigned workers = std::max(1u, std::min<unsigned>(std::thread::hardware_concurrency(), 8));
    LOGI("build", "compilando %zu archivos con %u procesos", srcs.size(), workers);
    progress(0.10f, "Compiling for your phone...");
    std::vector<std::thread> pool;
    for (unsigned w = 0; w < workers; w++) pool.emplace_back([&] {
        for (size_t i; !failed && (i = next++) < srcs.size();) {
            const std::string& s = srcs[i];
            fs::path o = obj / (s.substr(0, s.size() - 2) + ".o"), log = obj / (s + ".log");
            int r = run_tool(cc, {"clang", "--target=aarch64-linux-android26", "-O2", "-w", "-fno-strict-aliasing", "-fPIC",
                                  "-ffunction-sections", "-fdata-sections", "-nostdinc", "-isystem", sys.string(),
                                  "-I", gen.string(), "-c", (gen / s).string(), "-o", o.string()}, log);
            if (r != 0) { LOGE("build", "falló la compilación de %s", s.c_str()); log_tail(log); failed = true; return; }
            size_t d = ++done;
            progress(0.10f + 0.82f * d / srcs.size(), "Compiling for your phone... (" + std::to_string(d) + "/" + std::to_string(srcs.size()) + ")");
        }
    });
    for (auto& t : pool) t.join();
    if (failed) return false;

    // 3. Enlazar libgame.so contra el runtime (libmain.so) y las bibliotecas del sistema
    progress(0.94f, "Finishing...");
    std::vector<std::string> link = {"ld.lld", "-shared", "-soname", "libgame.so", "-z", "max-page-size=16384",
                                     "-z", "noexecstack", "--hash-style=gnu", "--gc-sections", "--allow-shlib-undefined",
                                     "-o", (dir / "libgame.so.tmp").string()};
    for (auto& s : srcs) link.push_back((obj / (s.substr(0, s.size() - 2) + ".o")).string());
    link.push_back(libdir + "/libmain.so");
    link.push_back("/system/lib64/libm.so");
    link.push_back("/system/lib64/libc.so");
    if (run_tool(cc, link, obj / "link.log") != 0) { LOGE("build", "falló el enlazado"); log_tail(obj / "link.log"); return false; }
    fs::rename(dir / "libgame.so.tmp", dir / "libgame.so", ec);
    if (ec) return false;
    fs::remove_all(obj, ec);
    fs::remove_all(gen, ec);
    progress(1.0f, "Ready");
    return true;
}

bool load(const fs::path& so) {
    void* h = dlopen(so.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!h) { LOGE("build", "no se pudo cargar el juego compilado: %s", dlerror()); return false; }
    auto sym = [&](const char* n) { void* p = dlsym(h, n); if (!p) LOGE("build", "falta %s en libgame.so", n); return p; };
    psp_func_table_p = (const PspFuncEntry*)sym("psp_func_table");
    psp_func_count_p = (const unsigned*)sym("psp_func_count");
    psp_imports_p = (const PspImport*)sym("psp_imports");
    psp_import_count_p = (const unsigned*)sym("psp_import_count");
    psp_entry_p = (const uint32_t*)sym("psp_entry");
    psp_gp_p = (const uint32_t*)sym("psp_gp");
    psp_image_base_p = (const uint32_t*)sym("psp_image_base");
    psp_image_size_p = (const uint32_t*)sym("psp_image_size");
    psp_mem_size_p = (const uint32_t*)sym("psp_mem_size");
    if (!psp_func_table_p || !psp_func_count_p || !psp_imports_p || !psp_import_count_p || !psp_entry_p || !psp_gp_p ||
        !psp_image_base_p || !psp_image_size_p || !psp_mem_size_p) return false;
    rt::set_func_table(psp_func_table_p, *psp_func_count_p);
    LOGI("build", "juego cargado: %u funciones", *psp_func_count_p);
    return true;
}
}  // namespace

// Deja listo el código del juego para el ISO montado: lo carga si ya estaba compilado para este mismo
// ejecutable y esta versión de la app; si no, lo prepara (con pantalla de progreso) y lo carga.
bool rt::game_prepare(const std::string& libdir, const std::string& datadir) {
    std::vector<uint8_t> elf;
    if (!eboot_elf_from_iso(elf)) return false;
    uint64_t h = 1469598103934665603ull;
    for (uint8_t b : elf) h = (h ^ b) * 1099511628211ull;
    char stamp[96];
    snprintf(stamp, sizeof stamp, "%016llx %zu %016llx", (unsigned long long)h, elf.size(), (unsigned long long)build_id());

    const fs::path dir = fs::path(datadir) / "game";
    std::error_code ec;
    fs::create_directories(dir, ec);
    if (read_text(dir / "stamp") == stamp && fs::exists(dir / "libgame.so") && load(dir / "libgame.so")) return true;

    fs::remove(dir / "stamp", ec);
    fs::remove(dir / "libgame.so", ec);
    auto t0 = std::chrono::steady_clock::now();
    bool ok = rt::launcher::run_task("Preparing the game", [&](const rt::launcher::Progress& p) { return build(libdir, dir, elf, p); });
    if (!ok) return false;
    LOGI("build", "juego preparado en %.0f s", std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
    write_file(dir / "stamp", stamp, strlen(stamp));
    return load(dir / "libgame.so");
}
#endif
