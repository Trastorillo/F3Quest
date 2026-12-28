#include "world/origami.h"

#include "data/own_records.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>

#include "data/bsa.h"
#include "world/collision.h"

namespace f3 {
namespace {

constexpr float kUnitsPerCm = 0.7f;
constexpr float kWhaleHangs = 70, kWhaleLong = 440, kGalleryTop = 338;  // la del museo: dónde tiene la tripa, su largo y el techo del foso
const char kFolder[] = "textures\\origami\\";

struct Figure {
    NifModel model;  // su lado mayor mide 1, apoyada en z = 0
    std::vector<uint8_t> dds;
    float front = 0;  // hacia dónde mira en el fichero, en grados
    float top = 0;    // lo alta que es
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

const std::vector<OrigamiSpot>& againSpots() {
    // Al volver al Refugio 101 (MS16) se entra en otra copia. En la misma mesa del aula, junto al proyector: el sitio de Vault101d
    // llevado con el giro de la mesa
    static const std::vector<OrigamiSpot> k = {{"Vault101dMS16", "red_panda", 813.8f, 2388, 6135.3f, 321, 28}};
    return k;
}

const std::vector<OrigamiSpot>& museumSpots() {
    static const std::vector<OrigamiSpot> k = [] {
        // Por orden de las peanas (museumStand): la pared oeste, la este, el fondo, los lados de la entrada y las esquinas
        static const char* const names[kMuseumStands] = {
            "fox", "owl", "rabbit", "mouse", "red_panda", "bulldog", "hereford",
            "sparrow", "butterflyfish", "seahorse", "ship", "unicorn", "griffin", "harpy",
            "dragon", "cuckoo", "grim_reaper", "violin", "violinist",
            "buddha", "cow_skull", "fox_wedding", "fox_bride"};
        std::vector<OrigamiSpot> v;
        for (int i = 0; i < kMuseumStands; ++i) {
            const MuseumStand s = museumStand(i);
            OrigamiSpot at{kMuseumName, names[i], s.x, s.y, kMuseumStand, s.yaw, 60};
            // Las que son casi planas, más grandes: que se distingan desde el pasillo. La peana mide 118 cm
            if (auto it = figures().find(names[i]); it != figures().end()) at.cm = std::clamp(44 / std::max(it->second.top, 0.1f), 60.0f, 100.0f);
            if (std::string(names[i]) == "grim_reaper") at.yaw += 210;  // en el fichero está de espaldas
            if (std::string(names[i]) == "fox_bride") {  // los novios, juntos
                const float a = s.yaw * 3.14159265f / 180, x = std::cos(a) * 17, y = -std::sin(a) * 17;
                at.cm = 48, at.x -= x, at.y -= y;
                v.push_back(at);
                at.figure = "fox_groom", at.x += 2 * x, at.y += 2 * y;
            }
            v.push_back(at);
        }
        constexpr float far = (kMuseumRows - 1) * kMuseumTile;
        v.push_back({kMuseumName, "cuckoo_clock", 0, far + 100, 130, 180, 70, true});
        v.push_back({kMuseumName, "whale", -32, far / 2, kWhaleHangs, 270, kWhaleLong / kUnitsPerCm});
        return v;
    }();
    return k;
}

const OrigamiNote* origamiNote(const std::string& figure) {
    static const OrigamiNote k[] = {
#include "world/origami_names.inc"
    };
    for (const OrigamiNote& n : k)
        if (figure == n.figure) return &n;
    return nullptr;
}

std::string origamiNoteText(const OrigamiNote& n) {
    return (*n.designer ? "Designed by " + std::string(n.designer) + "\n" : std::string()) + "Folded by Trastorillo";
}

const OrigamiSpot* aimedOrigami(const std::string& cell, const float eye[3], float feet, const float dir[3], bool* direct, const CollisionWorld* walls) {
    const OrigamiSpot* best = nullptr;
    float bestCos = -2;
    const float flat = std::hypot(dir[0], dir[1]);
    *direct = false;
    const bool again = std::any_of(againSpots().begin(), againSpots().end(), [&](const OrigamiSpot& s) { return cell == s.cell; });
    for (const OrigamiSpot& s : cell == kMuseumName ? museumSpots() : again ? againSpots() : origamiSpots()) {
        if (cell != s.cell) continue;
        const auto it = figures().find(s.figure);
        if (it == figures().end()) continue;
        const float size = s.cm * kUnitsPerCm, half = (s.wall ? 1.0f : it->second.top) * size * 0.5f;
        const float v[3] = {s.x - eye[0], s.y - eye[1], s.z + half - eye[2]};
        const float across = std::hypot(v[0], v[1]), d = std::hypot(across, v[2]);
        const bool hung = s.z - feet > 0 && s.cm > 400;  // la ballena del museo, desde la barandilla
        if (across > (hung ? 260 : 110) || s.z - feet < -80 || s.z - feet > 150 || d < 1) continue;
        const float c = (v[0] * dir[0] + v[1] * dir[1] + v[2] * dir[2]) / d;
        const bool at = c > 0 && d * std::sqrt(std::max(0.0f, 1 - c * c)) < size * 0.6f;
        const bool ahead = across < 1 || (flat > 1e-3f && (v[0] * dir[0] + v[1] * dir[1]) / (across * flat) > std::cos(0.5f));
        if ((!at && !ahead) || c <= bestCos) continue;
        // Al otro lado de una pared, no. Lo que tenga pegado (la propia mesa, una taza) no la tapa
        const float to[3] = {v[0], v[1], v[2] + half}, n = std::hypot(to[0], to[1], to[2]), u[3] = {to[0] / n, to[1] / n, to[2] / n};
        CollisionWorld::RayHit h;
        if (walls && walls->raycast(eye, u, n, h) && h.t < n - 25) continue;
        best = &s, bestCos = c, *direct = at;
    }
    return best;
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
            f.top = std::max(f.top, q.p[2] / 32767.0f);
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
const NifModel* origamiModel(const std::string& figure) {
    const auto it = figures().find(figure);
    return it == figures().end() ? nullptr : &it->second.model;
}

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
    const bool hung = it->first == "whale" && !std::strcmp(spot.cell, kMuseumName);
    const std::string key = "origami\\" + it->first + (hung ? "|colgada" : "");
    size_t m = std::find(scene.modelKeys.begin(), scene.modelKeys.end(), key) - scene.modelKeys.begin();
    if (m == scene.modelKeys.size()) {
        scene.models.push_back(f.model);
        if (hung) {  // de dos hilos, del color del papel
            NifShape& s = scene.models.back().shapes[0];
            const float back[2][3] = {{-0.22f, -0.075f, 0.18f}, {0.20f, 0.094f, 0.31f}};  // dónde se atan: un poco por dentro del lomo
            for (const float* at : back)
                for (int turn = 0; turn < 2; ++turn) {
                    const uint16_t first = uint16_t(s.positions.size() / 3);
                    for (int k = 0; k < 4; ++k) {
                        const float w = k % 2 ? 0.0022f : -0.0022f;
                        const float p[3] = {turn ? at[0] : at[0] + w, turn ? at[1] + w : at[1], k < 2 ? at[2] : (kGalleryTop - kWhaleHangs) / kWhaleLong};
                        s.positions.insert(s.positions.end(), p, p + 3);
                        const float n[3] = {0, 0, 1}, uv[2] = {s.uvs[0], s.uvs[1]};
                        s.normals.insert(s.normals.end(), n, n + 3), s.uvs.insert(s.uvs.end(), uv, uv + 2);
                    }
                    for (int k : {0, 1, 2, 1, 3, 2, 0, 2, 1, 1, 2, 3}) s.indices.push_back(uint16_t(first + k));
                }
        }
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
    if (spot.wall) {  // las que se cuelgan vienen boca arriba, con lo de arriba hacia +Y: el frente (+Z) sale de la pared
        const float size = spot.cm * kUnitsPerCm, a = spot.yaw * 3.14159265f / 180, out[3] = {std::sin(a), std::cos(a), 0};
        const float axes[3][3] = {{-out[1], out[0], 0}, {0, 0, 1}, {out[0], out[1], 0}};
        for (int c = 0; c < 3; ++c)
            for (int r = 0; r < 3; ++r) p.m[c * 4 + r] = axes[c][r] * size;
        p.m[14] = spot.z + size * 0.5f;
    }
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
    for (const std::vector<OrigamiSpot>* all : {&origamiSpots(), &againSpots(), &museumSpots()})
        for (const OrigamiSpot& s : *all)
            if (scene.cellEditorId == s.cell) placeOrigami(scene, s);
}

}  // namespace f3
