#include "cell.h"

#include "data/nif_layers.h"
#include "world/settle.h"
#include "world/leveled.h"
#include "world/script_edits.h"
#include "world/actor.h"
#include "world/collision.h"
#include "world/destruction.h"
#include "world/fx.h"
#include "world/new_year_decor.h"
#include "world/origami.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <mutex>
#include <set>

namespace f3 {

// Puntos de la superficie de un modelo, uno por cada casilla de 40 unidades
static std::shared_ptr<const std::vector<std::array<float, 3>>> doorSkin(const NifModel& m) {
    auto out = std::make_shared<std::vector<std::array<float, 3>>>();
    std::set<std::array<int, 3>> seen;
    for (const NifShape& s : m.shapes)
        for (size_t t = 0; t + 2 < s.indices.size(); t += 3) {
            const float *a = &s.positions[size_t(s.indices[t]) * 3], *b = &s.positions[size_t(s.indices[t + 1]) * 3], *c = &s.positions[size_t(s.indices[t + 2]) * 3];
            float longest = 0;
            for (int k = 0; k < 3; ++k) longest = std::max({longest, std::fabs(b[k] - a[k]), std::fabs(c[k] - a[k]), std::fabs(c[k] - b[k])});
            const int n = std::clamp(int(longest / 40) + 1, 1, 40);
            for (int i = 0; i <= n; ++i)
                for (int j = 0; i + j <= n; ++j) {
                    std::array<float, 3> p;
                    for (int k = 0; k < 3; ++k) p[size_t(k)] = a[k] + (b[k] - a[k]) * float(i) / float(n) + (c[k] - a[k]) * float(j) / float(n);
                    if (seen.insert({int(std::floor(p[0] / 40)), int(std::floor(p[1] / 40)), int(std::floor(p[2] / 40))}).second) out->push_back(p);
                }
        }
    return out;
}

void doorAimPoint(const CellScene& scene, const Door& d, const float player[3], float out[3]) {
    std::copy(d.pos, d.pos + 3, out);
    if (d.placement < 0) return;
    const Placement& p = scene.placements[size_t(d.placement)];
    std::copy(p.center, p.center + 3, out);
    // Lo más cercano a la altura del pecho
    float best = 1e30f;
    if (d.shape)
        for (const std::array<float, 3>& s : *d.shape) {
            float w[3], far = 0;
            for (int r = 0; r < 3; ++r) {
                w[r] = p.m[r] * s[0] + p.m[4 + r] * s[1] + p.m[8 + r] * s[2] + p.m[12 + r];
                const float v = w[r] - player[r] - (r == 2 ? 75.f : 0.f);
                far += v * v;
            }
            if (far < best) best = far, std::copy(w, w + 3, out);
        }
}

// La puerta más centrada en la mirada (en horizontal, ±35°) y a mano. big: las muy grandes (la del Refugio) llegan más lejos, que
// tienen el centro lejos de donde se puede estar
static int aimedDoorIn(const CellScene& scene, const float player[3], float yaw, bool big, float& bestCos) {
    const float fx = -std::sin(yaw), fy = std::cos(yaw);
    int best = -1;
    auto look = [&](size_t i, const float* c, float reach, float top, float bottom = -100, float most = 1) {
        const float vx = c[0] - player[0], vy = c[1] - player[1], vz = c[2] - player[2];
        const float dist = std::sqrt(vx * vx + vy * vy);
        if (dist > reach || vz < bottom || vz > top) return;
        const float cosA = std::min(most, dist < 1.0f ? 1.0f : (vx * fx + vy * fy) / dist);
        if (cosA > bestCos) bestCos = cosA, best = int(i);
    };
    for (size_t i = 0; i < scene.doors.size(); ++i) {
        const Door& d = scene.doors[i];
        const float bottom = d.teleport ? -160.f : -100.f;  // las que bajan por un hueco del suelo
        if (d.placement < 0 || d.teleport) look(i, d.pos, d.placement < 0 ? 160.f : 130.f, d.placement < 0 ? 250.f : 100.f);
        if (d.placement < 0) continue;
        const Placement& p = scene.placements[size_t(d.placement)];
        const float radius = big ? p.radius : 0.0f;
        look(i, p.center, std::max(160.0f, std::min(radius * 0.7f, 450.0f)), std::max(250.0f, std::min(radius, 450.0f)), bottom);
        // Hay modelos que llevan detrás el tubo al que dan (las rejas de las alcantarillas, LPipeDoor01: 6,5 m), o que cuelgan muy por
        // debajo de su pivote y en diagonal (LPipeExtDoor01: 20 m), y escaleras de 5 m: ni el centro ni el pivote están a mano. Vale la
        // parte que se tenga delante; pero si se mira a otra puerta más pequeña, esa
        if (!d.shape || std::hypot(p.center[0] - player[0], p.center[1] - player[1], p.center[2] - player[2]) > p.radius + 260) continue;
        for (const std::array<float, 3>& s : *d.shape) {
            float w[3];
            for (int r = 0; r < 3; ++r) w[r] = p.m[r] * s[0] + p.m[4 + r] * s[1] + p.m[8 + r] * s[2] + p.m[12 + r];
            look(i, w, 130, 250, bottom, 0.93f);
        }
    }
    return best;
}

int aimedExteriorDoor(const CellScene& scene, const float player[3], float yaw, float& bestCos) {
    return aimedDoorIn(scene, player, yaw, false, bestCos);
}

void adjustDoorExit(const EsmFile& esm, uint32_t base, uint32_t destination, float pos[3], float yaw) {
    // AntMoundDoor01: los marcadores exteriores están sobre el hueco. Salir por la pendiente de enfrente.
    if (base != 0x79f0d) return;
    const Record* dest = esm.byFormId(destination);
    if (!dest || !esm.inWorldspace(*dest)) return;
    pos[0] += 192.f * std::sin(yaw);
    pos[1] += 192.f * std::cos(yaw);
}

int aimedInteriorDoor(const CellScene& scene, const float player[3], float yaw) {
    float bestCos = std::cos(0.6f);
    return aimedDoorIn(scene, player, yaw, true, bestCos);
}

bool GameData::addArchive(std::unique_ptr<BsaArchive> a) {
    if (!a) return false;
    archives_.push_back(std::move(a));
    return true;
}

// Ficheros generados en memoria (caras horneadas): ruta normalizada -> bytes, con orden de llegada para olvidar
// los más viejos
struct GameData::Generated {
    std::mutex mu;
    std::unordered_map<std::string, std::shared_ptr<const std::vector<uint8_t>>> files;
    std::deque<std::string> order;
    size_t bytes = 0;
    std::shared_ptr<const std::vector<uint8_t>> find(const std::string& path) {
        std::lock_guard<std::mutex> lk(mu);
        if (files.empty()) return nullptr;
        auto it = files.find(BsaArchive::normalize(path));
        return it == files.end() ? nullptr : it->second;
    }
};

GameData::GameData() : generated_(std::make_shared<Generated>()) {}

void GameData::putGenerated(const std::string& path, std::vector<uint8_t> bytes) const {
    constexpr size_t kMaxBytes = 96u << 20;  // una cara a 1024 ocupa 0,7 MB
    std::string key = BsaArchive::normalize(path);
    auto data = std::make_shared<const std::vector<uint8_t>>(std::move(bytes));
    Generated& g = *generated_;
    std::lock_guard<std::mutex> lk(g.mu);
    auto it = g.files.find(key);
    if (it != g.files.end()) {
        g.bytes -= it->second->size();
        it->second = data;
    } else {
        g.files.emplace(key, data);
        g.order.push_back(key);
    }
    g.bytes += data->size();
    while (g.bytes > kMaxBytes && g.order.size() > 1) {
        auto old = g.files.find(g.order.front());
        if (old != g.files.end()) {
            g.bytes -= old->second->size();
            g.files.erase(old);
        }
        g.order.pop_front();
    }
}

std::string GameData::localized(const std::string& path) const {
    static const char* const kLanguages[] = {"english", "german", "french", "spanish", "italian"};
    static const char* const kPlatforms[] = {"xbox", "xenon", "ps3", "ps3o"};
    std::string norm = BsaArchive::normalize(path);
    // Carpetas de la ruta que son un idioma o una plataforma: se cambian por las elegidas
    std::string want;
    size_t start = 0;
    bool changed = false;
    while (start <= norm.size()) {
        size_t end = norm.find('\\', start);
        if (end == std::string::npos) end = norm.size();
        std::string part = norm.substr(start, end - start);
        if (end < norm.size()) {
            for (const char* l : kLanguages)
                if (part == l && part != language_) part = language_, changed = true;
            for (const char* p : kPlatforms)
                if (part == p) part = "pc", changed = true;
        }
        want += part;
        if (end < norm.size()) want += '\\';
        start = end + 1;
    }
    if (!changed) return path;
    for (const auto& a : archives_)
        if (a->find(want)) return want;
    return path;
}

bool GameData::exists(const std::string& path) const {
    if (generated_->find(path) || origamiFile(path, nullptr) || festiveFile(path, nullptr)) return true;
    if (own.count() && own.has(BsaArchive::normalize(path))) return true;
    const std::string p = localized(path);
    for (const auto& a : archives_)
        if (a->find(p)) return true;
    return false;
}

bool GameData::read(const std::string& path, std::vector<uint8_t>& out, int ownSide) const {
    if (auto g = generated_->find(path)) {
        out = *g;
        return true;
    }
    if (origamiFile(path, &out) || festiveFile(path, &out)) return true;
    if (own.count() && own.read(BsaArchive::normalize(path), out, ownSide)) return true;
    const std::string p = localized(path);
    for (auto it = archives_.rbegin(); it != archives_.rend(); ++it)
        if (const auto* e = (*it)->find(p)) return (*it)->read(*e, out);
    return false;
}

std::vector<std::string> GameData::list(const std::string& prefix, const std::string& suffix) const {
    std::string pre = BsaArchive::normalize(prefix), suf = BsaArchive::normalize(suffix);
    std::vector<std::string> out;
    for (const auto& a : archives_)
        for (const auto& e : a->entries())
            if (e.path.size() >= pre.size() + suf.size() && e.path.compare(0, pre.size(), pre) == 0 &&
                e.path.compare(e.path.size() - suf.size(), suf.size(), suf) == 0)
                out.push_back(e.path);
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

namespace {

constexpr uint32_t kCocMarkerHeading = 0x00000032;  // marcador de destino de "coc" que tienen casi todas las celdas

float rdf(const uint8_t* p) {
    float f;
    std::memcpy(&f, p, 4);
    return f;
}
uint32_t rd32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | (uint32_t(p[3]) << 24); }

float srgbToLinear(uint8_t c) { return std::pow(c / 255.0f, 2.2f); }

// Iluminación de la celda (XCLL, 40 bytes): ambiente, direccional y niebla (colores RGBA de 8 bits),
// niebla cerca/lejos, giro de la luz direccional (grados, enteros) y su atenuación.
void readCellLighting(const EsmFile& esm, const Record& cell, CellScene& out) {
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (!esm.subRecords(cell, subs, scratch)) return;
    uint8_t d[40] = {};
    bool have = false;
    uint32_t tplId = 0, inherit = 0;
    for (const SubRecord& s : subs) {
        if (s.type == fourcc("XCLL") && s.size >= 28) {
            std::memcpy(d, s.data, std::min<size_t>(s.size, sizeof(d)));
            have = true;
        } else if (s.type == fourcc("LTMP") && s.size >= 4) {
            tplId = rd32(s.data);
        } else if (s.type == fourcc("LNAM") && s.size >= 4) {
            inherit = rd32(s.data);
        }
    }
    // Plantilla de iluminación (LGTM): cada bit de LNAM dice qué parte se toma de ella en vez del XCLL
    // (ambiente, direccional, color de niebla, niebla cerca, niebla lejos, giro, ...)
    if (const Record* t = tplId ? esm.byFormId(tplId) : nullptr; t && t->type == fourcc("LGTM") && inherit) {
        std::vector<SubRecord> ts;
        std::vector<uint8_t> tscratch;
        if (esm.subRecords(*t, ts, tscratch))
            for (const SubRecord& s : ts) {
                if (s.type != fourcc("DATA") || s.size < 28) continue;
                struct Field { uint32_t bit; size_t off, len; };
                // ... atenuación de la direccional (0x40), distancia de recorte (0x80) y potencia de la niebla (0x100)
                const Field fields[] = {{0x1, 0, 4},   {0x2, 4, 4},   {0x4, 8, 4},   {0x8, 12, 4},  {0x10, 16, 4},
                                        {0x20, 20, 8}, {0x40, 28, 4}, {0x80, 32, 4}, {0x100, 36, 4}};
                for (const Field& f : fields)
                    if ((inherit & f.bit) && f.off + f.len <= s.size) std::memcpy(d + f.off, s.data + f.off, f.len);
                have = true;
            }
    }
    if (!have) return;
    // XCLL de 40 bytes: ... atenuación de la direccional (28), recorte de la niebla (32) y su potencia (36)
    const float dirFade = rdf(d + 28) > 0 ? rdf(d + 28) : 1.0f;
    for (int k = 0; k < 3; ++k) {
        out.ambientG[k] = d[k] / 255.0f;
        out.directionalG[k] = d[4 + k] / 255.0f * dirFade;
        out.ambient[k] = srgbToLinear(d[k]);
        out.directional[k] = std::pow(out.directionalG[k], 2.2f);
        out.fogColor[k] = srgbToLinear(d[8 + k]);
    }
    out.fogNear = rdf(d + 12);
    out.fogFar = rdf(d + 16);
    out.fogPower = rdf(d + 36) > 0 ? rdf(d + 36) : 1.0f;
    float rx = float(int32_t(rd32(d + 20))) * 3.14159265f / 180.0f;
    float rz = float(int32_t(rd32(d + 24))) * 3.14159265f / 180.0f;
    // Dirección de la luz: se parte de "hacia arriba" y se gira (X, luego Z)
    float v[3] = {0, -std::sin(rx), std::cos(rx)};
    out.directionalDir[0] = v[0] * std::cos(rz) - v[1] * std::sin(rz);
    out.directionalDir[1] = v[0] * std::sin(rz) + v[1] * std::cos(rz);
    out.directionalDir[2] = v[2];
    out.hasCellLighting = true;
}

// Luz (LIGH). DATA: tiempo (i32), radio (u32), color RGBA de 8 bits, flags (u32), exponente de caída,
// FOV, ... FNAM: intensidad.
bool readLight(const EsmFile& esm, const Record& base, PointLight& L, std::string* debug) {
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (!esm.subRecords(base, subs, scratch)) return false;
    bool have = false;
    float fade = 1;
    for (const SubRecord& s : subs) {
        if (s.type == fourcc("DATA") && s.size >= 16) {
            L.radius = float(rd32(s.data + 4));
            for (int k = 0; k < 3; ++k) {
                L.color[k] = srgbToLinear(s.data[8 + k]);
                L.colorG[k] = s.data[8 + k] / 255.0f;
            }
            L.flags = rd32(s.data + 12);
            have = true;
            if (debug) {
                char b[8];
                for (uint32_t i = 0; i < s.size; ++i) { std::snprintf(b, sizeof(b), "%02x ", s.data[i]); *debug += b; }
            }
        } else if (s.type == fourcc("FNAM") && s.size >= 4) {
            fade = rdf(s.data);
        }
    }
    if (debug) *debug += " FNAM=" + std::to_string(fade);
    if (!have) return false;
    for (float& c : L.color) c *= fade;
    for (float& c : L.colorG) c *= fade;
    return true;
}

// Peso de una luz sobre una esfera: intensidad * atenuación en el punto más cercano
float lightWeight(const PointLight& L, const float* c, float r) {
    float d[3] = {L.pos[0] - c[0], L.pos[1] - c[1], L.pos[2] - c[2]};
    float dist = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]) - r;
    if (dist < 0) dist = 0;
    if (dist >= L.radius) return 0;
    float a = 1 - (dist * dist) / (L.radius * L.radius);
    return a * (L.color[0] + L.color[1] + L.color[2]);
}

}  // namespace

