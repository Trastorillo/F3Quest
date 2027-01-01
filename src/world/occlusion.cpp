#include "world/occlusion.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "world/exterior.h"
#include "world/water.h"

namespace f3 {
namespace {
constexpr float kNear = 0.05f;       // metros: el plano cercano de los interiores
constexpr float kMinArea = 150.0f;   // unidades²: los triángulos más pequeños no tapan casi nada
constexpr float kReach = 6000.0f;    // unidades: más lejos no se buscan paredes
constexpr float kMargin = 1.02f;     // lo tapado tiene que estar claramente detrás

void transform(const float m[16], const float* p, float out[4]) {
    for (int r = 0; r < 4; ++r) out[r] = m[r] * p[0] + m[4 + r] * p[1] + m[8 + r] * p[2] + m[12 + r];
}
}  // namespace

void Occlusion::clear() {
    own_ = Occluders();
    seenRefs_.clear();
    on_ = false;
}

void Occlusion::build(const CellScene& scene) { own_.build(scene, kMinArea); }

void Occluders::build(const CellScene& scene, float minArea, bool solids) {
    size_t mi = models.size();  // los que lleguen después (otra ropa) se añaden
    models.resize(scene.models.size());
    for (; mi < scene.models.size(); ++mi) {
        Model& out = models[mi];
        for (const NifShape& s : scene.models[mi].shapes) {
            for (size_t i = 0; i + 2 < s.positions.size(); i += 3)
                for (int k = 0; k < 3; ++k) {
                    const float v = s.positions[i + size_t(k)];
                    out.lo[k] = out.any ? std::min(out.lo[k], v) : v;
                    out.hi[k] = out.any ? std::max(out.hi[k], v) : v;
                    if (k == 2) out.any = true;
                }
            if (!solids) continue;
            // Con recorte, mezcla o transparencia se ve a través; y los personajes se mueven
            if (isWaterShape(s) || s.alphaBlend || s.alphaTest || s.skinned || s.hair || s.startsHidden || s.materialAlpha < 1 || scene.modelRig[mi] >= 0) continue;
            for (size_t t = 0; t + 2 < s.indices.size(); t += 3) {
                const float* p[3];
                for (int k = 0; k < 3; ++k) p[k] = &s.positions[size_t(s.indices[t + size_t(k)]) * 3];
                const float u[3] = {p[1][0] - p[0][0], p[1][1] - p[0][1], p[1][2] - p[0][2]};
                const float w[3] = {p[2][0] - p[0][0], p[2][1] - p[0][1], p[2][2] - p[0][2]};
                const float n[3] = {u[1] * w[2] - u[2] * w[1], u[2] * w[0] - u[0] * w[2], u[0] * w[1] - u[1] * w[0]};
                if (0.5f * std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]) < minArea) continue;
                for (const float* q : p) out.tris.insert(out.tris.end(), q, q + 3);
                out.twoSided.push_back(s.doubleSided);
            }
        }
    }
}

// El terreno, en cuadros de kStep x kStep: cada esquina, a la altura más baja de los cuadros que la tocan. Así queda entero
// por debajo del de verdad y no tapa nada que se vea.
void Occluders::addLand(const TerrainChunk& t) {
    constexpr int kStep = 4, N = (kLandSide - 1) / kStep + 1;
    if (!t.valid) return;
    std::vector<float> z(size_t(N * N));
    for (int r = 0; r < N; ++r)
        for (int c = 0; c < N; ++c) {
            float low = 1e30f;
            for (int y = std::max(0, (r - 1) * kStep); y <= std::min(kLandSide - 1, (r + 1) * kStep); ++y)
                for (int x = std::max(0, (c - 1) * kStep); x <= std::min(kLandSide - 1, (c + 1) * kStep); ++x)
                    low = std::min(low, t.heights[y * kLandSide + x]);
            z[size_t(r * N + c)] = low;
        }
    auto put = [&](int r, int c) {
        land.insert(land.end(), {t.originX() + float(c * kStep) * kLandSpacing, t.originY() + float(r * kStep) * kLandSpacing,
                                 z[size_t(r * N + c)]});
    };
    landLo[0] = t.originX(), landHi[0] = landLo[0] + kExteriorCellSize;
    landLo[1] = t.originY(), landHi[1] = landLo[1] + kExteriorCellSize;
    landLo[2] = *std::min_element(z.begin(), z.end()), landHi[2] = *std::max_element(z.begin(), z.end());
    for (int r = 0; r + 1 < N; ++r)
        for (int c = 0; c + 1 < N; ++c) {
            put(r, c), put(r, c + 1), put(r + 1, c + 1);
            put(r, c), put(r + 1, c + 1), put(r + 1, c);
        }
}

