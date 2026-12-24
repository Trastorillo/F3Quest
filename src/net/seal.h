// Cifrar y firmar un paquete: ChaCha20-Poly1305, tal como lo describe la norma (RFC 8439), sin bibliotecas. Lo usa la conexión
// directa entre dos gafas (direct.h). `f3info red prueba` lo comprueba con los ejemplos de la norma.
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace f3net {

using Key = std::array<uint8_t, 32>;
using Nonce = std::array<uint8_t, 12>;
constexpr size_t kSealTag = 16;

// Bytes al azar del sistema, de los que valen para claves
void randomBytes(uint8_t* out, size_t n);

// head: lo que va sin cifrar pero no se puede cambiar. Con una clave, cada nonce se usa una sola vez
std::vector<uint8_t> seal(const Key& key, const Nonce& nonce, const std::vector<uint8_t>& head, const std::vector<uint8_t>& plain);
// false: no lo ha cifrado quien tiene la clave, o ha cambiado por el camino
bool unseal(const Key& key, const Nonce& nonce, const std::vector<uint8_t>& head, const uint8_t* data, size_t n, std::vector<uint8_t>& plain);

}  // namespace f3net
