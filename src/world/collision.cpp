#include "collision.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstring>

namespace f3 {
namespace {

void sub(const float* a, const float* b, float* o) { o[0] = a[0] - b[0]; o[1] = a[1] - b[1]; o[2] = a[2] - b[2]; }
float dot(const float* a, const float* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
void cross(const float* a, const float* b, float* o) {
    o[0] = a[1] * b[2] - a[2] * b[1];
    o[1] = a[2] * b[0] - a[0] * b[2];
    o[2] = a[0] * b[1] - a[1] * b[0];
}

// Punto del triángulo más cercano a p (Ericson, "Real-Time Collision Detection", 5.1.5)
void closestOnTri(const float* p, const float* a, const float* b, const float* c, float* out) {
    float ab[3], ac[3], ap[3];
    sub(b, a, ab); sub(c, a, ac); sub(p, a, ap);
    float d1 = dot(ab, ap), d2 = dot(ac, ap);
    if (d1 <= 0 && d2 <= 0) { std::memcpy(out, a, 12); return; }
    float bp[3]; sub(p, b, bp);
    float d3 = dot(ab, bp), d4 = dot(ac, bp);
    if (d3 >= 0 && d4 <= d3) { std::memcpy(out, b, 12); return; }
    float vc = d1 * d4 - d3 * d2;
    if (vc <= 0 && d1 >= 0 && d3 <= 0) {
        float v = d1 / (d1 - d3);
        for (int k = 0; k < 3; ++k) out[k] = a[k] + v * ab[k];
        return;
    }
    float cp[3]; sub(p, c, cp);
    float d5 = dot(ab, cp), d6 = dot(ac, cp);
    if (d6 >= 0 && d5 <= d6) { std::memcpy(out, c, 12); return; }
    float vb = d5 * d2 - d1 * d6;
    if (vb <= 0 && d2 >= 0 && d6 <= 0) {
        float w = d2 / (d2 - d6);
        for (int k = 0; k < 3; ++k) out[k] = a[k] + w * ac[k];
        return;
    }
    float va = d3 * d6 - d5 * d4;
    if (va <= 0 && (d4 - d3) >= 0 && (d5 - d6) >= 0) {
        float w = (d4 - d3) / ((d4 - d3) + (d5 - d6));
        for (int k = 0; k < 3; ++k) out[k] = b[k] + w * (c[k] - b[k]);
        return;
    }
    float denom = 1.0f / (va + vb + vc);
    float v = vb * denom, w = vc * denom;
    for (int k = 0; k < 3; ++k) out[k] = a[k] + ab[k] * v + ac[k] * w;
}


NifXform placeXform(const Placement& p) {  // giro, escala y sitio
    NifXform m;
    m.s = std::sqrt(p.m[0] * p.m[0] + p.m[1] * p.m[1] + p.m[2] * p.m[2]);
    if (!(m.s > 1e-6f)) return m;
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) m.r[r * 3 + c] = p.m[c * 4 + r] / m.s;
        m.t[r] = p.m[12 + r];
    }
    return m;
}
}  // namespace

void CollisionWorld::build(const CellScene& scene) {
    tris_.clear();
    grid_.clear();
    water_.clear();
    stairs_.clear();
    hasWaterPlane_ = scene.hasWater;
    waterPlane_ = scene.waterHeight;
    std::memcpy(waterArea_, scene.waterArea, sizeof(waterArea_));
    waterType_ = scene.waterType;
    nonSolid_.clear();
    changed();
    off_.assign(scene.placements.size(), 0);
    first_.assign(scene.placements.size() + 1, 0);
    rock_.assign(scene.placements.size(), 0);
    building_.assign(scene.placements.size(), 0);
    soft_.assign(scene.placements.size(), 0), moved_.assign(scene.placements.size(), 0);
    sheets_.clear(), sheetGrid_.clear();
    loose_.assign(scene.placements.size(), 0);
    seat_.assign(scene.placements.size(), 0);
    rocks_ = false;
    posed_.clear();
    looseAt_.clear();
    for (size_t pi = 0; pi < scene.placements.size(); ++pi) {
        const Placement& p = scene.placements[pi];
        first_[pi] = uint32_t(tris_.size());
        if (p.hidden) off_[pi] = kOff;
        if (!p.actor && p.model >= 0 && size_t(p.model) < scene.modelKeys.size())
            for (const char* w : {"rock", "boulder", "cliff"}) rock_[pi] |= scene.modelKeys[size_t(p.model)].find(w) != std::string::npos;
        rocks_ = rocks_ || rock_[pi];
        building_[pi] = rock_[pi];
        if (!p.actor && p.model >= 0 && size_t(p.model) < scene.modelKeys.size())
            for (const char* w : {"furniture", "chair", "stool", "bench"}) seat_[pi] |= scene.modelKeys[size_t(p.model)].find(w) != std::string::npos;
        if (!p.actor && p.model >= 0 && size_t(p.model) < scene.modelKeys.size())
            for (const char* w : {"architecture", "dungeons", "door", "gate"}) building_[pi] |= scene.modelKeys[size_t(p.model)].find(w) != std::string::npos;
        if (p.actor || p.ghost) continue;  // los personajes no hacen de suelo ni de pared (de momento)
        if (p.wall) { addWall(p, int(pi)); continue; }
        const bool ladder = size_t(p.model) < scene.modelKeys.size() &&
                            scene.modelKeys[p.model].find("rclgstairs01.nif") != std::string::npos;
        if (ladder && p.m[10] > 0.01f)
            stairs_.push_back({int(pi), p.m[12], p.m[13], p.m[14], p.m[4] / p.m[10], p.m[5] / p.m[10], p.m[10]});
        const NifModel& model = scene.models[size_t(p.model)];
        loose_[pi] = model.looseMass > 0;
        if (loose_[pi]) looseAt_[int(pi)] = placeXform(p);
        soft_[pi] = model.soft;
        for (size_t i = 0; i + 9 <= model.floor.size(); i += 9) {
            Sheet s;
            s.placement = int(pi);
            float* to[3] = {s.a, s.b, s.c};
            for (int v = 0; v < 3; ++v)
                for (int r = 0; r < 3; ++r)
                    to[v][r] = p.m[r] * model.floor[i + size_t(v) * 3] + p.m[4 + r] * model.floor[i + size_t(v) * 3 + 1] + p.m[8 + r] * model.floor[i + size_t(v) * 3 + 2] + p.m[12 + r];
            for (int gx = int(std::floor(std::min({s.a[0], s.b[0], s.c[0]}) / kCell)); gx <= int(std::floor(std::max({s.a[0], s.b[0], s.c[0]}) / kCell)); ++gx)
                for (int gy = int(std::floor(std::min({s.a[1], s.b[1], s.c[1]}) / kCell)); gy <= int(std::floor(std::max({s.a[1], s.b[1], s.c[1]}) / kCell)); ++gy)
                    sheetGrid_[key(gx, gy)].push_back(uint32_t(sheets_.size()));
            sheets_.push_back(s);
        }
        for (size_t i = 0; i + 9 <= model.walls.size(); i += 9) {  // paran a quien anda, no a los rayos
            Tri t{};
            t.placement = int(pi), t.shape = 0xffff, t.unseen = t.wall = true;
            float* to[3] = {t.a, t.b, t.c};
            for (int v = 0; v < 3; ++v)
                for (int r = 0; r < 3; ++r)
                    to[v][r] = p.m[r] * model.walls[i + size_t(v) * 3] + p.m[4 + r] * model.walls[i + size_t(v) * 3 + 1] + p.m[8 + r] * model.walls[i + size_t(v) * 3 + 2] + p.m[12 + r];
            float e1[3], e2[3];
            sub(t.b, t.a, e1), sub(t.c, t.a, e2), cross(e1, e2, t.n);
            const float len = std::sqrt(dot(t.n, t.n));
            if (len < 1e-4f) continue;
            for (float& v : t.n) v /= len;
            tris_.push_back(t);
            toGrid(uint32_t(tris_.size() - 1), true);
        }
        // Lo que una animación enseñará más tarde, como el agujero de una pared que aún está entera, no choca todavía
        std::vector<NifXform> rest;
        if (size_t(p.model) < scene.modelAnims.size() && scene.modelAnims[size_t(p.model)])
            hideShapes(model, *scene.modelAnims[size_t(p.model)], nullptr, 0, rest);
        for (size_t si = 0; si < model.shapes.size(); ++si) {
            const NifShape& s = model.shapes[si];
            const bool gone = si < rest.size() && rest[si].s == 0;
            if (gone) posed_[(uint64_t(pi) << 32) | si].gone = true;
            const bool water = s.propertyTypes.find("WaterShaderProperty") != std::string::npos;
            const Surface surface = surfaceFromTexture(s.diffuse);
            if (water) {
                // Agua de un modelo: no choca; se guarda su superficie para nadar
                size_t nv = s.positions.size() / 3;
                std::vector<float> w(nv * 3);
                for (size_t i = 0; i < nv; ++i)
                    for (int r = 0; r < 3; ++r)
                        w[i * 3 + r] = p.m[r] * s.positions[i * 3] + p.m[4 + r] * s.positions[i * 3 + 1] +
                                       p.m[8 + r] * s.positions[i * 3 + 2] + p.m[12 + r];
                for (size_t t = 0; t + 2 < s.indices.size(); t += 3) {
                    Tri tr{};
                    tr.placement = int(pi);
                    std::memcpy(tr.a, &w[s.indices[t] * 3], 12);
                    std::memcpy(tr.b, &w[s.indices[t + 1] * 3], 12);
                    std::memcpy(tr.c, &w[s.indices[t + 2] * 3], 12);
                    water_.push_back(tr);
                }
                continue;
            }
            // Brillos, conos de luz, cristales: no chocan. Lo que lleva mezcla y recorte a la vez (carreteras,
            // aceras, bordes rotos) es sólido: el recorte solo quita los bordes.
            if (s.unlit || (s.alphaBlend && !s.alphaTest)) continue;
            size_t nv = s.positions.size() / 3;
            std::vector<float> w(nv * 3);
            for (size_t i = 0; i < nv; ++i)
                for (int r = 0; r < 3; ++r)
                    w[i * 3 + r] = p.m[r] * s.positions[i * 3] + p.m[4 + r] * s.positions[i * 3 + 1] +
                                   p.m[8 + r] * s.positions[i * 3 + 2] + p.m[12 + r];
            for (size_t t = 0; t + 2 < s.indices.size(); t += 3) {
                Tri tr;
                tr.placement = int(pi);
                tr.shape = uint16_t(si);
                std::memcpy(tr.a, &w[s.indices[t] * 3], 12);
                std::memcpy(tr.b, &w[s.indices[t + 1] * 3], 12);
                std::memcpy(tr.c, &w[s.indices[t + 2] * 3], 12);
                float e1[3], e2[3];
                sub(tr.b, tr.a, e1);
                sub(tr.c, tr.a, e2);
                cross(e1, e2, tr.n);
                float len = std::sqrt(dot(tr.n, tr.n));
                if (len < 1e-4f) continue;
                for (float& v : tr.n) v /= len;
                tr.wall = std::fabs(tr.n[2]) < 0.7f;  // más de ~45°: pared
                tr.surface = surface;
                tr.ladder = ladder;
                tr.gone = gone;
                uint32_t idx = uint32_t(tris_.size());
                tris_.push_back(tr);
                if (!gone) toGrid(idx, true);
            }
        }
    }
    first_[scene.placements.size()] = uint32_t(tris_.size());
    stamp_.assign(tris_.size(), 0);
    plant();
}

