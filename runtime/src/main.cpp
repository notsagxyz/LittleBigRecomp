// Punto de entrada (PC y Android): carga la imagen del EBOOT recompilado, monta el ISO del
// usuario y arranca el hilo principal del juego.
#include "rt.h"
#include "gpu.h"
#include "ge.h"
#include "audio_out.h"
#include "input.h"
#include "touch.h"
#include "launcher.h"
#include <algorithm>
#include <cstdlib>
#include <string>
#include <vector>
#ifdef __ANDROID__
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>   // en Android el punto de entrada es SDL_main (lo llama SDLActivity)
#include <unistd.h>
#ifdef __ANDROID__
#include <sys/system_properties.h>
#endif

#endif

using namespace rt;

// El ISO elegido no sirve: en Android se avisa en pantalla y se deja una marca para que la app
// vuelva a pedir el archivo en el próximo arranque.
static int iso_error(const char* msg) {
    LOGE("main", "%s", msg);
#ifdef __ANDROID__
    if (FILE* f = fopen("reset_iso", "w")) fclose(f);
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "LittleBigPlanet",
        (std::string(msg) + "\n\nOpen the app again to choose another ISO.").c_str(), nullptr);
#endif
    return 1;
}

static void usage() {
    fprintf(stderr, "uso: lbp_runtime --iso <juego.iso> [--image <generated/image.bin>] [--log info|debug|trace] [--ms <carpeta>] [--scale 1-8] [--headless] [--mute]\n");
    std::exit(2);
}

int main(int argc, char** argv) {
#ifdef __ANDROID__
    // Todo (lbp.ini, memstick/, runtime.log) vive en el almacenamiento interno de la app.
    if (const char* dir = SDL_GetAndroidInternalStoragePath()) chdir(dir);
    SDL_SetHint(SDL_HINT_ANDROID_TRAP_BACK_BUTTON, "1");   // Atrás = START, no cierra la app
    SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight");   // solo horizontal (los dos lados)
    // Copia del registro en Descargas: si algo falla en un teléfono que no tenemos, el usuario la puede mandar.
    log_mirror("/storage/emulated/0/Download/LittleBigRecomp-log.txt");
    {
        char model[PROP_VALUE_MAX] = "", maker[PROP_VALUE_MAX] = "", rel[PROP_VALUE_MAX] = "", soc[PROP_VALUE_MAX] = "";
        __system_property_get("ro.product.model", model);
        __system_property_get("ro.product.manufacturer", maker);
        __system_property_get("ro.build.version.release", rel);
        __system_property_get("ro.soc.model", soc);
        LOGI("main", "LittleBigRecomp %s en %s %s (%s), Android %s", kAppVersion, maker, model, soc, rel);
    }
#endif
    for (int i = 1; i < argc; i++) if (std::string(argv[i]) == "--input-selftest") return input::selftest();
    std::string iso, image, ms = "memstick", libdir, datadir = ".";
    bool headless = false, mute = getenv("LBP_MUTE") != nullptr; int scale = 0;
    ge::config_load("lbp.ini");
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        auto next = [&]() -> std::string { if (i + 1 >= argc) usage(); return argv[++i]; };
        if (a == "--iso") iso = next();
        else if (a == "--image") image = next();
        else if (a == "--ms") ms = next();
        else if (a == "--libdir") libdir = next();
        else if (a == "--datadir") datadir = next();
        else if (a == "--scale") scale = atoi(next().c_str());
        else if (a == "--headless") headless = true;
        else if (a == "--mute") mute = true;
        else if (a == "--log") { std::string l = next(); g_log_level = l == "trace" ? Lv::Trace : l == "debug" ? Lv::Debug : Lv::Info; }
        else usage();
    }
    if (iso.empty()) usage();

    if (!mem_init()) { LOGE("main", "no se pudo reservar memoria"); return 1; }
    if (!iso_open(iso)) return iso_error("The selected file is not a valid PSP ISO.");
    if (const char* out = getenv("LBP_DUMP_ELF")) {   // herramienta: escribe el ejecutable descifrado (para el recompilador)
        std::vector<uint8_t> elf;
        if (!eboot_elf_from_iso(elf)) return 1;
        FILE* f = fopen(out, "wb"); if (!f) return 1;
        fwrite(elf.data(), 1, elf.size(), f); fclose(f);
        LOGI("main", "ejecutable descifrado en %s (%zu bytes)", out, elf.size());
        return 0;
    }
    if (const char* s = getenv("LBP_SPEED")) { set_speed(atoi(s)); LOGI("main", "velocidad x%d (LBP_SPEED)", speed()); }
    if (getenv("LBP_FPS60")) { ge::g_video.fps_unlock = true; LOGI("main", "60 fps desde el arranque (LBP_FPS60)"); }
    if (scale) ge::g_video.render_scale = std::max(1, std::min(scale, ge::kMaxRenderScale));
    if (!headless && ge::backend_init("LittleBigPlanet")) { ge::backend_hook_input(); touch::init(); }