void refMatrix(const float pos[3], const float rot[3], float scale, float m[16]) {
    float cx = std::cos(-rot[0]), sx = std::sin(-rot[0]);
    float cy = std::cos(-rot[1]), sy = std::sin(-rot[1]);
    float cz = std::cos(-rot[2]), sz = std::sin(-rot[2]);
    // R = Rx * Ry * Rz (vectores columna), con los ángulos negados. Comprobado con f3info rotcheck: las carreteras
    // inclinadas del exterior quedan pegadas al terreno con este orden (con Rz * Ry * Rx salían giradas de más).
    float r[9] = {
        cy * cz,                -cy * sz,                sy,
        sx * sy * cz + cx * sz, -sx * sy * sz + cx * cz, -sx * cy,
        -cx * sy * cz + sx * sz, cx * sy * sz + sx * cz, cx * cy,
    };
    for (int c = 0; c < 3; ++c) {
        for (int rr = 0; rr < 3; ++rr) m[c * 4 + rr] = r[rr * 3 + c] * scale;
        m[c * 4 + 3] = 0;
    }
    m[12] = pos[0];
    m[13] = pos[1];
    m[14] = pos[2];
    m[15] = 1;
}

namespace {

std::string modelPathOf(const EsmFile& esm, const Record& base, std::vector<SubRecord>& subs, std::vector<uint8_t>& scratch) {
    if (!esm.subRecords(base, subs, scratch)) return {};
    // Ropa y armaduras: MODL es el modelo puesto en el cuerpo; el de suelo es MOD2.
    uint32_t want = base.type == fourcc("ARMO") ? fourcc("MOD2") : fourcc("MODL");
    for (int attempt = 0; attempt < 2; ++attempt) {
        for (const SubRecord& s : subs)
            if (s.type == want && s.size > 1)
                return std::string(reinterpret_cast<const char*>(s.data), strnlen(reinterpret_cast<const char*>(s.data), s.size));
        // Las nudilleras no traen MODL: el de suelo es MOD4 y el puesto, el de su lista (bipedModels)
        want = base.type == fourcc("WEAP") ? fourcc("MOD4") : fourcc("MODL");
    }
    return {};
}

}  // namespace