void CollisionWorld::fit(uint32_t at) {
    Box& x = tree_[at];
    for (int k = 0; k < 3; ++k) x.lo[k] = 1e30f, x.hi[k] = -1e30f;
    for (uint32_t i = 0; i < x.count; ++i) {
        const Tri& t = tris_[order_[x.first + i]];
        for (const float* v : {t.a, t.b, t.c})
            for (int k = 0; k < 3; ++k) x.lo[k] = std::min(x.lo[k], v[k]), x.hi[k] = std::max(x.hi[k], v[k]);
    }
    if (!x.count)
        for (uint32_t c : {at + 1, x.first})
            for (int k = 0; k < 3; ++k) x.lo[k] = std::min(x.lo[k], tree_[c].lo[k]), x.hi[k] = std::max(x.hi[k], tree_[c].hi[k]);
}

void CollisionWorld::plant() {
    constexpr uint32_t kLeaf = 4;
    const uint32_t n = uint32_t(tris_.size());
    tree_.clear(), parent_.clear(), order_.resize(n), leaf_.assign(n, 0);
    if (!n) return;
    tree_.reserve(n), parent_.reserve(n);
    std::vector<std::array<float, 3>> mid(n);
    for (uint32_t i = 0; i < n; ++i) {
        order_[i] = i;
        const Tri& t = tris_[i];
        for (int k = 0; k < 3; ++k) mid[i][size_t(k)] = std::min({t.a[k], t.b[k], t.c[k]}) + std::max({t.a[k], t.b[k], t.c[k]});
    }
    struct Todo { uint32_t first, count, parent; bool second; };
    std::vector<Todo> todo{{0, n, 0, false}};
    while (!todo.empty()) {
        const Todo w = todo.back();
        todo.pop_back();
        const uint32_t at = uint32_t(tree_.size());
        tree_.emplace_back();
        parent_.push_back(w.parent);
        if (w.second) tree_[w.parent].first = at;
        if (w.count <= kLeaf) {
            tree_[at].first = w.first, tree_[at].count = w.count;
            for (uint32_t i = 0; i < w.count; ++i) leaf_[order_[w.first + i]] = at;
            continue;
        }
        float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
        for (uint32_t i = w.first; i < w.first + w.count; ++i)
            for (size_t k = 0; k < 3; ++k) lo[k] = std::min(lo[k], mid[order_[i]][k]), hi[k] = std::max(hi[k], mid[order_[i]][k]);
        size_t axis = 0;
        for (size_t k = 1; k < 3; ++k) if (hi[k] - lo[k] > hi[axis] - lo[axis]) axis = k;
        const uint32_t half = w.count / 2;
        std::nth_element(order_.begin() + w.first, order_.begin() + w.first + half, order_.begin() + w.first + w.count, [&](uint32_t a, uint32_t b) {
            return mid[a][axis] != mid[b][axis] ? mid[a][axis] < mid[b][axis] : a < b;
        });
        todo.push_back({w.first + half, w.count - half, at, true});
        todo.push_back({w.first, half, at, false});  // esta sale antes: queda en at + 1
    }
    for (uint32_t i = uint32_t(tree_.size()); i-- > 0;) fit(i);  // las de dentro van siempre detrás
}

template <typename F>
void CollisionWorld::alongRay(const float o[3], const float dir[3], float far, F&& f) const {
    if (tree_.empty()) return;
    float inv[3];
    for (int k = 0; k < 3; ++k) inv[k] = std::fabs(dir[k]) > 1e-12f ? 1 / dir[k] : (dir[k] < 0 ? -1e12f : 1e12f);
    // A qué distancia entra en la caja (con una pizca de más, por el redondeo), o más que far si no la toca
    const auto enter = [&](const Box& x) {
        float in = 0, out = far;
        for (int k = 0; k < 3; ++k) {
            const float a = (x.lo[k] - 0.05f - o[k]) * inv[k], b = (x.hi[k] + 0.05f - o[k]) * inv[k];
            in = std::max(in, std::min(a, b)), out = std::min(out, std::max(a, b));
        }
        return in <= out ? in : 1e30f;
    };
    struct Later { uint32_t box; float at; };
    Later later[64];  // partiendo siempre por la mitad, 32 niveles dan para más triángulos de los que caben
    int n = 0;
    if (const float d = enter(tree_[0]); d <= far) later[n++] = {0, d};
    while (n) {
        const Later l = later[--n];
        if (l.at > far) continue;
        const Box& x = tree_[l.box];
        if (x.count) {
            for (uint32_t i = 0; i < x.count; ++i) if (!tris_[order_[x.first + i]].gone && f(order_[x.first + i], far)) return;
            continue;
        }
        const Later a{l.box + 1, enter(tree_[l.box + 1])}, b{x.first, enter(tree_[x.first])};
        const bool swap = a.at > b.at;  // la de más cerca, la última: sale antes
        if ((swap ? a : b).at <= far) later[n++] = swap ? a : b;
        if ((swap ? b : a).at <= far) later[n++] = swap ? b : a;
    }
}

