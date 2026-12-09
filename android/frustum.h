// Volumen de visión para descartar lo que no se ve (exterior e interiores)
#pragma once
#include <cmath>

// Planos del volumen de visión a partir de la matriz vista-proyección (Gribb y Hartmann)
struct Frustum {
    float p[6][4];
    explicit Frustum(const float* m) {
        auto row = [&](int r, int c) { return m[c * 4 + r]; };
        for (int i = 0; i < 6; ++i) {
            int r = i / 2;
            float s = (i % 2) ? -1.0f : 1.0f;
            float len = 0;
            for (int c = 0; c < 4; ++c) p[i][c] = row(3, c) + s * row(r, c);
            for (int c = 0; c < 3; ++c) len += p[i][c] * p[i][c];
            len = std::sqrt(len);
            if (len > 0)
                for (float& v : p[i]) v /= len;
        }
    }
    bool sphere(const float* c, float r) const {
        for (const auto& q : p)
            if (q[0] * c[0] + q[1] * c[1] + q[2] * c[2] + q[3] < -r) return false;
        return true;
    }
};

