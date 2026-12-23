// f3info letreros <carpeta Data> <celda> <salida> [PERSONAJE] [--fotos]
// A qué distancia queda de cada ojo el texto (nombre y subtítulos) y lo que hay detrás, antes (distancia fija) y ahora
// (world/text_depth.h). PERSONAJE: EditorID de la referencia o de su base; sin él, el primero de la celda.
// Una captura no enseña la profundidad: se lanzan rayos desde cada ojo por todo el cartel contra la malla posada.
// Sale con error si algún texto queda detrás.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "data/bsa.h"
#include "data/dds.h"
#include "data/esm.h"
#include "preview.h"
#include "world/actor.h"
#include "world/cell.h"
#include "world/collision.h"
#include "world/text_canvas.h"
#include "world/text_depth.h"

using namespace f3;

bool openGameData(const EsmFile& esm, const std::string& dir, GameData& gd, std::string* err);

namespace {

constexpr float kUnits = 70, kHalfIpd = 0.0315f, kPi = 3.14159265f;

float dot(const float* a, const float* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

// Como worldToStage de main.cpp, con el jugador en feet y mirando a heading (horario desde +Y)
void toStage(const float feet[3], float heading, float m[16]) {
    const float c = std::cos(heading), s = std::sin(heading), k = 1 / kUnits;
    const float r[3][3] = {{c * k, -s * k, 0}, {0, 0, k}, {-s * k, -c * k, 0}};
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) m[j * 4 + i] = r[i][j];
        m[12 + i] = -dot(r[i], feet);
        m[i * 4 + 3] = 0;
    }
    m[15] = 1;
}

// La malla posada, en STAGE
void bake(const NifModel& src, const std::vector<NifXform>& world, NifModel& out) {
    out = src;
    std::vector<NifXform> pal;
    for (NifShape& sh : out.shapes) {
        skinPalette(sh.skin, world, pal);
        for (size_t v = 0; v * 3 + 2 < sh.rawPositions.size() && v * 4 + 3 < sh.skin.vBone.size(); ++v) {
            float o[3] = {0, 0, 0}, n[3] = {0, 0, 0}, q[3];
            const bool normals = sh.rawNormals.size() == sh.rawPositions.size() && sh.normals.size() == sh.positions.size();
            for (size_t k = 0; k < 4; ++k) {
                const float g = sh.skin.vWeight[v * 4 + k];
                const size_t b = sh.skin.vBone[v * 4 + k];
                if (g <= 0 || b >= pal.size()) continue;
                pal[b].apply(&sh.rawPositions[v * 3], q);
                for (int c = 0; c < 3; ++c) o[c] += g * q[c];
                if (!normals) continue;
                pal[b].applyDir(&sh.rawNormals[v * 3], q);
                for (int c = 0; c < 3; ++c) n[c] += g * q[c];
            }
            for (size_t c = 0; c < 3; ++c) {
                sh.positions[v * 3 + c] = o[c];
                if (normals) sh.normals[v * 3 + c] = n[c];
            }
        }
    }
}

std::vector<float> triangles(const NifModel& m, const float place[16], const float stage[16]) {
    std::vector<float> t;
    for (const NifShape& sh : m.shapes)
        for (uint16_t i : sh.indices) {
            const float* p = &sh.positions[size_t(i) * 3];
            float w[3];
            for (int r = 0; r < 3; ++r) w[r] = place[r] * p[0] + place[4 + r] * p[1] + place[8 + r] * p[2] + place[12 + r];
            for (int r = 0; r < 3; ++r) t.push_back(stage[r] * w[0] + stage[4 + r] * w[1] + stage[8 + r] * w[2] + stage[12 + r]);
        }
    return t;
}

