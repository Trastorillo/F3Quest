// f3info altura <Data | -> [base] [opciones]
// Altura de los ojos y tamaño del cuerpo del jugador, como en las gafas:
//   1. Sin datos del juego: lo que hace EyeHeight cuando el jugador se levanta del sofá, se sienta, se agacha, centra la vista...
//   2. Con <Data>: el cuerpo en cada momento de esas escenas (mide siempre lo mismo y los pies pisan el suelo), los pies en
//      el Yermo (en llano, en cuesta, andando) y sentado en los asientos de una celda.
//   --solo escenas | vuelo | yermo | asientos
//   base: capturas <base>_*.png     --celda EDID  dónde probar los asientos (MegatonMoriartysSaloon)
//   --mundo x,y  celda del Yermo del centro (-4,-4)
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "data/bsa.h"
#include "data/dds.h"
#include "data/esm.h"
#include "data/game_files.h"
#include "preview.h"
#include "world/actor.h"
#include "world/cell.h"
#include "world/character.h"
#include "world/collision.h"
#include "world/exterior.h"
#include "world/furniture.h"
#include "world/game_world.h"
#include "world/hooks.h"
#include "world/player_body.h"
#ifndef F3_ANTES  // con F3_ANTES se compila con el código de la v0.5, para comparar
#include "world/eye_height.h"
#endif

using namespace f3;

bool openGameData(const EsmFile& esm, const std::string& dir, GameData& gd, std::string* err);  // tools/f3info.cpp

