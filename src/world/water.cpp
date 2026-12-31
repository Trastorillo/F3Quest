#include "world/water.h"
#include "world/script_edits.h"

#include <cstring>
#include <map>
#include <mutex>

#include "data/bsa.h"
#include "data/esm.h"
#include "world/collision.h"
#include "world/exterior.h"
#include "world/lighting.h"

namespace f3 {
namespace {

struct P4 { float x, y, z, d; };

// Recorta un polígono por el semiplano a·x + b·y + c >= 0
void clipPoly(std::vector<P4>& poly, float a, float b, float c) {
    std::vector<P4> out;
    for (size_t i = 0; i < poly.size(); ++i) {
        const P4 &p = poly[i], &q = poly[(i + 1) % poly.size()];
        const float dp = a * p.x + b * p.y + c, dq = a * q.x + b * q.y + c;
        if (dp >= 0) out.push_back(p);
        if ((dp >= 0) != (dq >= 0)) {
            const float t = dp / (dp - dq);
            out.push_back({p.x + (q.x - p.x) * t, p.y + (q.y - p.y) * t, p.z + (q.z - p.z) * t, 0});
        }
    }
    poly.swap(out);
}

// Trozo de agua sobre un solo triángulo del terreno: ahí la profundidad es lineal y basta con darla en las esquinas
void addPiece(WaterSurface& s, std::vector<P4>& poly) {
    if (poly.size() < 3) return;
    bool wet = false;
    for (const P4& p : poly) wet = wet || p.d > 0;
    if (!wet) return;
    const uint32_t base = uint32_t(s.vertices.size() / 4);
    for (const P4& p : poly) s.vertices.insert(s.vertices.end(), {p.x, p.y, p.z, p.d});
    for (uint32_t i = 1; i + 1 < poly.size(); ++i) s.indices.insert(s.indices.end(), {base, base + i, base + i + 1});
}

void addTriangle(WaterSurface& s, const ExteriorCell& c, const P4 tri[3]) {
    constexpr int kLast = kLandSide - 2;
    if (!c.hasLand) {  // sin terreno no se sabe la profundidad: como si fuera honda
        std::vector<P4> poly(tri, tri + 3);
        for (P4& p : poly) p.d = 1000;
        addPiece(s, poly);
        return;
    }
    const TerrainChunk& t = c.terrain;
    const float ox = t.originX(), oy = t.originY();
    auto range = [&](float a, float b, float d, float o, int& i0, int& i1) {
        i0 = std::clamp(int(std::floor((std::min({a, b, d}) - o) / kLandSpacing)), 0, kLast);
        i1 = std::clamp(int(std::floor((std::max({a, b, d}) - o) / kLandSpacing)), 0, kLast);
    };
    int x0, x1, y0, y1;
    range(tri[0].x, tri[1].x, tri[2].x, ox, x0, x1);
    range(tri[0].y, tri[1].y, tri[2].y, oy, y0, y1);
    for (int gy = y0; gy <= y1; ++gy)
        for (int gx = x0; gx <= x1; ++gx) {
            const float wx = ox + float(gx) * kLandSpacing, wy = oy + float(gy) * kLandSpacing;
            const float* h = &t.heights[gy * kLandSide + gx];
            const float h00 = h[0], h10 = h[1], h01 = h[kLandSide], h11 = h[kLandSide + 1];
            for (int half = 0; half < 2; ++half) {
                std::vector<P4> poly(tri, tri + 3);
                // Lo que se sale de la celda se queda con el cuadro del borde (su terreno, prolongado)
                if (gx > 0) clipPoly(poly, 1, 0, -wx);
                if (gx < kLast) clipPoly(poly, -1, 0, wx + kLandSpacing);
                if (gy > 0) clipPoly(poly, 0, 1, -wy);
                if (gy < kLast) clipPoly(poly, 0, -1, wy + kLandSpacing);
                // Partido como al pintar el terreno (landSplitsOther)
                const float sg = half ? -1.0f : 1.0f;
                const bool other = landSplitsOther(gy, gx);
                if (other) clipPoly(poly, -sg, -sg, sg * (wx + wy + kLandSpacing));
                else clipPoly(poly, sg, -sg, sg * (wy - wx));
                for (P4& p : poly) {
                    const float u = (p.x - wx) / kLandSpacing, v = (p.y - wy) / kLandSpacing;
                    const float g = other ? half ? h10 + h01 - h11 + (h11 - h01) * u + (h11 - h10) * v : h00 + (h10 - h00) * u + (h01 - h00) * v
                                    : half ? h00 + (h11 - h01) * u + (h01 - h00) * v : h00 + (h10 - h00) * u + (h11 - h10) * v;
                    p.d = p.z - g;
                }
                addPiece(s, poly);
            }
        }
}

void finish(std::vector<WaterSurface>& to, WaterSurface&& s) {
    if (s.indices.empty()) return;
    float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
    for (size_t i = 0; i < s.vertices.size(); i += 4)
        for (int k = 0; k < 3; ++k) {
            lo[k] = std::min(lo[k], s.vertices[i + size_t(k)]);
            hi[k] = std::max(hi[k], s.vertices[i + size_t(k)]);
        }
    float r2 = 0;
    for (int k = 0; k < 3; ++k) {
        s.center[k] = (lo[k] + hi[k]) / 2;
        r2 += (hi[k] - lo[k]) * (hi[k] - lo[k]) / 4;
    }
    s.radius = std::sqrt(r2);
    s.murky = (15 - s.look->fogNear) / std::max(s.look->fogFar - s.look->fogNear, 1e-3f) > 0.75f;
    to.push_back(std::move(s));
}

}  // namespace

bool isWaterShape(const NifShape& s) { return s.propertyTypes.find("WaterShaderProperty") != std::string::npos; }

uint32_t placedWater(const EsmFile& esm, uint32_t base, uint32_t cell) {
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    const Record* b = esm.byFormId(base);
    if (b && b->type == fourcc("PWAT") && esm.subRecords(*b, subs, scratch))
        for (const SubRecord& r : subs)
            if (r.type == fourcc("DNAM") && r.size >= 8) std::memcpy(&cell, r.data + 4, 4);
    return cell;
}

const WaterLook& waterLook(const EsmFile& esm, uint32_t watr) {
    watr = waterNow(watr);
    static std::mutex mu;
    static std::map<std::pair<const EsmFile*, uint32_t>, WaterLook> cache;
    std::lock_guard<std::mutex> lk(mu);
    auto [it, fresh] = cache.try_emplace({&esm, watr});
    WaterLook& w = it->second;
    if (!fresh) return w;
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    const Record* r = esm.byFormId(watr);
    if (!r || r->type != fourcc("WATR")) r = esm.byFormId(0x18);  // DefaultWater
    if (!r || r->type != fourcc("WATR") || !esm.subRecords(*r, subs, scratch)) return w;
    for (const SubRecord& s : subs) {
        if (s.type == fourcc("NNAM") && s.size > 1) {
            std::string p(reinterpret_cast<const char*>(s.data), strnlen(reinterpret_cast<const char*>(s.data), s.size));
            p = BsaArchive::normalize(p);
            if (p.compare(0, 5, "data\\") == 0) p.erase(0, 5);
            w.noise = p;
        }
        if ((s.type != fourcc("DNAM") && s.type != fourcc("DATA")) || s.size < 140) continue;
        // Los registros viejos son más cortos y traen basura (números enormes) en lo que no usaban
        auto num = [&](size_t at, float& out) {
            float v;
            if (at + 4 > s.size) return;
            std::memcpy(&v, s.data + at, 4);
            if (std::isfinite(v) && std::fabs(v) < 1e6f) out = v;
        };
        auto rgb = [&](size_t at, float* out) {
            for (size_t k = 0; k < 3; ++k) out[k] = s.data[at + k] / 255.0f;
        };
        num(16, w.sunPower); num(20, w.reflectivity); num(24, w.fresnel);
        num(32, w.fogNear); num(36, w.fogFar);
        rgb(40, w.shallow); rgb(44, w.deep); rgb(48, w.reflection);
        num(96, w.noiseScale);
        for (size_t k = 0; k < 3; ++k) {
            num(100 + k * 4, w.windDir[k]);
            num(112 + k * 4, w.windSpeed[k]);
            num(184 + k * 4, w.amplitude[k]);
        }
        num(124, w.edgeStart); num(128, w.edgeEnd);
        num(136, w.uvScale);
        if (w.uvScale < 1) w.uvScale = 500;
    }
    int skip = 0;  // la capa más floja
    for (int k = 1; k < 3; ++k)
        if (w.amplitude[k] <= w.amplitude[skip]) skip = k;
    w.layer[0] = skip == 0 ? 1 : 0;
    w.layer[1] = skip == 2 ? 1 : 2;
    return w;
}

void waterScroll(const WaterLook& w, int i, double t, float out[2]) {
    const int l = w.layer[i];
    const double a = double(w.windDir[l]) * 3.14159265358979 / 180, d = t * double(w.windSpeed[l] * kWaterWind);
    const double u = std::sin(a) * d, v = std::cos(a) * d;
    out[0] = float(u - std::floor(u));  // se queda entre 0 y 1: no pierde precisión tras horas de juego
    out[1] = float(v - std::floor(v));
}

void waterHighScroll(const WaterLook& w, double t, float out[4]) {
    for (int i = 0; i < 2; ++i) {
        const double a = double(w.windDir[w.layer[i]]) * 3.14159265358979 / 180;
        const double d = t * double(w.windSpeed[w.layer[i]] * kWaterWind * kWaterSwell * kHighSize[i]);
        const double u = std::sin(a) * d, v = std::cos(a) * d;
        out[i * 2] = float(u - std::floor(u)), out[i * 2 + 1] = float(v - std::floor(v));
    }
}
void waterSwell(const WaterLook& w, double t, float out[2]) {
    const double a = double(w.windDir[w.layer[0]]) * 3.14159265358979 / 180;
    const double d = t * double(w.windSpeed[w.layer[0]] * kWaterWind * kWaterSwell);
    const double u = std::sin(a) * d, v = std::cos(a) * d;
    out[0] = float(u - std::floor(u));
    out[1] = float(v - std::floor(v));
}

bool waterWaves(const Image& img, const WaterLook& w, WaterWaves& out) {
    const int W = img.width, H = img.height;
    if (W < 2 || H < 2 || img.rgba.size() < size_t(W) * size_t(H) * 4) return false;
    std::vector<float> g(size_t(W) * size_t(H) * 4);
    float top = 1e-4f;
    for (int i = 0; i < 2; ++i) {
        const int l = w.layer[i], ch = 2 - l;  // la primera capa va en el azul, la segunda en el verde, la tercera en el rojo
        const float k = w.amplitude[l] * w.noiseScale / 255.0f;
        auto at = [&](int x, int y) {
            return float(img.rgba[(size_t((y + H) % H) * size_t(W) + size_t((x + W) % W)) * 4 + size_t(ch)]);
        };
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x) {
                const float gx = at(x + 1, y - 1) + 2 * at(x + 1, y) + at(x + 1, y + 1) - at(x - 1, y - 1) -
                                 2 * at(x - 1, y) - at(x - 1, y + 1);
                const float gy = at(x - 1, y + 1) + 2 * at(x, y + 1) + at(x + 1, y + 1) - at(x - 1, y - 1) -
                                 2 * at(x, y - 1) - at(x + 1, y - 1);
                float* o = &g[(size_t(y) * size_t(W) + size_t(x)) * 4 + size_t(i) * 2];
                o[0] = gx * k;
                o[1] = gy * k;
                top = std::max({top, std::fabs(o[0]), std::fabs(o[1])});
            }
    }
    out.size[0] = W;
    out.size[1] = H;
    out.range = top;
    out.rgba.resize(g.size());
    for (size_t i = 0; i < g.size(); ++i) out.rgba[i] = uint8_t(std::lround(g[i] / top * 127.0f) + 128);
    return true;
}

