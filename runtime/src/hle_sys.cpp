// HLE de sistema: memoria, módulos, display, GE (mínimo), controles, energía, UMD, RTC, utility.
#include "kernel.h"
#include "gpu.h"
#include "ui.h"
#include "ge.h"
#include "audio_out.h"
#include <map>
#include <ctime>
#include <chrono>
#include <filesystem>

namespace rt {
using namespace k;

// ---------------- SysMem ----------------
static std::map<uint32_t, uint32_t> g_blocks; // uid -> addr
static uint32_t g_block_uid = 0x3001;
static void sceKernelAllocPartitionMemory(PspCtx* c) {
    uint32_t a = mem_alloc(A(c, 3), (int)A(c, 2), A(c, 4));
    LOGD("sysmem", "AllocPartitionMemory(%s, tipo %u, 0x%X) -> 0x%08X", cstr(A(c, 1)).c_str(), A(c, 2), A(c, 3), a);
    if (!a) return RET(c, ERR_NO_MEMORY);
    uint32_t uid = g_block_uid; g_block_uid += 2; g_blocks[uid] = a; RET(c, uid);
}
static void sceKernelGetBlockHeadAddr(PspCtx* c) { auto it = g_blocks.find(A(c, 0)); RET(c, it == g_blocks.end() ? 0 : it->second); }
static void sceKernelFreePartitionMemory(PspCtx* c) {
    auto it = g_blocks.find(A(c, 0)); if (it == g_blocks.end()) return RET(c, 0x800200CB);
    mem_free(it->second); g_blocks.erase(it); RET(c, 0);
}
static void sceKernelAllocMemoryBlock(PspCtx* c) {
    uint32_t a = mem_alloc(A(c, 2), (int)A(c, 1), 0);
    if (!a) return RET(c, ERR_NO_MEMORY);
    uint32_t uid = g_block_uid; g_block_uid += 2; g_blocks[uid] = a; RET(c, uid);
}
static void sceKernelGetMemoryBlockAddr(PspCtx* c) {
    auto it = g_blocks.find(A(c, 0)); if (it == g_blocks.end()) return RET(c, 0x800200CB);
    w32(A(c, 1), it->second); RET(c, 0);
}
static void sceKernelFreeMemoryBlock(PspCtx* c) { sceKernelFreePartitionMemory(c); }
static void sceKernelTotalFreeMemSize(PspCtx* c) { RET(c, mem_free_total()); }
static void sceKernelMaxFreeMemSize(PspCtx* c) { RET(c, mem_free_max()); }
static void sceKernelSetCompiledSdkVersion500_505(PspCtx* c) { RET(c, 0); }
static void sceKernelSetCompilerVersion(PspCtx* c) { RET(c, 0); }
static void sceKernelPrintf(PspCtx* c) { LOGI("printf", "%s", cstr(A(c, 0)).c_str()); RET(c, 0); }

// ---------------- Módulos / LoadExec ----------------
static uint32_t g_mod_uid = 0x5001;
static void sceKernelLoadModule(PspCtx* c) { LOGI("module", "LoadModule(%s) -> módulo simulado", cstr(A(c, 0)).c_str()); RET(c, g_mod_uid += 2); }
static void sceKernelLoadModuleNpDrm(PspCtx* c) { sceKernelLoadModule(c); }
static void sceKernelStartModule(PspCtx* c) { if (A(c, 3)) w32(A(c, 3), 0); RET(c, 0); }
static void sceKernelStopModule(PspCtx* c) { RET(c, 0); }
static void sceKernelUnloadModule(PspCtx* c) { RET(c, 0); }
static void sceKernelGetModuleIdByAddress(PspCtx* c) { RET(c, 0x5001); }
static void sceKernelGetModuleId(PspCtx* c) { RET(c, 0x5001); }
static void sceKernelStopUnloadSelfModuleWithStatus(PspCtx* c) { LOGI("module", "el juego pidió descargarse (status %u)", A(c, 1)); std::exit(0); }
static void sceKernelExitGame(PspCtx* c) { (void)c; LOGI("loadexec", "sceKernelExitGame"); std::exit(0); }
static void sceKernelRegisterExitCallback(PspCtx* c) { RET(c, 0); }

// ---------------- Display ----------------
static uint32_t g_fb_addr = 0, g_fb_width = 512, g_fb_fmt = 3;
static uint64_t g_flips = 0;
static void sceDisplaySetMode(PspCtx* c) { RET(c, 0); }
static void sceDisplaySetFrameBuf(PspCtx* c) {
    if (A(c, 0)) { g_fb_addr = A(c, 0); g_fb_width = A(c, 1); g_fb_fmt = A(c, 2); }
    g_flips++;
    gpu::on_flip(g_fb_addr, g_fb_width, g_fb_fmt, g_flips);
    RET(c, 0);
}
// El flip del juego (0x08A20934) espera un vblank, mira el vcount y, si solo pasó uno desde el cuadro
// anterior, espera otro (tope de 30 fps). Con fps_unlock se salta esa segunda espera.
// Paso de tiempo fijo del juego: la constante 1/30 s en .rodata (la leen los temporizadores y la
// lógica por cuadro). A 60 fps se reemplaza en RAM por 1/60 (experimento de la fase 5).
static void apply_fps_patch(bool on) {
    static int applied = -1;
    if (applied == (int)on) return;
    static const uint32_t kStepAddrs[] = {0x08BACED0u, 0x08BBFC18u};
    static const bool no_step = getenv("LBP_NO_STEP_PATCH") != nullptr;   // diagnóstico
    const float step = on && !no_step ? 1.0f / 60.0f : 1.0f / 30.0f;
    uint32_t bits; memcpy(&bits, &step, 4);
    for (uint32_t a : kStepAddrs) w32(a, bits);
    // -1/30 de la predicción del salto (f_088FEAB4: factor de arrastre 1 - arrastre*dt por paso).
    const float neg = -step; memcpy(&bits, &neg, 4);
    w32(0x08BB1FDCu, bits);
    // Incrementos fijos por cuadro (fases del balanceo de la cámara, 0x08BD5E68..78): a 60 van a la mitad.
    static const struct { uint32_t addr; float v30; } kPerTick[] = {
        {0x08BD5E68u, 0.06f}, {0x08BD5E6Cu, 0.04f}, {0x08BD5E74u, 0.071f}, {0x08BD5E78u, 0.08f}};
    for (auto& p : kPerTick) { float v = on ? p.v30 * 0.5f : p.v30; uint32_t b; memcpy(&b, &v, 4); w32(p.addr, b); }
    applied = on;
    LOGI("display", "paso fijo = 1/%d s", on ? 60 : 30);
}

// Durante un video Bink (canal Output2 reservado) se vuelve a 30: el juego avanza el video un cuadro
// por cuadro propio (f_0895AF70), así que a 60 el video y la voz del narrador se cortaban a la mitad.
bool fps60_active() { return ge::g_video.fps_unlock && !audio_out2_reserved(); }
static void sceDisplayWaitVblankStart(PspCtx* c) {
    bool unlock = fps60_active();
    apply_fps_patch(unlock);
    if (unlock && c->r[31] == 0x08A20A08u) { RET(c, 0); return; }
    RET(c, block(WaitKind::Vblank, 0, 0, false));
}
static void sceDisplayGetVcount(PspCtx* c) { RET(c, display_vcount()); }

// ---------------- GE ----------------
static void sceGeEdramGetAddr(PspCtx* c) { RET(c, kVramBase); }
static void sceGeEdramGetSize(PspCtx* c) { RET(c, kVramSize); }
static void sceGeEdramSetAddrTranslation(PspCtx* c) { static uint32_t old = 0; RET(c, old); old = A(c, 0); }
static void sceGeListEnQueue(PspCtx* c) { RET(c, gpu::enqueue(A(c, 0), A(c, 1), (int)A(c, 2), A(c, 3), false)); }
static void sceGeListEnQueueHead(PspCtx* c) { RET(c, gpu::enqueue(A(c, 0), A(c, 1), (int)A(c, 2), A(c, 3), true)); }
static void sceGeListUpdateStallAddr(PspCtx* c) { RET(c, gpu::update_stall((int)A(c, 0), A(c, 1))); }
static void sceGeListSync(PspCtx* c) { RET(c, gpu::list_sync((int)A(c, 0), (int)A(c, 1))); }
static void sceGeDrawSync(PspCtx* c) { RET(c, gpu::draw_sync((int)A(c, 0))); }
static void sceGeSetCallback(PspCtx* c) {
    uint32_t p = A(c, 0);
    RET(c, gpu::set_callback(r32(p), r32(p + 4), r32(p + 8), r32(p + 12)));
}
static void sceGeUnsetCallback(PspCtx* c) { RET(c, 0); }
static void sceGeBreak(PspCtx* c) { RET(c, 0); }
static void sceGeContinue(PspCtx* c) { RET(c, 0); }

// ---------------- Controles ----------------
uint32_t (*g_input_buttons)() = [] { return 0u; };
uint16_t (*g_input_analog)() = [] { return (uint16_t)0x8080; };
static uint32_t g_ctrl_mode = 0;
static void sceCtrlSetSamplingMode(PspCtx* c) { RET(c, g_ctrl_mode); g_ctrl_mode = A(c, 0); }
static void sceCtrlReadBufferPositive(PspCtx* c) {
    uint32_t p = A(c, 0), n = A(c, 1);
    for (uint32_t i = 0; i < n; i++) {
        uint32_t e = p + 16 * i;
        w32(e, (uint32_t)now_us()); w32(e + 4, g_input_buttons());
        uint16_t an = g_input_analog();
        *ptr(e + 8) = (uint8_t)(an & 0xFF); *ptr(e + 9) = (uint8_t)(an >> 8);
        memset(ptr(e + 10), 0, 6);
    }
    RET(c, n);
}

// ---------------- Energía / suspend / impose / UMD / RTC ----------------
static void scePowerRegisterCallback(PspCtx* c) { RET(c, 0); }
static void scePowerSetClockFrequency350(PspCtx* c) { RET(c, 0); }
static void sceKernelPowerTick(PspCtx* c) { RET(c, 0); }
static void sceKernelPowerLock(PspCtx* c) { RET(c, 0); }
static void sceKernelPowerUnlock(PspCtx* c) { RET(c, 0); }
static void sceKernelVolatileMemLock(PspCtx* c) {
    if (A(c, 1)) w32(A(c, 1), kVolatileBase);
    if (A(c, 2)) w32(A(c, 2), kVolatileSize);
    RET(c, 0);
}
static void sceKernelVolatileMemUnlock(PspCtx* c) { RET(c, 0); }
static void sceImposeGetLanguageMode(PspCtx* c) { if (A(c, 0)) w32(A(c, 0), 1); if (A(c, 1)) w32(A(c, 1), 1); RET(c, 0); }
static void sceImposeSetLanguageMode(PspCtx* c) { RET(c, 0); }
static void sceUmdActivate(PspCtx* c) { RET(c, 0); }
static void sceUmdCheckMedium(PspCtx* c) { RET(c, 1); }
static void sceUmdGetDriveStat(PspCtx* c) { RET(c, 0x32); }
static void sceUmdWaitDriveStat(PspCtx* c) { RET(c, 0); }
static void sceUmdRegisterUMDCallBack(PspCtx* c) { RET(c, 0); }
static void sceUmdUnRegisterUMDCallBack(PspCtx* c) { RET(c, 0); }
static void put_pspTime(uint32_t p, std::time_t t, uint32_t us) {
    std::tm tm{};
#ifdef _WIN32
    localtime_s(&tm, &t);
#else
    localtime_r(&t, &tm);
#endif
    uint16_t v[6] = {(uint16_t)(tm.tm_year + 1900), (uint16_t)(tm.tm_mon + 1), (uint16_t)tm.tm_mday, (uint16_t)tm.tm_hour, (uint16_t)tm.tm_min, (uint16_t)tm.tm_sec};
    memcpy(ptr(p), v, 12); w32(p + 12, us);
}
static void sceRtcGetCurrentClock(PspCtx* c) {
    auto now = std::chrono::system_clock::now();
    auto us = std::chrono::duration_cast<std::chrono::microseconds>(now.time_since_epoch()).count();
    put_pspTime(A(c, 0), (std::time_t)(us / 1000000), (uint32_t)(us % 1000000));
    RET(c, 0);
}
static void sceRtcGetTime64_t(PspCtx* c) {
    // pspTime -> time_t (aprox.: usa mktime local)
    uint32_t p = A(c, 0); uint16_t v[6]; memcpy(v, ptr(p), 12);
    std::tm tm{}; tm.tm_year = v[0] - 1900; tm.tm_mon = v[1] - 1; tm.tm_mday = v[2]; tm.tm_hour = v[3]; tm.tm_min = v[4]; tm.tm_sec = v[5];
    w64(A(c, 1), (uint64_t)std::mktime(&tm));
    RET(c, 0);
}
static void sceRtcSetTime64_t(PspCtx* c) { put_pspTime(A(c, 0), (std::time_t)(((uint64_t)A(c, 2) << 32) | A(c, 1)), 0); RET(c, 0); }
static void sceKernelDcacheWritebackAll(PspCtx* c) { RET(c, 0); }
static void sceKernelStdin(PspCtx* c) { RET(c, 0); }
static void sceKernelStdout(PspCtx* c) { RET(c, 1); }
static void sceKernelStderr(PspCtx* c) { RET(c, 2); }

// ---------------- Utility (diálogos) ----------------
// Estados: 0 nada, 1 init, 2 visible, 3 terminado, 4 apagándose
struct Dialog { int status = 0; int ticks = 0; uint32_t params = 0; bool manual = false; };  // manual: lo cierra el usuario
static Dialog g_msg, g_osk, g_netconf, g_npsignin;
static void dlg_start(Dialog& d, uint32_t params, bool manual = false) { d.status = 1; d.ticks = 0; d.params = params; d.manual = manual; }
static uint32_t dlg_status(Dialog& d) {
    int s = d.status;
    if (d.status == 1) d.status = 2;
    else if (d.status == 2 && !d.manual && ++d.ticks > 2) d.status = 3;
    else if (d.status == 4) d.status = 0;
    return (uint32_t)s;
}
static void set_result(uint32_t params, uint32_t r) { if (params) w32(params + 28, r); }

// MsgDialog (estructura pspMessageDialog): common de 48 bytes, result +48, type +52, errorNum +56,
// string[512] +60, options +572 (V2+), buttonPressed +576 (V2+), okayButton/cancelButton +580/+644 (V3).
static uint32_t g_msg_size = 0;
static void msg_poll() {
    if (g_msg.status != 2 || !g_msg.params) return;
    ui::Result r = ui::update();
    if (r == ui::Result::Pending) return;
    uint32_t p = g_msg.params, bp = 0;
    bool yesno = g_msg_size >= 580 && (r32(p + 572) & 0x10);
    if (r == ui::Result::Yes) bp = 1;
    else if (r == ui::Result::No) bp = 2;
    else bp = (g_msg_size >= 708 || (g_msg_size >= 580 && yesno)) ? 3 : 0;
    if (g_msg_size >= 580) w32(p + 576, bp);
    LOGI("utility", "MsgDialog cerrado por el usuario: botón %u", bp);
    ui::close();
    g_msg.status = 3;
}
static void sceUtilityMsgDialogInitStart(PspCtx* c) {
    uint32_t p = A(c, 0);
    g_msg_size = r32(p);
    ui::MsgBox m;
    m.language = (int)r32(p + 4);
    m.swap = r32(p + 8) == 1;
    uint32_t type = r32(p + 52), err = r32(p + 56);
    uint32_t opt = g_msg_size >= 580 ? r32(p + 572) : 0;
    if (type == 0) {
        static const char* kErr[] = {"An error has occurred.", "An error has occurred.", "Une erreur s'est produite.",
                                     "Se produjo un error.", "Ein Fehler ist aufgetreten.", "Si \xC3\xA8 verificato un errore.",
                                     "Er is een fout opgetreden.", "Ocorreu um erro."};
        char buf[96]; snprintf(buf, sizeof buf, "%s\n\n(%08X)", kErr[m.language >= 0 && m.language < 8 ? m.language : 1], err);
        m.text = buf;
    } else m.text = cstr(p + 60, 512);
    bool v3 = g_msg_size >= 708;
    m.yesno = (opt & 0x10) && (v3 || (g_msg_size >= 580 && type == 1));
    m.ok = (opt & 0x20) && v3;
    m.default_no = (opt & 0x100) && !m.ok;
    m.cancel = !((opt & 0x80) && v3);
    if (v3) { m.ok_label = cstr(p + 580, 64); m.cancel_label = cstr(p + 644, 64); }
    LOGI("utility", "MsgDialog (v%d, tipo %u, opciones 0x%X): \"%s\"", v3 ? 3 : g_msg_size >= 580 ? 2 : 1, type, opt, m.text.c_str());
    set_result(p, 0);
    if (g_msg_size >= 580) w32(p + 576, 0);
    ui::open(m);
    dlg_start(g_msg, p, true);
    RET(c, 0);
}
static void sceUtilityMsgDialogGetStatus(PspCtx* c) { msg_poll(); RET(c, dlg_status(g_msg)); }
static void sceUtilityMsgDialogUpdate(PspCtx* c) { if (g_msg.status == 1) g_msg.status = 2; msg_poll(); RET(c, 0); }
static void sceUtilityMsgDialogShutdownStart(PspCtx* c) { ui::close(); g_msg.status = 4; RET(c, 0); }
static void sceUtilityMsgDialogAbort(PspCtx* c) { ui::close(); g_msg.status = 3; RET(c, 0); }
static void sceUtilityOskInitStart(PspCtx* c) { set_result(A(c, 0), 0); dlg_start(g_osk, A(c, 0)); RET(c, 0); }
static void sceUtilityOskGetStatus(PspCtx* c) { RET(c, dlg_status(g_osk)); }
static void sceUtilityOskUpdate(PspCtx* c) { RET(c, 0); }
static void sceUtilityOskShutdownStart(PspCtx* c) { g_osk.status = 4; RET(c, 0); }
static void sceUtilityNetconfInitStart(PspCtx* c) { set_result(A(c, 0), 1); dlg_start(g_netconf, A(c, 0)); RET(c, 0); }
static void sceUtilityNetconfGetStatus(PspCtx* c) { RET(c, dlg_status(g_netconf)); }
static void sceUtilityNetconfUpdate(PspCtx* c) { RET(c, 0); }
static void sceUtilityNetconfShutdownStart(PspCtx* c) { g_netconf.status = 4; RET(c, 0); }
static void sceUtilityNpSigninInitStart(PspCtx* c) { set_result(A(c, 0), 0x80550002); dlg_start(g_npsignin, A(c, 0)); RET(c, 0); }
static void sceUtilityNpSigninGetStatus(PspCtx* c) { RET(c, dlg_status(g_npsignin)); }
static void sceUtilityNpSigninUpdate(PspCtx* c) { RET(c, 0); }
static void sceUtilityNpSigninShutdownStart(PspCtx* c) { g_npsignin.status = 4; RET(c, 0); }
static void sceUtilityLoadModule(PspCtx* c) { RET(c, 0); }
static void sceUtilityUnloadModule(PspCtx* c) { RET(c, 0); }
static void sceUtilityGetSystemParamInt(PspCtx* c) {
    uint32_t v = 0;
    switch (A(c, 0)) { case 8: v = 1; break; case 9: v = 1; break; case 2: v = 1; break; default: v = 0; }
    w32(A(c, 1), v); RET(c, 0);
}
static void sceUtilityGetSystemParamString(PspCtx* c) { const char* s = "Sackboy"; memcpy(ptr(A(c, 1)), s, std::min<size_t>(strlen(s) + 1, A(c, 2))); RET(c, 0); }
static void sceUtilityGetNetParam(PspCtx* c) { RET(c, 0x80110601); }
static void sceUtilityGetNetParamLatestID(PspCtx* c) { if (A(c, 0)) w32(A(c, 0), 0); RET(c, 0x80110601); }
static void sceWlanGetSwitchState(PspCtx* c) { RET(c, 0); }

void register_sys_handlers() {
#define R(fn) k::hle_register(#fn, fn)
    R(sceKernelAllocPartitionMemory); R(sceKernelGetBlockHeadAddr); R(sceKernelFreePartitionMemory);
    R(sceKernelAllocMemoryBlock); R(sceKernelGetMemoryBlockAddr); R(sceKernelFreeMemoryBlock);
    R(sceKernelTotalFreeMemSize); R(sceKernelMaxFreeMemSize); R(sceKernelSetCompiledSdkVersion500_505);
    R(sceKernelSetCompilerVersion); R(sceKernelPrintf);
    R(sceKernelLoadModule); R(sceKernelLoadModuleNpDrm); R(sceKernelStartModule); R(sceKernelStopModule);
    R(sceKernelUnloadModule); R(sceKernelGetModuleIdByAddress); R(sceKernelGetModuleId);
    R(sceKernelStopUnloadSelfModuleWithStatus); R(sceKernelExitGame); R(sceKernelRegisterExitCallback);
    R(sceDisplaySetMode); R(sceDisplaySetFrameBuf); R(sceDisplayWaitVblankStart); R(sceDisplayGetVcount);
    R(sceGeEdramGetAddr); R(sceGeEdramGetSize); R(sceGeEdramSetAddrTranslation); R(sceGeListEnQueue);
    R(sceGeListEnQueueHead); R(sceGeListUpdateStallAddr); R(sceGeListSync); R(sceGeDrawSync);
    R(sceGeSetCallback); R(sceGeUnsetCallback); R(sceGeBreak); R(sceGeContinue);
    R(sceCtrlSetSamplingMode); R(sceCtrlReadBufferPositive);
    R(scePowerRegisterCallback); R(scePowerSetClockFrequency350); R(sceKernelPowerTick); R(sceKernelPowerLock);
    R(sceKernelPowerUnlock); R(sceKernelVolatileMemLock); R(sceKernelVolatileMemUnlock);
    R(sceImposeGetLanguageMode); R(sceImposeSetLanguageMode);
    R(sceUmdActivate); R(sceUmdCheckMedium); R(sceUmdGetDriveStat); R(sceUmdWaitDriveStat);
    R(sceUmdRegisterUMDCallBack); R(sceUmdUnRegisterUMDCallBack);
    R(sceRtcGetCurrentClock); R(sceRtcGetTime64_t); R(sceRtcSetTime64_t);
    R(sceKernelDcacheWritebackAll); R(sceKernelStdin); R(sceKernelStdout); R(sceKernelStderr);
    R(sceUtilityMsgDialogInitStart); R(sceUtilityMsgDialogGetStatus); R(sceUtilityMsgDialogUpdate);
    R(sceUtilityMsgDialogShutdownStart); R(sceUtilityMsgDialogAbort);
    R(sceUtilityOskInitStart); R(sceUtilityOskGetStatus); R(sceUtilityOskUpdate); R(sceUtilityOskShutdownStart);
    R(sceUtilityNetconfInitStart); R(sceUtilityNetconfGetStatus); R(sceUtilityNetconfUpdate); R(sceUtilityNetconfShutdownStart);
    R(sceUtilityNpSigninInitStart); R(sceUtilityNpSigninGetStatus); R(sceUtilityNpSigninUpdate); R(sceUtilityNpSigninShutdownStart);
    R(sceUtilityLoadModule); R(sceUtilityUnloadModule); R(sceUtilityGetSystemParamInt); R(sceUtilityGetSystemParamString);
    R(sceUtilityGetNetParam); R(sceUtilityGetNetParamLatestID); R(sceWlanGetSwitchState);
#undef R
}

} // namespace rt