namespace {

constexpr float kUnits = 70.0f;
int bad = 0;
void check(bool ok, const char* what, float got, const char* unit) {
    std::printf("   %s %s: %.2f %s\n", ok ? "bien" : "MAL ", what, got, unit);
    bad += !ok;
}

// Altura de los ojos de verdad (m) a lo largo del tiempo
struct Step { float t, y; };
struct Scene {
    const char* name;
    bool seated;
    std::vector<Step> path;  // la cabeza pasa de una a otra en 0,7 s
    float recenter;          // s: centra la vista (< 0: no)
    std::vector<std::pair<float, float>> want;  // en t, los ojos del personaje a esos metros por encima (+) o por debajo (-) de su altura
};
const Scene kScenes[] = {
    {"sofa_levantarse_sentarse", true, {{0, 1.18f}, {6, 1.65f}, {14, 1.18f}}, -1, {{5, 0}, {9, 0}, {13, 0}, {18, 0}}},
    {"empieza_de_pie_y_se_sienta", true, {{0, 1.65f}, {7, 1.15f}}, -1, {{6, 0}, {11, 0}}},
    {"gafas_en_la_mano", true, {{0, 0.75f}, {2, 1.20f}}, -1, {{6, 0}}},
    {"escurrido_y_centra", true, {{0, 1.20f}, {8, 1.10f}}, 9, {{7, 0}, {8.95f, -0.10f}, {10, 0}}},
    {"asomarse_desde_el_sofa", true, {{0, 1.20f}, {8, 0.90f}, {11, 1.20f}}, -1, {{10.5f, -0.30f}, {14, 0}}},
    {"de_pie_agacharse", false, {{0, 1.65f}, {8, 1.05f}, {20, 1.65f}}, -1, {{7, 0}, {18, -0.60f}, {23, 0}}},
    {"de_pie_alto_y_centra", false, {{0, 1.82f}}, 6, {{5, 0}, {8, 0}}},
};
float eyesAt(const Scene& s, float t) {
    float y = s.path[0].y;
    for (size_t i = 1; i < s.path.size(); ++i) {
        const float k = std::clamp((t - s.path[i].t) / 0.7f, 0.0f, 1.0f);
        y += (s.path[i].y - y) * k * k * (3 - 2 * k);
    }
    return y;
}

// Lo de EyeHeight, o lo que hacía la v0.5: medir una vez y solo sentado
struct Eyes {
#ifndef F3_ANTES
    EyeHeight h;
#endif
    bool pending = true;
    float off = 0;
    void recenter() {
        pending = true;
#ifndef F3_ANTES
        h.recenter();
#endif
    }
    float update(float y, float dt, bool seated, float target) {
#ifndef F3_ANTES
        return off = h.update(y, dt, seated, target);
#else
        (void)dt, (void)target;
        if (pending) off = seated ? std::max(0.0f, 1.75f - y) * kUnits : 0.0f, pending = false;
        return off;
#endif
    }
};

NifModel skinned(const PlayerBody& b, const std::vector<NifXform>& world, std::vector<int>& tex) {
    NifModel out;
    std::vector<NifXform> pal;
    for (size_t i = 0; i < b.model.shapes.size(); ++i) {
        if (!b.visible[i]) continue;
        NifShape sh = b.model.shapes[i];
        skinPalette(sh.skin, world, pal);
        const size_t nv = sh.rawPositions.size() / 3;
        const bool nrm = sh.rawNormals.size() == nv * 3;
        sh.positions.assign(nv * 3, 0.0f);
        if (nrm) sh.normals.assign(nv * 3, 0.0f);
        for (size_t v = 0; v < nv; ++v) {
            float tw = 0;
            for (size_t k = 0; k < 4; ++k) tw += std::max(0.0f, sh.skin.vWeight[v * 4 + k]);
            for (size_t k = 0; k < 4; ++k) {
                const float w = std::max(0.0f, sh.skin.vWeight[v * 4 + k]) / (tw > 0 ? tw : 1);
                if (w <= 0) continue;
                float o[3];
                pal[sh.skin.vBone[v * 4 + k]].apply(&sh.rawPositions[v * 3], o);
                for (size_t q = 0; q < 3; ++q) sh.positions[v * 3 + q] += w * o[q];
                if (!nrm) continue;
                pal[sh.skin.vBone[v * 4 + k]].applyDir(&sh.rawNormals[v * 3], o);
                for (size_t q = 0; q < 3; ++q) sh.normals[v * 3 + q] += w * o[q];
            }
        }
        sh.skinned = false;
        out.shapes.push_back(std::move(sh));
        tex.push_back(b.shapeTexture[i]);
    }
    return out;
}

using Ground = std::function<bool(float, float, float, float, float&)>;

// Las suelas: por cada pie, lo que el punto más hundido queda por debajo de su suelo (+) o, si no toca, por encima (-)
struct Soles { float deep[2] = {-1e9f, -1e9f}; };
Soles soles(const PlayerBody& b, const std::vector<NifXform>& world, float feetZ, const Ground& ground) {
    std::vector<int> tex;
    const NifModel m = skinned(b, world, tex);
    Soles s;
    size_t vis = 0;
    for (size_t i = 0; i < b.model.shapes.size(); ++i) {
        if (!b.visible[i]) continue;
        const NifShape &raw = b.model.shapes[i], &sh = m.shapes[vis++];
        for (size_t v = 0; v * 3 < sh.positions.size(); ++v)
            for (size_t k = 0; k < 4; ++k) {
                if (raw.skin.vWeight[v * 4 + k] < 0.5f) continue;
                const std::string& n = raw.skin.bones[raw.skin.vBone[v * 4 + k]];
                if (n.find("Foot") == std::string::npos && n.find("Toe") == std::string::npos) continue;
                const int f = n.find(" L ") != std::string::npos ? 0 : 1;
                const float* p = &sh.positions[v * 3];
                float z = feetZ;
                if (ground && !ground(p[0], p[1], feetZ + 40, feetZ - 60, z)) continue;
                s.deep[f] = std::max(s.deep[f], z - p[2]);
            }
    }
    return s;
}
float bone(const PlayerBody& b, const std::vector<NifXform>& w, const char* a, const char* c) {
    const float *p = w[size_t(b.rig.skeleton->findNode(a))].t, *q = w[size_t(b.rig.skeleton->findNode(c))].t;
    return std::sqrt((p[0] - q[0]) * (p[0] - q[0]) + (p[1] - q[1]) * (p[1] - q[1]) + (p[2] - q[2]) * (p[2] - q[2]));
}

BodyPoseInput inputAt(const float feet[3], float eyeZ, float yaw) {
    BodyPoseInput in;
    in.eye[0] = feet[0], in.eye[1] = feet[1], in.eye[2] = eyeZ;
    in.feetZ = feet[2];
    in.headYaw = yaw;
    in.dt = 1 / 72.0f;
    // Los mandos delante de la barriga
    const float c = std::cos(yaw), s = std::sin(yaw);
    for (int h = 0; h < 2; ++h) {
        in.hand[h] = true;
        const float x = h ? 14.0f : -14.0f, y = 30, z = -42;
        in.handPos[h][0] = feet[0] + c * x - s * y, in.handPos[h][1] = feet[1] + s * x + c * y, in.handPos[h][2] = eyeZ + z;
        const float r[9] = {c, 0, s, s, 0, -c, 0, 1, 0};
        std::memcpy(in.handRot[h], r, sizeof(r));
    }
    return in;
}

struct Shot {
    CellScene scene;
    std::vector<std::string> paths;
};
void addModel(CellScene& sc, NifModel&& m, const std::vector<int>& tex, const std::vector<std::string>& textures) {
    const int t0 = int(sc.textures.size());
    sc.textures.insert(sc.textures.end(), textures.begin(), textures.end());
    std::vector<int> st = tex;
    for (int& t : st)
        if (t >= 0) t += t0;
    Placement p;
    p.model = int(sc.models.size());
    std::memset(p.m, 0, sizeof(p.m));
    p.m[0] = p.m[5] = p.m[10] = p.m[15] = 1;
    float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f};
    for (const NifShape& s : m.shapes)
        for (size_t i = 0; i < s.positions.size(); ++i) lo[i % 3] = std::min(lo[i % 3], s.positions[i]), hi[i % 3] = std::max(hi[i % 3], s.positions[i]);
    for (int k = 0; k < 3; ++k) p.center[k] = (lo[k] + hi[k]) / 2;
    p.radius = std::hypot(std::hypot(hi[0] - lo[0], hi[1] - lo[1]), hi[2] - lo[2]) / 2;
    sc.models.push_back(std::move(m));
    sc.shapeTexture.push_back(st);
    sc.modelRig.push_back(-1);
    sc.fxTexture.resize(sc.models.size());
    sc.placements.push_back(p);
}
void render(const GameData& gd, const CellScene& sc, const float at[3], float dist, float heading, float pitch, float up, const std::string& png) {
    std::vector<Image> imgs(sc.textures.size());
    std::vector<uint8_t> buf;
    for (size_t i = 0; i < sc.textures.size(); ++i)
        if (gd.read(sc.textures[i], buf)) decodeDds(buf.data(), buf.size(), imgs[i], 512);
    PreviewCamera cam;
    cam.heading = heading, cam.pitch = pitch, cam.fovDeg = 45;
    cam.pos[0] = at[0] - std::sin(heading) * std::cos(pitch) * dist, cam.pos[1] = at[1] - std::cos(heading) * std::cos(pitch) * dist;
    cam.pos[2] = at[2] + up - std::sin(pitch) * dist;
    renderPreview(sc, imgs, cam, 900, 900, png);
    std::printf("   captura %s\n", png.c_str());
}
void light(CellScene& sc) {
    for (float& a : sc.ambient) a = 0.6f;
    sc.directional[0] = sc.directional[1] = sc.directional[2] = 0.5f;
    sc.directionalDir[0] = 0.3f, sc.directionalDir[1] = 0.5f, sc.directionalDir[2] = 0.8f;
}
// Suelo llano de cuadros de medio metro, alrededor de x
void addFloor(CellScene& sc, float x0, float x1) {
    NifModel m;
    for (int tone = 0; tone < 2; ++tone) {
        NifShape s;
        for (int i = int(std::floor(x0 / 35)); i * 35.0f < x1; ++i)
            for (int j = -3; j < 4; ++j) {
                if (((i + j) & 1) != tone) continue;
                const auto b = uint16_t(s.positions.size() / 3);
                for (int k = 0; k < 4; ++k) {
                    s.positions.insert(s.positions.end(), {float(i + (k == 1 || k == 2)) * 35, float(j + (k > 1)) * 35, 0});
                    s.normals.insert(s.normals.end(), {0, 0, 1});
                    const uint8_t c = tone ? 150 : 95;
                    s.colors.insert(s.colors.end(), {c, c, c, 255});
                }
                s.indices.insert(s.indices.end(), {b, uint16_t(b + 1), uint16_t(b + 2), b, uint16_t(b + 2), uint16_t(b + 3)});
            }
        m.shapes.push_back(std::move(s));
    }
    addModel(sc, std::move(m), {-1, -1}, {});
}