const WaterWaves& waterPattern() {
    static const WaterWaves made = [] {
        constexpr int N = 512, kWaves = 64;
        WaterWaves w;
        w.size[0] = w.size[1] = N;
        std::vector<float> g(size_t(N) * N * 4, 0.0f);
        uint32_t seed = 20261228;
        auto rnd = [&] { seed = seed * 1664525u + 1013904223u; return float(seed >> 8) / float(1 << 24); };
        for (int layer = 0; layer < 2; ++layer)
            for (int i = 0; i < kWaves; ++i) {
                // De 3 a 70 ondas por lado, casi todas a favor del viento
                const float f = 3 * std::pow(70.0f / 3, (float(i) + rnd()) / kWaves);
                const float a = (rnd() + rnd() + rnd() - 1.5f) * 1.5f + 1.5708f;
                const int fx = int(std::lround(std::cos(a) * f)), fy = int(std::lround(std::sin(a) * f));
                if (!fx && !fy) continue;
                const float tall = std::pow(std::hypot(float(fx), float(fy)), -0.35f), phase = rnd() * 6.2831853f;
                float slope[N];  // una vuelta de la onda: cresta afilada y valle ancho
                for (int k = 0; k < N; ++k) {
                    const float q = float(k) * 6.2831853f / N + phase;
                    slope[k] = std::cos(q) * std::exp(1.3f * (std::sin(q) - 1)) * tall;
                }
                const float len = std::hypot(float(fx), float(fy)), ux = float(fx) / len, uy = float(fy) / len;
                for (int y = 0; y < N; ++y) {
                    float* o = &g[size_t(y) * N * 4 + size_t(layer) * 2];
                    uint32_t at = uint32_t(fy * y);
                    for (int x = 0; x < N; ++x, o += 4, at += uint32_t(fx)) o[0] += slope[at & (N - 1)] * ux, o[1] += slope[at & (N - 1)] * uy;
                }
            }
        double sum = 0;
        for (float v : g) sum += double(v) * double(v);
        const float unit = 1 / float(std::sqrt(sum / double(size_t(N) * N * 2)));  // pendiente media 1 por capa
        w.range = 3.5f;  // lo que se sale es rarísimo
        w.rgba.resize(g.size());
        for (size_t i = 0; i < g.size(); ++i)
            w.rgba[i] = uint8_t(std::lround(std::clamp(g[i] * unit / w.range, -1.0f, 1.0f) * 127.0f) + 128);
        return w;
    }();
    return made;
}

