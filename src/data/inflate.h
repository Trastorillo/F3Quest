// Descompresor zlib/deflate (RFC 1950/1951) mínimo y sin dependencias.
// Lo usan los BSA comprimidos y los registros comprimidos del ESM.
#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

namespace f3 {

// Descomprime un flujo zlib (cabecera de 2 bytes + deflate + adler32).
// expected: tamaño final conocido (0 si no se sabe). Devuelve false si los datos están mal.
bool zlibInflate(const uint8_t* src, size_t srcLen, std::vector<uint8_t>& out, size_t expected = 0);
// Solo el principio: al menos enough bytes, o todo si mide menos
bool zlibInflateHead(const uint8_t* src, size_t srcLen, std::vector<uint8_t>& out, size_t enough);

}  // namespace f3
