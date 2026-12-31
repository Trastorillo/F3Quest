#include "world/vertibird_photo.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "data/bsa.h"
#include "world/vertibird.h"

namespace f3 {
namespace {
constexpr int kFine = 2;                 // puntos por lado de cada uno de la foto
constexpr float kFov = 0.285f;           // tangente de medio ancho
constexpr float kEye[3] = {-1500, -1900, 60}, kLookAt[3] = {0, 20, 215};
constexpr float kSun[3] = {-0.62f, -0.55f, 0.56f};

struct Shot {
    int w, h;
    std::vector<float> color, depth;     // 3 por punto; distancia
    float right[3], up[3], ahead[3];
    float reach;                         // puntos por unidad a distancia 1
};

float dot(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
void unit(float v[3]) {
    const float l = std::sqrt(std::max(dot(v, v), 1e-12f));
    for (int k = 0; k < 3; ++k) v[k] /= l;
}
void cross(const float a[3], const float b[3], float o[3]) {
    o[0] = a[1] * b[2] - a[2] * b[1], o[1] = a[2] * b[0] - a[0] * b[2], o[2] = a[0] * b[1] - a[1] * b[0];
}

// Las formas de una pieza. solid: las que tapan; si no, las transparentes (los discos de las hélices, los cristales)
void paint(Shot& shot, const CellScene& sc, const Placement& p, const std::vector<Image>& images, bool solid) {
    const NifModel& model = sc.models[size_t(p.model)];
    const std::vector<int>& textures = sc.shapeTexture[size_t(p.model)];
    for (size_t i = 0; i < model.shapes.size(); ++i) {
        const NifShape& s = model.shapes[i];
        if (s.alphaBlend == solid || s.positions.empty()) continue;
        const int t = i < textures.size() ? textures[i] : -1;
        const Image* im = t >= 0 && !images[size_t(t)].rgba.empty() ? &images[size_t(t)] : nullptr;
        const size_t n = s.positions.size() / 3;
        std::vector<float> at(n * 3), light(n, 1);
        for (size_t v = 0; v < n; ++v) {
            const float* q = &s.positions[v * 3];
            float d[3];
            for (int k = 0; k < 3; ++k) d[k] = p.m[k] * q[0] + p.m[4 + k] * q[1] + p.m[8 + k] * q[2] + p.m[12 + k] - kEye[k];
            const float z = dot(d, shot.ahead);
            at[v * 3] = shot.w * 0.5f + dot(d, shot.right) / std::max(z, 1.0f) * shot.reach;
            at[v * 3 + 1] = shot.h * 0.5f - dot(d, shot.up) / std::max(z, 1.0f) * shot.reach;
            at[v * 3 + 2] = z;
            if (s.unlit || s.normals.size() < n * 3) continue;
            const float* m = &s.normals[v * 3];
            float w[3];
            for (int k = 0; k < 3; ++k) w[k] = p.m[k] * m[0] + p.m[4 + k] * m[1] + p.m[8 + k] * m[2];
            unit(w), unit(d);
            float half[3] = {kSun[0] - d[0], kSun[1] - d[1], kSun[2] - d[2]};
            unit(half);
            light[v] = 0.42f + 0.18f * w[2] + 1.15f * std::max(0.0f, dot(w, kSun)) + 0.35f * std::pow(std::max(0.0f, dot(w, half)), 18.0f);
        }
        for (size_t k = 0; k + 2 < s.indices.size(); k += 3) {
            const size_t a = s.indices[k], b = s.indices[k + 1], c = s.indices[k + 2];
            if (a >= n || b >= n || c >= n) continue;
            const float *A = &at[a * 3], *B = &at[b * 3], *C = &at[c * 3];
            if (A[2] < 10 || B[2] < 10 || C[2] < 10) continue;
            const float area = (B[0] - A[0]) * (C[1] - A[1]) - (B[1] - A[1]) * (C[0] - A[0]);
            if (std::fabs(area) < 1e-4f || (area > 0 && !s.doubleSided)) continue;  // de espaldas
            const int x0 = std::max(0, int(std::floor(std::min({A[0], B[0], C[0]})))), x1 = std::min(shot.w - 1, int(std::ceil(std::max({A[0], B[0], C[0]}))));
            const int y0 = std::max(0, int(std::floor(std::min({A[1], B[1], C[1]})))), y1 = std::min(shot.h - 1, int(std::ceil(std::max({A[1], B[1], C[1]}))));
            for (int y = y0; y <= y1; ++y)
                for (int x = x0; x <= x1; ++x) {
                    const float px = float(x) + 0.5f, py = float(y) + 0.5f;
                    float u = ((B[0] - px) * (C[1] - py) - (B[1] - py) * (C[0] - px)) / area, v = ((C[0] - px) * (A[1] - py) - (C[1] - py) * (A[0] - px)) / area, w = 1 - u - v;
                    if (u < 0 || v < 0 || w < 0) continue;
                    u /= A[2], v /= B[2], w /= C[2];
                    const float z = 1 / (u + v + w);
                    float& depth = shot.depth[size_t(y) * size_t(shot.w) + size_t(x)];
                    if (z >= depth) continue;
                    u *= z, v *= z, w *= z;
                    float col[4] = {160, 160, 150, 255};
                    if (im && s.uvs.size() >= n * 2) {
                        const float tu = u * s.uvs[a * 2] + v * s.uvs[b * 2] + w * s.uvs[c * 2], tv = u * s.uvs[a * 2 + 1] + v * s.uvs[b * 2 + 1] + w * s.uvs[c * 2 + 1];
                        const int tx = std::clamp(int((tu - std::floor(tu)) * float(im->width)), 0, im->width - 1), ty = std::clamp(int((tv - std::floor(tv)) * float(im->height)), 0, im->height - 1);
                        for (int e = 0; e < 4; ++e) col[e] = im->rgba[size_t(ty * im->width + tx) * 4 + size_t(e)];
                    }
                    if (s.alphaTest && col[3] < s.alphaRef) continue;
                    float alpha = solid ? 1.0f : col[3] / 255 * s.materialAlpha;
                    float glow = u * light[a] + v * light[b] + w * light[c];
                    if (s.colors.size() >= n * 4) alpha *= solid ? 1.0f : (u * s.colors[a * 4 + 3] + v * s.colors[b * 4 + 3] + w * s.colors[c * 4 + 3]) / 255;
                    float* o = &shot.color[(size_t(y) * size_t(shot.w) + size_t(x)) * 3];
                    static constexpr float kWarm[3] = {1.06f, 1.0f, 0.9f};
                    for (int e = 0; e < 3; ++e) o[e] += (std::min(255.0f, col[e] * glow * kWarm[e]) - o[e]) * alpha;
                    if (solid) depth = z;
                }
        }
    }
}
}  // namespace

bool vertibirdPhoto(const GameData& data, int width, int height, Image& out) {
    VertibirdModel m;
    if (width <= 0 || height <= 0 || !buildVertibird(data, m)) return false;
    Vertibird v;
    v.here = v.flying = true, v.power = 1, v.tilt = 0.35f, v.spin = 0.6f, v.bank = 0.06f;
    poseVertibird(m, v, kEye);
    std::vector<Image> images(m.scene.textures.size());
    std::vector<uint8_t> bytes;
    for (size_t i = 0; i < images.size(); ++i)
        if (data.read(m.scene.textures[i], bytes)) decodeDds(bytes.data(), bytes.size(), images[i], 512);
    Shot shot;
    shot.w = width * kFine, shot.h = height * kFine, shot.reach = float(shot.w) / 2 / kFov;
    for (int k = 0; k < 3; ++k) shot.ahead[k] = kLookAt[k] - kEye[k];
    unit(shot.ahead);
    const float z[3] = {0, 0, 1};
    cross(shot.ahead, z, shot.right), unit(shot.right), cross(shot.right, shot.ahead, shot.up);
    shot.depth.assign(size_t(shot.w) * size_t(shot.h), 1e9f);
    shot.color.resize(shot.depth.size() * 3);
    // El cielo: polvo abajo y azul apagado arriba
    static constexpr float kLow[3] = {214, 176, 122}, kHigh[3] = {74, 96, 108};
    for (int y = 0; y < shot.h; ++y)
        for (int x = 0; x < shot.w; ++x)
            for (int k = 0; k < 3; ++k) {
                const float f = float(y) / float(shot.h);
                shot.color[(size_t(y) * size_t(shot.w) + size_t(x)) * 3 + size_t(k)] = kHigh[k] + (kLow[k] - kHigh[k]) * f;
            }
    for (const bool solid : {true, false})
        for (const Placement& p : m.scene.placements)
            if (!p.hidden && p.model >= 0) paint(shot, m.scene, p, images, solid);
    out = Image();
    out.width = width, out.height = height;
    out.rgba.assign(size_t(width) * size_t(height) * 4, 255);
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x)
            for (int k = 0; k < 3; ++k) {
                float sum = 0;
                for (int i = 0; i < kFine * kFine; ++i) sum += shot.color[(size_t(y * kFine + i / kFine) * size_t(shot.w) + size_t(x * kFine + i % kFine)) * 3 + size_t(k)];
                out.rgba[size_t(y * width + x) * 4 + size_t(k)] = uint8_t(std::clamp(sum / (kFine * kFine), 0.0f, 255.0f));
            }
    return true;
}
}  // namespace f3
