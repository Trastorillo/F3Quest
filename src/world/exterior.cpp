#include "exterior.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <map>
#include <functional>
#include <memory>
#include <tuple>
#include <set>
#include <mutex>

#include "data/bsa.h"
#include "world/halo.h"
#include "world/roofs.h"
#include "world/settle.h"
#include "world/spot.h"

namespace f3 {
namespace {

float rdf(const uint8_t* p) {
    float f;
    std::memcpy(&f, p, 4);
    return f;
}
uint32_t rd32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | (uint32_t(p[3]) << 24); }
uint16_t rd16(const uint8_t* p) { return uint16_t(p[0] | (p[1] << 8)); }

void setErr(std::string* e, const std::string& msg) {
    if (e) *e = msg;
}

std::string texturePath(const char* p, size_t n) {
    std::string s(p, strnlen(p, n));
    if (s.empty()) return s;
    s = BsaArchive::normalize(s);
    if (s.rfind("textures\\", 0) != 0) s = "textures\\" + s;
    return s;
}

bool isRef(uint32_t type) { return isPlacedType(type); }

}  // namespace

// ---------------------------------------------------------------- Worldspace

bool Worldspace::open(const EsmFile& esm, const std::string& name, std::string* error) {
    const Record* w = esm.byEditorId(name);
    if (!w || w->type != fourcc("WRLD")) {
        char* end = nullptr;
        unsigned long id = std::strtoul(name.c_str(), &end, 16);
        if (end && *end == 0 && !name.empty()) w = esm.byFormId(uint32_t(id));
    }
    if (!w || w->type != fourcc("WRLD")) { setErr(error, "no hay un espacio de mundo llamado " + name); return false; }
    return open(esm, w->formId, error);
}

bool Worldspace::open(const EsmFile& esm, uint32_t worldId, std::string* error) { return open(esm, worldId, error, 0); }

bool Worldspace::open(const EsmFile& esm, uint32_t worldId, std::string* error, int depth) {
    *this = Worldspace();
    const Record* w = esm.byFormId(worldId);
    if (!w || w->type != fourcc("WRLD")) { setErr(error, "el formID no es un WRLD"); return false; }
    formId_ = worldId;
    editorId_ = esm.editorId(*w);
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    uint32_t parent = 0;
    uint16_t parentUse = 0;  // PNAM: qué se toma del mundo padre (0x01 = el terreno)
    bool ownDefaults = false;
    if (esm.subRecords(*w, subs, scratch))
        for (const SubRecord& s : subs)
            if (s.type == fourcc("WNAM") && s.size >= 4) {
                parent = rd32(s.data);
            } else if (s.type == fourcc("PNAM") && s.size >= 1) {
                parentUse = s.size >= 2 ? rd16(s.data) : s.data[0];
            } else if (s.type == fourcc("DNAM") && s.size >= 8) {
                ownDefaults = true;
                defaultLand_ = rdf(s.data);
                defaultWater_ = rdf(s.data + 4);
            } else if (s.type == fourcc("NAM2") && s.size >= 4) {
                defaultWaterType_ = rd32(s.data);
            } else if (s.type == fourcc("NAM3") && s.size >= 4) {
                farWaterType_ = rd32(s.data);
            }

    // Terreno del mundo padre (Megatón, Oasis, Paradise Falls...): el pueblo está puesto sobre el terreno del Yermo. Los
    // LAND propios que queden en estos mundos son restos que no casan entre sí, y a muchas celdas les falta.
    Worldspace landWorld;
    if (parent && (parentUse & 0x01) && depth < 4 && landWorld.open(esm, parent, nullptr, depth + 1)) {
        landParent_ = parent;
        if (!ownDefaults) {
            defaultLand_ = landWorld.defaultLand_;
            defaultWater_ = landWorld.defaultWater_;
        }
    }

    // Por cada GRUP: si cuelga de este mundo y de qué celda (el GRUP de hijos lleva el formID de la celda).
    // Los padres van antes que los hijos en groups(), así que basta una pasada.
    const auto& groups = esm.groups();
    std::vector<uint8_t> inWorld(groups.size(), 0);
    std::vector<uint32_t> cellLabel(groups.size(), 0);
    for (size_t g = 0; g < groups.size(); ++g) {
        const Group& G = groups[g];
        bool mine = G.type == kGroupWorldChildren && G.label == worldId;
        inWorld[g] = mine || (G.parent >= 0 && inWorld[size_t(G.parent)]);
        bool cellGroup = G.type == kGroupCellChildren || G.type == kGroupCellPersistent ||
                         G.type == kGroupCellTemporary || G.type == kGroupCellVisibleDistant;
        cellLabel[g] = cellGroup ? G.label : G.parent >= 0 ? cellLabel[size_t(G.parent)] : 0;
    }

    std::unordered_map<uint32_t, uint64_t> cellKey;  // formID de la celda -> (x, y)
    uint32_t persistentCell = 0;                       // celda sin coordenadas que guarda los persistentes
    bool first = true;
    for (const Record& r : esm.records()) {
        if (r.parentGroup < 0 || !inWorld[size_t(r.parentGroup)]) continue;
        if (r.type == fourcc("CELL")) {
            if (!esm.subRecords(r, subs, scratch)) continue;
            bool hasXclc = false;
            int x = 0, y = 0;
            uint8_t flags = 0;
            float water = defaultWater_;
            bool waterSet = false;
            uint32_t waterType = defaultWaterType_;
            for (const SubRecord& s : subs) {
                if (s.type == fourcc("XCLC") && s.size >= 8) {
                    x = int32_t(rd32(s.data));
                    y = int32_t(rd32(s.data + 4));
                    hasXclc = true;
                } else if (s.type == fourcc("DATA") && s.size >= 1) {
                    flags = s.data[0];
                } else if (s.type == fourcc("XCLW") && s.size >= 4) {
                    water = rdf(s.data);
                    waterSet = true;
                } else if (s.type == fourcc("XCWT") && s.size >= 4) {
                    waterType = rd32(s.data);
                }
            }
            // La celda persistente cuelga directamente del GRUP del mundo, sin bloques
            const Group& pg = groups[size_t(r.parentGroup)];
            if (!hasXclc || pg.type == kGroupWorldChildren) {
                if (!persistentCell) persistentCell = r.formId;
                continue;
            }
            uint64_t k = key(x, y);
            CellInfo& ci = cells_[k];
            ci.cell = &r;
            // XCLW = FLT_MAX (o sin XCLW): la celda usa la altura del agua del mundo
            if (!waterSet || !(water < 1e30f)) water = defaultWater_;
            ci.hasWater = (flags & 0x02) != 0 && water < 1e30f;
            ci.waterHeight = water;
            ci.waterType = waterType;
            cellKey[r.formId] = k;
            if (first) { minX_ = maxX_ = x; minY_ = maxY_ = y; first = false; }
            minX_ = std::min(minX_, x); maxX_ = std::max(maxX_, x);
            minY_ = std::min(minY_, y); maxY_ = std::max(maxY_, y);
            continue;
        }
        uint32_t cl = cellLabel[size_t(r.parentGroup)];
        if (!cl) continue;
        if (cl == persistentCell) {
            if (!isRef(r.type) || !esm.subRecords(r, subs, scratch)) continue;
            for (const SubRecord& s : subs)
                if (s.type == fourcc("DATA") && s.size >= 12) {
                    int x = cellCoord(rdf(s.data)), y = cellCoord(rdf(s.data + 4));
                    cells_[key(x, y)].refs.push_back(&r);  // la celda puede no tener CELL propio
                    ++persistent_;
                    break;
                }
            continue;
        }
        auto it = cellKey.find(cl);
        if (it == cellKey.end()) continue;
        if (r.type == fourcc("LAND")) cells_[it->second].land = &r;
        else if (r.type == fourcc("NAVM")) cells_[it->second].walked = true;
        else if (isRef(r.type)) cells_[it->second].refs.push_back(&r);
    }
    if (!depth) {
        border_.load(esm, worldId);
        int box[4] = {1 << 20, 1 << 20, -(1 << 20), -(1 << 20)};
        for (const auto& [k, ci] : cells_)
            if (ci.walked) {
                const int x = int32_t(k >> 32), y = int32_t(k);
                box[0] = std::min(box[0], x), box[1] = std::min(box[1], y), box[2] = std::max(box[2], x), box[3] = std::max(box[3], y);
            }
        if (box[2] >= box[0]) air_.box(float(box[0]) * kExteriorCellSize, float(box[1]) * kExteriorCellSize, float(box[2] + 1) * kExteriorCellSize, float(box[3] + 1) * kExteriorCellSize);
    }
    for (const Record& r : esm.own())  // lo que pone F3Quest (data/own_records.h)
        if (r.parentGroup >= 0 && inWorld[size_t(r.parentGroup)])
            if (auto it = cellKey.find(cellLabel[size_t(r.parentGroup)]); it != cellKey.end() && isRef(r.type)) cells_[it->second].refs.push_back(&r);
    if (cells_.empty()) { setErr(error, "el espacio de mundo " + editorId_ + " no tiene celdas"); return false; }
    if (landParent_) {
        for (auto& [k, ci] : cells_) ci.land = nullptr;
        auto take = [&](const std::unordered_map<uint64_t, CellInfo>& from) {
            for (const auto& [k, pc] : from) {
                if (!pc.land) continue;
                auto it = cells_.find(k);
                CellInfo& ci = it != cells_.end() ? it->second : parentLand_[k];
                ci.land = pc.land;
                ci.parentLand = true;
            }
        };
        take(landWorld.cells_);
        take(landWorld.parentLand_);
    }
    return true;
}

