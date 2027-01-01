// f3info vertibird <Data> fichas                 los registros del juego con un modelo de Vertibird, y lo que miden
//                         nodos <modelo.nif>     sus piezas, con su nodo, sus medidas y sus animaciones
//                         triangulos <modelo.nif>
//                         vuelo                  despega, frena ante un muro, pasa una montaña, se posa y baja el piloto
//                         yermo <celda>...       lo mismo en el Yermo de verdad, a la puerta de esas celdas interiores
//                         puesto <salida.png> <x> <y> <z> <rumbo> <inclinación> [hélices 0-1] [motores rad]   el que se pilota, desde ahí
//                         horizonte <x> <y> <z> <rumbo>...   lo que se pinta volando y lo que se ve por las ventanas
//                         piezas <salida.png> <x> <y> <z> <rumbo> <inclinación> <ficha,x,y,z[,giro]>...   juntas, desde ahí (grados)
#include <algorithm>
#include <array>
#include <cmath>
#include <deque>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <chrono>
#include <map>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "data/bsa.h"
#include "data/esm.h"
#include "data/game_files.h"
#include "data/nif.h"
#include "frustum.h"
#include "preview.h"
#include "world/far_test.h"
#include "world/cell.h"
#include "world/collision.h"
#include "world/exterior.h"
#include "world/occlusion.h"
#include "world/player_body.h"
#include "world/spot.h"
#include "world/cabin_radio.h"
#include "world/navmesh.h"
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
            r.more = [] {};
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

// El borde del mapa: a pie no se pasa, y volando se vuelve
int border(const EsmFile& esm) {
    char line[260];
    std::printf("El juego dice: %s\n", borderMessage(esm).c_str());
    const Record* look = esm.byEditorId("DLC4Pointlookout");
    for (const uint32_t world : {0x3Cu, look ? look->formId : 0u, 0x0A74u, 0x18DE6u}) {
        Worldspace ws;
        if (!world || !ws.open(esm, world, nullptr)) continue;
        const MapBorder &foot = ws.border(), &air = ws.airBorder();
        const std::vector<float>& p = air.points();
        std::printf("%s: %s, %d puntos\n", ws.editorId().c_str(), foot.any() ? "con borde del juego" : "sin borde a pie", int(p.size() / 2));
        check(air.any() && (world == 0x3C || (look && world == look->formId)) == foot.any(), "cada mundo con el suyo");
        // A pie: desde cerca de cada lado, hacia fuera en todas las direcciones, a distintos fotogramas
        int out = 0, held = 0, lost = 0, tries = 0, jumps = 0;
        double ms = 0;
        float least = 1e9f;
        if (foot.any())
            for (size_t i = 0, j = p.size() - 2; i < p.size(); j = i, i += 2)
                for (int k = 0; k < 24; ++k) {
                    float in[2], at[2] = {p[j] + (p[i] - p[j]) * (float(k % 6) + 0.5f) / 6, p[j + 1] + (p[i + 1] - p[j + 1]) * (float(k % 6) + 0.5f) / 6};
                    foot.gap(at[0], at[1], in);
                    at[0] += in[0] * 60, at[1] += in[1] * 60;
                    if (!foot.inside(at[0], at[1])) continue;
                    ++tries;
                    const float a = std::atan2(-in[1], -in[0]) + (float(k / 6) - 1.5f) * 0.8f, step = k & 1 ? 6.0f : 40.0f;
                    const float start[2] = {at[0], at[1]};
                    bool stopped = false;
                    const auto t0 = std::chrono::steady_clock::now();
                    for (int n = 0; n < 200; ++n) {
                        float to[2] = {at[0] + std::cos(a) * step, at[1] + std::sin(a) * step};
                        stopped |= foot.hold(at, to);
                        out += !foot.inside(to[0], to[1]);
                        jumps += std::hypot(to[0] - at[0], to[1] - at[1]) > step + 4;
                        at[0] = to[0], at[1] = to[1];
                    }
                    ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
                    held += stopped;
                    if (k / 6 == 0 || k / 6 == 3) least = std::min(least, std::hypot(at[0] - start[0], at[1] - start[1]));
                    // Y quien ya estaba lejos, fuera, puede volver pero no alejarse
                    float far[2] = {start[0] - in[0] * 3000, start[1] - in[1] * 3000};
                    if (foot.inside(far[0], far[1])) continue;
                    float away[2] = {far[0] - in[0] * 50, far[1] - in[1] * 50};
                    foot.hold(far, away);
                    lost += std::hypot(away[0] - far[0], away[1] - far[1]) > 1;
                    for (int n = 0; n < 80; ++n) { float to[2] = {far[0] + in[0] * 50, far[1] + in[1] * 50}; foot.hold(far, to); far[0] = to[0], far[1] = to[1]; }
                    lost += !foot.inside(far[0], far[1]);
                }
        if (foot.any()) {
            std::snprintf(line, sizeof line, "a pie: %d salidas, %d paradas, %d pasos fuera, %d saltos, %d perdidos; de refilón se sigue al menos %.0f; %.4f ms por paso", tries, held, out, jumps, lost, least, ms / std::max(1, tries) / 200);
            check(tries > 100 && held >= tries * 98 / 100 && !out && !jumps && !lost, line);
        }
        // Volando a toda marcha hacia cada lado, con el piloto empeñado en seguir
        VertibirdWorld w = Fake().world();
        w.ready = [](float, float) { return true; };
        w.ground = [](float, float, float top, float bottom, float& z) { return z = 0, top >= 0 && bottom <= 0; };
        w.ray = [](const float*, const float*, float) { return -1.0f; };
        w.water = nullptr;
        w.gap = [&](float x, float y, float* in) { return air.gap(x, y, in); };
        w.walked = [&](float x, float y) { return air.inside(x, y); };
        int flights = 0, back = 0, flips = 0, grounded = 0;
        float worst = 1e9f, longest = 0, spin = 0;
        for (size_t i = 0, j = p.size() - 2; i < p.size(); j = i, i += 2)
            for (int k = 0; k < 15; ++k) {
                float in[2];
                const float mid[2] = {p[j] + (p[i] - p[j]) * (float(k % 3) + 0.5f) / 3, p[j + 1] + (p[i + 1] - p[j + 1]) * (float(k % 3) + 0.5f) / 3};
                air.gap(mid[0], mid[1], in);
                Vertibird v;
                v.here = v.aboard = v.flying = true, v.power = 1, v.pos[2] = 2500;
                v.pos[0] = mid[0] + in[0] * 7000, v.pos[1] = mid[1] + in[1] * 7000;
                if (!air.inside(v.pos[0], v.pos[1])) continue;
                v.yaw = std::atan2(in[0], -in[1]) + (float(k / 3) - 2) * 0.55f;
                bool was = false, home = false;
                float since = 0, lastTurn = 0;
                int changes = 0;
                for (int n = 0; n < 72 * 60 || (was && since < 25); ++n) {
                    v.update({1, 0, 0, 0}, 1 / 72.0f, w);
                    worst = std::min(worst, air.gap(v.pos[0], v.pos[1]));
                    spin = std::max(spin, std::fabs(v.turning));
                    if (v.homing != 0) {
                        since += 1 / 72.0f;
                        if (v.turning * lastTurn < 0 && std::fabs(v.turning) > 0.05f) ++changes;
                        if (std::fabs(v.turning) > 0.05f) lastTurn = v.turning;
                        was = true;
                    } else if (was) { home = true; break; }
                }
                if (!was) continue;  // ha ido a lo largo, sin llegar al borde
                ++flights;
                back += home, flips += changes > 1, longest = std::max(longest, since);
                // Posarse fuera, nunca
                Vertibird o;
                o.here = o.aboard = o.flying = true, o.power = 1, o.pos[2] = 200, o.pos[0] = mid[0] - in[0] * 1500, o.pos[1] = mid[1] - in[1] * 1500;
                if (air.inside(o.pos[0], o.pos[1])) continue;
                for (int n = 0; n < 72 * 40 && o.flying; ++n) o.update({0, 0, 0, -1}, 1 / 72.0f, w);
                grounded += !air.inside(o.pos[0], o.pos[1]);
            }
        std::snprintf(line, sizeof line, "volando: %d de %d vuelven, lo más lejos %.0f fuera, hasta %.1f s, giro %.2f rad/s, %d indecisos, %d fuera al final", back, flights, -worst, longest, spin, flips, grounded);
        check(flights && back == flights && worst > -1200 && longest < 25 && !flips && !grounded, line);
    }
    std::printf("%d mal\n", bad);
    return bad ? 1 : 0;
}