// Las escenas con el cuerpo puesto. shots: una captura por escena, con el cuerpo en cada momento de want, de izquierda a derecha
void scenes(const PlayerBody* b, const GameData* gd, const std::string& base) {
    const float target =
#ifndef F3_ANTES
        b ? b->eyeHeight :
#endif
        120.0f;
    for (const Scene& sc : kScenes) {
        std::printf("%s (%s)\n", sc.name, sc.seated ? "Seated" : "Standing");
        Eyes eyes;
        BodyPoseState st;
        CellScene pic;
        const float dt = 1 / 72.0f;
        size_t next = 0;
        bool centered = false;
        float worst = -1e9f, bone0 = 0, boneLo = 1e9f, boneHi = 0;
        std::vector<NifXform> w;
        for (int f = 0; next < sc.want.size(); ++f) {
            const float t = float(f) * dt, y = eyesAt(sc, t);
            if (sc.recenter >= 0 && t >= sc.recenter && !centered) eyes.recenter(), centered = true;
            const float eye = y * kUnits + eyes.update(y, dt, sc.seated, target);
            const bool shot = t >= sc.want[next].first;
            if (b) {
                const float feet[3] = {float(next) * 90, 0, 0};
                BodyPoseInput in = inputAt(feet, eye, 0);
                posePlayerBody(*b, st, in, t, w);
                const float thigh = bone(*b, w, "Bip01 L Thigh", "Bip01 L Calf");
                if (!f) bone0 = thigh;
                boneLo = std::min(boneLo, thigh), boneHi = std::max(boneHi, thigh);
                if (shot || f % 24 == 0) {
                    const Soles so = soles(*b, w, 0, nullptr);
                    worst = std::max({worst, so.deep[0], so.deep[1]});
                }
            }
            if (!shot) continue;
            const float off = (eye - target) / kUnits;
            char what[96];
            std::snprintf(what, sizeof what, "a los %.0f s, ojos respecto a los del personaje (se espera %+.2f)", t, sc.want[next].second);
            check(std::fabs(off - sc.want[next].second) < 0.04f, what, off, "m");
            if (b && !base.empty()) {
                std::vector<int> tex;
                NifModel m = skinned(*b, w, tex);
                addModel(pic, std::move(m), tex, b->textures);
            }
            ++next;
        }
        if (!b) continue;
        check(boneHi - boneLo < 0.02f * bone0, "lo que cambia de tamaño el cuerpo", 100 * (boneHi - boneLo) / bone0, "%");
        check(worst < 1.5f, "lo más que se hunden las suelas", worst / kUnits * 100, "cm");
        if (base.empty()) continue;
        const float x1 = float(sc.want.size() - 1) * 90;
        addFloor(pic, -70, x1 + 70);
        light(pic);
        const float at[3] = {x1 / 2, 0, 0};
        render(*gd, pic, at, 230 + x1 * 1.1f, 3.14159265f + 0.5f, -0.12f, 60, base + "_" + sc.name + ".png");
    }
}

