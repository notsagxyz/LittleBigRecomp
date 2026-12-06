// IO: disc0:/umd0: desde el ISO del usuario (ISO9660 de solo lectura), ms0: en una carpeta del host.
#include "kernel.h"
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <map>
#include <memory>
#include <vector>
#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

namespace fs = std::filesystem;
namespace rt {

// ---------------- ISO9660 ----------------
struct IsoEntry { uint32_t lba = 0, size = 0; bool dir = false; std::string name; };
static FILE* g_iso = nullptr;
static IsoEntry g_root;
static std::string g_ms_dir = "memstick";

static void iso_read(uint64_t off, void* dst, size_t n) {
#ifdef _WIN32
    _fseeki64(g_iso, (long long)off, SEEK_SET);
#else
    fseeko(g_iso, (off_t)off, SEEK_SET);
#endif
    size_t got = fread(dst, 1, n, g_iso);
    if (got < n) memset((uint8_t*)dst + got, 0, n - got);
}

static std::vector<IsoEntry> iso_list(const IsoEntry& d) {
    std::vector<IsoEntry> out;
    std::vector<uint8_t> buf(d.size);
    iso_read((uint64_t)d.lba * 2048, buf.data(), buf.size());
    size_t o = 0;
    while (o < buf.size()) {
        uint8_t len = buf[o];
        if (!len) { o = (o / 2048 + 1) * 2048; continue; }
        IsoEntry e;
        memcpy(&e.lba, &buf[o + 2], 4); memcpy(&e.size, &buf[o + 10], 4);
        e.dir = buf[o + 25] & 2;
        uint8_t nl = buf[o + 32];
        e.name.assign((char*)&buf[o + 33], nl);
        if (auto p = e.name.find(';'); p != std::string::npos) e.name.resize(p);
        if (!(nl == 1 && (buf[o + 33] == 0 || buf[o + 33] == 1))) out.push_back(e);
        o += len;
    }
    return out;
}

static bool ieq(const std::string& a, const std::string& b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) { return std::toupper((unsigned char)x) == std::toupper((unsigned char)y); });
}

static bool iso_lookup(const std::string& path, IsoEntry& out) {
    IsoEntry cur = g_root;
    size_t i = 0;
    while (i < path.size()) {
        while (i < path.size() && path[i] == '/') i++;
        size_t j = path.find('/', i);
        std::string part = path.substr(i, j == std::string::npos ? std::string::npos : j - i);
        if (part.empty()) break;
        if (!cur.dir) return false;
        bool found = false;
        for (auto& e : iso_list(cur)) if (ieq(e.name, part)) { cur = e; found = true; break; }
        if (!found) return false;
        if (j == std::string::npos) break;
        i = j + 1;
    }
    out = cur;
    return true;
}

// Lee un archivo entero del ISO (ruta desde la raíz, p. ej. "/PSP_GAME/SYSDIR/EBOOT.BIN").
bool iso_read_file(const std::string& path, std::vector<uint8_t>& out) {
    IsoEntry e;
    if (!g_iso || !iso_lookup(path, e) || e.dir) return false;
    out.resize(e.size);
    iso_read((uint64_t)e.lba * 2048, out.data(), e.size);
    return true;
}

bool iso_open(const std::string& path) {
    if (path.rfind("fd:", 0) == 0) g_iso = fdopen(atoi(path.c_str() + 3), "rb");   // Android: descriptor de Java
    else g_iso = fopen(path.c_str(), "rb");
    if (!g_iso) return false;
    uint8_t pvd[2048];
    iso_read(16 * 2048, pvd, sizeof pvd);
    if (memcmp(pvd + 1, "CD001", 5) != 0) return false;
    memcpy(&g_root.lba, pvd + 156 + 2, 4); memcpy(&g_root.size, pvd + 156 + 10, 4);
    g_root.dir = true;
    IsoEntry e;
    if (!iso_lookup("/UMD_DATA.BIN", e)) return false;
    std::vector<char> id(e.size + 1, 0);
    iso_read((uint64_t)e.lba * 2048, id.data(), e.size);
    LOGI("io", "ISO montado: %s", std::string(id.data(), strcspn(id.data(), "|")).c_str());
    return true;
}