// Las celdas de alrededor de un sitio, como las llevan las gafas
struct Around {
    std::map<std::pair<int, int>, std::unique_ptr<ExteriorCell>> cells;
    Around(const EsmFile& esm, const GameData& gd, const Worldspace& ws, float x0, float y0, int reach) {
        LandTextures tex(esm, gd);
        const int cx = cellCoord(x0), cy = cellCoord(y0);
        for (int y = cy - reach; y <= cy + reach; ++y)
            for (int x = cx - reach; x <= cx + reach; ++x) {
                auto c = std::make_unique<ExteriorCell>();
                if (!buildExteriorCell(esm, gd, ws, tex, x, y, true, *c)) continue;
                c->collision.build(c->scene);
                for (NifModel& m : c->scene.models) m = NifModel();  // solo hace falta la colisión
                cells[{x, y}] = std::move(c);
            }
    }
    VertibirdWorld world(const Worldspace& ws) const {
        const auto around = [this](float x, float y, const auto& f) {
            for (int oy = -1; oy <= 1; ++oy) for (int ox = -1; ox <= 1; ++ox)
                if (auto it = cells.find({cellCoord(x) + ox, cellCoord(y) + oy}); it != cells.end()) f(*it->second);
        };
        VertibirdWorld w;
        w.ready = [this](float x, float y) { return cells.count({cellCoord(x), cellCoord(y)}) != 0; };
        w.ground = [this, around](float x, float y, float top, float bottom, float& z) {
            bool any = false;
            float h;
            around(x, y, [&](ExteriorCell& c) { if (c.collision.groundHeight(x, y, top, any ? z : bottom, h)) z = h, any = true; });
            if (auto it = cells.find({cellCoord(x), cellCoord(y)}); it != cells.end() && it->second->hasLand)
                if (h = it->second->terrain.heightAt(x, y); h <= top && h >= (any ? z : bottom)) z = h, any = true;
            return any;
        };
        w.water = [this, around](float x, float y, float top, float& z) {
            bool any = false;
            float h;
            around(x, y, [&](ExteriorCell& c) { if (c.collision.waterAt(x, y, top, h) && (!any || h > z)) z = h, any = true; });
            return any;
        };
        w.ray = [this, around](const float* o, const float* d, float far) {
            float best = -1;
            around(o[0], o[1], [&](ExteriorCell& c) { CollisionWorld::RayHit hit; if (c.collision.raycast(o, d, best < 0 ? far : best, hit)) best = hit.t; });
            return best;
        };
        w.gap = [&ws](float x, float y, float* in) { return ws.airBorder().gap(x, y, in); };
        w.walked = [&ws](float x, float y) { return ws.landing(x, y); };
        return w;
    }
};

// Se llega andando de un punto a otro por las mallas del juego
bool onFoot(NavWorld& nav, const Worldspace& ws, const float a[3], const float b[3]) {
    std::vector<uint32_t> cells;
    for (int y = -2; y <= 2; ++y) for (int x = -2; x <= 2; ++x)
        if (const auto* c = ws.cell(cellCoord(b[0]) + x, cellCoord(b[1]) + y); c && c->cell) cells.push_back(c->cell->formId);
    const auto p = nav.locate(cells, a, 400), q = nav.locate(cells, b, 900);
    std::vector<NavPoint> way;
    bool complete = false;
    return p && q && nav.path(p, q, way, complete, 60000) && complete;
}
// Sale volando en ocho direcciones: cuántas llegan a más de far
int flyOut(const Vertibird& v, const VertibirdWorld& w, float far) {
    int out = 0;
    for (int k = 0; k < 8; ++k) {
        Vertibird q = v;
        q.aboard = true, q.power = 1;
        const float heading = float(k) * 0.7853982f;
        for (int n = 0; n < 36 * 30 && std::hypot(q.pos[0] - v.pos[0], q.pos[1] - v.pos[1]) < far; ++n) {
            const float off = std::remainder(heading - q.yaw, 6.2831853f);
            q.update({n > 36 * 5 && std::fabs(off) < 0.5f ? 1.0f : 0.0f, 0, std::clamp(-2 * off, -1.0f, 1.0f), n < 36 * 7 ? 1.0f : 0.0f}, 1 / 36.0f, w);
        }
        out += std::hypot(q.pos[0] - v.pos[0], q.pos[1] - v.pos[1]) >= far;
    }
    return out;
}

// Nada en el hueco que ocupa con las hélices: ni coches debajo ni vallas contra las alas
bool roomy(const Vertibird& v, const VertibirdWorld& w) {
    for (float x = -660; x <= 660; x += 55)
        for (float y = -560; y <= 560; y += 55) {
            if (std::hypot(x, y) > 680) continue;
            const float local[3] = {x, y, 0};
            float p[3], h;
            v.toWorld(local, p);
            if (!w.ground(p[0], p[1], v.pos[2] + 900, v.pos[2] - 400, h) || h > v.pos[2] + 65) return false;
        }
    for (const float up : {70.0f, 130.0f, 250.0f, 420.0f})
        for (int k = 0; k < 24; ++k) {
            const float o[3] = {v.pos[0], v.pos[1], v.pos[2] + up}, d[3] = {std::cos(float(k) * 0.2617994f), std::sin(float(k) * 0.2617994f), 0};
            if (w.ray(o, d, 680) >= 0) return false;
        }
    return true;
}