void buildFarWater(const std::vector<NifShape>& shapes, const WaterLook& look, ExteriorCell& c) {
    waterPattern();
    WaterSurface s;
    s.look = &look, s.far = true;
    const float deep = std::max(400.0f, look.fogFar * 4);
    // Sus vértices ya vienen en coordenadas del mundo, y el nodo les suma otra vez la esquina del bloque
    const float ox = float(c.x) * kExteriorCellSize, oy = float(c.y) * kExteriorCellSize;
    for (const NifShape& sh : shapes) {
        std::vector<int> at(sh.positions.size() / 3, -1);  // hay formas con muchos más vértices de los que usan
        for (size_t i = 0; i + 2 < sh.indices.size(); i += 3) {
            const float* p[3];
            for (int k = 0; k < 3; ++k) p[k] = &sh.positions[size_t(sh.indices[i + size_t(k)]) * 3];
            const float area = (p[1][0] - p[0][0]) * (p[2][1] - p[0][1]) - (p[1][1] - p[0][1]) * (p[2][0] - p[0][0]);
            if (std::fabs(area) < 1) continue;  // las vacías traen un triángulo sin tamaño
            for (int k = 0; k < 3; ++k) {
                int& v = at[sh.indices[i + size_t(k)]];
                if (v < 0) v = int(s.vertices.size() / 4), s.vertices.insert(s.vertices.end(), {p[k][0] - ox, p[k][1] - oy, p[k][2], deep});
                s.indices.push_back(uint32_t(v));
            }
        }
    }
    finish(c.water, std::move(s));
}