// Una pared invisible: caja, esfera o plano (una caja de media unidad de fondo ya en los datos)
void CollisionWorld::addWall(const Placement& p, int placement) {
    const auto put = [&](const float* a, const float* b, const float* c) {
        Tri t{};
        const float* from[3] = {a, b, c};
        float* to[3] = {t.a, t.b, t.c};
        for (int v = 0; v < 3; ++v)
            for (int r = 0; r < 3; ++r) to[v][r] = p.m[r] * from[v][0] + p.m[4 + r] * from[v][1] + p.m[8 + r] * from[v][2] + p.m[12 + r];
        float e1[3], e2[3];
        sub(t.b, t.a, e1), sub(t.c, t.a, e2), cross(e1, e2, t.n);
        const float len = std::sqrt(dot(t.n, t.n));
        if (len < 1e-4f) return;
        for (float& n : t.n) n /= len;
        if (t.n[2] < -0.7f) return;  // la cara de abajo no hace de suelo
        t.placement = placement, t.unseen = true;
        t.wall = t.n[2] < 0.7f;
        tris_.push_back(t);
        toGrid(uint32_t(tris_.size() - 1), true);
    };
    const float* h = p.wallHalf;
    if (p.wall == Placement::kWallSphere) {
        constexpr int kRound = 16, kRings = 8;
        const auto at = [&](int ring, int k, float* o) {
            const float up = 3.14159265f * float(ring) / kRings, a = 6.2831853f * float(k % kRound) / kRound;
            o[0] = h[0] * std::sin(up) * std::cos(a), o[1] = h[0] * std::sin(up) * std::sin(a), o[2] = h[0] * std::cos(up);
        };
        for (int r = 0; r < kRings; ++r)
            for (int k = 0; k < kRound; ++k) {
                float a[3], b[3], c[3], d[3];
                at(r, k, a), at(r + 1, k, b), at(r + 1, k + 1, c), at(r, k + 1, d);
                put(a, b, c), put(a, c, d);
            }
        return;
    }
    for (int axis = 0; axis < 3; ++axis)
        for (float side : {-1.0f, 1.0f}) {
            const int u = (axis + 1) % 3, v = (axis + 2) % 3;
            float q[4][3];
            for (int k = 0; k < 4; ++k) {
                q[k][axis] = side * h[axis];
                q[k][u] = side * (k == 1 || k == 2 ? h[u] : -h[u]);
                q[k][v] = k >= 2 ? h[v] : -h[v];
            }
            put(q[0], q[1], q[2]), put(q[0], q[2], q[3]);
        }
}

// Apunta un triángulo en las casillas que toca, o lo quita
void CollisionWorld::toGrid(uint32_t tri, bool add) {
    const Tri& t = tris_[tri];
    int lo[2], hi[2];
    for (int k = 0; k < 2; ++k) {
        lo[k] = int(std::floor(std::min({t.a[k], t.b[k], t.c[k]}) / kCell));
        hi[k] = int(std::floor(std::max({t.a[k], t.b[k], t.c[k]}) / kCell));
    }
    if (add)
        for (int k = 0; k < 2; ++k) lo_[k] = std::min(lo_[k], lo[k]), hi_[k] = std::max(hi_[k], hi[k]);
    for (int gx = lo[0]; gx <= hi[0]; ++gx)
        for (int gy = lo[1]; gy <= hi[1]; ++gy) {
            std::vector<uint32_t>& v = grid_[key(gx, gy)];
            if (add) v.push_back(tri);
            else if (auto it = std::find(v.begin(), v.end(), tri); it != v.end()) *it = v.back(), v.pop_back();
        }
}

void CollisionWorld::shift(uint32_t tri, const NifXform& x) {
    Tri& t = tris_[tri];
    float q[3];
    for (float* v : {t.a, t.b, t.c}) x.apply(v, q), std::memcpy(v, q, sizeof q);
    x.applyDir(t.n, q);
    const float len = std::sqrt(dot(q, q));
    if (len > 1e-6f)
        for (int k = 0; k < 3; ++k) t.n[k] = q[k] / len;
    t.wall = std::fabs(t.n[2]) < 0.7f;
}

// Las cajas de dentro llevan siempre un número mayor
void CollisionWorld::refit(std::vector<uint32_t>& leaves) {
    std::make_heap(leaves.begin(), leaves.end());
    while (!leaves.empty()) {
        const uint32_t at = leaves.front();
        while (!leaves.empty() && leaves.front() == at) std::pop_heap(leaves.begin(), leaves.end()), leaves.pop_back();
        fit(at);
        if (at) leaves.push_back(parent_[at]), std::push_heap(leaves.begin(), leaves.end());
    }
}

void CollisionWorld::looseNear(const float pos[3], float reach, std::vector<int>& out) const {
    out.clear();
    forNear(pos[0] - reach, pos[1] - reach, pos[0] + reach, pos[1] + reach, [&](const Tri& t) {
        if (!loose_[size_t(t.placement)] || std::find(out.begin(), out.end(), t.placement) != out.end()) return;
        CollisionTri c;
        std::memcpy(c.a, t.a, sizeof c.a), std::memcpy(c.b, t.b, sizeof c.b), std::memcpy(c.c, t.c, sizeof c.c);
        float gap = reach, near[2];
        if (bodyGapTo(c, pos[0], pos[1], pos[2] + kStepHeight, pos[2] + kHeight, gap, near)) out.push_back(t.placement);
    });
}

bool CollisionWorld::settle(const CellScene& scene, int placement, const float player[3], float room) {
    const auto at = looseAt_.find(placement);
    if (at == looseAt_.end() || off_[size_t(placement)] == kOpened) return true;
    const uint32_t first = first_[size_t(placement)], last = first_[size_t(placement) + 1];
    const NifXform to = placeXform(scene.placements[size_t(placement)]);
    if (std::memcmp(&to, &at->second, sizeof to)) {
        const NifXform x = to * at->second.inverse();
        std::vector<uint32_t> leaves;
        for (uint32_t i = first; i < last; ++i) {
            if (!tris_[i].gone) toGrid(i, false);
            shift(i, x);
            if (!tris_[i].gone) toGrid(i, true), leaves.push_back(leaf_[i]);
        }
        refit(leaves);
        at->second = to;
        changed();
    }
    const auto free = [&](float x, float y, float zLo, float zHi, float away) {
        for (uint32_t i = first; i < last; ++i) {
            const Tri& t = tris_[i];
            if (t.gone) continue;
            CollisionTri c;
            std::memcpy(c.a, t.a, sizeof c.a), std::memcpy(c.b, t.b, sizeof c.b), std::memcpy(c.c, t.c, sizeof c.c);
            float near[2];
            if (bodyGapTo(c, x, y, zLo, zHi, away, near)) return false;
        }
        return true;
    };
    // Lo que se queda por debajo de un escalón no encierra a nadie
    if (player && !free(player[0], player[1], player[2] + kStepHeight, player[2] + kHeight, room)) return false;
    for (const Actor& a : actors_)
        if (a.solid && !off_[size_t(a.placement)] && !free(a.x, a.y, a.z + kStepHeight, a.z + a.height, a.radius)) return false;
    setEnabled(placement, true);
    return true;
}