bool barrierModel(const std::string& key) {
    if (key.rfind("meshes\\dlcanch\\", 0)) return false;
    for (const char* w : {"\\dlcanchfxboundwall", "\\bunkers\\bridges\\", "\\dlcanchbnkrazorwall", "\\clutter\\pipeline\\", "\\refinery\\pipes\\"})
        if (key.find(w) != std::string::npos) return true;
    return false;
}

bool buildCell(const EsmFile& esm, const GameData& data, const std::string& cellEditorId, CellScene& out,
               std::string* error) {
    out = {};
    out.cellEditorId = cellEditorId;
    const Record* cell = esm.byEditorId(cellEditorId);
    if (!cell || cell->type != fourcc("CELL")) {
        if (error) *error = "no hay una celda llamada " + cellEditorId;
        return false;
    }

    readCellLighting(esm, *cell, out);
    {
        // Agua de la celda: DATA 0x02, a la altura de XCLW, del tipo de XCWT (si no, el agua por defecto)
        std::vector<SubRecord> subs;
        std::vector<uint8_t> scratch;
        uint8_t flags = 0;
        float h = 1e31f;
        uint32_t type = 0x18;  // DefaultWater
        if (esm.subRecords(*cell, subs, scratch))
            for (const SubRecord& s : subs) {
                if (s.type == fourcc("DATA") && s.size >= 1) flags = s.data[0];
                else if (s.type == fourcc("XCLW") && s.size >= 4) h = rdf(s.data);
                else if (s.type == fourcc("XCWT") && s.size >= 4) type = rd32(s.data);
                else if (s.type == fourcc("XCIM") && s.size >= 4) out.imageSpace = rd32(s.data);
            }
        out.hasWater = (flags & 0x02) && std::fabs(h) < 1e9f;  // casi todas dicen -2147483648 o el máximo: ninguna
        out.waterHeight = h;
        out.waterType = type;
    }
    addReferences(esm, data, esm.cellChildren(*cell), out);
    // El puente de mando de Zeta (DLC05SpaceBridge02) dice tener agua doce metros por encima de la entrada y de todo su suelo: no se cuenta
    if (out.hasSpawn && out.waterHeight > out.spawn[2] + 200) out.hasWater = false;
    settleDecals(out);  // los papeles del suelo
    addOrigami(out);
    return true;
}

