// Las zonas que se pueden señalar de un menú (world/menu_pointer.h), dibujadas encima de su imagen RGB
#pragma once
#include <algorithm>
#include <cstdint>
#include <vector>

#include "world/menu_pointer.h"

inline void drawHits(std::vector<uint8_t>& rgb, int w, int h, const f3::MenuHits& hits) {
    static const uint8_t kInk[][3] = {{255, 60, 60}, {255, 160, 0}, {60, 160, 255}, {255, 255, 0}, {255, 0, 255}, {0, 255, 255}, {0, 200, 200}, {255, 255, 255}, {160, 160, 255}, {255, 128, 192}, {255, 90, 200}, {128, 128, 128}, {255, 255, 255}};
    for (const f3::MenuHit& b : hits.all) {
        const int x0 = std::clamp(int(b.x0 * float(w)), 0, w - 1), x1 = std::clamp(int(b.x1 * float(w)), 0, w - 1), y0 = std::clamp(int(b.y0 * float(h)), 0, h - 1), y1 = std::clamp(int(b.y1 * float(h)), 0, h - 1);
        const auto dot = [&](int x, int y) { for (int k = 0; k < 3; ++k) rgb[size_t(y * w + x) * 3 + size_t(k)] = kInk[b.kind][k]; };
        for (int x = x0; x <= x1; ++x) dot(x, y0), dot(x, y1);
        for (int y = y0; y <= y1; ++y) dot(x0, y), dot(x1, y);
    }
}
