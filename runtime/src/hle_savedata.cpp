// sceUtilitySavedata: partidas guardadas en la carpeta del Memory Stick del host.
//
// Disposición: <memstick>/PSP/SAVEDATA/<gameName><saveName>/
//   <fileName>   datos del juego, EN CLARO (la PSP los cifra con la clave del juego; acá el único
//                lector es este runtime, así que no hace falta)
//   PARAM.SFO    título, subtítulo, detalle (formato SFO real, legible por otras herramientas)
//   ICON0.PNG, ICON1.PMF, PIC1.PNG, SND0.AT3   si el juego los manda
//   SECURE.LST   nombres de los archivos guardados en modo "secure" (para el modo FILES)
//
// Estructura SceUtilitySavedataParam (0x600 bytes); offsets usados abajo:
//   +4 idioma, +48 mode, +52 bind, +56 overwriteMode, +60 gameName[13], +76 saveName[20],
//   +96 saveNameList, +100 fileName[13], +116 dataBuf, +120 dataBufSize, +124 dataSize,
//   +128 title[0x80], +256 savedataTitle[0x80], +384 detail[0x400], +1408 parentalLevel,
//   +1412/+1428/+1444/+1460 icon0/icon1/pic1/snd0 {buf, bufSize, size, ?}, +1476 newData,
//   +1480 focus, +1488 msFree, +1492 msData, +1496 utilityData, +1500 key[16],
//   +1516 secureVersion, +1524 idList, +1528 fileList, +1532 sizeInfo
#include "kernel.h"
#include "ui.h"
#include <algorithm>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <set>
#include <sys/stat.h>
#include <vector>

namespace fs = std::filesystem;

