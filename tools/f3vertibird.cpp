// f3info vertibird <Data> fichas                 los registros del juego con un modelo de Vertibird, y lo que miden
//                         nodos <modelo.nif>     sus piezas, con su nodo, sus medidas y sus animaciones
//                         triangulos <modelo.nif>
//                         vuelo                  despega, frena ante un muro, pasa una montaña, se posa y baja el piloto
//                         yermo <celda>...       lo mismo en el Yermo de verdad, a la puerta de esas celdas interiores
//                         puesto <salida.png> <x> <y> <z> <rumbo> <inclinación> [hélices 0-1] [motores rad]   el que se pilota, desde ahí
//                         piezas <salida.png> <x> <y> <z> <rumbo> <inclinación> <ficha,x,y,z[,giro]>...   juntas, desde ahí (grados)
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <chrono>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "data/bsa.h"
#include "data/esm.h"
#include "data/game_files.h"
#include "data/nif.h"
#include "preview.h"
#include "world/cell.h"
#include "world/collision.h"
#include "world/exterior.h"
#include "world/player_body.h"
#include "world/spot.h"
#include "world/cabin_radio.h"
#include "world/vertibird.h"

using namespace f3;
bool openGameData(const EsmFile& esm, const std::string& dir, GameData& gd, std::string* err);

