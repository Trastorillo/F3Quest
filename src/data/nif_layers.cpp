#include "data/nif_layers.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace f3 {
namespace {
struct Tri {
    int shape;
    size_t at;  // primer índice
    const float* v[3];
    float n[3], c[3], lo, hi, up = 0;
    int rank, sheet = -1;  // sheet: de qué trozo suelto es
};
struct Above { int upper, lower; float need; };

float dot(const float* a, const float* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

// ¿Cae p dentro de t, mirado de frente? Un punto en el borde no cuenta: ahí están los vecinos del mismo plano
bool inside(const Tri& t, const float* p) {
    for (int e = 0; e < 3; ++e) {
        const float *a = t.v[e], *b = t.v[(e + 1) % 3];
        const float s[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, q[3] = {p[0] - a[0], p[1] - a[1], p[2] - a[2]};
        const float side = t.n[0] * (s[1] * q[2] - s[2] * q[1]) + t.n[1] * (s[2] * q[0] - s[0] * q[2]) + t.n[2] * (s[0] * q[1] - s[1] * q[0]);
        if (side <= 1e-3f * std::sqrt(dot(s, s))) return false;
    }
    return true;
}
bool twin(const Tri& a, const Tri& b) {  // el mismo triángulo dos veces
    for (const float* p : a.v)
        if (std::none_of(b.v, b.v + 3, [&](const float* q) { return std::fabs(p[0] - q[0]) + std::fabs(p[1] - q[1]) + std::fabs(p[2] - q[2]) < 1e-3f; })) return false;
    return true;
}
}  // namespace

int separateLayers(NifModel& m) {
    std::vector<Tri> all;
    for (size_t s = 0; s < m.shapes.size(); ++s) {
        const NifShape& f = m.shapes[s];
        if (f.skinned || f.hair || f.positions.empty()) continue;
        const int rank = f.alphaBlend && !f.alphaTest ? 2 : f.decal() ? 1 : 0;
        for (size_t t = 0; t + 2 < f.indices.size(); t += 3) {
            Tri x;
            x.shape = int(s), x.at = t, x.rank = rank;
            for (size_t k = 0; k < 3; ++k) x.v[k] = &f.positions[size_t(f.indices[t + k]) * 3];
            float l = 0;
            for (int k = 0; k < 3; ++k) {
                const int i = (k + 1) % 3, j = (k + 2) % 3;
                x.n[k] = (x.v[1][i] - x.v[0][i]) * (x.v[2][j] - x.v[0][j]) - (x.v[1][j] - x.v[0][j]) * (x.v[2][i] - x.v[0][i]);
                l += x.n[k] * x.n[k];
                x.c[k] = (x.v[0][k] + x.v[1][k] + x.v[2][k]) / 3;
            }
            if (l < 1.0f) continue;  // menos de media unidad cuadrada: no se ve
            l = std::sqrt(l);
            for (float& k : x.n) k /= l;
            all.push_back(x);
        }
    }
    // Solo se comparan los que miran al mismo lado, y entre ellos los que coinciden a lo largo de un eje
    std::unordered_map<int, std::vector<int>> sides;
    for (size_t i = 0; i < all.size(); ++i) {
        int from[3], to[3];
        for (int k = 0; k < 3; ++k) from[k] = int(std::floor(all[i].n[k] * 8 + 8.1f)), to[k] = int(std::floor(all[i].n[k] * 8 + 8.9f));
        for (int a = from[0]; a <= to[0]; ++a)
            for (int b = from[1]; b <= to[1]; ++b)
                for (int c = from[2]; c <= to[2]; ++c) sides[a * 1024 + b * 32 + c].push_back(int(i));
    }
    std::vector<Above> pairs;
    long left = 1000000;  // un modelo enorme no puede parar la carga
    for (auto& [key, list] : sides) {
        if (list.size() < 2) continue;
        const float* n = all[size_t(list[0])].n;
        const int axis = std::fabs(n[0]) < 0.6f ? 0 : 1;
        for (int i : list) {
            Tri& t = all[size_t(i)];
            t.lo = std::min({t.v[0][axis], t.v[1][axis], t.v[2][axis]}), t.hi = std::max({t.v[0][axis], t.v[1][axis], t.v[2][axis]});
        }
        std::sort(list.begin(), list.end(), [&](int a, int b) { return all[size_t(a)].lo != all[size_t(b)].lo ? all[size_t(a)].lo < all[size_t(b)].lo : a < b; });
        for (size_t i = 0; i < list.size() && left > 0; ++i) {
            const Tri& a = all[size_t(list[i])];
            for (size_t j = i + 1; j < list.size() && all[size_t(list[j])].lo < a.hi; ++j) {
                if (--left <= 0) break;
                const Tri& b = all[size_t(list[j])];
                const float d[3] = {b.c[0] - a.v[0][0], b.c[1] - a.v[0][1], b.c[2] - a.v[0][2]};
                if (std::fabs(dot(a.n, d)) > 4 || dot(a.n, b.n) < 0.995f) continue;
                float gap;  // b por encima de a
                if (inside(a, b.c)) gap = dot(a.n, d);
                else if (const float e[3] = {a.c[0] - b.v[0][0], a.c[1] - b.v[0][1], a.c[2] - b.v[0][2]}; inside(b, a.c)) gap = -dot(b.n, e);
                else continue;
                if (std::fabs(gap) >= kLayerApart || twin(a, b)) continue;
                // Encima, la calca y lo pintado con mezcla; si no, lo que ya está encima; si da igual, lo último, como al pintar
                const bool over = a.rank != b.rank ? b.rank > a.rank : std::fabs(gap) > 1e-3f ? gap > 0 : a.shape != b.shape ? b.shape > a.shape : b.at > a.at;
                pairs.push_back(over ? Above{list[j], list[i], kLayerApart - gap} : Above{list[i], list[j], kLayerApart + gap});
            }
        }
    }
    if (pairs.empty()) return 0;
    // Los trozos sueltos de cada forma: triángulos que comparten esquinas. Una lámina, si todos miran al mismo lado
    std::vector<int> root(all.size());
    for (size_t i = 0; i < root.size(); ++i) root[i] = int(i);
    const auto find = [&](int i) {
        while (root[size_t(i)] != i) i = root[size_t(i)] = root[size_t(root[size_t(i)])];
        return i;
    };
    std::unordered_map<uint64_t, int> corner;
    for (size_t i = 0; i < all.size(); ++i)
        for (const float* p : all[i].v) {
            uint64_t key = uint64_t(all[i].shape) + 1;
            for (int k = 0; k < 3; ++k) key = key * 1099511628211ull + uint64_t(int64_t(std::lround(p[k] * 50)));
            const auto [it, fresh] = corner.try_emplace(key, int(i));
            if (!fresh) root[size_t(find(int(i)))] = find(it->second);
        }
    std::vector<char> flat(all.size(), 1);
    for (size_t i = 0; i < all.size(); ++i) {
        all[i].sheet = find(int(i));
        if (dot(all[i].n, all[size_t(all[i].sheet)].n) < 0.93f) flat[size_t(all[i].sheet)] = 0;
    }
    pairs.erase(std::remove_if(pairs.begin(), pairs.end(), [&](const Above& p) {
        const Tri &u = all[size_t(p.upper)], &l = all[size_t(p.lower)];
        return u.sheet == l.sheet || (u.rank <= l.rank && !flat[size_t(u.sheet)]);
    }), pairs.end());
    if (pairs.empty()) return 0;
    for (int again = 0; again < 4; ++again) {
        bool moved = false;
        for (const Above& p : pairs) {
            const float want = std::min(all[size_t(p.lower)].up + p.need, kLayerMost);
            if (want > all[size_t(p.upper)].up + 1e-4f) all[size_t(p.upper)].up = want, moved = true;
        }
        if (!moved) break;
    }
    // Una lámina se mueve entera
    std::unordered_map<int, float> sheets;
    for (const Tri& t : all)
        if (t.up > 0 && flat[size_t(t.sheet)]) sheets[t.sheet] = std::max(sheets[t.sheet], t.up);
    for (Tri& t : all)
        if (const auto it = sheets.find(t.sheet); it != sheets.end()) t.up = it->second;
    int count = 0;
    std::vector<std::vector<std::array<float, 4>>> push(m.shapes.size());
    for (const Tri& t : all) {
        if (t.up <= 0) continue;
        ++count;
        auto& of = push[size_t(t.shape)];
        if (of.empty()) of.resize(m.shapes[size_t(t.shape)].positions.size() / 3);
        for (size_t k = 0; k < 3; ++k)
            if (auto& q = of[m.shapes[size_t(t.shape)].indices[t.at + k]]; t.up > q[3]) q = {t.n[0], t.n[1], t.n[2], t.up};
    }
    for (size_t s = 0; s < push.size(); ++s)
        for (size_t i = 0; i < push[s].size(); ++i)
            for (size_t k = 0; k < 3; ++k) m.shapes[s].positions[i * 3 + k] += push[s][i][k] * push[s][i][3];
    return count;
}

bool posterFront(const std::string& key, const NifModel& m, float front[3]) {
    if (key.find("\\signage\\") == std::string::npos && key.find("poster") == std::string::npos) return false;
    bool first = true;
    for (const NifShape& s : m.shapes) {
        if (!s.decal() || s.skinned || s.normals.size() != s.positions.size()) return false;
        for (size_t i = 0; i + 2 < s.normals.size(); i += 3) {
            const float* n = &s.normals[i];
            if (first) front[0] = n[0], front[1] = n[1], front[2] = n[2], first = false;
            if (dot(front, n) < 0.98f) return false;
        }
    }
    return !first;
}

}  // namespace f3