void io_set_memstick_dir(const std::string& d) { g_ms_dir = d; }
std::string io_memstick_dir() { return g_ms_dir; }

// ---------------- Descriptores ----------------
struct File {
    enum Kind { Iso, Host, Dir } kind;
    IsoEntry iso; uint64_t pos = 0;
    FILE* host = nullptr;
    std::vector<IsoEntry> dir; size_t dir_i = 0;
    std::vector<fs::directory_entry> hdir;
    std::string path;
    int64_t async_result = 0; bool async_pending = false;
    // Truncado "a la PSP": TRUNC deja la longitud lógica en 0 pero no borra los datos (si se
    // busca más allá, siguen ahí). El archivo del host se recorta recién al cerrar. -1 = sin truncado.
    int64_t logical_len = -1;
};
static std::map<uint32_t, std::unique_ptr<File>> g_files;
static uint32_t g_next_fd = 3;
constexpr uint32_t ERR_NOENT = 0x80010002, ERR_BADF = 0x80020323;

enum class Dev { Disc, Ms, Other };
static Dev split(std::string p, std::string& rest) {
    auto colon = p.find(':');
    std::string dev = colon == std::string::npos ? "disc0" : p.substr(0, colon);
    rest = colon == std::string::npos ? p : p.substr(colon + 1);
    std::transform(dev.begin(), dev.end(), dev.begin(), ::tolower);
    if (colon == std::string::npos && !rest.empty() && rest[0] != '/') rest = "/PSP_GAME/USRDIR/" + rest;
    if (dev == "disc0" || dev == "umd0" || dev == "umd1" || dev == "umd") return Dev::Disc;
    if (dev == "ms0" || dev == "fatms0") return Dev::Ms;
    return Dev::Other;
}
static fs::path host_path(const std::string& rest) { return fs::path(g_ms_dir) / fs::path(rest.size() && rest[0] == '/' ? rest.substr(1) : rest); }

static uint32_t do_open(const std::string& path, uint32_t flags) {
    std::string rest;
    Dev d = split(path, rest);
    auto f = std::make_unique<File>();
    f->path = path;
    unsigned lbn = 0, lsize = 0;
    if (d == Dev::Disc && sscanf(rest.c_str(), "/sce_lbn%x_size%x", &lbn, &lsize) == 2) {
        // Acceso crudo por sectores: "sce_lbn<sector>_size<bytes>" (lo usa FIOS para leer el disco)
        f->iso.lba = lbn; f->iso.size = lsize; f->iso.name = rest;
        f->kind = File::Iso;
    } else if (d == Dev::Disc) {
        if (!iso_lookup(rest, f->iso) || f->iso.dir) { LOGD("io", "open %s: no existe", path.c_str()); return ERR_NOENT; }
        f->kind = File::Iso;
    } else if (d == Dev::Ms) {
        fs::path hp = host_path(rest);
        const bool exists = fs::exists(hp), writable = flags & 2;
        const char* mode = writable ? (exists ? "r+b" : ((flags & 0x0200) ? "w+b" : "r+b")) : "rb";
        if (writable && (flags & 0x0400) && exists) f->logical_len = 0;
        if (flags & 0x0200) fs::create_directories(hp.parent_path());
        f->host = fopen(hp.string().c_str(), mode);
        if (!f->host) { LOGD("io", "open %s: no existe", path.c_str()); return ERR_NOENT; }
        if (flags & 0x0100) fseek(f->host, 0, SEEK_END);
        f->kind = File::Host;
    } else {
        LOGW("io", "open en dispositivo no soportado: %s", path.c_str());
        return ERR_NOENT;
    }
    uint32_t fd = g_next_fd++;
    LOGD("io", "open %s -> fd %u", path.c_str(), fd);
    g_files[fd] = std::move(f);
    return fd;
}

