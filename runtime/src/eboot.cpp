// Imagen del juego desde el ISO del usuario: descifra PSP_GAME/SYSDIR/EBOOT.BIN (~PSP "tipo 2",
// tag D9160BF0) y toma el segmento cargable del ELF. Es lo mismo que hacen tools/decrypt_eboot.pl +
// psprecomp para generar image.bin, pero en el arranque: así la app no lleva archivos del juego.
// AES-128 y SHA-1 propios (sin dependencias). Algoritmo según PPSSPP PrxDecrypter (solo referencia).
#include "rt.h"
#include "eboot_keys.h"
#include <cstring>
#include <string>
#include <vector>

#include "psp_runtime_tables.h"

namespace rt {

bool iso_read_file(const std::string& path, std::vector<uint8_t>& out);   // hle_io.cpp

namespace {

using Bytes = std::vector<uint8_t>;

// ---------------- AES-128 (solo descifrado CBC con IV 0) ----------------
struct Aes {
    uint8_t S[256], Si[256], w[176];
    static uint8_t xt(uint8_t a) { return (uint8_t)((a << 1) ^ ((a & 0x80) ? 0x1B : 0)); }
    static uint8_t mul(uint8_t a, uint8_t b) { uint8_t r = 0; while (b) { if (b & 1) r ^= a; a = xt(a); b >>= 1; } return r; }
    explicit Aes(const uint8_t key[16]) {
        // S-box: inverso en GF(2^8) + transformación afín
        uint8_t p = 1, q = 1;
        do {
            p = (uint8_t)(p ^ (p << 1) ^ ((p & 0x80) ? 0x1B : 0));
            q ^= q << 1; q ^= q << 2; q ^= q << 4; if (q & 0x80) q ^= 0x09;
            uint8_t x = (uint8_t)(q ^ (uint8_t)(q << 1 | q >> 7) ^ (uint8_t)(q << 2 | q >> 6) ^ (uint8_t)(q << 3 | q >> 5) ^ (uint8_t)(q << 4 | q >> 4));
            S[p] = x ^ 0x63;
        } while (p != 1);
        S[0] = 0x63;
        for (int i = 0; i < 256; i++) Si[S[i]] = (uint8_t)i;
        memcpy(w, key, 16);
        uint8_t rc = 1;
        for (int i = 16; i < 176; i += 4) {
            uint8_t t[4] = {w[i - 4], w[i - 3], w[i - 2], w[i - 1]};
            if (i % 16 == 0) {
                uint8_t t0 = t[0]; t[0] = S[t[1]]; t[1] = S[t[2]]; t[2] = S[t[3]]; t[3] = S[t0];
                t[0] ^= rc; rc = xt(rc);
            }
            for (int k = 0; k < 4; k++) w[i + k] = w[i - 16 + k] ^ t[k];
        }
    }
    void dec_block(const uint8_t in[16], uint8_t out[16]) const {
        uint8_t s[16];
        for (int i = 0; i < 16; i++) s[i] = in[i] ^ w[160 + i];
        static const int kInvShift[16] = {0, 13, 10, 7, 4, 1, 14, 11, 8, 5, 2, 15, 12, 9, 6, 3};
        for (int r = 9; r >= 0; r--) {
            uint8_t t[16];
            for (int i = 0; i < 16; i++) t[i] = Si[s[kInvShift[i]]];
            for (int i = 0; i < 16; i++) s[i] = t[i] ^ w[16 * r + i];
            if (r) for (int c = 0; c < 4; c++) {
                uint8_t a = s[4 * c], b = s[4 * c + 1], cc = s[4 * c + 2], d = s[4 * c + 3];
                s[4 * c] = mul(a, 14) ^ mul(b, 11) ^ mul(cc, 13) ^ mul(d, 9);
                s[4 * c + 1] = mul(a, 9) ^ mul(b, 14) ^ mul(cc, 11) ^ mul(d, 13);
                s[4 * c + 2] = mul(a, 13) ^ mul(b, 9) ^ mul(cc, 14) ^ mul(d, 11);
                s[4 * c + 3] = mul(a, 11) ^ mul(b, 13) ^ mul(cc, 9) ^ mul(d, 14);
            }
        }
        memcpy(out, s, 16);
    }
};

Bytes cbc_dec(const Bytes& key, const uint8_t* data, size_t n) {
    Aes aes(key.data());
    Bytes out(n);
    uint8_t iv[16] = {};
    for (size_t o = 0; o + 16 <= n; o += 16) {
        aes.dec_block(data + o, &out[o]);
        for (int i = 0; i < 16; i++) out[o + i] ^= iv[i];
        memcpy(iv, data + o, 16);
    }
    return out;
}

// ---------------- SHA-1 ----------------
Bytes sha1(const Bytes& m) {
    uint32_t h[5] = {0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0};
    Bytes d = m;
    uint64_t bits = (uint64_t)m.size() * 8;
    d.push_back(0x80);
    while (d.size() % 64 != 56) d.push_back(0);
    for (int i = 7; i >= 0; i--) d.push_back((uint8_t)(bits >> (8 * i)));
    auto rol = [](uint32_t x, int n) { return (x << n) | (x >> (32 - n)); };
    for (size_t o = 0; o < d.size(); o += 64) {
        uint32_t w[80];
        for (int i = 0; i < 16; i++) w[i] = (uint32_t)d[o + 4 * i] << 24 | d[o + 4 * i + 1] << 16 | d[o + 4 * i + 2] << 8 | d[o + 4 * i + 3];
        for (int i = 16; i < 80; i++) w[i] = rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
        uint32_t a = h[0], b = h[1], c = h[2], e4 = h[3], e = h[4];
        for (int i = 0; i < 80; i++) {
            uint32_t f, k;
            if (i < 20) { f = (b & c) | (~b & e4); k = 0x5A827999; }
            else if (i < 40) { f = b ^ c ^ e4; k = 0x6ED9EBA1; }
            else if (i < 60) { f = (b & c) | (b & e4) | (c & e4); k = 0x8F1BBCDC; }
            else { f = b ^ c ^ e4; k = 0xCA62C1D6; }
            uint32_t t = rol(a, 5) + f + e + k + w[i];
            e = e4; e4 = c; c = rol(b, 30); b = a; a = t;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += e4; h[4] += e;
    }
    Bytes out(20);
    for (int i = 0; i < 20; i++) out[i] = (uint8_t)(h[i / 4] >> (24 - 8 * (i % 4)));
    return out;
}

// ---------------- utilidades ----------------
Bytes key(const char* name) {
    for (auto& k : eboot_keys::kKeys)
        if (strcmp(k.name, name) == 0) {
            Bytes b;
            for (size_t i = 0; k.hex[i] && k.hex[i + 1]; i += 2) b.push_back((uint8_t)std::stoul(std::string(k.hex + i, 2), nullptr, 16));
            return b;
        }
    return {};
}
const char* key_hex(const char* name) {
    for (auto& k : eboot_keys::kKeys) if (strcmp(k.name, name) == 0) return k.hex;
    return nullptr;
}
uint32_t u32(const uint8_t* p) { uint32_t v; memcpy(&v, p, 4); return v; }
Bytes sub(const Bytes& b, size_t o, size_t n) { return Bytes(b.begin() + o, b.begin() + o + n); }
void append(Bytes& a, const Bytes& b) { a.insert(a.end(), b.begin(), b.end()); }
Bytes xorb(const Bytes& a, const Bytes& b) { Bytes r(a.size()); for (size_t i = 0; i < a.size(); i++) r[i] = a[i] ^ b[i]; return r; }

bool decrypt(const Bytes& in, Bytes& plain) {
    if (in.size() < 0x150 || memcmp(in.data(), "~PSP", 4) != 0) { LOGE("eboot", "EBOOT.BIN no es un ~PSP"); return false; }
    char tag[16]; snprintf(tag, sizeof tag, "%08X", u32(&in[0xD0]));
    const std::string tag_name = std::string("tag_") + tag;
    const Bytes seed = key(tag_name.c_str());
    const char* code = key_hex((tag_name + "_code").c_str());
    if (seed.size() != 16 || !code) { LOGE("eboot", "tag %s sin clave: ¿es el ISO de LittleBigPlanet (UCUS-98744)?", tag); return false; }
    const Bytes k7 = key((std::string("kirk7_") + code).c_str()), k1 = key("kirk1");
    const uint32_t decsize = u32(&in[0xB0]);
    for (size_t i = 0xD4; i < 0xD4 + 0x58; i++) if (in[i]) { LOGE("eboot", "formato de EBOOT no soportado (no es tipo 2)"); return false; }

    Bytes x;
    for (int i = 0; i < 9; i++) { Bytes b = seed; b[0] = (uint8_t)i; append(x, b); }
    x = cbc_dec(k7, x.data(), x.size());

    // PRXType2: tag | vacío(0x58) | id(0x10) | sha1(0x14) | kirkHeader(0x40) | kirkMetadata(0x10) | prxHeader(0x80)
    Bytes t = sub(in, 0xD0, 4);
    t.resize(t.size() + 0x58, 0);
    append(t, sub(in, 0x140, 0x10)); append(t, sub(in, 0x12C, 0x14)); append(t, sub(in, 0x80, 0x30));
    append(t, sub(in, 0xC0, 0x10)); append(t, sub(in, 0xB0, 0x10)); append(t, sub(in, 0, 0x80));
    Bytes mid = cbc_dec(k7, &t[0x5C], 0x60);
    memcpy(&t[0x5C], mid.data(), 0x60);
    const Bytes ttag = sub(t, 0, 4), tid = sub(t, 0x5C, 0x10), tsha = sub(t, 0x6C, 0x14), tkh = sub(t, 0x80, 0x40),
                tmeta = sub(t, 0xC0, 0x10), tprx = sub(t, 0xD0, 0x80);
    Bytes hm = ttag; append(hm, sub(x, 0, 0x10)); hm.resize(hm.size() + 0x58, 0);
    append(hm, tid); append(hm, tkh); append(hm, tmeta); append(hm, tprx);
    if (sha1(hm) != tsha) { LOGE("eboot", "SHA-1 de la cabecera no coincide (clave o formato incorrecto)"); return false; }

    // cabecera KIRK cmd1 (0x90)
    Bytes hdr(0x90, 0);
    memcpy(&hdr[0x70], tmeta.data(), 0x10);
    Bytes kx = xorb(tkh, sub(x, 0x10, 0x40));
    Bytes kh = xorb(cbc_dec(k7, kx.data(), kx.size()), sub(x, 0x50, 0x40));
    memcpy(&hdr[0], kh.data(), 0x40);
    hdr[0x60] = 1;
    Bytes buf = hdr; append(buf, tprx); buf.insert(buf.end(), in.begin() + 0x150, in.end());
    uint32_t dsize = u32(&hdr[0x70]), doff = u32(&hdr[0x74]);
    const Bytes keys = cbc_dec(k1, hdr.data(), 0x20);
    const Bytes aes_key = sub(keys, 0, 16);
    if ((size_t)0x90 + doff + dsize > buf.size()) { LOGE("eboot", "tamaños de KIRK fuera de rango"); return false; }
    dsize -= dsize % 16;
    plain = cbc_dec(aes_key, &buf[0x90 + doff], dsize);
    if (plain.size() > decsize) plain.resize(decsize);
    if (plain.size() >= 2 && plain[0] == 0x1F && plain[1] == 0x8B) { LOGE("eboot", "EBOOT comprimido con gzip: no soportado"); return false; }
    return true;
}

} // namespace

// El ejecutable descifrado (ELF) del ISO montado. En el teléfono es la entrada del recompilador.
bool eboot_elf_from_iso(std::vector<uint8_t>& elf) {
    Bytes in;
    if (!iso_read_file("/PSP_GAME/SYSDIR/EBOOT.BIN", in)) { LOGE("eboot", "el ISO no tiene PSP_GAME/SYSDIR/EBOOT.BIN"); return false; }
    if (!decrypt(in, elf)) return false;
    if (elf.size() < 52 || memcmp(elf.data(), "\x7F" "ELF", 4) != 0) { LOGE("eboot", "el EBOOT descifrado no es un ELF"); return false; }
    return true;
}

bool load_image_from_iso(uint8_t* dst) {
    Bytes in, elf;
    if (!iso_read_file("/PSP_GAME/SYSDIR/EBOOT.BIN", in)) { LOGE("eboot", "el ISO no tiene PSP_GAME/SYSDIR/EBOOT.BIN"); return false; }
    if (!decrypt(in, elf)) return false;
    if (elf.size() < 52 || memcmp(elf.data(), "\x7F" "ELF", 4) != 0) { LOGE("eboot", "el EBOOT descifrado no es un ELF"); return false; }
    const uint32_t phoff = u32(&elf[0x1C]);
    if (phoff + 32 > elf.size()) return false;
    const uint8_t* ph = &elf[phoff];
    const uint32_t off = u32(ph + 4), vaddr = u32(ph + 8), filesz = u32(ph + 16), memsz = u32(ph + 20);
    if (vaddr != psp_image_base || filesz != psp_image_size || memsz != psp_mem_size || (size_t)off + filesz > elf.size()) {
        LOGE("eboot", "el ISO no coincide con el código recompilado (base 0x%08X tamaño %u): ¿es otra versión del juego?", vaddr, filesz);
        return false;
    }
    memcpy(dst, &elf[off], filesz);
    LOGI("eboot", "EBOOT descifrado desde el ISO (%u bytes de imagen)", filesz);
    return true;
}

}