void buildWater(const EsmFile& esm, ExteriorCell& c) {
    waterPattern();  // que la primera vez no toque en el hilo que pinta
    c.water.clear();
    if (c.hasWater && c.hasLand && c.terrain.minZ < c.waterHeight) {
        WaterSurface s;
        s.look = &waterLook(esm, c.scene.waterType);
        std::vector<int> at(size_t(kLandSide * kLandSide), -1);  // vértices compartidos: solo los que se usan
        auto vertex = [&](int i) {
            if (at[size_t(i)] < 0) {
                at[size_t(i)] = int(s.vertices.size() / 4);
                s.vertices.insert(s.vertices.end(), {c.terrain.originX() + float(i % kLandSide) * kLandSpacing,
                                                     c.terrain.originY() + float(i / kLandSide) * kLandSpacing,
                                                     c.waterHeight, c.waterHeight - c.terrain.heights[i]});
            }
            return uint32_t(at[size_t(i)]);
        };
        for (int y = 0; y + 1 < kLandSide; ++y)
            for (int x = 0; x + 1 < kLandSide; ++x) {
                const int v00 = y * kLandSide + x, corner[4] = {v00, v00 + 1, v00 + kLandSide, v00 + kLandSide + 1};
                for (int half = 0; half < 2; ++half) {
                    const int* k = landCorners(y, x) + half * 3;
                    const int i0 = corner[k[0]], i1 = corner[k[1]], i2 = corner[k[2]];
                    if (std::min({c.terrain.heights[i0], c.terrain.heights[i1], c.terrain.heights[i2]}) >= c.waterHeight) continue;
                    const uint32_t a = vertex(i0), b = vertex(i1), d = vertex(i2);
                    s.indices.insert(s.indices.end(), {a, b, d});
                }
            }
        finish(c.water, std::move(s));
    }
    const CellScene& sc = c.scene;
    for (size_t pi = 0; pi < sc.placements.size(); ++pi) {
        const Placement& p = sc.placements[pi];
        if (int(pi) == c.terrainPlacement) continue;
        WaterSurface s;
        for (const NifShape& sh : sc.models[size_t(p.model)].shapes) {
            if (!isWaterShape(sh)) continue;
            for (size_t i = 0; i + 2 < sh.indices.size(); i += 3) {
                P4 tri[3];
                for (size_t k = 0; k < 3; ++k) {
                    const float* v = &sh.positions[size_t(sh.indices[i + k]) * 3];
                    float w[3];
                    for (int r = 0; r < 3; ++r) w[r] = p.m[r] * v[0] + p.m[4 + r] * v[1] + p.m[8 + r] * v[2] + p.m[12 + r];
                    tri[k] = {w[0], w[1], w[2], 0};
                }
                addTriangle(s, c, tri);
            }
        }
        if (s.indices.empty()) continue;
        s.look = &waterLook(esm, placedWater(esm, p.baseId, c.scene.waterType));
        s.placement = int(pi);
        finish(c.water, std::move(s));
    }
}

