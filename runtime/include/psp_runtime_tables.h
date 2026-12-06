/* Tablas que genera psprecomp y consume el runtime. */
#pragma once
#include "psp_ctx.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*PspFunc)(PspCtx* restrict c);
typedef struct { uint32_t addr; PspFunc fn; } PspFuncEntry;
typedef struct { const char* lib; uint32_t nid; uint32_t stub; } PspImport;

extern const PspFuncEntry psp_func_table[];
extern const unsigned psp_func_count;
extern const PspImport psp_imports[];
extern const unsigned psp_import_count;
extern const uint32_t psp_entry, psp_gp, psp_image_base, psp_image_size, psp_mem_size;

#ifdef __cplusplus
}
#endif