// Dónde se puede dejar uno aparcado cerca de un sitio: f3info vertibird <Data> sitios <nombre:x:y:z:radio>...
int places(const EsmFile& esm, const GameData& gd, int argc, char** argv) {
    Worldspace ws;
    std::string err;
    if (!ws.open(esm, 0x3C, &err)) return std::puts(err.c_str()), 1;
    NavWorld nav(esm);
    for (int i = 4; i < argc; ++i) {
        char name[64] = {};
        float at[3] = {}, reach = 0;
        if (std::sscanf(argv[i], "%63[^:]:%f:%f:%f:%f", name, &at[0], &at[1], &at[2], &reach) < 4) continue;
        const Around a(esm, gd, ws, at[0], at[1], 3);
        const VertibirdWorld w = a.world(ws);
        // Alrededor del marcador, sin taparlo; cuenta que se pueda bajar, llegar andando y despegar, y que no haya nada debajo ni al lado
        struct Spot { float pos[3], yaw, far, rise, over; };
        std::vector<Spot> spots;
        for (float out = reach > 0 ? reach : 1500; out < 4200 && spots.size() < 12; out += 300)
            for (int k = 0; k < 24; ++k) {
                const float turn = float(k) * 0.2617994f, x = at[0] + out * std::cos(turn), y = at[1] + out * std::sin(turn);
                float h, rest;
                if (!w.ground(x, y, at[2] + 1200, at[2] - 1500, h)) continue;
                for (int q = 0; q < 8; ++q) {
                    Vertibird v;
                    float feet[3];
                    v.here = true, v.yaw = float(q) * 0.7853982f, v.pos[0] = x, v.pos[1] = y, v.pos[2] = h;
                    if (!v.landable(w, x, y, h, rest)) continue;
                    v.pos[2] = rest;
                    const auto land = a.cells.find({cellCoord(x), cellCoord(y)});
                    const float over = land != a.cells.end() && land->second->hasLand ? rest - land->second->terrain.heightAt(x, y) : 0;
                    if (std::fabs(over) > 80 || !roomy(v, w) || !v.exitSpot(w, feet)) continue;
                    Vertibird up = v;
                    up.aboard = true, up.power = 1;
                    for (int n = 0; n < 36 * 8; ++n) up.update({0, 0, 0, 1}, 1 / 36.0f, w);
                    if (up.pos[2] - v.pos[2] < 3000 || !onFoot(nav, ws, feet, at)) continue;
                    spots.push_back({{x, y, rest}, std::remainder(v.yaw, 6.2831853f), out, up.pos[2] - rest, over});
                    break;
                }
            }
        std::sort(spots.begin(), spots.end(), [](const Spot& p, const Spot& q) { return p.far < q.far; });
        std::printf("%s: %d\n", name, int(spots.size()));
        for (size_t k = 0; k < spots.size() && k < 6; ++k) std::printf("   %.0f, %.0f, %.0f, %.3f  a %.0f m, sobre el terreno %.0f, sale en %d de 8\n", spots[k].pos[0], spots[k].pos[1], spots[k].pos[2], spots[k].yaw, spots[k].far / 70, spots[k].over, [&] { Vertibird v; v.here = true, v.yaw = spots[k].yaw; std::memcpy(v.pos, spots[k].pos, sizeof v.pos); return flyOut(v, w, 9000); }());
    }
    return 0;
}

// Los de kVertibirdSpots: en suelo firme, con sitio para bajar, se llega andando y se sale volando. Del número a al b
int parked(const EsmFile& esm, const GameData& gd, int a, int b) {
    Worldspace ws;
    std::string err;
    char line[260];
    if (!ws.open(esm, VertibirdFleet::kWasteland, &err)) return std::puts(err.c_str()), 1;
    check(ws.editorId() == "Wasteland" && ws.border().any(), "todos en el Yermo, que es un solo mapa abierto");
    const VertibirdFleet fleet;
    NavWorld nav(esm);
    for (int i = std::max(1, a); i <= b && i < VertibirdFleet::kCount; ++i) {
        Vertibird v;
        v.park(fleet.at(i));
        const Around near(esm, gd, ws, v.pos[0], v.pos[1], 3);
        const VertibirdWorld w = near.world(ws);
        float rest = 1e9f, feet[3] = {0, 0, 0};
        const bool firm = v.landable(w, v.pos[0], v.pos[1], v.pos[2], rest) && std::fabs(rest - v.pos[2]) < 6 && roomy(v, w), room = v.exitSpot(w, feet);
        // Andando: desde donde se baja, al menos a 60 metros por algún lado
        int ways = 0;
        for (int k = 0; k < 8; ++k) {
            float to[3] = {v.pos[0] + 4200 * std::cos(float(k) * 0.7853982f), v.pos[1] + 4200 * std::sin(float(k) * 0.7853982f), v.pos[2]};
            if (float h; w.ground(to[0], to[1], v.pos[2] + 3000, v.pos[2] - 4000, h)) to[2] = h;
            ways += room && onFoot(nav, ws, feet, to);
        }
        const int out = flyOut(v, w, 9000), other = fleet.nearest(VertibirdFleet::kWasteland, v.pos, 1e9f, i);
        const float apart = std::hypot(fleet.at(other).pos[0] - v.pos[0], fleet.at(other).pos[1] - v.pos[1]);
        std::snprintf(line, sizeof line, "%s: a %.0f de su altura, %s, andando por %d lados, volando por %d de 8, a %.0f m del borde y %.0f m del siguiente", kVertibirdSpots[i - 1].place, rest - v.pos[2],
                      room ? "se puede bajar" : "sin sitio para bajar", ways, out, ws.border().gap(v.pos[0], v.pos[1]) / 70, apart / 70);
        check(firm && room && ways >= 3 && out >= 6 && ws.border().gap(v.pos[0], v.pos[1]) > 2000 && apart > 14000, line);
    }
    std::printf("%d mal\n", bad);
    return bad ? 1 : 0;
}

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
        const Around near(esm, gd, ws, out->destPos[0], out->destPos[1], 3);
        const auto& cells = near.cells;
        const VertibirdWorld w = near.world(ws);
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
    {
        CabinRadio m;
        MenuHits h;
        int opened = 0;
        m.more = [&] { ++opened; };
        m.aboard(true), m.give(radioList("", 9)), m.draw(c, h, nullptr);
        const auto last = [&] { int n = -1; for (const MenuHit& x : h.all) if (x.kind == MenuHit::kRow) n = std::max(n, x.index); return n; };
        int over = 0;
        for (const MenuHit& x : h.all) for (const MenuHit& y : h.all) over += &x != &y && x.x0 < y.x1 - 1e-4f && y.x0 < x.x1 - 1e-4f && x.y0 < y.y1 - 1e-4f && y.y0 < x.y1 - 1e-4f;
        const int first = last();
        for (const MenuHit& x : h.all) if (x.kind == MenuHit::kButton && x.index == CabinRadio::kMore) m.press(x);
        m.scroll(1000), m.draw(c, h, nullptr);
        check(first == CabinRadio::kRows - 2 && last() == 8 && opened == 1 && !over, "con el botón de asientos y armario, una emisora menos por página, y se llega a todas");
    }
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