namespace rt {
std::string io_memstick_dir();

namespace {

// Códigos de error del firmware
constexpr uint32_t LOAD_NO_DATA = 0x80110307, LOAD_FILE_NOT_FOUND = 0x80110309, LOAD_DATA_BROKEN = 0x80110306,
                   LOAD_PARAM = 0x80110308, RW_NO_DATA = 0x80110327, RW_FILE_NOT_FOUND = 0x80110329,
                   RW_DATA_BROKEN = 0x80110326, RW_BAD_PARAMS = 0x80110328, SAVE_PARAM = 0x80110388,
                   SAVE_ACCESS = 0x80110385, DELETE_NO_DATA = 0x80110347, SIZES_NO_DATA = 0x801103C7;

constexpr uint64_t kFreeBytes = 1ull << 30;   // 1 GB libres (coincide con lo que informa devctl)
constexpr uint32_t kCluster = 0x8000;         // 32 KB por cluster

const char* kModeNames[] = {"AUTOLOAD", "AUTOSAVE", "LOAD", "SAVE", "LISTLOAD", "LISTSAVE", "LISTDELETE", "LISTALLDELETE",
                            "SIZES", "AUTODELETE", "DELETE", "LIST", "FILES", "MAKEDATASECURE", "MAKEDATA", "READDATASECURE",
                            "READDATA", "WRITEDATASECURE", "WRITEDATA", "ERASESECURE", "ERASE", "DELETEDATA", "GETSIZE"};

std::string fixed(uint32_t a, size_t n) { std::string s((const char*)ptr(a), n); s.resize(strnlen(s.c_str(), n)); return s; }
void put_fixed(uint32_t a, size_t n, const std::string& s) { memset(ptr(a), 0, n); memcpy(ptr(a), s.data(), std::min(n - 1, s.size())); }

fs::path save_root() { return fs::path(io_memstick_dir()) / "PSP" / "SAVEDATA"; }

bool read_file(const fs::path& p, std::vector<uint8_t>& out) {
    std::ifstream f(p, std::ios::binary);
    if (!f) return false;
    out.assign(std::istreambuf_iterator<char>(f), {});
    return true;
}
bool write_file(const fs::path& p, const uint8_t* d, size_t n) {
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    if (!f) return false;
    f.write((const char*)d, (std::streamsize)n);
    return (bool)f;
}

// Comodines de la PSP en nombres de partida: '*' cualquier secuencia, '?' un carácter.
bool glob(const char* p, const char* s) {
    if (!*p) return !*s;
    if (*p == '*') return glob(p + 1, s) || (*s && glob(p, s + 1));
    if (*s && (*p == '?' || *p == *s)) return glob(p + 1, s + 1);
    return false;
}

// ---- PARAM.SFO (formato estándar de la PSP) ----
struct SfoEntry { std::string key; bool is_int; std::string str; uint32_t num; uint32_t max_len; };

std::vector<uint8_t> sfo_build(std::vector<SfoEntry> e) {
    std::sort(e.begin(), e.end(), [](auto& a, auto& b) { return a.key < b.key; });
    std::vector<uint8_t> keys, data;
    std::vector<uint8_t> index;
    auto p16 = [](std::vector<uint8_t>& v, uint32_t x) { v.push_back(x & 0xFF); v.push_back((x >> 8) & 0xFF); };
    auto p32 = [](std::vector<uint8_t>& v, uint32_t x) { for (int i = 0; i < 4; i++) v.push_back((x >> (8 * i)) & 0xFF); };
    for (auto& x : e) {
        uint32_t koff = (uint32_t)keys.size(), doff = (uint32_t)data.size();
        keys.insert(keys.end(), x.key.begin(), x.key.end()); keys.push_back(0);
        uint32_t len, maxl;
        if (x.is_int) { len = maxl = 4; p32(data, x.num); }
        else {
            len = (uint32_t)x.str.size() + 1; maxl = std::max(x.max_len, (len + 3) & ~3u);
            std::vector<uint8_t> buf(maxl, 0); memcpy(buf.data(), x.str.data(), std::min<size_t>(x.str.size(), maxl - 1));
            data.insert(data.end(), buf.begin(), buf.end());
            len = std::min(len, maxl);
        }
        p16(index, koff); p16(index, x.is_int ? 0x0404 : 0x0204); p32(index, len); p32(index, maxl); p32(index, doff);
    }
    while (keys.size() % 4) keys.push_back(0);
    std::vector<uint8_t> out = {0, 'P', 'S', 'F'};
    p32(out, 0x0101);
    uint32_t ktab = 20 + (uint32_t)index.size(), dtab = ktab + (uint32_t)keys.size();
    p32(out, ktab); p32(out, dtab); p32(out, (uint32_t)e.size());
    out.insert(out.end(), index.begin(), index.end());
    out.insert(out.end(), keys.begin(), keys.end());
    out.insert(out.end(), data.begin(), data.end());
    return out;
}

bool sfo_parse(const std::vector<uint8_t>& b, std::vector<SfoEntry>& out) {
    if (b.size() < 20 || memcmp(b.data(), "\0PSF", 4) != 0) return false;
    auto r32le = [&](size_t o) { uint32_t v; memcpy(&v, &b[o], 4); return v; };
    auto r16le = [&](size_t o) { uint16_t v; memcpy(&v, &b[o], 2); return v; };
    uint32_t ktab = r32le(8), dtab = r32le(12), n = r32le(16);
    if (20 + (size_t)n * 16 > b.size()) return false;
    for (uint32_t i = 0; i < n; i++) {
        size_t ix = 20 + (size_t)i * 16;
        uint32_t koff = r16le(ix), fmt = r16le(ix + 2), len = r32le(ix + 4), maxl = r32le(ix + 8), doff = r32le(ix + 12);
        if (ktab + koff >= b.size() || dtab + doff + len > b.size()) return false;
        SfoEntry e;
        e.key = (const char*)&b[ktab + koff];
        e.is_int = fmt == 0x0404; e.max_len = maxl; e.num = 0;
        if (e.is_int) e.num = r32le(dtab + doff);
        else e.str.assign((const char*)&b[dtab + doff], strnlen((const char*)&b[dtab + doff], len));
        out.push_back(e);
    }
    return true;
}

// ---- utilidades de la estructura ----
struct Req {
    uint32_t p;
    int mode;
    std::string game, save, file;
    uint32_t P(uint32_t off) const { return r32(p + off); }
};

void put_time(uint32_t a, std::time_t t) {
    std::tm tm{};
#ifdef _WIN32
    localtime_s(&tm, &t);
#else
    localtime_r(&t, &tm);
#endif
    uint16_t v[6] = {(uint16_t)(tm.tm_year + 1900), (uint16_t)(tm.tm_mon + 1), (uint16_t)tm.tm_mday,
                     (uint16_t)tm.tm_hour, (uint16_t)tm.tm_min, (uint16_t)(tm.tm_sec & ~1)};   // FAT: segundos pares
    memcpy(ptr(a), v, 12); w32(a + 12, 0);
}
std::time_t mtime_of(const fs::path& p) {
    struct stat st{};
    return stat(p.string().c_str(), &st) == 0 ? st.st_mtime : std::time(nullptr);
}

std::string space_text(uint64_t bytes) {
    char b[16];
    uint64_t kb = (bytes + 1023) / 1024;
    if (kb < 1024) snprintf(b, sizeof b, "%u KB", (unsigned)kb);
    else if (kb < 1024 * 1024) snprintf(b, sizeof b, "%u MB", (unsigned)((kb + 1023) / 1024));
    else snprintf(b, sizeof b, "%u GB", (unsigned)((kb + 1024 * 1024 - 1) / (1024 * 1024)));
    return b;
}
uint64_t round_cluster(uint64_t n) { return (n + kCluster - 1) / kCluster * kCluster; }

uint64_t dir_bytes(const fs::path& d, bool clusters) {
    uint64_t t = 0; std::error_code ec;
    for (auto& e : fs::directory_iterator(d, ec)) if (e.is_regular_file(ec)) t += clusters ? round_cluster(e.file_size(ec)) : e.file_size(ec);
    return t;
}

std::set<std::string> read_secure(const fs::path& dir) {
    std::set<std::string> s; std::ifstream f(dir / "SECURE.LST"); std::string l;
    while (std::getline(f, l)) if (!l.empty()) s.insert(l);
    return s;
}
void write_secure(const fs::path& dir, const std::set<std::string>& s) {
    std::ofstream f(dir / "SECURE.LST", std::ios::trunc);
    for (auto& x : s) f << x << "\n";
}

// Elige el nombre de partida cuando el juego da una lista (modos con lista o saveName vacío).
std::string pick_save(const Req& r, bool for_load) {
    if (!r.save.empty() && r.mode != 4 && r.mode != 5 && r.mode != 6) return r.save;
    uint32_t list = r.P(96);
    std::vector<std::string> names;
    for (uint32_t a = list; list && names.size() < 256; a += 20) {
        std::string n = fixed(a, 20);
        if (n.empty()) break;
        names.push_back(n);
    }
    if (names.empty()) return r.save;
    auto exists = [&](const std::string& n) { return fs::exists(save_root() / (r.game + n)); };
    int focus = (int)r.P(1480);
    if (for_load) {   // la más reciente que exista
        std::string best; std::time_t bt = 0;
        for (auto& n : names) if (exists(n)) { std::time_t t = mtime_of(save_root() / (r.game + n)); if (best.empty() || t > bt) { best = n; bt = t; } }
        return best.empty() ? names[0] : best;
    }
    if (focus == 7 || focus == 8) {   // primera/última vacía
        if (focus == 7) { for (auto& n : names) if (!exists(n)) return n; }
        else for (auto it = names.rbegin(); it != names.rend(); ++it) if (!exists(*it)) return *it;
    }
    if (focus == 2 || focus == 6) return names.back();
    return names[0];
}

// ---- operaciones ----
uint32_t do_load(const Req& r, bool rw) {
    std::string save = pick_save(r, true);
    put_fixed(r.p + 76, 20, save);
    fs::path dir = save_root() / (r.game + save);
    if (!fs::is_directory(dir)) return rw ? RW_NO_DATA : LOAD_NO_DATA;
    if (!r.file.empty() && !fs::exists(dir / r.file)) return rw ? RW_FILE_NOT_FOUND : LOAD_FILE_NOT_FOUND;
    if (r.P(1516) > 3) return LOAD_PARAM;
    w32(r.p + 124, 0);
    if (!r.file.empty()) {
        std::vector<uint8_t> d;
        if (!read_file(dir / r.file, d)) return rw ? RW_DATA_BROKEN : LOAD_DATA_BROKEN;
        uint32_t buf = r.P(116), cap = r.P(120);
        if (d.size() > cap) LOGW("savedata", "%s/%s mide %zu y el buffer %u: se trunca", save.c_str(), r.file.c_str(), d.size(), cap);
        uint32_t n = (uint32_t)std::min<size_t>(d.size(), cap);
        if (buf && n) memcpy(ptr(buf), d.data(), n);
        w32(r.p + 124, n);
    }
    std::vector<uint8_t> sb; std::vector<SfoEntry> sfo;
    if (!read_file(dir / "PARAM.SFO", sb) || !sfo_parse(sb, sfo)) return rw ? RW_DATA_BROKEN : LOAD_DATA_BROKEN;
    for (auto& e : sfo) {
        if (e.key == "TITLE") put_fixed(r.p + 128, 0x80, e.str);
        else if (e.key == "SAVEDATA_TITLE") put_fixed(r.p + 256, 0x80, e.str);
        else if (e.key == "SAVEDATA_DETAIL") put_fixed(r.p + 384, 0x400, e.str);
        else if (e.key == "PARENTAL_LEVEL") *ptr(r.p + 1408) = (uint8_t)e.num;
    }
    w32(r.p + 52, 1021);   // "bind": la PSP devuelve siempre este valor
    static const char* extra[4] = {"ICON0.PNG", "ICON1.PMF", "PIC1.PNG", "SND0.AT3"};
    for (int i = 0; i < 4; i++) {
        uint32_t fd = r.p + 1412 + 16 * i, buf = r32(fd), cap = r32(fd + 4);
        std::vector<uint8_t> d;
        if (buf && read_file(dir / extra[i], d)) {
            uint32_t n = (uint32_t)std::min<size_t>(d.size(), cap);
            memcpy(ptr(buf), d.data(), n); w32(fd + 8, n);
        }
    }
    LOGI("savedata", "cargada %s%s/%s (%u bytes)", r.game.c_str(), save.c_str(), r.file.c_str(), r.P(124));
    return 0;
}

uint32_t do_save(const Req& r, bool secure) {
    std::string save = pick_save(r, false);
    put_fixed(r.p + 76, 20, save);
    if (r.game.empty()) return SAVE_PARAM;
    uint32_t buf = r.P(116), cap = r.P(120), size = r.P(124);
    if (size > cap) return RW_BAD_PARAMS;
    fs::path dir = save_root() / (r.game + save);
    std::error_code ec;
    fs::create_directories(dir, ec);
    if (ec) { LOGE("savedata", "no se pudo crear %s: %s", dir.string().c_str(), ec.message().c_str()); return SAVE_ACCESS; }
    if (!r.file.empty() && buf) {
        if (!write_file(dir / r.file, ptr(buf), size)) return SAVE_ACCESS;
        auto sec = read_secure(dir);
        if (secure) sec.insert(r.file); else sec.erase(r.file);
        write_secure(dir, sec);
    }
    // PARAM.SFO: se conservan las claves que ya había y se actualizan las del pedido.
    std::vector<uint8_t> old; std::vector<SfoEntry> sfo;
    if (read_file(dir / "PARAM.SFO", old)) sfo_parse(old, sfo);
    auto set = [&](const std::string& k, const std::string& v, uint32_t maxl) {
        for (auto& e : sfo) if (e.key == k) { e.is_int = false; e.str = v; e.max_len = maxl; return; }
        sfo.push_back({k, false, v, 0, maxl});
    };
    auto seti = [&](const std::string& k, uint32_t v) {
        for (auto& e : sfo) if (e.key == k) { e.is_int = true; e.num = v; return; }
        sfo.push_back({k, true, "", v, 4});
    };
    set("CATEGORY", "MS", 4);
    set("SAVEDATA_DIRECTORY", r.game + save, 64);
    set("TITLE", fixed(r.p + 128, 0x80), 0x80);
    set("SAVEDATA_TITLE", fixed(r.p + 256, 0x80), 0x80);
    set("SAVEDATA_DETAIL", fixed(r.p + 384, 0x400), 0x400);
    seti("PARENTAL_LEVEL", *ptr(r.p + 1408));
    auto sb = sfo_build(sfo);
    if (!write_file(dir / "PARAM.SFO", sb.data(), sb.size())) return SAVE_ACCESS;
    static const char* extra[4] = {"ICON0.PNG", "ICON1.PMF", "PIC1.PNG", "SND0.AT3"};
    for (int i = 0; i < 4; i++) {
        uint32_t fd = r.p + 1412 + 16 * i, b = r32(fd), n = r32(fd + 8);
        if (b && n) write_file(dir / extra[i], ptr(b), n);
    }
    LOGI("savedata", "guardada %s%s/%s (%u bytes%s)", r.game.c_str(), save.c_str(), r.file.c_str(), size, secure ? ", secure" : "");
    ui::toast(ui::ToastKind::Saved, r.P(4));
    return 0;
}

uint32_t do_sizes(const Req& r) {
    uint32_t ret = 0;
    if (uint32_t a = r.P(1488)) {   // msFree
        w32(a, kCluster); w32(a + 4, (uint32_t)(kFreeBytes / kCluster)); w32(a + 8, (uint32_t)(kFreeBytes / 1024));
        put_fixed(a + 12, 8, space_text(kFreeBytes));
    }
    if (uint32_t a = r.P(1492)) {   // msData: tamaño de una partida existente
        std::string game = fixed(a, 13), save = fixed(a + 16, 20);
        fs::path dir = save_root() / (game + (save == "<>" ? "" : save));
        uint32_t info = a + 36;
        if (fs::is_directory(dir)) {
            uint64_t b = dir_bytes(dir, true);
            w32(info, (uint32_t)(b / kCluster)); w32(info + 4, (uint32_t)(b / 1024)); put_fixed(info + 8, 8, space_text(b));
            w32(info + 16, (uint32_t)(b / 1024)); put_fixed(info + 20, 8, space_text(b));
        } else {
            memset(ptr(info), 0, 28);
            ret = SIZES_NO_DATA;
        }
    }
    if (uint32_t a = r.P(1496)) {   // utilityData: lo que ocuparía guardar este pedido
        uint64_t t = 2 * kCluster;   // directorio + PARAM.SFO
        if (!r.file.empty()) t += round_cluster(r.P(124));
        for (int i = 0; i < 4; i++) t += round_cluster(r32(r.p + 1412 + 16 * i + 8));
        w32(a, (uint32_t)(t / kCluster)); w32(a + 4, (uint32_t)(t / 1024)); put_fixed(a + 8, 8, space_text(t));
        w32(a + 16, (uint32_t)(t / 1024)); put_fixed(a + 20, 8, space_text(t));
    }
    return ret;
}

uint32_t do_getsize(const Req& r) {
    fs::path dir = save_root() / (r.game + r.save);
    bool exists = fs::is_directory(dir);
    if (uint32_t a = r.P(1532)) {
        int ns = (int)r32(a), nn = (int)r32(a + 4);
        uint32_t se = r32(a + 8), ne = r32(a + 12);
        int64_t write = 0, overwrite = 0;
        auto add = [&](uint32_t e, bool secure) {
            uint64_t sz = r64(e); std::string name = fixed(e + 8, 16);
            write += (int64_t)sz + (secure ? 16 : 0);
            std::error_code ec;
            if (exists && !name.empty() && fs::exists(dir / name, ec)) overwrite += (int64_t)fs::file_size(dir / name, ec);
        };
        for (int i = 0; i < nn && ne; i++) add(ne + 24 * i, false);
        for (int i = 0; i < ns && se; i++) add(se + 24 * i, true);
        w32(a + 16, kCluster); w32(a + 20, (uint32_t)(kFreeBytes / kCluster)); w32(a + 24, (uint32_t)(kFreeBytes / 1024));
        put_fixed(a + 28, 8, space_text(kFreeBytes));
        if (write - overwrite < (int64_t)kFreeBytes) { w32(a + 36, 0); w32(a + 48, 0); }
        else {
            int64_t need = write - (int64_t)kFreeBytes;
            w32(a + 36, (uint32_t)((need + 1023) / 1024)); put_fixed(a + 40, 8, space_text(need));
            int64_t needo = write - (int64_t)kFreeBytes - overwrite;
            w32(a + 48, (uint32_t)(std::max<int64_t>(needo, 0) + 1023) / 1024); put_fixed(a + 52, 8, space_text(std::max<int64_t>(needo, 0)));
        }
    }
    return exists ? 0 : RW_NO_DATA;
}

uint32_t do_list(const Req& r) {
    uint32_t a = r.P(1524);
    if (!a) return 0;
    uint32_t maxc = r32(a), entries = r32(a + 8), n = 0;
    std::string pat = r.game + r.save;
    std::vector<fs::directory_entry> found;
    std::error_code ec;
    for (auto& e : fs::directory_iterator(save_root(), ec))
        if (e.is_directory(ec) && glob(pat.c_str(), e.path().filename().string().c_str())) found.push_back(e);
    std::sort(found.begin(), found.end(), [](auto& x, auto& y) { return x.path().filename() < y.path().filename(); });
    for (auto& e : found) {
        if (n >= maxc) break;
        uint32_t en = entries + 72 * n;
        std::time_t t = mtime_of(fs::exists(e.path() / "PARAM.SFO") ? e.path() / "PARAM.SFO" : e.path());
        w32(en, 0x11FF);
        put_time(en + 4, t); put_time(en + 20, t); put_time(en + 36, t);
        put_fixed(en + 52, 20, e.path().filename().string().substr(r.game.size()));
        n++;
    }
    w32(a + 4, n);
    LOGI("savedata", "LIST %s: %u partidas", pat.c_str(), n);
    return 0;
}

uint32_t do_files(const Req& r) {
    uint32_t a = r.P(1528);
    fs::path dir = save_root() / (r.game + r.save);
    if (!fs::is_directory(dir)) return RW_NO_DATA;
    if (!a) return 0;
    auto sec = read_secure(dir);
    uint32_t maxs = r32(a), maxn = r32(a + 4), maxy = r32(a + 8), ns = 0, nn = 0, ny = 0;
    std::error_code ec;
    for (auto& e : fs::directory_iterator(dir, ec)) {
        if (!e.is_regular_file(ec)) continue;
        std::string name = e.path().filename().string();
        if (name == "SECURE.LST") continue;
        bool sys = name == "PARAM.SFO" || name == "ICON0.PNG" || name == "ICON1.PMF" || name == "PIC1.PNG" || name == "SND0.AT3";
        uint32_t base, idx;
        if (sys) { if (ny >= maxy || !r32(a + 32)) continue; base = r32(a + 32); idx = ny++; }
        else if (sec.count(name)) { if (ns >= maxs || !r32(a + 24)) continue; base = r32(a + 24); idx = ns++; }
        else { if (nn >= maxn || !r32(a + 28)) continue; base = r32(a + 28); idx = nn++; }
        uint32_t en = base + 80 * idx;
        std::time_t t = mtime_of(e.path());
        w32(en, 0x21FF); w32(en + 4, 0); w64(en + 8, e.file_size(ec));
        put_time(en + 16, t); put_time(en + 32, t); put_time(en + 48, t);
        put_fixed(en + 64, 16, name);
    }
    w32(a + 12, ns); w32(a + 16, nn); w32(a + 20, ny);
    return 0;
}

uint32_t do_delete_dir(const Req& r, bool use_list) {
    std::string save = use_list ? pick_save(r, true) : r.save;
    if (r.game.empty()) return DELETE_NO_DATA;
    fs::path dir = save_root() / (r.game + save);
    if (!fs::is_directory(dir)) return DELETE_NO_DATA;
    std::error_code ec;
    fs::remove_all(dir, ec);
    LOGI("savedata", "borrada %s%s", r.game.c_str(), save.c_str());
    return 0;
}

uint32_t do_delete_file(const Req& r, bool rw_codes) {   // DELETEDATA / ERASE
    fs::path dir = save_root() / (r.game + r.save);
    if (!fs::is_directory(dir)) return RW_NO_DATA;
    if (!fs::exists(dir / "PARAM.SFO")) return RW_DATA_BROKEN;
    if (r.file.empty()) return 0;
    if (!fs::exists(dir / r.file)) return RW_FILE_NOT_FOUND;
    std::error_code ec;
    fs::remove(dir / r.file, ec);
    auto sec = read_secure(dir); sec.erase(r.file); write_secure(dir, sec);
    (void)rw_codes;
    LOGI("savedata", "borrado %s%s/%s", r.game.c_str(), r.save.c_str(), r.file.c_str());
    return 0;
}

// Estado del diálogo: 0 nada, 1 init, 2 visible, 3 terminado, 4 apagándose
int g_status = 0, g_ticks = 0;

void sceUtilitySavedataInitStart(PspCtx* c) {
    Req r;
    r.p = A(c, 0);
    r.mode = (int)r32(r.p + 48);
    r.game = fixed(r.p + 60, 13); r.save = fixed(r.p + 76, 20); r.file = fixed(r.p + 100, 13);
    if (r.game.empty()) r.game = "UCUS98744";
    const char* mname = r.mode >= 0 && r.mode <= 22 ? kModeNames[r.mode] : "?";
    uint32_t res = 0;
    switch (r.mode) {
        case 0: case 2: case 4: res = do_load(r, false); break;                 // AUTOLOAD / LOAD / LISTLOAD
        case 1: case 3: case 5: res = do_save(r, false); break;                 // AUTOSAVE / SAVE / LISTSAVE
        case 6: case 7: res = do_delete_dir(r, true); break;                     // LISTDELETE / LISTALLDELETE
        case 8: res = do_sizes(r); break;
        case 9: case 10: res = do_delete_dir(r, false); break;                   // AUTODELETE / DELETE
        case 11: res = do_list(r); break;
        case 12: res = do_files(r); break;
        case 13: case 14: res = do_save(r, r.mode == 13); if (res == 0x80110383) res = 0x80110323; break;  // MAKEDATA
        case 15: case 16: res = do_load(r, true); break;                        // READDATA
        case 17: case 18: res = do_save(r, r.mode == 17); break;                 // WRITEDATA
        case 19: case 20: res = do_delete_file(r, true); break;                  // ERASE
        case 21: res = do_delete_file(r, true); break;                           // DELETEDATA
        case 22: res = do_getsize(r); break;
        default: LOGW("savedata", "modo %d sin implementar", r.mode); res = 0x80110300; break;
    }
    w32(r.p + 28, res);   // common.result
    LOGI("savedata", "%s (%d) juego=%s partida=%s archivo=%s -> 0x%08X", mname, r.mode, r.game.c_str(), r.save.c_str(), r.file.c_str(), res);
    g_status = 1; g_ticks = 0;
    RET(c, 0);
}

void sceUtilitySavedataGetStatus(PspCtx* c) {
    int s = g_status;
    if (g_status == 1) g_status = 2;
    else if (g_status == 2 && ++g_ticks > 2) g_status = 3;
    else if (g_status == 4) g_status = 0;
    RET(c, (uint32_t)s);
}
void sceUtilitySavedataUpdate(PspCtx* c) { RET(c, 0); }
void sceUtilitySavedataShutdownStart(PspCtx* c) { g_status = 4; RET(c, 0); }

} // namespace

void register_savedata_handlers() {
#define R(fn) k::hle_register(#fn, fn)
    R(sceUtilitySavedataInitStart); R(sceUtilitySavedataGetStatus); R(sceUtilitySavedataUpdate); R(sceUtilitySavedataShutdownStart);
#undef R
}

} // namespace rt
