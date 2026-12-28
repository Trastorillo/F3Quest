// Fuente del juego ya leída (.fnt y .tex). Si la copia trae los textos en ruso pero su fuente no tiene cirílico, las letras
// que faltan se dibujan aquí con el trazo, el tamaño y el resplandor de la propia fuente.
#pragma once
#include <cstdint>
#include <vector>

namespace f3 {

struct FontGlyph { float u0 = 0, v0 = 0, u1 = 0, v1 = 0, w = 0, h = 0, left = 0, right = 0, ascent = 0; };

struct MenuFont {
    FontGlyph g[256];  // por el byte del texto (data/charset.h)
    int w = 0, h = 0;
    float ascent = 0, height = 0;
    std::vector<uint8_t> px;  // RGBA
};

// ¿Las letras 0xC0... son А, Е, О... y no À, Å, Î...? (las latinas llevan tilde y son más altas)
bool hasCyrillic(const MenuFont& f);
// Pone las letras rusas y ucranianas en su sitio de Windows-1251. false: la fuente no se deja medir
bool addCyrillic(MenuFont& f);

}  // namespace f3
