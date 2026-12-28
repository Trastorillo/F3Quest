// Textos de los subregistros del ESM: cadenas terminadas en cero, en la página de códigos del juego (data/charset.h).
#pragma once
#include <cstdint>
#include <cstring>
#include <string>

#include "data/charset.h"
#include "data/esm.h"

namespace f3 {

inline std::string zstring(const SubRecord& s) {
    const char* p = reinterpret_cast<const char*>(s.data);
    size_t n = 0;
    while (n < s.size && p[n]) ++n;
    return std::string(p, n);
}

}  // namespace f3
