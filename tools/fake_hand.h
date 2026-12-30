// Una mano de mentira como las que dan las gafas (world/free_hands.h), con los dedos doblados a voluntad
#pragma once
#include <cmath>
#include <cstring>

#include "world/free_hands.h"

struct FakePose {
    const char* name;
    float bend[4];      // grados que dobla cada nudillo de índice a meñique
    float thumb;        // y el pulgar
    bool pinch = false; // la yema del pulgar en la del índice
};
constexpr FakePose kFakePoses[] = {{"abierta", {3, 3, 3, 3}, 5},   {"relajada", {22, 25, 28, 30}, 12}, {"puno", {80, 80, 80, 80}, 45},
                                   {"senala", {3, 75, 78, 80}, 45}, {"pellizco", {42, 22, 20, 18}, 22, true}, {"victoria", {4, 4, 78, 80}, 45}};

// h: 0 izquierda, 1 derecha. at: la muñeca. roll: giro alrededor de los dedos (180: la palma arriba). yaw: hacia la izquierda
inline f3::TrackedHand fakeHand(int h, const FakePose& f, const float* at = nullptr, float roll = 0, float yaw = 0) {
    using namespace f3;
    TrackedHand t;
    t.valid = true;
    const float deg = 0.01745329f;
    const float base[4][3] = {{-0.027f, 0, -0.090f}, {-0.005f, 0, -0.093f}, {0.015f, 0, -0.088f}, {0.033f, 0, -0.080f}}, len[3] = {0.040f, 0.025f, 0.022f};
    const auto put = [&](int j, float x, float y, float z, float sx, float sy, float sz) {
        t.pos[j][0] = x, t.pos[j][1] = y, t.pos[j][2] = z, t.side[j][0] = sx, t.side[j][1] = sy, t.side[j][2] = sz;
    };
    put(kWrist, 0, 0, 0, 1, 0, 0), put(kPalm, 0, 0, -0.05f, 1, 0, 0);
    for (int d = 0; d < 4; ++d) {
        const int j = kIndex0 + d * 5;
        put(j, base[d][0] * 0.5f, 0, -0.03f, 1, 0, 0);
        float p[3] = {base[d][0], base[d][1], base[d][2]}, a = 0;
        for (int s = 0; s < 4; ++s) {
            put(j + 1 + s, p[0], p[1], p[2], 1, 0, 0);
            if (s == 3) break;
            a += f.bend[d] * deg;
            p[1] -= std::sin(a) * len[s], p[2] -= std::cos(a) * len[s];
        }
    }
    float p[3] = {-0.018f, -0.008f, -0.025f}, v[3] = {-0.62f, -0.28f, -0.73f};
    const float to[3] = {0.8f, -0.55f, -0.2f}, tl[3] = {0.045f, 0.032f, 0.026f};
    float k[3] = {v[1] * to[2] - v[2] * to[1], v[2] * to[0] - v[0] * to[2], v[0] * to[1] - v[1] * to[0]};
    const float kl = std::sqrt(k[0] * k[0] + k[1] * k[1] + k[2] * k[2]);
    for (float& x : k) x /= kl;
    for (int s = 0; s < 4; ++s) {
        put(kThumb0 + s, p[0], p[1], p[2], -k[0], -k[1], -k[2]);
        if (s == 3) break;
        if (s) {
            const float a = f.thumb * deg, c = std::cos(a), sn = std::sin(a), kv = k[0] * v[0] + k[1] * v[1] + k[2] * v[2];
            const float w[3] = {v[0] * c + (k[1] * v[2] - k[2] * v[1]) * sn + k[0] * kv * (1 - c), v[1] * c + (k[2] * v[0] - k[0] * v[2]) * sn + k[1] * kv * (1 - c),
                                v[2] * c + (k[0] * v[1] - k[1] * v[0]) * sn + k[2] * kv * (1 - c)};
            std::memcpy(v, w, sizeof v);
        }
        for (int i = 0; i < 3; ++i) p[i] += v[i] * tl[s];
    }
    if (f.pinch) for (int i = 0; i < 3; ++i) t.pos[kThumbTip][i] = t.pos[kIndexTip][i] + (i == 1 ? -0.012f : 0.0f);
    const float r = roll * deg * (h ? 1 : -1), y = yaw * deg;
    for (int j = 0; j < kHandJoints; ++j) {
        float *q = t.pos[j], *s = t.side[j];
        if (h == 0) q[0] = -q[0], s[1] = -s[1], s[2] = -s[2];  // la izquierda, en espejo (la bisagra es un eje de giro)
        for (float* x : {q, s}) {
            const float a = x[0] * std::cos(r) - x[1] * std::sin(r), b = x[0] * std::sin(r) + x[1] * std::cos(r);
            x[0] = a, x[1] = b;
            const float c = x[0] * std::cos(y) + x[2] * std::sin(y), d = -x[0] * std::sin(y) + x[2] * std::cos(y);
            x[0] = c, x[2] = d;
        }
        for (int i = 0; i < 3 && at; ++i) q[i] += at[i];
    }
    return t;
}
