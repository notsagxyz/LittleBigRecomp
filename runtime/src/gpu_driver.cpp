#include "gpu_driver.h"
#include "rt.h"
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <sstream>
#ifdef __ANDROID__
#include <SDL3/SDL.h>
#include <adrenotools/driver.h>
#include <dirent.h>
#include <dlfcn.h>
#include <sys/stat.h>
#endif

namespace rt::gpu_driver {

#ifdef __ANDROID__
namespace {

std::string root() {
    const char* p = SDL_GetAndroidInternalStoragePath();
    return std::string(p ? p : ".") + "/drivers/";
}

// Valor de una clave de texto en el meta.json que escribe Drivers.java (formato simple, sin anidar).
std::string json_str(const std::string& s, const char* key) {
    std::string k = std::string("\"") + key + "\"";
    size_t p = s.find(k);
    if (p == std::string::npos) return "";
    p = s.find(':', p + k.size());
    if (p == std::string::npos) return "";
    p = s.find('"', p);
    if (p == std::string::npos) return "";
    std::string r;
    for (size_t i = p + 1; i < s.size() && s[i] != '"'; i++) {
        if (s[i] == '\\' && i + 1 < s.size()) { i++; r += s[i] == '/' ? '/' : s[i]; }
        else r += s[i];
    }
    return r;
}

bool load(const std::string& id, Info& out) {
    std::ifstream f(root() + id + "/meta.json");
    if (!f) return false;
    std::stringstream ss; ss << f.rdbuf();
    out.id = id;
    out.lib = json_str(ss.str(), "libraryName");
    out.name = json_str(ss.str(), "name");
    if (out.name.empty()) out.name = out.lib;
    struct stat st{};
    return !out.lib.empty() && out.lib.find('/') == std::string::npos && stat((root() + id + "/" + out.lib).c_str(), &st) == 0;
}

std::string guard_path() { return root() + ".starting"; }

}  // namespace

std::vector<Info> list() {
    std::vector<Info> r;
    if (DIR* d = opendir(root().c_str())) {
        while (dirent* e = readdir(d)) {
            if (e->d_name[0] == '.') continue;
            Info i;
            if (load(e->d_name, i)) r.push_back(i);
        }
        closedir(d);
    }
    std::sort(r.begin(), r.end(), [](const Info& a, const Info& b) { return a.name < b.name; });
    return r;
}

bool find(const std::string& id, Info& out) { return !id.empty() && id.find('/') == std::string::npos && load(id, out); }
std::string dir(const std::string& id) { return root() + id + "/"; }

void guard_begin() {
    mkdir(root().c_str(), 0700);
    if (FILE* f = fopen(guard_path().c_str(), "w")) fclose(f);
}
void guard_end() { remove(guard_path().c_str()); }
bool guard_tripped() {
    struct stat st{};
    return stat(guard_path().c_str(), &st) == 0;
}

void* open(const Info& d) {
    // libadrenotools necesita la carpeta donde Android instaló las .so de la app (están sus ganchos)
    Dl_info di{};
    if (!dladdr((void*)&open, &di) || !di.dli_fname) return nullptr;
    std::string libdir = di.dli_fname;
    libdir = libdir.substr(0, libdir.rfind('/') + 1);
    std::string tmp = root() + ".tmp/";
    mkdir(tmp.c_str(), 0700);
    void* h = adrenotools_open_libvulkan(RTLD_NOW, ADRENOTOOLS_DRIVER_CUSTOM, tmp.c_str(), libdir.c_str(),
                                         dir(d.id).c_str(), d.lib.c_str(), nullptr, nullptr);
    if (!h) { LOGE("vk", "driver propio: libadrenotools no pudo abrir %s%s", dir(d.id).c_str(), d.lib.c_str()); return nullptr; }
    void* gipa = dlsym(h, "vkGetInstanceProcAddr");
    if (!gipa) LOGE("vk", "driver propio: sin vkGetInstanceProcAddr");
    return gipa;
}

#else   // PC: siempre el driver del sistema

std::vector<Info> list() { return {}; }
bool find(const std::string&, Info&) { return false; }
std::string dir(const std::string&) { return ""; }
void guard_begin() {}
void guard_end() {}
bool guard_tripped() { return false; }
void* open(const Info&) { return nullptr; }

#endif

}