#ifndef F3_ANTES
// Volando con la mochila de Port Dev: de pie, sube, quieto en el aire, avanza, baja y se posa. before: como antes, sin saber que vuela
void flight(const PlayerBody& b, const GameData& gd, const std::string& base, bool before) {
    std::printf("vuelo%s\n", before ? " (como antes)" : "");
    const float kAt[] = {0.5f, 3, 5, 9};
    const char* const kWhat[] = {"de pie", "quieto en el aire", "avanzando", "posado"};
    const float dt = 1 / 72.0f;
    float feet[3] = {0, 0, 0}, z = 0, headGap = 0, step = 0, stepAt = 0, last[2][3] = {}, walked[2] = {0, 0}, hang = 1e9f;
    BodyPoseState st;
    CellScene pic;
    std::vector<NifXform> w;
    size_t next = 0;
    for (int f = 0; next < 4; ++f) {
        const float t = float(f) * dt;
        const bool ahead = t >= 3.5f && t < 5.5f;
        if (t >= 1 && t < 1.5f) z += 240 * dt;
        if (t >= 6) z = std::max(0.0f, z - 120 * dt);
        if (ahead) feet[1] += 200 * dt;
        feet[0] = float(next) * 90, feet[2] = z;
        BodyPoseInput in = inputAt(feet, z + b.eyeHeight, 0);
        in.air = z > 0 && !before;
        in.vel[1] = ahead ? 200.0f : 0.0f;
        posePlayerBody(b, st, in, t, w);
        const float* h = w[size_t(b.head)].t;
        headGap = std::max(headGap, std::hypot(std::hypot(h[0] - in.eye[0], h[1] - in.eye[1]), h[2] - in.eye[2]));
        for (int k = 0; k < 2; ++k) {
            const float* foot = w[size_t(b.feet[k])].t;
            float d = 0;
            for (int i = 0; i < 3; ++i) {
                const float rel = foot[i] - feet[i];
                if (f) d += (rel - last[k][i]) * (rel - last[k][i]);
                last[k][i] = rel;
            }
            d = std::sqrt(d);
            if (d > step) step = d, stepAt = t;
            if (t >= 4.5f && t <= 5.4f) walked[k] += d;
            if (t >= 2 && t <= 5.9f) hang = std::min(hang, w[size_t(b.thigh[k])].t[2] - foot[2]);
        }
        if (t < kAt[next]) continue;
        std::printf("   %.1f s, %s: a %.0f unidades del suelo\n", t, kWhat[next], z);
        if (next == 3) {
            const Soles so = soles(b, w, 0, nullptr);
            const float low = std::max(so.deep[0], so.deep[1]);
            check(std::fabs(low) < 1.5f, "posado, la suela más baja bajo el suelo", low, "unidades");
        }
        if (!base.empty()) {
            std::vector<NifXform> here = w;
            for (NifXform& x : here) x.t[1] -= feet[1];
            std::vector<int> tex;
            NifModel m = skinned(b, here, tex);
            addModel(pic, std::move(m), tex, b.textures);
        }
        ++next;
    }
    if (before) {
        std::printf("   avanzando, lo que se mueve cada pie de 4,5 a 5,4 s: %.1f y %.1f unidades\n", walked[0], walked[1]);
    } else {
        check(walked[0] < 6, "avanzando no da pasos: lo que se mueve el pie izquierdo de 4,5 a 5,4 s", walked[0], "unidades");
        check(walked[1] < 6, "avanzando no da pasos: lo que se mueve el pie derecho de 4,5 a 5,4 s", walked[1], "unidades");
        check(hang >= 40, "cuelgan: del tobillo a su cadera, lo menos", hang, "unidades");
    }
    check(headGap < 14, "de los ojos a la cabeza, lo más", headGap, "unidades");
    std::printf("   (lo que más se mueve un pie, a los %.2f s)\n", stepAt);
    check(step < 8, "lo más que se mueve un pie en un fotograma", step, "unidades");
    if (base.empty()) return;
    addFloor(pic, -70, 340);
    light(pic);
    const float at[3] = {135, 0, 40};
    render(gd, pic, at, 520, 3.14159265f + 0.9f, -0.05f, 60, base + (before ? "_volando_antes.png" : "_volando.png"));
}
#endif

