// GE (GPU de la PSP): procesamiento de display lists. Fase 2: recorre las listas, respeta el
// stall, dispara callbacks y junta estadísticas. El renderizado real (Vulkan) llega en la fase 3.
#pragma once
#include "rt.h"

namespace rt::gpu {
uint32_t enqueue(uint32_t list, uint32_t stall, int cbid, uint32_t arg, bool head);
uint32_t update_stall(int id, uint32_t stall);
uint32_t list_sync(int id, int mode);
uint32_t draw_sync(int mode);
uint32_t set_callback(uint32_t sig_fn, uint32_t sig_arg, uint32_t fin_fn, uint32_t fin_arg);
void on_flip(uint32_t fb, uint32_t width, uint32_t fmt, uint64_t n);
void dump_stats();
}