void Occlusion::begin(const CellScene& scene, const float vp[16], const float eye[3], const std::function<bool(int)>& solid) {
    on_ = false;
    used_ = 0;
    if (own_.models.empty() || own_.models.size() > scene.models.size()) return;
    if (own_.models.size() < scene.models.size()) build(scene);
    start(vp, eye);
    add(own_, scene);
    finish([&](const Occluders&, int i) { return solid(i); });
}

void Occlusion::start(const float vp[16], const float eye[3], int maxTriangles, Pick pick) {
    most_ = maxTriangles, pick_ = pick, shell_ = false;
    on_ = false;
    used_ = 0;
    std::memcpy(vp_, vp, sizeof(vp_));
    std::memcpy(eye_, eye, sizeof(eye_));
    ++call_;
    // Menos de medio píxel en cada eje, repartidos por igual (los dos ojos pasan por todos)
    const float at = float((call_ / 2) % kPhases + 1);
    const float jx = (std::fmod(at * 0.7548777f, 1.0f) - 0.5f) * 2 / kSize, jy = (std::fmod(at * 0.5698403f, 1.0f) - 0.5f) * 2 / kSize;
    for (int c = 0; c < 4; ++c) vp_[c * 4] += jx * vp_[c * 4 + 3], vp_[c * 4 + 1] += jy * vp_[c * 4 + 3];
    std::fill(raw_.begin(), raw_.end(), 0.0f);
    order_.clear();
}

void Occlusion::add(Occluders& s, const CellScene& scene) {
    s.seen.resize(scene.placements.size(), 0);
    // El terreno que está a la vista entra siempre: es lo que más tapa
    bool ahead = !s.land.empty();
    if (ahead) {
        int out[3] = {0, 0, 0};
        for (int i = 0; i < 8; ++i) {
            const float q[3] = {i & 1 ? s.landHi[0] : s.landLo[0], i & 2 ? s.landHi[1] : s.landLo[1], i & 4 ? s.landHi[2] : s.landLo[2]};
            float c[4];
            transform(vp_, q, c);
            out[0] += c[3] <= kNear, out[1] += c[0] > c[3], out[2] += c[0] < -c[3];
        }
        ahead = out[0] < 8 && out[1] < 8 && out[2] < 8;
    }
    for (size_t t = 0; ahead && t + 8 < s.land.size(); t += 9) {
        float v[3][4];
        for (size_t k = 0; k < 3; ++k) transform(vp_, &s.land[t + k * 3], v[k]);
        triangle(v, false);
    }
    const float scale = std::sqrt(vp_[3] * vp_[3] + vp_[7] * vp_[7] + vp_[11] * vp_[11]);
    for (size_t i = 0; i < scene.placements.size(); ++i) {
        const Placement& p = scene.placements[i];
        if (p.hidden || p.actor || p.radius < 40 || p.model < 0 || size_t(p.model) >= s.models.size() || s.models[size_t(p.model)].tris.empty()) continue;
        const float d[3] = {p.center[0] - eye_[0], p.center[1] - eye_[1], p.center[2] - eye_[2]};
        const float dist = std::max(0.0f, std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]) - p.radius);
        if (dist > kReach) continue;
        // Detrás de la cabeza
        float c[4];
        transform(vp_, p.center, c);
        if (c[3] < -p.radius * scale) continue;
        const float wide = p.radius / (dist + p.radius);
        const float key = pick_ == Pick::Nearest ? dist : pick_ == Pick::Largest ? -wide : -wide * wide / float(s.models[size_t(p.model)].twoSided.size());
        order_.push_back({key, &s, &scene, int(i)});
    }
}