void merge(CellScene& dst, CellScene&& src) {
    const int modelBase = int(dst.models.size()), texBase = int(dst.textures.size());
    for (auto& m : src.models) dst.models.push_back(std::move(m));
    for (auto& t : src.textures) dst.textures.push_back(std::move(t));
    for (auto st : src.shapeTexture) {
        for (int& t : st)
            if (t >= 0) t += texBase;
        dst.shapeTexture.push_back(std::move(st));
    }
    dst.fxTexture.resize(dst.models.size());
    for (size_t i = 0; i < src.modelRig.size(); ++i) dst.modelRig.push_back(-1);
    for (Placement p : src.placements) {
        p.model += modelBase, p.lightCount = 0;
        dst.placements.push_back(p);
    }
}

void wasteland(const EsmFile& esm, const GameData& gd, const PlayerBody& b, int cx, int cy, const std::string& base) {
    Worldspace ws;
    std::string err;
    if (!ws.open(esm, "Wasteland", &err)) { std::printf("Yermo: %s\n", err.c_str()), ++bad; return; }
    LandTextures tex(esm, gd);
    std::map<std::pair<int, int>, std::unique_ptr<ExteriorCell>> cells;
    for (int dy = -1; dy <= 1; ++dy)
        for (int dx = -1; dx <= 1; ++dx) {
            auto c = std::make_unique<ExteriorCell>();
            if (!buildExteriorCell(esm, gd, ws, tex, cx + dx, cy + dy, true, *c, &err)) continue;
            c->collision.build(c->scene);
            if (c->terrainPlacement >= 0) c->collision.setEnabled(c->terrainPlacement, false);
            cells[{cx + dx, cy + dy}] = std::move(c);
        }
    // Como ExteriorView::groundHeight
    const Ground ground = [&](float x, float y, float top, float bottom, float& z) {
        bool any = false;
        float best = bottom, h;
        for (const auto& [k, c] : cells)
            if (std::abs(k.first - cellCoord(x)) <= 1 && std::abs(k.second - cellCoord(y)) <= 1 && c->collision.groundHeight(x, y, top, best, h) && h >= best) best = h, any = true;
        auto it = cells.find({cellCoord(x), cellCoord(y)});
        if (it != cells.end() && it->second->hasLand && (h = it->second->terrain.heightAt(x, y)) <= top && h >= best) best = h, any = true;
        if (any) z = best;
        return any;
    };
#ifdef F3_ANTES
    const float stand = 1.75f * kUnits;
#else
    const float stand = b.eyeHeight;
#endif
    struct Case { const char* name; float low; float speed; float run; };
    // low: lo que el jugador se ha encogido (cm); la v0.5 recordaba la altura mayor
    const Case kCases[] = {{"quieto, erguido", 0, 0, 0}, {"quieto, 5 cm encogido", 5, 0, 0}, {"andando", 0, 77, 0}, {"corriendo", 0, 308, 1}, {"andando, 5 cm encogido", 5, 77, 0}};
    struct Worst { float deep = -1e9f, feet[3] = {0, 0, 0}, yaw = 0; } worst;
    for (const Case& c : kCases) {
        std::vector<float> deep;
        uint32_t seed = 7;
        const auto rnd = [&seed] { seed = seed * 1664525u + 1013904223u; return float(seed >> 8) / 16777216.0f; };
        for (int n = 0; n < 250; ++n) {
            float feet[3] = {(float(cx) - 0.7f + 2.4f * rnd()) * kExteriorCellSize, (float(cy) - 0.7f + 2.4f * rnd()) * kExteriorCellSize, 0};
            const float yaw = rnd() * 6.2831853f, phase = rnd();
            if (!ground(feet[0], feet[1], 1e6f, -1e6f, feet[2])) continue;
            // Sin una roca ni un escalón de más de 25 cm al lado: ahí no caben los dos pies y no dice nada de cómo se apoyan
            bool open = true;
            for (int k = 0; k < 16 && open; ++k) {
                const float a = float(k) * 0.785398f, r = k < 8 ? 12.0f : 26.0f;
                float z;
                open = ground(feet[0] + r * std::cos(a), feet[1] + r * std::sin(a), feet[2] + 60, feet[2] - 60, z) && std::fabs(z - feet[2]) < 17;
            }
            if (!open) continue;
            BodyPoseState st;
            BodyPoseInput in = inputAt(feet, feet[2] + stand, yaw);
            std::vector<NifXform> w;
            st.phase = phase;
#ifndef F3_ANTES
            in.ground = ground;
#endif
            in.vel[0] = -std::sin(yaw) * c.speed, in.vel[1] = std::cos(yaw) * c.speed, in.run = c.run;
            float d = -1e9f;
            for (int f = 0; f < 40; ++f) {
                in.eye[2] = feet[2] + stand - c.low * 0.7f * std::min(1.0f, float(f) / 20);
                posePlayerBody(b, st, in, float(f) * in.dt, w);
                if (f < 30 || f % 3) continue;
                const Soles s = soles(b, w, feet[2], ground);
                d = std::max({d, s.deep[0], s.deep[1]});
            }
            if (d < -1e8f) continue;
            deep.push_back(d);
            if (!c.speed && d > worst.deep) worst.deep = d, std::memcpy(worst.feet, feet, sizeof(feet)), worst.yaw = yaw;
        }
        std::sort(deep.begin(), deep.end());
        if (deep.empty()) { ++bad; continue; }
        const auto cm = [&](float q) { return deep[size_t(q * float(deep.size() - 1))] / 0.7f; };
        std::printf("Yermo, %-24s %3zu sitios: el pie más hundido, mediana %+.1f cm, el 90 %% menos de %+.1f, peor %+.1f\n", c.name, deep.size(), cm(0.5f), cm(0.9f), cm(1));
        if (c.speed) check(cm(0.5f) < 4, "hundido (la mediana)", cm(0.5f), "cm");
        else check(cm(0.9f) < 3, "hundido (el 90 %)", cm(0.9f), "cm");
    }
    if (base.empty()) return;
    // Capturas en los mismos sitios con cualquier versión: cuesta suave y cuesta fuerte, cerca del centro
    struct Spot { const char* name; float lo, hi; };
    CellScene all;
    bool first = true;
    for (auto& [k, c] : cells) {
        CellScene s = c->scene;
        s.placements.erase(std::remove_if(s.placements.begin(), s.placements.end(), [](const Placement& p) { return p.actor || p.hidden; }), s.placements.end());
        if (first) all = std::move(s), first = false;
        else merge(all, std::move(s));
    }
    exteriorDaylight(all);
    for (const Spot& sp : {Spot{"llano", 0, 0.03f}, Spot{"cuesta", 0.18f, 0.25f}, Spot{"cuesta_fuerte", 0.38f, 0.5f}}) {
        uint32_t seed = 99;
        const auto rnd = [&seed] { seed = seed * 1664525u + 1013904223u; return float(seed >> 8) / 16777216.0f; };
        for (int n = 0; n < 20000; ++n) {
            float p[3] = {(float(cx) + rnd()) * kExteriorCellSize, (float(cy) + rnd()) * kExteriorCellSize, 0}, q[4];
            if (!ground(p[0], p[1], 1e6f, -1e6f, p[2])) continue;
            bool ok = true;
            for (int k = 0; k < 4; ++k) ok = ok && ground(p[0] + (k < 2 ? (k ? -25.0f : 25.0f) : 0), p[1] + (k > 1 ? (k == 3 ? -25.0f : 25.0f) : 0), p[2] + 40, p[2] - 40, q[k]);
            if (!ok) continue;
            const float gx = (q[0] - q[1]) / 50, gy = (q[2] - q[3]) / 50, s = std::hypot(gx, gy);
            if (s < sp.lo || s > sp.hi || std::fabs(q[0] + q[1] - 2 * p[2]) > 2 || std::fabs(q[2] + q[3] - 2 * p[2]) > 2) continue;
            // Mirando cuesta arriba, 5 cm encogido
            const float yaw = std::atan2(-gx, gy);
            BodyPoseState st;
            BodyPoseInput in = inputAt(p, p[2] + stand, yaw);
#ifndef F3_ANTES
            in.ground = ground;
#endif
            std::vector<NifXform> w;
            for (int f = 0; f < 60; ++f) {
                in.eye[2] = p[2] + stand - 3.5f * std::min(1.0f, float(f) / 20);
                posePlayerBody(b, st, in, float(f) * in.dt, w);
            }
            CellScene pic = all;
            std::vector<int> t;
            NifModel m = skinned(b, w, t);
            addModel(pic, std::move(m), t, b.textures);
            std::printf("Yermo, %s: (%.0f, %.0f, %.0f), pendiente %.0f %%\n", sp.name, p[0], p[1], p[2], s * 100);
            const float side = -yaw + 1.5707963f;  // de perfil
            render(gd, pic, p, 90, side + 0.35f, -0.25f, 14, base + "_yermo_" + sp.name + "_pies.png");
            break;
        }
    }
}

