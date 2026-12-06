---
tags: [plan]
---
# Plan general

Volver a [[00 Inicio]] · Riesgos: [[Riesgos]] · Lenguajes: [[Lenguajes]] · 60fps: [[60fps]]

## Arquitectura
```
 PC del usuario (una vez)                         App Android (arm64)
 ┌───────────────────────────┐                    ┌──────────────────────────────────┐
 │ ISO propio ─► extractor    │                    │ 1er arranque: elegir ISO (SAF)    │
 │ EBOOT cifrado ─► ELF       │                    │ runtime (C++)                     │
 │ ELF ─► psprecomp (Rust) ─► │── C generado ─►    │  ├ memoria PSP (64 MB reservados) │
 │        funcs_*.c + tablas  │   NDK/clang        │  ├ scheduler de hilos PSP (fibras)│
 └───────────────────────────┘                    │  ├ HLE: sceIo/Display/Ctrl/...    │
                                                  │  ├ GE → Vulkan                    │
                                                  │  ├ sceAudio/SAS/Atrac → Oboe      │
                                                  │  └ SDL3: gamepad + touch          │
                                                  └──────────────────────────────────┘
```
- **Nada del juego va en el repo.** El código se genera en la PC del usuario a partir de *su* ISO y queda solo en *su* APK (uso personal, sin distribuir). Los assets (`.arc`, `.bik`) se leen en tiempo de ejecución desde el ISO que elige el usuario.
- **Sin intérprete ni JIT:** si el código recompilado salta a una dirección que no se descubrió, el runtime corta con un log (`missing function 0x088xxxxx`). Esa dirección se agrega a la config y se regenera.

### Recompilador (`psprecomp`)
- Entrada: el ELF descifrado. Salida: una función C por cada función MIPS (`void f_08812340(Ctx* c)`), en archivos de unas 2.000 funciones cada uno.
- Modelo: registros GPR/FPR/VFPU en un `Ctx` y la memoria como `base + (addr & 0x3FFFFFFF)`. Las ramas *delay slot* y *likely* se aplanan, y `jal` se vuelve una llamada C directa.
- Descubrimiento de funciones: destinos de `jal`, entry, exports, punteros a `.text` hallados en `.data`/`.rodata` (vtables de C++) y tablas de `jr` (switch).
- Llamadas indirectas (`jalr`): lookup en una tabla ordenada de direcciones → puntero a función C (búsqueda binaria, con caché).
- Syscalls / stubs de import → `hle_dispatch(NID)`, resuelto en tiempo de compilación como llamada directa a la función del runtime.
- Allegrex: `ext/ins/seb/seh/wsbh/bitrev/clz/clo/min/max/madd/msub` y **VFPU** (vectores 4×, matrices, prefijos, `vrot`, `vsin`…), traducida a NEON/escalar.
- Hooks: una config TOML por dirección permite reemplazar o envolver funciones. Así se aplican los parches de [[60fps]] sin tocar el C generado.

### Runtime
| Módulo | Qué emula | Referencia (solo lectura) |
|---|---|---|
| Kernel | Hilos (fibras con prioridad, semántica de un solo núcleo), semáforos, event flags, mutex, callbacks, alarmas, VPL/FPL | PPSSPP `Core/HLE/sceKernel*` |
| IO | `disc0:` sobre ISO9660 (lector propio), `ms0:` para partidas guardadas | `sceIo`, `ISOFileSystem` |
| Display | Framebuffer, vblank a 59,94 Hz, flip | `sceDisplay` |
| GE | Parsear display lists (cmds 0x00–0xFF), estados → pipelines Vulkan cacheados, texturas (swizzle, CLUT, DXT), transform 3D/through, skinning, morph, splines/beziers si los usa | `GPU/GPUCommon`, `GPU/Vulkan` |
| Audio | `sceAudio` (canales PCM), `sceSasCore` (sintetizador ADPCM/VAG), `sceAtrac3plus` si aparece en los imports | `sceSas`, `sceAtrac` |
| Input | `sceCtrl` desde SDL3 + touch | `sceCtrl` |
| Utility | Diálogos de guardado / OSK / mensajes → UI nativa simple | `sceUtility` |
| Power/RTC/etc. | Stubs | — |

## Fases (en el orden que pediste)
| # | Entregable | Criterio de "terminado" |
|---|---|---|
| **1** | Análisis + este plan | ✅ ISO analizado · ⏳ lista real de NIDs (falta descifrar) |
| **2** | `psprecomp` + runtime mínimo en PC (Windows, SDL3 + Vulkan) | El juego arranca, sus hilos corren y el **primer frame del GE** aparece en pantalla (logo) |
| **3** | GE completo + audio completo en PC | Menú, niveles y cutscenes Bink con sonido; comparación contra capturas de PPSSPP |
| **4** | Build Android (Gradle + CMake + NDK) | APK arm64, selector de ISO, X5 Lite con hotplug, remapeo, touch |
| **5** | Unlock de 60fps | [[60fps]] + harness de verificación 30 vs 60 + opción para volver a 30 |
| **6** | Optimización y pulido | 60 fps estables en un SoC de gama media (Snapdragon 7-series), sin stutter por compilación de pipelines |

### Controles (fase 4)
- SDL3 `SDL_EVENT_GAMEPAD_ADDED/REMOVED`: el hotplug funciona con el juego abierto. El GameSir X5 Lite por USB-C es un HID estándar y SDL lo mapea con su base de mapeos, igual que hace PPSSPP con `InputDevice`.
- Asignación por defecto: A→✕, B→○, X→□, Y→△, LB/RB→L/R, stick izq.→analógico, D-pad→cruceta, Start/Select.
- Pantalla de remapeo que guarda en JSON. Controles táctiles de respaldo (overlay Vulkan) que se ocultan solos al conectar un mando.

## Toolchain
Instalado y verificado → [[Toolchain]]. El NDK se instala en la fase 4.
