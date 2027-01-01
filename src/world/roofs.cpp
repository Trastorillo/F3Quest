#include "world/roofs.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "data/bsa.h"
#include "world/exterior.h"

namespace f3 {
namespace {

constexpr int kTable[] = {
#include "world/roofs.inc"
};
constexpr char kTexture[] = "textures\\architecture\\urban\\gnrroof01.dds";
constexpr float kTile = 512;  // lo que ocupa la textura una vez

bool wasteland(const std::string& world) { return BsaArchive::normalize(world) == "wasteland"; }

}  // namespace

const std::vector<Roof>& roofs() {
    static const std::vector<Roof> all = [] {
        std::vector<Roof> v;
        for (size_t i = 0; i < std::size(kTable);) {
            Roof r{float(kTable[i]), {}};
            const size_t n = size_t(kTable[i + 1]) * 2;
            r.xy.assign(kTable + i + 2, kTable + i + 2 + n);
            v.push_back(std::move(r)), i += 2 + n;
        }
        return v;
    }();
    return all;
}

std::vector<uint16_t> coverRoof(const std::vector<float>& xy) {
    std::vector<uint16_t> left(xy.size() / 2), out;
    for (size_t i = 0; i < left.size(); ++i) left[i] = uint16_t(i);
    auto turn = [&](uint16_t a, uint16_t b, uint16_t c) {
        return (xy[b * 2u] - xy[a * 2u]) * (xy[c * 2u + 1] - xy[a * 2u + 1]) - (xy[b * 2u + 1] - xy[a * 2u + 1]) * (xy[c * 2u] - xy[a * 2u]);
    };
    auto same = [&](uint16_t a, uint16_t b) { return xy[a * 2u] == xy[b * 2u] && xy[a * 2u + 1] == xy[b * 2u + 1]; };
    while (left.size() > 3) {
        const size_t n = left.size();
        size_t cut = n;
        for (size_t i = 0; i < n && cut == n; ++i) {
            const uint16_t a = left[(i + n - 1) % n], b = left[i], c = left[(i + 1) % n];
            if (turn(a, b, c) <= 0) continue;
            bool clear = true;
            for (uint16_t p : left)
                if (!same(p, a) && !same(p, b) && !same(p, c) && turn(a, b, p) >= 0 && turn(b, c, p) >= 0 && turn(c, a, p) >= 0) { clear = false; break; }
            if (clear) cut = i;
        }
        if (cut == n) {  // no queda ninguna limpia: la esquina más plana
            cut = 0;
            float flat = 1e30f;
            for (size_t i = 0; i < n; ++i)
                if (const float t = std::fabs(turn(left[(i + n - 1) % n], left[i], left[(i + 1) % n])); t < flat) flat = t, cut = i;
        } else {
            out.insert(out.end(), {left[(cut + n - 1) % n], left[cut], left[(cut + 1) % n]});
        }
        left.erase(left.begin() + ptrdiff_t(cut));
    }
    if (left.size() == 3 && turn(left[0], left[1], left[2]) > 0) out.insert(out.end(), left.begin(), left.end());
    return out;
}

void addRoofs(CellScene& scene, const std::string& world, int x, int y, int side) {
    if (!wasteland(world)) return;
    const float from[2] = {float(x) * kExteriorCellSize, float(y) * kExteriorCellSize}, wide = float(side) * kExteriorCellSize;
    NifShape s;
    float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
    for (const Roof& r : roofs()) {
        float mid[2] = {0, 0};
        for (size_t i = 0; i < r.xy.size(); ++i) mid[i % 2] += r.xy[i] * 2 / float(r.xy.size());
        if (mid[0] < from[0] || mid[1] < from[1] || mid[0] >= from[0] + wide || mid[1] >= from[1] + wide) continue;
        const size_t first = s.positions.size() / 3;
        if (first + r.xy.size() / 2 > 65000) break;
        for (size_t i = 0; i + 1 < r.xy.size(); i += 2) {
            const float p[3] = {r.xy[i] - from[0], r.xy[i + 1] - from[1], r.z};
            for (int k = 0; k < 3; ++k) lo[k] = std::min(lo[k], p[k]), hi[k] = std::max(hi[k], p[k]);
            s.positions.insert(s.positions.end(), p, p + 3);
            s.normals.insert(s.normals.end(), {0, 0, 1});
            s.uvs.insert(s.uvs.end(), {p[0] / kTile, p[1] / kTile});
        }
        for (uint16_t i : coverRoof(r.xy)) s.indices.push_back(uint16_t(first + i));
    }
    if (s.indices.empty()) return;
    s.name = "techos", s.diffuse = kTexture;
    Placement p;
    p.model = int(scene.models.size());
    const float at[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, from[0], from[1], 0, 1};
    std::memcpy(p.m, at, sizeof(at));
    for (int k = 0; k < 3; ++k) p.center[k] = (lo[k] + hi[k]) / 2 + (k < 2 ? from[k] : 0), p.radius += (hi[k] - lo[k]) * (hi[k] - lo[k]) / 4;
    p.radius = std::sqrt(p.radius);
    NifModel m;
    m.shapes.push_back(std::move(s));
    scene.models.push_back(std::move(m));
    scene.modelKeys.push_back("techos " + std::to_string(x) + "," + std::to_string(y));
    auto it = std::find(scene.textures.begin(), scene.textures.end(), kTexture);
    scene.shapeTexture.push_back({int(it - scene.textures.begin())});
    if (it == scene.textures.end()) scene.textures.push_back(kTexture);
    scene.modelRig.push_back(-1);
    scene.placements.push_back(p);
}

void paintWallsInside(CellScene& scene, const std::string& world) {
    if (!wasteland(world)) return;
    for (size_t i = 0; i < scene.models.size() && i < scene.modelKeys.size(); ++i) {
        const std::string& k = scene.modelKeys[i];
        if (k.find("architecture\\urban\\") == std::string::npos) continue;
        bool yes = false;
        for (const char* w : {"\\backdrop\\", "\\buildingscomplete\\", "\\buildingkits\\", "\\artdeco\\", "\\destroyedfacades\\"}) yes |= k.find(w) != std::string::npos;
        if (!yes) continue;
        for (NifShape& s : scene.models[i].shapes)
            if (!s.alphaBlend && !s.decal()) s.doubleSided = true;
    }
}

}  // namespace f3