#ifndef F3_ANTES
struct Quiet : GameView {
    const EsmFile& esm;
    const GameData& gd;
    Quiet(const EsmFile& e, const GameData& g) : esm(e), gd(g) {}
    bool furnitureMarks(uint32_t base, std::vector<FurnitureMarker>& out) override { return f3::furnitureMarks(esm, gd, base, out); }
};

void seats(const EsmFile& esm, const GameData& gd, PlayerBody& b, const std::string& cell, const std::string& base) {
    std::string err;
    QuestDb db;
    CellScene scene;
    if (!db.load(esm, &err) || !buildCell(esm, gd, cell, scene, &err)) { std::printf("%s: %s\n", cell.c_str(), err.c_str()), ++bad; return; }
    CollisionWorld cw;
    cw.build(scene);
    Quiet view(esm, gd);
    CharacterSystem cs(esm);
    cs.load(&err);
    GameWorld w(esm, db, view);
    cs.attachQuests(&db, &w.objectivesShown(), &w.objectivesDone());
    GameHooks h;
    h.actors = &cs, h.character = &cs;
    w.setHooks(h);
    if (!w.newGame(cell, "DialogueMegaton")) { std::printf("no se puede empezar en %s\n", cell.c_str()), ++bad; return; }
    std::map<std::string, int> done;
    for (const Placement& p : scene.placements) {
        const Record* rec = esm.byFormId(p.baseId);
        float at[3], rot[3];
        if (!rec || rec->type != fourcc("FURN") || !w.refPos(p.refId, at) || !w.refRot(p.refId, rot)) continue;
        std::vector<FurnitureMarker> marks;
        furnitureMarks(esm, gd, p.baseId, marks);
        for (const SeatSpot& local : seatSpots(esm, p.baseId, marks)) {
            if (!local.seat()) continue;
            const SeatClips clips = w.seatClips(0x14, p.baseId, local.type);
            if (done[clips.pose]++) continue;
            const SeatSpot s = placeSeat(local, at, rot[2]);
            std::printf("asiento %s, tipo %d: %s\n", esm.editorId(*rec).c_str(), local.type, clips.pose.empty() ? "sin postura" : clips.pose.c_str());
            if (!loadPlayerSeat(gd, clips.pose, b)) { check(false, "postura del asiento", 0, ""); continue; }
            const float yaw = -s.yaw, c = std::cos(yaw), sn = std::sin(yaw);
            const float feet[3] = {s.pos[0] + c * b.seatEye[0] - sn * b.seatEye[1], s.pos[1] + sn * b.seatEye[0] + c * b.seatEye[1], s.pos[2]};
            BodyPoseInput in = inputAt(feet, s.pos[2] + b.seatEye[2], yaw);
            in.seated = true, in.seatYaw = yaw;
            std::memcpy(in.seatPos, s.pos, sizeof(in.seatPos));
            BodyPoseState st;
            std::vector<NifXform> pose;
            posePlayerBody(b, st, in, 0, pose);
            const float* head = pose[size_t(b.head)].t;
            std::printf("   ojos a %.0f cm del suelo del asiento, %.0f por delante\n", b.seatEye[2] / 0.7f, b.seatEye[1] / 0.7f);
            check(b.seatEye[2] > 60 && b.seatEye[2] < 110, "altura de los ojos sentado", b.seatEye[2], "unidades");
            const float gap = std::hypot(std::hypot(head[0] - in.eye[0], head[1] - in.eye[1]), head[2] - in.eye[2]);
            check(gap < 14, "de los ojos a la cabeza del cuerpo", gap, "unidades");
            if (base.empty()) continue;
            CellScene pic = scene;
            for (Placement& q : pic.placements)
                if (q.actor) q.hidden = true;
            std::vector<int> t;
            NifModel m = skinned(b, pose, t);
            addModel(pic, std::move(m), t, b.textures);
            std::string kf = clips.pose.substr(clips.pose.find_last_of('\\') + 1);
            render(gd, pic, feet, 150, s.yaw + 3.14159265f + 0.8f, -0.35f, 45, base + "_asiento_" + kf.substr(0, kf.find('.')) + ".png");
        }
    }
    check(!done.empty(), "posturas probadas", float(done.size()), "");
    loadPlayerSeat(gd, "", b);
}
#endif

}  // namespace