void CollisionWorld::poseShapes(const CellScene& scene, int placement, const std::vector<NifXform>& deltas) {
    if (placement < 0 || size_t(placement) + 1 >= first_.size()) return;
    const Placement& p = scene.placements[size_t(placement)];
    const NifXform m = placeXform(p);
    if (!(m.s > 1e-6f)) return;
    const NifXform inv = m.inverse();
    // De dónde están ahora los triángulos de cada forma a dónde tienen que estar; las quietas no se tocan. Con escala 0 (hideShapes)
    // se quitan de en medio sin moverlos, y al volver a verse siguen desde donde estaban
    std::vector<NifXform> move(deltas.size());
    enum : uint8_t { kStay, kMove, kHide };
    std::vector<uint8_t> moves(deltas.size(), kStay);
    bool any = false;
    for (size_t i = 0; i < deltas.size(); ++i) {
        Posed& now = posed_.try_emplace((uint64_t(uint32_t(placement)) << 32) | i).first->second;
        if (deltas[i].s == 0) {
            if (now.gone) continue;
            now.gone = any = true;
            moves[i] = kHide;
            continue;
        }
        NifXform& was = now.at;
        float change = std::fabs(deltas[i].s - was.s) * 1000;
        for (int k = 0; k < 9; ++k) change = std::max(change, std::fabs(deltas[i].r[k] - was.r[k]) * 1000);  // a 1000 unidades
        for (int k = 0; k < 3; ++k) change = std::max(change, std::fabs(deltas[i].t[k] - was.t[k]));
        if (change < 0.5f && !now.gone) continue;
        now.gone = false;
        move[i] = m * deltas[i] * was.inverse() * inv;
        was = deltas[i];
        moves[i] = kMove;
        any = true;
    }
    if (!any) return;
    changed();
    moved_[size_t(placement)] = 1;
    std::vector<uint32_t> touched;
    for (uint32_t i = first_[size_t(placement)]; i < first_[size_t(placement) + 1]; ++i) {
        Tri& t = tris_[i];
        if (t.shape >= moves.size() || !moves[t.shape]) continue;
        if (!t.gone) toGrid(i, false);
        t.gone = moves[t.shape] == kHide;
        if (t.gone) continue;
        shift(i, move[t.shape]);
        toGrid(i, true);
        touched.push_back(leaf_[i]);
    }
    refit(touched);
}

void actorSize(const CellScene& scene, const Placement& p, float& radius, float& height) {
    float s = std::sqrt(p.m[0] * p.m[0] + p.m[1] * p.m[1] + p.m[2] * p.m[2]);
    if (!(s > 0.01f)) s = 1.0f;
    // Tamaño según la caja de su modelo (en reposo, espacio del actor: pies en el origen). Una cucaracha y un
    // behemoth no ocupan lo mismo. El radio sale de la media del ancho y el fondo (los brazos abiertos de una
    // persona no cuentan entero); sin geometría, el cilindro por defecto.
    float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
    if (p.model >= 0 && size_t(p.model) < scene.models.size())
        for (const NifShape& sh : scene.models[size_t(p.model)].shapes)
            for (size_t i = 0; i + 2 < sh.positions.size(); i += 3)
                for (int k = 0; k < 3; ++k) {
                    lo[k] = std::min(lo[k], sh.positions[i + size_t(k)]);
                    hi[k] = std::max(hi[k], sh.positions[i + size_t(k)]);
                }
    radius = CollisionWorld::kActorRadius, height = CollisionWorld::kActorHeight;
    if (hi[0] > lo[0] && hi[1] > lo[1] && hi[2] > 0) {
        radius = std::clamp(0.25f * ((hi[0] - lo[0]) + (hi[1] - lo[1])), 6.0f, 250.0f);
        height = std::clamp(hi[2], 12.0f, 800.0f);
    }
    radius *= s;
    height *= s;
}

void CollisionWorld::setActors(const CellScene& scene) {
    actors_.clear();
    for (size_t pi = 0; pi < scene.placements.size(); ++pi) {
        const Placement& p = scene.placements[pi];
        if (!p.actor || p.hidden) continue;  // escondido (Disable): no choca
        float radius, height;
        actorSize(scene, p, radius, height);
        bool solid = std::find(nonSolid_.begin(), nonSolid_.end(), int(pi)) == nonSolid_.end();
        actors_.push_back({p.m[12], p.m[13], p.m[14], radius, height, int(pi), solid});
    }
}

void CollisionWorld::changed() {
    static std::atomic<uint32_t> next{0};  // las celdas se montan en varios hilos
    version_ = ++next;
}

void CollisionWorld::setEnabled(int placement, bool on) {
    if (placement < 0 || size_t(placement) >= off_.size()) return;
    uint8_t& o = off_[size_t(placement)];
    const uint8_t to = on ? kSolid : kOff;
    if (o != to) o = to, changed();
}

void CollisionWorld::setOpened(int placement) {
    if (placement < 0 || size_t(placement) >= off_.size() || off_[size_t(placement)] == kOpened) return;
    off_[size_t(placement)] = kOpened, changed();
}

template <typename F>
void CollisionWorld::forNear(float x0, float y0, float x1, float y1, F&& f, bool opened) const {
    if (++stampValue_ == 0) {
        std::fill(stamp_.begin(), stamp_.end(), 0);
        stampValue_ = 1;
    }
    for (int gx = int(std::floor(x0 / kCell)); gx <= int(std::floor(x1 / kCell)); ++gx)
        for (int gy = int(std::floor(y0 / kCell)); gy <= int(std::floor(y1 / kCell)); ++gy) {
            auto it = grid_.find(key(gx, gy));
            if (it == grid_.end()) continue;
            for (uint32_t i : it->second) {
                if (stamp_[i] == stampValue_) continue;
                stamp_[i] = stampValue_;
                if (soft_[size_t(tris_[i].placement)]) continue;
                if (const uint8_t o = off_[size_t(tris_[i].placement)]; o == kOff || (o == kOpened && !opened)) continue;
                f(tris_[i]);
            }
        }
}

namespace {
// Altura del triángulo t en (x, y) si (x, y) cae dentro en planta
bool heightIn(const float* a, const float* b, const float* c, float x, float y, float& h) {
    float v0x = b[0] - a[0], v0y = b[1] - a[1];
    float v1x = c[0] - a[0], v1y = c[1] - a[1];
    float v2x = x - a[0], v2y = y - a[1];
    float den = v0x * v1y - v1x * v0y;
    if (std::fabs(den) < 1e-6f) return false;
    float u = (v2x * v1y - v1x * v2y) / den;
    float v = (v0x * v2y - v2x * v0y) / den;
    if (u < 0 || v < 0 || u + v > 1) return false;
    h = a[2] + u * (b[2] - a[2]) + v * (c[2] - a[2]);
    return true;
}
}  // namespace

const CollisionWorld::Tri* CollisionWorld::floorAt(float x, float y, float zTop, float zBottom, float& z, bool seats) const {
    // Lo de una puerta abierta solo cuenta si no hay otro suelo a mano (dos escalones): su canto de abajo no es un bache
    const Tri *floor = nullptr, *door = nullptr;
    float best = zBottom, top = zBottom;
    forNear(x, y, x, y, [&](const Tri& t) {
        float h;
        if (t.wall || (!seats && seat_[size_t(t.placement)]) || !heightIn(t.a, t.b, t.c, x, y, h) || h > zTop) return;
        if (off_[size_t(t.placement)] == kOpened) {
            if (h >= top) top = h, door = &t;
        } else if (h >= best) {
            best = h, floor = &t;
        }
    }, true);
    if (door && (!floor || (top > best && best < zTop - 2 * kStepHeight))) best = top, floor = door;
    if (floor) z = best;
    return floor;
}

