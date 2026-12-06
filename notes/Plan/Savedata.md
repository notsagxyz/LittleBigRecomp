# Partidas guardadas (sceUtilitySavedata)

Estado: **funciona**. En el primer arranque el juego crea sus partidas; en el siguiente las encuentra y las carga sin errores. Código en `runtime/src/hle_savedata.cpp`.

## Dónde quedan
`<carpeta del Memory Stick>/PSP/SAVEDATA/<juego><partida>/`, por ejemplo `memstick/PSP/SAVEDATA/UCUS98744PROFILE/`.
- **Datos del juego en claro.** La PSP los cifra con la clave del juego; acá el único lector es el runtime, así que no hace falta.
- **`PARAM.SFO`** en formato SFO estándar: `TITLE`, `SAVEDATA_TITLE`, `SAVEDATA_DETAIL`, `SAVEDATA_DIRECTORY`, `PARENTAL_LEVEL`, `CATEGORY`.
- **Íconos**: `ICON0.PNG`, `ICON1.PMF`, `PIC1.PNG` y `SND0.AT3`, si el juego los manda.
- **`SECURE.LST`**: qué archivos se guardaron en modo *secure*. Lo usa el modo FILES.

## Modos implementados
| Modos | Qué hace |
|---|---|
| AUTOLOAD / LOAD / LISTLOAD, READDATA(SECURE) | carga datos, SFO e íconos; `bind = 1021` |
| AUTOSAVE / SAVE / LISTSAVE, MAKEDATA(SECURE), WRITEDATA(SECURE) | crea la carpeta y escribe datos, SFO e íconos; muestra el aviso "Guardado" |
| LIST | lista las partidas con comodines `*` y `?`, con fechas de `PARAM.SFO` |
| FILES | separa los archivos en secure, normales y de sistema |
| SIZES | espacio libre, tamaño de una partida existente y lo que ocuparía guardar |
| GETSIZE | completa `sizeInfo` **aunque la partida no exista** (y devuelve `RW_NO_DATA`) |
| DELETE / AUTODELETE / LISTDELETE | borra la carpeta |
| DELETEDATA / ERASE | borra un archivo; con nombre vacío solo comprueba que la partida exista |

- Espacio libre informado: 1 GB, en clusters de 32 KB (igual que `devctl`).
- Los modos con lista (`saveNameList`) eligen así:
  - para cargar, la partida más reciente;
  - para guardar, según `focus` (primera vacía, última, etc.).
- La estructura y los códigos de error están documentados en la cabecera de `hle_savedata.cpp`. PPSSPP se usó solo como referencia del protocolo.

## Lo que encontramos en LittleBigPlanet
1. **El bucle "not enough free space… Retry?"** venía de GETSIZE: el stub no completaba `sizeInfo` y el juego leía basura en `neededKB`.
2. El juego usa savedata solo para listar, crear (MAKEDATA) y borrar. **Los archivos los escribe y lee directo con `sceIo`** sobre `ms0:/PSP/SAVEDATA/...`:
   - en INSTALL, `GUI.ARC` (4,3 MB, datos copiados del disco);
   - en PROFILE, `STORY.*`, `PLAYER.AUT`, `*SHA1.BIN`, etc.
3. **Truncado a la PSP.** El juego escribe `GUI.ARC` en trozos de 1 MB y **reabre el archivo con `TRUNC` para cada trozo**, más un `lseek` al desplazamiento del trozo.
   - En la PSP, `TRUNC` deja la longitud lógica en 0 pero no borra los datos: al hacer `seek` más allá, siguen ahí.
   - Antes truncábamos de verdad, así que solo sobrevivía el último trozo y el juego decía "data is corrupt".
   - Ahora `hle_io.cpp` lleva una longitud lógica: las lecturas y `SEEK_END` la respetan, las escrituras la extienden, y el archivo del host se recorta recién al cerrar.
4. Después de cargar, aparecieron dos huecos del recompilador:
   - **Callback no descubierto** (`0x0896472C`): `lui a1` y `addiu a1` estaban separados por 11 instrucciones, antes de un salto de cola `jr t9`. La ventana del detector de pares `lui`+`addiu` pasó de 8 a 32 instrucciones, y ahora corta también si una instrucción R escribe el registro.
   - **Tabla de saltos con la cota en la rama de entrada**: `sltiu v1, v0, 7 ; bne v1, zr, L ; lui v1, hi` (el `lui` en el delay slot), y en `L` se hace `addiu`, `lw` y `jr`. El detector ahora busca las ramas que llegan al bloque del `jr`. Encontró 2 tablas.
   - Resultado: 14 078 funciones y 235 tablas de saltos.

## Pendiente
- [ ] Pantallas visuales de LOAD/SAVE/LIST (elegir partida con íconos). LBP no las usa en el arranque.
- [ ] Comprobar en el juego que guardar progreso real y volver a cargarlo conserva el avance; hasta ahora solo se probó el arranque.