void movePlacement(Placement& p, const float pos[3], const float rot[3]) {
    const float s = std::sqrt(p.m[0] * p.m[0] + p.m[1] * p.m[1] + p.m[2] * p.m[2]);
    // El centro, en el espacio del modelo: gira con él
    float c[3], d[3] = {p.center[0] - p.m[12], p.center[1] - p.m[13], p.center[2] - p.m[14]};
    for (int i = 0; i < 3; ++i) c[i] = s > 0 ? (p.m[i * 4] * d[0] + p.m[i * 4 + 1] * d[1] + p.m[i * 4 + 2] * d[2]) / (s * s) : 0;
    const float r[3] = {p.actor ? 0 : rot[0], p.actor ? 0 : rot[1], rot[2]};
    refMatrix(pos, r, s, p.m);
    for (int i = 0; i < 3; ++i) p.center[i] = p.m[i] * c[0] + p.m[4 + i] * c[1] + p.m[8 + i] * c[2] + p.m[12 + i];
}

void syncLightingGamma(CellScene& scene) {
    for (int k = 0; k < 3; ++k) {
        scene.ambientG[k] = std::pow(std::max(scene.ambient[k], 0.0f), 1.0f / 2.2f);
        scene.directionalG[k] = std::pow(std::max(scene.directional[k], 0.0f), 1.0f / 2.2f);
    }
}

void relight(const CellScene& scene, Placement& p) {
    std::vector<std::pair<float, int>> cand;
    for (size_t li = 0; li < scene.lights.size(); ++li) {
        float w = lightWeight(scene.lights[li], p.center, p.radius);
        if (w > 0) cand.push_back({w, int(li)});
    }
    std::sort(cand.rbegin(), cand.rend());
    p.lightCount = int(std::min<size_t>(cand.size(), kMaxLightsPerObject));
    for (int i = 0; i < p.lightCount; ++i) p.lights[i] = cand[size_t(i)].second;
}

// Lo más que se aparta de c (espacio del modelo) alguna forma mientras hace cualquiera de sus secuencias
static float sequenceReach(const NifModel& m, const NifSequences& seqs, const float c[3]) {
    std::vector<std::array<float, 4>> ball(m.shapes.size());
    for (size_t g = 0; g < ball.size(); ++g) {
        const std::vector<float>& v = m.shapes[g].positions;
        float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f}, r2 = 0;
        for (size_t i = 0; i + 2 < v.size(); i += 3)
            for (int k = 0; k < 3; ++k) lo[k] = std::min(lo[k], v[i + k]), hi[k] = std::max(hi[k], v[i + k]);
        for (int k = 0; k < 3; ++k) ball[g][k] = (lo[k] + hi[k]) / 2, r2 += (hi[k] - lo[k]) * (hi[k] - lo[k]) / 4;
        ball[g][3] = v.empty() ? -1 : std::sqrt(r2);
    }
    float reach = 0;
    std::vector<NifXform> delta;
    for (const NifSequence& q : seqs.sequences)
        for (int i = 0; i <= 12; ++i) {
            std::map<std::string, KfKey> keys;
            q.anim.sample(q.anim.start + q.anim.duration * float(i) / 12, keys);
            poseRigidShapes(m, keys, delta);
            for (size_t g = 0; g < delta.size(); ++g) {
                const NifXform& x = delta[g];
                if (ball[g][3] < 0 || x.s < 1e-3f) continue;
                float at[3];
                x.apply(ball[g].data(), at);
                reach = std::max(reach, std::hypot(at[0] - c[0], at[1] - c[1], at[2] - c[2]) + ball[g][3] * x.s);
            }
        }
    return reach;
}

// Las paredes invisibles: su objeto base y las capas de choque que llevan (sin XTRI, la de pared)
constexpr uint32_t kCollisionMarker = 0x21, kActorZoneLayer = 22, kInvisibleWallLayer = 27;

static void addRefs(const EsmFile& esm, const GameData& data, const std::vector<const Record*>& refs,
                    const std::vector<RefPlace>* places, CellScene& out);

void addReferences(const EsmFile& esm, const GameData& data, const std::vector<const Record*>& refs, CellScene& out) {
    addRefs(esm, data, refs, nullptr, out);
}

void addPlaced(const EsmFile& esm, const GameData& data, const std::vector<RefPlace>& places, CellScene& out) {
    // Las que están en el ESM se leen de allí (puerta, escala...); las demás llevan un registro vacío
    std::vector<Record> blank(places.size());
    std::vector<const Record*> refs;
    for (size_t i = 0; i < places.size(); ++i) {
        const RefPlace& p = places[i];
        if (const Record* r = esm.byFormId(p.ref)) {
            refs.push_back(r);
            continue;
        }
        const Record* base = esm.byFormId(p.base);
        blank[i] = {};
        blank[i].type = base && base->type == fourcc("NPC_") ? fourcc("ACHR")
                        : base && base->type == fourcc("CREA") ? fourcc("ACRE") : fourcc("REFR");
        blank[i].formId = p.ref;
        blank[i].parentGroup = -1;
        refs.push_back(&blank[i]);
    }
    addRefs(esm, data, refs, &places, out);
}