bool CollisionWorld::groundHeight(float x, float y, float zTop, float zBottom, float& z, bool seats) const {
    bool found = floorAt(x, y, zTop, zBottom, z, seats) != nullptr;
    // RCLgStairs01: siete desniveles de 32, con ranuras entre las huellas. La rampa une sus bordes delanteros.
    for (const Stair& s : stairs_) {
        if (off_[s.placement] != kSolid) continue;
        const float u = ((x - s.x) * s.fx + (y - s.y) * s.fy) / s.scale;
        const float v = ((x - s.x) * s.fy - (y - s.y) * s.fx) / s.scale;
        if (u < -88 || u > 90 || std::fabs(v - 4) > 54) continue;
        const float h = s.z + s.scale * std::min(224.0f, (u + 88) * (224.0f / 156));
        if (h >= zBottom && h <= zTop && (!found || h > z)) z = h, found = true;
    }
    return found;
}

bool CollisionWorld::groundSurface(float x, float y, float zTop, float zBottom, Surface& out) const {
    float z;
    const Tri* t = floorAt(x, y, zTop, zBottom, z);
    if (t) out = t->surface;
    return t != nullptr;
}

bool CollisionWorld::waterAt(float x, float y, float zTop, float& z, bool deep) const {
    bool found = false;
    float best = -1e30f;
    if (hasWaterPlane_ && x >= waterArea_[0] && x < waterArea_[2] && y >= waterArea_[1] && y < waterArea_[3] &&
        (deep || waterPlane_ <= zTop))
        best = waterPlane_, found = true;
    for (const Tri& t : water_) {
        float h;
        if (heightIn(t.a, t.b, t.c, x, y, h) && h <= zTop && h > best) best = h, found = true;
    }
    if (found) z = best;
    return found;
}

Surface surfaceFromTexture(const std::string& texture) {
    std::string t = texture;
    for (char& c : t) c = char(std::tolower(static_cast<unsigned char>(c)));
    auto has = [&](const char* w) { return t.find(w) != std::string::npos; };
    if (has("water")) return Surface::Water;
    if (has("grass")) return Surface::Grass;
    if (has("gravel")) return Surface::Gravel;
    if (has("wood") || has("plank") || has("board") || has("crate") || has("pallet")) return Surface::Wood;
    if (has("duct") || has("pipe") || has("vent")) return Surface::MetalHollow;
    if (has("sheet") || has("corrugat") || has("tin") || has("shack") || has("scrap")) return Surface::MetalSheet;
    if (has("metal") || has("steel") || has("iron") || has("grate") || has("catwalk") || has("vault") ||
        has("rust"))
        return Surface::MetalSolid;
    if (has("rubble") || has("debris") || has("broken") || has("crack") || has("rock")) return Surface::ConcBroken;
    if (has("landscape\\") || has("dirt") || has("mud") || has("sand") || has("ground") || has("wasteland"))
        return Surface::Dirt;
    return Surface::ConcSolid;  // hormigón, baldosa, ladrillo, asfalto... y lo que no se sabe
}

const char* surfaceFolder(Surface s) {
    static const char* names[] = {"conc_solid", "conc_broken", "dirt",         "grass", "gravel",
                                  "metal_solid", "metal_sheet", "metal_hollow", "wood",  "water"};
    return size_t(s) < sizeof(names) / sizeof(names[0]) ? names[size_t(s)] : "conc_solid";
}

bool flyStep(FlyState& s, float pos[3], const float vel[3], bool up, bool down, float dt, const WalkFn& walk, float lift) {
    if (!s.flying) {
        if (!up && !(lift > 0)) return false;
        s.flying = true, s.vz = 0;
    }
    if (dt <= 0) return true;
    const float target = down ? -FlyState::kRise : up ? FlyState::kRise : lift != 0 ? lift * FlyState::kLift : vel[2];
    s.vz += (target - s.vz) * std::min(1.0f, 5.0f * dt);
    if (!up && !down && lift == 0 && std::fabs(vel[2]) < 1 && std::fabs(s.vz) < 3) s.vz = 0;
    float vz = s.vz + CollisionWorld::kGravity * dt;  // la que quita walk, que es la de caer
    if (vz == 0) vz = 0.01f;                          // 0 es estar de pie
    const float before = pos[2];
    if (walk(pos, vel[0] * dt, vel[1] * dt, vz, dt)) {
        s = {};
        return true;
    }
    if (s.vz > 0 && pos[2] <= before) s.vz = 0;       // el techo
    return true;
}

bool swimStep(SwimState& s, float pos[3], const float vel[3], float waterZ, float& velZ, float dt, const WalkFn& walk,
              const GroundFn& ground) {
    const float floatZ = waterZ - SwimState::kSwimDepth;
    s.wading = pos[2] < waterZ;
    float g;
    bool hasG = ground(pos[0], pos[1], pos[2] + CollisionWorld::kStepHeight, pos[2] - 4096.0f, g);
    if (!s.swimming) {
        // Se empieza a nadar al llegar los pies a la altura de flotar donde el fondo queda más abajo
        if (!(pos[2] <= floatZ + 1 && (!hasG || g < floatZ - 2))) {
            s.underwater = pos[2] + SwimState::kEyes < waterZ;
            return false;
        }
        s.swimming = true;
    }
    // En horizontal, los choques de siempre; la altura se lleva aquí
    const float z0 = pos[2];
    float vz = 0;
    walk(pos, vel[0] * dt, vel[1] * dt, vz, dt);
    pos[2] = z0;
    // Vertical: hacia la velocidad pedida con algo de inercia (también frena la caída al entrar en el agua)
    float target = vel[2];
    if (std::fabs(target) < 1 && pos[2] < floatZ - 1) target = 40;  // sin moverse, sube despacio
    velZ += (target - velZ) * std::min(1.0f, 4.0f * dt);
    float nz = pos[2] + velZ * dt;
    if (nz > floatZ) {
        nz = floatZ;
        if (velZ > 0) velZ = 0;
    }
    float gg;
    if (ground(pos[0], pos[1], nz + CollisionWorld::kStepHeight, nz - 4096.0f, gg) && nz < gg) {
        nz = gg;
        if (velZ < 0) velZ = 0;
    }
    pos[2] = nz;
    // Fondo a la altura de flotar (la orilla): se vuelve a andar
    if (ground(pos[0], pos[1], pos[2] + CollisionWorld::kStepHeight, pos[2] - 4096.0f, gg) && gg >= floatZ - 4) {
        s.swimming = false;
        pos[2] = std::max(pos[2], gg);
        velZ = 0;
    }
    s.wading = pos[2] < waterZ;
    s.underwater = pos[2] + SwimState::kEyes < waterZ;
    return true;
}

// Empuja el cuerpo fuera de las paredes cercanas (solo en horizontal)
bool CollisionWorld::hiddenFloor(float x, float y, float zTop, float zBottom, float& z) const {
    const auto it = sheetGrid_.find(key(int(std::floor(x / kCell)), int(std::floor(y / kCell))));
    if (it == sheetGrid_.end()) return false;
    bool found = false;
    for (const uint32_t i : it->second) {
        const Sheet& s = sheets_[i];
        float h;
        if (off_[size_t(s.placement)] != kSolid || moved_[size_t(s.placement)] || !heightIn(s.a, s.b, s.c, x, y, h) || h > zTop || h < zBottom) continue;
        zBottom = z = h, found = true;
    }
    return found;
}

bool CollisionWorld::supportHeight(float x, float y, float zTop, float zBottom, float& z) const {
    bool found = false;
    float best = zBottom;
    forNear(x, y, x, y, [&](const Tri& t) {
        float h;
        if (!t.wall || std::fabs(t.n[2]) < 0.2f || !heightIn(t.a, t.b, t.c, x, y, h) || h > zTop || h < best) return;
        best = h, found = true;
    });
    for (float r : {kRadius * 0.5f, kRadius})
        for (int k = 0; k < 8 && !found; ++k) {
            const float a = float(k) * 0.78539816f;
            float h;
            if (groundHeight(x + std::sin(a) * r, y + std::cos(a) * r, zTop, zBottom, h)) best = std::max(best, h), found = true;
        }
    if (found) z = best;
    return found;
}