namespace {

// Agua que hay en (x, y) con la superficie a esa altura. Donde la superficie se mete en la roca, casi nada, y no 0: ahí ya la tapa la
// roca, y con 0 se dejaría de pintar antes de llegar a la orilla
float indoorDepth(const CollisionWorld& ground, float x, float y, float z) {
    constexpr float kShore = 0.01f, kNone = 1000;
    float h;
    if (ground.groundHeight(x, y, z + 40, z, h)) return kShore;  // la orilla, que ya asoma
    if (ground.groundHeight(x, y, z, z - 2000, h)) return std::max(z - h, kShore);
    const float from[3] = {x, y, z}, up[3] = {0, 0, 1};
    CollisionWorld::RayHit hit;
    return ground.raycast(from, up, 300, hit) && hit.behind ? kShore : kNone;
}

// Trocea un triángulo en cuadros de lado step y mira la profundidad en cada esquina
void addIndoorTriangle(WaterSurface& s, const CollisionWorld& ground, const P4 tri[3], float step, std::map<std::pair<int, int>, float>& known) {
    const int x0 = int(std::floor(std::min({tri[0].x, tri[1].x, tri[2].x}) / step)), x1 = int(std::floor(std::max({tri[0].x, tri[1].x, tri[2].x}) / step));
    const int y0 = int(std::floor(std::min({tri[0].y, tri[1].y, tri[2].y}) / step)), y1 = int(std::floor(std::max({tri[0].y, tri[1].y, tri[2].y}) / step));
    for (int gy = y0; gy <= y1; ++gy)
        for (int gx = x0; gx <= x1; ++gx) {
            std::vector<P4> poly(tri, tri + 3);
            const float ax = float(gx) * step, ay = float(gy) * step;
            clipPoly(poly, 1, 0, -ax), clipPoly(poly, -1, 0, ax + step), clipPoly(poly, 0, 1, -ay), clipPoly(poly, 0, -1, ay + step);
            for (P4& p : poly) {
                auto [it, fresh] = known.try_emplace({int(std::lround(p.x)), int(std::lround(p.y))});
                if (fresh) it->second = indoorDepth(ground, p.x, p.y, p.z);
                p.d = it->second;
            }
            addPiece(s, poly);
        }
}

float indoorStep(float extent) { return std::max(64.0f, extent / 48); }

// El plano de la celda: por los cuadros donde hay suelo debajo y que no cubre ya un agua colocada a esa altura o más arriba
void addPlane(const EsmFile& esm, const CellScene& sc, const CollisionWorld& ground, std::vector<WaterSurface>& out) {
    const float z = sc.waterHeight;
    float lo[2] = {1e30f, 1e30f}, hi[2] = {-1e30f, -1e30f};
    for (const Placement& p : sc.placements) {
        if (p.actor || p.hidden || p.model < 0 || std::fabs(p.center[2] - z) > p.radius) continue;
        for (int k = 0; k < 2; ++k) lo[k] = std::min(lo[k], p.center[k] - p.radius), hi[k] = std::max(hi[k], p.center[k] + p.radius);
    }
    if (lo[0] >= hi[0]) return;
    const float step = indoorStep(std::max(hi[0] - lo[0], hi[1] - lo[1]));
    const int nx = int(std::ceil((hi[0] - lo[0]) / step)), ny = int(std::ceil((hi[1] - lo[1]) / step));
    CollisionWorld placed;  // solo las aguas colocadas
    CellScene none = sc;
    none.hasWater = false;
    placed.build(none);
    WaterSurface s;
    s.look = &waterLook(esm, sc.waterType);
    auto wet = [&](float x, float y) { float h; return ground.groundHeight(x, y, z, z - 2000, h); };
    auto covered = [&](float x, float y) { float h; return placed.waterAt(x, y, z + 40, h) && h > z - 1; };
    for (int j = 0; j < ny; ++j)
        for (int i = 0; i < nx; ++i) {
            const float x = lo[0] + float(i) * step, y = lo[1] + float(j) * step;
            bool any = false, all = true;
            for (int k = 0; k < 9; ++k) {
                const float px = x + float(k % 3) * step / 2, py = y + float(k / 3) * step / 2;
                any = any || wet(px, py), all = all && covered(px, py);
            }
            if (!any || all) continue;
            std::vector<P4> quad = {{x, y, z, 0}, {x + step, y, z, 0}, {x + step, y + step, z, 0}, {x, y + step, z, 0}};
            for (P4& p : quad) p.d = indoorDepth(ground, p.x, p.y, z);
            addPiece(s, quad);
        }
    finish(out, std::move(s));
}

}  // namespace

