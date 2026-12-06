---
tags: [analisis, fase1, bloqueante]
---
# EBOOT.BIN: cabecera `~PSP`

Volver a [[00 Inicio]]

Valores leídos de la cabecera, que viene sin cifrar (los primeros 0x150 bytes):

| Campo | Offset | Valor | Lectura |
|---|---|---|---|
| Firma | 0x00 | `~PSP` | Módulo cifrado |
| Nombre del módulo | 0x0A | `LBPPSP` | — |
| Tamaño del ELF descifrado | 0x28 | 4.060.400 B (≈3,9 MB) | Código + datos |
| Tamaño del PSP | 0x2C | 4.060.736 B | — |
| Entry point | 0x30 | `0x08804114` | Dirección **fija** en RAM de usuario (0x0880_0000+) |
| Offset de `module_info` | 0x34 | `0x003A42A8` | Desde acá salen las tablas de imports y exports |
| BSS | 0x38 | 0x2CD80 B | — |
| Modo de descifrado | 0x7C | 9 | — |
| Tag | 0xD0 | `0xD9160BF0` | Tag de juego retail, "tipo 2": hace falta una clave de la tabla de juegos y KIRK cmd7 |

## Qué significa
- **Ejecutable no relocatable con base fija** (lo indica el entry point en 0x08804114). Es lo mejor que podía tocar para una recompilación estática: las direcciones de funciones y datos son constantes y se pueden resolver en tiempo de compilación.
- Unos 3,9 MB de imagen. Medido después de descifrar: **3,6 MB de `.text`, 952.638 instrucciones** (mi estimación previa se quedó corta). El C generado va a pesar decenas de MB, así que hay que partirlo en muchos archivos para compilarlo en paralelo.
- ~~Bloqueado por el cifrado~~ → **resuelto** con `tools/decrypt_eboot.pl` (ver abajo).

## Descifrado (2026-12-05) ✅
`perl tools/decrypt_eboot.pl EBOOT.BIN keys/psp_keys.txt EBOOT.elf`: implementación propia en Perl (AES-128 escrito desde cero y testeado contra FIPS-197), KIRK cmd7 + cmd1 tipo 2. El SHA1 de la cabecera coincide y el resultado es un ELF válido de 4.060.400 B. Tarda unos 11 s. Las claves están en `keys/` (en `.gitignore`).

## Estructura del ELF
- `ET_EXEC` (tipo 2), un único segmento `PT_LOAD`: vaddr `0x08804000`, filesz `0x3DE038`, memsz `0x40ADB8` (con BSS). Es **base fija**, sin relocaciones.
- `gp = 0x08BEA030`. El `module_info` está en `0x08BA72A8` (`LBPPSP`, ver 0x101).
- **Tiene tabla de secciones** (24 secciones), aunque no trae símbolos:

| Sección | Dirección | Tamaño | Uso para el recompilador |
|---|---|---|---|
| `.init` / `.fini` | `0x08804000` / `0x08BA6528` | 0x24 / 0x1C | Entradas |
| `.text` | `0x08804030` | 0x3A24F8 (**952.638 instrucciones**) | Código a traducir |
| `.sceStub.text` | `0x08BA6544` | 0xA60 | 332 stubs de import → llamadas HLE |
| `.rodata` | `0x08BA7AE0` | 0x2D2B8 | Constantes, vtables, tablas de saltos |
| `.data` | `0x08BD4DC0` | 0xA2CC | Más vtables y punteros a funciones |
| `.eh_frame` | `0x08BDF08C` | 0x1C3C | **Límites de funciones** (FDEs) → semillas para descubrirlas |
| `.ctors` / `.dtors` | `0x08BE120C` / `0x08BE1A20` | 0x814 / 0x614 | ~517 constructores estáticos de C++ |
| `.bss` | `0x08BE2040` | 0x2CD78 | — |

## Mezcla de instrucciones
| Clase | Cantidad | % |
|---|---|---|
| Enteras y otras | 822.237 | 86,3 |
| `jal` (7.639 destinos distintos) | 58.953 | 6,2 |
| VFPU ALU | 17.092 | 1,8 |
| FPU | 16.554 | 1,7 |
| `jr` (retornos y switch) | 14.217 | 1,5 |
| VFPU load/store | 13.163 | 1,4 |
| `jalr` (llamadas indirectas, vtables) | 7.212 | 0,8 |
| VFPU cop2 (`mfv/mtv/bvf`) | 3.210 | 0,3 |

**VFPU ≈ 33.500 instrucciones (3,5 %)**: es moderado; con un set acotado de instrucciones alcanza. 7.212 `jalr` confirman que es C++ con muchas vtables → [[Riesgos#R3]].

## Imports
332 funciones en 37 librerías → [[Imports]]. Datos importantes:
- **No hay `sceMpeg`/`scePsmf`**, así que Bink está compilado dentro del EBOOT ✔
- Audio: `sceAudio` (+ `Output2`, canal SRC), `sceSasCore` (27) y `sceAtrac3plus` (15). Hace falta un decodificador ATRAC3+ propio en el runtime.
- `ModuleMgrForUser` (`LoadModule`/`StartModule`) y `sceUtilityLoadModule` cargan módulos del sistema (red, NP) o el `.prx` dummy → stubs.
- 80 imports de red, PSN y DRM (P2) que quedan como stubs que devuelven "sin red".
- `scePowerSetClockFrequency350`: el juego sube la CPU a 333 MHz. En el runtime no hace nada.
