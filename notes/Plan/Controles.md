# Controles

Volver a [[00 Inicio]] · [[Plan general]]

Código en `runtime/src/input.cpp`, con SDL3 Gamepad. **Es el mismo en PC y en Android**: SDL3 también maneja los mandos en Android.

## Qué hace
- **Mandos por posición**, no por la letra impresa: abajo = ✕, derecha = ○, izquierda = □, arriba = △. Así funciona igual con mandos de distinto diseño (Xbox, GameSir, Nintendo).
- **Asignación por defecto**:

  | Mando | PSP |
  |---|---|
  | LB o gatillo izquierdo | L |
  | RB o gatillo derecho | R |
  | Start | START |
  | Back / Select | SELECT |
  | Cruceta | cruceta |
  | Stick izquierdo | analógico |

- **Teclado de PC** (pensado para jugar):

  | Tecla | PSP |
  |---|---|
  | **WASD** | stick analógico (diagonales normalizadas) |
  | Flechas | cruceta |
  | K o Espacio | ✕ (saltar) |
  | L | ○ |
  | J | □ |
  | I | △ |
  | Q / E | L / R (E agarra) |
  | Enter | START |
  | Retroceso o Shift derecho | SELECT |

  Herramientas del runtime:

  | Tecla | Qué hace |
  |---|---|
  | **Tab** (mantener) | avance rápido |
  | **Esc** | saltar el video en reproducción |
  | F5 | remapeo |
  | F1/F2 | resolución |
  | F3 | filtro |
  | F4 | vsync |
  | F11 | pantalla completa |
  | F12 | captura |

- Se suman el teclado y **todos** los mandos conectados.
- **Hotplug**: `SDL_EVENT_GAMEPAD_ADDED` y `SDL_EVENT_GAMEPAD_REMOVED` con el juego corriendo, más un aviso en pantalla ("GameSir X5 Lite conectado", "Mando desconectado"). Los eventos llegan aunque la ventana no tenga el foco.
- **GameSir X5 Lite**: se reconoce por el VID USB de GameSir (**0x3537**) o por "gamesir" en el nombre. Usa la asignación por defecto, porque tiene la distribución de Xbox; el perfil existe para poder darle valores propios si hiciera falta.
  - En el registro queda el nombre, el VID y el PID de cada mando que se conecta. Si el X5 Lite real no se reconoce (por ejemplo, porque en modo Xbox aparece con el VID de Microsoft), el registro dice qué agregar.
- **Analógico**:
  - zona muerta **radial** (`pad_deadzone`, 20 % por defecto) con reescalado, así que fuera de la zona muerta el recorrido es completo;
  - `pad_stick=right` toma el stick derecho.

## Remapeo
- **F5**, o el botón **Home/Guide** del mando, abre el asistente. Pide uno por uno los 12 botones de la PSP:
  - se responde pulsando un botón del mando, un gatillo, un eje o una tecla;
  - F5 o Home deja el botón como estaba;
  - Esc cancela todo y restaura la asignación anterior;
  - sin respuesta en 10 s, pasa al siguiente.
- Al asignar se quita esa entrada de los demás botones, así que no quedan duplicados.
- Mientras el asistente está abierto, el juego no recibe nada.
- Se guarda en `lbp.ini` con nombres legibles, editable a mano:

  ```
  pad_cross=a
  pad_l=leftshoulder,lefttrigger+
  key_cross=Z
  ```

  El juego también lee las claves de controles del `lbp.ini` de antes.
- El plan original decía JSON; se usó `lbp.ini` para tener un solo archivo de opciones.

## Verificación sin hardware
`lbp_runtime --input-selftest` crea un **mando virtual de SDL con el VID de GameSir** y comprueba 13 cosas:
- hotplug al conectar y al desconectar;
- detección como X5 Lite;
- ✕ y ○;
- gatillo → L;
- cruceta;
- stick con zona muerta;
- remapeo sin duplicados;
- guardar y volver a leer `lbp.ini`.

Pasan todas. En el juego, `LBP_TEST_REMAP=1` abre el asistente al arrancar, para ver el panel en las capturas.

## Pendiente
- [ ] Probarlo con el **GameSir X5 Lite real** y anotar su nombre, VID y PID.
- [ ] Controles táctiles de respaldo en Android (overlay), que se ocultan al conectar un mando. Fase 4.
- [ ] Opción de usar el stick también como cruceta, si algún menú la pide.
- [ ] Vibración: la PSP no tiene, así que no hace falta.

## Avance rápido (Tab)
- Mientras se mantiene Tab, el **reloj virtual** (`now_us()` en `core.cpp`) avanza `turbo_speed` veces más rápido (4 por defecto, de 2 a 16 en `lbp.ini`). Todo el tiempo del juego sale de ese reloj, así que se acelera todo junto.
- El planificador divide sus esperas por la velocidad.
- Se presenta como mucho un cuadro cada 16 ms reales, porque con vsync presentar todos frenaría el avance.
- El audio se descarta; el ritmo lo marca el reloj.
- **Límite real: el procesador.** Medido en esta PC, x4 pedido da ~x1,85 (el juego queda limitado por la CPU a ~45 fps reales).
- `LBP_SPEED=N` fija la velocidad desde el arranque, para pruebas.

## Saltar video (Esc)
- **El juego deja saltear con START o ✕ solo los videos ya vistos.** Las pulsaciones automáticas durante la intro no la cortaron. El perfil todavía no tenía progreso guardado, así que para el juego era "la primera vez". Coincide con lo que recordás del celular: con progreso guardado se podía saltear. **Corrección (2026-12-06):** según la prueba del usuario, **L** saltea la intro aunque no haya progreso guardado (con el mapeo por defecto, Q en el teclado o LB en el mando).
- **Salto propio del runtime**: los videos son Bink y su estado vive en la RAM con la forma `{ancho, alto, cuadros, cuadro actual, último cuadro, velocidad, divisor}`.
  - Ejemplo real: 480×272, 364 cuadros, 2997 / 100 = 29,97 fps.
  - Esc busca esa forma exacta y lleva el cuadro actual al final, así que el reproductor termina como en un final normal.
  - **Verificado**: la intro terminó 0,08 s después y el juego pasó solo al video siguiente. Está en `video_skip.cpp`.
- **Intentos descartados**: hacer fallar las lecturas del `.bik` (con error o con fin de archivo). El reproductor del juego lo toma como falla, reabre el archivo y lo vuelve a empezar.
- `LBP_SKIP_VIDEO_AT=N` salta a los N segundos, para pruebas.
