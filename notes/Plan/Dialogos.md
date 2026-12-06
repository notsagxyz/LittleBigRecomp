# Diálogos del sistema

En la PSP, los diálogos de `sceUtility*` (mensajes, partidas guardadas, teclado en pantalla) los dibuja el **firmware**, no el juego. Como no hay firmware, los dibuja el runtime con un **diseño y una fuente propios**. No se usa nada de la PSP ni de PPSSPP; PPSSPP solo sirvió de referencia para el protocolo (estados, opciones y botón devuelto).

## Cómo funciona
- `runtime/src/ui.cpp` / `ui.h`:
  - Arma un pase de dibujo en "modo through" sobre el framebuffer que se va a mostrar, justo antes de presentar.
  - Se ve a la resolución interna elegida y sale en las capturas.
  - El diálogo aparece en unos 8 cuadros, con el fondo oscurecido.
- **Fuente**: bitmap de 5×7 hecho a mano.
  - Cubre ASCII completo, ™ y descendentes de 9 filas para g j p q y.
  - Tiene íconos de cruz, círculo, cuadrado y triángulo.
  - El atlas se agranda 4× con Scale2x (dos pasadas) y se muestrea con filtro bilineal.
  - Los acentos (á, ü, ñ…) se aproximan a la letra base. Pendiente: dibujar los acentos de verdad.
- **Textos de botones** según el idioma que pide el juego: inglés, francés, español, alemán, italiano, neerlandés y portugués. Con V3, el juego puede mandar sus propios textos para OK y cancelar.
- **Entrada**:
  - Se detectan flancos de pulsación.
  - Se ignora lo que estaba apretado al abrir el diálogo, hasta que se suelta.
  - Izquierda/derecha eligen Sí/No.
  - Con `buttonSwap = 1`, la cruz confirma y el círculo cancela.

## MsgDialog (`hle_sys.cpp`)
- Estructura:

  | Offset | Campo |
  |---|---|
  | +0 | `size` (572 V1 / 580 V2 / 708 V3) |
  | +4 | idioma |
  | +8 | `buttonSwap` |
  | +52 | `type` (0 código de error, 1 texto) |
  | +56 | `errorNum` |
  | +60 | texto (512 bytes) |
  | +572 | opciones |
  | **+576** | `buttonPressed` |
  | +580 / +644 | textos de los botones (V3) |

- **Corrección**: antes se escribía `buttonPressed` en +0x248. El offset correcto es +0x240 (576).
- Opciones:

  | Valor | Significado |
  |---|---|
  | 0x10 | Sí/No |
  | 0x20 | OK (V3) |
  | 0x80 | sin cancelar (V3) |
  | 0x100 | "No" por defecto |

- Resultado:
  - Sí → 1, No → 2.
  - Cancelar → 3 en V3, o en V2 con Sí/No; si no, 0.
- El estado queda en VISIBLE (2) hasta que el usuario decide; antes se cerraba solo a los 2 cuadros.

## Verificado
Con `LBP_AUTOPRESS=1`, el aviso "There is not enough free space on the Memory Stick™… Retry?" (V3, Sí/No, sin cancelar) se dibuja a 3× (1440×816). Espera la pulsación y devuelve 1.

El juego vuelve a preguntar porque la autopulsación siempre elige "Sí" y el savedata todavía es un stub. Con el teclado, flecha derecha y luego Z eligen "No" y siguen sin guardar.

## Pendiente
- [ ] Diálogos visuales de Savedata (LISTLOAD/LISTSAVE/DELETE), cuando exista el savedata real.
- [ ] Teclado en pantalla (OSK), si el juego lo usa (por ejemplo, para nombrar niveles).
- [ ] Acentos dibujados en la fuente (es/fr/de/it/pt).
- [ ] Sonidos de los diálogos (opción TEXTSOUND/ERRORSOUND).