// Qué parte de lo que se pinta volando se ve por las ventanas, y cuánto costaría llegar más lejos
// horizonte <x> <y> <z> <rumbo>...   (grados, como playerYaw: 0 al norte y crece hacia el oeste)
int horizon(const EsmFile& esm, const GameData& gd, int argc, char** argv) {
    VertibirdModel m;
    std::string err;
    if (!buildVertibird(gd, m, &err) || !m.cabin()) return std::puts("sin cabina"), 1;
    {
        // De dónde se ve cada cosa: la cabina, solo desde los asientos; por fuera, rodeándolo a pie hasta donde deja, solo el casco
        using V = VertibirdModel;
        Vertibird still;
        still.here = true, still.yaw = 0.7f, still.pos[0] = 900, still.pos[1] = -400, still.pos[2] = 50;
        const auto seen = [&](int k) { return m.part[k] >= 0 && !m.scene.placements[size_t(m.part[k])].hidden; };
        const auto rooms = [&] { return seen(V::kCabin) + seen(V::kSeats) + seen(V::kThings) + seen(V::kScreen); };
        int seats = 0, around = 0, both = 0;
        for (const auto& s : kVertibirdSeats) {
            float eye[3];
            still.toWorld(s.eye, eye), poseVertibird(m, still, eye);
            seats += rooms() == 4 && !seen(V::kHull);
        }
        for (int x = -700; x <= 700; x += 35)
            for (int y = -900; y <= 900; y += 35)
                for (const int tall : {70, 120, 135}) {
                    float feet[3] = {still.pos[0] + float(x), still.pos[1] + float(y), still.pos[2]};
                    still.collide(feet);
                    const float eye[3] = {feet[0], feet[1], feet[2] + float(tall)};
                    poseVertibird(m, still, eye);
                    ++around, both += rooms() > 0 || !seen(V::kHull);
                }
        std::printf("  desde los asientos %d de %zu; a pie, %d sitios y %d mal\n", seats, std::size(kVertibirdSeats), around, both);
        check(seats == int(std::size(kVertibirdSeats)) && !both, "por fuera solo se pinta el casco, y por dentro la cabina");
    }
    size_t walls = 0;
    for (const Occluders::Model& w : m.walls.models) walls += w.twoSided.size();
    std::printf("la cabina tapa con %zu triángulos\n", walls);
    check(walls > 2000, "la cabina tapa");
    Worldspace ws;
    if (!ws.open(esm, "Wasteland", &err)) return std::puts(err.c_str()), 1;
    LandTextures tex(esm, gd);
    for (int a = 4; a + 3 < argc; a += 4) {
        Vertibird v;
        v.here = v.flying = v.aboard = true, v.power = 1;
        for (int k = 0; k < 3; ++k) v.pos[k] = float(std::atof(argv[a + k]));
        v.yaw = float(std::atof(argv[a + 3])) * 0.0174533f;
        const int cx = cellCoord(v.pos[0]), cy = cellCoord(v.pos[1]);
        // Lo que hay que pintar: cajas, con sus triángulos y sus llamadas
        enum { kObjects, kGround, kFarGround, kFarThings, kKinds };
        struct Piece { int kind; float lo[3], hi[3]; size_t tris, calls; int ring, lead; float size; bool fan = false, twice = false; };
        FlightView view;
        view.on = view.high = true, view.aim(v.pos, v.yaw, 0);
        // Con la carga adelantada una celda hacia donde va
        const int ax = cellCoord(v.pos[0] - std::sin(v.yaw) * kExteriorCellSize), ay = cellCoord(v.pos[1] + std::cos(v.yaw) * kExteriorCellSize);
        double spent[4] = {};
        size_t built[4] = {}, bytes[2] = {};
        const auto clock = [] { return std::chrono::steady_clock::now(); };
        const auto since = [&](std::chrono::steady_clock::time_point t) { return std::chrono::duration<double, std::milli>(clock() - t).count(); };
        std::vector<Piece> all;
        const auto grow = [](Piece& p, const CellScene& sc) {
            for (int k = 0; k < 3; ++k) p.lo[k] = 1e30f, p.hi[k] = -1e30f;
            for (const Placement& q : sc.placements)
                for (const NifShape& s : sc.models[size_t(q.model)].shapes) {
                    p.tris += s.indices.size() / 3, ++p.calls;
                    for (size_t i = 0; i + 2 < s.positions.size(); i += 3)
                        for (int k = 0; k < 3; ++k) {
                            const float w = q.m[k] * s.positions[i] + q.m[4 + k] * s.positions[i + 1] + q.m[8 + k] * s.positions[i + 2] + q.m[12 + k];
                            p.lo[k] = std::min(p.lo[k], w), p.hi[k] = std::max(p.hi[k], w);
                        }
                }
        };
        for (int y = cy - 5; y <= cy + 5; ++y)
            for (int x = cx - 5; x <= cx + 5; ++x) {
                const bool inFan = view.want(x, y, ax, ay) == FlightView::Want::kWhole;
                const int ring = std::max(std::abs(x - cx), std::abs(y - cy));
                ExteriorCell c;
                const int lead = std::max(std::abs(x - ax), std::abs(y - ay));
                const auto t0 = clock();
                if ((ring > 4 && !inFan) || !buildExteriorCell(esm, gd, ws, tex, x, y, ring <= 3 || inFan, c)) continue;
                spent[ring <= 3 ? 0 : 1] += since(t0), ++built[ring <= 3 ? 0 : 1];
                if (c.hasLand)
                    for (int q = 0; q < 4; ++q) {
                        Piece p{kGround, {}, {}, 512, 1, ring, lead, 1e9f};
                        terrainBox(c.terrain, q, p.lo, p.hi);
                        all.push_back(p);
                    }
                markFar(esm, c);
                for (size_t i = 0; i < c.scene.placements.size(); ++i) {
                    const Placement& q = c.scene.placements[i];
                    if (q.hidden || int(i) == c.terrainPlacement || q.model < 0) continue;
                    Piece p{kObjects, {}, {}, 0, 0, ring, lead, q.radius};
                    for (const NifShape& s : c.scene.models[size_t(q.model)].shapes) p.tris += s.indices.size() / 3, ++p.calls;
                    for (int k = 0; k < 3; ++k) p.lo[k] = q.center[k] - q.radius, p.hi[k] = q.center[k] + q.radius;
                    p.fan = inFan, p.twice = c.alsoFar[i] && !view.close(x, y, false);
                    if (q.radius > 0) all.push_back(p);
                }
            }
        for (const LodBlockId& id : selectLod(gd, ws.editorId(), cx, cy, 128, 40, 4, 2)) {
            ExteriorCell c;
            const auto t0 = clock();
            if (!buildLodBlock(gd, ws.editorId(), id, c, &err)) continue;
            const int kind = id.kind == ExteriorKind::LodTerrain ? 2 : 3;
            spent[kind] += since(t0), ++built[kind];
            for (const NifModel& q : c.scene.models)
                for (const NifShape& x : q.shapes) bytes[kind - 2] += x.positions.size() / 3 * 36 + x.indices.size() * 2;
            const auto gap = [&](int at, int from) { return std::max({0, from - at, at - (from + id.level - 1)}); };
            Piece p{id.kind == ExteriorKind::LodTerrain ? kFarGround : kFarThings, {}, {}, 0, 0, std::max(gap(cx, id.x), gap(cy, id.y)), 0, 1e9f};
            grow(p, c.scene);
            if (p.tris) all.push_back(p);
        }
        if (std::getenv("F3_CARGA")) {
            auto esmP = std::shared_ptr<const EsmFile>(&esm, [](const EsmFile*) {});
            auto gdP = std::shared_ptr<const GameData>(&gd, [](const GameData*) {});
            auto wsP = std::shared_ptr<const Worldspace>(&ws, [](const Worldspace*) {});
            size_t horizon[2] = {};
            for (const bool fly : {false, true}) {
                ExteriorStreamer st(esmP, gdP, wsP, 2, 4, nullptr, 40, 12);
                FlightView view;
                view.on = fly, view.at[0] = v.pos[0] / kExteriorCellSize, view.at[1] = v.pos[1] / kExteriorCellSize;
                st.fly(view);
                st.center(cx, cy);
                const auto t0 = clock();
                double near = 0, far = 0;
                size_t left = 0;
                while (st.pending()) {
                    for (const auto& c : st.takeReady()) {
                        const bool lod = c->kind == ExteriorKind::LodTerrain || c->kind == ExteriorKind::LodObjects;
                        if (lod) ++horizon[fly], far = since(t0);
                        if (c->kind == ExteriorKind::Objects && std::max(std::abs(c->x - cx), std::abs(c->y - cy)) <= 1) near = since(t0);
                    }
                    std::this_thread::sleep_for(std::chrono::milliseconds(5));
                }
                st.takeReady();
                std::printf("%s: las de al lado a los %.0f ms, el horizonte entero (%zu bloques) a los %.0f, todo a los %.0f\n", fly ? "volando" : "a pie", near, horizon[fly], far, since(t0));
                // Al bajarse sobran los bloques de más
                st.fly({});
                left = st.center(cx, cy).size();
                std::printf("  al bajarse se sueltan %zu\n", left);
                check(fly ? left + horizon[0] >= horizon[1] && left > 0 : left == 0, "al bajarse se queda lo de a pie");
            }
        }
        std::printf("== (%.0f %.0f %.0f) rumbo %s, celda %d,%d\n", v.pos[0], v.pos[1], v.pos[2], argv[a + 3], cx, cy);
        const char* kinds[4] = {"celda entera", "suelo", "suelo lejano", "edificios lejanos"};
        for (int k = 0; k < 4; ++k) std::printf("  %s: %zu, %.1f ms cada una\n", kinds[k], built[k], spent[k] / double(std::max<size_t>(1, built[k])));
        std::printf("  en memoria: suelo lejano %.1f MB, edificios %.1f MB\n", double(bytes[0]) / 1e6, double(bytes[1]) / 1e6);
        for (const auto& [turn, pitch] : {std::pair<float, float>{0, 0}, {0, -20}, {40, -5}, {-40, -5}}) {
            // Los dos ojos, con la vista de unas Quest 3 (aproximada)
            Occlusion eye[2];
            std::vector<Frustum> see;
            float mats[2][16];
            size_t wrong = 0;
            float open = 0;
            const float look = v.yaw + turn * 0.0174533f, up = pitch * 0.0174533f;
            const float r[3] = {std::cos(look), std::sin(look), 0}, f[3] = {-std::sin(look) * std::cos(up), std::cos(look) * std::cos(up), std::sin(up)};
            const float u[3] = {r[1] * f[2] - r[2] * f[1], r[2] * f[0] - r[0] * f[2], r[0] * f[1] - r[1] * f[0]};
            for (int e = 0; e < 2; ++e) {
                float at[3], vp[16];
                v.toWorld(kVertibirdSeats[0].eye, at);
                for (int k = 0; k < 3; ++k) at[k] += r[k] * (e ? 2.2f : -2.2f);
                poseVertibird(m, v, at);
                const float in = std::tan(40 * 0.0174533f), outer = std::tan(54 * 0.0174533f), T = std::tan(44 * 0.0174533f), B = -std::tan(54 * 0.0174533f);
                const float L = e ? -in : -outer, R = e ? outer : in, unit = 1 / 70.0f, zf = 9000, zn = 0.1f;
                for (int k = 0; k < 3; ++k) {
                    vp[k * 4] = unit * (2 * r[k] - (R + L) * f[k]) / (R - L);
                    vp[k * 4 + 1] = unit * (2 * u[k] - (T + B) * f[k]) / (T - B);
                    vp[k * 4 + 2] = unit * f[k] * (zf + zn) / (zf - zn);
                    vp[k * 4 + 3] = unit * f[k];
                }
                for (int i = 0; i < 4; ++i) vp[12 + i] = -(vp[i] * at[0] + vp[4 + i] * at[1] + vp[8 + i] * at[2]);
                vp[14] -= 2 * zf * zn / (zf - zn);
                see.emplace_back(vp);
                std::memcpy(mats[e], vp, sizeof vp);
                const auto t0 = std::chrono::steady_clock::now();
                for (uint32_t k = 0; k < Occlusion::kKeep + 2; ++k) eye[e].window(m.walls, m.scene, vp, at);
                if (!e && !turn && !pitch) std::printf("%d triángulos, %.3f ms por ojo\n", eye[e].triangles(), std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / (Occlusion::kKeep + 2));
                open += eye[e].opened() / 2;
                if (const char* to = std::getenv("F3_MASCARA")) {
                    std::vector<uint8_t> px;
                    for (int y = Occlusion::kSize - 1; y >= 0; --y)
                        for (int x = 0; x < Occlusion::kSize; ++x) px.insert(px.end(), 3, eye[e].map()[size_t(y * Occlusion::kSize + x)] > 0 ? 40 : 255);
                    char name[300];
                    std::snprintf(name, sizeof name, "%s_%.0f_%.0f_%d.png", to, turn, pitch, e);
                    writePng(name, Occlusion::kSize, Occlusion::kSize, px);
                }
            }
            struct Sum { size_t tris = 0, calls = 0; } now[kKinds], win[kKinds], far[5], next[4], was;
            for (const Piece& p : all) {
                const float c[3] = {(p.lo[0] + p.hi[0]) / 2, (p.lo[1] + p.hi[1]) / 2, (p.lo[2] + p.hi[2]) / 2};
                const float rad = std::sqrt(std::pow(p.hi[0] - c[0], 2.0f) + std::pow(p.hi[1] - c[1], 2.0f) + std::pow(p.hi[2] - c[2], 2.0f));
                if (!see[0].sphere(c, rad) && !see[1].sphere(c, rad)) continue;
                uint32_t a0 = 0, a1 = 0;
                const bool seen = !eye[0].hidesBox(a0, p.lo, p.hi) || !eye[1].hidesBox(a1, p.lo, p.hi);
                for (int i = 0; !seen && i < 300; ++i) {
                    float q[3];
                    for (int k = 0; k < 3; ++k) q[k] = p.lo[k] + (p.hi[k] - p.lo[k]) * float(std::rand()) / float(RAND_MAX);
                    for (int e = 0; e < 2; ++e) {
                        float o[4];
                        for (int k = 0; k < 4; ++k) o[k] = mats[e][k] * q[0] + mats[e][4 + k] * q[1] + mats[e][8 + k] * q[2] + mats[e][12 + k];
                        if (o[3] < 0.1f || std::fabs(o[0]) >= o[3] || std::fabs(o[1]) >= o[3]) continue;
                        const int px = int((o[0] / o[3] * 0.5f + 0.5f) * Occlusion::kSize), py = int((o[1] / o[3] * 0.5f + 0.5f) * Occlusion::kSize);
                        // El mapa va corrido menos de medio punto: un agujero es de verdad si lo son también sus vecinos
                        bool hole = true;
                        for (int y = std::max(0, py - 2); y <= std::min(Occlusion::kSize - 1, py + 2) && hole; ++y)
                            for (int x = std::max(0, px - 2); x <= std::min(Occlusion::kSize - 1, px + 2) && hole; ++x) hole = eye[e].map()[size_t(y * Occlusion::kSize + x)] <= 0;
                        wrong += hole;
                    }
                }
                // Lo que se propone: lo que se ve por las ventanas, con las celdas adelantadas, sin lo que no se distingue y más lejos
                const float away = std::sqrt(std::pow(c[0] - v.pos[0], 2.0f) + std::pow(c[1] - v.pos[1], 2.0f) + std::pow(c[2] - v.pos[2], 2.0f));
                static const int things = std::getenv("F3_EDIFICIOS") ? std::atoi(std::getenv("F3_EDIFICIOS")) : 20;
                if (seen && (p.kind == kObjects ? p.fan && !p.twice && p.size > away * FlightView::tiny(away) : p.kind == kGround ? p.ring <= 4 : p.kind == kFarGround || p.ring <= things))
                    next[p.kind].tris += p.tris, next[p.kind].calls += p.calls;
                const int reach = p.kind == kObjects ? 2 : p.kind == kGround ? 4 : p.kind == kFarGround ? 40 : 12;
                if (seen && p.kind == kObjects && p.lead <= 2 && p.size > away * 0.008f) was.tris += p.tris, was.calls += p.calls;
                if (p.ring <= reach) {
                    now[p.kind].tris += p.tris, now[p.kind].calls += p.calls;
                    if (seen) win[p.kind].tris += p.tris, win[p.kind].calls += p.calls;
                } else if (seen) {
                    Sum& s = far[p.kind == kObjects ? 0 : p.kind == kFarThings ? (p.ring <= 20 ? 1 : p.ring <= 28 ? 2 : 3) : 4];
                    s.tris += p.tris, s.calls += p.calls;
                }
            }
            std::printf("mirando a %+.0f, %+.0f grados: por las ventanas, el %.0f %% de la vista\n", turn, pitch, open * 100);
            const char* names[kKinds] = {"objetos", "suelo", "suelo lejano", "edificios lejanos"};
            Sum t0, t1;
            for (int k = 0; k < kKinds; ++k) {
                std::printf("  %-18s %5zu llamadas %7zu triángulos -> %5zu y %7zu\n", names[k], now[k].calls, now[k].tris, win[k].calls, win[k].tris);
                t0.calls += now[k].calls, t0.tris += now[k].tris, t1.calls += win[k].calls, t1.tris += win[k].tris;
            }
            std::printf("  todo               %5zu llamadas %7zu triángulos -> %5zu y %7zu\n", t0.calls, t0.tris, t1.calls, t1.tris);
            check(!wrong, "nada de lo que se quita se ve por una ventana");
            t0 = Sum();
            for (const Sum& q : next) t0.calls += q.calls, t0.tris += q.tris;
            std::printf("  volando alto       %5zu llamadas %7zu triángulos (objetos, %zu y %zu; hasta la 3.7, %zu y %zu)\n", t0.calls, t0.tris, next[0].calls, next[0].tris, was.calls, was.tris);
            const char* more[5] = {"objetos a 3 celdas", "edificios lejanos a 20", "de 20 a 28", "de 28 a 40", "suelo de 40 en adelante"};
            for (int k = 0; k < 5; ++k) std::printf("    + %-24s %5zu llamadas %7zu triángulos\n", more[k], far[k].calls, far[k].tris);
        }
    }
    return bad ? 1 : 0;
}

