// Cuadro de los menús con botones (conversaciones, mensajes, terminales): el texto arriba y las opciones debajo.
// Ninguna opción se corta: las largas ocupan varias líneas y, si no caben todas, la lista se desplaza con la
// elegida siempre a la vista. Un texto que no cabe se lee por páginas. Sin GL: solo pinta en un lienzo.
#pragma once
#include <string>
#include <vector>

#include "vr_text.h"
#include "world/menu_pointer.h"

namespace menubox {

constexpr int kW = 640, kH = 520;   // lienzo
constexpr int kMinH = 400;          // el cuadro no baja de este alto; crece hasta kH si hace falta

struct State {
    int selected = 0;
    int first = 0;      // primera línea de opciones a la vista (draw la ajusta)
    int page = 0;       // página del texto (draw la ajusta a las que haya)
    int pages = 1;      // las que salieron al pintar
    f3::MenuHits hits;  // y lo que se puede señalar
};

void draw(vrtext::Canvas& c, const std::string& title, const std::string& text,
          const std::vector<std::string>& buttons, State& s);

}  // namespace menubox
