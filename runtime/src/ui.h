// Interfaz del "firmware": los diálogos del sistema (MsgDialog, avisos de Savedata) que en la PSP
// dibuja el propio sistema operativo. Diseño propio; se dibujan sobre el framebuffer del juego
// a la resolución interna, con una fuente bitmap propia suavizada.
#pragma once
#include "rt.h"
#include "ge.h"
#include <string>

namespace rt::ui {

// Configuración de un cuadro de mensaje.
struct MsgBox {
    std::string text;       // UTF-8, admite '\n'
    bool yesno = false;     // botones Sí / No
    bool ok = false;        // botón Aceptar
    bool cancel = true;     // se puede cerrar con el botón de cancelar
    bool default_no = false;
    bool swap = true;       // true: CRUZ confirma y CÍRCULO cancela (occidente)
    int language = 1;       // idioma de la PSP (0 ja, 1 en, 2 fr, 3 es, 4 de, 5 it, 6 nl, 7 pt)
    std::string ok_label, cancel_label;   // textos propios del juego (V3), opcionales
};

enum class Result { Pending, Yes, No, Cancel };

void open(const MsgBox& m);
void close();
bool is_open();
// Lee los botones (con detección de flancos) y devuelve el resultado cuando el usuario decide.
Result update();
// Dibuja el cuadro abierto sobre el framebuffer `fb` (llamado antes de presentar).
void draw(uint32_t fb, uint32_t stride, uint32_t fmt);

// Aviso breve en una esquina (no bloquea al juego), por ejemplo al terminar de guardar.
enum class ToastKind { Saved };
void toast(ToastKind kind, uint32_t language);
void toast_text(const std::string& text);

// Panel informativo sin botones (asistente de remapeo): lo maneja quien lo abre.
void panel(const std::string& title, const std::string& body);
void panel_close();

// Texto centrado sobre un pase de pantalla (W x H píxeles), con la fuente de esta interfaz.
void overlay_text(ge::Pass& p, const std::string& s, float cx, float cy, float h, uint32_t col, float W, float H);
void overlay_rect(ge::Pass& p, float x0, float y0, float x1, float y1, uint32_t col, float W, float H);

}