// El orden en que se pide el mundo volando (FlightView), sin cargar nada
int priorities() {
    using Want = FlightView::Want;
    bool all = true, ahead = true, behind = true, under = true, low = true, order = true, same = true;
    for (int turn = 0; turn < 360; turn += 5) {
        FlightView v;
        v.on = v.high = true;
        const float yaw = float(turn) * 0.0174533f, pos[2] = {2048, 2048};
        v.aim(pos, yaw, 0);
        int whole = 0;
        for (int y = -6; y <= 6; ++y)
            for (int x = -6; x <= 6; ++x) {
                const float r = std::hypot(float(x), float(y)), c = r ? (float(x) * v.dir[0] + float(y) * v.dir[1]) / r : 1;
                const Want w = v.want(x, y, 0, 0);
                whole += w == Want::kWhole;
                if (r > 0 && r <= 4 && c > 0.8f) ahead = ahead && w == Want::kWhole;
                if (r > 2.9f && c < -0.3f) behind = behind && w == Want::kNone;
                if (std::max(std::abs(x), std::abs(y)) == 2 && c < -0.5f) behind = behind && w == Want::kKeep;
                if (std::max(std::abs(x), std::abs(y)) <= 1) under = under && w == Want::kWhole;
                if (std::max(std::abs(x), std::abs(y)) > 4) all = all && w == Want::kNone;
                // A la misma distancia, antes lo de delante; y delante, antes lo cercano
                if (r > 1.5f && c > 0.5f) order = order && v.cost(x, y, 1) < v.cost(-x, -y, 1);
                if (r > 1.5f && r < 3 && c > 0.95f) order = order && v.cost(x, y, 1) < v.cost(2 * x, 2 * y, 1);
                FlightView l = v;
                l.high = false;
                const int ring = std::max(std::abs(x), std::abs(y));
                low = low && l.want(x, y, 0, 0) == (ring <= 2 ? Want::kWhole : ring == 3 ? Want::kKeep : Want::kNone);
                if (r > 0 && r < 3) low = low && (c > 0.8f ? l.front(x, y) : c > -0.3f || !l.front(x, y));
            }
        all = all && whole <= 45;
        FlightView t;
        t.aim(pos, yaw - 0.5f, 0.5f);
        same = same && std::fabs(t.dir[0] - v.dir[0]) + std::fabs(t.dir[1] - v.dir[1]) < 1e-3f;
    }
    check(ahead, "alto: lo de delante se pide entero hasta cuatro celdas");
    check(behind, "alto: lo de detrás no se pide, y lo que ya está cerca se guarda");
    check(under, "alto: las de al lado, siempre, que ahí se aterriza");
    check(all, "alto: nada más allá, y no más de 45 celdas");
    check(order, "primero lo de delante, y de cerca a lejos");
    check(low, "bajo: las de siempre, y antes las de delante");
    check(same, "girando, se pide para donde mirará");
    bool grows = FlightView::shows(50, 20000, 9) == 0 && FlightView::shows(900, 9000, 9) == 1 && FlightView::shows(900, 9000, 0) == 0, steady = true;
    for (float d = 20000, was = 0; d > 2000; d -= 20) {
        const float s = FlightView::shows(150, d, 9);
        steady = steady && s >= was && s - was < 0.05f, was = s;
    }
    check(grows && steady, "lo nuevo va apareciendo, sin saltos");
    float far = FlightView::kStart;
    for (int i = 0; i < 90; ++i) far = FlightView::afford(far, 0.95f, 1000, 1 / 36.0f);
    bool fits = far == FlightView::kCoarse;  // en dos segundos y medio
    FlightView near;
    near.at[0] = near.at[1] = 0.5f;
    check(near.close(0, 0, false) && near.close(2, 0, false) && !near.close(3, 0, false) && !near.close(-3, 2, true), "los edificios de verdad, a menos de dos celdas");
    for (int i = 0; i < 2000; ++i) far = FlightView::afford(far, 0.6f, 1000, 1 / 36.0f);
    fits = fits && far == FlightView::kFine && FlightView::afford(far, 0.8f, 1000, 1) == far && FlightView::afford(far, 0, 1000, 1) == far;
    // La prueba de las sombras lejanas: 2 ms de menos sin ellas, aunque entretanto la escena se vaya cargando
    FarTest ft;
    ft.start();
    double lag = 20, clock = 640;
    for (int i = 0; i < 36 * 70 && ft.on(); ++i) {
        const double now = 18 + i * 0.002 - (ft.look() == FarTest::kWithout ? 2 : 0);
        lag += (now - lag) * 0.15;  // el contador va con retraso
        clock += ((ft.look() == FarTest::kWithout ? 560 : 640) - clock) * 0.15;  // y el reloj baja cuando hay menos que hacer
        if (i % 9 == 0) ft.sample(float(lag * 640 / clock), float(clock));
        ft.advance(1 / 36.0);
    }
    const bool measured = ft.done() && std::fabs(ft.saves() - 2) < 0.1 && ft.label() == "2.0 MS";
    std::printf("prueba de las sombras lejanas: cuestan %.2f ms (%s)%s\n", ft.saves(), ft.label().c_str(), measured ? "" : " MAL");
    fits = fits && measured;
    for (int i = 0; i < 2000; ++i) far = FlightView::afford(far, 0.6f, 3000, 1 / 36.0f);
    check(fits && far == FlightView::kCoarse, "lo lejano se ajusta a lo que aguanta la gráfica");
    std::printf(bad ? "%d fallos\n" : "todo bien\n", bad);
    return bad ? 1 : 0;
}