void CollisionWorld::pushOut(float pos[3], const std::vector<int>* skip) const {
    // Tres esferas a lo largo del cuerpo, por encima de la altura de escalón
    const float heights[3] = {kStepHeight + kRadius, (kStepHeight + kHeight) * 0.5f, kHeight - kRadius};
    for (int iter = 0; iter < 3; ++iter) {
        bool moved = false;
        forNear(pos[0] - kRadius, pos[1] - kRadius, pos[0] + kRadius, pos[1] + kRadius, [&](const Tri& t) {
            if (skip && std::find(skip->begin(), skip->end(), t.placement) != skip->end()) return;
            for (float hz : heights) {
                float c[3] = {pos[0], pos[1], pos[2] + hz};
                float q[3];
                closestOnTri(c, t.a, t.b, t.c, q);
                float d[3];
                sub(c, q, d);
                d[2] = 0;  // solo empuje horizontal
                float dist2 = d[0] * d[0] + d[1] * d[1];
                float dz = c[2] - q[2];
                // El borde del siguiente peldaño no es una pared. Las barandillas sí.
                if (t.ladder && q[2] <= pos[2] + 36) continue;
                if (std::fabs(dz) > kRadius) continue;
                if (dist2 >= kRadius * kRadius) continue;
                float dist = std::sqrt(dist2);
                float nx, ny;
                if (dist > 1e-3f) {
                    nx = d[0] / dist;
                    ny = d[1] / dist;
                } else {
                    float hl = std::sqrt(t.n[0] * t.n[0] + t.n[1] * t.n[1]);
                    if (hl < 1e-3f) continue;
                    nx = t.n[0] / hl;
                    ny = t.n[1] / hl;
                }
                float push = kRadius - dist;
                pos[0] += nx * push;
                pos[1] += ny * push;
                moved = true;
            }
        });
        moved |= pushOutActors(pos);
        if (!moved) break;
    }
}

// Personajes: el cilindro del jugador no entra en el suyo (se puede pasar por encima de uno bajo saltando)
bool CollisionWorld::pushOutActors(float pos[3]) const {
    bool moved = false;
    for (const Actor& a : actors_) {
        if (off_[size_t(a.placement)] || !a.solid) continue;
        if (pos[2] + kHeight <= a.z || pos[2] >= a.z + a.height) continue;
        float dx = pos[0] - a.x, dy = pos[1] - a.y;
        float minD = kRadius + a.radius;
        float d2 = dx * dx + dy * dy;
        if (d2 >= minD * minD) continue;
        float d = std::sqrt(d2);
        if (d < 1e-3f) {
            dx = 1.0f;
            dy = 0.0f;
            d = 1.0f;
        }
        pos[0] = a.x + dx / d * minD;
        pos[1] = a.y + dy / d * minD;
        moved = true;
    }
    return moved;
}

bool CollisionWorld::ceilingHeight(float x, float y, float zBottom, float zTop, float& z) const {
    bool found = false;
    float best = zTop;
    forNear(x, y, x, y, [&](const Tri& t) {
        if (t.wall) return;
        float v0x = t.b[0] - t.a[0], v0y = t.b[1] - t.a[1];
        float v1x = t.c[0] - t.a[0], v1y = t.c[1] - t.a[1];
        float v2x = x - t.a[0], v2y = y - t.a[1];
        float den = v0x * v1y - v1x * v0y;
        if (std::fabs(den) < 1e-6f) return;
        float u = (v2x * v1y - v1x * v2y) / den;
        float v = (v0x * v2y - v2x * v0y) / den;
        if (u < 0 || v < 0 || u + v > 1) return;
        float h = t.a[2] + u * (t.b[2] - t.a[2]) + v * (t.c[2] - t.a[2]);
        if (h >= zBottom && h <= best) {
            best = h;
            found = true;
        }
    });
    if (found) z = best;
    return found;
}

bool CollisionWorld::roomToWalk(const float at[3]) const {
    float from[3] = {at[0], at[1], at[2]};
    groundHeight(at[0], at[1], at[2] + 64, at[2] - 512, from[2]);
    for (int k = 0; k < 16; ++k) {
        float p[3] = {from[0], from[1], from[2]}, v = 0;
        const float a = float(k) * 0.3926991f;
        for (int i = 0; i < 25; ++i) move(p, std::sin(a) * 4, std::cos(a) * 4, v, 0.02f);
        if (std::hypot(p[0] - from[0], p[1] - from[1]) > 70) return true;
    }
    return false;
}

// Una rendija más estrecha que el cuerpo no deja caer: con suelo a los dos lados, a menos de un radio, se pisa entre
// ellos. Un borde (suelo solo a un lado) o un hueco más ancho dejan caer como siempre.
bool CollisionWorld::bridge(const float pos[3], float down, float& z) const {
    for (int k = 0; k < 4; ++k) {
        const float a = float(k) * 0.7853982f, x = std::cos(a) * kRadius, y = std::sin(a) * kRadius;
        float g, h;
        if (groundHeight(pos[0] + x, pos[1] + y, pos[2] + kStepHeight, pos[2] - down, g) &&
            groundHeight(pos[0] - x, pos[1] - y, pos[2] + kStepHeight, pos[2] - down, h) && std::fabs(g - h) <= kStepHeight) {
            z = (g + h) * 0.5f;
            return true;
        }
    }
    return false;
}

// De pie y sin nada debajo, ni a lo lejos: no es un pozo, es un sitio al que le falta el suelo. No se pasa: se desliza
// por el borde o se queda donde estaba; si allí tampoco lo hay (una pared que se cierra con el jugador encima), al
// suelo más cercano.
bool CollisionWorld::backToFloor(const float from[3], float pos[3], float& z) const {
    const float tries[3][2] = {{pos[0], from[1]}, {from[0], pos[1]}, {from[0], from[1]}};
    for (const auto& t : tries)
        if (groundHeight(t[0], t[1], from[2] + kStepHeight, from[2] - 4096.0f, z)) {
            pos[0] = t[0], pos[1] = t[1];
            return true;
        }
    for (float r = 6; r <= 60; r += 6)
        for (int k = 0; k < 16; ++k) {
            const float a = float(k) * 0.3926991f, x = from[0] + std::cos(a) * r, y = from[1] + std::sin(a) * r;
            if (!groundHeight(x, y, from[2] + kStepHeight, from[2] - kStepHeight, z)) continue;
            pos[0] = x, pos[1] = y;
            return true;
        }
    return false;
}