bool Worldspace::landing(float x, float y) const {
    const CellInfo* c = cell(cellCoord(x), cellCoord(y));
    return c && c->walked && airBorder().inside(x, y);
}

const Worldspace::CellInfo* Worldspace::cell(int x, int y) const {
    auto it = cells_.find(key(x, y));
    if (it != cells_.end()) return &it->second;
    it = parentLand_.find(key(x, y));
    return it == parentLand_.end() ? nullptr : &it->second;
}

// ---------------------------------------------------------------- texturas del suelo

LandTextures::LandTextures(const EsmFile& esm, const GameData& data) : esm_(esm), data_(data) {}

const std::string& LandTextures::path(uint32_t ltexId) {
    auto it = cache_.find(ltexId);
    if (it != cache_.end()) return it->second;
    std::string& out = cache_[ltexId];
    const Record* lt = esm_.byFormId(ltexId);
    if (!lt || lt->type != fourcc("LTEX")) return out;
    std::vector<SubRecord> subs, tsubs;
    std::vector<uint8_t> scratch, tscratch;
    if (!esm_.subRecords(*lt, subs, scratch)) return out;
    for (const SubRecord& s : subs) {
        if (s.type == fourcc("TNAM") && s.size >= 4) {  // Fallout 3: conjunto de texturas (TXST)
            const Record* ts = esm_.byFormId(rd32(s.data));
            if (ts && ts->type == fourcc("TXST") && esm_.subRecords(*ts, tsubs, tscratch))
                for (const SubRecord& t : tsubs)
                    if (t.type == fourcc("TX00") && t.size > 1) out = texturePath(reinterpret_cast<const char*>(t.data), t.size);
        } else if (s.type == fourcc("ICON") && s.size > 1 && out.empty()) {  // estilo Oblivion
            out = texturePath(("landscape\\" + std::string(reinterpret_cast<const char*>(s.data), strnlen(reinterpret_cast<const char*>(s.data), s.size))).c_str(), 512);
        }
    }
    return out;
}

const std::string& LandTextures::defaultPath() {
    if (!defaultResolved_) {
        defaultResolved_ = true;
        // El juego usa una textura fija para el terreno sin pintar. Se prueban las conocidas.
        for (const char* c : {"textures\\landscape\\dirtwasteland01.dds", "textures\\landscape\\dirt02.dds",
                              "textures\\landscape\\terrainhddirt01.dds", "textures\\landscape\\default.dds"})
            if (data_.exists(c)) { default_ = c; break; }
        if (default_.empty()) {
            std::vector<std::string> all = data_.list("textures\\landscape\\", ".dds");
            for (const std::string& p : all)
                if (p.find("\\lod\\") == std::string::npos && p.find("dirt") != std::string::npos &&
                    p.size() > 4 && p.compare(p.size() - 6, 6, "_n.dds") != 0) { default_ = p; break; }
        }
    }
    return default_;
}

// ---------------------------------------------------------------- terreno

float TerrainChunk::heightAt(float wx, float wy) const {
    float fx = (wx - originX()) / kLandSpacing, fy = (wy - originY()) / kLandSpacing;
    fx = std::min(std::max(fx, 0.0f), float(kLandSide - 1) - 1e-4f);
    fy = std::min(std::max(fy, 0.0f), float(kLandSide - 1) - 1e-4f);
    int c = int(fx), r = int(fy);
    float tx = fx - float(c), ty = fy - float(r);
    float h00 = heights[r * kLandSide + c], h10 = heights[r * kLandSide + c + 1];
    float h01 = heights[(r + 1) * kLandSide + c], h11 = heights[(r + 1) * kLandSide + c + 1];
    if (landSplitsOther(r, c)) {
        if (tx + ty <= 1) return h00 + tx * (h10 - h00) + ty * (h01 - h00);
        return h11 + (1 - tx) * (h01 - h11) + (1 - ty) * (h10 - h11);
    }
    if (tx >= ty) return h00 + tx * (h10 - h00) + ty * (h11 - h10);
    return h00 + ty * (h01 - h00) + tx * (h11 - h01);
}

bool buildTerrain(const EsmFile& esm, const Worldspace& ws, int x, int y, LandTextures& tex, TerrainChunk& out,
                  std::string* error) {
    out = TerrainChunk();
    out.x = x;
    out.y = y;
    const Worldspace::CellInfo* ci = ws.cell(x, y);
    if (!ci || !ci->land) { setErr(error, "la celda no tiene terreno"); return false; }
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (!esm.subRecords(*ci->land, subs, scratch)) { setErr(error, "LAND ilegible"); return false; }

    bool hasHeights = false, hasNormals = false;
    std::memset(out.colors, 255, sizeof(out.colors));
    struct Layer {
        int layer;
        uint32_t ltex;
        std::vector<uint8_t> alpha;
        float total = 0;
    };
    uint32_t base[4] = {0, 0, 0, 0};
    std::vector<Layer> layers[4];
    int curQuad = -1;
    size_t curLayer = 0;
    for (const SubRecord& s : subs) {
        if (s.type == fourcc("VHGT") && s.size >= 4 + kLandSide * kLandSide) {
            // Alturas en pasos de 8 unidades: la primera columna acumula hacia el norte; cada fila, hacia el este
            const int8_t* d = reinterpret_cast<const int8_t*>(s.data + 4);
            float rowStart = rdf(s.data);
            for (int r = 0; r < kLandSide; ++r) {
                rowStart += float(d[r * kLandSide]);
                float h = rowStart;
                out.heights[r * kLandSide] = h * 8.0f;
                for (int c = 1; c < kLandSide; ++c) {
                    h += float(d[r * kLandSide + c]);
                    out.heights[r * kLandSide + c] = h * 8.0f;
                }
            }
            hasHeights = true;
        } else if (s.type == fourcc("VNML") && s.size >= kLandSide * kLandSide * 3) {
            for (int i = 0; i < kLandSide * kLandSide; ++i) {
                float n[3];
                for (int k = 0; k < 3; ++k) n[k] = float(int8_t(s.data[i * 3 + k]));
                float len = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
                if (len < 1e-3f) { n[0] = n[1] = 0; n[2] = 1; len = 1; }
                for (int k = 0; k < 3; ++k) out.normals[i * 3 + k] = n[k] / len;
            }
            hasNormals = true;
        } else if (s.type == fourcc("VCLR") && s.size >= kLandSide * kLandSide * 3) {
            std::memcpy(out.colors, s.data, sizeof(out.colors));
        } else if (s.type == fourcc("BTXT") && s.size >= 5) {
            uint8_t q = s.data[4];
            if (q < 4) base[q] = rd32(s.data);
            curQuad = -1;
        } else if (s.type == fourcc("ATXT") && s.size >= 8) {
            uint8_t q = s.data[4];
            curQuad = q < 4 ? q : -1;
            if (curQuad >= 0) {
                layers[curQuad].push_back({int(rd16(s.data + 6)), rd32(s.data), std::vector<uint8_t>(kQuadSide * kQuadSide, 0)});
                curLayer = layers[curQuad].size() - 1;
            }
        } else if (s.type == fourcc("VTXT") && curQuad >= 0) {
            Layer& L = layers[curQuad][curLayer];
            for (uint32_t o = 0; o + 8 <= s.size; o += 8) {
                uint16_t pos = rd16(s.data + o);
                float op = rdf(s.data + o + 4);
                if (pos >= kQuadSide * kQuadSide) continue;
                op = std::min(std::max(op, 0.0f), 1.0f);
                L.alpha[pos] = uint8_t(std::lround(op * 255.0f));
                L.total += op;
            }
        }
    }
    if (!hasHeights) { setErr(error, "LAND sin alturas (VHGT)"); return false; }
    if (!hasNormals) {
        // Normales a partir de las alturas
        for (int r = 0; r < kLandSide; ++r)
            for (int c = 0; c < kLandSide; ++c) {
                auto h = [&](int rr, int cc) {
                    rr = std::min(std::max(rr, 0), kLandSide - 1);
                    cc = std::min(std::max(cc, 0), kLandSide - 1);
                    return out.heights[rr * kLandSide + cc];
                };
                float dx = (h(r, c + 1) - h(r, c - 1)), dy = (h(r + 1, c) - h(r - 1, c));
                float n[3] = {-dx, -dy, 2 * kLandSpacing};
                float len = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
                for (int k = 0; k < 3; ++k) out.normals[(r * kLandSide + c) * 3 + k] = n[k] / len;
            }
    }
    out.minZ = *std::min_element(out.heights, out.heights + kLandSide * kLandSide);
    out.maxZ = *std::max_element(out.heights, out.heights + kLandSide * kLandSide);

    auto texIndex = [&](const std::string& p) -> int {
        if (p.empty()) return -1;
        for (size_t i = 0; i < out.textures.size(); ++i)
            if (out.textures[i] == p) return int(i);
        out.textures.push_back(p);
        return int(out.textures.size() - 1);
    };
    for (int q = 0; q < 4; ++q) {
        TerrainQuadrant& Q = out.quad[q];
        const std::string& bp = base[q] ? tex.path(base[q]) : std::string();
        Q.baseTexture = texIndex(bp.empty() ? tex.defaultPath() : bp);
        std::vector<Layer>& ls = layers[q];
        ls.erase(std::remove_if(ls.begin(), ls.end(), [&](const Layer& L) { return L.total <= 0 || tex.path(L.ltex).empty(); }),
                 ls.end());
        // Si hay más capas de las que caben, se quitan las que menos se ven
        while (int(ls.size()) > kMaxLandLayers) {
            auto weakest = std::min_element(ls.begin(), ls.end(), [](const Layer& a, const Layer& b) { return a.total < b.total; });
            ls.erase(weakest);
            ++Q.droppedLayers;
        }
        std::stable_sort(ls.begin(), ls.end(), [](const Layer& a, const Layer& b) { return a.layer < b.layer; });
        Q.layerCount = int(ls.size());
        for (int i = 0; i < Q.layerCount; ++i) {
            Q.layerTexture[i] = texIndex(tex.path(ls[size_t(i)].ltex));
            Q.alpha[i] = std::move(ls[size_t(i)].alpha);
        }
    }
    out.valid = true;
    return true;
}