#ifdef __ANDROID__
    else if (!headless) {
        // Sin video el juego quedaría en negro: mejor decir qué falló y dónde está el registro.
        if (!ge::backend_driver_name().empty()) {
            // Falló con un driver propio: la próxima vez arranca con el del sistema.
            const std::string drv = ge::backend_driver_name();
            ge::g_video.gpu_driver.clear();
            ge::config_save();
            const std::string m = "The custom GPU driver \"" + drv + "\" could not start the game:\n\n" + ge::backend_error() +
                "\n\nThe app will use the phone's own driver next time. Open it again.";
            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "LittleBigRecomp", m.c_str(), nullptr);
            return 1;
        }
        const std::string msg = "Vulkan could not start on this phone:\n\n" + ge::backend_error() +
            "\n\nPlease report it and attach Download/LittleBigRecomp-log.txt:\nhttps://github.com/notsagxyz/LittleBigRecomp/issues";
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "LittleBigRecomp", msg.c_str(), nullptr);
        return 1;
    }
#endif
#ifdef PSP_GAME_DYNAMIC
    // Android: el código del juego se compila en el teléfono desde este ISO (la primera vez) y se carga.
    if (!game_prepare(libdir, datadir))
        return iso_error("The game could not be prepared from this ISO. Make sure it is LittleBigPlanet for PSP (USA, UCUS-98744).");
#endif
    if (image.empty()) {
        // La imagen del juego sale del EBOOT del ISO del usuario (descifrado en eboot.cpp).
        if (!load_image_from_iso(ptr(psp_image_base)))
            return iso_error("This ISO is not LittleBigPlanet for PSP (USA, UCUS-98744), or it could not be read.");
    } else {
        FILE* f = fopen(image.c_str(), "rb");
        if (!f) { LOGE("main", "no se pudo abrir %s", image.c_str()); return 1; }
        size_t n = fread(ptr(psp_image_base), 1, psp_image_size, f);
        fclose(f);
        if (n != psp_image_size) { LOGE("main", "imagen de tamaño inesperado (%zu, se esperaba %u): ¿regenerar con psprecomp?", n, psp_image_size); return 1; }
        // LBP_VERIFY_EBOOT=1: comprueba que el descifrado desde el ISO da exactamente esta imagen
        if (getenv("LBP_VERIFY_EBOOT")) {
            std::vector<uint8_t> v(psp_image_size);
            bool ok = load_image_from_iso(v.data()) && memcmp(v.data(), ptr(psp_image_base), psp_image_size) == 0;
            LOGI("main", "verificación del EBOOT: %s", ok ? "idéntico a image.bin" : "DISTINTO");
            return ok ? 0 : 1;
        }
    }
    memset(ptr(psp_image_base + psp_image_size), 0, psp_mem_size - psp_image_size);
    // reservar la imagen en el asignador de la partición de usuario
    mem_alloc(psp_image_base + psp_mem_size - kUserBase, 2, kUserBase);
    LOGI("main", "imagen cargada en 0x%08X (%u B + %u B de BSS), %u funciones recompiladas",
         psp_image_base, psp_image_size, psp_mem_size - psp_image_size, psp_func_count);

    io_set_memstick_dir(ms);

    // Diagnóstico sin ventana: LBP_AUTOPRESS=1 pulsa START y CRUZ alternados cada 3 s (200 ms);
    // LBP_AUTOPRESS_UNTIL=N deja de pulsar a los N segundos (para llegar a un nivel y dejarlo correr).
    if (getenv("LBP_AUTOPRESS")) {
        static const uint64_t until_ms = getenv("LBP_AUTOPRESS_UNTIL") ? strtoull(getenv("LBP_AUTOPRESS_UNTIL"), nullptr, 10) * 1000 : ~0ull;
        g_input_buttons = [] { uint64_t t = now_us() / 1000; if (t >= until_ms || t % 3000 >= 200) return 0u; return (t / 3000) % 2 ? 0x4000u : 0x0008u; };
        LOGI("main", "pulsaciones automáticas activas (START/CRUZ)");
    }
    // Menú de inicio (resolución, fps...). LBP_NOMENU=1 lo salta (pruebas automáticas).
    if (ge::backend_active() && !getenv("LBP_NOMENU") && !getenv("LBP_AUTOPRESS")) launcher::run();
    else LOGW("main", "sin ventana: se sigue sin video (capturas desde la VRAM)");
    audio::init(mute);
    hle_init();
    if (!overrides_selftest()) return 1;
    hooks_init();
    kernel_init();
    watchdog_start();
    preempt_timer_start();
    std::atexit([] { gpu::dump_stats(); audio::shutdown(); ge::backend_shutdown(); });

    kernel_start_main(psp_entry, psp_gp, "disc0:/PSP_GAME/SYSDIR/EBOOT.BIN");
    LOGI("main", "arrancando user_main en 0x%08X", psp_entry);
    kernel_run();
}
