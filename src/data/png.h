// Guardar una imagen en PNG, sin comprimir y sin bibliotecas
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace f3 {

// rgb: tres bytes por punto, de arriba abajo
bool writePng(const std::string& path, int w, int h, const std::vector<uint8_t>& rgb);

}  // namespace f3