static void addRefs(const EsmFile& esm, const GameData& data, const std::vector<const Record*>& refs,
                    const std::vector<RefPlace>* places, CellScene& out) {
    std::unordered_map<std::string, int> modelIndex, texIndex;
    std::vector<SubRecord> subs, baseSubs;
    std::vector<uint8_t> scratch, baseScratch, bytes;
    float sum[3] = {0, 0, 0};
    size_t sumN = 0;

    // Registra un modelo con sus texturas; devuelve su índice
    auto addTexture = [&](const std::string& path) {
        std::string tk = BsaArchive::normalize(path);
        if (tk.rfind("textures\\", 0) != 0) tk = "textures\\" + tk;
        auto ti = texIndex.find(tk);
        if (ti == texIndex.end()) {
            ti = texIndex.emplace(tk, int(out.textures.size())).first;
            out.textures.push_back(tk);
        }
        return ti->second;
    };
    auto addModel = [&](NifModel&& nif, const std::string& key) -> int {
        std::vector<int> st, ft;
        if (nif.fx)
            for (const FxSystem& s : nif.fx->systems) ft.push_back(s.texture.empty() ? -1 : addTexture(s.texture));
        for (const NifShape& sh : nif.shapes) {
            if (!sh.glow.empty()) addTexture(sh.glow);
            if (!sh.relief.empty()) addTexture(sh.relief);
            if (sh.diffuse.empty()) {
                st.push_back(-1);
                out.diagnostics["forma sin textura [" + sh.propertyTypes + "]: " + key]++;
                continue;
            }
            st.push_back(addTexture(sh.diffuse));
        }
        int mi = int(out.models.size());
        out.models.push_back(std::move(nif));
        out.modelKeys.push_back(key);
        out.shapeTexture.push_back(std::move(st));
        out.fxTexture.resize(size_t(mi) + 1);
        out.fxTexture.back() = std::move(ft);
        out.modelRig.push_back(-1);
        return mi;
    };
    ActorBuilder actors(esm, data);
    std::unordered_map<int, std::array<float, 3>> posters;  // los modelos que son carteles, y hacia dónde miran
    std::set<int> spotted;                        // modelos con sus etapas ya leídas
    std::unordered_map<int, float> thrownTo;      // hasta dónde llegan las piezas que suelta
    auto stageSpots = [&](int model, const std::string& key) {
        std::vector<uint8_t> file;
        if (spotted.insert(model).second && data.read(key, file)) out.models[size_t(model)].stages = nifStageSpots(file.data(), file.size());
    };
    auto wreckModel = [&](const std::string& path, int stage) -> int {
        const std::string key = path + "|" + std::to_string(stage);  // puesto de adorno, el mismo modelo no enseña lo de sus etapas
        auto it = modelIndex.find(key);
        int mi = it == modelIndex.end() ? -1 : it->second;
        if (it == modelIndex.end()) {
            std::vector<uint8_t> file;
            NifModel nif;
            if (data.read(path, file) && loadNif(file.data(), file.size(), nif, nullptr, true, stage) && !nif.shapes.empty()) {
                // Sin material no se pinta: la caja que guarda el autobús para calcular sus choques salía como un cubo blanco
                nif.shapes.erase(std::remove_if(nif.shapes.begin(), nif.shapes.end(), [](const NifShape& sh) {
                    return sh.propertyTypes.find("Shader") == std::string::npos;
                }), nif.shapes.end());
                auto fx = std::make_shared<NifFx>();
                if (loadNifFx(file.data(), file.size(), nif, *fx)) nif.fx = std::move(fx);
                separateLayers(nif);
                mi = addModel(std::move(nif), key);
            } else {
                ++out.modelsFailed;
                out.diagnostics["modelo roto fallido: " + key]++;
            }
            modelIndex[key] = mi;
        }
        if (mi < 0 || thrownTo.count(mi)) return mi;
        stageSpots(mi, path);
        KfAnim pieces = wreckThrow(out.models[size_t(mi)], thrownTo[mi]);
        if (pieces.tracks.empty()) return mi;
        if (out.modelAnims.size() <= size_t(mi)) out.modelAnims.resize(size_t(mi) + 1);
        auto seqs = std::make_shared<NifSequences>();
        if (out.modelAnims[size_t(mi)]) *seqs = *out.modelAnims[size_t(mi)];
        seqs->sequences.push_back({kThrowSequence, std::move(pieces)});
        out.modelAnims[size_t(mi)] = std::move(seqs);
        return mi;
    };

    // Lo que trae guardada la postura de sus piezas (XRGD): cada referencia, con su propio modelo ya colocado. En su postura de
    // origen los esqueletos salían de pie, con los brazos abiertos
    struct Jointed { NifModel nif; std::vector<int> bodies; };
    std::map<std::string, std::unique_ptr<Jointed>> jointed;
    auto posedModel = [&](const std::string& path, const std::vector<PlacedBone>& pose, uint32_t refId) -> int {
        auto [it, fresh] = jointed.try_emplace(path);
        if (fresh) {
            std::vector<uint8_t> file;
            auto j = std::make_unique<Jointed>();
            NifFx fx;
            if (data.read(path, file) && loadNif(file.data(), file.size(), j->nif, nullptr, true) && !j->nif.shapes.empty() &&
                !loadNifFx(file.data(), file.size(), j->nif, fx)) {  // con piezas que se mueven solas, como hasta ahora
                j->bodies = nifBodyNodes(file.data(), file.size(), j->nif);
                j->nif.looseMass = nifLooseMass(file.data(), file.size(), &j->nif.heaviest);
                if (!j->bodies.empty()) it->second = std::move(j);
            }
        }
        if (!it->second) return -1;
        NifModel nif = it->second->nif;
        if (!applyPlacedPose(nif, it->second->bodies, pose)) return -1;
        char tail[16];
        std::snprintf(tail, sizeof(tail), "#%08x", refId);
        out.diagnostics["con su postura guardada: " + path]++;
        return addModel(std::move(nif), path + tail);
    };

    for (size_t refIndex = 0; refIndex < refs.size(); ++refIndex) {
        const Record* ref = refs[refIndex];
        const RefPlace* place = places ? &(*places)[refIndex] : nullptr;
        bool isActor = ref->type == fourcc("ACHR") || ref->type == fourcc("ACRE");  // personaje o criatura
        if (!isPlacedType(ref->type)) continue;
        // Desactivada al empezar (o su padre). Los personajes se cargan ocultos, para que el Enable de un guion los
        // pueda mostrar; lo demás no se carga.
        const bool enabledNow = place ? place->enabled : initiallyEnabled(esm, *ref);
        if (!enabledNow) {
            if (!isActor) continue;
            out.diagnostics["actor desactivado al empezar (se carga oculto)"]++;
        }
        subs.clear();
        if (!(place && ref->dataSize == 0) && !esm.subRecords(*ref, subs, scratch)) continue;
        uint32_t baseId = 0;
        float pos[3] = {0, 0, 0}, rot[3] = {0, 0, 0}, scale = 1, radiusOverride = 0;
        bool hasXtel = false;
        uint32_t xtelRef = 0, emit = 0;
        float xtelPos[3] = {0, 0, 0}, xtelRot[3] = {0, 0, 0};
        std::vector<PlacedBone> pose;
        float wallHalf[3] = {0, 0, 0};
        uint32_t wall = 0, layer = kInvisibleWallLayer;
        for (const SubRecord& s : subs) {
            if (s.type == fourcc("NAME") && s.size >= 4) baseId = rd32(s.data);
            else if (s.type == fourcc("DATA") && s.size >= 24)
                for (int i = 0; i < 3; ++i) { pos[i] = rdf(s.data + i * 4); rot[i] = rdf(s.data + 12 + i * 4); }
            else if (s.type == fourcc("XSCL") && s.size >= 4) scale = rdf(s.data);
            else if (s.type == fourcc("XEMI") && s.size >= 4) emit = rd32(s.data);
            else if (s.type == fourcc("XRGD") && !isActor) {
                for (uint32_t at = 0; at + 28 <= s.size; at += 28) {
                    PlacedBone b;
                    b.depth = s.data[at];
                    for (int i = 0; i < 3; ++i) b.t[i] = rdf(s.data + at + 4 + i * 4), b.rot[i] = rdf(s.data + at + 16 + i * 4);
                    pose.push_back(b);
                }
            }
            else if (s.type == fourcc("XRDS") && s.size >= 4) radiusOverride = rdf(s.data);
            else if (s.type == fourcc("XPRM") && s.size >= 32) {
                for (int i = 0; i < 3; ++i) wallHalf[i] = rdf(s.data + i * 4);
                wall = rd32(s.data + 28);
            } else if (s.type == fourcc("XTRI") && s.size >= 4) layer = rd32(s.data);
            else if (s.type == fourcc("XTEL") && s.size >= 28) {
                hasXtel = true;
                xtelRef = rd32(s.data);
                for (int i = 0; i < 3; ++i) { xtelPos[i] = rdf(s.data + 4 + i * 4); xtelRot[i] = rdf(s.data + 16 + i * 4); }
            }
        }
        if (place) {
            baseId = place->base;
            std::memcpy(pos, place->pos, sizeof(pos));
            std::memcpy(rot, place->rot, sizeof(rot));
        }
        if (const Record* lb = esm.byFormId(baseId); enabledNow && lb && lb->type == fourcc("LIGH")) {
            PointLight L{};
            std::string dbg;
            if (readLight(esm, *lb, L, out.lightDebug.size() < 6 ? &dbg : nullptr)) {
                std::memcpy(L.pos, pos, sizeof(pos));
                if (radiusOverride > 0) L.radius = radiusOverride;
                L.baseId = baseId;
                if (L.radius > 0) out.lights.push_back(L);
                if (!dbg.empty()) out.lightDebug.push_back(esm.editorId(*lb) + ": " + dbg);
            }
        }
        if (isActor) {
            const Record* npc = esm.byFormId(baseId);
            bool creature = npc && npc->type == fourcc("CREA");
            if (!npc || (npc->type != fourcc("NPC_") && !creature)) continue;
            const char* kind = creature ? "criatura" : "personaje";
            NifModel nif;
            std::string key, why;
            float height = 1;
            ActorRig rig;
            LeveledScope scope(ref->formId);
            bool built = creature ? actors.buildCreature(*npc, nif, key, height, rig, &why)
                                  : actors.build(*npc, nif, key, height, rig, &why);
            if (!built) {
                out.diagnostics[std::string(kind) + " sin montar (" + why + "): " + esm.editorId(*npc)]++;
                continue;
            }
            int mi;
            auto it = modelIndex.find(key);
            if (it != modelIndex.end()) mi = it->second;
            else {
                modelIndex[key] = mi = addModel(std::move(nif), key);
                if (rig.anim) {
                    out.modelRig[size_t(mi)] = int(out.rigs.size());
                    out.rigs.push_back(rig);
                }
            }
            Placement p;
            p.model = mi;
            p.actor = true;
            p.anchored = rig.anchored;
            p.refId = ref->formId;
            p.baseId = baseId;
            p.animPhase = float(ref->formId % 997) * 0.37f;  // cada uno a su ritmo
            float r0[3] = {0, 0, rot[2]};  // de pie: solo el giro
            refMatrix(pos, r0, scale * height, p.m);
            p.disabled = p.hidden = !enabledNow;
            out.placements.push_back(p);
            ++out.actors;
            out.diagnostics[std::string(kind) + ": " + esm.editorId(*npc)]++;
            continue;
        }
        ++out.refsTotal;
        for (int i = 0; i < 3; ++i) sum[i] += pos[i];
        ++sumN;
        if (baseId == kCocMarkerHeading && !out.hasSpawn) {
            std::memcpy(out.spawn, pos, sizeof(pos));
            out.spawnYaw = rot[2];
            out.hasSpawn = true;
            continue;
        }
        if (baseId == kCollisionMarker) {
            // Las que son zonas para guiones, y no paredes, no paran a nadie
            if (wall < Placement::kWallBox || wall > Placement::kWallPlane || layer == kActorZoneLayer) continue;
            Placement p;
            const auto [it, fresh] = modelIndex.try_emplace("pared invisible", -1);
            if (fresh) it->second = addModel(NifModel{}, it->first);
            p.model = it->second;
            p.refId = ref->formId, p.baseId = baseId;
            p.wall = uint8_t(wall);
            std::memcpy(p.wallHalf, wallHalf, sizeof(wallHalf));
            refMatrix(pos, rot, scale, p.m);
            out.placements.push_back(p);
            continue;
        }
        if (place && isFestive(baseId)) {  // el cartel y la corona de Año Nuevo, que no son del juego
            const auto [it, fresh] = modelIndex.try_emplace("adorno " + std::to_string(baseId), -1);
            if (NifModel own; fresh && festiveModel(baseId, own)) it->second = addModel(std::move(own), it->first);
            if (it->second < 0) continue;
            Placement p;
            p.model = it->second, p.refId = ref->formId, p.baseId = baseId, p.ghost = place->ghost;
            refMatrix(pos, rot, place->scale, p.m);
            out.placements.push_back(p);
            continue;
        }
        const Record* base = esm.byFormId(baseId);
        if (!base) { ++out.refsWithoutModel; out.diagnostics["sin base (formID de otro plugin)"]++; continue; }
        int doorIdx = -1;
        // Activadores que son puertas (la del Refugio con forma de engranaje: en el juego la abre un script desde
        // la consola del supervisor). Aquí se abren como una puerta más si su modelo trae la animación "Open".
        bool actDoor = false;
        if (base->type == fourcc("ACTI")) {
            std::string m = modelPathOf(esm, *base, baseSubs, baseScratch);
            for (char& ch : m) ch = char(std::tolower(uint8_t(ch)));
            actDoor = m.find("door") != std::string::npos;
        }
        if (hasXtel || base->type == fourcc("DOOR") || actDoor) {
            Door d;
            d.teleport = hasXtel;
            d.inaccessible = base->type == fourcc("DOOR") && doorToNowhere(*ref);
            std::memcpy(d.pos, pos, sizeof(pos));
            d.refId = ref->formId;
            d.baseId = baseId;
            d.destRef = xtelRef;
            std::memcpy(d.destPos, xtelPos, sizeof(xtelPos));
            std::memcpy(d.destRot, xtelRot, sizeof(xtelRot));
            if (const Record* dr = hasXtel ? esm.byFormId(xtelRef) : nullptr) {
                if (const Record* dc = esm.cellOf(*dr)) {
                    d.destCell = esm.editorId(*dc);
                    d.destInterior = !esm.inWorldspace(*dr);
                }
                if (esm.inWorldspace(*dr)) {
                    d.destInterior = false;
                    d.destWorld = esm.worldOf(*dr);
                }
            }
            if (esm.subRecords(*base, baseSubs, baseScratch))
                for (const SubRecord& s : baseSubs)
                    if (s.type == fourcc("FULL") && s.size > 1)
                        d.name.assign(reinterpret_cast<const char*>(s.data), strnlen(reinterpret_cast<const char*>(s.data), s.size));
            if (hasXtel) adjustDoorExit(esm, baseId, xtelRef, d.destPos, d.destRot[2]);
            doorIdx = int(out.doors.size());
            out.doors.push_back(std::move(d));
        }
        std::string model = modelPathOf(esm, *base, baseSubs, baseScratch);
        if (model.empty()) {
            ++out.refsWithoutModel;
            out.diagnostics["sin MODL: base " + fourccStr(base->type)]++;
            continue;
        }
        std::string key = BsaArchive::normalize("meshes\\" + model);
        if (key.find("marker") != std::string::npos) { out.diagnostics["marcador omitido: " + key]++; continue; }

        int mi = -1;
        // Adornos y objetos sueltos (y los dos cadáveres del metro, que son activadores)
        if (!pose.empty() && (base->type == fourcc("MSTT") || base->type == fourcc("MISC") || key.find("\\clutter\\skeleton\\") != std::string::npos))
            mi = posedModel(key, pose, ref->formId);
        auto it = modelIndex.find(key);
        if (mi >= 0) {
        } else if (it != modelIndex.end()) {
            mi = it->second;
        } else {
            NifModel nif;
            std::string nerr;
            // Partículas, haces y piezas que se mueven solas. Un modelo puede no traer nada más que partículas
            auto hasFx = [&](NifModel& m) {
                auto fx = std::make_shared<NifFx>();
                if (loadNifFx(bytes.data(), bytes.size(), m, *fx)) m.fx = std::move(fx);
                return m.fx && !m.fx->systems.empty();
            };
            bool found = data.read(key, bytes);
            if (!found || !loadNif(bytes.data(), bytes.size(), nif, &nerr, true) || (nif.shapes.empty() && !hasFx(nif))) {
                modelIndex[key] = -1;
                ++out.modelsFailed;
                std::string why = !found ? "no está en los BSA" : !nerr.empty() ? nerr
                                : nif.skippedSkinned ? "solo mallas con esqueleto" : "sin formas";
                out.diagnostics["modelo fallido (" + why + "): " + key]++;
                continue;
            }
            // Un arma por el suelo o en un estante: sin las piezas que solo salen al recargar
            const bool weapon = key.rfind("meshes\\weapons\\", 0) == 0;
            if (weapon)
                nif.shapes.erase(std::remove_if(nif.shapes.begin(), nif.shapes.end(), [](const NifShape& sh) { return sh.startsHidden; }),
                                 nif.shapes.end());
            if (!weapon && !nif.fx) hasFx(nif);  // después de quitar piezas: los efectos van por índice de forma
            if (nif.shapes.empty() && !nif.fx) {
                modelIndex[key] = -1;
                continue;
            }
            if (nif.skippedSkinned) out.diagnostics["formas con esqueleto omitidas en " + key] += nif.skippedSkinned;
            nif.looseMass = nifLooseMass(bytes.data(), bytes.size(), &nif.heaviest);
            nifFooting(bytes.data(), bytes.size(), nif, barrierModel(key));
            separateLayers(nif);
            float front[3];
            const bool poster = posterFront(key, nif, front);
            mi = addModel(std::move(nif), key);
            modelIndex[key] = mi;
            if (poster) posters[mi] = {front[0], front[1], front[2]};
            if (!weapon) {
                // Puertas: sus animaciones de abrir y cerrar. Lo demás: las que pone PlayGroup, sea del tipo que sea. En Zeta los
                // guiones mueven también MSTT, STAT y LIGH (la compuerta del hangar, la vagoneta, la nave enemiga, el núcleo del
                // rayo), que se quedaban quietos. Sin secuencias, en el modelo solo se mira la cabecera
                auto seqs = std::make_shared<NifSequences>();
                if (loadNifSequences(bytes.data(), bytes.size(), *seqs) && !seqs->sequences.empty()) {
                    if (out.modelAnims.size() <= size_t(mi)) out.modelAnims.resize(size_t(mi) + 1);
                    out.modelAnims[size_t(mi)] = std::move(seqs);
                }
            }
        }
        if (actDoor && doorIdx >= 0 && mi >= 0 &&
            (size_t(mi) >= out.modelAnims.size() || !out.modelAnims[size_t(mi)] ||
             !(out.modelAnims[size_t(mi)]->mover("Open") || out.modelAnims[size_t(mi)]->mover("Close")))) {
            // Activador sin animación: no es una puerta
            out.doors.pop_back();
            doorIdx = -1;
        }
        if (mi < 0) continue;
        Placement p;
        p.model = mi;
        p.refId = ref->formId;
        p.baseId = baseId;
        if (place && place->scale > 0) scale = place->scale;
        p.ghost = place && place->ghost;
        refMatrix(pos, rot, scale, p.m);
        if (const auto it = posters.find(mi); it != posters.end())  // fuera de la pared (nif_layers.h)
            for (int k = 0; k < 3; ++k) p.m[12 + k] += kPosterLift / std::max(scale, 0.01f) * (p.m[k] * it->second[0] + p.m[4 + k] * it->second[1] + p.m[8 + k] * it->second[2]);
        if (const Record* er = emit ? esm.byFormId(emit) : nullptr) {
            PointLight L{};
            p.emits = true;
            if (er->type == fourcc("REGN")) p.emitRegion = emit;
            else if (er->type == fourcc("LIGH") && readLight(esm, *er, L, nullptr)) std::memcpy(p.emitColor, L.colorG, sizeof(p.emitColor));
            else p.emits = false;
        }
        if (doorIdx >= 0) out.doors[size_t(doorIdx)].placement = int(out.placements.size());
        // Lo que se rompe: dónde arde y, escondidos detrás, sus modelos rotos
        std::vector<int> wrecks;
        if (Destruction broken; readDestruction(baseSubs, broken)) {
            stageSpots(mi, key);
            for (size_t i = 0; i < broken.looks.size(); ++i) {
                int stage = 0;
                for (const DestroyStage& d : broken.stages) if (!stage && d.look == int(i) + 1) stage = d.number;
                wrecks.push_back(wreckModel(BsaArchive::normalize("meshes\\" + broken.looks[i]), stage));
            }
            if (std::count(wrecks.begin(), wrecks.end(), -1)) wrecks.clear();  // si falta alguno, se queda entero
        }
        p.looks = int(wrecks.size());
        p.look = place ? std::clamp(place->look, 0, p.looks) : 0;
        p.hidden = p.look > 0;
        out.placements.push_back(p);
        for (size_t i = 0; i < wrecks.size(); ++i) {
            Placement w = p;
            w.model = wrecks[i];
            w.looks = w.look = 0;
            w.hidden = p.look != int(i) + 1;
            out.placements.push_back(w);
        }
    }
    if (!out.hasSpawn && sumN) {
        for (int i = 0; i < 3; ++i) out.spawn[i] = sum[i] / float(sumN);
    }

    // Esfera envolvente de cada modelo (espacio del modelo)
    std::vector<std::array<float, 4>> bounds(out.models.size());
    std::vector<float> reach(out.models.size(), 0.0f);  // hasta dónde lo llevan sus secuencias
    for (size_t mi = 0; mi < out.models.size(); ++mi) {
        float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
        for (const NifShape& s : out.models[mi].shapes)
            for (size_t i = 0; i + 2 < s.positions.size(); i += 3)
                for (int k = 0; k < 3; ++k) {
                    lo[k] = std::min(lo[k], s.positions[i + k]);
                    hi[k] = std::max(hi[k], s.positions[i + k]);
                }
        float c[3], r2 = 0;
        const bool moves = out.models[mi].fx && out.models[mi].fx->bones.empty();  // en las criaturas, solo la llama
        if (moves) fxBounds(out.models[mi], *out.models[mi].fx, lo, hi);
        for (int k = 0; k < 3; ++k) c[k] = (lo[k] + hi[k]) * 0.5f;
        if (moves)  // con partículas o piezas sueltas: la esfera de la caja
            for (int k = 0; k < 3; ++k) r2 += (hi[k] - c[k]) * (hi[k] - c[k]);
        for (const NifShape& s : out.models[mi].shapes)
            for (size_t i = 0; i + 2 < s.positions.size(); i += 3) {
                float d0 = s.positions[i] - c[0], d1 = s.positions[i + 1] - c[1], d2 = s.positions[i + 2] - c[2];
                r2 = std::max(r2, d0 * d0 + d1 * d1 + d2 * d2);
            }
        auto thrown = thrownTo.find(int(mi));
        if (r2 > 150.0f * 150.0f) {
            std::shared_ptr<const std::vector<std::array<float, 3>>> skin;
            for (Door& d : out.doors)
                if (d.placement >= 0 && out.placements[size_t(d.placement)].model == int(mi)) d.shape = skin ? skin : (skin = doorSkin(out.models[mi]));
        }
        bounds[mi] = {c[0], c[1], c[2], std::max(std::sqrt(r2), thrown == thrownTo.end() ? 0.0f : thrown->second)};
        if (mi < out.modelAnims.size() && out.modelAnims[mi]) reach[mi] = sequenceReach(out.models[mi], *out.modelAnims[mi], c);
    }
    // A cada objeto, las luces que más le afectan (como hace el juego, que limita las luces por objeto)
    for (Placement& p : out.placements) {
        const auto& b = bounds[size_t(p.model)];
        for (int r = 0; r < 3; ++r) p.center[r] = p.m[r] * b[0] + p.m[4 + r] * b[1] + p.m[8 + r] * b[2] + p.m[12 + r];
        float sc = std::sqrt(p.m[0] * p.m[0] + p.m[1] * p.m[1] + p.m[2] * p.m[2]);
        p.radius = b[3] * sc;
        relight(out, p);  // con el tamaño que tiene parado
        // Con esta esfera se mira si está a la vista: lo que se mueve lejos (la compuerta del hangar) dejaba de pintarse
        p.radius = std::max(p.radius, reach[size_t(p.model)] * sc);
    }
}

