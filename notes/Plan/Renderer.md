# Renderer de la GE (Vulkan + SDL3)

Estado: **primer frame visible**. La pantalla "Important Information" del juego se dibuja por GPU, con texto, degradados y transparencias correctos. Ver [[Fase 2]].

## Arquitectura
- **Frontend en CPU** (`runtime/src/ge_state.cpp`). Hace todo lo que depende de la PSP:
  - registros de la GE y matrices (float24);
  - decodificación de vértices: índices, morph y skinning de hasta 8 huesos;
  - transformación a coordenadas de recorte e iluminación por vértice (4 luces);
  - generación de UV (matriz, proyección y entorno) y niebla;
  - armado de primitivas: tiras, abanicos, rectángulos, descarte de caras y sombreado plano;
  - texturas: 5650/5551/4444/8888, CLUT de 4/8/16/32 bits, swizzle y DXT1/3/5;
  - transferencias de bloque.
- **Backend en Vulkan** (`runtime/src/vk_backend.cpp`). Solo rasteriza, mezcla y presenta. Es el mismo código para PC y Android (Vulkan 1.1).
  - Un destino de render por cada dirección de framebuffer.
  - Pipelines cacheados por estado.
  - El combinador de textura, alpha test, color test y niebla van en el shader (`runtime/shaders/ge.frag`).
- **Presentación**: se usa el destino renderizado si se dibujó hace poco. Si no, se usa la VRAM (lo que escribió la CPU: videos y pantallas de carga).

## Resolución interna (opción del usuario)
- Va de 1× (480×272 nativa) a 8× (3840×2176). Cada destino mide (stride × 512) × escala.
- Se cambia **en caliente**:

  | Tecla | Acción |
  |---|---|
  | F1 / F2 | bajar / subir la resolución interna |
  | F3 | filtro al escalar a la ventana |
  | F4 | vsync |
  | F11 | pantalla completa |
  | F12 | captura PNG a resolución interna |

- También por línea de comandos: `--scale N`.
- Se guarda sola en `lbp.ini`, junto al ejecutable: `render_scale`, `vsync`, `linear_present`, `keep_aspect`, `fullscreen`.
- La escala se limita por `maxImageDimension2D` del dispositivo. En Android conviene 2× por memoria: a 8× cada destino ocupa unos 128 MB entre color y profundidad.
- Verificado: el cambio de 2× a 3× durante la partida recrea los destinos sin cortes (capturas de 960×544 → 1440×816).

## Teclado (los controles completos están en [[Controles]])
| Tecla | Botón |
|---|---|
| Flechas | cruceta |
| Z | cruz |
| X | círculo |
| A | cuadrado |
| S | triángulo |
| Q / W | L / R |
| Enter | START |
| Backspace | SELECT |

## Diagnóstico
| Opción | Qué hace |
|---|---|
| `LBP_VK_VALIDATION=1` | capa de validación de Khronos; los mensajes van al log |
| `LBP_DUMP_FRAMES=1` | capturas PNG en `frames/` (cuadros 1–3 y cada 60); `tools/run.sh` la activa |
| `LBP_GE_OFF=1` | recorre las listas sin dibujar, para medir el costo del renderer |
| `--headless` | sin ventana (capturas desde la VRAM) |

