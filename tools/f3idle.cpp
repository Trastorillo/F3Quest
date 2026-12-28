// f3info idle <carpeta Data> <celda> <salida.png> <segundo> [--ojos X Y Z giro] PERSONAJE=IDLE[@MARCADOR] ...
// Pinta una celda con personajes haciendo animaciones sueltas (registros IDLE) en ese segundo. PERSONAJE es el EditorID
// de la referencia; "jugador" pone la cámara en la de su esqueleto (CG00: la vista del recién nacido). OBJETO=grupo:Forward:
// la secuencia de un objeto, como con PlayGroup. Lee también los DLC.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cstdlib>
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
#include "world/collision.h"
#include "world/door_anim.h"
#include "world/idle.h"

using namespace f3;

bool openGameData(const EsmFile& esm, const std::string& dir, GameData& gd, std::string* err);  // f3info.cpp

static bool refPlace(const EsmFile& esm, const std::string& edid, float pos[3], float rot[3], uint32_t* id = nullptr) {
    // También un sitio suelto: "x,y,z,giro" (grados, horario desde +Y)
    if (std::sscanf(edid.c_str(), "%f,%f,%f,%f", &pos[0], &pos[1], &pos[2], &rot[2]) == 4) {
        rot[0] = rot[1] = 0;
        rot[2] *= 3.14159265f / 180;
        return true;
    }
    const Record* r = esm.byEditorId(edid);
    if (!r) return false;
    if (id) *id = r->formId;
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (!esm.subRecords(*r, subs, scratch)) return false;
    for (const SubRecord& s : subs)
        if (s.type == fourcc("DATA") && s.size >= 24) {
            std::memcpy(pos, s.data, 12);
            std::memcpy(rot, s.data + 12, 12);
            return true;
        }
    return false;
}

