#include "world/settle.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <numeric>

namespace f3 {

bool settleOn = true;

namespace {

constexpr int64_t kDecalFlags = 0x0C000000;  // Decal_Single_Pass y Dynamic_Decal_Single_Pass
constexpr float kRest = 0.3f;    // a esto del suelo dejan los datos los papeles que no son decal
constexpr float kReach = 8.0f;   // lo que esté más arriba no se apoya ahí: se deja donde está
// Y alguno está enrasado con el suelo o metido hasta medio cm: el original adelanta los decals en profundidad y se ve igual;
// aquí se quedaba a medias debajo. Hasta esto se sube
constexpr float kSunk = 1.0f;
constexpr float kNone = -1e30f;

// Todo él es un decal, y tumbado (los carteles de las paredes también son decals sueltos)
bool looseDecal(const NifModel& m) {
    if (m.shapes.empty()) return false;
    for (const NifShape& s : m.shapes) {
        if (s.shaderFlags < 0 || !(s.shaderFlags & kDecalFlags) || s.skinned || s.normals.size() != s.positions.size()) return false;
        float z = 0;
        for (size_t v = 2; v < s.normals.size(); v += 3) z += s.normals[v];
        if (z < 0.7f * float(s.normals.size() / 3)) return false;
    }
    return true;
}

void toWorld(const Placement& p, const float* v, float o[3]) {
    for (int a = 0; a < 3; ++a) o[a] = p.m[a] * v[0] + p.m[4 + a] * v[1] + p.m[8 + a] * v[2] + p.m[12 + a];
}

struct Box {
    float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
    void add(const float* p) {
        for (int k = 0; k < 3; ++k) lo[k] = std::min(lo[k], p[k]), hi[k] = std::max(hi[k], p[k]);
    }
};

// Los triángulos en los que se puede posar algo que ocupa esa caja
struct Floor {
    std::vector<float> tris;  // 9 números cada uno
    const SettleLand* land = nullptr;