void buildIndoorWater(const EsmFile& esm, const CellScene& sc, const CollisionWorld& ground, std::vector<WaterSurface>& out) {
    out.clear();
    for (size_t pi = 0; pi < sc.placements.size(); ++pi) {
        const Placement& p = sc.placements[pi];
        if (p.model < 0) continue;
        WaterSurface s;
        std::map<std::pair<int, int>, float> known;
        const float step = indoorStep(p.radius * 1.42f);
        for (const NifShape& sh : sc.models[size_t(p.model)].shapes) {
            if (!isWaterShape(sh)) continue;
            for (size_t i = 0; i + 2 < sh.indices.size(); i += 3) {
                P4 tri[3];
                for (size_t k = 0; k < 3; ++k) {
                    const float* v = &sh.positions[size_t(sh.indices[i + k]) * 3];
                    float w[3];
                    for (int r = 0; r < 3; ++r) w[r] = p.m[r] * v[0] + p.m[4 + r] * v[1] + p.m[8 + r] * v[2] + p.m[12 + r];
                    tri[k] = {w[0], w[1], w[2], 0};
                }
                addIndoorTriangle(s, ground, tri, step, known);
            }
        }
        if (s.indices.empty()) continue;
        s.look = &waterLook(esm, placedWater(esm, p.baseId, sc.waterType));
        s.placement = int(pi);
        s.lightCount = p.lightCount;
        std::copy(p.lights, p.lights + p.lightCount, s.lights);
        finish(out, std::move(s));
    }
    if (sc.hasWater) {
        const size_t before = out.size();
        addPlane(esm, sc, ground, out);
        if (out.size() > before) {
            Placement p{};
            std::copy(out.back().center, out.back().center + 3, p.center);
            p.radius = out.back().radius;
            relight(sc, p);
            out.back().lightCount = p.lightCount;
            std::copy(p.lights, p.lights + p.lightCount, out.back().lights);
        }
    }
    if (!out.empty()) waterPattern();  // que la primera vez no toque en el hilo que pinta
}