namespace {
int records(const EsmFile& esm, const GameData& gd) {
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch, buf;
    for (const Record& r : esm.records()) {
        if (r.type == fourcc("REFR") || r.type == fourcc("ACHR") || r.type == fourcc("LAND") || r.type == fourcc("NAVM") || !esm.subRecords(r, subs, scratch)) continue;
        for (const SubRecord& s : subs) {
            if (s.type != fourcc("MODL") || s.size < 5) continue;
            const std::string path = "meshes\\" + BsaArchive::normalize(std::string(reinterpret_cast<const char*>(s.data), strnlen(reinterpret_cast<const char*>(s.data), s.size)));
            if (path.find("vertib") == std::string::npos) continue;
            NifModel m;
            float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
            size_t tris = 0;
            if (gd.read(path, buf) && loadNif(buf.data(), buf.size(), m))
                for (const NifShape& x : m.shapes) {
                    tris += x.indices.size() / 3;
                    for (size_t v = 0; v < x.positions.size(); ++v) lo[v % 3] = std::min(lo[v % 3], x.positions[v]), hi[v % 3] = std::max(hi[v % 3], x.positions[v]);
                }
            std::printf("%08X %s %-34s %s  %zu tri  x %.0f..%.0f y %.0f..%.0f z %.0f..%.0f\n", r.formId, fourccStr(r.type).c_str(), esm.editorId(r).c_str(), path.c_str(), tris, lo[0], hi[0], lo[1], hi[1],
                        lo[2], hi[2]);
        }
    }
    return 0;
}

// Los triángulos de un modelo, para verlos en otro programa: forma, vértices y coordenadas de la textura
int triangles(const GameData& gd, const char* path) {
    std::vector<uint8_t> bytes;
    NifModel m;
    if (!gd.read(path, bytes) || !loadNif(bytes.data(), bytes.size(), m)) return 1;
    for (size_t s = 0; s < m.shapes.size(); ++s)
        for (size_t i = 0; i < m.shapes[s].indices.size(); ++i) {
            const size_t v = m.shapes[s].indices[i];
            const NifShape& q = m.shapes[s];
            if (i % 3 == 0) std::printf("%zu", s);
            std::printf(" %.2f %.2f %.2f %.4f %.4f", q.positions[v * 3], q.positions[v * 3 + 1], q.positions[v * 3 + 2], q.uvs.empty() ? 0 : q.uvs[v * 2], q.uvs.empty() ? 0 : q.uvs[v * 2 + 1]);
            if (i % 3 == 2) std::puts("");
        }
    return 0;
}

int pieces(const GameData& gd, const char* path) {
    std::vector<uint8_t> buf;
    NifModel m;
    if (!gd.read(BsaArchive::normalize(path), buf) || !loadNif(buf.data(), buf.size(), m)) return std::puts("no se lee"), 1;
    for (const NifShape& x : m.shapes) {
        float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
        for (size_t v = 0; v < x.positions.size(); ++v) lo[v % 3] = std::min(lo[v % 3], x.positions[v]), hi[v % 3] = std::max(hi[v % 3], x.positions[v]);
        const NifNode* n = x.parentNode >= 0 ? &m.nodes[size_t(x.parentNode)] : nullptr;
        std::printf("%-22s %5zu tri  x %.0f..%.0f y %.0f..%.0f z %.0f..%.0f  eje (%.0f %.0f %.0f) mezcla %d alfa %.2f %s\n", x.name.c_str(), x.indices.size() / 3, lo[0], hi[0], lo[1], hi[1], lo[2], hi[2],
                    n ? n->world.t[0] : 0.0f, n ? n->world.t[1] : 0.0f, n ? n->world.t[2] : 0.0f, x.alphaBlend, double(x.materialAlpha), x.diffuse.c_str());
    }
    NifSequences q;
    if (loadNifSequences(buf.data(), buf.size(), q)) {
        for (const auto& a : q.sequences) std::printf("animación %s\n", a.name.c_str());
        for (const auto& a : q.still) std::printf("animación (solo luces) %s\n", a.name.c_str());
    }
    std::vector<FurnitureMarker> seats;
    if (loadFurnitureMarkers(buf.data(), buf.size(), seats)) for (const auto& f : seats) std::printf("asiento %d (%.0f %.0f %.0f) giro %.2f\n", f.id, f.offset[0], f.offset[1], f.offset[2], f.heading);
    return 0;
}

// Cuánto hay que subir y retrasar la cabina para que quepa en el casco: rayos desde dentro de ella, y lo que sobresale
int fit(const GameData& gd) {
    std::vector<uint8_t> buf;
    NifModel out, in;
    if (!gd.read("meshes\\vehicles\\vertibird.nif", buf) || !loadNif(buf.data(), buf.size(), out)) return 1;
    if (!gd.read("meshes\\dlc03\\vehicles\\vertibirdinterior\\dlc03vertibirdinterior01.nif", buf) || !loadNif(buf.data(), buf.size(), in)) return 1;
    // Contorno a lo largo: en cada rebanada de 20, techo, fondo y ancho
    struct Cut { float top = -1e9f, low = 1e9f, wide = 0; };
    const auto cuts = [](const NifModel& m, bool body) {
        std::map<int, Cut> c;
        for (const NifShape& s : m.shapes) {
            if (body && s.name.find("VertibirdBody") == std::string::npos) continue;
            for (size_t t = 0; t + 2 < s.indices.size(); t += 3)
                for (int k = 0; k < 60; ++k) {  // puntos sobre el triángulo
                    const float a = float(k % 8) / 7, b = (1 - a) * float(k / 8) / 7;
                    float p[3];
                    for (int i = 0; i < 3; ++i) p[i] = s.positions[s.indices[t] * 3u + size_t(i)] * (1 - a - b) + s.positions[s.indices[t + 1] * 3u + size_t(i)] * a + s.positions[s.indices[t + 2] * 3u + size_t(i)] * b;
                    Cut& q = c[int(std::floor(p[1] / 10))];
                    if (std::fabs(p[0]) < 30) q.top = std::max(q.top, p[2]), q.low = std::min(q.low, p[2]);
                    q.wide = std::max(q.wide, std::fabs(p[0]));
                }
        }
        return c;
    };
    const auto o = cuts(out, true), i = cuts(in, false);
    for (const auto& [y, c] : o) std::printf("fuera y %4d  techo %4.0f fondo %4.0f ancho %3.0f\n", y * 10, c.top, c.low, c.wide);
    for (const auto& [y, c] : i) std::printf("dentro y %4d  techo %4.0f fondo %4.0f ancho %3.0f\n", y * 10, c.top, c.low, c.wide);
    float best = 1e9f;
    for (int dy = -30; dy <= 30; ++dy) {
        std::vector<float> gap, wide;
        for (const auto& [y, c] : i)
            if (auto it = o.find(y + dy); it != o.end() && c.top > -1e8f && it->second.top > -1e8f) gap.push_back(it->second.top - c.top), wide.push_back(it->second.wide - c.wide);
        if (gap.size() < 35) continue;
        float mean = 0, e = 0, w = 0;
        for (float g : gap) mean += g / float(gap.size());
        for (size_t k = 0; k < gap.size(); ++k) e += std::fabs(gap[k] - mean) / float(gap.size()), w += std::fabs(wide[k]) / float(gap.size());
        if (e + w < best + 6) std::printf("  y %+d: sube %.0f, techo a %.1f, ancho a %.1f\n", dy * 10, mean, e, w);
        best = std::min(best, e + w);
    }
    return 0;
}

int picture(const EsmFile& esm, const GameData& gd, int argc, char** argv) {
    PreviewCamera cam;
    for (int k = 0; k < 3; ++k) cam.pos[k] = float(std::atof(argv[5 + k]));
    cam.heading = float(std::atof(argv[8])) * 0.0174533f, cam.pitch = float(std::atof(argv[9])) * 0.0174533f, cam.fovDeg = 95;
    std::vector<RefPlace> refs;
    for (int i = 10; i < argc; ++i) {
        RefPlace r;
        r.ref = 0xF3009000 + uint32_t(i);
        float turn = 0;
        if (std::sscanf(argv[i], "%x,%f,%f,%f,%f", &r.base, &r.pos[0], &r.pos[1], &r.pos[2], &turn) < 4) return 2;
        r.rot[2] = turn * 0.0174533f;
        refs.push_back(r);
    }
    CellScene sc;
    addPlaced(esm, gd, refs, sc);
    for (float& c : sc.ambientG) c = 0.95f;
    sc.fogColor[0] = 0.25f, sc.fogColor[1] = 0.45f, sc.fogColor[2] = 0.8f;
    std::vector<Image> imgs(sc.textures.size());
    std::vector<uint8_t> buf;
    for (size_t i = 0; i < imgs.size(); ++i)
        if (gd.read(sc.textures[i], buf)) decodeSceneTexture(sc.textures[i], buf, imgs[i], 512);
    std::printf("%zu piezas\n", sc.placements.size());
    return renderPreview(sc, imgs, cam, 800, 500, argv[4]) ? 0 : 1;
}

// Emisoras de mentira, como las da WorldRadio.java
std::string radioId(int i) {
    char s[40];
    std::snprintf(s, sizeof s, "b1201e74-2979-44d8-866e-%012d", i + 1);
    return s;
}
std::string radioList(const std::string& code, int n) {
    static const char* const kNames[] = {"Radio Uno", "Classic Swing FM", "Radio Paradise", "Jazz & Blues 24h", "La Voz de la Montaña", "Радио Джаз", "Une radio avec un nom vraiment très très long 101.5"};
    std::string s = code + "\n";
    for (int i = 0; i < n; ++i) s += radioId(i) + "\t" + kNames[i % 7] + "\t" + (i % 3 ? "128K" : "ES") + "\n";
    return s;
}

int placed(const EsmFile& esm, const GameData& gd, int argc, char** argv) {
    VertibirdModel m;
    std::string err;
    if (!buildVertibird(gd, m, &err)) return std::printf("%s\n", err.c_str()), 1;
    // Lo que para SpaceWarp va con el aparato: los que se sientan y la radio, dentro; el suelo, posado, fuera
    float lo[3], hi[3];
    vertibirdRoom(m, lo, hi);
    int outside = !m.cabin();
    for (const auto& seat : kVertibirdSeats)
        for (int k = 0; k < 3; ++k) outside += seat.eye[k] < lo[k] || seat.eye[k] > hi[k];
    std::printf("cabina de (%.0f %.0f %.0f) a (%.0f %.0f %.0f), %d mal\n", lo[0], lo[1], lo[2], hi[0], hi[1], hi[2], outside + (lo[2] < 20));
    PreviewCamera cam;
    for (int k = 0; k < 3; ++k) cam.pos[k] = float(std::atof(argv[5 + k]));
    cam.heading = float(std::atof(argv[8])) * 0.0174533f, cam.pitch = float(std::atof(argv[9])) * 0.0174533f, cam.fovDeg = 95;
    Vertibird v;
    v.here = true, v.yaw = 3.14159265f;  // el modelo, sin girar
    v.power = argc > 10 ? float(std::atof(argv[10])) : 0, v.tilt = argc > 11 ? float(std::atof(argv[11])) : 0;
    poseVertibird(m, v, cam.pos);
    for (float& c : m.scene.ambientG) c = 0.9f;
    std::vector<Image> imgs(m.scene.textures.size());
    std::vector<uint8_t> buf;
    for (size_t i = 0; i < imgs.size(); ++i)
        if (m.scene.textures[i] == kRadioTexture) {
            CabinRadio r;
            vrtext::Canvas c;
            MenuHits hits;
            r.aboard(true), r.give(radioList("", 40)), r.press({0, 0, 0, 0, MenuHit::kRow, 2}), r.hear(CabinRadio::kOn, "Radio Paradise");
            const MenuHit over{0, 0, 0, 0, MenuHit::kRow, 4};
            r.draw(c, hits, &over);
            imgs[i].width = c.w, imgs[i].height = c.h, imgs[i].rgba = c.px;
        } else if (gd.read(m.scene.textures[i], buf)) decodeSceneTexture(m.scene.textures[i], buf, imgs[i], 512);
        else std::printf("falta %s\n", m.scene.textures[i].c_str());
    size_t tris = 0;
    for (const Placement& p : m.scene.placements) for (const NifShape& s : m.scene.models[size_t(p.model)].shapes) tris += p.hidden ? 0 : s.indices.size() / 3;
    PlayerBody body;
    const bool seat = buildPlayerBody(esm, gd, body, &err) && loadPlayerSeat(gd, vertibirdSeatPose(), body);
    std::printf("%zu piezas, %zu texturas, %zu triángulos; cabina %d; postura %d, ojos en (%.0f %.0f %.0f)\n", m.scene.placements.size(), imgs.size(), tris, m.cabin(), seat, body.seatEye[0], body.seatEye[1], body.seatEye[2]);
    return renderPreview(m.scene, imgs, cam, 800, 500, argv[4]) ? 0 : 1;
}

// El brillo del metal de la nave o de un robot (o de cualquier modelo) a mediodía, al amanecer, de noche y con la linterna
int metal(const GameData& gd, int argc, char** argv) {
    static constexpr struct { const char* name; float ambient[3], sun[3], dir[3]; bool lamp; } kLights[] = {
        {"mediodia", {0.52f, 0.5f, 0.45f}, {0.85f, 0.8f, 0.66f}, {0.2f, -0.28f, 0.94f}, false},
        {"amanecer", {0.38f, 0.36f, 0.34f}, {0.5f, 0.38f, 0.26f}, {0.9f, -0.35f, 0.25f}, false},
        {"noche", {0.2f, 0.22f, 0.24f}, {0.12f, 0.13f, 0.16f}, {-0.5f, -0.4f, 0.77f}, false},
        {"linterna", {0.2f, 0.22f, 0.24f}, {0.12f, 0.13f, 0.16f}, {-0.5f, -0.4f, 0.77f}, true}};
    CellScene sc;
    std::string err;
    if (std::string(argv[5]) == "nave") {
        VertibirdModel m;
        if (!buildVertibird(gd, m, &err)) return std::puts(err.c_str()), 1;
        Vertibird v;
        v.here = true, v.yaw = 3.14159265f;
        const float eye[3] = {600, -900, 170};
        poseVertibird(m, v, eye);
        sc = std::move(m.scene);
    } else {
        std::vector<uint8_t> buf;
        NifModel m;
        if (!gd.read(BsaArchive::normalize(argv[5]), buf) || !loadNif(buf.data(), buf.size(), m)) return std::puts("no se lee"), 1;
        std::vector<int> st;
        for (const NifShape& s : m.shapes) {
            const auto add = [&](const std::string& t) {
                if (t.empty()) return -1;
                const auto it = std::find(sc.textures.begin(), sc.textures.end(), t);
                if (it != sc.textures.end()) return int(it - sc.textures.begin());
                return sc.textures.push_back(t), int(sc.textures.size()) - 1;
            };
            add(s.glow), add(s.relief), st.push_back(add(s.diffuse.empty() || s.diffuse.rfind("textures", 0) == 0 ? BsaArchive::normalize(s.diffuse) : "textures\\" + BsaArchive::normalize(s.diffuse)));
        }
        Placement p{};
        p.m[0] = p.m[5] = p.m[10] = p.m[15] = 1, p.radius = 200;
        sc.models.push_back(std::move(m)), sc.modelKeys.push_back(argv[5]), sc.shapeTexture.push_back(std::move(st)), sc.fxTexture.emplace_back(), sc.modelRig.push_back(-1), sc.placements.push_back(p);
    }
    PreviewCamera cam;
    for (int k = 0; k < 3; ++k) cam.pos[k] = float(std::atof(argv[6 + k]));
    cam.heading = float(std::atof(argv[9])) * 0.0174533f, cam.pitch = float(std::atof(argv[10])) * 0.0174533f, cam.fovDeg = 60;
    for (float& c : sc.fogColor) c = 0.4f;
    std::vector<Image> imgs(sc.textures.size());
    std::vector<uint8_t> buf;
    for (size_t i = 0; i < imgs.size(); ++i) if (gd.read(sc.textures[i], buf)) decodeSceneTexture(sc.textures[i], buf, imgs[i], 512);
    PreviewMirrors mirrors;
    mirrors.load(gd, sc.models);
    setPreviewMirrors(&mirrors);
    PointLight base;
    base.radius = 640, base.colorG[0] = 0.75f, base.colorG[1] = 0.75f, base.colorG[2] = 0.68f;
    bool ok = true;
    for (const auto& l : kLights) {
        for (int k = 0; k < 3; ++k) sc.ambientG[k] = l.ambient[k], sc.directionalG[k] = l.sun[k], sc.directionalDir[k] = l.dir[k];
        sc.spots.clear();
        const float sh = std::sin(cam.heading), ch = std::cos(cam.heading), dir[3] = {sh * std::cos(cam.pitch), ch * std::cos(cam.pitch), std::sin(cam.pitch)};
        const float hand[3] = {cam.pos[0] - ch * 15 + sh * 30, cam.pos[1] + sh * 15 + ch * 30, cam.pos[2] - 25};
        if (l.lamp) sc.spots.push_back(pipBoySpot(base, hand, dir));
        ok = renderPreview(sc, imgs, cam, 560, 420, (std::string(argv[4]) + "_" + l.name + ".png").c_str()) && ok;
    }
    return ok ? 0 : 1;
}

int bad = 0;
void check(bool ok, const char* what) { std::printf("  %s  %s\n", ok ? "bien" : "MAL ", what), bad += !ok; }

// Un mundo de mentira: suelo según una fórmula, y cajas macizas
struct Fake {
    std::function<float(float, float)> land = [](float, float) { return 0.0f; };
    struct Box { float lo[3], hi[3]; };
    std::vector<Box> boxes;
    float water = -1e9f;
    VertibirdWorld world() const {
        VertibirdWorld w;
        w.ready = [](float x, float y) { return std::fabs(x) < 40000 && std::fabs(y) < 40000; };
        w.ground = [this](float x, float y, float top, float bottom, float& z) {
            z = -1e9f;
            if (std::fabs(x) > 42000 || std::fabs(y) > 42000) return false;
            if (const float l = land(x, y); l <= top && l >= bottom) z = l;
            for (const Box& b : boxes) if (x > b.lo[0] && x < b.hi[0] && y > b.lo[1] && y < b.hi[1] && b.hi[2] <= top && b.hi[2] >= bottom) z = std::max(z, b.hi[2]);
            return z > -1e8f;
        };
        w.water = [this](float, float, float, float& z) { z = water; return water > -1e8f; };
        w.ray = [this](const float* o, const float* d, float far) {
            float best = -1;
            for (const Box& b : boxes) {
                float in = 0, out = far;
                for (int k = 0; k < 3; ++k) {
                    if (std::fabs(d[k]) < 1e-6f) { if (o[k] < b.lo[k] || o[k] > b.hi[k]) in = 1e9f; continue; }
                    const float a = (b.lo[k] - o[k]) / d[k], c = (b.hi[k] - o[k]) / d[k];
                    in = std::max(in, std::min(a, c)), out = std::min(out, std::max(a, c));
                }
                if (in <= out && (best < 0 || in < best)) best = in;
            }
            return best;
        };
        return w;
    }
};

struct Trip { float top = -1e9f, fast = 0, jerk = 0, low = 1e9f; Vertibird::Note last = Vertibird::Note::kNone; };
Trip fly(Vertibird& v, const Fake& f, VertibirdInput in, float seconds, float hz = 72) {
    const VertibirdWorld w = f.world();
    Trip t;
    float was[3] = {v.vel[0], v.vel[1], v.vel[2]}, at[3] = {v.pos[0], v.pos[1], v.pos[2]};
    for (int i = 0; i < int(seconds * hz); ++i) {
        const auto n = v.update(in, 1 / hz, w);
        if (n != Vertibird::Note::kNone) t.last = n;
        t.top = std::max(t.top, v.pos[2]), t.fast = std::max(t.fast, std::hypot(v.vel[0], v.vel[1]));
        t.jerk = std::max(t.jerk, std::hypot(v.pos[0] - at[0], v.pos[1] - at[1], v.pos[2] - at[2]) * hz);
        float g;
        if (w.ground(v.pos[0], v.pos[1], v.pos[2] + 400, -1e6f, g)) t.low = std::min(t.low, v.pos[2] - g);
        for (int k = 0; k < 3; ++k) was[k] = v.vel[k], at[k] = v.pos[k];
    }
    return t;
}

int flight() {
    char line[200];
    const float me[3] = {0, 0, 0};
    Fake flat;
    const VertibirdInput up{0, 0, 0, 1}, down{0, 0, 0, -1}, go{1, 0, 0, 0}, none;
    Vertibird v;
    check(v.call(me, 0, flat.world()) && std::hypot(v.pos[0], v.pos[1]) < 1000 && v.pos[1] > 500, "en llano aparece delante");
    const float ahead[2] = {0, 1}, behind[2] = {0, -1};
    float near[3] = {v.pos[0], v.pos[1] - 420, 0};
    check(!v.within(me, ahead) && v.within(near, ahead) && !v.within(near, behind), "se sube de cerca y mirándolo");
    float in[3] = {v.pos[0], v.pos[1], 0};
    v.collide(in);
    check(std::hypot(in[0] - v.pos[0], in[1] - v.pos[1]) > 80, "el casco no se atraviesa andando");
    Trip t = fly(v, flat, up, 5);
    check(!v.flying && v.power == 0, "sin nadie dentro no se mueve");
    v.aboard = true;
    t = fly(v, flat, up, 2);
    check(!v.flying, "las hélices tardan en coger velocidad");
    t = fly(v, flat, up, 5);
    std::snprintf(line, sizeof line, "despega: en 5 s, a %.0f unidades", v.pos[2]);
    check(v.flying && v.pos[2] > 500 && v.pos[2] < 2500, line);
    const float z = v.pos[2];
    t = fly(v, flat, none, 3);
    check(std::fabs(v.vel[2]) < 1 && std::fabs(v.pos[2] - z) < 260, "sin tocar nada se queda quieto en el aire");
    t = fly(v, flat, go, 6);
    std::snprintf(line, sizeof line, "adelante: %.0f u/s, motores echados %.2f", t.fast, v.tilt);
    check(std::fabs(t.fast - Vertibird::kSpeed) < 5 && v.tilt > 0.8f, line);
    const float yaw = v.yaw;
    t = fly(v, flat, {1, 0, 1, 0}, 2);
    check(std::remainder(v.yaw - yaw, 6.2831853f) < -0.8f, "gira a la derecha");
    t = fly(v, flat, none, 5);
    check(std::hypot(v.vel[0], v.vel[1]) < 1, "suelta y se para");
    float out[3];
    t = fly(v, flat, down, 12);
    check(!v.flying && t.last == Vertibird::Note::kLanded && std::fabs(v.pos[2]) < 1, "baja y se posa en el suelo");
    check(v.exitSpot(flat.world(), out) && std::hypot(out[0] - v.pos[0], out[1] - v.pos[1]) > 200, "el piloto baja al lado");
    v.collide(out);
    v.aboard = false;
    float was[2] = {out[0], out[1]};
    v.collide(out);
    check(std::hypot(out[0] - was[0], out[1] - was[1]) < 1, "y fuera del casco");
    fly(v, flat, none, 8);
    check(v.power == 0, "las hélices se paran");

    // Contra un muro alto, de frente, de lado y de espaldas
    Fake wall;
    wall.boxes = {{{-20000, 9000, 0}, {20000, 9400, 9000}}};
    for (int way = 0; way < 4; ++way) {
        Vertibird q;
        q.here = q.aboard = q.flying = true, q.power = 1, q.pos[2] = 900, q.yaw = float(way) * 1.5707963f;
        const VertibirdInput toWall[4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {-1, 0, 0, 0}, {0, -1, 0, 0}};
        t = fly(q, wall, toWall[way], 40);
        const float reach = way % 2 ? 620.0f : 470.0f;
        std::snprintf(line, sizeof line, "muro (%d): se para a %.0f, y mide %.0f", way, 9000 - q.pos[1], reach);
        check(9000 - q.pos[1] > reach - 25 && 9000 - q.pos[1] < reach + 260, line);
        fly(q, wall, {0, 0, 1, 0}, 10);
        check(q.pos[1] < 9000 - 400, "y al girar junto a él no lo atraviesa");
    }
    // Una montaña: la pasa por encima, sin meterse en ella
    Fake hill;
    hill.land = [](float, float y) { return 5000 * std::exp(-(y - 14000) * (y - 14000) / (2 * 3000.0f * 3000.0f)); };
    Vertibird h;
    h.here = h.aboard = h.flying = true, h.power = 1, h.pos[2] = 300;
    t = fly(h, hill, go, 45);
    std::snprintf(line, sizeof line, "montaña: llega a y %.0f, sube a %.0f, lo más cerca del suelo %.0f", h.pos[1], t.top, t.low);
    check(h.pos[1] > 25000 && t.top > 5000 && t.low > 20, line);
    // El borde de lo cargado y del mapa
    t = fly(h, hill, go, 40);
    check(h.pos[1] < 40001, "no sale de lo que está cargado");
    // Agua, cuesta y tejado estrecho: no se posa
    Fake sea;
    sea.land = [](float, float) { return -400.0f; }, sea.water = 0;
    Vertibird s;
    s.here = s.aboard = s.flying = true, s.power = 1, s.pos[2] = 500;
    t = fly(s, sea, down, 10);
    check(s.flying && s.pos[2] > 30 && t.last == Vertibird::Note::kNoRoom, "sobre el agua se queda en el aire");
    Fake slope;
    slope.land = [](float x, float) { return x * 0.6f; };
    Vertibird c;
    c.here = c.aboard = c.flying = true, c.power = 1, c.pos[2] = 800;
    t = fly(c, slope, down, 10);
    check(c.flying && t.last == Vertibird::Note::kNoRoom, "en una cuesta fuerte tampoco");
    Vertibird n;
    check(!n.call(me, 0, sea.world()) && !n.call(me, 0, slope.world()) && !n.here, "ni aparece en el agua ni en la cuesta");
    Fake gentle;
    gentle.land = [](float x, float y) { return x * 0.08f + 6 * std::sin(y * 0.01f); };
    check(n.call(me, 0, gentle.world()), "en una cuesta suave sí");
    // Techo: por debajo de una autopista
    Fake deck;
    deck.boxes = {{{-20000, -20000, 1500}, {20000, 20000, 1700}}};
    Vertibird u;
    u.here = u.aboard = true, u.power = 1;
    t = fly(u, deck, up, 15);
    std::snprintf(line, sizeof line, "bajo un techo a 1500, sube hasta %.0f", t.top);
    check(t.top > 700 && t.top + 400 < 1501, line);
    // Lo mismo a 36 fotogramas
    Vertibird a, b;
    for (Vertibird* x : {&a, &b}) x->here = x->aboard = x->flying = true, x->power = 1, x->pos[2] = 900;
    fly(a, flat, {1, 0.2f, 0.4f, 0.2f}, 8, 90), fly(b, flat, {1, 0.2f, 0.4f, 0.2f}, 8, 36);
    std::snprintf(line, sizeof line, "a 36 y a 90 Hz va igual: se separa %.0f de %.0f", std::hypot(a.pos[0] - b.pos[0], a.pos[1] - b.pos[1]), std::hypot(a.pos[0], a.pos[1]));
    check(std::hypot(a.pos[0] - b.pos[0], a.pos[1] - b.pos[1]) < 250, line);
    {
        // La inclinación: morro abajo al avanzar, se ladea hacia donde gira, y los de delante no lo notan en los ojos
        std::puts("La inclinación");
        Vertibird l;
        l.here = l.flying = l.aboard = true, l.power = 1, l.pos[2] = 3000;
        const auto at = [&](float x, float y, float z) { const float p[3] = {x, y, z}; float o[3]; l.toWorld(p, o); return std::array<float, 3>{o[0] - l.pos[0], o[1] - l.pos[1], o[2] - l.pos[2]}; };
        // En grados: lo que baja el morro, y lo que baja el lado derecho de quien mira al morro
        const auto nose = [&] { return std::asin((at(0, 200, 0)[2] - at(0, -400, 0)[2]) / 600) * 57.2958f; };
        const auto right = [&] { return std::asin((at(300, 0, 0)[2] - at(-300, 0, 0)[2]) / 600) * 57.2958f; };
        float eyes = 0, step = 0, was[2] = {0, 0};
        const auto go = [&](VertibirdInput in, float s) {
            for (int i = 0; i < int(s * 72); ++i) {
                fly(l, Fake(), in, 1.01f / 72);
                for (int k = 0; k < 2; ++k) eyes = std::max(eyes, std::fabs(at(kVertibirdSeats[k].eye[0], kVertibirdSeats[k].eye[1], kVertibirdSeats[k].eye[2])[2] - kVertibirdSeats[k].eye[2]));
                const float now[2] = {nose(), right()};
                for (int k = 0; k < 2; ++k) step = std::max(step, std::fabs(now[k] - was[k]) * 72), was[k] = now[k];
            }
        };
        go({1, 0, 0, 0}, 6);
        const float n = nose(), r0 = right();
        go({1, 0, 1, 0}, 4);
        const float r1 = right();
        go({1, 0, -1, 0}, 5);
        const float r2 = right();
        std::printf("  avanzando, morro %.1f grados abajo; girando a la derecha se ladea %.1f, y a la izquierda %.1f; hasta %.0f grados/s; los ojos se mueven %.1f\n", n, r1, r2, step, eyes);
        check(n > 7 && n < 13 && std::fabs(r0) < 0.5f, "avanzando baja el morro");
        check(r1 > 7 && r1 < 15 && std::fabs(r1 + r2) < 1, "en las curvas se ladea hacia dentro");
        check(step < 25 && eyes < 12, "despacio, y sin mover los ojos de su sitio");
        // El invitado lo deduce de cómo se mueve
        Vertibird g;
        for (int i = 0; i < 72 * 4; ++i) fly(l, Fake(), {1, 0, 1, 0}, 1.01f / 72), g.follow(l.pos, l.yaw, true, 1, l.tilt, 1 / 72.0f);
        check(std::fabs(g.bank - l.bank) < 0.02f && g.tilt == l.tilt, "los invitados lo ven igual de inclinado");
        go({-1, 0, 0, 0}, 5);
        check(nose() < -1.5f, "hacia atrás, el morro arriba");
        go({0, 0, 0, 0}, 6);
        check(std::fabs(nose()) < 0.5f && std::fabs(right()) < 0.5f, "parado en el aire, recto");
        go({0, 0, 0, -1}, 15);
        check(!l.flying && std::fabs(nose()) < 0.1f && std::fabs(right()) < 0.1f, "y posado, plano");
    }
    std::printf("%d mal\n", bad);
    return bad ? 1 : 0;
}

// Las celdas de alrededor de un sitio, como las llevan las gafas
int wasteland(const EsmFile& esm, const GameData& gd, int argc, char** argv) {
    char line[260];
    for (int i = 4; i < argc; ++i) {
        CellScene in;
        std::string err;
        const Door* out = nullptr;
        if (buildCell(esm, gd, argv[i], in, &err))
            for (const Door& d : in.doors) if (d.teleport && !d.destInterior && d.destWorld && !out) out = &d;
        if (!out) { std::snprintf(line, sizeof line, "%s no da al exterior", argv[i]); check(false, line); continue; }
        Worldspace ws;
        if (!ws.open(esm, out->destWorld, &err)) return std::puts(err.c_str()), 1;
        LandTextures tex(esm, gd);
        constexpr int kR = 3;
        const int cx = cellCoord(out->destPos[0]), cy = cellCoord(out->destPos[1]);
        std::map<std::pair<int, int>, std::unique_ptr<ExteriorCell>> cells;
        for (int y = cy - kR; y <= cy + kR; ++y)
            for (int x = cx - kR; x <= cx + kR; ++x) {
                auto c = std::make_unique<ExteriorCell>();
                if (!buildExteriorCell(esm, gd, ws, tex, x, y, true, *c)) continue;
                c->collision.build(c->scene);
                for (NifModel& m : c->scene.models) m = NifModel();  // solo hace falta la colisión
                cells[{x, y}] = std::move(c);
            }
        const auto around = [&](float x, float y, const auto& f) {
            for (int oy = -1; oy <= 1; ++oy) for (int ox = -1; ox <= 1; ++ox)
                if (auto it = cells.find({cellCoord(x) + ox, cellCoord(y) + oy}); it != cells.end()) f(*it->second);
        };
        VertibirdWorld w;
        w.ready = [&](float x, float y) { return cells.count({cellCoord(x), cellCoord(y)}) != 0; };
        w.ground = [&](float x, float y, float top, float bottom, float& z) {
            bool any = false;
            float h;
            around(x, y, [&](ExteriorCell& c) { if (c.collision.groundHeight(x, y, top, any ? z : bottom, h)) z = h, any = true; });
            if (auto it = cells.find({cellCoord(x), cellCoord(y)}); it != cells.end() && it->second->hasLand)
                if (h = it->second->terrain.heightAt(x, y); h <= top && h >= (any ? z : bottom)) z = h, any = true;
            return any;
        };
        w.water = [&](float x, float y, float top, float& z) {
            bool any = false;
            float h;
            around(x, y, [&](ExteriorCell& c) { if (c.collision.waterAt(x, y, top, h) && (!any || h > z)) z = h, any = true; });
            return any;
        };
        w.ray = [&](const float* o, const float* d, float far) {
            float best = -1;
            around(o[0], o[1], [&](ExteriorCell& c) { CollisionWorld::RayHit hit; if (c.collision.raycast(o, d, best < 0 ? far : best, hit)) best = hit.t; });
            return best;
        };
        Vertibird v;
        const auto t0 = std::chrono::steady_clock::now();
        const bool here = v.call(out->destPos, -out->destRot[2], w);
        const double ask = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        std::snprintf(line, sizeof line, "%s: llega a (%.0f %.0f %.0f), a %.0f de la puerta; buscarlo, %.1f ms", argv[i], v.pos[0], v.pos[1], v.pos[2], std::hypot(v.pos[0] - out->destPos[0], v.pos[1] - out->destPos[1]), ask);
        if (!here) { std::printf("  --    %s: sin terreno llano cerca\n", argv[i]); continue; }
        check(here, line);
        float feet[3];
        check(v.exitSpot(w, feet), "y hay sitio para bajar");
        // Ocho vuelos, uno en cada dirección, y a posarse donde se pueda
        int stuck = 0, landed = 0, through = 0;
        double spent = 0, worst = 0;
        long steps = 0;
        float farthest = 0;
        for (int k = 0; k < 8; ++k) {
            Vertibird q = v;
            q.aboard = true, q.power = 1, q.yaw = float(k) * 0.7853982f;
            const auto go = [&](VertibirdInput in, float s) {
                for (int n = 0; n < int(s * 72); ++n) {
                    const float was[3] = {q.pos[0], q.pos[1], q.pos[2]};
                    const auto a = std::chrono::steady_clock::now();
                    q.update(in, 1 / 72.0f, w);
                    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - a).count();
                    spent += ms, worst = std::max(worst, ms), ++steps;
                    // ¿Hay algo entre el centro de antes y el de ahora, a media altura?
                    float d[3] = {q.pos[0] - was[0], q.pos[1] - was[1], q.pos[2] - was[2]};
                    const float far = std::hypot(d[0], d[1], d[2]);
                    if (far < 0.01f) continue;
                    for (float& c : d) c /= far;
                    const float o[3] = {was[0], was[1], was[2] + 230};
                    through += w.ray(o, d, far) >= 0;
                    if (auto it = cells.find({cellCoord(q.pos[0]), cellCoord(q.pos[1])}); it != cells.end() && it->second->hasLand) through += it->second->terrain.heightAt(q.pos[0], q.pos[1]) > q.pos[2] + 60;
                }
            };
            go({0, 0, 0, 1}, 2.5f), go({1, 0, 0, 0}, 6), go({1, 0, 0.5f, 0}, 3), go({}, 3);
            const float gone = std::hypot(q.pos[0] - v.pos[0], q.pos[1] - v.pos[1]);
            farthest = std::max(farthest, gone), stuck += gone < 800;
            go({0, 0, 0, -1}, 15);
            for (int tries = 0; tries < 4 && q.flying; ++tries) go({0.4f, 0, 0.3f, 0.2f}, 4), go({0, 0, 0, -1}, 9);
            landed += !q.flying;
        }
        std::snprintf(line, sizeof line, "  8 vuelos: hasta %.0f unidades, %d sin salir, %d posados, %d cruces de pared; %.3f ms de media por fotograma, %.2f el peor", farthest, stuck, landed, through, spent / double(steps), worst);
        check(!through && stuck <= 2 && landed >= 5, line);
    }
    std::printf("%d mal\n", bad);
    return bad ? 1 : 0;
}
}  // namespace