bool CollisionWorld::move(float pos[3], float dx, float dy, float& velZ, float dt) const {
    // Pasos cortos para no atravesar paredes finas, cada uno con su suelo: corriendo con un fotograma largo (31
    // unidades a 10 por segundo) se avanza más que un escalón, y la altura tiene que ir subiendo a la vez
    float len = std::sqrt(dx * dx + dy * dy);
    if (int steps = int(std::ceil(len / (kRadius * 0.5f))); steps > 1) {
        const float k = 1.0f / float(steps);
        bool on = false;
        for (int s = 0; s < steps; ++s) on = move(pos, dx * k, dy * k, velZ, dt * k);
        return on;
    }
    const bool wasOnGround = velZ == 0;
    const float from[3] = {pos[0], pos[1], pos[2]};
    pos[0] += dx;
    pos[1] += dy;
    pushOut(pos);
    // En un rincón estrecho los empujones de varias piezas se suman y podían lanzar al otro lado de la pared: si se ha
    // ido lejos con una pared por medio, se queda donde estaba. Si ya estaba metido en algo tiene que poder salir, pero
    // solo por la cara de detrás de lo que lo encierra: una pared nunca se cruza desde su cara de delante
    const auto between = [&](float jx, float jy, bool& front) {
        const float l = std::sqrt(jx * jx + jy * jy);
        bool wall = false;
        front = false;
        if (l < 1e-4f) return false;
        const float dir[3] = {jx / l, jy / l, 0};
        for (float h : {kStepHeight + kRadius, (kStepHeight + kHeight) * 0.5f, kHeight - kRadius}) {
            const float o[3] = {from[0], from[1], from[2] + h};
            RayHit hit;
            if (raycast(o, dir, l, hit, false, true)) wall = true, front = front || !hit.behind;
        }
        return wall;
    };
    if (const float jx = pos[0] - from[0], jy = pos[1] - from[1], jump = std::sqrt(jx * jx + jy * jy); jump > len + 2) {
        bool front, other;
        if (between(jx, jy, front) && (front || jump > len + kRadius)) {
            float still[3] = {from[0], from[1], from[2]};
            pushOut(still);
            const float sx = still[0] - from[0], sy = still[1] - from[1];
            if (std::hypot(sx, sy) < kRadius && (!between(sx, sy, other) || !other)) pos[0] = still[0], pos[1] = still[1];
            else if (front) {
                // Encajado: los empujones lo mandan al otro lado. Se le deja dar el paso tal cual, sin ellos, si no cruza
                // nada y allí hay suelo: por donde ha entrado siempre puede salir
                float g;
                const bool blocked = between(dx, dy, other) || !groundHeight(from[0] + dx, from[1] + dy, from[2] + kStepHeight, from[2] - kStepHeight, g);
                pos[0] = from[0] + (blocked ? 0 : dx), pos[1] = from[1] + (blocked ? 0 : dy);
            }
        }
    }
    // Suelo: el más alto entre los pies + escalón y un poco por debajo
    float ground;
    bool has = groundHeight(pos[0], pos[1], pos[2] + kStepHeight, pos[2] - 4096.0f, ground);
    if (velZ <= 0 && (!has || ground < pos[2] - kStepHeight)) {
        const float down = wasOnGround ? kStepHeight : 2.0f - velZ * dt;
        float g;
        if (bridge(pos, down, g) || hiddenFloor(pos[0], pos[1], pos[2] + 14, pos[2] - down, g) ||
            (!has && (supportHeight(pos[0], pos[1], pos[2] + kStepHeight, pos[2] - std::max(kStepHeight, down), g) ||
                      (wasOnGround && backToFloor(from, pos, g)))))
            ground = g, has = true;
    }
    // En el suelo, subiendo un escalón o bajándolo (de pie se sigue el suelo cuesta abajo, como en el exterior: si
    // no, al correr escaleras abajo se iría por el aire); no al subir de un salto
    if (velZ <= 0 && has && ground >= pos[2] - (wasOnGround ? kStepHeight : 2.0f)) {
        pos[2] = ground;
        velZ = 0;
        return true;
    }
    velZ -= kGravity * dt;
    float nz = pos[2] + velZ * dt;
    // Subiendo: la cabeza no atraviesa el techo
    float top;
    if (velZ > 0 && ceilingHeight(pos[0], pos[1], pos[2] + kHeight - 1.0f, nz + kHeight, top)) {
        nz = std::max(pos[2], top - kHeight);
        velZ = -1;  // no 0, que es estar de pie: empieza a caer
    }
    if (has && nz <= ground) {
        pos[2] = ground;
        velZ = 0;
        return true;
    }
    pos[2] = nz;
    return false;
}

void placeActorsOnGround(CellScene& scene, CollisionWorld& cw) {
    for (Placement& p : scene.placements) {
        if (!p.actor || p.anchored) continue;
        const float g = actorFloor(p.m + 12, false, 40, 300, [&cw](float x, float y, float top, float bottom, float& z) {
            return cw.groundHeight(x, y, top, bottom, z, false);
        });
        p.center[2] += g - p.m[14];
        p.m[14] = g;
    }
    cw.setActors(scene);
}

// --- Rayos (combate) ---

namespace {
// Möller-Trumbore, con las dos caras
bool rayTri(const float* o, const float* d, const float* a, const float* b, const float* c, float& t) {
    float e1[3], e2[3], p[3], q[3], s[3];
    sub(b, a, e1);
    sub(c, a, e2);
    cross(d, e2, p);
    float det = dot(e1, p);
    if (std::fabs(det) < 1e-8f) return false;
    float inv = 1.0f / det;
    sub(o, a, s);
    float u = dot(s, p) * inv;
    if (u < 0 || u > 1) return false;
    cross(s, e1, q);
    float v = dot(d, q) * inv;
    if (v < 0 || u + v > 1) return false;
    t = dot(e2, q) * inv;
    return t >= 0;
}
}  // namespace

void CollisionWorld::enclosing(const float p[3], std::vector<int>& out) const {
    out.clear();
    if (!rocks_) return;
    struct Lid { int placement; float h; bool behind; };
    static thread_local std::vector<Lid> lids;  // por colocación, lo primero que hay encima
    lids.clear();
    forNear(p[0], p[1], p[0], p[1], [&](const Tri& t) {
        float h;
        if (!rock_[size_t(t.placement)] || !heightIn(t.a, t.b, t.c, p[0], p[1], h) || h <= p[2]) return;
        auto it = std::find_if(lids.begin(), lids.end(), [&](const Lid& l) { return l.placement == t.placement; });
        if (it == lids.end()) lids.push_back({t.placement, h, t.n[2] > 0});
        else if (h < it->h) it->h = h, it->behind = t.n[2] > 0;
    });
    for (const Lid& l : lids) {
        if (!l.behind) continue;
        int sides = 0;
        for (int k = 0; k < 8; ++k) {
            const float a = float(k) * 0.78539816f + 0.1f, dir[3] = {std::sin(a), std::cos(a), 0};
            float best = 1e30f, d;
            bool behind = false;
            for (uint32_t i = first_[size_t(l.placement)]; i < first_[size_t(l.placement) + 1]; ++i)
                if (const Tri& t = tris_[i]; !t.gone && rayTri(p, dir, t.a, t.b, t.c, d) && d < best) best = d, behind = dot(t.n, dir) > 0;
            sides += behind;
        }
        if (sides >= 6) out.push_back(l.placement);
    }
}

bool CollisionWorld::raycast(const float o[3], const float dir[3], float maxDist, RayHit& hit, bool rocks, bool walls) const {
    if ((rocks && !rocks_) || tris_.empty() || !(maxDist > 0)) return false;
    const Tri* bestTri = nullptr;
    float best = maxDist;
    alongRay(o, dir, maxDist, [&](uint32_t i, float& far) {
        const Tri& t = tris_[i];
        float d;
        // Dos a la misma distancia: el primero de la celda, venga por donde venga el rayo
        if (!t.unseen && off_[size_t(t.placement)] == kSolid && (!rocks || rock_[size_t(t.placement)]) && (!(rocks || walls) || !soft_[size_t(t.placement)]) && rayTri(o, dir, t.a, t.b, t.c, d) &&
            (d < best || (d == best && bestTri && &t < bestTri)))
            far = best = d, bestTri = &t;
        return false;
    });
    if (!bestTri) return false;
    hit.t = best;
    std::memcpy(hit.n, bestTri->n, sizeof(hit.n));
    hit.behind = dot(hit.n, dir) > 0;
    if (hit.behind)
        for (float& v : hit.n) v = -v;
    hit.placement = bestTri->placement;
    return true;
}

