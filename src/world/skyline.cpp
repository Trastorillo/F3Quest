#include "world/skyline.h"

#include <algorithm>
#include <cmath>

#include "world/exterior.h"
#include "world/water.h"
#include "world/weather.h"

namespace f3 {
namespace {
constexpr float kNone = CellTops::kNone;
constexpr float kRoof = 8;        // cuadros: hasta aquí no cuenta, y al doble cuenta entero
constexpr float kEase = 0.35f;    // segundos
constexpr float kTanMax = 0.9f;   // más arriba siempre se ve cielo

int square(float v) { return int(std::floor(v / kLandSpacing)); }

// Recorre un triángulo con puntos a menos de un cuadro unos de otros
template <class F> void sprinkle(const float a[3], const float b[3], const float c[3], F&& f) {
    float longest = 0;
    for (int k = 0; k < 2; ++k)
        longest = std::max({longest, std::fabs(a[k] - b[k]), std::fabs(b[k] - c[k]), std::fabs(c[k] - a[k])});
    const int n = std::clamp(int(std::ceil(longest / (kLandSpacing * 0.75f))), 1, 64);
    for (int i = 0; i <= n; ++i)
        for (int j = 0; i + j <= n; ++j) {
            const float u = float(i) / float(n), v = float(j) / float(n), w = 1 - u - v;
            f(a[0] * w + b[0] * u + c[0] * v, a[1] * w + b[1] * u + c[1] * v, a[2] * w + b[2] * u + c[2] * v);
        }
}
}  // namespace

void buildTops(ExteriorCell& c) {
    CellTops& t = c.tops;
    t = CellTops();
    const int ox = c.x * kTopSide, oy = c.y * kTopSide;
    // Agua: los cuadros con algo de agua que se ve
    for (const WaterSurface& s : c.water) {
        if (s.placement >= 0 && c.scene.placements[size_t(s.placement)].hidden) continue;
        if (t.water.empty()) t.water.assign(size_t(kTopSide * kTopSide), kNone);
        for (size_t i = 0; i + 2 < s.indices.size(); i += 3) {
            const float *a = &s.vertices[size_t(s.indices[i]) * 4], *b = &s.vertices[size_t(s.indices[i + 1]) * 4],
                        *d = &s.vertices[size_t(s.indices[i + 2]) * 4];
            const float mx = (a[0] + b[0] + d[0]) / 3, my = (a[1] + b[1] + d[1]) / 3;
            if (a[3] + b[3] + d[3] <= 0) continue;
            const int x = square(mx) - ox, y = square(my) - oy;
            if (x < 0 || y < 0 || x >= kTopSide || y >= kTopSide) continue;
            float& w = t.water[size_t(y * kTopSide + x)];
            w = std::max(w, a[2]);
        }
    }
    // Objetos que se notan de lejos. Como mucho, una celda por cada lado (lo que se sale más no cabe)
    const CellScene& sc = c.scene;
    auto counts = [&](size_t i) {
        const Placement& p = sc.placements[i];
        return int(i) != c.terrainPlacement && !p.hidden && !p.actor && p.model >= 0 && p.radius >= 150;
    };
    float lo[2] = {1e30f, 1e30f}, hi[2] = {-1e30f, -1e30f};
    for (size_t i = 0; i < sc.placements.size(); ++i) {
        if (!counts(i)) continue;
        const Placement& p = sc.placements[i];
        for (int k = 0; k < 2; ++k) lo[k] = std::min(lo[k], p.center[k] - p.radius), hi[k] = std::max(hi[k], p.center[k] + p.radius);
    }
    if (lo[0] > hi[0]) return;
    t.x0 = std::max(square(lo[0]), ox - kTopSide), t.y0 = std::max(square(lo[1]), oy - kTopSide);
    t.w = std::min(square(hi[0]) + 1, ox + 2 * kTopSide) - t.x0, t.h = std::min(square(hi[1]) + 1, oy + 2 * kTopSide) - t.y0;
    if (t.w <= 0 || t.h <= 0) { t.w = t.h = 0; return; }
    t.top.assign(size_t(t.w) * size_t(t.h), kNone);
    std::vector<float> at;
    for (size_t i = 0; i < sc.placements.size(); ++i) {
        if (!counts(i)) continue;
        const Placement& p = sc.placements[i];
        for (const NifShape& s : sc.models[size_t(p.model)].shapes) {
            if (isWaterShape(s) || s.startsHidden || s.unlit || s.skinned) continue;
            at.resize(s.positions.size());
            for (size_t v = 0; v + 2 < s.positions.size(); v += 3)
                for (size_t r = 0; r < 3; ++r)
                    at[v + r] = p.m[r] * s.positions[v] + p.m[4 + r] * s.positions[v + 1] + p.m[8 + r] * s.positions[v + 2] + p.m[12 + r];
            for (size_t k = 0; k + 2 < s.indices.size(); k += 3)
                sprinkle(&at[size_t(s.indices[k]) * 3], &at[size_t(s.indices[k + 1]) * 3], &at[size_t(s.indices[k + 2]) * 3],
                         [&](float x, float y, float z) {
                             const int gx = square(x) - t.x0, gy = square(y) - t.y0;
                             if (gx < 0 || gy < 0 || gx >= t.w || gy >= t.h) return;
                             float& o = t.top[size_t(gy) * size_t(t.w) + size_t(gx)];
                             o = std::max(o, z);
                         });
        }
    }
}

void Skyline::begin(int cx, int cy) {
    x0_ = (cx - kCells / 2) * kTopSide, y0_ = (cy - kCells / 2) * kTopSide;
    for (std::vector<float>* g : {&ground_, &top_, &water_}) g->assign(size_t(kSide * kSide), kNone);
}

void Skyline::add(const ExteriorCell& c) {
    if (ground_.empty()) return;
    if (c.kind != ExteriorKind::Objects && c.kind != ExteriorKind::Terrain) return;
    const int ox = c.x * kTopSide - x0_, oy = c.y * kTopSide - y0_;
    if (ox >= 0 && oy >= 0 && ox < kSide && oy < kSide)
        for (int y = 0; y < kTopSide; ++y)
            for (int x = 0; x < kTopSide; ++x) {
                const size_t g = size_t((oy + y) * kSide + ox + x);
                if (c.hasLand) ground_[g] = c.terrain.heights[y * kLandSide + x];
                if (!c.tops.water.empty()) water_[g] = c.tops.water[size_t(y * kTopSide + x)];
            }
    const CellTops& t = c.tops;
    for (int y = 0; y < t.h; ++y) {
        const int gy = t.y0 + y - y0_;
        if (gy < 0 || gy >= kSide) continue;
        for (int x = std::max(0, x0_ - t.x0); x < t.w && t.x0 + x - x0_ < kSide; ++x) {
            float& o = top_[size_t(gy * kSide + t.x0 + x - x0_)];
            o = std::max(o, t.top[size_t(y) * size_t(t.w) + size_t(x)]);
        }
    }
}

void Skyline::march(const float eye[3], const SkyState& sky, int count, float dt) {
    if (ground_.empty()) return;
    const bool jump = dt <= 0 || std::hypot(eye[0] - eye_[0], eye[1] - eye_[1]) > 1000;
    if (jump) count = kDirs;
    for (int k = 0; k < 3; ++k) eye_[k] = eye[k];
    const float ex = eye[0] / kLandSpacing - float(x0_), ey = eye[1] / kLandSpacing - float(y0_);
    for (; count > 0; --count, next_ = (next_ + 1) % kDirs) {
        const float a = (float(next_) + 0.5f) * 6.2831853f / kDirs, dx = std::cos(a), dy = std::sin(a);
        Dir best;
        float far_ = kFar;  // la distancia de verdad, para la niebla
        float level = kNone;  // el agua que refleja en este rumbo: la primera que aparece
        for (float d = 0.5f; ; d += std::max(0.7f, d * 0.025f)) {
            const float x = ex + dx * d, y = ey + dy * d;
            const int gx = int(std::floor(x)), gy = int(std::floor(y));
            if (gx < 0 || gy < 0 || gx + 1 >= kSide || gy + 1 >= kSide) break;
            const size_t g = size_t(gy * kSide + gx);
            if (level == kNone) {  // lo que hay antes del agua no se refleja en ella
                if (water_[g] < eye[2]) level = water_[g];
                continue;
            }
            const float fx = x - float(gx), fy = y - float(gy);
            float land = kNone;
            if (std::min({ground_[g], ground_[g + 1], ground_[g + kSide], ground_[g + kSide + 1]}) > kNone)
                land = (ground_[g] * (1 - fx) + ground_[g + 1] * fx) * (1 - fy) + (ground_[g + kSide] * (1 - fx) + ground_[g + kSide + 1] * fx) * fy;
            // Los objetos, mezclados entre cuadros vecinos: con el cuadro a secas, mover la cabeza un centímetro cambiaba de cuadro
            // y el reflejo de un edificio entero aparecía y desaparecía
            const float bed = std::max(land, level), sx = std::floor(x - 0.5f), sy = std::floor(y - 0.5f), tx = x - 0.5f - sx, ty = y - 0.5f - sy;
            float tall = 0;
            for (int j = 0; j < 2; ++j)
                for (int i = 0; i < 2; ++i) {
                    const size_t o = size_t(std::max(0, int(sy) + j) * kSide + std::max(0, int(sx) + i));
                    // Lo que cuelga sobre el agua cerca del ojo (una pasarela, la cubierta de Rivet City) no llega hasta abajo: si
                    // contara, toda el agua de alrededor saldría de un solo color
                    const float far_ = water_[o] > kNone ? std::clamp(d / kRoof - 1, 0.0f, 1.0f) : 1.0f;
                    tall += std::max(0.0f, top_[o] - bed) * far_ * (i ? tx : 1 - tx) * (j ? ty : 1 - ty);
                }
            const float high = tall > 0 ? bed + tall : land;
            if (high <= level) continue;
            const float dist = d * kLandSpacing, t = std::min((high - 2 * level + eye[2]) / dist, kTanMax);  // desde el ojo reflejado
            if (best.dist == kFar && high > level + 6) best.dist = std::min(dist, kFar);
            if (t > best.tan) best.tan = t, far_ = dist, best.tall = std::clamp((high - eye[2]) / 60, 0.0f, 1.0f);
        }
        if (best.tan > -10) best.fog = skyFog(sky, far_);
        else best.tan = -0.1f;  // nada: por debajo de cualquier reflejo
        dirs_[next_] = best;
    }
    // Lo que se enseña va hacia lo calculado poco a poco: si algo cambia de golpe, el reflejo se funde en vez de saltar
    const float k = jump ? 1.0f : 1 - std::exp(-dt / kEase);
    for (int i = 0; i < kDirs; ++i) {
        Dir& s = shown_[i];
        const Dir& w = dirs_[i];
        s.tan += (w.tan - s.tan) * k, s.tall += (w.tall - s.tall) * k, s.fog += (w.fog - s.fog) * k;
        // La orilla, suavizada con los rumbos vecinos (unos 6 grados a cada lado): donde acaba, el reflejo se funde también de lado
        float near_ = 0;
        for (int j = -4; j <= 4; ++j) near_ += float(5 - std::abs(j)) / 25 / dirs_[(i + j + kDirs) % kDirs].dist;
        s.dist = 1 / (1 / s.dist + (near_ - 1 / s.dist) * k);
    }
}

Skyline::Dir Skyline::at(float x, float y) const {
    float u = std::atan2(y, x) / 6.2831853f * kDirs - 0.5f;
    const float f = std::floor(u), t = u - f;
    const Dir &a = shown_[(int(f) + kDirs) % kDirs], &b = shown_[(int(f) + 1 + kDirs) % kDirs];
    auto mix = [t](float p, float q) { return p + (q - p) * t; };
    return {mix(a.tan, b.tan), mix(a.dist, b.dist), mix(a.tall, b.tall), mix(a.fog, b.fog)};
}

void bankLight(const SkyState& s, float out[3]) {
    for (int k = 0; k < 3; ++k) out[k] = std::pow(std::min(s.ambientG[k] + s.sunlightG[k] * 0.45f, kSkyLightMax), 2.2f);
}

}  // namespace f3