// La pantalla de la radio: lo que se señala desde cada asiento es lo que se elige, y la elección llega a los demás
int radio() {
    std::puts("La radio del Vertibird");
    CabinRadio r;
    std::vector<std::string> asked, played;
    r.look = [&](const std::string& c) { asked.push_back(c); };
    r.play = [&](const std::string& i) { played.push_back(i); };
    vrtext::Canvas c;
    MenuHits hits;
    r.aboard(true);
    check(asked.size() == 1 && asked[0].empty() && played.empty(), "al subir pide las más oídas y no suena nada");
    r.give(radioList("ES", 5));
    r.draw(c, hits, nullptr);
    const auto rows = [&] { return std::count_if(hits.all.begin(), hits.all.end(), [](const MenuHit& h) { return h.kind == MenuHit::kRow; }); };
    check(!rows(), "la lista de otro país no vale");
    r.give(radioList("", 40));
    check(r.draw(c, hits, nullptr) && rows() == CabinRadio::kRows && !r.draw(c, hits, nullptr), "sale la lista, y solo se pinta al cambiar");
    // Desde los dos asientos, con el aparato girado, señalar cada zona y pulsarla
    int wrong = 0, clicks = 0, out = 0;
    for (int seat = 0; seat < 2; ++seat)
        for (float yaw : {0.0f, 1.3f, -2.6f}) {
            Vertibird v;
            v.here = true, v.yaw = yaw, v.pos[0] = 5000, v.pos[1] = -3000, v.pos[2] = 900;
            const auto metres = [&](const float w[3], float o[3]) { o[0] = (w[0] - v.pos[0]) / 70, o[1] = (w[2] - v.pos[2]) / 70, o[2] = -(w[1] - v.pos[1]) / 70; };
            float mw[3], rw[3], tw[3], ew[3], mid[3], right[3], top[3], eye[3], model[16];
            v.tilt = yaw * 0.5f, v.bank = yaw * 0.1f;  // inclinado también
            v.radioScreen(mw, rw, tw), v.toWorld(kVertibirdSeats[seat].eye, ew);
            metres(mw, mid), metres(rw, right), metres(tw, top), metres(ew, eye);
            radioPanel(mid, right, top, model);
            MenuPointer p;
            MenuPointer::Panel panel;
            panel.id = &r, panel.model = model, panel.hits = &hits, panel.halfW = kRadioWide / 2 / 70, panel.halfH = kRadioHigh / 2 / 70;
            // La derecha del panel tiene que ser la derecha de quien mira
            const float look[3] = {mid[0] - eye[0], mid[1] - eye[1], mid[2] - eye[2]};
            if (look[2] * (right[0] - mid[0]) - look[0] * (right[2] - mid[2]) > 0) ++wrong;
            for (const MenuHit& h : hits.all) {
                MenuPointer::Ray ray;
                ray.valid = true;
                const float x = ((h.x0 + h.x1) / 2 - 0.5f) * 2 * panel.halfW, y = (0.5f - (h.y0 + h.y1) / 2) * 2 * panel.halfH;
                for (int k = 0; k < 3; ++k) ray.from[k] = eye[k], ray.dir[k] = mid[k] + model[k] * x + model[4 + k] * y - eye[k];
                ray.from[1] -= 0.3f, ray.dir[1] += 0.3f;  // de la mano, no de los ojos
                const float l = std::sqrt(ray.dir[0] * ray.dir[0] + ray.dir[1] * ray.dir[1] + ray.dir[2] * ray.dir[2]);
                for (float& d : ray.dir) d /= l;
                int got = 0;
                for (int t = 0; t < 60; ++t) {
                    ray.press = t > 30 && t < 40;
                    const MenuPointer::Out o = p.update(1.0f / 72, ray, panel);
                    if (o.click) ++got, wrong += o.hit.kind != h.kind || o.hit.index != h.index;
                }
                clicks += got, wrong += got != 1;
            }
            MenuPointer::Ray away;
            away.valid = true, away.from[0] = eye[0], away.from[1] = eye[1], away.from[2] = eye[2], away.dir[1] = 1, away.dir[2] = 0;
            out += p.update(1.0f / 72, away, panel).on;
        }
    check(!wrong && clicks == 6 * int(hits.all.size()) && !out, "desde los dos asientos se pulsa justo lo que se señala");
    const auto row = [&](int i) { return r.press({0, 0, 0, 0, MenuHit::kRow, i}); };
    const auto button = [&](int i) { return r.press({0, 0, 0, 0, MenuHit::kButton, i}); };
    row(3);
    check(played.size() == 1 && played[0] == radioId(3) && r.tuned().stamp == 1, "elegir una la pone");
    r.hear(CabinRadio::kOn, ""), row(3);
    check(played.back().empty() && !r.tuned().on() && r.tuned().stamp == 2, "y otra vez, la apaga");
    row(5), r.hear(CabinRadio::kFailed, ""), row(5);
    check(played.size() == 4 && played[2] == played[3], "una que no sonaba se vuelve a intentar");
    r.scroll(1000), r.draw(c, hits, nullptr);
    check(rows() == 5, "se llega al final de la lista");
    button(0), r.give("?\nES\tSpain\t900\nJP\tJapan\t300\n"), row(1);
    check(asked.size() == 3 && asked[1] == "?" && asked[2] == "JP", "por países");
    r.give("JP\n!");
    for (int i = 0; i < 11 * 72; ++i) r.update(1.0f / 72);
    check(asked.size() == 4 && asked[3] == "JP", "sin internet, lo intenta otra vez al rato");
    for (int i = 0; i < 20; ++i) button(4);
    const float low = r.volume();
    for (int i = 0; i < 20; ++i) button(5);
    check(low == 0 && r.volume() == 1, "el volumen, de nada a todo");
    // Entre los que van a bordo
    CabinRadio a, b;
    std::string heard;
    b.play = [&](const std::string& i) { heard = i; };
    a.aboard(true), a.give(radioList("", 9)), a.press({0, 0, 0, 0, MenuHit::kRow, 7});
    check(b.adopt(a.tuned()) && heard.empty(), "quien no va a bordo no la oye");
    b.aboard(true);
    check(heard == radioId(7) && !b.adopt(a.tuned()), "al subir, la que hay puesta");
    b.give(radioList("", 9)), b.press({0, 0, 0, 0, MenuHit::kRow, 1});
    check(a.adopt(b.tuned()) && a.tuned().id() == radioId(1) && !b.adopt(a.tuned()), "el copiloto la cambia para los dos");
    a.press({0, 0, 0, 0, MenuHit::kRow, 2}), b.press({0, 0, 0, 0, MenuHit::kRow, 4});
    const f3net::Radio x = a.tuned(), y = b.tuned();
    a.adopt(y), b.adopt(x);
    check(a.tuned().id() == b.tuned().id(), "eligiendo los dos a la vez, acaban con la misma");
    b.aboard(false);
    check(heard.empty(), "al bajar se calla");
    b.forget(), b.aboard(true);
    check(!b.tuned().stamp && heard.empty(), "en otra partida empieza apagada");
    std::printf(bad ? "%d fallos\n" : "todo bien\n", bad);
    return bad ? 1 : 0;
}

int vertibirdCommand(int argc, char** argv) {
    if (argc < 4) return 2;
    if (std::string(argv[3]) == "vuelo") return flight();
    if (std::string(argv[3]) == "radio") return radio();
    EsmFile esm;
    GameData gd;
    std::string err;
    if (!loadGame(esm, argv[2], &err) || !openGameData(esm, argv[2], gd, &err)) return std::printf("%s\n", err.c_str()), 2;
    const std::string what = argv[3];
    if (what == "fichas") return records(esm, gd);
    if (what == "yermo" && argc > 4) return wasteland(esm, gd, argc, argv);
    if (what == "metal" && argc > 10) return metal(gd, argc, argv);
    if (what == "puesto" && argc > 9) return placed(esm, gd, argc, argv);
    if (what == "encaje") return fit(gd);
    if (what == "triangulos" && argc > 4) return triangles(gd, argv[4]);
    if (what == "nodos" && argc > 4) return pieces(gd, argv[4]);
    if (what == "piezas" && argc > 10) return picture(esm, gd, argc, argv);
    return 2;
}