bool lightOf(const EsmFile& esm, uint32_t ligh, PointLight& out) {
    out = {};
    const Record* r = ligh ? esm.byFormId(ligh) : nullptr;
    out.baseId = ligh;
    return r && r->type == fourcc("LIGH") && readLight(esm, *r, out, nullptr);
}

const WaterKind& waterKind(const EsmFile& esm, uint32_t watr) {
    watr = waterNow(watr);
    static std::mutex mu;
    static std::map<std::pair<const EsmFile*, uint32_t>, WaterKind> cache;
    std::lock_guard<std::mutex> lk(mu);
    auto [it, fresh] = cache.try_emplace({&esm, watr});
    WaterKind& k = it->second;
    if (!fresh) return k;
    k.form = watr;
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    const Record* r = esm.byFormId(watr);
    if (!r || r->type != fourcc("WATR") || !esm.subRecords(*r, subs, scratch)) return k;
    for (const SubRecord& s : subs) {
        if (s.type == fourcc("FNAM") && s.size >= 1) k.damages = (s.data[0] & 0x01) != 0;
        else if (s.type == fourcc("XNAM") && s.size >= 4) k.drinkSpell = rd32(s.data);
    }
    // Efectos del hechizo de beber: EFID (el efecto) y EFIT (magnitud, el primer uint32)
    const Record* sp = k.drinkSpell ? esm.byFormId(k.drinkSpell) : nullptr;
    if (!sp || !esm.subRecords(*sp, subs, scratch)) return k;
    std::string effect;
    for (const SubRecord& s : subs) {
        if (s.type == fourcc("EFID") && s.size >= 4) {
            const Record* m = esm.byFormId(rd32(s.data));
            effect = m ? esm.editorId(*m) : "";
        } else if (s.type == fourcc("EFIT") && s.size >= 4) {
            float mag = float(rd32(s.data));
            if (effect == "DamageRadiationLevel") k.drinkRads += mag;
            else if (effect == "RestoreHealth") k.drinkHealth += mag;
        }
    }
    return k;
}

