// Kernel de la PSP (HLE): hilos sobre fibras, scheduler de prioridades sin time slicing,
// semáforos, event flags, mutex, FPL, callbacks, interrupciones de vblank y tiempo.
// Semántica de referencia: un solo núcleo; un hilo solo cede el CPU al bloquearse, al
// despertar uno de mayor prioridad, o por una interrupción.
#include "kernel.h"
#include <algorithm>
#include <deque>
#include <map>
#include <memory>
#include <thread>
#include <vector>
#include <ctime>
#include <cstdlib>

namespace rt::k {

struct Thread {
    uint32_t uid = 0;
    std::string name;
    int prio = 0x20, init_prio = 0x20;
    uint32_t entry = 0, attr = 0, stack = 0, stack_size = 0, gp = 0;
    enum St { Dormant, Ready, Running, Waiting, Dead } st = Dormant;
    PspCtx ctx{};
    Fiber* fiber = nullptr;
    uint64_t seq = 0;
    // espera
    WaitKind wkind = WaitKind::None;
    uint32_t wid = 0;
    uint64_t wake_at = 0;
    uint32_t timeout_ptr = 0;
    bool wait_cb = false, wait_done = false, cb_wake = false;
    uint32_t wait_result = 0;
    std::function<void()> cancel;
    uint32_t exit_status = 0x800201A4;
    std::vector<uint32_t> end_waiters;
};

struct Sema { std::string name; uint32_t attr; int count, max; std::deque<std::pair<uint32_t, int>> waiters; };
struct EvWaiter { uint32_t uid, bits, mode, out; };
struct EventFlag { std::string name; uint32_t attr, bits; std::deque<EvWaiter> waiters; };
struct Mutex { std::string name; uint32_t attr; uint32_t owner = 0; int count = 0; std::deque<std::pair<uint32_t, int>> waiters; };
struct Fpl { std::string name; uint32_t base, bsize, n; std::vector<bool> used; std::deque<std::pair<uint32_t, uint32_t>> waiters; };
struct Callback { std::string name; uint32_t thread, func, arg; uint32_t count = 0, notify_arg = 0; };

static std::map<uint32_t, std::unique_ptr<Thread>> g_threads;
static std::map<uint32_t, Sema> g_semas;
static std::map<uint32_t, EventFlag> g_evfs;
static std::map<uint32_t, Mutex> g_mutexes;
static std::map<uint32_t, Fpl> g_fpls;
static std::map<uint32_t, Callback> g_cbs;
static uint32_t g_next_uid = 0x1001;
static uint64_t g_seq = 0;
static Thread* g_cur = nullptr;
static Fiber* g_sched = nullptr;
static bool g_dispatch_enabled = true;
static bool g_in_intr = false;
static std::vector<Fiber*> g_zombies;
static constexpr uint64_t kVblankUs = 16683;
static uint64_t g_next_vblank = 0;
struct SubIntr { uint32_t handler = 0, arg = 0; bool enabled = false; };
static std::map<std::pair<int, int>, SubIntr> g_subintr;
static PspCtx g_intr_ctx{};

static uint32_t new_uid() { uint32_t u = g_next_uid; g_next_uid += 2; return u; }
// Un hilo borrado (ExitDeleteThread/DeleteThread) ya no existe para el juego: sus llamadas devuelven
// "hilo desconocido". Se conserva en g_threads solo para los volcados de diagnóstico.
static Thread* thread_by(uint32_t uid) { auto it = g_threads.find(uid); return it == g_threads.end() || it->second->st == Thread::Dead ? nullptr : it->second.get(); }

uint32_t current_uid() { return g_cur ? g_cur->uid : 0; }
bool in_interrupt() { return g_in_intr; }
int current_priority(uint32_t uid) { auto t = thread_by(uid); return t ? t->prio : -1; }

static void make_ready(Thread* t, bool front = false) {
    t->st = Thread::Ready;
    t->seq = front ? t->seq : ++g_seq;
}

void wake(uint32_t uid, uint32_t result) {
    Thread* t = thread_by(uid);
    if (!t || t->st != Thread::Waiting) return;
    t->wait_done = true;
    t->wait_result = result;
    t->cancel = nullptr;
    make_ready(t);
}

static void yield_to_sched() { fiber_switch(g_sched); }

static void run_callbacks(Thread* t) {
    for (auto& [id, cb] : g_cbs) {
        if (cb.thread != t->uid || cb.count == 0) continue;
        uint32_t cnt = cb.count, arg = cb.notify_arg;
        cb.count = 0; cb.notify_arg = 0;
        PspCtx saved = t->ctx;
        t->ctx.r[4] = cnt; t->ctx.r[5] = arg; t->ctx.r[6] = cb.arg;
        t->ctx.r[29] -= 0x40;
        LOGD("kernel", "callback %s(0x%08X) en hilo %s", cb.name.c_str(), cb.func, t->name.c_str());
        call_psp(&t->ctx, cb.func);
        uint32_t ret = t->ctx.r[2];
        t->ctx = saved;
        if (ret != 0) { g_cbs.erase(id); break; }
    }
}

uint32_t block(WaitKind kind, uint32_t id, uint32_t timeout_ptr, bool cb, std::function<void()> cancel) {
    Thread* t = g_cur;
    if (g_in_intr || !t) fatal(nullptr, "espera bloqueante en interrupción");
    t->wkind = kind; t->wid = id; t->timeout_ptr = timeout_ptr; t->wait_cb = cb;
    t->wait_done = false; t->wait_result = 0; t->cancel = std::move(cancel);
    uint64_t start = now_us();
    t->wake_at = timeout_ptr ? start + r32(timeout_ptr) : 0;
    for (;;) {
        if (cb) run_callbacks(t);
        if (t->wait_done) break;
        t->st = Thread::Waiting;
        t->cb_wake = false;
        yield_to_sched();
        if (t->wait_done) { if (cb) run_callbacks(t); break; }
    }
    if (timeout_ptr) {
        uint64_t el = now_us() - start; uint32_t to = r32(timeout_ptr);
        w32(timeout_ptr, el >= to ? 0 : (uint32_t)(to - el));
    }
    t->wkind = WaitKind::None;
    return t->wait_result;
}

uint32_t block_for_us(WaitKind kind, uint64_t us, bool cb) {
    Thread* t = g_cur;
    t->wkind = kind; t->wait_cb = cb; t->wait_done = false; t->wait_result = 0; t->cancel = nullptr; t->timeout_ptr = 0;
    t->wake_at = now_us() + std::max<uint64_t>(us, 1);
    for (;;) {
        if (cb) run_callbacks(t);
        if (t->wait_done) break;
        t->st = Thread::Waiting;
        yield_to_sched();
        if (t->wait_done) { if (cb) run_callbacks(t); break; }
    }
    t->wkind = WaitKind::None;
    return 0;
}

void wake_all(WaitKind kind) {
    for (auto& [uid, t] : g_threads) if (t->st == Thread::Waiting && t->wkind == kind) wake(uid, 0);
}

void resched() {
    if (g_in_intr || !g_dispatch_enabled || !g_cur) return;
    for (auto& [uid, t] : g_threads)
        if (t->st == Thread::Ready && t->prio < g_cur->prio) { make_ready(g_cur, true); yield_to_sched(); return; }
}

void poll() {
    if (g_in_intr || !g_dispatch_enabled || !g_cur) return;
    uint64_t now = now_us();
    bool due = now >= g_next_vblank;
    // Un hilo de mayor prioridad cuyo plazo venció (DelayThread, timeout) interrumpe al actual,
    // como haría la interrupción del temporizador del hardware.
    if (!due)
        for (auto& [uid, t] : g_threads)
            if (t->st == Thread::Waiting && t->wake_at && t->wake_at <= now && t->prio < g_cur->prio) { due = true; break; }
    if (due) { make_ready(g_cur, true); yield_to_sched(); }
}

// --- vblank e interrupciones ---
static void run_intr(uint32_t handler, uint32_t a0, uint32_t a1) {
    g_in_intr = true;
    PspCtx& c = g_intr_ctx;
    c.r[4] = a0; c.r[5] = a1; c.r[28] = psp_gp;
    call_psp(&c, handler);
    g_in_intr = false;
}

static uint32_t g_vcount = 0;
static void do_vblank() {
    g_vcount++;
    wake_all(WaitKind::Vblank);
    for (auto& [key, si] : g_subintr)
        if (key.first == 30 && si.enabled && si.handler) run_intr(si.handler, key.second, si.arg);
}

void run_interrupt(uint32_t handler, uint32_t a0, uint32_t a1) {
    bool was = g_in_intr;
    if (was) { PspCtx saved = g_intr_ctx; run_intr(handler, a0, a1); g_intr_ctx = saved; g_in_intr = true; return; }
    run_intr(handler, a0, a1);
}
void set_subintr(int intno, int sub, uint32_t handler, uint32_t arg) { g_subintr[{intno, sub}] = {handler, arg, false}; }
void enable_subintr(int intno, int sub, bool en) { g_subintr[{intno, sub}].enabled = en; }

// --- scheduler ---
static void process_time() {
    uint64_t now = now_us();
    while (now >= g_next_vblank) { do_vblank(); g_next_vblank += kVblankUs; }
    for (auto& [uid, t] : g_threads) {
        if (t->st != Thread::Waiting) continue;
        if (t->wake_at && now >= t->wake_at && !t->wait_done) {
            bool is_delay = t->wkind == WaitKind::Delay || t->wkind == WaitKind::Audio;
            if (t->cancel) t->cancel();
            wake(uid, is_delay ? 0 : ERR_TIMEOUT);
        } else if (t->wait_cb && !t->cb_wake) {
            for (auto& [id, cb] : g_cbs) if (cb.thread == uid && cb.count) { t->cb_wake = true; make_ready(t.get()); break; }
        }
    }
}

static Thread* pick() {
    Thread* best = nullptr;
    for (auto& [uid, t] : g_threads)
        if (t->st == Thread::Ready && (!best || t->prio < best->prio || (t->prio == best->prio && t->seq < best->seq))) best = t.get();
    return best;
}

[[noreturn]] void kernel_run_impl() {
    g_sched = fiber_main();
    g_next_vblank = now_us() + kVblankUs;
    for (;;) {
        for (Fiber* z : g_zombies) fiber_destroy(z);
        g_zombies.clear();
        process_time();
        Thread* t = pick();
        if (!t) {
            uint64_t next = g_next_vblank;
            for (auto& [uid, th] : g_threads) if (th->st == Thread::Waiting && th->wake_at && th->wake_at < next) next = th->wake_at;
            uint64_t now = now_us();
            if (next > now + 1000) {
                auto t0 = std::chrono::steady_clock::now();
                std::this_thread::sleep_for(std::chrono::microseconds((next - now - 500) / (uint64_t)speed()));
                rt::g_prof_idle_us += (uint64_t)std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count();
            }
            continue;
        }
        bool alive = std::any_of(g_threads.begin(), g_threads.end(), [](auto& p) { return p.second->st != Thread::Dead && p.second->st != Thread::Dormant; });
        if (!alive) { LOGI("kernel", "no quedan hilos vivos"); std::exit(0); }
        g_cur = t;
        t->st = Thread::Running;
        fiber_switch(t->fiber);
        g_cur = nullptr;
    }
}

// --- ciclo de vida de hilos ---
static void thread_exit(Thread* t, uint32_t status, bool del) {
    t->exit_status = status;
    t->st = del ? Thread::Dead : Thread::Dormant;
    for (uint32_t w : t->end_waiters) wake(w, status);
    t->end_waiters.clear();
    for (auto it = g_cbs.begin(); it != g_cbs.end();) it = it->second.thread == t->uid ? g_cbs.erase(it) : std::next(it);
    LOGD("kernel", "hilo %s terminó (0x%08X)%s", t->name.c_str(), status, del ? " y se borró" : "");
    g_zombies.push_back(t->fiber);
    t->fiber = nullptr;
    if (del && t->stack) { mem_free(t->stack); t->stack = 0; }
    yield_to_sched();
    fatal(nullptr, "un hilo terminado volvió a ejecutarse");
}

static void thread_main(void* p) {
    Thread* t = (Thread*)p;
    call_psp(&t->ctx, t->entry);
    thread_exit(t, t->ctx.r[2], false);
}

static uint32_t create_thread(const std::string& name, uint32_t entry, int prio, uint32_t stack_size, uint32_t attr) {
    auto t = std::make_unique<Thread>();
    t->uid = new_uid(); t->name = name; t->entry = entry; t->prio = t->init_prio = prio;
    t->stack_size = (stack_size + 0xFF) & ~0xFFu; t->attr = attr; t->gp = psp_gp;
    t->stack = mem_alloc(t->stack_size, 1, 0);
    if (!t->stack) return ERR_NO_MEMORY;
    memset(ptr(t->stack), 0xFF, t->stack_size);
    uint32_t uid = t->uid;
    LOGD("kernel", "CreateThread %s entry=0x%08X prio=0x%X stack=0x%X@0x%08X", name.c_str(), entry, prio, stack_size, t->stack);
    g_threads[uid] = std::move(t);
    return uid;
}

static uint32_t start_thread(uint32_t uid, uint32_t arglen, uint32_t argp) {
    Thread* t = thread_by(uid);
    if (!t) return ERR_UNKNOWN_THID;
    if (t->st != Thread::Dormant) return ERR_NOT_DORMANT;
    memset(&t->ctx, 0, sizeof t->ctx);
    t->ctx.mem = g_mem;
    t->ctx.thread = t;
    uint32_t sp = t->stack + t->stack_size - 0x100;
    if (argp && arglen) {
        sp -= (arglen + 0xF) & ~0xFu;
        memmove(ptr(sp), ptr(argp), arglen);
        t->ctx.r[5] = sp;
    }
    t->ctx.r[4] = arglen;
    t->ctx.r[29] = sp - 0x40;
    t->ctx.r[28] = t->gp;
    // k0: bloque de información del hilo en el tope de la pila (como el kernel de la PSP)
    uint32_t k0 = t->stack + t->stack_size - 0x100;
    memset(ptr(k0), 0, 0x100);
    w32(k0 + 0xC0, uid); w32(k0 + 0xC8, t->stack); w32(k0 + 0xF8, 0xFFFFFFFF); w32(k0 + 0xFC, 0xFFFFFFFF);
    w32(t->stack, uid);
    t->ctx.r[26] = k0;
    t->ctx.fcr31 = 0;
    t->prio = t->init_prio;
    t->fiber = fiber_create(thread_main, t, 16u << 20);
    make_ready(t);
    LOGD("kernel", "StartThread %s", t->name.c_str());
    resched();
    return 0;
}

uint32_t create_callback(const std::string& name, uint32_t func, uint32_t arg) {
    uint32_t uid = new_uid();
    g_cbs[uid] = Callback{name, current_uid(), func, arg};
    return uid;
}

void notify_callback(uint32_t cbid, uint32_t arg) {
    auto it = g_cbs.find(cbid);
    if (it == g_cbs.end()) return;
    it->second.count++;
    it->second.notify_arg = arg;
}

// ================= Handlers HLE =================
static uint32_t timeout_arg(uint32_t p) { return p; }

static void sceKernelCreateThread(PspCtx* c) {
    RET(c, create_thread(cstr(A(c, 0), 32), A(c, 1), (int)A(c, 2), A(c, 3), A(c, 4)));
}
static void sceKernelStartThread(PspCtx* c) { RET(c, start_thread(A(c, 0), A(c, 1), A(c, 2))); }
static void sceKernelExitThread(PspCtx* c) { thread_exit(g_cur, A(c, 0), false); }
static void sceKernelExitDeleteThread(PspCtx* c) { thread_exit(g_cur, A(c, 0), true); }
static void sceKernelDeleteThread(PspCtx* c) {
    Thread* t = thread_by(A(c, 0));
    if (!t) return RET(c, ERR_UNKNOWN_THID);
    if (t->st != Thread::Dormant && t->st != Thread::Dead) return RET(c, ERR_NOT_DORMANT);
    if (t->stack) mem_free(t->stack);
    g_threads.erase(A(c, 0));
    RET(c, 0);
}
static void sceKernelTerminateDeleteThread(PspCtx* c) {
    Thread* t = thread_by(A(c, 0));
    if (!t) return RET(c, ERR_UNKNOWN_THID);
    if (t == g_cur) fatal(c, "TerminateDeleteThread sobre sí mismo");
    if (t->cancel) t->cancel();
    for (uint32_t w : t->end_waiters) wake(w, 0x800201AC);
    if (t->fiber) g_zombies.push_back(t->fiber);
    if (t->stack) mem_free(t->stack);
    g_threads.erase(A(c, 0));
    RET(c, 0);
}
static void wait_thread_end(PspCtx* c, bool cb) {
    Thread* t = thread_by(A(c, 0));
    if (!t) return RET(c, ERR_UNKNOWN_THID);
    if (t->st == Thread::Dormant || t->st == Thread::Dead) return RET(c, t->exit_status);
    uint32_t me = current_uid(), target = A(c, 0);
    t->end_waiters.push_back(me);
    RET(c, block(WaitKind::ThreadEnd, target, timeout_arg(A(c, 1)), cb, [target, me] {
        if (Thread* tt = thread_by(target)) std::erase(tt->end_waiters, me);
    }));
}
static void sceKernelWaitThreadEnd(PspCtx* c) { wait_thread_end(c, false); }
static void sceKernelWaitThreadEndCB(PspCtx* c) { wait_thread_end(c, true); }
static void sceKernelGetThreadId(PspCtx* c) { RET(c, current_uid()); }
static void sceKernelChangeThreadPriority(PspCtx* c) {
    uint32_t uid = A(c, 0) ? A(c, 0) : current_uid();
    Thread* t = thread_by(uid);
    if (!t) return RET(c, ERR_UNKNOWN_THID);
    if (A(c, 1)) t->prio = (int)A(c, 1);
    RET(c, 0);
    resched();
}
static void sceKernelGetThreadCurrentPriority(PspCtx* c) { RET(c, g_cur->prio); }
static void sceKernelChangeCurrentThreadAttr(PspCtx* c) { g_cur->attr = (g_cur->attr & ~A(c, 0)) | A(c, 1); RET(c, 0); }
static void sceKernelRotateThreadReadyQueue(PspCtx* c) {
    int prio = A(c, 0) ? (int)A(c, 0) : g_cur->prio;
    if (prio == g_cur->prio) { make_ready(g_cur); yield_to_sched(); }
    RET(c, 0);
}
static void sceKernelReferThreadStatus(PspCtx* c) {
    uint32_t uid = A(c, 0) ? A(c, 0) : current_uid();
    Thread* t = thread_by(uid);
    {   // diagnóstico: quién consulta a quién cuando se hace en bucle
        static std::unordered_map<uint32_t, uint32_t> n;
        if (g_cur && uid != g_cur->uid && ++n[uid] % 2000 == 0) {
            auto it = g_threads.find(uid);
            LOGI("kernel", "ReferThreadStatus en bucle: %s consulta %s (uid %X, estado %d) x%u, ra=0x%08X",
                 g_cur ? g_cur->name.c_str() : "?", it != g_threads.end() ? it->second->name.c_str() : "inexistente",
                 uid, it != g_threads.end() ? (int)it->second->st : -1, n[uid], c->r[31]);
        }
    }
    if (!t) return RET(c, ERR_UNKNOWN_THID);
    uint32_t p = A(c, 1);
    uint32_t size = r32(p);
    std::vector<uint8_t> info(std::max<uint32_t>(size, 4), 0);
    auto put = [&](uint32_t off, uint32_t v) { if (off + 4 <= info.size()) memcpy(&info[off], &v, 4); };
    put(0, size);
    if (info.size() >= 36) memcpy(&info[4], t->name.c_str(), std::min<size_t>(t->name.size(), 31));
    static const uint32_t stmap[] = {16, 2, 1, 4, 32}; // dormant, ready, running, waiting, killed
    put(36, t->attr); put(40, stmap[t->st]); put(44, t->entry); put(48, t->stack); put(52, t->stack_size);
    put(56, t->gp); put(60, t->init_prio); put(64, t->prio);
    // Tipo de espera de la PSP: 1 sleep, 2 delay, 3 semáforo, 4 event flag, 7 FPL, 9 fin de hilo, 13 mutex.
    // El juego lo usa para saber si un hilo está esperando en un semáforo concreto (tipo + id).
    static const uint32_t wtmap[] = {0, 2, 3, 4, 13, 7, 9, 0, 1, 0, 0}; // orden de WaitKind
    put(68, t->st == Thread::Waiting ? wtmap[(int)t->wkind] : 0);
    put(72, t->wid); put(80, t->exit_status);
    memcpy(ptr(p), info.data(), size);
    RET(c, 0);
}
static void sceKernelSuspendDispatchThread(PspCtx* c) { RET(c, g_dispatch_enabled ? 1 : 0); g_dispatch_enabled = false; }
static void sceKernelResumeDispatchThread(PspCtx* c) { g_dispatch_enabled = A(c, 0) != 0; RET(c, 0); resched(); }
static void sceKernelDelayThread(PspCtx* c) { RET(c, block_for_us(WaitKind::Delay, A(c, 0), false)); }
static void sceKernelDelayThreadCB(PspCtx* c) { RET(c, block_for_us(WaitKind::Delay, A(c, 0), true)); }

// --- semáforos ---
static void sceKernelCreateSema(PspCtx* c) {
    uint32_t uid = new_uid();
    g_semas[uid] = Sema{cstr(A(c, 0), 32), A(c, 1), (int)A(c, 2), (int)A(c, 3), {}};
    RET(c, uid);
}
static void sceKernelDeleteSema(PspCtx* c) {
    auto it = g_semas.find(A(c, 0));
    if (it == g_semas.end()) return RET(c, ERR_UNKNOWN_SEMID);
    for (auto& w : it->second.waiters) wake(w.first, ERR_WAIT_DELETE);
    g_semas.erase(it);
    RET(c, 0);
    resched();
}
static void sema_wake(Sema& s) {
    while (!s.waiters.empty() && s.count >= s.waiters.front().second) {
        auto w = s.waiters.front(); s.waiters.pop_front();
        s.count -= w.second;
        wake(w.first, 0);
    }
}
static void sceKernelSignalSema(PspCtx* c) {
    auto it = g_semas.find(A(c, 0));
    if (it == g_semas.end()) return RET(c, ERR_UNKNOWN_SEMID);
    Sema& s = it->second;
    if (s.count + (int)A(c, 1) - (int)s.waiters.size() > s.max && s.max > 0 && s.waiters.empty()) return RET(c, ERR_SEMA_OVF);
    s.count += (int)A(c, 1);
    sema_wake(s);
    RET(c, 0);
    resched();
}
static void wait_sema(PspCtx* c, bool cb) {
    uint32_t id = A(c, 0); int need = (int)A(c, 1);
    auto it = g_semas.find(id);
    if (it == g_semas.end()) return RET(c, ERR_UNKNOWN_SEMID);
    Sema& s = it->second;
    if (s.count >= need && s.waiters.empty()) { s.count -= need; return RET(c, 0); }
    uint32_t me = current_uid();
    s.waiters.push_back({me, need});
    RET(c, block(WaitKind::Sema, id, A(c, 2), cb, [id, me] {
        auto i = g_semas.find(id); if (i != g_semas.end()) std::erase_if(i->second.waiters, [me](auto& w) { return w.first == me; });
    }));
}
static void sceKernelWaitSema(PspCtx* c) { wait_sema(c, false); }
static void sceKernelWaitSemaCB(PspCtx* c) { wait_sema(c, true); }
static void sceKernelPollSema(PspCtx* c) {
    auto it = g_semas.find(A(c, 0));
    if (it == g_semas.end()) return RET(c, ERR_UNKNOWN_SEMID);
    if (it->second.count >= (int)A(c, 1)) { it->second.count -= (int)A(c, 1); return RET(c, 0); }
    RET(c, ERR_SEMA_ZERO);
}
static void sceKernelCancelSema(PspCtx* c) {
    auto it = g_semas.find(A(c, 0));
    if (it == g_semas.end()) return RET(c, ERR_UNKNOWN_SEMID);
    if (A(c, 2)) w32(A(c, 2), (uint32_t)it->second.waiters.size());
    for (auto& w : it->second.waiters) wake(w.first, 0x800201A9);
    it->second.waiters.clear();
    if ((int)A(c, 1) >= 0) it->second.count = (int)A(c, 1);
    RET(c, 0);
    resched();
}

// --- event flags ---
static bool evf_match(uint32_t bits, uint32_t pat, uint32_t mode) { return (mode & 1) ? (bits & pat) != 0 : (bits & pat) == pat; }
static void evf_consume(EventFlag& e, uint32_t pat, uint32_t mode, uint32_t out) {
    if (out) w32(out, e.bits);
    if (mode & 0x20) e.bits &= ~pat;
    if (mode & 0x10) e.bits = 0;
}
static void sceKernelCreateEventFlag(PspCtx* c) {
    uint32_t uid = new_uid();
    g_evfs[uid] = EventFlag{cstr(A(c, 0), 32), A(c, 1), A(c, 2), {}};
    RET(c, uid);
}
static void sceKernelDeleteEventFlag(PspCtx* c) {
    auto it = g_evfs.find(A(c, 0));
    if (it == g_evfs.end()) return RET(c, ERR_UNKNOWN_EVFID);
    for (auto& w : it->second.waiters) wake(w.uid, ERR_WAIT_DELETE);
    g_evfs.erase(it);
    RET(c, 0);
    resched();
}
static void sceKernelSetEventFlag(PspCtx* c) {
    auto it = g_evfs.find(A(c, 0));
    if (it == g_evfs.end()) return RET(c, ERR_UNKNOWN_EVFID);
    EventFlag& e = it->second;
    e.bits |= A(c, 1);
    for (auto w = e.waiters.begin(); w != e.waiters.end();) {
        if (evf_match(e.bits, w->bits, w->mode)) { evf_consume(e, w->bits, w->mode, w->out); wake(w->uid, 0); w = e.waiters.erase(w); }
        else ++w;
    }
    RET(c, 0);
    resched();
}
static void sceKernelClearEventFlag(PspCtx* c) {
    auto it = g_evfs.find(A(c, 0));
    if (it == g_evfs.end()) return RET(c, ERR_UNKNOWN_EVFID);
    it->second.bits &= A(c, 1);
    RET(c, 0);
}
static void sceKernelWaitEventFlag(PspCtx* c) {
    uint32_t id = A(c, 0), pat = A(c, 1), mode = A(c, 2), out = A(c, 3);
    auto it = g_evfs.find(id);
    if (it == g_evfs.end()) return RET(c, ERR_UNKNOWN_EVFID);
    EventFlag& e = it->second;
    if (evf_match(e.bits, pat, mode)) { evf_consume(e, pat, mode, out); return RET(c, 0); }
    uint32_t me = current_uid();
    e.waiters.push_back({me, pat, mode, out});
    RET(c, block(WaitKind::EventFlag, id, A(c, 4), false, [id, me] {
        auto i = g_evfs.find(id); if (i != g_evfs.end()) std::erase_if(i->second.waiters, [me](auto& w) { return w.uid == me; });
    }));
}

// --- mutex ---
static void sceKernelCreateMutex(PspCtx* c) {
    uint32_t uid = new_uid();
    Mutex m{cstr(A(c, 0), 32), A(c, 1)};
    if ((int)A(c, 2) > 0) { m.owner = current_uid(); m.count = (int)A(c, 2); }
    g_mutexes[uid] = m;
    RET(c, uid);
}
static void sceKernelDeleteMutex(PspCtx* c) {
    auto it = g_mutexes.find(A(c, 0));
    if (it == g_mutexes.end()) return RET(c, ERR_UNKNOWN_MUTEX);
    for (auto& w : it->second.waiters) wake(w.first, ERR_WAIT_DELETE);
    g_mutexes.erase(it);
    RET(c, 0);
    resched();
}
static bool mutex_try(Mutex& m, uint32_t me, int n) {
    if (m.count == 0) { m.owner = me; m.count = n; return true; }
    if (m.owner == me && (m.attr & 0x200)) { m.count += n; return true; }
    return false;
}
static void sceKernelLockMutex(PspCtx* c) {
    uint32_t id = A(c, 0); int n = (int)A(c, 1);
    auto it = g_mutexes.find(id);
    if (it == g_mutexes.end()) return RET(c, ERR_UNKNOWN_MUTEX);
    uint32_t me = current_uid();
    if (mutex_try(it->second, me, n)) return RET(c, 0);
    if (it->second.owner == me) return RET(c, 0x800201C5); // ya bloqueado, no recursivo
    it->second.waiters.push_back({me, n});
    RET(c, block(WaitKind::Mutex, id, A(c, 2), false, [id, me] {
        auto i = g_mutexes.find(id); if (i != g_mutexes.end()) std::erase_if(i->second.waiters, [me](auto& w) { return w.first == me; });
    }));
}
static void sceKernelTryLockMutex(PspCtx* c) {
    auto it = g_mutexes.find(A(c, 0));
    if (it == g_mutexes.end()) return RET(c, ERR_UNKNOWN_MUTEX);
    RET(c, mutex_try(it->second, current_uid(), (int)A(c, 1)) ? 0 : ERR_MUTEX_FAILED);
}
static void sceKernelUnlockMutex(PspCtx* c) {
    auto it = g_mutexes.find(A(c, 0));
    if (it == g_mutexes.end()) return RET(c, ERR_UNKNOWN_MUTEX);
    Mutex& m = it->second;
    if (m.owner != current_uid() || m.count <= 0) return RET(c, 0x800201C7);
    m.count -= (int)A(c, 1);
    if (m.count <= 0) {
        m.count = 0; m.owner = 0;
        if (!m.waiters.empty()) { auto w = m.waiters.front(); m.waiters.pop_front(); m.owner = w.first; m.count = w.second; wake(w.first, 0); }
    }
    RET(c, 0);
    resched();
}

// --- FPL (pool de bloques fijos) ---
static void sceKernelCreateFpl(PspCtx* c) {
    uint32_t bsize = (A(c, 3) + 3) & ~3u, n = A(c, 4);
    uint32_t base = mem_alloc(bsize * n, (A(c, 2) & 0x4000) ? 1 : 0, 0, 4);
    if (!base) return RET(c, ERR_NO_MEMORY);
    uint32_t uid = new_uid();
    g_fpls[uid] = Fpl{cstr(A(c, 0), 32), base, bsize, n, std::vector<bool>(n, false), {}};
    RET(c, uid);
}
static void sceKernelDeleteFpl(PspCtx* c) {
    auto it = g_fpls.find(A(c, 0));
    if (it == g_fpls.end()) return RET(c, 0x8002019E);
    for (auto& w : it->second.waiters) wake(w.first, ERR_WAIT_DELETE);
    mem_free(it->second.base);
    g_fpls.erase(it);
    RET(c, 0);
}
static int fpl_take(Fpl& f) { for (uint32_t i = 0; i < f.n; i++) if (!f.used[i]) { f.used[i] = true; return (int)i; } return -1; }
static void sceKernelAllocateFpl(PspCtx* c) {
    uint32_t id = A(c, 0), out = A(c, 1);
    auto it = g_fpls.find(id);
    if (it == g_fpls.end()) return RET(c, 0x8002019E);
    int i = fpl_take(it->second);
    if (i >= 0) { w32(out, it->second.base + i * it->second.bsize); return RET(c, 0); }
    uint32_t me = current_uid();
    it->second.waiters.push_back({me, out});
    RET(c, block(WaitKind::Fpl, id, A(c, 2), false, [id, me] {
        auto f = g_fpls.find(id); if (f != g_fpls.end()) std::erase_if(f->second.waiters, [me](auto& w) { return w.first == me; });
    }));
}
static void sceKernelFreeFpl(PspCtx* c) {
    auto it = g_fpls.find(A(c, 0));
    if (it == g_fpls.end()) return RET(c, 0x8002019E);
    Fpl& f = it->second;
    uint32_t i = (A(c, 1) - f.base) / f.bsize;
    if (A(c, 1) < f.base || i >= f.n) return RET(c, 0x800201A3);
    f.used[i] = false;
    if (!f.waiters.empty()) {
        auto w = f.waiters.front(); f.waiters.pop_front();
        f.used[i] = true; w32(w.second, f.base + i * f.bsize); wake(w.first, 0);
    }
    RET(c, 0);
    resched();
}

// --- callbacks ---
static void sceKernelCreateCallback(PspCtx* c) { RET(c, create_callback(cstr(A(c, 0), 32), A(c, 1), A(c, 2))); }
static void sceKernelDeleteCallback(PspCtx* c) { RET(c, g_cbs.erase(A(c, 0)) ? 0 : ERR_UNKNOWN_CBID); }
static void sceKernelNotifyCallback(PspCtx* c) { notify_callback(A(c, 0), A(c, 1)); RET(c, 0); }
static void sceKernelCheckCallback(PspCtx* c) {
    bool any = false;
    for (auto& [id, cb] : g_cbs) if (cb.thread == current_uid() && cb.count) any = true;
    run_callbacks(g_cur);
    RET(c, any ? 1 : 0);
}

// --- tiempo ---
static void sceKernelGetSystemTime(PspCtx* c) { w64(A(c, 0), now_us()); RET(c, 0); }
static void sceKernelGetSystemTimeWide(PspCtx* c) { RET64(c, now_us()); }
static void sceKernelGetSystemTimeLow(PspCtx* c) { RET(c, (uint32_t)now_us()); }
static void sceKernelUSec2SysClockWide(PspCtx* c) { RET64(c, A(c, 0)); }
static void sceKernelSysClock2USec(PspCtx* c) {
    uint64_t t = r64(A(c, 0));
    if (A(c, 1)) w32(A(c, 1), (uint32_t)(t / 1000000));
    if (A(c, 2)) w32(A(c, 2), (uint32_t)(t % 1000000));
    RET(c, 0);
}
static void sceKernelSysClock2USecWide(PspCtx* c) {
    uint64_t t = ((uint64_t)A(c, 1) << 32) | A(c, 0);
    if (A(c, 2)) w32(A(c, 2), (uint32_t)(t / 1000000));
    if (A(c, 3)) w32(A(c, 3), (uint32_t)(t % 1000000));
    RET(c, 0);
}
static void sceKernelLibcClock(PspCtx* c) { RET(c, (uint32_t)now_us()); }
static void sceKernelLibcTime(PspCtx* c) { uint32_t t = (uint32_t)time(nullptr); if (A(c, 0)) w32(A(c, 0), t); RET(c, t); }
static void sceKernelLibcGettimeofday(PspCtx* c) {
    auto us = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    if (A(c, 0)) { w32(A(c, 0), (uint32_t)(us / 1000000)); w32(A(c, 0) + 4, (uint32_t)(us % 1000000)); }
    RET(c, 0);
}

// --- interrupciones ---
static void sceKernelCpuSuspendIntr(PspCtx* c) { RET(c, 1); }
static void sceKernelCpuResumeIntr(PspCtx* c) { RET(c, 0); }
static void sceKernelIsCpuIntrEnable(PspCtx* c) { RET(c, 1); }
static void sceKernelRegisterSubIntrHandler(PspCtx* c) {
    LOGI("kernel", "RegisterSubIntrHandler int=%u sub=%u handler=0x%08X", A(c, 0), A(c, 1), A(c, 2));
    set_subintr((int)A(c, 0), (int)A(c, 1), A(c, 2), A(c, 3)); RET(c, 0);
}
static void sceKernelReleaseSubIntrHandler(PspCtx* c) { g_subintr.erase({(int)A(c, 0), (int)A(c, 1)}); RET(c, 0); }
static void sceKernelEnableSubIntr(PspCtx* c) { enable_subintr((int)A(c, 0), (int)A(c, 1), true); RET(c, 0); }

void register_handlers() {
#define R(fn) hle_register(#fn, fn)
    R(sceKernelCreateThread);     R(sceKernelStartThread);
    R(sceKernelExitThread);       R(sceKernelExitDeleteThread);
    R(sceKernelDeleteThread);     R(sceKernelTerminateDeleteThread);
    R(sceKernelWaitThreadEnd);    R(sceKernelWaitThreadEndCB);
    R(sceKernelGetThreadId);      R(sceKernelChangeThreadPriority);
    R(sceKernelGetThreadCurrentPriority); R(sceKernelChangeCurrentThreadAttr);
    R(sceKernelRotateThreadReadyQueue);   R(sceKernelReferThreadStatus);
    R(sceKernelSuspendDispatchThread);    R(sceKernelResumeDispatchThread);
    R(sceKernelDelayThread);      R(sceKernelDelayThreadCB);
    R(sceKernelCreateSema);       R(sceKernelDeleteSema);
    R(sceKernelSignalSema);       R(sceKernelWaitSema);
    R(sceKernelWaitSemaCB);       R(sceKernelPollSema);
    R(sceKernelCancelSema);
    R(sceKernelCreateEventFlag);  R(sceKernelDeleteEventFlag);
    R(sceKernelSetEventFlag);     R(sceKernelClearEventFlag);
    R(sceKernelWaitEventFlag);
    R(sceKernelCreateMutex);      R(sceKernelDeleteMutex);
    R(sceKernelLockMutex);        R(sceKernelTryLockMutex);
    R(sceKernelUnlockMutex);
    R(sceKernelCreateFpl);        R(sceKernelDeleteFpl);
    R(sceKernelAllocateFpl);      R(sceKernelFreeFpl);
    R(sceKernelCreateCallback);   R(sceKernelDeleteCallback);
    R(sceKernelNotifyCallback);   R(sceKernelCheckCallback);
    R(sceKernelGetSystemTime);    R(sceKernelGetSystemTimeWide);
    R(sceKernelGetSystemTimeLow); R(sceKernelUSec2SysClockWide);
    R(sceKernelSysClock2USec);    R(sceKernelSysClock2USecWide);
    R(sceKernelLibcClock);        R(sceKernelLibcTime);
    R(sceKernelLibcGettimeofday);
    R(sceKernelCpuSuspendIntr);   R(sceKernelCpuResumeIntr);
    R(sceKernelCpuResumeIntr);    R(sceKernelIsCpuIntrEnable);
    R(sceKernelRegisterSubIntrHandler); R(sceKernelReleaseSubIntrHandler);
    R(sceKernelEnableSubIntr);
#undef R
}

} // namespace rt::k