static int64_t host_tell(File& f) {
#ifdef _WIN32
    return _ftelli64(f.host);
#else
    return ftello(f.host);
#endif
}
static int64_t host_write(File& f, uint32_t src, uint32_t n) {
    int64_t w = (int64_t)fwrite(ptr(src), 1, n, f.host);
    if (f.logical_len >= 0) f.logical_len = std::max(f.logical_len, host_tell(f));
    return w;
}
static void host_close(File& f) {
    if (!f.host) return;
    if (f.logical_len >= 0) {
        fflush(f.host);
#ifdef _WIN32
        _chsize_s(_fileno(f.host), f.logical_len);
#else
        if (ftruncate(fileno(f.host), (off_t)f.logical_len) != 0) {}
#endif
    }
    fclose(f.host); f.host = nullptr;
}

static int64_t do_read(File& f, uint32_t dst, uint32_t n) {
    if (f.kind == File::Iso) {
        if (f.pos >= f.iso.size) return 0;
        uint32_t m = (uint32_t)std::min<uint64_t>(n, f.iso.size - f.pos);
        iso_read((uint64_t)f.iso.lba * 2048 + f.pos, ptr(dst), m);
        f.pos += m;
        return m;
    }
    if (f.kind == File::Host) {
        if (f.logical_len >= 0) {
            int64_t pos = host_tell(f);
            if (pos >= f.logical_len) return 0;
            n = (uint32_t)std::min<int64_t>(n, f.logical_len - pos);
        }
        return (int64_t)fread(ptr(dst), 1, n, f.host);
    }
    return ERR_BADF;
}
static int64_t do_seek(File& f, int64_t off, int whence) {
    if (f.kind == File::Iso) {
        int64_t base = whence == 0 ? 0 : whence == 1 ? (int64_t)f.pos : (int64_t)f.iso.size;
        f.pos = (uint64_t)std::max<int64_t>(0, base + off);
        return (int64_t)f.pos;
    }
    if (f.kind == File::Host) {
        if (whence == 2 && f.logical_len >= 0) { off += f.logical_len; whence = 0; }
#ifdef _WIN32
        _fseeki64(f.host, off, whence);
        return _ftelli64(f.host);
#else
        fseeko(f.host, off, whence);
        return ftello(f.host);
#endif
    }
    return ERR_BADF;
}

static File* get(uint32_t fd) { auto it = g_files.find(fd); return it == g_files.end() ? nullptr : it->second.get(); }

static void sceIoOpen(PspCtx* c) { RET(c, do_open(cstr(A(c, 0)), A(c, 1))); }
static void sceIoOpenAsync(PspCtx* c) {
    uint32_t fd = do_open(cstr(A(c, 0)), A(c, 1));
    if ((int32_t)fd < 0) return RET(c, fd);
    get(fd)->async_result = fd; get(fd)->async_pending = true;
    RET(c, fd);
}
static void sceIoClose(PspCtx* c) {
    auto it = g_files.find(A(c, 0));
    if (it == g_files.end()) return RET(c, ERR_BADF);
    host_close(*it->second);
    g_files.erase(it);
    RET(c, 0);
}
static void sceIoCloseAsync(PspCtx* c) {
    File* f = get(A(c, 0));
    if (!f) return RET(c, ERR_BADF);
    host_close(*f);
    f->kind = File::Dir; f->async_result = 0; f->async_pending = true; f->path += " (cerrado)";
    RET(c, 0);
}
static void sceIoRead(PspCtx* c) {
    File* f = get(A(c, 0));
    if (A(c, 0) == 0) return RET(c, 0);
    if (!f) return RET(c, ERR_BADF);
    RET(c, (uint32_t)do_read(*f, A(c, 1), A(c, 2)));
}
static void sceIoReadAsync(PspCtx* c) {
    File* f = get(A(c, 0));
    if (!f) return RET(c, ERR_BADF);
    f->async_result = do_read(*f, A(c, 1), A(c, 2)); f->async_pending = true;
    RET(c, 0);
}
static void sceIoWrite(PspCtx* c) {
    uint32_t fd = A(c, 0);
    if (fd == 1 || fd == 2) {
        std::string s((char*)ptr(A(c, 1)), A(c, 2));
        while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();
        if (!s.empty()) LOGI("stdout", "%s", s.c_str());
        return RET(c, A(c, 2));
    }
    File* f = get(fd);
    if (!f || f->kind != File::Host) return RET(c, ERR_BADF);
    RET(c, (uint32_t)host_write(*f, A(c, 1), A(c, 2)));
}
static void sceIoWriteAsync(PspCtx* c) {
    File* f = get(A(c, 0));
    if (!f || f->kind != File::Host) return RET(c, ERR_BADF);
    f->async_result = host_write(*f, A(c, 1), A(c, 2)); f->async_pending = true;
    RET(c, 0);
}
static void sceIoLseek(PspCtx* c) {
    // (fd, off64 en a2:a3, whence en t0)
    File* f = get(A(c, 0));
    if (!f) return RET64(c, (uint64_t)(int64_t)(int32_t)ERR_BADF);
    int64_t off = (int64_t)(((uint64_t)A(c, 3) << 32) | A(c, 2));
    RET64(c, (uint64_t)do_seek(*f, off, (int)A(c, 4)));
}
static void sceIoLseekAsync(PspCtx* c) {
    File* f = get(A(c, 0));
    if (!f) return RET(c, ERR_BADF);
    int64_t off = (int64_t)(((uint64_t)A(c, 3) << 32) | A(c, 2));
    f->async_result = do_seek(*f, off, (int)A(c, 4)); f->async_pending = true;
    RET(c, 0);
}
static void finish_async(PspCtx* c, bool remove_closed) {
    uint32_t fd = A(c, 0);
    File* f = get(fd);
    if (!f) return RET(c, ERR_BADF);
    if (A(c, 1)) w64(A(c, 1), (uint64_t)f->async_result);
    f->async_pending = false;
    if (remove_closed && f->path.ends_with(" (cerrado)")) g_files.erase(fd);
    RET(c, 0);
}
static void sceIoWaitAsyncCB(PspCtx* c) { finish_async(c, true); }
static void sceIoPollAsync(PspCtx* c) { finish_async(c, true); }
static void sceIoChangeAsyncPriority(PspCtx* c) { RET(c, 0); }
static void sceIoIoctlAsync(PspCtx* c) { File* f = get(A(c, 0)); if (f) { f->async_result = 0; f->async_pending = true; } RET(c, 0); }

