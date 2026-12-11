// Menú de inicio: antes de arrancar el juego se eligen resolución, fps y
// controles táctiles. Se maneja con teclado, mando, mouse o el dedo; lo elegido queda en lbp.ini.
#pragma once
#include <functional>
#include <string>

namespace rt::launcher {

// Muestra el menú hasta que el usuario elige "Jugar" (o cierra la ventana, que sale del programa).
void run();
// Tarea larga con pantalla de progreso (p. ej. preparar el juego la primera vez). La tarea corre en
// otro hilo y avisa el avance (0..1) con un texto; se dibuja hasta que termina. Devuelve su resultado.
using Progress = std::function<void(float, const std::string&)>;
bool run_task(const std::string& title, const std::function<bool(const Progress&)>& task);

}