bool findLanding(const CollisionWorld& cw, float pos[3], const float forward[2]) {
    float z;
    if (cw.groundHeight(pos[0], pos[1], pos[2] + 64, pos[2] - 512, z)) return false;
    constexpr float kStep = 32, kMax = 768;
    float best = 1e30f, at[3] = {0, 0, 0};
    // Primero solo hacia adelante (detrás suele estar la verja por la que se ha entrado); si no, a cualquier lado
    for (int pass = 0; pass < 2 && best >= 1e30f; ++pass)
        for (float r = kStep; r <= kMax && best >= 1e30f; r += kStep) {
            int n = int(6.2831853f * r / kStep);
            for (int k = 0; k < n; ++k) {
                float a = 6.2831853f * float(k) / float(n), dx = std::cos(a) * r, dy = std::sin(a) * r;
                float c = (dx * forward[0] + dy * forward[1]) / r;
                if (pass == 0 && c < 0.5f) continue;
                if (!cw.groundHeight(pos[0] + dx, pos[1] + dy, pos[2] + 64, pos[2] - 256, z)) continue;
                float score = -c;  // en el mismo anillo, lo más de frente
                if (score < best) best = score, at[0] = pos[0] + dx, at[1] = pos[1] + dy, at[2] = z;
            }
        }
    if (best >= 1e30f) return false;
    // Un poco más adentro del borde, para no quedarse con medio cuerpo en el hueco
    float dx = at[0] - pos[0], dy = at[1] - pos[1], d = std::sqrt(dx * dx + dy * dy);
    if (d > 0 && cw.groundHeight(at[0] + dx / d * 24, at[1] + dy / d * 24, at[2] + 64, at[2] - 64, z))
        at[0] += dx / d * 24, at[1] += dy / d * 24, at[2] = z;
    std::memcpy(pos, at, sizeof(at));
    return true;
}

}  // namespace f3
