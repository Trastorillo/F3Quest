// f3info calcas <Data>: las formas marcadas como calca (NifShape::decal) en todos los modelos de los BSA: cuántas hay, de qué son, y
//   cuántas están a la misma altura que otra superficie de su modelo (a menos de 0,05), que son las que punteaban
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

#include "data/bsa.h"
#include "data/esm.h"
#include "data/game_files.h"
#include "data/nif.h"
#include "world/cell.h"

using namespace f3;
bool openGameData(const EsmFile& esm, const std::string& dir, GameData& gd, std::string* err);

namespace {
// ¿Algún centro de triángulo de a cae dentro de un triángulo de b, los dos en el mismo plano?
bool touches(const NifShape& a, const NifShape& b) {
    using P = std::array<float, 3>;
    const auto at = [](const NifShape& s, size_t i) { const float* p = &s.positions[size_t(s.indices[i]) * 3]; return P{p[0], p[1], p[2]}; };
    const auto sub = [](const P& u, const P& v) { return P{u[0] - v[0], u[1] - v[1], u[2] - v[2]}; };
    const auto dot = [](const P& u, const P& v) { return u[0] * v[0] + u[1] * v[1] + u[2] * v[2]; };
    const size_t step = std::max<size_t>(1, a.indices.size() / 3 / 60) * 3;
    for (size_t i = 0; i + 2 < a.indices.size(); i += step) {
        P c;
        const P x = at(a, i), y = at(a, i + 1), z = at(a, i + 2);
        for (size_t k = 0; k < 3; ++k) c[k] = (x[k] + y[k] + z[k]) / 3;
        for (size_t j = 0; j + 2 < b.indices.size(); j += 3) {
            const P o = at(b, j), e = sub(at(b, j + 1), o), f = sub(at(b, j + 2), o), w = sub(c, o);
            const P n{e[1] * f[2] - e[2] * f[1], e[2] * f[0] - e[0] * f[2], e[0] * f[1] - e[1] * f[0]};
            const float n2 = dot(n, n);
            if (n2 < 1e-6f || std::fabs(dot(w, n)) > 0.05f * std::sqrt(n2)) continue;
            const float ee = dot(e, e), ff = dot(f, f), ef = dot(e, f), we = dot(w, e), wf = dot(w, f), det = ee * ff - ef * ef;
            const float s = (ff * we - ef * wf) / det, t = (ee * wf - ef * we) / det;
            if (s >= 0 && t >= 0 && s + t <= 1) return true;
        }
    }
    return false;
}
}  // namespace

int calcasCommand(int argc, char** argv) {
    if (argc < 3) return 2;
    EsmFile esm;
    GameData gd;
    std::string err;
    if (!esm.load(std::string(argv[2]) + "/Fallout3.esm", &err) || !openGameData(esm, argv[2], gd, &err)) return std::fprintf(stderr, "error: %s\n", err.c_str()), 1;
    struct Kind { int models = 0, flush = 0; };
    std::map<std::string, Kind> kinds;
    int models = 0, with = 0, shapes = 0, flush = 0, stacked = 0, skinned = 0, blended = 0;
    std::vector<uint8_t> raw;
    for (const std::string& path : gd.list("meshes\\", ".nif")) {
        NifModel m;
        if (!gd.read(path, raw) || !loadNif(raw.data(), raw.size(), m)) continue;
        ++models;
        bool any = false, close = false;
        for (const NifShape& s : m.shapes) {
            if (!s.decal()) continue;
            any = true, ++shapes, skinned += s.skinned, blended += s.alphaBlend;
            bool on = false, onDecal = false;
            for (const NifShape& o : m.shapes)
                if (&o != &s && !(o.decal() && onDecal) && !(!o.decal() && on) && touches(s, o)) (o.decal() ? onDecal : on) = true;
            flush += on, stacked += onDecal, close = close || on;
        }
        if (!any) continue;
        ++with;
        Kind& k = kinds[path.substr(0, path.find('\\', 7))];
        ++k.models, k.flush += close;
    }
    std::printf("%d modelos; %d llevan calcas (%d formas: %d con mezcla, %d con piel)\n%d formas a la misma altura que otra superficie normal de su modelo, y %d que otra calca\n", models, with, shapes, blended, skinned, flush, stacked);
    for (const auto& [name, k] : kinds) std::printf("  %-34s %4d modelos, %4d de ellos con alguna justo encima\n", name.c_str(), k.models, k.flush);
    return 0;
}