namespace rt {
uint64_t g_prof_idle_us = 0, g_prof_present_us = 0;
void kernel_init() {
    k::register_handlers();
    uint32_t istack = mem_alloc(0x4000, 1, 0);
    k::g_intr_ctx.mem = g_mem;
    k::g_intr_ctx.r[29] = istack + 0x4000 - 0x40;
}
uint32_t kernel_start_main(uint32_t entry, uint32_t gp, const std::string& argp) {
    (void)gp;
    uint32_t uid = k::create_thread("user_main", entry, 0x20, 0x40000, 0x80000000);
    uint32_t buf = mem_alloc((uint32_t)argp.size() + 1, 1, 0);
    memcpy(ptr(buf), argp.c_str(), argp.size() + 1);
    k::Thread* t = k::thread_by(uid);
    k::start_thread(uid, (uint32_t)argp.size() + 1, buf);
    (void)t;
    return uid;
}
[[noreturn]] void kernel_run() { k::kernel_run_impl(); }
PspCtx* current_ctx() { return k::g_cur ? &k::g_cur->ctx : nullptr; }
std::string current_thread_name() { return k::g_cur ? k::g_cur->name : (k::g_in_intr ? "<interrupción>" : "<scheduler>"); }
uint32_t display_vcount() { return k::g_vcount; }
}

