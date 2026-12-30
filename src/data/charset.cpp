#include "data/charset.h"

#include <atomic>

namespace f3 {
namespace {

std::atomic<Charset> charset{Charset::kWestern};

// Windows-1251, de 0x80 a 0xBF (de 0xC0 en adelante van seguidas, desde U+0410). 0: sin letra
const uint16_t k1251[64] = {
    0x0402, 0x0403, 0x201A, 0x0453, 0x201E, 0x2026, 0x2020, 0x2021, 0x20AC, 0x2030, 0x0409, 0x2039, 0x040A, 0x040C, 0x040B, 0x040F,
    0x0452, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0,      0x2122, 0x0459, 0x203A, 0x045A, 0x045C, 0x045B, 0x045F,
    0x00A0, 0x040E, 0x045E, 0x0408, 0x00A4, 0x0490, 0x00A6, 0x00A7, 0x0401, 0x00A9, 0x0404, 0x00AB, 0x00AC, 0x00AD, 0x00AE, 0x0407,
    0x00B0, 0x00B1, 0x0406, 0x0456, 0x0491, 0x00B5, 0x00B6, 0x00B7, 0x0451, 0x2116, 0x0454, 0x00BB, 0x0458, 0x0405, 0x0455, 0x0457};

// Windows-1252, de 0x80 a 0x9F (las demás son las de Unicode). 0: sin letra
const uint16_t k1252[32] = {
    0x20AC, 0,      0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0, 0x017D, 0,
    0,      0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0, 0x017E, 0x0178};

void put(std::string& o, uint32_t u) {
    if (u < 0x80) o += char(u);
    else if (u < 0x800) o += char(0xC0 | (u >> 6)), o += char(0x80 | (u & 0x3F));
    else o += char(0xE0 | (u >> 12)), o += char(0x80 | ((u >> 6) & 0x3F)), o += char(0x80 | (u & 0x3F));
}

}  // namespace

Charset textCharset() { return charset.load(std::memory_order_relaxed); }
void setTextCharset(Charset c) { charset.store(c, std::memory_order_relaxed); }

std::string gameTextToUtf8(const uint8_t* p, size_t n) {
    const bool cyrillic = textCharset() == Charset::kCyrillic;
    std::string o;
    for (size_t i = 0; i < n && p[i]; ++i) {
        const uint8_t c = p[i];
        if (c < 0x80) o += char(c);
        else if (c == 0x92 || c == 0x91) o += '\'';
        else if (c == 0x93 || c == 0x94 || c == 0x84) o += '"';
        else if (c == 0x85) o += "...";
        else if (c == 0x96 || c == 0x97) o += '-';
        else if (cyrillic) {
            const uint32_t u = c >= 0xC0 ? 0x0410u + (c - 0xC0u) : k1251[c - 0x80];
            put(o, u ? u : '?');
        } else if (c >= 0xA0) put(o, c);
        else if (c == 0x9C || c == 0x8C) o += c == 0x9C ? "oe" : "OE";  // la œ francesa: las fuentes del juego pueden no traerla
        else put(o, k1252[c - 0x80] ? k1252[c - 0x80] : '?');
    }
    return o;
}

std::string utf8ToGameText(const std::string& s) {
    const bool cyrillic = textCharset() == Charset::kCyrillic;
    std::string o;
    for (size_t i = 0; i < s.size(); ++i) {
        const uint8_t c = uint8_t(s[i]);
        if (c < 0x80) {
            o += char(c);
            continue;
        }
        uint32_t u = c >= 0xE0 ? c & 0x0F : c & 0x1F;
        while (i + 1 < s.size() && (uint8_t(s[i + 1]) & 0xC0) == 0x80) u = (u << 6) | (uint8_t(s[++i]) & 0x3F);
        char out = '?';
        if (!cyrillic) {
            if (u >= 0xA0 && u < 0x100) out = char(u);
            else for (int k = 0; k < 32; ++k)
                if (k1252[k] && k1252[k] == u) out = char(0x80 + k);
        } else if (u >= 0x0410 && u < 0x0450) {
            out = char(0xC0 + (u - 0x0410));
        } else {
            for (int k = 0; k < 64; ++k)
                if (k1251[k] && k1251[k] == u) out = char(0x80 + k);
        }
        o += out;
    }
    return o;
}

bool looksCyrillic(const uint8_t* p, size_t n) {
    int run = 0;
    for (size_t i = 0; i < n && p[i]; ++i) {
        run = p[i] >= 0xC0 ? run + 1 : 0;
        if (run == 3) return true;
    }
    return false;
}

}  // namespace f3
