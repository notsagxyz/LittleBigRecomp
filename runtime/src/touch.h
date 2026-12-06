// Controles táctiles: stick analógico flotante, cruceta, △○✕□, L/R y START/SELECT dibujados sobre la
// pantalla final (no sobre la imagen de la PSP), así en los teléfonos anchos ocupan las bandas negras.
// Multitáctil, se puede deslizar el dedo entre botones. Se ocultan solos con un mando conectado y
// vuelven al tocar la pantalla. Opciones en lbp.ini: touch (auto/1/0), touch_opacity, touch_size.
#pragma once
#include <cstdint>
#include <string>

union SDL_Event;
namespace rt::ge { struct Pass; }

namespace rt::touch {

void init();                            // después de SDL_Init (en PC con touch=1, el mouse hace de dedo)
bool handle_event(const SDL_Event& e);  // true si era un evento táctil
uint32_t buttons();                     // bits de sceCtrl
bool analog(uint16_t& out);             // false si el stick táctil no está en uso
void set_gamepads(int n);               // cantidad de mandos conectados (para ocultarse)
int mode();                             // 0 apagados, 1 siempre, 2 automático
void set_mode(int m);

// Figuras para otros dibujos en pantalla (menú de inicio), en píxeles de pantalla W x H.
void round_rect(ge::Pass& p, float x0, float y0, float x1, float y1, float r, uint32_t col, float W, float H);
void disc(ge::Pass& p, float cx, float cy, float r, uint32_t col, float W, float H);
void arrow(ge::Pass& p, float cx, float cy, float size, float rot, uint32_t col, float W, float H);

bool config_set(const std::string& key, const std::string& value);
std::string config_lines();

}
