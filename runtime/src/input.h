// Controles: teclado + mandos (SDL3 Gamepad) -> botones y analógico de la PSP.
// Mismo código en PC y en Android. Hotplug, perfil del GameSir X5 Lite, remapeo guardado en lbp.ini.
#pragma once
#include <cstdint>
#include <string>

union SDL_Event;

namespace rt::input {

// PSP: bits de sceCtrl
enum : uint32_t {
    SELECT = 0x1, START = 0x8, UP = 0x10, RIGHT = 0x20, DOWN = 0x40, LEFT = 0x80,
    LTRIG = 0x100, RTRIG = 0x200, TRIANGLE = 0x1000, CIRCLE = 0x2000, CROSS = 0x4000, SQUARE = 0x8000,
};

void init();                          // después de SDL_Init (abre los mandos ya conectados)
void handle_event(const SDL_Event& e); // eventos de mandos y teclado (desde el bucle de eventos)
void update();                        // una vez por cuadro: asistente de remapeo
uint32_t buttons();
uint16_t analog();                    // x | y << 8, centro 0x80
void start_remap();
bool remapping();

// lbp.ini
bool config_set(const std::string& key, const std::string& value);
std::string config_lines();

// Prueba sin hardware: mando virtual con el VID de GameSir (hotplug, detección, asignación).
int selftest();

}