NifModel terrainModel(const TerrainChunk& t) {
    NifModel m;
    // UV continuas entre celdas: se parte del resto de la posición del origen
    float u0 = std::fmod(t.originX() / kLandTextureTile, 1.0f), v0 = std::fmod(t.originY() / kLandTextureTile, 1.0f);
    for (int q = 0; q < 4; ++q) {
        NifShape s;
        int c0 = (q & 1) ? kQuadSide - 1 : 0, r0 = (q & 2) ? kQuadSide - 1 : 0;
        for (int r = 0; r < kQuadSide; ++r)
            for (int c = 0; c < kQuadSide; ++c) {
                int i = (r0 + r) * kLandSide + (c0 + c);
                float lx = float(c0 + c) * kLandSpacing, ly = float(r0 + r) * kLandSpacing;
                s.positions.insert(s.positions.end(), {lx, ly, t.heights[i]});
                s.normals.insert(s.normals.end(), {t.normals[i * 3], t.normals[i * 3 + 1], t.normals[i * 3 + 2]});
                s.uvs.insert(s.uvs.end(), {u0 + lx / kLandTextureTile, -(v0 + ly / kLandTextureTile)});
                s.colors.insert(s.colors.end(), {t.colors[i * 3], t.colors[i * 3 + 1], t.colors[i * 3 + 2], 255});
            }
        for (int r = 0; r + 1 < kQuadSide; ++r)
            for (int c = 0; c + 1 < kQuadSide; ++c) {
                const uint16_t v00 = uint16_t(r * kQuadSide + c), v01 = uint16_t(v00 + kQuadSide);
                const uint16_t corner[4] = {v00, uint16_t(v00 + 1), v01, uint16_t(v01 + 1)};
                for (int k = 0; k < 6; ++k) s.indices.push_back(corner[landCorners(r, c)[k]]);
            }
        const TerrainQuadrant& Q = t.quad[q];
        if (Q.baseTexture >= 0) s.diffuse = t.textures[size_t(Q.baseTexture)];
        s.propertyTypes = "terreno";
        m.shapes.push_back(std::move(s));
    }
    return m;
}

// ---------------------------------------------------------------- celdas exteriores

void buildCover(ExteriorCell& c) {
    constexpr float kMinArea = 1000;  // unidades²: fuera hay sitio, y lo menudo gasta triángulos sin tapar nada
    // El LOD lleva huecos donde ya está lo de cerca: de él, solo las cajas
    if (c.kind != ExteriorKind::Terrain) c.cover.build(c.scene, kMinArea, c.kind == ExteriorKind::Objects);
    if (c.terrainPlacement >= 0 && !c.cover.models.empty()) c.cover.models[size_t(c.scene.placements[size_t(c.terrainPlacement)].model)].tris.clear();
    if (c.hasLand) c.cover.addLand(c.terrain);
}

void exteriorDaylight(CellScene& scene) {
    // Mediodía con el cielo neblinoso del Yermo (color lineal)
    const float amb[3] = {0.30f, 0.30f, 0.32f};
    const float sun[3] = {0.95f, 0.88f, 0.75f};
    const float dir[3] = {0.35f, 0.45f, 0.82f};
    const float fog[3] = {0.42f, 0.45f, 0.46f};
    float len = std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
    for (int k = 0; k < 3; ++k) {
        scene.ambient[k] = amb[k];
        scene.directional[k] = sun[k];
        scene.directionalDir[k] = dir[k] / len;
        scene.fogColor[k] = fog[k];
    }
    // La niebla empieza pasadas las celdas con detalle y se cierra al final del LOD (~2,3 km)
    scene.fogNear = 12000;
    scene.fogFar = 160000;
    scene.hasCellLighting = true;
    syncLightingGamma(scene);
}

// Los papeles del suelo, posados (world/settle.h). Los del borde pueden estar sobre una acera de la celda de al lado
static void settleLitter(const EsmFile& esm, const GameData& data, const Worldspace& ws, LandTextures& tex, ExteriorCell& c) {
    std::map<std::pair<int, int>, TerrainChunk> near;
    const auto land = [&](float x, float y, float& z) {
        const int cx = cellCoord(x), cy = cellCoord(y);
        const TerrainChunk* t = &c.terrain;
        if (cx != c.x || cy != c.y) {
            auto it = near.find({cx, cy});
            if (it == near.end()) {
                it = near.emplace(std::make_pair(cx, cy), TerrainChunk()).first;
                buildTerrain(esm, ws, cx, cy, tex, it->second);
            }
            t = &it->second;
        }
        if (!t->valid) return false;
        z = t->heightAt(x, y);
        return true;
    };
    const auto around = [&](const float box[4]) {
        // Solo lo que puede hacer de suelo ahí: fijo y a menos de media celda (las piezas de carretera más largas)
        constexpr float kFar = kExteriorCellSize / 2;
        std::vector<const Record*> refs;
        std::vector<SubRecord> subs;
        std::vector<uint8_t> scratch;
        for (int dy = -1; dy <= 1; ++dy)
            for (int dx = -1; dx <= 1; ++dx) {
                const Worldspace::CellInfo* n = dx || dy ? ws.cell(c.x + dx, c.y + dy) : nullptr;
                if (!n) continue;
                for (const Record* r : n->refs) {
                    if (r->type != fourcc("REFR") || !esm.subRecords(*r, subs, scratch)) continue;
                    const Record* base = nullptr;
                    bool close = false;
                    for (const SubRecord& s : subs)
                        if (s.type == fourcc("NAME") && s.size >= 4) base = esm.byFormId(rd32(s.data));
                        else if (s.type == fourcc("DATA") && s.size >= 24)
                            close = rdf(s.data) > box[0] - kFar && rdf(s.data) < box[2] + kFar && rdf(s.data + 4) > box[1] - kFar && rdf(s.data + 4) < box[3] + kFar;
                    if (close && base && base->type == fourcc("STAT")) refs.push_back(r);
                }
            }
        if (refs.empty()) return std::unique_ptr<CellScene>();
        auto sc = std::make_unique<CellScene>();
        addReferences(esm, data, refs, *sc);
        return sc;
    };
    settleDecals(c.scene, land, around);
}

