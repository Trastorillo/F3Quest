// Tipografía propia de 5×7 (solo mayúsculas, números y signos) y un lienzo RGBA donde escribir. Sin GL: el panel que lo
// pinta en las gafas está en android/vr_text.h.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace vrtext {

// Filas del carácter (bit 4 = columna izquierda), o nullptr si va en blanco. Las minúsculas salen en mayúscula.
const uint8_t* glyph(char c);
// UTF-8 -> lo que sabe pintar la tipografía (las letras con tilde y la eñe pasan a su letra base). Un byte por
// letra, también en cirílico; pasarlo dos veces da lo mismo
std::string plain(const std::string& s);
// Parte un texto en líneas de como mucho cols caracteres, por los espacios
std::vector<std::string> wrap(const std::string& s, int cols);

struct Canvas {
    int w = 0, h = 0;
    std::vector<uint8_t> px;  // RGBA, fila 0 arriba
    void resize(int width, int height);
    void fill(int x0, int y0, int x1, int y1, const uint8_t col[4]);
    // Texto con la esquina superior izquierda en (x, y) píxeles; cada punto de la letra mide scale píxeles
    void text(int x, int y, const std::string& s, const uint8_t ink[4], int scale = 2);
};

}  // namespace vrtext