    void gather(const CellScene& sc, const Box& b, const std::vector<char>& loose) {
        for (const Placement& p : sc.placements) {
            if (p.model < 0 || size_t(p.model) >= sc.models.size() || p.hidden || p.disabled || p.actor || p.looks || p.look) continue;
            if ((size_t(p.model) < loose.size() && loose[size_t(p.model)]) || (size_t(p.model) < sc.modelRig.size() && sc.modelRig[size_t(p.model)] >= 0)) continue;
            bool far = false;
            for (int k = 0; k < 3; ++k) far = far || p.center[k] + p.radius < b.lo[k] - kReach || p.center[k] - p.radius > b.hi[k] + kSunk;
            const NifModel& m = sc.models[size_t(p.model)];
            if (far || m.looseMass > 0 || looseDecal(m)) continue;  // lo que se mueve no hace de suelo
            for (const NifShape& s : m.shapes) {
                if ((s.alphaBlend && !s.alphaTest) || s.skinned) continue;
                std::vector<float> w(s.positions.size());
                for (size_t v = 0; v + 2 < w.size(); v += 3) toWorld(p, &s.positions[v], &w[v]);
                for (size_t t = 0; t + 2 < s.indices.size(); t += 3) {
                    const float* q[3];
                    Box tb;
                    for (size_t k = 0; k < 3; ++k) q[k] = &w[size_t(s.indices[t + k]) * 3], tb.add(q[k]);
                    if (tb.lo[0] > b.hi[0] || tb.hi[0] < b.lo[0] || tb.lo[1] > b.hi[1] || tb.hi[1] < b.lo[1] || tb.lo[2] > b.hi[2] + kSunk || tb.hi[2] < b.lo[2] - kReach) continue;
                    for (const float* v : q) tris.insert(tris.end(), v, v + 3);
                }
            }
        }
    }
    // La superficie más alta que no pasa de z (más kSunk), a menos de kReach por debajo (kNone: ninguna)
    float under(float x, float y, float z) const {
        float best = kNone, h;
        const auto offer = [&](float s) {
            if (s <= z + kSunk && s >= z - kReach && s > best) best = s;
        };
        if (land && *land && (*land)(x, y, h)) offer(h);
        for (size_t i = 0; i < tris.size(); i += 9) {
            const float* t = &tris[i];
            const float x1 = t[3] - t[0], y1 = t[4] - t[1], x2 = t[6] - t[0], y2 = t[7] - t[1], det = x1 * y2 - x2 * y1;
            if (std::fabs(det) < 1e-3f) continue;  // de canto
            const float px = x - t[0], py = y - t[1], u = (px * y2 - x2 * py) / det, v = (x1 * py - px * y1) / det;
            if (u < 0 || v < 0 || u + v > 1) continue;
            offer(t[2] + u * (t[5] - t[2]) + v * (t[8] - t[2]));
        }
        return best;
    }
};

float median(std::vector<float> v) {
    std::nth_element(v.begin(), v.begin() + long(v.size() / 2), v.end());
    return v[v.size() / 2];
}

// Cuánto baja cada vértice de una forma (negativo: sube). Devuelve cuántas hojas no tienen suelo
int dropShape(const NifShape& s, const Placement& p, const Floor& floor, std::vector<float>& drop) {
    const size_t n = s.positions.size() / 3;
    drop.assign(n, 0);
    // Las hojas de un mismo modelo van a alturas algo distintas (medio cm) para no pelearse entre ellas: se respeta
    float base = 1e30f;
    for (size_t v = 0; v < n; ++v) base = std::min(base, s.positions[v * 3 + 2]);
    const float scale = std::sqrt(p.m[8] * p.m[8] + p.m[9] * p.m[9] + p.m[10] * p.m[10]);
    std::vector<float> w(n * 3), rest(n);
    for (size_t v = 0; v < n; ++v) toWorld(p, &s.positions[v * 3], &w[v * 3]), rest[v] = kRest + (s.positions[v * 3 + 2] - base) * scale;
    // Hojas: los trozos sueltos de la malla
    std::vector<size_t> sheet(n);
    std::iota(sheet.begin(), sheet.end(), size_t(0));
    const auto root = [&](size_t v) {
        while (sheet[v] != v) v = sheet[v] = sheet[sheet[v]];
        return v;
    };
    for (size_t t = 0; t + 2 < s.indices.size(); t += 3)
        for (size_t k = 1; k < 3; ++k) sheet[root(s.indices[t + k])] = root(s.indices[t]);
    std::map<size_t, std::vector<size_t>> verts, tris;
    for (size_t v = 0; v < n; ++v) verts[root(v)].push_back(v);
    for (size_t t = 0; t + 2 < s.indices.size(); t += 3) tris[root(s.indices[t])].push_back(t);
    int bare = 0;
    for (const auto& [r, vs] : verts) {
        std::vector<float> known;
        std::vector<char> has(n, 0);
        for (size_t v : vs) {
            const float f = floor.under(w[v * 3], w[v * 3 + 1], w[v * 3 + 2]);
            if (f == kNone) continue;
            drop[v] = w[v * 3 + 2] - f - rest[v], has[v] = 1;
            known.push_back(drop[v]);
        }
        if (known.size() * 2 < vs.size()) {  // no se apoya en nada (cuelga de un bordillo, o está alta aposta): como estaba
            for (size_t v : vs) drop[v] = 0;
            ++bare;
            continue;
        }
        const float mid = median(known);
        for (size_t v : vs)
            if (!has[v]) drop[v] = mid;
        // Entre vértice y vértice puede haber una arista del suelo: la hoja sube lo justo para que no asome
        constexpr int kParts = 4;
        float lift = 0;
        for (size_t t : tris[r])
            for (int i = 0; i <= kParts; ++i)
                for (int j = 0; i + j <= kParts; ++j) {
                    if (i == kParts || j == kParts || i + j == 0) continue;  // los vértices ya están
                    const float b[3] = {1 - float(i + j) / kParts, float(i) / kParts, float(j) / kParts};
                    float q[3] = {0, 0, 0}, d = 0, l = 0;
                    for (size_t k = 0; k < 3; ++k) {
                        const size_t v = s.indices[t + k];
                        for (size_t a = 0; a < 3; ++a) q[a] += b[k] * w[v * 3 + a];
                        d += b[k] * drop[v], l += b[k] * rest[v];
                    }
                    const float f = floor.under(q[0], q[1], q[2]);
                    if (f != kNone) lift = std::max(lift, f + l - (q[2] - d));
                }
        for (size_t v : vs) drop[v] = std::max(-kSunk - rest[v], drop[v] - lift);
    }
    return bare;
}

}  // namespace

SettleStats settleDecals(CellScene& sc, const SettleLand& land, const SettleAround& around) {
    SettleStats st;
    if (!settleOn) return st;
    const auto from = std::chrono::steady_clock::now();
    std::vector<char> loose(sc.models.size(), 0);
    bool any = false;
    for (size_t i = 0; i < loose.size(); ++i) any |= (loose[i] = looseDecal(sc.models[i])) != 0;
    if (!any) return st;
    struct Work {
        size_t placement;
        Box box;
        std::vector<std::vector<float>> drops;  // por forma
        int bare = 0;
    };
    std::vector<Work> all;
    const auto run = [&](Work& w, const CellScene* more) {
        Floor f;
        f.land = &land;
        f.gather(sc, w.box, loose);
        if (more) f.gather(*more, w.box, {});
        const Placement& p = sc.placements[w.placement];
        const NifModel& m = sc.models[size_t(p.model)];
        w.drops.resize(m.shapes.size());
        w.bare = 0;
        for (size_t i = 0; i < m.shapes.size(); ++i) w.bare += dropShape(m.shapes[i], p, f, w.drops[i]);
    };
    Box missing;
    for (size_t i = 0; i < sc.placements.size(); ++i) {
        const Placement& p = sc.placements[i];
        if (p.model < 0 || size_t(p.model) >= loose.size() || !loose[size_t(p.model)] || p.hidden || p.actor) continue;
        const float up = std::sqrt(p.m[8] * p.m[8] + p.m[9] * p.m[9] + p.m[10] * p.m[10]);
        if (!(up > 0) || p.m[10] < 0.7f * up) continue;  // puesto en una pared o en un techo
        Work w;
        w.placement = i;
        for (const NifShape& s : sc.models[size_t(p.model)].shapes)
            for (size_t v = 0; v + 2 < s.positions.size(); v += 3) {
                float q[3];
                toWorld(p, &s.positions[v], q);
                w.box.add(q);
            }
        run(w, nullptr);
        if (w.bare) missing.add(w.box.lo), missing.add(w.box.hi);
        all.push_back(std::move(w));
    }
    st.found = int(all.size());
    if (around && missing.lo[0] <= missing.hi[0]) {
        const float box[4] = {missing.lo[0], missing.lo[1], missing.hi[0], missing.hi[1]};
        if (const std::unique_ptr<CellScene> more = around(box))
            for (Work& w : all)
                if (w.bare) run(w, more.get());
    }
    for (const Work& w : all) {
        st.bare += w.bare > 0;
        bool moves = false;
        for (const std::vector<float>& d : w.drops) moves = moves || std::any_of(d.begin(), d.end(), [](float x) { return std::fabs(x) > 0.05f; });
        if (!moves) continue;
        ++st.moved;
        // Su propia malla. La clave sigue llevando la ruta: hay quien mira en ella qué es
        Placement& p = sc.placements[w.placement];
        const size_t from = size_t(p.model);
        NifModel m = sc.models[from];
        const float s2 = p.m[8] * p.m[8] + p.m[9] * p.m[9] + p.m[10] * p.m[10];
        for (size_t i = 0; i < m.shapes.size(); ++i)
            for (size_t v = 0; v < w.drops[i].size(); ++v)
                for (size_t a = 0; a < 3; ++a) m.shapes[i].positions[v * 3 + a] -= p.m[a * 4 + 2] * w.drops[i][v] / s2;
        char id[16];
        std::snprintf(id, sizeof id, "|%08x", p.refId);
        p.model = int(sc.models.size());
        sc.models.push_back(std::move(m));
        // Lo que va por modelo, igual que el suyo
        const auto same = [&](auto& list) {
            if (from >= list.size()) return;
            auto copy = list[from];
            list.resize(sc.models.size() - 1);
            list.push_back(std::move(copy));
        };
        same(sc.modelKeys), same(sc.shapeTexture), same(sc.fxTexture), same(sc.modelRig);
        if (sc.modelRig.size() < sc.models.size()) sc.modelRig.resize(sc.models.size(), -1);
        if (sc.modelKeys.size() == sc.models.size()) sc.modelKeys.back() += id;
    }
    st.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count();
    return st;
}

}  // namespace f3