float hit(const std::vector<float>& tris, const float o[3], const float d[3]) {
    float best = 1e30f;
    for (size_t i = 0; i + 8 < tris.size(); i += 9) {
        const float *a = &tris[i], *b = a + 3, *c = a + 6;
        const float e1[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, e2[3] = {c[0] - a[0], c[1] - a[1], c[2] - a[2]};
        const float p[3] = {d[1] * e2[2] - d[2] * e2[1], d[2] * e2[0] - d[0] * e2[2], d[0] * e2[1] - d[1] * e2[0]};
        const float det = dot(e1, p);
        if (std::fabs(det) < 1e-12f) continue;
        const float s[3] = {o[0] - a[0], o[1] - a[1], o[2] - a[2]}, u = dot(s, p) / det;
        if (u < 0 || u > 1) continue;
        const float q[3] = {s[1] * e1[2] - s[2] * e1[1], s[2] * e1[0] - s[0] * e1[2], s[0] * e1[1] - s[1] * e1[0]};
        const float v = dot(d, q) / det, t = dot(e2, q) / det;
        if (v >= 0 && u + v <= 1 && t > 0) best = std::min(best, t);
    }
    return best;
}

struct Eye { float text = 0, behind = 0, covered = 0; };  // metros en el rayo peor, y % del cartel con algo más cerca

template <typename Hit> Eye measure(const float model[16], const float eye[3], Hit&& cast) {
    Eye out;
    float worst = 1e30f;
    int bad = 0, n = 0;
    for (int j = 0; j < 7; ++j)
        for (int i = 0; i < 25; ++i, ++n) {
            const float u = (i + 0.5f) / 25 - 0.5f, v = (j + 0.5f) / 7 - 0.5f;
            float d[3];
            for (int k = 0; k < 3; ++k) d[k] = model[12 + k] + model[k] * u + model[4 + k] * v - eye[k];
            const float l = std::sqrt(dot(d, d)), t = cast(eye, d);  // t: en veces la distancia al texto
            bad += t < 1;
            if (t < worst || !n) worst = t, out.text = l, out.behind = t > 1e20f ? 0 : t * l;
        }
    out.covered = 100.0f * bad / n;
    return out;
}

void print(const char* what, const Eye e[2]) {
    std::printf("    %-20s", what);
    for (int i = 0; i < 2; ++i) {
        std::printf(" ojo %s: texto %.3f m, ", i ? "der." : "izq.", e[i].text);
        if (e[i].behind > 0) std::printf("personaje %.3f m", e[i].behind);
        else std::printf("nadie detrás     ");
        std::printf(", detrás de él %3.0f%% |", e[i].covered);
    }
    std::puts("");
}

}  // namespace

