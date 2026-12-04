// Decodificador de texturas DDS (DXT1/DXT3/DXT5 y RGB(A) sin comprimir) a RGBA8.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace f3 {

struct Image {
    int width = 0, height = 0;
    std::vector<uint8_t> rgba;
};

// maxSize: elige el primer nivel de mip cuyo lado mayor no pase de maxSize (para ahorrar memoria en las gafas).
bool decodeDds(const uint8_t* data, size_t size, Image& out, int maxSize = 1024, std::string* error = nullptr);

}  // namespace f3