void CollisionWorld::trianglesIn(const float lo[3], const float hi[3], std::vector<CollisionTri>& out, Which which) const {
    if (tris_.empty()) return;
    forNear(lo[0], lo[1], hi[0], hi[1], [&](const Tri& t) {
        if (t.unseen && which == kEverything) return;  // ni los muertos ni lo que se suelta
        if (which == kFixed && loose_[size_t(t.placement)]) return;
        if (which == kBuilding && !building_[size_t(t.placement)] && !t.unseen) return;
        for (int i = 0; i < 3; ++i)
            if (std::max({t.a[i], t.b[i], t.c[i]}) < lo[i] || std::min({t.a[i], t.b[i], t.c[i]}) > hi[i]) return;
        CollisionTri o;
        std::memcpy(o.a, t.a, sizeof(o.a));
        std::memcpy(o.b, t.b, sizeof(o.b));
        std::memcpy(o.c, t.c, sizeof(o.c));
        out.push_back(o);
    }, which == kEverything);
}

bool bodyGapTo(const CollisionTri& t, float x, float y, float zLo, float zHi, float& best, float near[2]) {
    if (std::max({t.a[2], t.b[2], t.c[2]}) < zLo || std::min({t.a[2], t.b[2], t.c[2]}) > zHi) return false;
    // Ni su caja en planta llega
    const float bx = std::max({std::min({t.a[0], t.b[0], t.c[0]}) - x, x - std::max({t.a[0], t.b[0], t.c[0]}), 0.0f});
    const float by = std::max({std::min({t.a[1], t.b[1], t.c[1]}) - y, y - std::max({t.a[1], t.b[1], t.c[1]}), 0.0f});
    if (bx * bx + by * by >= best * best) return false;
    // Lo que queda del triángulo entre las dos alturas (hasta cinco esquinas), respecto al eje
    float poly[2][8][3];
    int n = 3, cur = 0;
    for (int k = 0; k < 3; ++k) {
        const float* v = k == 0 ? t.a : k == 1 ? t.b : t.c;
        poly[0][k][0] = v[0] - x, poly[0][k][1] = v[1] - y, poly[0][k][2] = v[2];
    }
    for (int side = 0; side < 2 && n; ++side) {
        const float limit = side ? -zHi : zLo, sign = side ? -1.0f : 1.0f;
        int m = 0;
        for (int i = 0; i < n; ++i) {
            const float *p = poly[cur][i], *q = poly[cur][(i + 1) % n];
            const float dp = p[2] * sign - limit, dq = q[2] * sign - limit;
            if (dp >= 0) std::memcpy(poly[1 - cur][m++], p, 12);
            if ((dp >= 0) != (dq >= 0)) {
                const float u = dp / (dp - dq);
                for (int k = 0; k < 3; ++k) poly[1 - cur][m][k] = p[k] + (q[k] - p[k]) * u;
                ++m;
            }
        }
        n = m, cur = 1 - cur;
    }
    if (!n) return false;
    bool left = true, right = true, closer = false;
    float area = 0, d2best = best * best;
    for (int i = 0; i < n; ++i) {
        const float *p = poly[cur][i], *q = poly[cur][(i + 1) % n];
        const float ex = q[0] - p[0], ey = q[1] - p[1], l2 = ex * ex + ey * ey;
        const float u = l2 > 1e-9f ? std::clamp(-(p[0] * ex + p[1] * ey) / l2, 0.0f, 1.0f) : 0.0f;
        const float cx = p[0] + ex * u, cy = p[1] + ey * u, d2 = cx * cx + cy * cy;
        if (d2 < d2best) d2best = d2, near[0] = x + cx, near[1] = y + cy, closer = true;
        const float side = p[0] * q[1] - p[1] * q[0];
        left = left && side >= 0, right = right && side <= 0, area += side;
    }
    if ((left || right) && std::fabs(area) > 1e-3f && d2best > 0) d2best = 0, near[0] = x, near[1] = y, closer = true;
    if (closer) best = std::sqrt(d2best);
    return closer;
}

float CollisionWorld::bodyGap(float x, float y, float zLo, float zHi, float reach, float near[2], int& placement) const {
    placement = -1;
    if (tris_.empty()) return reach;
    forNear(x - reach, y - reach, x + reach, y + reach, [&](const Tri& t) {
        CollisionTri c;
        std::memcpy(c.a, t.a, 12), std::memcpy(c.b, t.b, 12), std::memcpy(c.c, t.c, 12);
        if (bodyGapTo(c, x, y, zLo, zHi, reach, near)) placement = t.placement;
    });
    return reach;
}

bool CollisionWorld::raycastActors(const float o[3], const float dir[3], float maxDist, RayHit& hit,
                                   int ignorePlacement) const {
    bool found = false;
    float best = maxDist;
    for (const Actor& a : actors_) {
        if (a.placement == ignorePlacement || off_[size_t(a.placement)]) continue;
        // Círculo en XY: o + d·t dentro del radio
        float ox = o[0] - a.x, oy = o[1] - a.y;
        float A = dir[0] * dir[0] + dir[1] * dir[1];
        float B = 2 * (ox * dir[0] + oy * dir[1]);
        float C = ox * ox + oy * oy - a.radius * a.radius;
        float t0, t1;
        if (A < 1e-9f) {
            if (C > 0) continue;  // vertical y fuera
            t0 = 0;
            t1 = best;
        } else {
            float disc = B * B - 4 * A * C;
            if (disc < 0) continue;
            float sq = std::sqrt(disc);
            t0 = (-B - sq) / (2 * A);
            t1 = (-B + sq) / (2 * A);
        }
        // Y las tapas: el tramo con z entre a.z y a.z + alto
        float zlo = a.z, zhi = a.z + a.height;
        if (std::fabs(dir[2]) > 1e-9f) {
            float u0 = (zlo - o[2]) / dir[2], u1 = (zhi - o[2]) / dir[2];
            if (u0 > u1) std::swap(u0, u1);
            t0 = std::max(t0, u0);
            t1 = std::min(t1, u1);
        } else if (o[2] < zlo || o[2] > zhi) {
            continue;
        }
        if (t1 < t0 || t1 < 0) continue;
        float t = std::max(t0, 0.0f);
        if (t >= best) continue;
        best = t;
        found = true;
        hit.t = t;
        hit.placement = a.placement;
        float px = o[0] + dir[0] * t - a.x, py = o[1] + dir[1] * t - a.y, l = std::sqrt(px * px + py * py);
        hit.n[0] = l > 1e-4f ? px / l : -dir[0];
        hit.n[1] = l > 1e-4f ? py / l : -dir[1];
        hit.n[2] = 0;
    }
    return found;
}

bool CollisionWorld::lineOfSight(const float a[3], const float b[3]) const {
    float d[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]};
    float l = std::sqrt(dot(d, d));
    if (l < 1e-3f) return true;
    for (float& v : d) v /= l;
    const float maxDist = l - 1.0f;
    if (tris_.empty() || !(maxDist > 0)) return true;
    bool clear = true;  // lo mismo que !raycast, pero basta con que algo tape
    alongRay(a, d, maxDist, [&](uint32_t i, float&) {
        const Tri& t = tris_[i];
        float at;
        if (!t.unseen && off_[size_t(t.placement)] == kSolid && rayTri(a, d, t.a, t.b, t.c, at) && at < maxDist) clear = false;
        return !clear;
    });
    return clear;
}

void CollisionWorld::updateActor(int placement, const float pos[3]) {
    for (Actor& a : actors_)
        if (a.placement == placement) {
            a.x = pos[0];
            a.y = pos[1];
            a.z = pos[2];
        }
}

void CollisionWorld::setActorSolid(int placement, bool solid) {
    auto it = std::find(nonSolid_.begin(), nonSolid_.end(), placement);
    if (solid && it != nonSolid_.end()) nonSolid_.erase(it);
    if (!solid && it == nonSolid_.end()) nonSolid_.push_back(placement);
    for (Actor& a : actors_)
        if (a.placement == placement) a.solid = solid;
}

bool CollisionWorld::actorCylinderOf(int placement, float pos[3], float& radius, float& height) const {
    for (const Actor& a : actors_)
        if (a.placement == placement) {
            pos[0] = a.x;
            pos[1] = a.y;
            pos[2] = a.z;
            radius = a.radius;
            height = a.height;
            return true;
        }
    return false;
}

}  // namespace f3
