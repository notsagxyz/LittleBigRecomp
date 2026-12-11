/* Tablas que genera psprecomp y consume el runtime. */
#pragma once
#include "psp_ctx.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*PspFunc)(PspCtx* restrict c);
typedef struct { uint32_t addr; PspFunc fn; } PspFuncEntry;
typedef struct { const char* lib; uint32_t nid; uint32_t stub; } PspImport;

#if defined(PSP_GAME_DYNAMIC) && !defined(PSP_GAME_TABLES_DEFINE)
/* Android: el código del juego no va en el APK; el teléfono lo compila desde el ISO del usuario en
 * una biblioteca aparte (libgame.so) que el runtime carga con dlopen. Estas tablas apuntan a las suyas. */
extern const PspFuncEntry* psp_func_table_p;
extern const unsigned* psp_func_count_p;
extern const PspImport* psp_imports_p;
extern const unsigned* psp_import_count_p;
extern const uint32_t *psp_entry_p, *psp_gp_p, *psp_image_base_p, *psp_image_size_p, *psp_mem_size_p;
#define psp_func_table psp_func_table_p
#define psp_func_count (*psp_func_count_p)
#define psp_imports psp_imports_p
#define psp_import_count (*psp_import_count_p)
#define psp_entry (*psp_entry_p)
#define psp_gp (*psp_gp_p)
#define psp_image_base (*psp_image_base_p)
#define psp_image_size (*psp_image_size_p)
#define psp_mem_size (*psp_mem_size_p)
#else
extern const PspFuncEntry psp_func_table[];
extern const unsigned psp_func_count;
extern const PspImport psp_imports[];
extern const unsigned psp_import_count;
extern const uint32_t psp_entry, psp_gp, psp_image_base, psp_image_size, psp_mem_size;
#endif

#ifdef __cplusplus
}
#endif
