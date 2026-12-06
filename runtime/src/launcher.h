// Menú de inicio: antes de arrancar el juego se eligen resolución, fps y
// controles táctiles. Se maneja con teclado, mando, mouse o el dedo; lo elegido queda en lbp.ini.
#pragma once

namespace rt::launcher {

// Muestra el menú hasta que el usuario elige "Jugar" (o cierra la ventana, que sale del programa).
void run();

}