bool buildExteriorCell(const EsmFile& esm, const GameData& data, const Worldspace& ws, LandTextures& tex, int x, int y,
                       bool objects, ExteriorCell& out, std::string* error) {
    out = ExteriorCell();
    out.x = x;
    out.y = y;
    out.objects = objects;
    out.kind = objects ? ExteriorKind::Objects : ExteriorKind::Terrain;
    const Worldspace::CellInfo* ci = ws.cell(x, y);
    if (!ci) { setErr(error, "no hay celda en " + std::to_string(x) + "," + std::to_string(y)); return false; }
    std::string terr;
    out.hasLand = ci->land && buildTerrain(esm, ws, x, y, tex, out.terrain, &terr);
    out.hasWater = ci->hasWater;
    out.waterHeight = ci->waterHeight;
    // La misma agua en la escena, para las colisiones (nadar): solo dentro de la celda
    out.scene.hasWater = ci->hasWater;
    out.scene.waterHeight = ci->waterHeight;
    out.scene.waterType = ci->waterType;
    out.scene.waterArea[0] = float(x) * kExteriorCellSize;
    out.scene.waterArea[1] = float(y) * kExteriorCellSize;
    out.scene.waterArea[2] = float(x + 1) * kExteriorCellSize;
    out.scene.waterArea[3] = float(y + 1) * kExteriorCellSize;
    if (!objects) {
        if (!out.hasLand) { setErr(error, terr.empty() ? "sin terreno" : terr); return false; }
        buildWater(esm, out);
        buildTops(out);
        return true;
    }
    CellScene& sc = out.scene;
    sc.cellEditorId = ws.editorId() + " " + std::to_string(x) + "," + std::to_string(y);
    if (ci->cell) {
        std::string e = esm.editorId(*ci->cell);
        if (!e.empty()) sc.cellEditorId += " (" + e + ")";
    }
    addReferences(esm, data, ci->refs, sc);
    paintWallsInside(sc, ws.editorId());
    settleLitter(esm, data, ws, tex, out);
    exteriorDaylight(sc);
    sc.spawn[0] = float(x) * kExteriorCellSize + kExteriorCellSize / 2;
    sc.spawn[1] = float(y) * kExteriorCellSize + kExteriorCellSize / 2;
    sc.spawn[2] = out.hasLand ? out.terrain.heightAt(sc.spawn[0], sc.spawn[1]) : 0;
    sc.hasSpawn = true;
    if (out.hasLand) {
        NifModel m = terrainModel(out.terrain);
        std::vector<int> st;
        for (const NifShape& s : m.shapes) {
            int ti = -1;
            if (!s.diffuse.empty()) {
                auto it = std::find(sc.textures.begin(), sc.textures.end(), s.diffuse);
                ti = int(it - sc.textures.begin());
                if (it == sc.textures.end()) sc.textures.push_back(s.diffuse);
            }
            st.push_back(ti);
        }
        int mi = int(sc.models.size());
        sc.models.push_back(std::move(m));
        sc.modelKeys.push_back("terreno " + std::to_string(x) + "," + std::to_string(y));
        sc.shapeTexture.push_back(std::move(st));
        sc.modelRig.push_back(-1);
        Placement p;
        p.model = mi;
        const float id[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, out.terrain.originX(), out.terrain.originY(), 0, 1};
        std::memcpy(p.m, id, sizeof(id));
        p.center[0] = out.terrain.originX() + kExteriorCellSize / 2;
        p.center[1] = out.terrain.originY() + kExteriorCellSize / 2;
        p.center[2] = (out.terrain.minZ + out.terrain.maxZ) / 2;
        float hz = (out.terrain.maxZ - out.terrain.minZ) / 2;
        p.radius = std::sqrt(2 * (kExteriorCellSize / 2) * (kExteriorCellSize / 2) + hz * hz);
        out.terrainPlacement = int(sc.placements.size());
        sc.placements.push_back(p);
    }
    addRoofs(sc, ws.editorId(), x, y);
    buildWater(esm, out);
    buildTops(out);
    return true;
}

// ---------------------------------------------------------------- LOD lejano

namespace {
std::atomic<bool> gLodPostApocalypse{false};
}  // namespace

void setLodPostApocalypse(bool on) { gLodPostApocalypse = on; }

