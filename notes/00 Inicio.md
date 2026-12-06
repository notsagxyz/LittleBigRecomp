# LBP PSP → Android nativo (recompilación estática)

Juego: **LittleBigPlanet (USA)**, `UCUS-98744`. Objetivo: APK arm64 sin emulador, sin intérprete y sin JIT, con 60 ticks reales.

## Estado
- [x] Fase 1a: análisis del ISO → [[ISO]]
- [x] Fase 1b: cabecera del EBOOT → [[EBOOT]]
- [x] Fase 1c: EBOOT descifrado + 332 imports → [[Imports]]
- [x] Fase 1d: funciones de tiempo (estático) → [[NOTES]]
- [ ] Fase 2: recompilador + primer frame en PC → [[Fase 2]] (**primer frame visible** por Vulkan, ver [[Renderer]]; partidas guardadas, ver [[Savedata]]; llega a la intro)
- [ ] Fase 3: gráficos + audio completos en PC → [[Audio]] (videos Bink, efectos SAS y música ATRAC3+ con sonido)
- [ ] Fase 4: Android + controles
- [ ] Fase 5: 60fps → [[60fps]]
- [ ] Fase 6: optimización y pulido

## Documentos
- [[Plan general]]: arquitectura y fases
- [[Lenguajes]]: C / C++ / Rust, qué va en cada uno y por qué
- [[Riesgos]]
- [[Toolchain]]: qué está instalado y por qué
- [[60fps]]: método y verificación
- [[Renderer]]: GE en Vulkan, resolución interna configurable, teclas
- [[Dialogos]]: diálogos del sistema dibujados por el runtime (fuente y diseño propios)
- [[Savedata]]: partidas guardadas en la carpeta del Memory Stick, truncado a la PSP
- [[Audio]]: salida por SDL3 (Oboe en Android), sintetizador SAS, videos Bink, música ATRAC3+ con FFmpeg
- [[Controles]]: mandos SDL3 con hotplug, GameSir X5 Lite, remapeo (F5 o Home), teclado
- [[NOTES]]: funciones de tiempo que hay que tocar

## Reglas del repo
- Ningún archivo del juego, ni nada generado a partir de él, entra al repo (ver `.gitignore`).
- PPSSPP se usa solo como **referencia de lectura**; no se copia su código.

## Herramientas (`tools/`, Perl, sin dependencias)
| Script | Qué hace |
|---|---|
| `isols.pl` | Lista o extrae archivos del ISO9660 |
| `decrypt_eboot.pl` + `aes.pm` | EBOOT `~PSP` → ELF (`test_aes.pl` verifica el AES) |
| `elfinfo.pl` | Segmentos, secciones, `module_info`, imports con nombre |
| `scan.pl` | Mezcla de instrucciones, llamadores de imports, constantes de tiempo |
| `dis.pl` | Desensamblador mínimo MIPS/Allegrex para un rango |
| `xref.pl` | Referencias a datos (`lui`+imm) y llamadores de una función |