void Occlusion::finish(const Solid& solid) {
    std::sort(order_.begin(), order_.end(), [](const Near& a, const Near& b) { return a.key < b.key; });
    for (const Near& o : order_) {
        const Placement& p = o.scene->placements[size_t(o.placement)];
        const Occluders::Model& m = o.set->models[size_t(p.model)];
        const int n = int(m.twoSided.size());
        if (used_ + n > most_) continue;
        if (!solid(*o.set, o.placement)) continue;
        float mvp[16];
        for (int c = 0; c < 4; ++c)
            for (int r = 0; r < 4; ++r) {
                float v = 0;
                for (int k = 0; k < 4; ++k) v += vp_[k * 4 + r] * p.m[c * 4 + k];
                mvp[c * 4 + r] = v;
            }
        used_ += n;
        for (int t = 0; t < n; ++t) {
            float v[3][4];
            for (int k = 0; k < 3; ++k) transform(mvp, &m.tris[size_t(t) * 9 + size_t(k) * 3], v[k]);
            triangle(v, m.twoSided[size_t(t)] != 0);
        }
    }
    shrink();
    on_ = true;
}

void Occlusion::window(Occluders& s, const CellScene& scene, const float vp[16], const float eye[3]) {
    start(vp, eye, 1 << 30);
    add(s, scene);
    finish([](const Occluders&, int) { return true; });
    shell_ = true;
}

float Occlusion::opened() const {
    size_t n = 0;
    for (float v : near_) n += v <= 0;
    return float(n) / float(near_.size());
}

void Occlusion::triangle(const float (&v)[3][4], bool twoSided) {
    for (int axis = 0; axis < 2; ++axis) {
        if (v[0][axis] > v[0][3] && v[1][axis] > v[1][3] && v[2][axis] > v[2][3]) return;
        if (v[0][axis] < -v[0][3] && v[1][axis] < -v[1][3] && v[2][axis] < -v[2][3]) return;
    }
    float p[4][4];
    int n = 0;
    for (int i = 0; i < 3; ++i) {
        const float *a = v[i], *b = v[(i + 1) % 3];
        const float da = a[3] - kNear, db = b[3] - kNear;
        if (da >= 0) std::memcpy(p[n++], a, 16);
        if ((da >= 0) != (db >= 0)) {
            const float t = da / (da - db);
            for (int k = 0; k < 4; ++k) p[n][k] = a[k] + t * (b[k] - a[k]);
            ++n;
        }
    }
    for (int i = 2; i < n; ++i) flat(p[0], p[i - 1], p[i], twoSided);
}

void Occlusion::flat(const float* a, const float* b, const float* c, bool twoSided) {
    const float* q[3] = {a, b, c};
    float x[3], y[3], w[3];
    for (int i = 0; i < 3; ++i) {
        w[i] = 1 / q[i][3];
        x[i] = (q[i][0] * w[i] * 0.5f + 0.5f) * kSize;
        y[i] = (q[i][1] * w[i] * 0.5f + 0.5f) * kSize;
    }
    const float area = (x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0]);
    if (std::fabs(area) < 1e-3f || (area < 0 && !twoSided)) return;
    // 1/distancia es lineal en la pantalla
    const float dx = ((w[1] - w[0]) * (y[2] - y[0]) - (w[2] - w[0]) * (y[1] - y[0])) / area;
    const float dy = ((w[2] - w[0]) * (x[1] - x[0]) - (w[1] - w[0]) * (x[2] - x[0])) / area;
    const int y0 = std::max(0, int(std::ceil(std::min({y[0], y[1], y[2]}) - 0.5f)));
    const int y1 = std::min(kSize - 1, int(std::floor(std::max({y[0], y[1], y[2]}) - 0.5f)));
    for (int j = y0; j <= y1; ++j) {
        // De qué píxel a qué píxel va el triángulo en esta fila (por sus centros)
        const float py = float(j) + 0.5f;
        float lo = 1e30f, hi = -1e30f;
        for (int e = 0; e < 3; ++e) {
            const int f = (e + 1) % 3;
            if ((y[e] <= py) == (y[f] <= py)) continue;
            const float at = x[e] + (py - y[e]) / (y[f] - y[e]) * (x[f] - x[e]);
            lo = std::min(lo, at), hi = std::max(hi, at);
        }
        if (lo > hi) continue;
        const int x0 = int(std::ceil(std::clamp(lo, 0.0f, float(kSize)) - 0.5f));
        const int x1 = std::min(kSize - 1, int(std::floor(std::clamp(hi, 0.0f, float(kSize)) - 0.5f)));
        const float start = w[0] + (0.5f - x[0]) * dx + (py - y[0]) * dy;
        float* row = &raw_[size_t(j) * kSize];
        for (int i = x0; i <= x1; ++i) {
            const float v = start + float(i) * dx;
            row[i] = row[i] > v ? row[i] : v;
        }
    }
}

