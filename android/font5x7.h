// Tipografía propia de 5×7 píxeles (mayúsculas, cifras y signos básicos) para los paneles de texto en VR:
// el Pip-Boy y los subtítulos.
#pragma once
#include <cstdint>
#include <string>

namespace font5x7 {
// Filas del carácter (una por byte, el bit 4 es la columna de la izquierda); nullptr: en blanco
const uint8_t* glyph(char c);
// UTF-8 -> ASCII: las letras con tilde y la eñe pasan a su letra base
std::string plain(const std::string& s);
}  // namespace font5x7