// Lo que aparece de golpe volando. Con la carga de verdad (ExteriorStreamer) frenada a lo que tarda en las gafas
// carga <x> <y> <rumbo> <antes | ahora> [recto | vuelta]   (rumbo en grados, como playerYaw)
int popping(const EsmFile& esm, const GameData& gd, int argc, char** argv) {
    std::string err;
    Worldspace ws;
    if (!ws.open(esm, "Wasteland", &err)) return std::puts(err.c_str()), 1;
    const bool low = std::string(argv[7]) == "bajo", fan = std::string(argv[7]) == "ahora", back = argc > 8 && std::string(argv[8]) == "vuelta";
    const auto tiny = [&](float d) { return fan || low ? FlightView::tiny(d) : 0.008f; };
    float pos[3] = {float(std::atof(argv[4])), float(std::atof(argv[5])), 0}, yaw = float(std::atof(argv[6])) * 0.0174533f, turning = 0;
    auto esmP = std::shared_ptr<const EsmFile>(&esm, [](const EsmFile*) {});
    auto gdP = std::shared_ptr<const GameData>(&gd, [](const GameData*) {});
    auto wsP = std::shared_ptr<const Worldspace>(&ws, [](const Worldspace*) {});
    using Clock = std::chrono::steady_clock;
    // Las gafas tardan unas cuatro veces más que este PC: una celda entera, unos 320 ms; su suelo, 20; un bloque lejano, 10
    auto last = Clock::now();
    ExteriorStreamer st(esmP, gdP, wsP, 2, 4, [&](ExteriorCell& c) {
        const int ms = c.kind == ExteriorKind::Objects ? 320 : c.kind == ExteriorKind::Terrain ? 20 : 10;
        last = std::max(last + std::chrono::milliseconds(ms), Clock::now());
        std::this_thread::sleep_until(last);
        last = Clock::now();
    }, 40, 12);
    struct Thing { float at[3], radius, size; bool far, drawn; };
    std::unordered_map<uint64_t, std::vector<Thing>> cells;
    std::unordered_map<uint32_t, bool> farToo;  // las que también están en los edificios lejanos
    int cx = 1 << 30, cy = 0, sector = -1;
    bool arrived = true, started = false;
    size_t most = 0, waits = 0, frames = 0, drawn = 0;
    struct { int n = 0, big = 0, huge = 0; double away = 0; } pops[2];
    float ground = 0;
    for (int x = 0; x < 1; ++x) {
        LandTextures tex(esm, gd);
        TerrainChunk t;
        if (buildTerrain(esm, ws, cellCoord(pos[0]), cellCoord(pos[1]), tex, t)) ground = t.heightAt(pos[0], pos[1]);
    }
    pos[2] = ground + (low ? 1000 : 3500);
    Clock::time_point begin = Clock::now(), before = begin;
    for (;;) {
        const auto now = Clock::now();
        const float dt = std::chrono::duration<float>(now - before).count(), t = started ? std::chrono::duration<float>(now - begin).count() : 0;
        before = now;
        if (started) {
            if (t > (back ? 24 : 30)) break;
            const bool spin = back && t > 11 && t < 11 + 3.14159f / Vertibird::kTurn;
            turning = spin ? Vertibird::kTurn : 0, yaw += turning * dt;
            const float speed = spin ? 300 : Vertibird::kSpeed;
            pos[0] -= std::sin(yaw) * speed * dt, pos[1] += std::cos(yaw) * speed * dt;
        }
        FlightView v;
        v.on = true, v.high = fan;
        v.aim(pos, yaw, turning);
        const float ahead = started ? kExteriorCellSize : 0;
        const int nx = cellCoord(pos[0] - std::sin(yaw) * ahead), ny = cellCoord(pos[1] + std::cos(yaw) * ahead);
        st.fly(v);
        if (nx != cx || ny != cy || arrived || ((fan || low) && v.sector() != sector)) {
            cx = nx, cy = ny, sector = v.sector(), arrived = false;
            for (const auto& u : st.center(cx, cy)) if (u.kind == ExteriorKind::Objects) cells.erase(Worldspace::key(u.x, u.y));
        }
        for (const auto& c : st.takeReady()) {
            arrived = true;
            if (c->kind != ExteriorKind::Objects) continue;
            auto& list = cells[Worldspace::key(c->x, c->y)];
            list.clear();
            for (size_t i = 0; i < c->scene.placements.size(); ++i) {
                const Placement& p = c->scene.placements[i];
                if (p.hidden || p.actor || int(i) == c->terrainPlacement || p.model < 0 || p.radius <= 0) continue;
                auto it = farToo.find(p.refId);
                if (it == farToo.end()) {
                    const Record *r = esm.byFormId(p.refId), *b = esm.byFormId(p.baseId);
                    it = farToo.emplace(p.refId, (r && (r->flags & 0x8000)) || (b && (b->flags & 0x8000))).first;
                }
                list.push_back({{p.center[0], p.center[1], p.center[2]}, p.radius, 0, it->second, false});
            }
        }
        if (!started) {
            if (st.pending() || arrived) { std::this_thread::sleep_for(std::chrono::milliseconds(5)); continue; }
            started = true, begin = before = Clock::now();
        }
        const float f[2] = {-std::sin(yaw), std::cos(yaw)};
        ++frames, most = std::max(most, cells.size()), waits += st.pending() > 0;
        for (auto& [k, list] : cells)
            for (Thing& q : list) {
                const float dx = q.at[0] - pos[0], dy = q.at[1] - pos[1], dz = q.at[2] - pos[2], d = std::sqrt(dx * dx + dy * dy + dz * dz);
                const bool on = !(q.radius < 64 && d > 6000) && q.radius >= tiny(d) * d;
                const float along = dx * f[0] + dy * f[1];
                // Delante, a menos de 50 grados y por encima del morro
                const bool front = along > 0 && std::fabs(dx * f[1] - dy * f[0]) < along * 1.2f && -dz < along;
                if (on && front) ++drawn;
                if (on && !q.drawn && front && t > 0.5f) {
                    const float deg = 2 * q.radius / d * 57.3f;
                    auto& p = pops[q.far];
                    ++p.n, p.big += deg > 2, p.huge += deg > 4, p.away += d / 70;
                }
                q.drawn = on;
            }
        std::this_thread::sleep_for(std::chrono::milliseconds(28));
    }
    std::printf("%s, %s: %zu celdas enteras como mucho; cargando el %.0f %% del rato; %zu cosas pintadas delante\n", argv[7], back ? "con media vuelta" : "recto", most, 100.0 * double(waits) / double(frames), drawn / frames);
    for (int i : {0, 1})
        std::printf("  aparecen %5d cosas %s, a %.0f m de media; %d de más de 2 grados y %d de más de 4\n", pops[i].n, i ? "que ya se veían simplificadas" : "de la nada", pops[i].away / std::max(1, pops[i].n), pops[i].big, pops[i].huge);
    return 0;
}