// Un píxel solo tapa si también lo hacen sus vecinos: el mapa es basto y el borde de una pared no cae justo en un píxel
void Occlusion::shrink() {
    constexpr int N = kSize;
    std::vector<float>& tmp = near_;
    static thread_local std::vector<float> rows;
    rows.resize(raw_.size());
    for (int j = 0; j < N; ++j) {
        const float* r = &raw_[size_t(j) * N];
        float* o = &rows[size_t(j) * N];
        for (int i = 1; i < N - 1; ++i) {
            const float m = r[i - 1] < r[i + 1] ? r[i - 1] : r[i + 1];
            o[i] = m < r[i] ? m : r[i];
        }
        o[0] = std::min(r[0], r[1]);
        o[N - 1] = std::min(r[N - 1], r[N - 2]);
    }
    for (int j = 0; j < N; ++j) {
        const float *a = &rows[size_t(std::max(0, j - 1)) * N], *b = &rows[size_t(j) * N], *c = &rows[size_t(std::min(N - 1, j + 1)) * N];
        float* o = &tmp[size_t(j) * N];
        for (int i = 0; i < N; ++i) {
            const float m = a[i] < c[i] ? a[i] : c[i];
            o[i] = m < b[i] ? m : b[i];
        }
    }
    constexpr int T = N / 8;
    for (int j = 0; j < T; ++j)
        for (int i = 0; i < T; ++i) {
            float m = 1e30f;
            for (int y = 0; y < 8; ++y)
                for (int x = 0; x < 8; ++x) m = std::min(m, near_[size_t(j * 8 + y) * N + size_t(i * 8 + x)]);
            tiles_[size_t(j) * T + size_t(i)] = m;
        }
}

bool Occlusion::covered(const float (*corners)[3], int n) const {
    float x0 = 1e30f, x1 = -1e30f, y0 = 1e30f, y1 = -1e30f, nearest = 1e30f;
    float at[8 + 12][4];
    int total = 0;
    for (int i = 0; i < n; ++i) transform(vp_, corners[i], at[total++]);
    if (shell_ && n == 8) {
        // El suelo de debajo empieza detrás de los ojos: de cada caja cuenta lo que queda delante
        float in[8][4];
        std::memcpy(in, at, sizeof in);
        total = 0;
        for (int i = 0; i < 8; ++i) {
            if (in[i][3] > kNear) std::memcpy(at[total++], in[i], 16);
            for (int axis = 1; axis < 8; axis <<= 1) {
                const int j = i | axis;
                if (j == i || (in[i][3] > kNear) == (in[j][3] > kNear)) continue;
                const float t = (kNear * 1.01f - in[i][3]) / (in[j][3] - in[i][3]);
                for (int k = 0; k < 4; ++k) at[total][k] = in[i][k] + t * (in[j][k] - in[i][k]);
                ++total;
            }
        }
        if (!total) return true;  // toda detrás
    }
    for (int i = 0; i < total; ++i) {
        const float* c = at[i];
        if (c[3] <= kNear) return false;
        const float w = 1 / c[3], x = (c[0] * w * 0.5f + 0.5f) * kSize, y = (c[1] * w * 0.5f + 0.5f) * kSize;
        x0 = std::min(x0, x), x1 = std::max(x1, x), y0 = std::min(y0, y), y1 = std::max(y1, y);
        nearest = std::min(nearest, c[3]);
    }
    if (x1 < 0 || y1 < 0 || x0 >= kSize || y0 >= kSize) return true;  // fuera de la vista
    const int ix0 = std::max(0, int(x0)), ix1 = std::min(kSize - 1, int(x1)), iy0 = std::max(0, int(y0)), iy1 = std::min(kSize - 1, int(y1));
    const float need = shell_ ? 0 : kMargin / nearest;
    constexpr int T = kSize / 8;
    for (int tj = iy0 / 8; tj <= iy1 / 8; ++tj)
        for (int ti = ix0 / 8; ti <= ix1 / 8; ++ti) {
            if (tiles_[size_t(tj) * T + size_t(ti)] > need) continue;
            for (int j = std::max(iy0, tj * 8); j <= std::min(iy1, tj * 8 + 7); ++j)
                for (int i = std::max(ix0, ti * 8); i <= std::min(ix1, ti * 8 + 7); ++i)
                    if (near_[size_t(j) * kSize + size_t(i)] <= need) return false;
        }
    return true;
}