namespace {

std::string lodPath(const std::string& w, const LodBlockId& id, const char* suffix) {
    char b[160];
    if (id.kind == ExteriorKind::LodTerrain)
        std::snprintf(b, sizeof(b), "meshes\\landscape\\lod\\%s\\%s.level%d.x%d.y%d.nif", w.c_str(), w.c_str(), id.level,
                      id.x, id.y);
    else
        std::snprintf(b, sizeof(b), "meshes\\landscape\\lod\\%s\\blocks\\%s.level%d%s.x%d.y%d.nif", w.c_str(), w.c_str(),
                      id.level, suffix, id.x, id.y);
    return b;
}

int floorDiv(int a, int b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }

// Índice de los ficheros de LOD de un mundo, hecho una vez por mundo con los nombres que hay en los BSA. Cada mundo
// tiene su propia rejilla: el Yermo empieza en (0, 0), pero en otros los bloques empiezan en otra celda (DCWorld09:
// x4 y-14; DCWorld18: x3 y-19) y los de edificios pueden ir en otra rejilla y otro nivel que los de terreno
// (ParadiseFalls: terreno de 4 en x-14, edificios de 8 en x-11). Así que no se calcula el nombre: se mira qué hay.
//
// Árboles lejanos: meshes\landscape\lod\<mundo>\trees\<mundo>.level<L>.x<X>.y<Y>.dtl. Un int32 con el número de
// grupos y, por grupo, int32 tipo, int32 n y n árboles de 32 bytes (x, y, z, giro en Z, escala, referencia, tipo,
// banderas). Detrás puede venir basura: se lee solo lo que dicen los grupos. Los nombres no siguen ninguna rejilla
// (DCWorld09 tiene .dtl de nivel 4 en x7, x12, x16 y x21) y alguno se solapa con otro: se leen todos al hacer el
// índice, se reparten por celda según su posición y se quitan los repetidos (misma referencia).
// trees\treetypes.lst: un int32 y registros de 32 bytes (tipo, ancho, alto, u0, v0, u1, v1, relleno) con el
// rectángulo de cada tipo en el atlas de árboles (textures\landscape\trees\treedeadlod.dds).
struct TreeType {
    float w = 0, h = 0, uv[4] = {0, 0, 0, 0};
    bool ok = false;
};

struct LodTree {
    float x, y, z, rot, scale;
    int type;
};

struct LodIndex {
    int top = 32, ox = 0, oy = 0;            // terreno: el nivel más grande que hay y el origen de su rejilla
    int objLevel = 4, objOx = 0, objOy = 0;  // bloques de edificios (sin .high ni .postapocalypse)
    std::set<std::tuple<int, int, int>> terrain;  // (nivel, x, y)
    std::set<std::pair<int, int>> objects;        // (x, y)
    std::map<std::pair<int, int>, std::vector<LodTree>> trees;  // por celda
    std::vector<TreeType> treeTypes;
    std::string treeTexture;
};

int modPos(int a, int m) { return ((a % m) + m) % m; }

// "<mundo>.level8[.high].x-4.y12[.postapocalypse].nif" -> 8, -4, 12
bool parseLodName(const std::string& name, int& level, int& x, int& y) {
    size_t l = name.find(".level"), px = name.find(".x", l == std::string::npos ? 0 : l),
           py = name.find(".y", px == std::string::npos ? 0 : px);
    if (l == std::string::npos || px == std::string::npos || py == std::string::npos) return false;
    level = std::atoi(name.c_str() + l + 6);
    x = std::atoi(name.c_str() + px + 2);
    y = std::atoi(name.c_str() + py + 2);
    return level > 0;
}

std::vector<TreeType> readTreeTypes(const GameData& data, const std::string& w) {
    std::vector<TreeType> out;
    std::vector<uint8_t> b;
    if (!data.read("meshes\\landscape\\lod\\" + w + "\\trees\\treetypes.lst", b)) return out;
    for (size_t o = 4; o + 32 <= b.size(); o += 32) {
        int32_t idx;
        float f[6];
        std::memcpy(&idx, &b[o], 4);
        std::memcpy(f, &b[o + 4], sizeof(f));
        if (idx < 0 || idx > 255) continue;
        if (size_t(idx) >= out.size()) out.resize(size_t(idx) + 1);
        TreeType& t = out[size_t(idx)];
        t.w = f[0];
        t.h = f[1];
        std::memcpy(t.uv, f + 2, sizeof(t.uv));
        // El atlas es cuadrado: el rectángulo debe tener la forma del árbol. Alguno viene estropeado (en el Yermo,
        // el 6); se le da después el de otro tipo con las mismas medidas.
        float du = t.uv[2] - t.uv[0], dv = t.uv[3] - t.uv[1];
        float shape = du > 0 && dv > 0 && t.h > 0 ? (du / dv) / (t.w / t.h) : 0;
        t.ok = t.w > 0 && t.h > 0 && shape > 0.6f && shape < 1.6f;
    }
    for (TreeType& t : out) {
        if (t.ok || t.w <= 0) continue;
        for (const TreeType& o : out)
            if (o.ok && std::fabs(o.w - t.w) < 1 && std::fabs(o.h - t.h) < 1) {
                std::memcpy(t.uv, o.uv, sizeof(t.uv));
                t.ok = true;
                break;
            }
    }
    return out;
}

void readTrees(const GameData& data, const std::string& path, LodIndex& ix, std::set<uint32_t>& seen) {
    std::vector<uint8_t> b;
    if (!data.read(path, b) || b.size() < 4) return;
    int32_t groups;
    std::memcpy(&groups, b.data(), 4);
    size_t o = 4;
    for (int g = 0; g < groups && o + 8 <= b.size(); ++g) {
        int32_t type, n;
        std::memcpy(&type, &b[o], 4);
        std::memcpy(&n, &b[o + 4], 4);
        o += 8;
        if (n < 0 || o + size_t(n) * 32 > b.size()) break;
        for (int i = 0; i < n; ++i, o += 32) {
            float f[5];
            uint32_t ref;
            std::memcpy(f, &b[o], sizeof(f));
            std::memcpy(&ref, &b[o + 20], 4);
            if (ref && !seen.insert(ref).second) continue;
            int cx = int(std::floor(f[0] / kExteriorCellSize)), cy = int(std::floor(f[1] / kExteriorCellSize));
            ix.trees[{cx, cy}].push_back({f[0], f[1], f[2], f[3], f[4], type});
        }
    }
}

const LodIndex& lodIndex(const GameData& data, const std::string& w) {
    static std::mutex mu;
    static std::map<std::pair<const GameData*, std::string>, std::unique_ptr<LodIndex>> cache;
    std::lock_guard<std::mutex> lk(mu);
    auto& slot = cache[{&data, w}];
    if (slot) return *slot;
    slot = std::make_unique<LodIndex>();
    LodIndex& ix = *slot;
    const std::string dir = "meshes\\landscape\\lod\\" + w + "\\";
    std::map<int, int> objLevels;  // nivel -> nº de bloques
    std::vector<std::pair<int, std::pair<int, int>>> objs;
    std::set<uint32_t> seen;
    int topSeen = 0;
    for (const std::string& path : data.list(dir, "")) {
        std::string rel = path.substr(dir.size()), name = rel.substr(rel.find_last_of('\\') + 1);
        int level, x, y;
        if (!parseLodName(name, level, x, y)) continue;
        bool blocks = rel.rfind("blocks\\", 0) == 0, trees = rel.rfind("trees\\", 0) == 0;
        if (trees) {
            if (name.size() > 4 && name.compare(name.size() - 4, 4, ".dtl") == 0) readTrees(data, path, ix, seen);
        } else if (blocks) {
            if (name.find(".high.") != std::string::npos || name.find(".postapocalypse") != std::string::npos) continue;
            objLevels[level]++;
            objs.push_back({level, {x, y}});
        } else if (rel.find('\\') == std::string::npos) {
            ix.terrain.insert({level, x, y});
            if (level > topSeen) {
                topSeen = level;
                ix.ox = modPos(x, level);
                ix.oy = modPos(y, level);
            }
        }
    }
    if (topSeen) ix.top = topSeen;
    if (!objLevels.empty()) {
        ix.objLevel = std::max_element(objLevels.begin(), objLevels.end(),
                                       [](const auto& a, const auto& b) { return a.second < b.second; })->first;
        bool first = true;
        for (const auto& [l, xy] : objs) {
            if (l != ix.objLevel) continue;
            if (first) { ix.objOx = modPos(xy.first, l); ix.objOy = modPos(xy.second, l); first = false; }
            ix.objects.insert(xy);
        }
    } else if (topSeen) {
        ix.objOx = modPos(ix.ox, ix.objLevel);  // solo árboles: en la rejilla del terreno
        ix.objOy = modPos(ix.oy, ix.objLevel);
    }
    if (!ix.trees.empty()) {
        ix.treeTypes = readTreeTypes(data, w);
        // Como el juego: los mundos DLC4* (Point Lookout) usan el atlas del pantano
        ix.treeTexture = w.rfind("dlc4", 0) == 0 && data.exists("textures\\landscape\\trees\\treeswamplod.dds")
                             ? "textures\\landscape\\trees\\treeswamplod.dds"
                             : "textures\\landscape\\trees\\treedeadlod.dds";
    }
    return ix;
}

bool blockHasTrees(const LodIndex& ix, int x, int y, int n) {
    for (int dy = 0; dy < n; ++dy)
        for (int dx = 0; dx < n; ++dx)
            if (ix.trees.count({x + dx, y + dy})) return true;
    return false;
}

// Faldón del LOD de terreno: por cada arista que solo usa un triángulo (el borde del bloque), una tira que cuelga
// `depth` unidades, con los mismos datos que el borde. Tapa las rendijas con los bloques de otro nivel, cuyos
// vértices no casan con los de este.
void addSkirt(NifShape& s, float depth) {
    std::map<std::pair<uint16_t, uint16_t>, int> edges;
    auto key = [](uint16_t a, uint16_t b) { return a < b ? std::make_pair(a, b) : std::make_pair(b, a); };
    for (size_t t = 0; t + 2 < s.indices.size(); t += 3)
        for (int k = 0; k < 3; ++k) edges[key(s.indices[t + k], s.indices[t + (k + 1) % 3])]++;
    std::map<uint16_t, uint16_t> low;  // vértice del borde -> su copia de abajo
    auto lower = [&](uint16_t v) -> int {
        auto it = low.find(v);
        if (it != low.end()) return it->second;
        size_t n = s.positions.size() / 3;
        if (n >= 65535) return -1;
        s.positions.insert(s.positions.end(), {s.positions[v * 3], s.positions[v * 3 + 1], s.positions[v * 3 + 2] - depth});
        if (s.normals.size() >= size_t(v) * 3 + 3)
            s.normals.insert(s.normals.end(), {s.normals[v * 3], s.normals[v * 3 + 1], s.normals[v * 3 + 2]});
        if (s.uvs.size() >= size_t(v) * 2 + 2) s.uvs.insert(s.uvs.end(), {s.uvs[v * 2], s.uvs[v * 2 + 1]});
        if (s.colors.size() >= size_t(v) * 4 + 4)
            for (int k = 0; k < 4; ++k) s.colors.push_back(s.colors[v * 4 + k]);
        low[v] = uint16_t(n);
        return int(n);
    };
    std::vector<uint16_t> add;
    for (const auto& [e, n] : edges) {
        if (n != 1) continue;
        int a2 = lower(e.first), b2 = lower(e.second);
        if (a2 < 0 || b2 < 0) break;
        uint16_t a = e.first, b = e.second, la = uint16_t(a2), lb = uint16_t(b2);
        add.insert(add.end(), {a, b, lb, a, lb, la, a, lb, b, a, la, lb});  // las dos caras
    }
    s.indices.insert(s.indices.end(), add.begin(), add.end());
}

// Añade a sc los árboles lejanos del bloque de n x n celdas que empieza en (x, y): dos planos cruzados por árbol,
// con recorte por alfa. Devuelve cuántos.
size_t addLodTrees(const LodIndex& ix, int x, int y, int n, CellScene& sc) {
    if (ix.trees.empty() || ix.treeTypes.empty()) return 0;
    const std::vector<TreeType>& types = ix.treeTypes;
    const std::string& tex = ix.treeTexture;
    NifModel nif;
    auto newShape = [&] {
        NifShape s;
        s.diffuse = tex;
        s.alphaTest = true;
        s.alphaRef = 128;
        s.doubleSided = true;
        nif.shapes.push_back(std::move(s));
    };
    newShape();
    float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
    size_t count = 0;
    for (int cy = y; cy < y + n; ++cy)
        for (int cx = x; cx < x + n; ++cx) {
            auto cell = ix.trees.find({cx, cy});
            if (cell == ix.trees.end()) continue;
            for (const LodTree& tr : cell->second) {
                if (tr.type < 0 || size_t(tr.type) >= types.size() || !types[size_t(tr.type)].ok) continue;
                const float f[5] = {tr.x, tr.y, tr.z, tr.rot, tr.scale};
                const TreeType& t = types[size_t(tr.type)];
                float sc2 = f[4] > 0.05f && f[4] < 20 ? f[4] : 1;
                float hw = t.w * sc2 / 2, h = t.h * sc2;
                if (nif.shapes.back().positions.size() / 3 + 8 > 60000) newShape();
                NifShape& s = nif.shapes.back();
                for (int q = 0; q < 2; ++q) {
                    float a = f[3] + q * 1.5707964f, dx = std::cos(a) * hw, dy = std::sin(a) * hw;
                    auto base = uint16_t(s.positions.size() / 3);
                    const float px[4] = {f[0] - dx, f[0] + dx, f[0] + dx, f[0] - dx};
                    const float py[4] = {f[1] - dy, f[1] + dy, f[1] + dy, f[1] - dy};
                    const float pz[4] = {f[2], f[2], f[2] + h, f[2] + h};
                    const float pu[4] = {t.uv[0], t.uv[2], t.uv[2], t.uv[0]};
                    const float pv[4] = {t.uv[3], t.uv[3], t.uv[1], t.uv[1]};
                    for (int k = 0; k < 4; ++k) {
                        s.positions.insert(s.positions.end(), {px[k], py[k], pz[k]});
                        s.normals.insert(s.normals.end(), {0, 0, 1});  // luz como la del suelo
                        s.uvs.insert(s.uvs.end(), {pu[k], pv[k]});
                        const float v[3] = {px[k], py[k], pz[k]};
                        for (int c = 0; c < 3; ++c) { lo[c] = std::min(lo[c], v[c]); hi[c] = std::max(hi[c], v[c]); }
                    }
                    s.indices.insert(s.indices.end(), {base, uint16_t(base + 1), uint16_t(base + 2), base,
                                                       uint16_t(base + 2), uint16_t(base + 3)});
                }
                ++count;
            }
        }
    if (!count) return 0;
    auto it = std::find(sc.textures.begin(), sc.textures.end(), tex);
    int ti = int(it - sc.textures.begin());
    if (it == sc.textures.end()) sc.textures.push_back(tex);
    Placement p;
    p.model = int(sc.models.size());
    const float idm[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    std::memcpy(p.m, idm, sizeof(idm));
    float r2 = 0;
    for (int k = 0; k < 3; ++k) {
        p.center[k] = (lo[k] + hi[k]) / 2;
        r2 += (hi[k] - lo[k]) * (hi[k] - lo[k]) / 4;
    }
    p.radius = std::sqrt(r2);
    sc.shapeTexture.push_back(std::vector<int>(nif.shapes.size(), ti));
    sc.models.push_back(std::move(nif));
    sc.modelKeys.push_back("arboles lejanos");
    sc.modelRig.push_back(-1);
    sc.placements.push_back(p);
    return count;
}

// Distancia en celdas (Chebyshev) de la celda (cx, cy) al bloque [x, x+n) x [y, y+n)
int blockDistance(int cx, int cy, int x, int y, int n) {
    int dx = cx < x ? x - cx : cx >= x + n ? cx - (x + n - 1) : 0;
    int dy = cy < y ? y - cy : cy >= y + n ? cy - (y + n - 1) : 0;
    return std::max(dx, dy);
}

// ¿Cae el bloque entero dentro de las celdas a menos de r de (cx, cy)?
bool insideRadius(int cx, int cy, int x, int y, int n, int r) {
    return r >= 0 && x >= cx - r && y >= cy - r && x + n - 1 <= cx + r && y + n - 1 <= cy + r;
}

}  // namespace

std::vector<LodBlockId> selectLod(const GameData& data, const std::string& world, int cx, int cy, int maxCells,
                                  int maxObjectCells, int skipTerrain, int skipObjects) {
    std::vector<LodBlockId> out;
    std::string w = BsaArchive::normalize(world);
    const LodIndex& ix = lodIndex(data, w);
    const int top = ix.top;
    constexpr float kSplit = 1.5f;  // se afina un bloque si el jugador está a menos de 1,5 veces su lado
    std::function<void(int, int, int)> visit = [&](int level, int x, int y) {
        int d = blockDistance(cx, cy, x, y, level);
        if (d > maxCells) return;
        if (insideRadius(cx, cy, x, y, level, skipTerrain)) return;
        if (level > 4 && float(d) < kSplit * float(level)) {
            int h = level / 2;
            for (int k = 0; k < 4; ++k) visit(h, x + (k & 1) * h, y + (k >> 1) * h);
            return;
        }
        if (ix.terrain.count({level, x, y})) out.push_back({ExteriorKind::LodTerrain, level, x, y});
    };
    for (int by = floorDiv(cy - maxCells - ix.oy, top); by <= floorDiv(cy + maxCells - ix.oy, top); ++by)
        for (int bx = floorDiv(cx - maxCells - ix.ox, top); bx <= floorDiv(cx + maxCells - ix.ox, top); ++bx)
            visit(top, ix.ox + bx * top, ix.oy + by * top);
    const int L = ix.objLevel;
    for (int by = floorDiv(cy - maxObjectCells - ix.objOy, L); by <= floorDiv(cy + maxObjectCells - ix.objOy, L); ++by)
        for (int bx = floorDiv(cx - maxObjectCells - ix.objOx, L); bx <= floorDiv(cx + maxObjectCells - ix.objOx, L); ++bx) {
            LodBlockId id{ExteriorKind::LodObjects, L, ix.objOx + bx * L, ix.objOy + by * L};
            if (blockDistance(cx, cy, id.x, id.y, L) > maxObjectCells) continue;
            if (insideRadius(cx, cy, id.x, id.y, L, skipObjects)) continue;
            // Un bloque puede tener solo árboles (sin edificios lejanos)
            if (ix.objects.count({id.x, id.y}) || blockHasTrees(ix, id.x, id.y, L)) out.push_back(id);
        }
    return out;
}

bool buildLodBlock(const GameData& data, const std::string& world, const LodBlockId& id, ExteriorCell& out,
                   std::string* error, const WaterLook* water) {
    out = ExteriorCell();
    out.x = id.x;
    out.y = id.y;
    out.kind = id.kind;
    out.lodLevel = id.level;
    std::string w = BsaArchive::normalize(world);
    CellScene& sc = out.scene;
    sc.cellEditorId = world + " LOD";
    std::vector<std::string> paths{lodPath(w, id, "")};
    if (id.kind == ExteriorKind::LodObjects) {
        // Megaton destruida: algunos bloques tienen otra versión (<bloque>.postapocalypse.nif)
        if (gLodPostApocalypse) {
            std::string alt = paths[0].substr(0, paths[0].size() - 4) + ".postapocalypse.nif";
            if (data.exists(alt)) paths[0] = alt;
        }
        paths.push_back(lodPath(w, id, ".high"));  // detalle extra encima
    }
    std::vector<uint8_t> bytes;
    for (const std::string& path : paths) {
        NifModel nif;
        std::string nerr;
        if (!data.read(path, bytes)) continue;
        if (!loadNif(bytes.data(), bytes.size(), nif, &nerr)) { setErr(error, path + ": " + nerr); continue; }
        // Las formas sin textura son el agua del bloque
        if (id.kind == ExteriorKind::LodTerrain && water) {
            std::vector<NifShape> wet;
            for (const NifShape& s : nif.shapes)
                if (s.diffuse.empty()) wet.push_back(s);
            buildFarWater(wet, *water, out);
        }
        nif.shapes.erase(std::remove_if(nif.shapes.begin(), nif.shapes.end(),
                                        [](const NifShape& s) { return s.diffuse.empty() || s.indices.empty(); }),
                         nif.shapes.end());
        if (nif.shapes.empty()) continue;
        if (id.kind == ExteriorKind::LodTerrain)
            for (NifShape& s : nif.shapes) addSkirt(s, 96.0f * float(id.level));
        std::vector<int> st;
        for (NifShape& s : nif.shapes) {
            // Las rutas del LOD empiezan por "Data\Textures\..."
            std::string t = BsaArchive::normalize(s.diffuse);
            if (t.rfind("data\\", 0) == 0) t.erase(0, 5);
            if (t.rfind("textures\\", 0) != 0) t = "textures\\" + t;
            s.diffuse = t;
            // Los bloques de edificios comparten atlas con celosías y cables sin NiAlphaProperty.
            constexpr char suffix[] = ".buildings.dds";
            if (id.kind == ExteriorKind::LodObjects && !s.alphaTest && !s.alphaBlend &&
                t.size() >= sizeof(suffix) - 1 && t.compare(t.size() - (sizeof(suffix) - 1), sizeof(suffix) - 1, suffix) == 0) {
                s.alphaTest = true;
                s.alphaRef = 96;
            }
            s.relief.clear(), s.tangents = {};  // de tan lejos no se nota
            addMapTextures(sc.textures, s);
            auto it = std::find(sc.textures.begin(), sc.textures.end(), t);
            st.push_back(int(it - sc.textures.begin()));
            if (it == sc.textures.end()) sc.textures.push_back(t);
        }
        float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
        for (const NifShape& s : nif.shapes)
            for (size_t i = 0; i + 2 < s.positions.size(); i += 3)
                for (int k = 0; k < 3; ++k) {
                    lo[k] = std::min(lo[k], s.positions[i + k]);
                    hi[k] = std::max(hi[k], s.positions[i + k]);
                }
        Placement p;
        p.model = int(sc.models.size());
        const float idm[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        std::memcpy(p.m, idm, sizeof(idm));
        float r2 = 0;
        for (int k = 0; k < 3; ++k) {
            p.center[k] = (lo[k] + hi[k]) / 2;
            r2 += (hi[k] - lo[k]) * (hi[k] - lo[k]) / 4;
        }
        p.radius = std::sqrt(r2);
        sc.models.push_back(std::move(nif));
        sc.modelKeys.push_back(path);
        sc.shapeTexture.push_back(std::move(st));
        sc.modelRig.push_back(-1);
        sc.placements.push_back(p);
    }
    if (id.kind == ExteriorKind::LodObjects) addRoofs(sc, world, id.x, id.y, id.level);
    if (id.kind == ExteriorKind::LodObjects) addLodTrees(lodIndex(data, w), id.x, id.y, id.level, sc);
    if (sc.models.empty()) {
        if (error && error->empty()) *error = "bloque de LOD vacío: " + paths[0];
        return false;
    }
    return true;
}

// ---------------------------------------------------------------- carga en segundo plano

void FlightView::aim(const float pos[2], float yaw, float turning) {
    yaw += turning;
    at[0] = pos[0] / kExteriorCellSize, at[1] = pos[1] / kExteriorCellSize;
    dir[0] = -std::sin(yaw), dir[1] = std::cos(yaw);
}

int FlightView::sector() const { return int(std::floor((std::atan2(dir[1], dir[0]) / 6.2831853f + 1) * kSectors)) % kSectors; }

bool showsFar(const EsmFile& esm, const Placement& p) {
    constexpr uint32_t kFarFlag = 0x8000;  // «Visible when distant»
    for (const uint32_t id : {p.refId, p.baseId})
        if (const Record* r = id ? esm.byFormId(id) : nullptr; r && (r->flags & kFarFlag)) return true;
    return false;
}

void markFar(const EsmFile& esm, ExteriorCell& c) {
    c.alsoFar.assign(c.scene.placements.size(), 0);
    for (size_t i = 0; i < c.alsoFar.size(); ++i)
        c.alsoFar[i] = showsFar(esm, c.scene.placements[i]) || (c.scene.placements[i].model >= 0 && c.scene.modelKeys[size_t(c.scene.placements[i].model)].rfind("techos ", 0) == 0);
}

FlightView::Want FlightView::want(int x, int y, int cx, int cy) const {
    const int ring = std::max(std::abs(x - cx), std::abs(y - cy));
    if (!on || !high) return ring <= 2 ? Want::kWhole : ring <= 3 ? Want::kKeep : Want::kNone;
    if (ring <= 1) return Want::kWhole;
    if (ring > 4) return Want::kNone;
    const float dx = float(x) + 0.5f - at[0], dy = float(y) + 0.5f - at[1];
    const float ahead = dx * dir[0] + dy * dir[1], side = std::fabs(dx * dir[1] - dy * dir[0]);
    if (ahead > 0 && side < ahead * 1.2f + 0.7f) return Want::kWhole;  // unos 50 grados a cada lado
    return ring > 2 ? Want::kNone : ahead > -0.5f ? Want::kWhole : Want::kKeep;
}

bool FlightView::front(int x, int y) const {
    const float dx = float(x) + 0.5f - at[0], dy = float(y) + 0.5f - at[1];
    return dx * dx + dy * dy < 1 || dx * dir[0] + dy * dir[1] > std::fabs(dx * dir[1] - dy * dir[0]) * 0.6f - 0.3f;  // unos 60 grados a cada lado
}

float FlightView::gap(int x, int y, int n) const {
    const auto side = [n](float p, int from) { return std::max({0.0f, float(from) - p, p - float(from + n)}); };
    return std::hypot(side(at[0], x), side(at[1], y));
}

float FlightView::cost(int x, int y, int n) const {
    const float away = gap(x, y, n);
    const float dx = float(x) + float(n) / 2 - at[0], dy = float(y) + float(n) / 2 - at[1], r = std::hypot(dx, dy);
    return away * (r < 0.01f ? 1 : 2 - (dx * dir[0] + dy * dir[1]) / r);  // delante, 1; a los lados, 2; detrás, 3
}

ExteriorStreamer::ExteriorStreamer(std::shared_ptr<const EsmFile> esm, std::shared_ptr<const GameData> data,
                                   std::shared_ptr<const Worldspace> ws, int objectRadius, int terrainRadius,
                                   std::function<void(ExteriorCell&)> prepare, int lodCells, int lodObjectCells)
    : esm_(std::move(esm)), data_(std::move(data)), ws_(std::move(ws)), objectRadius_(objectRadius),
      terrainRadius_(std::max(terrainRadius, objectRadius)), lodCells_(lodCells), lodObjectCells_(lodObjectCells),
      prepare_(std::move(prepare)) {
    lodWorld_ = BsaArchive::normalize(ws_->editorId());
    thread_ = std::thread([this] { run(); });
}

ExteriorStreamer::~ExteriorStreamer() {
    {
        std::lock_guard<std::mutex> lk(mu_);
        stop_ = true;
        queue_.clear();
    }
    cv_.notify_all();
    if (thread_.joinable()) thread_.join();
}

std::vector<ExteriorStreamer::Unload> ExteriorStreamer::center(int cx, int cy) {
    std::vector<Unload> out;
    using Want = FlightView::Want;
    const bool fan = view_.on && view_.high && objectRadius_ == 2 && terrainRadius_ == 4;
    auto want = [&](int x, int y) {
        if (fan) return view_.want(x, y, cx, cy);
        const int d = std::max(std::abs(x - cx), std::abs(y - cy));
        return d <= objectRadius_ ? Want::kWhole : d <= objectRadius_ + 1 ? Want::kKeep : Want::kNone;
    };
    // El LOD se elige fuera del cerrojo (solo mira qué ficheros hay)
    if ((lodCells_ > 0 || lodObjectCells_ > 0) && (lodAt_[0] != cx || lodAt_[1] != cy || lodAt_[2] != view_.on + view_.high)) {
        // Volando, lo que traen los edificios lejanos lo ponen ellos hasta cerca (FlightView::close), y de detrás pueden faltar celdas: sus edificios lejanos se quedan, y se recortan donde ya está la entera
        lod_ = selectLod(*data_, lodWorld_, cx, cy, view_.on ? std::max(lodCells_, kFlyLodCells) : lodCells_,
                         view_.on ? std::max(lodObjectCells_, kFlyLodObjectCells) : lodObjectCells_, terrainRadius_, view_.on ? -1 : objectRadius_);
        lodAt_[0] = cx, lodAt_[1] = cy, lodAt_[2] = view_.on + view_.high;
    }
    std::lock_guard<std::mutex> lk(mu_);
    auto dist = [&](int x, int y) { return std::max(std::abs(x - cx), std::abs(y - cy)); };
    // Lo que ya está en cola y no se ha empezado se vuelve a decidir
    for (const Job& j : queue_) wanted_.erase(j.key());
    queue_.clear();
    cx_ = cx, cy_ = cy;
    std::set<uint64_t> whole;  // celdas enteras ya entregadas
    for (const Job& j : delivered_)
        if (j.kind == ExteriorKind::Objects) whole.insert(Worldspace::key(j.x, j.y));
    std::set<uint64_t> lodWanted;
    for (int dy = -terrainRadius_; dy <= terrainRadius_; ++dy)
        for (int dx = -terrainRadius_; dx <= terrainRadius_; ++dx) {
            int x = cx + dx, y = cy + dy;
            const Want w = want(x, y);
            bool objects = w == Want::kWhole;
            if (w == Want::kKeep && whole.count(Worldspace::key(x, y))) continue;  // ya trae su suelo
            if ((scenery_ || fan) && objects && dist(x, y) > kNear && ws_->cell(x, y) && !whole.count(Worldspace::key(x, y))) {
                Job ground{ExteriorKind::Terrain, 0, x, y};  // el suelo, mientras llega la celda entera
                if (wanted_.insert(ground.key()).second) queue_.push_back(ground);
            }
            Job j{objects ? ExteriorKind::Objects : ExteriorKind::Terrain, 0, x, y};
            if (wanted_.count(j.key()) || !ws_->cell(x, y)) continue;
            queue_.push_back(j);
            wanted_.insert(j.key());
        }
    for (const LodBlockId& b : lod_) {
        Job j{b.kind, b.level, b.x, b.y};
        lodWanted.insert(j.key());
        if (wanted_.count(j.key())) continue;
        queue_.push_back(j);
        wanted_.insert(j.key());
    }
    // Primero las celdas con objetos, de cerca a lejos; luego el anillo de terreno; luego el LOD
    auto rank = [&](const Job& j) {
        switch (j.kind) {
            case ExteriorKind::Objects:
                if (view_.on && !view_.high) return view_.front(j.x, j.y) ? 0 : 4;  // bajo, lo cercano de delante; luego, el horizonte
                return (scenery_ || fan) && !near(j) ? 4 : 0;
            case ExteriorKind::Terrain: return 1;
            case ExteriorKind::LodTerrain: return 2;
            default: return 3;
        }
    };
    std::stable_sort(queue_.begin(), queue_.end(), [&](const Job& a, const Job& b) {
        if (rank(a) != rank(b)) return rank(a) < rank(b);
        int n = std::max(a.level, 1), m = std::max(b.level, 1);
        if (view_.on) return view_.cost(a.x, a.y, n) < view_.cost(b.x, b.y, m);
        return blockDistance(cx, cy, a.x, a.y, n) < blockDistance(cx, cy, b.x, b.y, m);
    });
    // Descargas: las celdas con una celda de margen; el terreno medio, cuando ya está entregada su celda entera;
    // el LOD, cuando ya no se ha elegido.
    std::set<uint64_t> fullDelivered;
    for (const Job& j : delivered_)
        if (j.kind == ExteriorKind::Objects) fullDelivered.insert(Worldspace::key(j.x, j.y));
    for (size_t i = 0; i < delivered_.size();) {
        const Job& j = delivered_[i];
        bool drop;
        if (j.lod()) drop = !lodWanted.count(j.key());
        else if (j.kind == ExteriorKind::Objects) drop = want(j.x, j.y) == Want::kNone;
        else drop = dist(j.x, j.y) > terrainRadius_ + 1 || fullDelivered.count(Worldspace::key(j.x, j.y)) != 0;
        if (drop) {
            out.push_back({j.kind, j.level, j.x, j.y});
            wanted_.erase(j.key());
            delivered_[i] = delivered_.back();
            delivered_.pop_back();
        } else {
            ++i;
        }
    }
    if (scenery_ && !sceneryLeft()) scenery_ = false;
    if (!queue_.empty()) cv_.notify_one();
    return out;
}

void ExteriorStreamer::sceneryFirst() {
    std::lock_guard<std::mutex> lk(mu_);
    scenery_ = true;
}

size_t ExteriorStreamer::sceneryLeft() const {
    auto part = [&](ExteriorKind k, int x, int y) { return k != ExteriorKind::Objects || near({k, 0, x, y}); };
    size_t n = busy_ && part(doing_.kind, doing_.x, doing_.y);
    for (const Job& j : queue_) n += part(j.kind, j.x, j.y);
    for (const auto& c : ready_) n += part(c->kind, c->x, c->y);
    return n;
}

size_t ExteriorStreamer::pendingScenery() const {
    std::lock_guard<std::mutex> lk(mu_);
    return sceneryLeft();
}

size_t ExteriorStreamer::reloadLodObjects() {
    std::vector<Job> lod;
    {
        std::lock_guard<std::mutex> lk(mu_);
        for (const Job& j : delivered_)
            if (j.kind == ExteriorKind::LodObjects) lod.push_back(j);
    }
    // Fuera del cerrojo: mirar en los BSA cuáles tienen otra versión
    std::set<uint64_t> again;
    for (const Job& j : lod) {
        const std::string p = lodPath(lodWorld_, {j.kind, j.level, j.x, j.y}, "");
        if (data_->exists(p.substr(0, p.size() - 4) + ".postapocalypse.nif")) again.insert(j.key());
    }
    std::lock_guard<std::mutex> lk(mu_);
    for (size_t i = 0; i < delivered_.size();) {
        if (!again.count(delivered_[i].key())) { ++i; continue; }
        queue_.push_front(delivered_[i]);  // sigue en wanted_: se espera
        delivered_[i] = delivered_.back();
        delivered_.pop_back();
    }
    cv_.notify_all();
    return again.size();
}

std::vector<std::unique_ptr<ExteriorCell>> ExteriorStreamer::takeReady() {
    std::lock_guard<std::mutex> lk(mu_);
    std::vector<std::unique_ptr<ExteriorCell>> out;
    out.swap(ready_);
    return out;
}

size_t ExteriorStreamer::pending() const {
    std::lock_guard<std::mutex> lk(mu_);
    return queue_.size() + size_t(busy_) + ready_.size();
}

double ExteriorStreamer::wholeMs() {
    std::lock_guard<std::mutex> lk(mu_);
    const double ms = whole_ ? wholeSpent_ / whole_ : 0;
    return whole_ = 0, wholeSpent_ = 0, ms;
}

size_t ExteriorStreamer::pendingLod() const {
    std::lock_guard<std::mutex> lk(mu_);
    size_t n = size_t(busyLod_);
    for (const Job& j : queue_) n += j.lod() ? 1 : 0;
    for (const auto& c : ready_) n += c->kind == ExteriorKind::LodTerrain || c->kind == ExteriorKind::LodObjects;
    return n;
}

void ExteriorStreamer::run() {
    LandTextures tex(*esm_, *data_);  // solo la usa este hilo
    const WaterLook& farWater = waterLook(*esm_, ws_->farWaterType());
    for (;;) {
        Job job;
        {
            std::unique_lock<std::mutex> lk(mu_);
            cv_.wait(lk, [&] { return stop_ || !queue_.empty(); });
            if (stop_) return;
            job = queue_.front();
            queue_.pop_front();
            ++busy_;
            doing_ = job;
            if (job.lod()) ++busyLod_;
        }
        auto cell = std::make_unique<ExteriorCell>();
        const auto began = std::chrono::steady_clock::now();
        bool ok;
        if (job.lod()) {
            ok = buildLodBlock(*data_, lodWorld_, {job.kind, job.level, job.x, job.y}, *cell, nullptr, &farWater);
        } else {
            ok = buildExteriorCell(*esm_, *data_, *ws_, tex, job.x, job.y, job.kind == ExteriorKind::Objects, *cell);
            if (ok && job.kind == ExteriorKind::Objects) {
                cell->collision.build(cell->scene);
                placeActorsOnGround(cell->scene, cell->collision);
                if (nifRelief) exteriorSpots(*esm_, cell->scene, cell->collision, [&](float x, float y) { return cell->hasLand ? cell->terrain.heightAt(x, y) : -1e9f; }), sceneHalos(*data_, cell->scene);
                // El terreno no hace de pared: es un campo de alturas y el suelo sale de heightAt() (si no, en las
                // pendientes fuertes el jugador se queda atascado). Solo sirvió para apoyar a los personajes.
                if (cell->terrainPlacement >= 0) cell->collision.setEnabled(cell->terrainPlacement, false);
                markFar(*esm_, *cell);
            }
        }
        if (ok && prepare_) prepare_(*cell);
        std::lock_guard<std::mutex> lk(mu_);
        if (job.kind == ExteriorKind::Objects) ++whole_, wholeSpent_ += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count();
        --busy_;
        if (job.lod()) --busyLod_;
        delivered_.push_back(job);  // también las vacías, para no pedirlas otra vez
        if (ok && !stop_) ready_.push_back(std::move(cell));
    }
}

}  // namespace f3