// Volar dando vueltas, posarse y mirar si queda alguna celda de alrededor sin suelo. Como ExteriorView::update, con las subidas a
// la gráfica a trozos. aterriza <x> <y> <semilla> [viejo]   (viejo: sin LateUnloads::arrived, hasta la 3.7.2)
int landing(const EsmFile& esm, const GameData& gd, int argc, char** argv) {
    std::string err;
    Worldspace ws;
    if (!ws.open(esm, "Wasteland", &err)) return std::puts(err.c_str()), 1;
    const bool old = argc > 7 && std::string(argv[7]) == "viejo";
    auto esmP = std::shared_ptr<const EsmFile>(&esm, [](const EsmFile*) {});
    auto gdP = std::shared_ptr<const GameData>(&gd, [](const GameData*) {});
    auto wsP = std::shared_ptr<const Worldspace>(&ws, [](const Worldspace*) {});
    // Las texturas: quién las lee y si alguna celda se pone sin ellas. Como ExteriorView::prepare, uploadCell y freeCell
    SharedTextures shared;
    std::set<std::string> claimed;  // lo de antes
    std::mutex claimMu;
    std::map<std::string, int> onGpu;  // las puestas; de antes, con cuántas celdas la usan
    std::set<std::string> blank;
    int late = 0, asked = 0;
    auto prepared = [&](ExteriorCell& c) {
        c.images.resize(c.scene.textures.size());
        for (size_t i = 0; i < c.scene.textures.size(); ++i) {
            bool mine;
            if (old) { std::lock_guard<std::mutex> lk(claimMu); mine = claimed.insert(c.scene.textures[i]).second; }
            else mine = shared.claim(c.scene.textures[i]);
            c.images[i].width = mine;
        }
    };
    ExteriorStreamer st(esmP, gdP, wsP, 2, 4, prepared, 40, 12);
    unsigned dice = unsigned(std::atoi(argv[6])) * 7919 + 1;
    auto rnd = [&] { dice = dice * 1664525u + 1013904223u; return float(dice >> 8) / 16777216.0f; };
    struct Got { ExteriorKind kind; int x, y, left; std::vector<std::string> tex; std::vector<char> has; };
    std::unordered_map<uint64_t, Got> cells;
    std::deque<uint64_t> uploads;
    LateUnloads waiting;
    auto putUp = [&](Got& g) {
        for (size_t i = 0; i < g.tex.size(); ++i) {
            ++asked;
            if (!old) shared.take(g.tex[i]);
            const auto [it, fresh] = onGpu.insert({g.tex[i], 0});
            ++it->second;
            if (!fresh || g.has[i]) continue;
            if (old) blank.insert(g.tex[i]); else ++late;  // en las gafas se lee en ese momento
        }
    };
    auto takeDown = [&](Got& g) {
        for (const std::string& t : g.tex) {
            if (old ? !g.left && !--onGpu[t] : shared.leave(t, !g.left)) {
                onGpu.erase(t);
                std::lock_guard<std::mutex> lk(claimMu);
                claimed.erase(t);
            }
        }
    };
    float pos[3] = {float(std::atof(argv[4])), float(std::atof(argv[5])), 0}, yaw = rnd() * 6.28f, turning = 0;
    int cx = 1 << 30, cy = 0, sector = -2, lost = 0, holes = 0, landings = 0, still = 0;
    bool arrived = true, flying = true;
    const float dt = 1 / 36.0f;
    float phase = 0, turnFor = 0;
    for (int frame = 0; landings < 4 && frame < 36 * 90; ++frame) {
        phase += dt;
        if (flying) {
            if ((turnFor -= dt) < 0) turnFor = 1 + 3 * rnd(), turning = rnd() < 0.4f ? 0 : (rnd() < 0.5f ? -1.0f : 1.0f) * Vertibird::kTurn;
            yaw += turning * dt;
            pos[0] -= std::sin(yaw) * Vertibird::kSpeed * dt, pos[1] += std::cos(yaw) * Vertibird::kSpeed * dt;
            if (phase > 11) flying = false, phase = 0, still = 0;
        }
        FlightView v;
        v.on = flying, v.high = flying && phase < 8;
        if (flying) v.aim(pos, yaw, turning);
        const int s = flying ? v.sector() + (v.high ? FlightView::kSectors : 0) : -1;
        if (s != sector) sector = s, arrived = true;
        st.fly(v);
        const float ahead = flying ? kExteriorCellSize : 0;
        const int nx = cellCoord(pos[0] - std::sin(yaw) * ahead), ny = cellCoord(pos[1] + std::cos(yaw) * ahead);
        std::vector<ExteriorStreamer::Unload> gone;
        if (nx != cx || ny != cy || arrived) gone = st.center(cx = nx, cy = ny), arrived = false;
        for (auto& c : st.takeReady()) {
            arrived = true;
            const uint64_t k = ExteriorStreamer::jobKey(*c);
            if (!old) waiting.arrived(k);
            Got& g = cells[k];
            if (g.left || !g.tex.empty()) takeDown(g);
            g = {c->kind, c->x, c->y, c->kind == ExteriorKind::Objects ? 12 : 1, c->scene.textures, {}};
            for (const Image& im : c->images) g.has.push_back(im.width > 0);
            uploads.push_back(k);
        }
        for (const auto& u : gone) waiting.add(ExteriorStreamer::jobKey(u.kind, u.level, u.x, u.y));
        waiting.run([&](uint64_t k) {
            auto it = cells.find(k);
            if (it == cells.end()) return false;
            if (it->second.left) return true;
            if (it->second.kind != ExteriorKind::Terrain) return false;
            auto full = cells.find(ExteriorStreamer::jobKey(ExteriorKind::Objects, 0, it->second.x, it->second.y));
            return full != cells.end() && full->second.left > 0;
        }, [&](uint64_t k) {
            auto it = cells.find(k);
            if (it != cells.end()) takeDown(it->second), cells.erase(it);
        });
        for (int n = 0; n < 3 && !uploads.empty();) {
            auto it = cells.find(uploads.front());
            const bool putting = it != cells.end() && it->second.left;
            if (!putting || !--it->second.left) {
                if (putting) putUp(it->second);
                uploads.pop_front();
            }
            ++n;
        }
        if (!flying) {
            still = st.pending() || !uploads.empty() || arrived ? 0 : still + 1;
            if (still > 36) {  // todo quieto un segundo: lo que falte ya no llega
                ++landings, lost = 0;
                for (int dy = -4; dy <= 4; ++dy)
                    for (int dx = -4; dx <= 4; ++dx) {
                        const Worldspace::CellInfo* ci = ws.cell(cx + dx, cy + dy);
                        if (!ci || !ci->land || cells.count(ExteriorStreamer::jobKey(ExteriorKind::Objects, 0, cx + dx, cy + dy)) ||
                            cells.count(ExteriorStreamer::jobKey(ExteriorKind::Terrain, 0, cx + dx, cy + dy))) continue;
                        ++lost;
                        std::printf("  posado en %d,%d: sin suelo la celda %d,%d\n", cx, cy, cx + dx, cy + dy);
                    }
                holes += lost, flying = true, phase = 0;
                if (std::fabs(pos[0]) > 60000 || std::fabs(pos[1]) > 60000) pos[0] = float(std::atof(argv[4])), pos[1] = float(std::atof(argv[5]));
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(7));  // el PC carga cuatro veces más deprisa que las gafas
    }
    std::printf("%d aterrizajes, %d celdas sin suelo%s\n%s\n", landings, holes, landings < 3 ? "; no para de cargar" : "", holes || landings < 3 ? "MAL" : "todo bien");
    std::printf("texturas: %d pedidas, %zu en blanco, %d leídas a última hora\n", asked, blank.size(), late);
    for (const std::string& b : blank) if (b.find("tower") != std::string::npos) std::printf("  en blanco: %s\n", b.c_str());
    if (!blank.empty()) std::puts("MAL");
    return holes || landings < 3 || !blank.empty();
}

int vertibirdCommand(int argc, char** argv) {
    if (argc < 4) return 2;
    if (std::string(argv[3]) == "vuelo") return flight();
    if (std::string(argv[3]) == "radio") return radio();
    if (std::string(argv[3]) == "prioridad") return priorities();
    EsmFile esm;
    GameData gd;
    std::string err;
    if (!loadGame(esm, argv[2], &err) || !openGameData(esm, argv[2], gd, &err)) return std::printf("%s\n", err.c_str()), 2;
    const std::string what = argv[3];
    if (what == "fichas") return records(esm, gd);
    if (what == "horizonte" && argc > 7) return horizon(esm, gd, argc, argv);
    if (what == "aterriza" && argc > 6) return landing(esm, gd, argc, argv);
    if (what == "carga" && argc > 7) return popping(esm, gd, argc, argv);
    if (what == "borde") return border(esm);
    if (what == "sitios" && argc > 4) return places(esm, gd, argc, argv);
    if (what == "aparcados") return parked(esm, gd, argc > 4 ? std::atoi(argv[4]) : 1, argc > 5 ? std::atoi(argv[5]) : 99);
    if (what == "yermo" && argc > 4) return wasteland(esm, gd, argc, argv);
    if (what == "metal" && argc > 10) return metal(gd, argc, argv);
    if (what == "puesto" && argc > 9) return placed(esm, gd, argc, argv);
    if (what == "encaje") return fit(gd);
    if (what == "triangulos" && argc > 4) return triangles(gd, argv[4]);
    if (what == "nodos" && argc > 4) return pieces(gd, argv[4]);
    if (what == "piezas" && argc > 10) return picture(esm, gd, argc, argv);
    return 2;
}