void shadeIndoorWater(const CellScene& sc, const WaterSurface& s, const float world[3], const float slope[6], float depth, const float toEye[3],
                      float gain, float rgb[3], float& through) {
    auto sat = [](float v) { return std::min(1.0f, std::max(0.0f, v)); };
    const WaterLook& w = *s.look;
    const float dist = std::sqrt(toEye[0] * toEye[0] + toEye[1] * toEye[1] + toEye[2] * toEye[2]) + 1e-4f;
    const float v[3] = {toEye[0] / dist, toEye[1] / dist, std::fabs(toEye[2] / dist)};
    const float path = depth / std::max(v[2], 0.25f);
    const float murk = sat((path - w.fogNear) / std::max(w.fogFar - w.fogNear, 1e-3f));
    const float edge = sat((path / std::max(w.fogFar, 1e-3f) - w.edgeStart) / std::max(w.edgeEnd - w.edgeStart, 1e-3f));
    const float flat = 1 - sat(dist / kWaterFlatDistance);
    const float sx = (slope[0] + slope[2]) * flat + slope[4] * kWaterSwellTall, sy = (slope[1] + slope[3]) * flat + slope[5] * kWaterSwellTall;
    const float sl = edge / std::sqrt(sx * sx + sy * sy + 1);
    float n[3] = {-sx * sl, -sy * sl, sl + 1};
    const float nl = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    for (float& c : n) c /= nl;
    const float nv = n[0] * v[0] + n[1] * v[1] + n[2] * v[2], g = 1 - sat(nv);
    const float f = (w.fresnel + (1 - w.fresnel) * g * g * g * g * g) * edge;
    float r[3];
    for (int k = 0; k < 3; ++k) r[k] = 2 * nv * n[k] - v[k];
    Placement p{};  // las mismas luces que un objeto
    p.lightCount = s.lightCount;
    std::copy(s.lights, s.lights + s.lightCount, p.lights);
    const float none[3] = {0, 0, 0};
    float light[3], up[3];
    pixelLight(sc, p, world, n, none, light, gain);
    for (int k = 0; k < 3; ++k) up[k] = kIndoorWall * std::pow(std::min(sc.ambientG[k], 1.0f), 2.2f) * gain;
    for (int i = 0; i < s.lightCount; ++i) {
        const PointLight& L = sc.lights[size_t(s.lights[i])];
        const float d[3] = {L.pos[0] - world[0], L.pos[1] - world[1], L.pos[2] - world[2]}, d2 = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
        const float att = 1 - d2 / (L.radius * L.radius);
        if (att <= 0) continue;
        float hit = sat((r[0] * d[0] + r[1] * d[1] + r[2] * d[2]) / (std::sqrt(d2) + 1e-4f));
        for (int q = 0; q < 6; ++q) hit *= hit;  // a la 64
        for (int k = 0; k < 3; ++k) up[k] += std::pow(L.colorG[k], 2.2f) * att * hit * kIndoorLamp * gain;
    }
    for (float& c : up) c = std::min(c, 1.0f);
    const float fog = fogFactor(sc, dist);
    through = (1 - murk) * (1 - f);
    for (int k = 0; k < 3; ++k) {
        const float body = std::pow(w.shallow[k] + (w.deep[k] - w.shallow[k]) * murk, 2.2f) * light[k], tint = std::pow(w.reflection[k], 2.2f) * light[k];
        const float c = body * murk * (1 - f) + (tint + (up[k] - tint) * w.reflectivity) * f;
        rgb[k] = c * (1 - fog) + sc.fogColor[k] * fog * (1 - through);  // lo de detrás ya trae su niebla
    }
}

}  // namespace f3