int alturaCommand(int argc, char** argv) {
    std::string dir, base, cell = "MegatonMoriartysSaloon", what;
    int cx = -4, cy = -4;
    for (int i = 2; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--celda" && i + 1 < argc) cell = argv[++i];
        else if (a == "--mundo" && i + 1 < argc) std::sscanf(argv[++i], "%d,%d", &cx, &cy);
        else if (a == "--solo" && i + 1 < argc) what = argv[++i];  // escenas, vuelo, yermo o asientos
        else if (a.rfind("--", 0) == 0) return 2;
        else if (a == "-") continue;
        else if (dir.empty()) dir = a;
        else base = a;
    }
    if (dir.empty()) {
        scenes(nullptr, nullptr, "");
    } else {
        EsmFile esm;
        GameData gd;
        PlayerBody b;
        std::string err;
        if (!loadGame(esm, dir, &err) || !openGameData(esm, dir, gd, &err) || !buildPlayerBody(esm, gd, b, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
        if (!loadPlayerLocomotion(gd, b, &err)) std::printf("andar: faltan %s\n", err.c_str());
#ifndef F3_ANTES
        std::printf("el personaje: ojos a %.1f unidades (%.2f m) de pie; agachado bajan %.1f\n", b.eyeHeight, b.eyeHeight / kUnits, b.crouchDrop);
        // El cuerpo entero y la cabeza que no se pinta: ¿caen los ojos del modelo donde se ponen los del jugador?
        const float feet[3] = {0, 0, 0};
        std::vector<NifXform> w, pal;
        BodyPoseState st;
        BodyPoseInput in = inputAt(feet, b.eyeHeight, 0);
        posePlayerBody(b, st, in, 0, w);
        for (size_t i = 0; i < b.model.shapes.size(); ++i) {
            const NifShape& sh = b.model.shapes[i];
            if (b.visible[i] || sh.diffuse.find("eye") == std::string::npos) continue;
            skinPalette(sh.skin, w, pal);
            float lo = 1e9f, hi = -1e9f, y = -1e9f;
            for (size_t v = 0; v * 3 < sh.rawPositions.size(); ++v) {
                float o[3];
                pal[sh.skin.vBone[v * 4]].apply(&sh.rawPositions[v * 3], o);
                lo = std::min(lo, o[2]), hi = std::max(hi, o[2]), y = std::max(y, o[1]);
            }
            std::printf("   ojo del modelo %s: entre %.1f y %.1f de alto, %.1f por delante de la vista\n", sh.name.c_str(), lo, hi, y);
        }
#endif
        if (what.empty() || what == "escenas") scenes(&b, &gd, base);
#ifndef F3_ANTES
        if (what.empty() || what == "vuelo") flight(b, gd, base, false), flight(b, gd, base, true);
#endif
        if (what.empty() || what == "yermo") wasteland(esm, gd, b, cx, cy, base);
#ifndef F3_ANTES
        if (what.empty() || what == "asientos") seats(esm, gd, b, cell, base);
#endif
    }
    std::printf("%s (%d mal)\n", bad ? "MAL" : "OK", bad);
    return bad ? 1 : 0;
}
