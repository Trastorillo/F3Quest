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

// Lo que ven los dos ojos en este fotograma. A un personaje que no se va a pintar no hace falta calcularle la postura: el
// margen es mayor que el de pintar, así que el que asoma ya la trae hecha
struct EyesView {
    Frustum left, right;
    bool sees(const float* c, float r) const { return left.sphere(c, r * 1.3f + 100) || right.sphere(c, r * 1.3f + 100); }
    // Cada cuántos fotogramas se posa uno: el humo que lleva encima y de dónde dispara siguen saliendo de su postura
    unsigned poseEvery(const float* c, float r, const float eye[3], bool fighting) const {
        const float dx = c[0] - eye[0], dy = c[1] - eye[1];
        if (r <= 0 || dx * dx + dy * dy < 300.0f * 300.0f || sees(c, r)) return 1;
        return fighting ? 2 : 8;
    }
};

