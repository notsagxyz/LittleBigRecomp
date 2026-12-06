---
tags: [plan, riesgos]
---
# Riesgos

Volver a [[Plan general]]

| # | Riesgo | Prob. | Impacto | Mitigación |
|---|---|---|---|---|
| R1 | Descifrado del EBOOT | ✅ Resuelto | — | `tools/decrypt_eboot.pl` |
| R2 | 60 fps reales en un juego de paso fijo | Alta | Alto | Harness diferencial + hooks; ver abajo |
| R3 | Funciones no descubiertas (vtables C++, switch tables) sin intérprete de respaldo | Alta al principio | Medio | Escaneo de punteros a `.text`, log de faltantes + regenerar; iterar hasta que no falte ninguna en el playthrough completo |
| R4 | VFPU: muchas instrucciones, prefijos y semántica de redondeo | Alta | Medio | Implementar contra la referencia de PPSSPP y tests por instrucción comparados contra los resultados de PPSSPP |
| R5 | GE → Vulkan es el módulo más grande (PPSSPP tiene años de casos raros) | Alta | Alto | Implementar solo los comandos que LBP usa de verdad (logueando los que aparecen), cache de pipelines y de texturas por hash |
| R6 | Hilos de la PSP: semántica de un solo núcleo y prioridades estrictas | Media | Alto | Fibras (ucontext/asm propio para arm64 y x64) con scheduler determinista; nada de hilos nativos para el código del juego |
| R7 | Tiempo de compilación del C generado (decenas de MB) | Media | Bajo | Partir en ~2k funciones por archivo, Ninja paralelo, ccache |
| R8 | Diálogos `sceUtility` (guardado, teclado en pantalla) | Media | Medio | UI nativa simple, partidas en el almacenamiento privado de la app |
| R9 | Bink depende del vblank del juego | Media | Medio | Forzar divisor 2 durante los videos |
| R10 | Distribución y legalidad | — | — | Nada del juego en el repo; el código se genera en la PC del usuario a partir de su ISO; las claves no se commitean |
| R11 | Sin toolchain instalado en esta PC | ✅ Resuelto | — | [[Toolchain]] |

## R1 Descifrado
**Resuelto el 2026-12-05 con descifrado propio (camino B).** Las claves se cargan desde `keys/psp_keys.txt`, que no se sube.

EBOOT con tag `0xD9160BF0` (juego retail, tipo 2). Hay dos caminos:
- **A. Dump desde PPSSPP (recomendado):** en PPSSPP → *Ajustes → Herramientas → Herramientas de desarrollador → "Volcar EBOOT.BIN descifrado al iniciar"*. Arrancás el juego una vez y aparece `PSP/SYSTEM/DUMP/UCUS98744.BIN` (o con un nombre parecido) en la memstick. No necesita claves en el proyecto, y el recompilador acepta ese archivo como entrada.
- **B. Descifrado propio en `psprecomp`:** KIRK cmd7 + AES-CBC con la clave del tag, usando el `prx_decrypter` de PPSSPP como referencia. Es más automático para el usuario, pero mete material de claves en la herramienta; se puede hacer que esa clave la cargue el usuario desde un archivo.

## R2 60fps reales en un juego de paso fijo
LBP está diseñado alrededor de una simulación determinista de paso fijo. Muchas cosas se cuentan en *frames*, incluidos timers definidos en los propios niveles (datos). Duplicar el tick rompe todo lo que no se escale. Es factible pero laborioso: la cantidad de sitios a parchear puede ser de **decenas a cientos**. El harness diferencial ([[60fps]]) existe para encontrarlos todos de forma sistemática y no a ojo. Va a haber diferencias de punto flotante (< 1 %) que no se pueden eliminar sin dejar de correr la física a 60.