bool Occlusion::unseen(uint32_t& last, bool now) const {
    if (!now) last = call_;
    return now && call_ - last > kKeep;
}

bool Occlusion::hidesSphere(uint32_t ref, const float center[3], float radius) {
    return on_ && unseen(seenRefs_[ref], sphereCovered(center, radius));
}

bool Occlusion::hidesBox(uint32_t& seen, const float lo[3], const float hi[3]) {
    if (!on_) return false;
    float c[8][3];
    for (int i = 0; i < 8; ++i)
        for (int k = 0; k < 3; ++k) c[i][k] = (i >> k) & 1 ? hi[k] : lo[k];
    return unseen(seen, covered(c, 8));
}

void terrainBox(const TerrainChunk& t, int quad, float lo[3], float hi[3]) {
    constexpr int kSide = kQuadSide - 1;
    const int c0 = quad & 1 ? kSide : 0, r0 = quad & 2 ? kSide : 0;
    lo[0] = t.originX() + float(c0) * kLandSpacing, hi[0] = lo[0] + float(kSide) * kLandSpacing;
    lo[1] = t.originY() + float(r0) * kLandSpacing, hi[1] = lo[1] + float(kSide) * kLandSpacing;
    lo[2] = 1e30f, hi[2] = -1e30f;
    for (int r = r0; r <= r0 + kSide; ++r)
        for (int c = c0; c <= c0 + kSide; ++c) {
            const float z = t.heights[r * kLandSide + c];
            lo[2] = std::min(lo[2], z), hi[2] = std::max(hi[2], z);
        }
}

bool Occlusion::sphereCovered(const float center[3], float radius) const {
    float c[8][3];
    for (int i = 0; i < 8; ++i)
        for (int k = 0; k < 3; ++k) c[i][k] = center[k] + ((i >> k) & 1 ? radius : -radius);
    return covered(c, 8);
}

bool Occlusion::hides(const CellScene& scene, int i, bool moves) { return hides(own_, scene, i, moves); }

bool Occlusion::hides(Occluders& s, const CellScene& scene, int i, bool moves) {
    if (!on_ || size_t(i) >= s.seen.size()) return false;
    const Placement& p = scene.placements[size_t(i)];
    if (p.radius <= 0 || p.model < 0 || size_t(p.model) >= s.models.size()) return false;
    const Occluders::Model& m = s.models[size_t(p.model)];
    // El mismo margen que al recortar por la vista (animaciones y puertas)
    if (moves || p.actor || !m.any) return unseen(s.seen[size_t(i)], sphereCovered(p.center, p.radius * 1.2f + 20.0f));
    float c[8][3];
    for (int n = 0; n < 8; ++n) {
        const float q[3] = {n & 1 ? m.hi[0] + 1 : m.lo[0] - 1, n & 2 ? m.hi[1] + 1 : m.lo[1] - 1, n & 4 ? m.hi[2] + 1 : m.lo[2] - 1};
        for (int k = 0; k < 3; ++k) c[n][k] = p.m[k] * q[0] + p.m[4 + k] * q[1] + p.m[8 + k] * q[2] + p.m[12 + k];
    }
    return unseen(s.seen[size_t(i)], covered(c, 8));
}

}  // namespace f3