namespace rt::k {
// Diagnóstico: estado de cada hilo (en qué espera y desde qué función del juego).
void dump_threads() {
    static const char* KN[] = {"-", "Delay", "Sema", "EventFlag", "Mutex", "Fpl", "ThreadEnd", "Vblank", "Sleep", "Audio", "GeSync"};
    static const char* SN[] = {"dormido", "listo", "corriendo", "esperando", "muerto"};
    for (auto& [uid, t] : g_threads) {
        std::string obj;
        if (t->st == Thread::Waiting) {
            if (t->wkind == WaitKind::Sema && g_semas.count(t->wid)) obj = g_semas[t->wid].name;
            else if (t->wkind == WaitKind::EventFlag && g_evfs.count(t->wid)) obj = g_evfs[t->wid].name + " bits=" + std::to_string(g_evfs[t->wid].bits);
            else if (t->wkind == WaitKind::Mutex && g_mutexes.count(t->wid)) obj = g_mutexes[t->wid].name;
        }
        LOGI("hilos", "%-26s prio=%02X %-9s %-9s %-20s func=0x%08X ra=0x%08X", t->name.c_str(), t->prio, SN[t->st],
             t->st == Thread::Waiting ? KN[(int)t->wkind] : "", obj.c_str(), t->ctx.cur_func, t->ctx.r[31]);
    }
}
}