static void fill_stat(uint32_t p, bool dir, uint64_t size) {
    memset(ptr(p), 0, 0x58);
    w32(p, dir ? 0x11FF : 0x21FF); w32(p + 4, dir ? 0x10 : 0x20); w64(p + 8, size);
}
static void sceIoGetstat(PspCtx* c) {
    std::string rest;
    Dev d = split(cstr(A(c, 0)), rest);
    if (d == Dev::Disc) {
        IsoEntry e;
        if (!iso_lookup(rest, e)) return RET(c, ERR_NOENT);
        fill_stat(A(c, 1), e.dir, e.size);
        return RET(c, 0);
    }
    if (d == Dev::Ms) {
        fs::path hp = host_path(rest);
        std::error_code ec;
        if (!fs::exists(hp, ec)) return RET(c, ERR_NOENT);
        fill_stat(A(c, 1), fs::is_directory(hp), fs::is_directory(hp) ? 0 : fs::file_size(hp));
        return RET(c, 0);
    }
    RET(c, ERR_NOENT);
}
static void sceIoDopen(PspCtx* c) {
    std::string path = cstr(A(c, 0)), rest;
    Dev d = split(path, rest);
    auto f = std::make_unique<File>();
    f->kind = File::Dir; f->path = path;
    if (d == Dev::Disc) {
        IsoEntry e;
        if (!iso_lookup(rest, e) || !e.dir) return RET(c, ERR_NOENT);
        f->dir = iso_list(e);
    } else if (d == Dev::Ms) {
        fs::path hp = host_path(rest);
        std::error_code ec;
        if (!fs::is_directory(hp, ec)) return RET(c, ERR_NOENT);
        for (auto& de : fs::directory_iterator(hp)) {
            IsoEntry e; e.name = de.path().filename().string(); e.dir = de.is_directory(); e.size = e.dir ? 0 : (uint32_t)de.file_size();
            f->dir.push_back(e);
        }
    } else return RET(c, ERR_NOENT);
    uint32_t fd = g_next_fd++;
    g_files[fd] = std::move(f);
    RET(c, fd);
}
static void sceIoDread(PspCtx* c) {
    File* f = get(A(c, 0));
    if (!f || f->kind != File::Dir) return RET(c, ERR_BADF);
    if (f->dir_i >= f->dir.size()) return RET(c, 0);
    auto& e = f->dir[f->dir_i++];
    uint32_t p = A(c, 1);
    fill_stat(p, e.dir, e.size);
    memset(ptr(p + 0x58), 0, 256);
    memcpy(ptr(p + 0x58), e.name.c_str(), std::min<size_t>(e.name.size(), 255));
    RET(c, 1);
}
static void sceIoDclose(PspCtx* c) { RET(c, g_files.erase(A(c, 0)) ? 0 : ERR_BADF); }
static void sceIoMkdir(PspCtx* c) {
    std::string rest; if (split(cstr(A(c, 0)), rest) != Dev::Ms) return RET(c, 0x80010013);
    std::error_code ec; fs::create_directories(host_path(rest), ec); RET(c, 0);
}
static void sceIoRmdir(PspCtx* c) { std::string rest; split(cstr(A(c, 0)), rest); std::error_code ec; fs::remove(host_path(rest), ec); RET(c, 0); }
static void sceIoRemove(PspCtx* c) { std::string rest; split(cstr(A(c, 0)), rest); std::error_code ec; RET(c, fs::remove(host_path(rest), ec) ? 0 : ERR_NOENT); }
static void sceIoRename(PspCtx* c) {
    std::string a, b; split(cstr(A(c, 0)), a); split(cstr(A(c, 1)), b);
    std::error_code ec; fs::rename(host_path(a), host_path(b), ec); RET(c, ec ? ERR_NOENT : 0);
}
static void sceIoDevctl(PspCtx* c) {
    std::string dev = cstr(A(c, 0));
    uint32_t cmd = A(c, 1), out = A(c, 4);
    LOGD("io", "Devctl(%s, 0x%08X)", dev.c_str(), cmd);
    uint32_t arg = A(c, 2), argl = A(c, 3);
    const bool msdev = dev == "mscmhc0:" || dev == "ms0:" || dev == "memstick:" || dev == "fatms0:";
    switch (cmd) {
        // Registrar callback de inserción (ms) o de estado FAT (fatms0): se notifica enseguida
        // porque el Memory Stick está siempre "insertado" (es una carpeta del host).
        case 0x02015804: case 0x02415821:
            if (msdev && arg && argl >= 4) k::notify_callback(r32(arg), 1);
            break;
        case 0x02025801: if (out) w32(out, 4); break;   // estado: dispositivo insertado
        case 0x02025806: if (out) w32(out, 1); break;   // ¿insertado? sí
        case 0x02425823: if (out) w32(out, 1); break;   // estado FAT: asignado
        case 0x02425824: if (out) w32(out, 0); break;   // protegido contra escritura: no
        case 0x02425818:                                // espacio libre (puntero a la estructura en arg)
            if (arg) {
                uint32_t p = r32(arg);
                const uint32_t sector = 0x200, per_cluster = 64;                     // clústeres de 32 KB
                const uint32_t clusters = (uint32_t)((1ull << 30) / (sector * per_cluster)); // 1 GB libre
                // {maxClusters, freeClusters, maxSectors, sectorSize, sectorCount}
                w32(p, clusters); w32(p + 4, clusters); w32(p + 8, clusters); w32(p + 12, sector); w32(p + 16, per_cluster);
            }
            break;
        default: break;
    }
    RET(c, 0);
}

void register_io_handlers() {
#define R(fn) k::hle_register(#fn, fn)
    R(sceIoOpen); R(sceIoOpenAsync); R(sceIoClose); R(sceIoCloseAsync); R(sceIoRead); R(sceIoReadAsync);
    R(sceIoWrite); R(sceIoWriteAsync); R(sceIoLseek); R(sceIoLseekAsync); R(sceIoWaitAsyncCB); R(sceIoPollAsync);
    R(sceIoChangeAsyncPriority); R(sceIoIoctlAsync); R(sceIoGetstat); R(sceIoDopen); R(sceIoDread); R(sceIoDclose);
    R(sceIoMkdir); R(sceIoRmdir); R(sceIoRemove); R(sceIoRename); R(sceIoDevctl);
#undef R
}

} // namespace rt
