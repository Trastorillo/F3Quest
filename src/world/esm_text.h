// Textos de los subregistros del ESM: cadenas terminadas en cero, en Windows-1252, a UTF-8.
#pragma once
#include <cstdint>
#include <cstring>
#include <string>

#include "data/esm.h"

namespace f3 {

inline std::string zstring(const SubRecord& s) {
    const char* p = reinterpret_cast<const char*>(s.data);
    size_t n = 0;
    while (n < s.size && p[n]) ++n;
    return std::string(p, n);
}

// Windows-1252 -> UTF-8 (Latin-1 tal cual; comillas tipográficas, guiones y puntos suspensivos a ASCII)
inline std::string cp1252ToUtf8(const uint8_t* p, size_t n) {
    std::string o;
    for (size_t i = 0; i < n && p[i]; ++i) {
        uint8_t c = p[i];
        if (c < 0x80) o += char(c);
        else if (c >= 0xA0) {
            o += char(0xC0 | (c >> 6));
            o += char(0x80 | (c & 0x3F));
        } else if (c == 0x92 || c == 0x91) o += '\'';
        else if (c == 0x93 || c == 0x94) o += '"';
        else if (c == 0x85) o += "...";
        else if (c == 0x96 || c == 0x97) o += '-';
        else o += '?';
    }
    return o;
}

}  // namespace f3
