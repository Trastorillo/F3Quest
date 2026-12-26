// Decodificador de texturas DDS (DXT1/DXT3/DXT5 y RGB(A) sin comprimir) a RGBA8.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace f3 {

struct Image {
    int width = 0, height = 0;
    bool linear = false;  // no es un color (relieve): se sube sin corregir la gamma
    bool noAlpha = false; // relieve sin alfa: no dice dónde brilla, así que no brilla (al leerlo sale 255, brillo de metal)
    std::vector<uint8_t> rgba;
    // Si no está vacío, la textura va en bloques DXT tal cual (para GPUs con S3TC): format 1, 3 o 5 y los niveles
    // de mip desde width x height hacia abajo, seguidos en `blocks` (mipSizes da los bytes de cada uno). rgba vacío.
    int dxt = 0;
    std::vector<uint8_t> blocks;
    std::vector<uint32_t> mipSizes;
};

// maxSize: elige el primer nivel de mip cuyo lado mayor no pase de maxSize (para ahorrar memoria en las gafas).
bool decodeDds(const uint8_t* data, size_t size, Image& out, int maxSize = 1024, std::string* error = nullptr);
// Igual, pero sin descomprimir: copia los bloques DXT1/3/5 del primer nivel que cabe en maxSize y sus mips.
// false si el DDS no es DXT (entonces hay que usar decodeDds).
bool ddsBlocks(const uint8_t* data, size_t size, Image& out, int maxSize = 1024);

// Un cubo (reflejo del entorno): sus seis caras, en el orden de siempre (+X -X +Y -Y +Z -Z). false: no lo es
bool decodeCube(const uint8_t* data, size_t size, Image faces[6], int maxSize = 128);
// ¿Guarda alfa? (DXT1, que en estas texturas no la usa, o sin comprimir y sin canal)
bool ddsHasAlpha(const uint8_t* data, size_t size);

}  // namespace f3
