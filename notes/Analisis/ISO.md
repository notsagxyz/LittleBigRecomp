---
tags: [analisis, fase1]
---
# Contenido del ISO (UCUS-98744)

Volver a [[00 Inicio]]

Leído con un lector ISO9660 propio (Perl). No se copia ningún archivo del juego al repo.

| Archivo | Tamaño | Qué es | Impacto en el port |
|---|---|---|---|
| `PSP_GAME/SYSDIR/EBOOT.BIN` | 4.060.736 B | Ejecutable **cifrado** (`~PSP`) | Hay que descifrarlo antes de recompilar → [[EBOOT]] |
| `PSP_GAME/SYSDIR/BOOT.BIN` | 4.060.400 B | **Todo en ceros** (placeholder) | No sirve como atajo |
| `PSP_GAME/USRDIR/lbp_archive.arc` | 202 MB | Archivo propietario con niveles, texturas, sonido | No hace falta entenderlo: el código recompilado lo lee solo vía `sceIo*` |
| `PSP_GAME/USRDIR/archives/gui.arc` | 4,3 MB | Recursos de interfaz | Igual que arriba |
| `PSP_GAME/USRDIR/movies/*.bik` | 93 archivos, 1,17 GB | Videos **Bink** (83 % del disco) | Bink para PSP es una librería que viene *dentro* del EBOOT, así que se recompila junto con el resto (falta confirmarlo después de descifrar) |
| `USRDIR/modules/prx/pspnet_ap_dialog_dummy.prx` | 1,9 KB | Módulo dummy de red | Se reemplaza con un stub |
| `SYSDIR/UPDATE/*` | 23 MB | Actualización de firmware de la PSP | Se ignora |
| `ICON0/PIC0/PIC1/ICON1.PMF` | — | Arte del menú XMB | Opcional (ícono del launcher, pero no va en el repo) |

`UMD_DATA.BIN`: `UCUS-98744|A822B6CF39530DBE|0001|G`

## Consecuencias
- Casi todo el disco son videos y dos `.arc`. El runtime tiene que **montar el ISO del usuario** y darle acceso de solo lectura por `disc0:/PSP_GAME/USRDIR/...`.
- Los `.bik` se reproducen con el decodificador que trae el propio juego, así que **no hace falta FFmpeg**. Su velocidad depende de cómo el juego sincroniza los frames de video → ver [[60fps]].
