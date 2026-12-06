// API interna del kernel para los módulos HLE.
#pragma once
#include "rt.h"
#include <functional>

namespace rt::k {

constexpr uint32_t ERR_TIMEOUT        = 0x800201A8;
constexpr uint32_t ERR_WAIT_DELETE    = 0x800201B5;
constexpr uint32_t ERR_WAIT_CANCEL    = 0x800201A9 + 0; // reutilizado
constexpr uint32_t ERR_UNKNOWN_THID   = 0x80020198;
constexpr uint32_t ERR_UNKNOWN_SEMID  = 0x80020199;
constexpr uint32_t ERR_UNKNOWN_EVFID  = 0x8002019A;
constexpr uint32_t ERR_UNKNOWN_MUTEX  = 0x800201C3;
constexpr uint32_t ERR_UNKNOWN_FPLID  = 0x8002019C + 0x0;
constexpr uint32_t ERR_UNKNOWN_CBID   = 0x80020197;
constexpr uint32_t ERR_SEMA_ZERO      = 0x800201AD;
constexpr uint32_t ERR_SEMA_OVF       = 0x800201AE;
constexpr uint32_t ERR_EVF_COND       = 0x800201AF;
constexpr uint32_t ERR_MUTEX_FAILED   = 0x800201C4;
constexpr uint32_t ERR_NO_MEMORY      = 0x800200D9;
constexpr uint32_t ERR_NOT_DORMANT    = 0x800201A4;

enum class WaitKind { None, Delay, Sema, EventFlag, Mutex, Fpl, ThreadEnd, Vblank, Sleep, Audio, GeSync };

// Bloquea el hilo actual. `timeout_ptr` (µs, puede ser 0) se actualiza al despertar.
// `cancel` se llama si vence el timeout, para sacar al hilo de la cola del objeto.
uint32_t block(WaitKind kind, uint32_t id, uint32_t timeout_ptr, bool cb, std::function<void()> cancel = {});
uint32_t block_for_us(WaitKind kind, uint64_t us, bool cb);
void wake(uint32_t thread_uid, uint32_t result);
uint32_t current_uid();
int current_priority(uint32_t uid);
void resched();              // cede si hay un hilo listo de mayor prioridad
void poll();                 // cede al scheduler si hay una vblank pendiente
void wake_all(WaitKind kind); // despierta a todos los que esperan este tipo (vblank, etc.)
bool in_interrupt();
void register_handlers();
void dump_threads();        // diagnóstico: estado de todos los hilos

// Callbacks
void notify_callback(uint32_t cbid, uint32_t arg);
uint32_t create_callback(const std::string& name, uint32_t func, uint32_t arg);

// Interrupciones
void set_subintr(int intno, int sub, uint32_t handler, uint32_t arg);
void enable_subintr(int intno, int sub, bool en);
void run_interrupt(uint32_t handler, uint32_t a0, uint32_t a1); // ejecuta código PSP en contexto de interrupción

// Registro de handlers HLE (cada módulo los agrega por NID)
using HleFn = void (*)(PspCtx*);
void hle_register(const char* name, HleFn fn);

} // namespace rt::k
