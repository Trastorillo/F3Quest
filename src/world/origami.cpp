#include "world/origami.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>

#include "data/bsa.h"

namespace f3 {
namespace {

constexpr float kUnitsPerCm = 0.7f;
const char kFolder[] = "textures\\origami\\";

struct Figure {
    NifModel model;  // su lado mayor mide 1, apoyada en z = 0
    std::vector<uint8_t> dds;
    float front = 0;  // hacia dónde mira en el fichero, en grados
};
std::map<std::string, Figure>& figures() {
    static std::map<std::string, Figure> f;
    return f;
}

}  // namespace

const std::vector<OrigamiSpot>& origamiSpots() {
    static const std::vector<OrigamiSpot> k = {
#include "world/origami_spots.inc"
    };
    return k;
}

// Cabecera "F3OR", versión y cuántas; por figura: nombre (32), frente (float), vértices, índices y bytes de la textura; luego
// vértices de 14 bytes (posición 3 x int16 / 32767, normal 3 x int8 / 127 y uno libre, uv 2 x uint16 / 65535), índices y textura
bool loadOrigami(const std::vector<uint8_t>& b) {
    figures().clear();
    size_t at = 0;
    auto get = [&](void* to, size_t n) {
        if (n > b.size() - at) return false;
        if (n) std::memcpy(to, b.data() + at, n);
        at += n;
        return true;
    };
    char magic[4];
    uint32_t version = 0, count = 0;
    if (!get(magic, 4) || std::memcmp(magic, "F3OR", 4) || !get(&version, 4) || version != 1 || !get(&count, 4) || count > 256) return false;
    std::map<std::string, Figure> read;
    for (uint32_t i = 0; i < count; ++i) {
        char name[33] = {};
        float front = 0;
        uint32_t nv = 0, ni = 0, nt = 0;
        if (!get(name, 32) || !get(&front, 4) || !get(&nv, 4) || !get(&ni, 4) || !get(&nt, 4)) return false;
        if (nv > 65535 || ni > 1u << 20 || nt > 1u << 24) return false;
        Figure f;
        f.front = front;
        NifShape s;
        for (uint32_t v = 0; v < nv; ++v) {
            struct { int16_t p[3]; int8_t n[4]; uint16_t uv[2]; } q;
            static_assert(sizeof q == 14, "vértice");
            if (!get(&q, sizeof q)) return false;
            for (int k = 0; k < 3; ++k) s.positions.push_back(q.p[k] / 32767.0f), s.normals.push_back(q.n[k] / 127.0f);
            for (int k = 0; k < 2; ++k) s.uvs.push_back(q.uv[k] / 65535.0f);
        }
        s.indices.resize(ni);
        f.dds.resize(nt);
        if (!get(s.indices.data(), ni * 2) || !get(f.dds.data(), nt)) return false;
        for (uint16_t x : s.indices)
            if (x >= nv) return false;
        s.name = name;
        s.diffuse = kFolder + std::string(name) + ".dds";
        f.model.shapes.push_back(std::move(s));
        read.emplace(name, std::move(f));
    }
    figures() = std::move(read);
    return true;
}

size_t origamiCount() { return figures().size(); }
bool origamiHas(const std::string& figure) { return figures().count(figure) != 0; }

bool origamiFile(const std::string& path, std::vector<uint8_t>* out) {
    if (figures().empty() || path.find("origami") == std::string::npos) return false;
    const std::string p = BsaArchive::normalize(path);
    const size_t n = sizeof kFolder - 1;
    if (p.size() < n + 5 || p.compare(0, n, kFolder)) return false;
    auto it = figures().find(p.substr(n, p.size() - n - 4));
    if (it == figures().end()) return false;
    if (out) *out = it->second.dds;
    return true;
}

void placeOrigami(CellScene& scene, const OrigamiSpot& spot) {
    auto it = figures().find(spot.figure);
    if (it == figures().end()) return;
    const Figure& f = it->second;
    const std::string& texture = f.model.shapes[0].diffuse;
    const std::string key = "origami\\" + it->first;
    size_t m = std::find(scene.modelKeys.begin(), scene.modelKeys.end(), key) - scene.modelKeys.begin();
    if (m == scene.modelKeys.size()) {
        scene.models.push_back(f.model);
        scene.modelKeys.push_back(key);
        scene.shapeTexture.push_back({int(scene.textures.size())});
        scene.textures.push_back(texture);
        scene.fxTexture.push_back({});
        scene.modelRig.push_back(-1);
    }
    Placement p;
    p.model = int(m);
    const float pos[3] = {spot.x, spot.y, spot.z}, rot[3] = {0, 0, (spot.yaw - f.front) * 3.14159265f / 180};
    refMatrix(pos, rot, spot.cm * kUnitsPerCm, p.m);
    float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f};
    const std::vector<float>& v = f.model.shapes[0].positions;
    for (size_t i = 0; i < v.size(); ++i) lo[i % 3] = std::min(lo[i % 3], v[i]), hi[i % 3] = std::max(hi[i % 3], v[i]);
    float c[3], r2 = 0;
    for (int k = 0; k < 3; ++k) c[k] = (lo[k] + hi[k]) * 0.5f;
    for (size_t i = 0; i + 2 < v.size(); i += 3) {
        const float d[3] = {v[i] - c[0], v[i + 1] - c[1], v[i + 2] - c[2]};
        r2 = std::max(r2, d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    }
    for (int k = 0; k < 3; ++k) p.center[k] = p.m[k] * c[0] + p.m[4 + k] * c[1] + p.m[8 + k] * c[2] + p.m[12 + k];
    p.radius = std::sqrt(r2) * spot.cm * kUnitsPerCm;
    relight(scene, p);
    scene.placements.push_back(p);
}

void addOrigami(CellScene& scene) {
    if (figures().empty()) return;
    for (const OrigamiSpot& s : origamiSpots())
        if (scene.cellEditorId == s.cell) placeOrigami(scene, s);
}

}  // namespace f3
