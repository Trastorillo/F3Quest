// Escribir y leer los números de un paquete (el byte bajo delante). Lo que se lee viene de la red: Reader::ok es false si
// falta algo o trae un número imposible.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace f3net {

struct Writer {
    std::vector<uint8_t> out;
    void u8(uint32_t v) { out.push_back(uint8_t(v)); }
    void u16(uint32_t v) { u8(v), u8(v >> 8); }
    void u32(uint32_t v) { u16(v), u16(v >> 16); }
    void f32(float v) { uint32_t u; std::memcpy(&u, &v, 4), u32(u); }
    // v entre -range y range, en 16 bits
    void part(float v, float range) { u16(uint16_t(int16_t(std::lround(std::clamp(std::isfinite(v) ? v / range : 0.0f, -1.0f, 1.0f) * 32767)))); }
    void unit(float v) { u8(uint32_t(std::lround(std::clamp(std::isfinite(v) ? v : 0.0f, 0.0f, 1.0f) * 255))); }
    void quat(const float q[4]) { for (int i = 0; i < 4; ++i) part(q[i], 1); }
};

struct Reader {
    const uint8_t* p;
    size_t left;
    bool ok = true;
    uint32_t u8() {
        if (!left) { ok = false; return 0; }
        --left;
        return *p++;
    }
    uint32_t u16() { const uint32_t a = u8(); return a | u8() << 8; }
    uint32_t u32() { const uint32_t a = u16(); return a | u16() << 16; }
    float f32(float range) {
        const uint32_t u = u32();
        float v;
        std::memcpy(&v, &u, 4);
        if (!std::isfinite(v) || std::fabs(v) > range) { ok = false; return 0; }
        return v;
    }
    float part(float range) { return float(int16_t(uint16_t(u16()))) / 32767 * range; }
    float unit() { return float(u8()) / 255; }
    void quat(float q[4]) {
        float n = 0;
        for (int i = 0; i < 4; ++i) q[i] = part(1), n += q[i] * q[i];
        if (n < 0.8f || n > 1.2f) { ok = false; return; }
        n = std::sqrt(n);
        for (int i = 0; i < 4; ++i) q[i] /= n;
    }
};

}  // namespace f3net