int letrerosCommand(int argc, char** argv) {
    if (argc < 5) return 2;
    const std::string dir = argv[2], out = argv[4];
    std::string err, who;
    bool photos = false;
    for (int i = 5; i < argc; ++i) std::strcmp(argv[i], "--fotos") ? void(who = argv[i]) : void(photos = true);
    EsmFile esm;
    GameData gd;
    CellScene sc;
    if (!esm.load(dir + "/Fallout3.esm", &err) || !openGameData(esm, dir, gd, &err) || !buildCell(esm, gd, argv[3], sc, &err)) {
        std::fprintf(stderr, "error: %s\n", err.c_str());
        return 1;
    }
    CollisionWorld cw;
    cw.build(sc);
    placeActorsOnGround(sc, cw);
    uint32_t want = 0;
    if (!who.empty())
        if (const Record* r = esm.byEditorId(who)) want = r->formId;
    int pi = -1;
    for (size_t i = 0; i < sc.placements.size() && pi < 0; ++i) {
        const Placement& p = sc.placements[i];
        if (p.actor && sc.modelRig[size_t(p.model)] >= 0 && (who.empty() ? !p.hidden : p.refId == want || p.baseId == want)) pi = int(i);
    }
    if (pi < 0) { std::fprintf(stderr, "no está ese personaje\n"); return 1; }
    Placement& p = sc.placements[size_t(pi)];
    p.hidden = false;
    const ActorRig rig = sc.rigs[size_t(sc.modelRig[size_t(p.model)])];
    const NifModel original = sc.models[size_t(p.model)];
    const float ax = p.m[4], ay = p.m[5], al = std::hypot(ax, ay);
    const float front[2] = {ax / al, ay / al};
    const float heading = std::atan2(-front[0], -front[1]);  // el jugador, de cara a él
    std::printf("personaje %08X en %s\n", p.refId, argv[3]);

    // Los mismos cuadros que game_vr.cpp
    const TextPanel subOld = TextPanel::upright(0, 1.1f, 1.1f * 144 / 768, 1.5f, -0.38f);
    const TextPanel nameOld = TextPanel::upright(0, 0.8f, 0.8f * 34 / 640, 1.4f, -0.2f);
    const uint8_t paper[4] = {0, 0, 0, 170}, white[4] = {235, 235, 235, 255}, yellow[4] = {255, 220, 120, 255}, green[4] = {26, 255, 128, 255};
    vrtext::Canvas sub, name;
    sub.resize(768, 144), name.resize(640, 34);
    sub.fill(0, 62, 768, 144, paper);
    sub.text(12, 68, "Personaje", yellow), sub.text(12, 92, "Aquí va lo que dice, en una o dos líneas de subtítulos", white);
    const std::string label = "A: Hablar con Personaje";
    const int lw = int(label.size()) * 12 + 20;
    name.fill((640 - lw) / 2, 0, (640 + lw) / 2, 34, paper), name.text((640 - lw) / 2 + 10, 8, label, green);
    std::vector<Image> imgs;
    if (photos) {
        std::vector<uint8_t> buf;
        imgs.resize(sc.textures.size());
        for (size_t i = 0; i < sc.textures.size(); ++i)
            if (gd.read(sc.textures[i], buf)) decodeDds(buf.data(), buf.size(), imgs[i], 256);
    }

    int failures = 0;
    const float eyeHeight = 1.7f;
    float feet[3] = {0, 0, p.m[14]}, stage[16];
    const float head[3] = {0, eyeHeight, 0};
    std::vector<NifXform> world;
    TextDepth depth;
    // Más cerca no se llega: chocan los cilindros (asomando la cabeza en la habitación, sí)
    float radius, height;
    actorSize(sc, p, radius, height);
    const float closest = (CollisionWorld::kRadius + radius) / kUnits;
    std::printf("lo más cerca que se llega andando: %.2f m\n", closest);
    auto stand = [&](float metres, float t) {
        feet[0] = p.m[12] + front[0] * metres * kUnits, feet[1] = p.m[13] + front[1] * metres * kUnits;
        toStage(feet, heading, stage);
        rigWorld(rig, t, world);
        const float eye[3] = {feet[0], feet[1], feet[2] + eyeHeight * kUnits};
        depth.begin(eye);
        depth.addActor(sc, p, world);
        depth.view(head, stage);
    };
    auto eyes = [&](const TextPanel& panel, float dist, const std::vector<float>& tris, Eye e[2]) {
        float m[16];
        depth.modelAt(panel, dist, m);
        for (int i = 0; i < 2; ++i) {
            const float eye[3] = {i ? kHalfIpd : -kHalfIpd, eyeHeight, 0};
            e[i] = measure(m, eye, [&](const float* o, const float* d) { return hit(tris, o, d); });
        }
    };
    for (float metres : {closest, 0.7f, 1.0f, 1.3f, 1.55f, 2.5f}) {
        if (metres < closest) continue;
        stand(metres, 1);
        TextPanel over = nameOld;
        depth.above(p.refId, 1, 0, 10, over);
        depth.update(0.014f, {});  // recién aparecidos
        depth.update(0.014f, {subOld, over});
        NifModel posed;
        bake(original, world, posed);
        const std::vector<float> tris = triangles(posed, p.m, stage);
        std::printf("a %.2f m (de eje a eje): carteles a %.3f m\n", metres, depth.distance());
        Eye e[2];
        eyes(nameOld, nameOld.dist, tris, e), print("nombre, antes", e);
        eyes(over, std::min(over.dist, depth.distance()), tris, e), print("nombre, ahora", e);
        failures += e[0].covered > 0 || e[1].covered > 0;
        eyes(subOld, subOld.dist, tris, e), print("subtítulos, antes", e);
        eyes(subOld, std::min(subOld.dist, depth.distance()), tris, e), print("subtítulos, ahora", e);
        failures += e[0].covered > 0 || e[1].covered > 0;
        if (!photos || (metres != 0.7f && metres != 1.0f)) continue;
        sc.models[size_t(p.model)] = posed;
        for (int now = 0; now < 2; ++now) {
            std::vector<PreviewQuad> quads;
            for (int k = 0; k < 2; ++k) {
                const TextPanel& t = k ? subOld : now ? over : nameOld;
                float m[16];
                depth.modelAt(t, now ? std::min(t.dist, depth.distance()) : t.dist, m);
                PreviewQuad q;
                auto back = [&](const float* v, float* o, float s) { for (int c = 0; c < 3; ++c) o[c] = dot(&stage[c * 4], v) * kUnits * kUnits * s; };
                const float c[3] = {m[12] - stage[12], m[13] - stage[13], m[14] - stage[14]};
                back(c, q.center, 1), back(m, q.right, 0.5f), back(m + 4, q.up, 0.5f);
                const vrtext::Canvas& cv = k ? sub : name;
                q.w = cv.w, q.h = cv.h, q.rgba = &cv.px;
                quads.push_back(q);
            }
            setPreviewQuads(&quads);
            for (int i = 0; i < 2; ++i) {
                PreviewCamera cam;
                const float side = (i ? kHalfIpd : -kHalfIpd) * kUnits;
                cam.pos[0] = feet[0] + std::cos(heading) * side, cam.pos[1] = feet[1] - std::sin(heading) * side;
                cam.pos[2] = feet[2] + eyeHeight * kUnits;
                cam.heading = heading;
                cam.exposure = 1.6f;
                char path[512];
                std::snprintf(path, sizeof path, "%s_%03d_%s_%s.png", out.c_str(), int(metres * 100), now ? "ahora" : "antes", i ? "der" : "izq");
                if (!renderPreview(sc, imgs, cam, 900, 720, path)) return 1;
            }
            setPreviewQuads(nullptr);
        }
        sc.models[size_t(p.model)] = original;
    }

    // Andando hacia él y volviendo, a 72 por segundo: ningún fotograma detrás, y sin saltos de distancia
    {
        float last = 0, jump = 0, moved = 0;
        int checked = 0, behind = 0;
        depth.update(0.014f, {});
        for (int f = 0; f < 72 * 6; ++f) {
            const float t = f / 72.0f, metres = closest + (t < 2 ? (2 - t) * 1.0f : t < 4 ? 0.0f : (t - 4) * 1.0f);
            stand(metres, t);
            TextPanel over = nameOld;
            depth.above(p.refId, 1 / 72.0f, 0, 10, over);
            const float d = depth.update(1 / 72.0f, {subOld, over});
            if (f) jump = std::max(jump, std::fabs(d / last - 1));
            if (t > 2.5f && t < 4) moved += std::fabs(d - last);
            last = d;
            if (f % 8) continue;
            NifModel posed;
            bake(original, world, posed);
            const std::vector<float> tris = triangles(posed, p.m, stage);
            for (const TextPanel& q : {over, subOld}) {
                Eye e[2];
                eyes(q, std::min(q.dist, d), tris, e);
                ++checked;
                behind += e[0].covered > 0 || e[1].covered > 0;
            }
        }
        std::printf("acercándose y alejándose: %d de %d carteles detrás; mayor cambio de distancia en un fotograma %.1f%%; parado, se mueve %.3f m en 1,5 s\n",
                    behind, checked, jump * 100, moved);
        failures += behind;
    }

    // Subtítulos contra paredes, puertas y muebles: desde donde está el personaje, girando y a varios pasos
    {
        depth.ray = [&](const float from[3], const float dir[3], float maxDist) {
            CollisionWorld::RayHit h;
            return cw.raycast(from, dir, maxDist, h) ? h.t : -1.0f;
        };
        int views = 0, old = 0, now = 0;
        const float base[3] = {p.m[12], p.m[13], p.m[14]};
        for (int s = 0; s < 9; ++s)
            for (int a = 0; a < 24; ++a) {
                float at[3] = {base[0] + (s % 3 - 1) * 60.0f, base[1] + (s / 3 - 1) * 60.0f, base[2]}, z;
                if (!cw.groundHeight(at[0], at[1], base[2] + 40, base[2] - 40, z)) continue;
                at[2] = z;
                cw.pushOut(at);
                toStage(at, a * kPi / 12, stage);
                depth.begin(at);
                depth.view(head, stage);
                depth.update(0.014f, {});
                float d = 0;
                for (int f = 0; f < 4; ++f) d = depth.update(0.014f, {subOld});
                ++views;
                for (int k = 0; k < 2; ++k) {
                    float m[16];
                    depth.modelAt(subOld, k ? std::min(d, subOld.dist) : subOld.dist, m);
                    bool bad = false;
                    for (int i = 0; i < 2; ++i) {
                        const float eye[3] = {i ? kHalfIpd : -kHalfIpd, eyeHeight, 0};
                        bad = bad || measure(m, eye, [&](const float* o, const float* v) {
                            float from[3], dir[3], q[3] = {o[0] - stage[12], o[1] - stage[13], o[2] - stage[14]};
                            const float l = std::sqrt(dot(v, v));
                            for (int c = 0; c < 3; ++c) from[c] = dot(&stage[c * 4], q) * kUnits * kUnits, dir[c] = dot(&stage[c * 4], v) * kUnits / l;
                            CollisionWorld::RayHit h;
                            return cw.raycast(from, dir, l * kUnits, h) ? h.t / kUnits / l : 1e30f;
                        }).covered > 0;
                    }
                    (k ? now : old) += bad;
                }
            }
        std::printf("subtítulos contra paredes y muebles: detrás en %d de %d vistas antes, %d ahora\n", old, views, now);
    }
    std::printf("%s\n", failures ? "MAL: hay texto detrás del personaje" : "bien: ningún texto detrás del personaje");
    return failures ? 1 : 0;
}
