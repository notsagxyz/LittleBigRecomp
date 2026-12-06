# Fase 2: recompilador + runtime en PC

Estado: **el juego recompilado arranca y corre su bucle principal en PC** a 30 fps nativos. Hay 10 hilos, I/O del disco (FIOS), audio con temporización real y diálogos del sistema. Ya se ve el primer frame: la GE se dibuja con Vulkan en una ventana SDL3, con resolución interna configurable de 1× a 8× (ver [[Renderer]]).

## Cómo correrlo
```
psprecomp/target/release/psprecomp.exe <EBOOT.elf> generated
tools/run.sh [segundos] [info|debug|trace]      # compila y ejecuta; deja build/pc/out.txt y runtime.log
LBP_AUTOPRESS=1 tools/run.sh 40                 # pulsa START/CRUZ cada 3 s; capturas en build/pc/frames/
```

## Recompilador (psprecomp, Rust)
- 14 078 funciones, 235 tablas de saltos (2 con la cota en la rama de entrada), 0 ramas fuera de función sin resolver.
- **VFPU completo** (`src/vfpu.rs`): se traducen 38 464 instrucciones a C nativo por carril. Los prefijos `vpfxs/t/d` se resuelven al recompilar (1 994). No queda ninguna instrucción sin implementar y ningún prefijo cruza una etiqueta.
- Saltos de cola a funciones del sistema (`j stub`) → `hle_call` + `return` (80 casos).
- Detector de tablas de saltos:
  - ventana de 48 instrucciones;
  - `addiu` a otro registro después de `lui`;
  - cota tomada del `sltiu` sobre el registro índice.
- **Puntos de preempción** en saltos hacia atrás: `PREEMPT_CHECK`, 24 800 sitios. Cuestan una carga y una rama mientras no haya nada pendiente.
- **Funciones reemplazadas** (`psprecomp/overrides.txt` → `runtime/src/overrides.cpp`) para el ensamblador escrito a mano que no se puede seguir estáticamente:
  - `0x08AF3740`: transformación MD5 de FIOS (con autoprueba al arrancar).

## Runtime (C++)
Errores arreglados en esta etapa:
- `k0` del hilo: es el registro 26, no el 27. Además el bloque de información del hilo va en el tope de la pila.
- GE `BASE`: se guarda el valor crudo; antes se desplazaba dos veces.
- Ruta especial del disco `disc0:/sce_lbnXXXX_sizeYYYY`: es la lectura cruda por sectores que usa FIOS.
- Audio: las salidas devuelven las muestras aceptadas y la cola admite un buffer pendiente. Antes la librería SCREAM se quejaba en cada frame.
- `devctl` del Memory Stick:
  - los callbacks de inserción y de estado FAT se notifican al registrarse;
  - la estructura de espacio libre tiene los campos en el orden correcto.
- Preempción: un temporizador del host de 1 kHz levanta una bandera. Al verla, `poll()` atiende la vblank y los hilos de mayor prioridad cuyo plazo venció.
  - Sin esto, la espera activa `while (job_pending())` en `0x088C028C` colgaba el juego.

Diagnóstico agregado:
- Al fallar, se informa la función generada exacta que falló (de la dirección del host a la función PSP).
- Cada 600 flips se vuelca el estado de los hilos y las llamadas al sistema más frecuentes.
- Perro guardián: después de 3 s sin llamadas al sistema, muestrea dónde gira el código.

## Dónde está ahora
El juego llega a la comprobación del Memory Stick. Pide:
- `LIST` (modo 11)
- `DELETEDATA` (21) de INSTALL/PROFILE
- `GETSIZE` (22)

Como `sceUtilitySavedata` todavía es un stub, muestra "No Memory Stick detected".

## Siguiente
1. ~~`sceUtilitySavedata` real~~: hecho, ver [[Savedata]]. El juego pasa la comprobación del Memory Stick y llega a la intro.
2. ~~Renderer de la GE~~: hecho, ver [[Renderer]].
3. ~~Controles reales (SDL3, GameSir X5 Lite)~~: hecho, ver [[Controles]].
4. ~~Diálogos del sistema~~: MsgDialog dibujado y con entrada real, ver [[Dialogos]].

## Carga infinita al terminar el tutorial (2026-12-06)
Al terminar el tutorial quedaba la pantalla de carga para siempre. `user_main` consultaba en bucle con `sceKernelReferThreadStatus` si otro hilo estaba **esperando en un semáforo concreto**: estado 4 (WAIT), tipo de espera 3 (semáforo) e id del semáforo. El runtime devolvía siempre tipo 1 (sleep), así que la condición nunca se cumplía. Ahora el tipo de espera sale del `WaitKind` real (1 sleep, 2 delay, 3 semáforo, 4 event flag, 7 FPL, 9 fin de hilo, 13 mutex), y los hilos borrados devuelven "hilo desconocido" como en la PSP. Hay un diagnóstico que avisa si un hilo consulta a otro en bucle (`ReferThreadStatus en bucle`). Falta confirmarlo jugando el tutorial completo.

## Funciones que solo se alcanzan por puntero (2026-12-06)
Al pasar del tutorial al siguiente nivel el juego se cerró con `jalr ... a 0x089AE07C: no es una función conocida`. Era una función normal (con prólogo, justo después del `jr ra` de la anterior) a la que solo se llega por un puntero armado en tiempo de ejecución, así que el análisis no la había encontrado. psprecomp ahora agrega dos tipos de semillas débiles:
- **prólogo tras `jr ra`**: `addiu sp, sp, -N` justo después de `jr ra` + delay slot (739 funciones nuevas);
- **código sin ramas tras `jr ra`**: código después de `jr ra` + delay slot al que no llega ninguna rama ni salto directo; solo puede entrarse por puntero (175 funciones hoja más).

Como el resto de las semillas débiles, la fusión las descarta si una rama condicional demuestra que están dentro de otra función (no se descartó ninguna nueva). Unas 500 "entradas secundarias" pasaron a ser funciones propias, y el C generado bajó de 45 a 40 MB porque ya no se duplica código. Revisé los prólogos que no son inicio de función: son ajustes de pila en medio de funciones, no funciones perdidas. Si igual apareciera otra, el error indica la dirección exacta.
