---
tags: [plan, 60fps]
---
# Plan del unlock a 60 ticks reales

Volver a [[Plan general]] · Hallazgos: [[NOTES]]

## Principio
Cada sistema que avanza "por tick" pasa a avanzar **la mitad** (o escala por `dt`), y el loop principal espera **1 vblank** en vez de 2. Nada de interpolación: la simulación corre 60 veces por segundo.

## Pasos
1. **Encontrar el tick** (la espera de vblank o el flip). Es un hook en el runtime: `frame_divisor = 1 | 2` según la opción 60/30.
2. **Inventario de estado dependiente del tick:** después de descifrar, armo un *harness diferencial*. Corre el mismo replay de input a 30 Hz con el tick sin parchear, pero llamando a update dos veces por frame (60 Hz "ingenuo"). Las variables de RAM que cambian el **doble de rápido** son exactamente las que hay que escalar. Esto se automatiza: diff de memoria por región y agrupado por la función que escribe cada dirección (con instrumentación opcional del C generado).
3. **Parchear por hooks** (config TOML, sin tocar el C generado):
   - Integrador de física: `dt/2`. Los amortiguamientos multiplicativos `v *= k` pasan a `v *= √k`, y la gravedad / aceleraciones se escalan con `dt`.
   - Contadores enteros: se duplican los umbrales (ventanas de input, cooldowns, vida de partículas).
   - Animación y partículas: velocidad × ½.
   - Lógica de niveles que viene en los datos (`.arc`): se parchea en el **intérprete** (que el timer cuente medio paso por tick), no en los datos.
4. **Las cutscenes Bink y el audio no se tocan:** el audio es por buffer y Bink por su propio reloj. Si Bink depende del vblank, durante el video se fuerza `frame_divisor = 2`.
5. **Opción 30/60** en ajustes. Cambia en caliente solo en menús y al cargar nivel, para no romper un estado a mitad de un salto.

## Verificación (30 vs 60)
- Replays deterministas de input (grabados a 30 Hz y re-muestreados a 60).
- Métricas que se comparan con el mismo tiempo de juego transcurrido: **altura máxima de salto**, **distancia horizontal en N segundos**, **tiempo de caída**, **duración de timers de nivel**, **vida de partículas**. Tolerancia de 1 % (la integración a medio paso no da un resultado bit a bit idéntico).
- Tests automáticos en PC (`ctest`), con las posiciones de Sackboy leídas de RAM.

## Riesgo principal
Ver [[Riesgos#R2 60fps reales en un juego de paso fijo]].

## Decisión del usuario (2026-12-06)
**Nada de interpolación: fps nativos.** El juego tiene que simular de verdad a 60 (o más) cuadros por segundo, sin acelerarse y sin romper la física. Habrá que encontrar el paso de tiempo de la lógica (delta fijo por cuadro o contador de vblank) y escalarlo, no solo presentar más seguido.

## Hallazgos (2026-12-06)
- **Tope de 30:** el flip del juego (`f_08A20934`) hace `sceDisplayWaitVblankStart`, lee el vcount y, si pasó un solo vblank desde el cuadro anterior, espera otro (llamada con ra 0x08A20A08). F5 en el runtime salta esa segunda espera → 60 cuadros por segundo.
- **Prueba del usuario:** con F5 el juego va **al doble** → la lógica es de paso fijo por cuadro. El bucle principal (`f_089E9AFC`) sí mide el tiempo real con `sceKernelGetSystemTimeLow` (estado+0xEC/0xF4), pero la física no lo usa.
- **Constante 1/30 s** (0x3D088889) en .rodata: 0x08BACED0 (unas 21 lecturas: temporizadores `t += 1/30`) y 0x08BBFC18. También hay 14 constantes 30.0 (0x41F00000) y 5 de 60.0 por revisar.
- Experimento 1: con F5 el runtime escribe 1/60 en esas dos direcciones. Queda por ver qué sigue yendo al doble (física, animaciones, partículas).

## Salto sostenido (2026-12-06)
- Estados de Sackboy: tabla de constructores en f_088F97xx (kStateBiped=1 f_088FB51C, kStateJump=2 f_088FF040, vtable 0x08BB1FC0).
- **Impulso del salto sostenido**: f_0891013C (objeto con vtable 0x08BB2648) aplica un impulso hacia arriba de 0.0057 (0x08BB1FD8, copiado al objeto en +0x8C) en **cada tick** mientras queda tiempo de impulso (+0x84 = 0.12 s, se descuenta con dt). A 60 fps son 8 ticks en vez de 4 → impulso doble → salta más alto. Arreglo: gancho por función (`psp_hook` / `rt_func_hook` en core.cpp) que pone +0x8C = 0.0057/2 a 60.
- **Predicción del salto** f_088FEAB4 (al empezar el salto): simula pasos con 4 ticks de impulso, gravedad*dt y arrastre `1 + arrastre*(-1/30)` (constante 0x08BB1FDC, ahora parcheada a -1/60). Calcula el tiempo al ápice (+0x34) que usa f_088FEC74 para la animación y para habilitar el chequeo de aterrizaje (distancia al piso +0x6488 + 0.0469 <= 0.1023 → vuelve a Biped).
- Mecanismo nuevo: `FUNC_ENTER` mira `psp_hook[índice]` y llama a `rt_func_hook` (se arma en `hooks_init()`), para ajustes puntuales sin tocar el código generado.