## Pendiente
- [ ] Destino de render usado como textura: hoy se lee la VRAM, que queda vieja.
- [ ] Copia del destino a la VRAM cuando la CPU lee el framebuffer.
- [ ] Stencil (alfa del framebuffer), operaciones lógicas, factores de mezcla DOUBLE exactos y curvas Bézier/spline.
- [ ] Línea fina horizontal en el horizonte de la pantalla de inicio: probablemente el filtrado lineal con REPEAT toma el borde opuesto de la textura.
- [x] Diálogos del sistema: ver [[Dialogos]].
- [ ] Hash de texturas por dibujo: hay que cachearlo por cuadro cuando haya escenas pesadas.
- [ ] **Glitches dentro de los niveles** (reportado el 2026-12-06 tras jugar): objetos rotos o fuera de lugar. Probables sospechosos: el destino de render como textura, el skinning/morph de vértices, la precisión de las coordenadas (through mode y offset) y las curvas Bézier/spline sin implementar. Hace falta comparar capturas cuadro a cuadro.
  - [x] **Stencil** (2026-12-06): LBP marca cada superficie con un número de stencil (func ALWAYS, ref N, REPLACE) y dibuja las pegatinas (sol, manchas, espirales, flechas de tiza) con EQUAL N y sin test de profundidad. Sin stencil se pintaban encima de todo, también de Sackboy, su cierre y su sombra. Ahora la GE usa el stencil de Vulkan: test, operaciones, ref y máscaras (escritura = máscara de alfa invertida), y el modo clear con el bit de alfa borra el stencil al alfa del color. Pendiente: en la PSP el stencil es el alfa del framebuffer, así que dibujos con stencil apagado que escriben alfa no lo actualizan todavía.
  - [x] **Direcciones de vértices de la GE** (2026-12-06): VADDR/IADDR se resuelven al ejecutarse (con BASE y el offset de ORIGIN de ese momento) y cada PRIM deja la dirección apuntando después de lo que leyó; el PRIM siguiente sin VADDR continúa ahí. Antes se recalculaba en cada PRIM desde el registro, así que se repetían los mismos vértices (el juego hace ~3 M de PRIM contra ~1,4 M de VADDR y usa ORIGIN cientos de miles de veces). Arregló el portal de entrada (salía cortado por la mitad) y los bichitos negros del piso (salían como puntos claros). Hay que verificar con el usuario los palos de los carteles y el efecto de vapor de las nubes.
  - [x] Iluminación sin color de vértice: la GE usa el color de material ambiente como "color de vértice" también para las actualizaciones de material.
  - [ ] A los carteles con flechas les faltan los palos.
  - [x] Nubes (2026-12-06, confirmado por el usuario): resuelto con render a textura (ver abajo). Al desaparecer deberían deshacerse en vapor; antes se iban de golpe. Las secuencias F10 del usuario están en `build/pc/user_f10_nubes`: las bolitas de la nube de pensamiento desaparecen de un cuadro al otro (p. ej. trazados 036 → 038), sin partículas ni transición.
  - Herramienta: **F9 o F12** (o `LBP_GE_TRACE=N`); **F10** traza 45 cuadros seguidos (animaciones).  guarda `ge_trace_NNN.txt` con el estado de cada dibujo del cuadro, `ge_trace_NNN.png` con la captura y las texturas usadas en `ge_trace_NNN/`.

## Rendimiento
La pantalla de inicio corre a unos 26 fps, igual con la GE apagada (`LBP_GE_OFF`) y sin ventana: el renderer no es el cuello de botella. La causa está en el runtime o en la carga en segundo plano del juego, y queda para la fase 5 ([[60fps]]).

## Render a textura (vapor de las nubes)
- El efecto de vapor al desaparecer las nubes es una simulación en texturas: el juego dibuja la nube en destinos fuera de pantalla (fb 0x04198200/0x04198600, 0x04158xxx), los deforma con una malla (n672) en ping-pong (0x04198000/0x04198400) y los compone sobre la pantalla con mezcla aditiva.
- Antes las texturas se leían siempre de la RAM emulada, donde la GPU nunca escribe: salían vacías y la nube "desaparecía de golpe".
- Ahora `ge_state.cpp` registra cada destino dibujado (`g_rts`: stride, formato, cuadro, hash de la VRAM). Si una textura apunta a uno con el mismo formato, el `Draw` lleva `rt_fb/rt_w/rt_h` y el backend (`rt_texture()` en `vk_backend.cpp`) copia esa región de la imagen de la GPU y la muestrea.
- Si la CPU escribe en esa VRAM después, el hash cambia y vuelve a usarse la RAM.

## Calidad de texturas (2026-12-06)
- `tex_scale` (lbp.ini, **F8** cicla 1→2→3→4; PC 4 por defecto, Android 2): las texturas se agrandan al subirlas con un **bicúbico Catmull-Rom** (`runtime/src/tex_scale.cpp`) en alfa premultiplicado y con anti-ringing (cada valor limitado a los 2×2 texeles vecinos del original).
- **Máscaras** (fuentes de letras, íconos de un solo color; ≥30 % transparente y todo lo visible del mismo color): el alfa escalado se afila con una curva centrada en 0.5, así los bordes de las letras quedan como de fuente vectorial sin cambiar el grosor.
- No se escalan las texturas que cambian seguido (`version > 6`: videos, dibujos dinámicos) ni las de más de 256×256.
- `tex_mips` (mipmaps por blits) + `aniso` (filtro anisotrópico, hasta 8): las texturas grandes no parpadean de lejos.
- La fuente del juego es un atlas CLUT4 de 256×256 con letras de ~16 px. Para los textos ayuda más que nada subir `render_scale` (F2) a la resolución de la pantalla: con 1080p, 4×.
- El trazado (F9/F12) guarda además la versión escalada de cada textura (`..._x4.png`) para comparar.
- Opción futura: **Real-ESRGAN** (ncnn-vulkan, BSD-3; es lo que usa Upscayl) en segundo plano con caché en disco por hash.
