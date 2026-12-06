---
tags: [60fps, timing]
---
# NOTES: cómo mide el tiempo el juego

Volver a [[00 Inicio]] · Plan del unlock: [[60fps]] · Imports: [[Imports]]

> Estado (2026-12-05): **análisis estático hecho sobre el ELF descifrado.** Las direcciones son de UCUS-98744. Todo lo marcado ☐ falta verificarlo en ejecución (fase 2+).

## Resumen
1. **El tick lo define un limitador de vblank en la función de flip** (`0x08A20934`). El juego exige **como mínimo 2 vblanks entre flips**, o sea 30 fps.
2. **El juego tiene un modo de delta-time variable** que convive con el de paso fijo. Hay 3 sitios que calculan `dt` así: `dt = flag ? 1/30 : min(Δms/1000, 1/15)`. Es una muy buena noticia: parte del motor ya escala por `dt`.
3. **Además hay 14 usos directos de la constante `1/30`** sin pasar por ese cálculo. Esos son los candidatos a valor fijo que hay que parchear.
4. La constante `1/60` aparece en 6 sitios: es probable que sean subpasos ya escritos para 60 Hz (física o animación) y hay que revisarlos.

## Funciones a tocar
| Dirección | Nombre inferido | Por qué | Cambio a 60 Hz | Verificado |
|---|---|---|---|---|
| `0x08A20934` | `Display_Flip(bool)` | `sceDisplaySetFrameBuf(…, NEXTFRAME)`, después `sceDisplayWaitVblankStart`, después `sceDisplayGetVcount`. Si pasó **solo 1 vblank** desde el flip anterior (`vcount - last == 1`, con `last` en `0x08BEFA90`), espera **otro vblank** (`0x08A209D8` → `0x08A20A00`) | Hook del runtime: con divisor 1 se saltea la segunda espera (`beq v0,s1` nunca se toma); con divisor 2 queda como está | ☐ |
| `0x089E9AFC` | `Game_Frame(obj)` (llamada desde `0x08804814`, el main loop) | Orden por frame: update de subsistemas, `sceKernelGetSystemTimeLow`, `/1000` → ms en float. Guarda `obj+0xEC` = último ms, `obj+0xF0` = ahora, `obj+0xF4` = **Δms**. Después `0x08A2029C`, `0x088B2B40(obj+8)` (¿update del juego?) y `Display_Flip(0)` | Nada si los consumidores escalan por Δ. Sirve como punto de medición para el harness | ☐ |
| `0x088B5FD0` | Cálculo de `dt` #1 | `lbu flag, 0x100(singleton 0x089EA310)`. Si `flag` está activo, `dt = 1/30` (`0x08BACED0`); si no, `dt = Δms/1000` (`0x08BAFC48` = 1000.0) con tope `1/15` (`0x08BAFC4C`) | Forzar la rama variable, o cambiar el `1/30` → `1/60` | ☐ |
| `0x088C51B0` | Cálculo de `dt` #2 | Mismo patrón | Igual que #1 | ☐ |
| `0x088E8EC8` | Cálculo de `dt` #3 | Mismo patrón | Igual que #1 | ☐ |
| `0x08BACED0` (`.rodata`) | `const float kFixedDt = 1/30` | La leen 17 sitios (los 3 de arriba + 14 sueltos): `0x0887C970`, `0x088FEB8C`, `0x088FEBC4`, `0x0890DC28`, `0x08A0A878`, `0x08A0AAF4`, `0x08A0BB88`, `0x08A0BF44`, `0x08A0DA28`, … (lista completa: `tools/xref.pl … 0x08BACED0`) | Revisar uno por uno. Si es integración, pasa a `1/60`. **Ojo: no hay que cambiar la constante global sin revisar**, porque algún uso puede ser duración de UI o de cutscene | ☐ |
| `0x08BBFC18` / `0x08BBFC1C` | Par `1/30`, `30.0` | `30.0` se usa en `0x08A4A530` (¿conversión segundos ↔ frames?) | Probable `60.0` | ☐ |
| `0x08BBE9A0` | `1/60` | Usos en `0x08A3A880…0x08A3A9C8` y `0x08A58C40/7C` | Revisar si es un subpaso fijo (no tocar) o si asume 2 subpasos por frame (hay que dividir) | ☐ |
| Byte `+0x100` del singleton de `0x089EA310` | Flag "paso fijo" | Elige entre `dt` fijo y variable | Encontrar quién lo escribe. Si es una opción de debug, puede ser **la llave del unlock** | ☐ |

## Otras fuentes de tiempo (según los imports)
| Import | Llamadas | Lectura |
|---|---|---|
| `sceKernelGetSystemTimeWide` | 38 | Mediciones (¿profiling, streaming, red?) |
| `sceKernelGetSystemTimeLow` | 15 | Una de ellas es el Δ del frame (arriba) |
| `sceKernelGetSystemTime` / `SysClock2USec(Wide)` | 9 / 7 | Timers (probablemente Bink y audio) |
| `sceKernelDelayThread(CB)` | 40 | Hilos de carga, audio y streaming: no se tocan |
| `sceRtc*`, `sceKernelLibc*` | 5 | Fecha y hora, partidas guardadas |
| `sceAudioOutput2OutputBlocking` ×3, `sceAudioOutputPannedBlocking` ×1, `__sceSasCore(WithMix)` | — | El audio lo marca el bloqueo del buffer: **es independiente del framerate** ✔ |
| `sceCtrlReadBufferPositive` | 1 (`0x08A9CC38`) | Un solo punto de lectura de input: buen lugar para el hook de SDL3 |

## Parches conocidos
No hay ningún parche de 60fps público para UCUS-98744 (la única cheat conocida es "Max Score"). El trabajo es propio.

## Siguientes pasos
- ☐ Encontrar quién escribe el flag `+0x100` y qué valor tiene en un nivel normal.
- ☐ Clasificar los 14 usos sueltos de `1/30` (física, animación, partículas, cámara, UI).
- ☐ Revisar contadores enteros por frame en el update (`0x088B2B40`) con el harness diferencial de [[60fps]].
