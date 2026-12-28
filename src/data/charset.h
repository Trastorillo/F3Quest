// Página de códigos de los textos del juego. Los plugins no la dicen: la edición rusa va en Windows-1251 y las occidentales
// (inglesa, española, francesa...) en Windows-1252. EsmFile la reconoce por los propios textos al cargar.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>

namespace f3 {

enum class Charset { kWestern, kCyrillic };

Charset textCharset();
void setTextCharset(Charset c);

// Texto del juego (hasta n bytes o el cero final) -> UTF-8. Comillas tipográficas, guiones y puntos suspensivos, a ASCII
std::string gameTextToUtf8(const uint8_t* p, size_t n);
inline std::string gameTextToUtf8(const std::string& s) { return gameTextToUtf8(reinterpret_cast<const uint8_t*>(s.data()), s.size()); }
// Al revés: un byte por letra, que es como están numeradas las de las fuentes del juego. Lo que no existe, '?'
std::string utf8ToGameText(const std::string& s);

// ¿Está escrito en cirílico (Windows-1251)? Tres letras seguidas por encima de 0xBF: en los idiomas occidentales no pasa
bool looksCyrillic(const uint8_t* p, size_t n);

}  // namespace f3