int idleCommand(int argc, char** argv) {
    if (argc < 7) return 2;
    std::string dir = argv[2], err;
    EsmFile esm;
    GameData gd;
    if (!loadGame(esm, dir, &err) || !openGameData(esm, dir, gd, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
    CellScene sc;
    if (!buildCell(esm, gd, argv[3], sc, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
    CollisionWorld cw;
    cw.build(sc);
    placeActorsOnGround(sc, cw);
    PreviewCamera cam;
    std::memcpy(cam.pos, sc.spawn, sizeof(cam.pos));
    cam.pos[2] += 112;
    cam.heading = sc.spawnYaw;
    cam.fovDeg = 90;
    const float t = float(std::atof(argv[5]));
    IdlePlayer idles;
    idles.init(&esm, &gd);
    for (int i = 6; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--inclinar" && i + 1 < argc) { cam.pitch = float(std::atof(argv[++i])) * 3.14159265f / 180; continue; }
        if (a == "--ojos" && i + 4 < argc) {
            for (int k = 0; k < 3; ++k) cam.pos[k] = float(std::atof(argv[++i]));
            cam.heading = float(std::atof(argv[++i])) * 3.14159265f / 180;
            continue;
        }
        size_t eq = a.find('='), at = a.find('@');
        if (eq == std::string::npos) return 2;
        std::string who = a.substr(0, eq), idle = a.substr(eq + 1, at == std::string::npos ? at : at - eq - 1);
        int anchor = -1;  // "kf^" ancla al final (sentarse), "kf^0" al principio
        std::string match;  // "kf^1~sentado.kf": postura con la que casar
        if (size_t c = idle.find('~'); c != std::string::npos) match = idle.substr(c + 1), idle.resize(c);
        if (size_t c = idle.find('^'); c != std::string::npos) anchor = idle.substr(c + 1) == "0" ? 0 : 1, idle.resize(c);
        float pos[3], rot[3];
        bool placed = at != std::string::npos && refPlace(esm, a.substr(at + 1), pos, rot);
        if (who == "jugador") {
            if (!placed) { std::fprintf(stderr, "sin marcador\n"); return 1; }
            std::vector<uint8_t> buf;
            NifModel skel;
            if (!gd.read("meshes\\characters\\_1stperson\\skeleton.nif", buf) || !loadNif(buf.data(), buf.size(), skel)) return 1;
            idles.play(0x14, idle, 0);
            std::vector<NifXform> w;
            if (!idles.pose(0x14, skel, t, w)) { std::fprintf(stderr, "sin animación\n"); return 1; }
            NifXform actor;
            float c = std::cos(rot[2]), s = std::sin(rot[2]);  // horario desde +Y
            actor.r[0] = c; actor.r[1] = s; actor.r[3] = -s; actor.r[4] = c;
            std::memcpy(actor.t, pos, sizeof(pos));
            for (const char* n : {"Bip01", "Bip01 NonAccum", "Bip01 Head", "Camera1st"}) {
                int ni = skel.findNode(n);
                if (ni < 0) { std::printf("  %s: no está\n", n); continue; }
                NifXform x = actor * w[size_t(ni)];
                std::printf("  %-15s (%.1f %.1f %.1f)  X(%.2f %.2f %.2f) Y(%.2f %.2f %.2f) Z(%.2f %.2f %.2f)\n", n, x.t[0], x.t[1],
                            x.t[2], x.r[0], x.r[3], x.r[6], x.r[1], x.r[4], x.r[7], x.r[2], x.r[5], x.r[8]);
                if (std::strcmp(n, "Camera1st") == 0) {
                    std::memcpy(cam.pos, x.t, sizeof(cam.pos));
                    cam.heading = std::atan2(x.r[1], x.r[4]);
                    cam.pitch = std::asin(std::fmax(-1.0f, std::fmin(1.0f, x.r[7])));
                }
            }
            continue;
        }
        float p0[3], r0[3];
        uint32_t id = 0;
        if (!refPlace(esm, who, p0, r0, &id)) { std::fprintf(stderr, "no está %s\n", who.c_str()); return 1; }
        for (Placement& p : sc.placements) {
            if (p.refId != id) continue;
            if (placed) movePlacement(p, pos, rot);
            p.hidden = false;
            if (idle.rfind("grupo:", 0) == 0) {
                DoorAnimator anim;
                const float d = anim.playSequence(sc, int(&p - sc.placements.data()), idle.c_str() + 6, t);
                std::printf("  %s: %s %.2f s\n", who.c_str(), idle.c_str() + 6, d);
                const std::vector<NifXform>* delta = anim.shapeDeltas(int(&p - sc.placements.data()));
                if (!delta) break;  // en su sitio, como se ve en el juego si no trae la secuencia
                NifModel m = sc.models[size_t(p.model)];
                for (size_t g = 0; g < m.shapes.size() && g < delta->size(); ++g)
                    for (size_t v = 0; v + 2 < m.shapes[g].positions.size(); v += 3) {
                        float o[3];
                        (*delta)[g].apply(&m.shapes[g].positions[v], o);
                        std::memcpy(&m.shapes[g].positions[v], o, sizeof(o));
                    }
                sc.modelRig.push_back(-1);
                sc.shapeTexture.push_back(std::vector<int>(sc.shapeTexture[size_t(p.model)]));
                p.model = int(sc.models.size());
                sc.models.push_back(std::move(m));
                break;
            }
            int ri = sc.modelRig[size_t(p.model)];
            if (ri < 0) { std::printf("  %s: sin esqueleto\n", who.c_str()); break; }
            const NifModel& skel = *sc.rigs[size_t(ri)].skeleton;
            std::printf("  %s: %.2f s\n", who.c_str(), idles.play(id, idle, 0, anchor, match));
            std::vector<NifXform> w, pal;
            if (!idles.pose(id, skel, t, w)) break;
            NifModel m = sc.models[size_t(p.model)];
            for (NifShape& sh : m.shapes) {
                skinPalette(sh.skin, w, pal);
                for (size_t v = 0; v * 3 < sh.rawPositions.size() && v * 4 < sh.skin.vBone.size(); ++v) {
                    float o[3] = {0, 0, 0}, on[3] = {0, 0, 0};
                    for (int k = 0; k < 4; ++k) {
                        float g = sh.skin.vWeight[v * 4 + size_t(k)];
                        uint16_t b = sh.skin.vBone[v * 4 + size_t(k)];
                        if (g <= 0 || b >= pal.size()) continue;
                        float q[3];
                        pal[b].apply(&sh.rawPositions[v * 3], q);
                        for (int c = 0; c < 3; ++c) o[c] += g * q[c];
                        if (sh.rawNormals.size() == sh.rawPositions.size()) {
                            pal[b].applyDir(&sh.rawNormals[v * 3], q);
                            for (int c = 0; c < 3; ++c) on[c] += g * q[c];
                        }
                    }
                    for (size_t c = 0; c < 3; ++c) {
                        sh.positions[v * 3 + c] = o[c];
                        if (sh.normals.size() == sh.positions.size()) sh.normals[v * 3 + c] = on[c];
                    }
                }
            }
            int head = skel.findNode("Bip01 Head");
            for (const char* n : {"Bip01", "Bip01 NonAccum", "Bip01 Pelvis", "Bip01 L Foot"})
                if (int ni = skel.findNode(n); ni >= 0)
                    std::printf("    %-15s reposo (%.0f %.0f %.0f) -> (%.0f %.0f %.0f)\n", n, skel.nodes[size_t(ni)].world.t[0],
                                skel.nodes[size_t(ni)].world.t[1], skel.nodes[size_t(ni)].world.t[2], w[size_t(ni)].t[0],
                                w[size_t(ni)].t[1], w[size_t(ni)].t[2]);
            if (head >= 0) {
                float h[3], f[3], ax[3] = {0, 1, 0};
                w[size_t(head)].applyDir(ax, f);
                for (int c = 0; c < 3; ++c) h[c] = p.m[c] * w[size_t(head)].t[0] + p.m[4 + c] * w[size_t(head)].t[1] + p.m[8 + c] * w[size_t(head)].t[2] + p.m[12 + c];
                float fw[3];
                for (int c = 0; c < 3; ++c) fw[c] = p.m[c] * f[0] + p.m[4 + c] * f[1] + p.m[8 + c] * f[2];
                std::printf("    cabeza (%.0f %.0f %.0f) mira a (%.2f %.2f %.2f); origen (%.0f %.0f %.0f)\n", h[0], h[1], h[2], fw[0], fw[1],
                            fw[2], p.m[12], p.m[13], p.m[14]);
            }
            sc.modelRig.push_back(ri);
            sc.shapeTexture.push_back(std::vector<int>(sc.shapeTexture[size_t(p.model)]));
            p.model = int(sc.models.size());
            sc.models.push_back(std::move(m));
            break;
        }
    }
    std::vector<Image> imgs(sc.textures.size());
    std::vector<uint8_t> buf;
    for (size_t i = 0; i < sc.textures.size(); ++i)
        if (gd.read(sc.textures[i], buf)) decodeDds(buf.data(), buf.size(), imgs[i], 256);
    if (!renderPreview(sc, imgs, cam, 960, 720, argv[4])) { std::fprintf(stderr, "no se pudo escribir\n"); return 1; }
    std::printf("%s: cámara (%.0f %.0f %.0f), rumbo %.0f°, inclinación %.0f°\n", argv[4], cam.pos[0], cam.pos[1], cam.pos[2],
                cam.heading * 57.2958f, cam.pitch * 57.2958f);
    return 0;
}
