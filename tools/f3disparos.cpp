// Órdenes de f3info para los efectos que aparecen al momento (disparos, impactos, explosiones y sangre):
//   f3info disparos <Data> inventario     qué modelos, luces, sonidos y marcas piden PROJ, EXPL, IPDS/IPCT, BPTD y EFSH, cuántos
//                                         registros los usan y qué trae dentro cada modelo
//   f3info disparos <Data> hoja <base> <modelo>[:segundos[,distancia]]...
//                                         cada modelo solo, de lado, en varios momentos: <base>_<modelo>_<n>.png
//   f3info disparos <Data> foto <celda> <base> [opciones]
//                                         el combate de verdad en una celda interior, visto por el jugador: <base>_<n>.png
//       --arma WEAP   --en x,y,z (pies)   --rumbo g   --cabeceo g   --tiros n   --momentos s,s,...
//       --a PERSONAJE [--dist u] [--parte cabeza]   se pone delante de él y le dispara
//       --suyo                            dispara él, no el jugador
//       --con WEAP                        con --a: lleva esa arma (nada: ninguna)   --pelea   con --a: pelea él solo, como en el juego (la
//                                         cámara de --aparte lo sigue, y se le ve a él solo, con luz de estudio; el momento 0, antes de empezar)
//       --explota EXPL                    hace explotar esto donde apunta
//       --corta                           le arranca un miembro
//   f3info disparos <Data> coste <celda>  un tiroteo cargado: partículas, dibujados y ms
//       --aparte g,u                      mira desde u unidades, girado g grados alrededor de donde apunta
#include <algorithm>
#include <cmath>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "data/bsa.h"
#include "data/esm.h"
#include "data/game_files.h"
#include "data/nif.h"
#include "data/nif_fx.h"
#include "preview.h"
#include "world/actor.h"
#include "world/cell.h"
#include "world/collision.h"
#include "world/combat.h"
#include "world/combat_body.h"
#include "world/exposure.h"
#include "world/fx_burst.h"
#include "world/weapon.h"

using namespace f3;

namespace {

bool openAll(const std::string& dir, EsmFile& esm, GameData& gd) {
    std::string err;
    if (!esm.load(dir + "/Fallout3.esm", &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return false; }
    for (const char* dlc : {"Anchorage.esm", "ThePitt.esm", "BrokenSteel.esm", "PointLookout.esm", "Zeta.esm"})
        if (!esm.addPlugin(dir + "/" + dlc, &err)) std::fprintf(stderr, "aviso: %s\n", err.c_str());
    for (const std::string& pl : esm.plugins())
        for (const std::string& n : pluginArchives(pl)) {
            auto a = std::make_unique<BsaArchive>();
            if (!a->open(dir + "/" + n, &err)) { std::fprintf(stderr, "aviso: %s\n", err.c_str()); continue; }
            gd.addArchive(std::move(a));
        }
    return true;
}
uint32_t u32(const uint8_t* p) { uint32_t v; std::memcpy(&v, p, 4); return v; }
float f32(const uint8_t* p) { float v; std::memcpy(&v, p, 4); return v; }
std::string zstr(const SubRecord& s) {
    const char* c = reinterpret_cast<const char*>(s.data);
    return std::string(c, strnlen(c, s.size));
}
std::string meshKey(const std::string& m) {
    std::string k = BsaArchive::normalize(m);
    return k.rfind("meshes\\", 0) == 0 ? k : "meshes\\" + k;
}

int inventory(const std::string& dir) {
    EsmFile esm;
    GameData gd;
    if (!openAll(dir, esm, gd)) return 1;
    auto name = [&](uint32_t id) { const Record* r = id ? esm.byFormId(id) : nullptr; return r ? esm.editorId(*r) : std::string("-"); };
    std::map<std::string, std::map<std::string, int>> models;  // modelo -> para qué y cuántas veces
    std::vector<SubRecord> ss;
    std::vector<uint8_t> sc;
    std::printf("== PROJ (tipo 1 misil 2 granada 4 rayo 8 llama)\n");
    for (const Record& r : esm.records()) {
        if (r.type != fourcc("PROJ") || !esm.subRecords(r, ss, sc)) continue;
        std::string model, flash;
        const uint8_t* d = nullptr;
        for (const SubRecord& s : ss) {
            if (s.type == fourcc("MODL")) model = zstr(s);
            else if (s.type == fourcc("NAM1")) flash = zstr(s);
            else if (s.type == fourcc("DATA") && s.size >= 52) d = s.data;
        }
        if (!d) continue;
        const uint32_t fl = u32(d) & 0xffff, type = u32(d) >> 16;
        std::printf("  %-34s ind %04x tipo %u vel %.0f alc %.0f luz %s destello-luz %s traz %.2f dur %.3f fund %.2f expl %s | %s | %s\n", esm.editorId(r).c_str(), fl, type,
                    double(f32(d + 8)), double(f32(d + 12)), name(u32(d + 16)).c_str(), name(u32(d + 20)).c_str(), double(f32(d + 24)), double(f32(d + 44)), double(f32(d + 48)), name(u32(d + 36)).c_str(), model.c_str(), flash.c_str());
        if (!model.empty()) ++models[meshKey(model)][type == 4 ? "rayo" : type == 8 ? "llama" : "proyectil"];
        if (!flash.empty()) ++models[meshKey(flash)]["fogonazo"];
    }
    std::printf("== EXPL\n");
    for (const Record& r : esm.records()) {
        if (r.type != fourcc("EXPL")) continue;
        ExplosionStats x;
        if (!readExplosion(esm, r.formId, x)) continue;
        uint32_t place = 0;
        esm.subRecords(r, ss, sc);
        for (const SubRecord& s : ss) if (s.type == fourcc("INAM") && s.size >= 4) place = u32(s.data);
        std::printf("  %-34s ind %02x radio %.0f luz %s impactos %s deja %s | %s\n", x.edid.c_str(), x.flags, double(x.radius), name(x.light).c_str(), name(x.impactData).c_str(), name(place).c_str(), x.model.c_str());
        if (!x.model.empty()) ++models[meshKey(x.model)]["explosión"];
    }
    static const char* mats[] = {"piedra", "tierra", "hierba", "cristal", "metal", "madera", "orgánico", "tela", "agua", "metal hueco", "bicho", "brillante"};
    std::printf("== IPDS\n");
    for (const Record& r : esm.records()) {
        if (r.type != fourcc("IPDS")) continue;
        std::printf("  %s:", esm.editorId(r).c_str());
        esm.subRecords(r, ss, sc);
        for (const SubRecord& s : ss)
            if (s.type == fourcc("DATA"))
                for (uint32_t i = 0; i * 4 + 4 <= s.size && i < 12; ++i) std::printf(" %s=%s", mats[i], name(u32(s.data + i * 4)).c_str());
        std::printf("\n");
    }
    std::printf("== IPCT\n");
    for (const Record& r : esm.records()) {
        if (r.type != fourcc("IPCT") || !esm.subRecords(r, ss, sc)) continue;
        std::string model;
        std::printf("  %-34s", esm.editorId(r).c_str());
        for (const SubRecord& s : ss) {
            if (s.type == fourcc("MODL")) model = zstr(s), std::printf(" | %s", model.c_str());
            else if (s.type == fourcc("DATA") && s.size >= 24)
                std::printf(" | dur %.2f orient %u áng %.0f radio %.0f nivel %u ind %u", double(f32(s.data)), u32(s.data + 4), double(f32(s.data + 8)), double(f32(s.data + 12)), u32(s.data + 16), u32(s.data + 20));
            else if (s.type == fourcc("DODT") && s.size >= 36)
                std::printf(" | marca %.0f-%.0f x %.0f-%.0f prof %.0f brillo %.0f par %.2f pasos %u ind %02x col %02x%02x%02x", double(f32(s.data)), double(f32(s.data + 4)), double(f32(s.data + 8)), double(f32(s.data + 12)),
                            double(f32(s.data + 16)), double(f32(s.data + 20)), double(f32(s.data + 24)), s.data[28], s.data[29], s.data[32], s.data[33], s.data[34]);
            else if (s.type == fourcc("DNAM") && s.size >= 4) {
                std::vector<SubRecord> ts;
                std::vector<uint8_t> t2;
                if (const Record* tx = esm.byFormId(u32(s.data)); tx && esm.subRecords(*tx, ts, t2))
                    for (const SubRecord& t : ts) if (t.type == fourcc("TX00")) std::printf(" | %s", zstr(t).c_str());
            } else if (s.type == fourcc("SNAM") && s.size >= 4) std::printf(" | son %s", name(u32(s.data)).c_str());
        }
        std::printf("\n");
        if (!model.empty()) ++models[meshKey(model)]["impacto"];
    }
    std::printf("== BPTD\n");
    std::map<std::string, int> bits;
    for (const Record& r : esm.records()) {
        if (r.type != fourcc("BPTD")) continue;
        if (auto b = readBodyParts(esm, r.formId))
            for (const BodyPartDef& p : b->parts)
                ++bits["cortar: " + name(p.severExplosion) + " / " + name(p.severImpact) + " / " + name(p.severDebris)], ++bits["reventar: " + name(p.explodeExplosion) + " / " + name(p.explodeImpact) + " / " + name(p.explodeDebris)];
    }
    for (auto& [k, n] : bits) std::printf("  x%d %s\n", n, k.c_str());
    // EFSH: velos y partículas sobre el cuerpo (fuego, hielo, desintegrar). Solo la cuenta: van con la malla del personaje
    std::printf("== EFSH\n");
    for (const Record& r : esm.records()) {
        if (r.type != fourcc("EFSH") || !esm.subRecords(r, ss, sc)) continue;
        std::printf("  %-34s", esm.editorId(r).c_str());
        for (const SubRecord& s : ss)
            if (s.type == fourcc("ICON") || s.type == fourcc("ICO2")) std::printf(" | %s %s", s.type == fourcc("ICON") ? "velo" : "partículas", zstr(s).c_str());
        std::printf("\n");
    }
    std::printf("== Modelos\n");
    for (auto& [k, use] : models) {
        std::printf("  %s:", k.c_str());
        for (auto& [u, n] : use) std::printf(" %s x%d", u.c_str(), n);
        std::vector<uint8_t> b;
        NifModel m;
        NifFx fx;
        NifSequences sq;
        std::string err;
        if (!gd.read(k, b)) { std::printf(" | NO ESTÁ\n"); continue; }
        if (!loadNif(b.data(), b.size(), m, &err, true)) { std::printf(" | no se lee: %s\n", err.c_str()); continue; }
        loadNifFx(b.data(), b.size(), m, fx);
        loadNifSequences(b.data(), b.size(), sq);
        size_t tris = 0;
        float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
        for (const NifShape& s : m.shapes) {
            tris += s.indices.size() / 3;
            for (size_t i = 0; i < s.positions.size(); ++i) lo[i % 3] = std::min(lo[i % 3], s.positions[i]), hi[i % 3] = std::max(hi[i % 3], s.positions[i]);
        }
        std::printf(" | formas %zu (%zu tri) sistemas %zu nodos %zu", m.shapes.size(), tris, fx.systems.size(), fx.nodes.size());
        if (tris) std::printf(" caja (%.0f %.0f %.0f)-(%.0f %.0f %.0f)", double(lo[0]), double(lo[1]), double(lo[2]), double(hi[0]), double(hi[1]), double(hi[2]));
        for (const NifSequence& s : sq.sequences) std::printf(" [%s %.2f s]", s.name.c_str(), double(s.anim.duration));
        for (const std::string& s : fx.skipped) std::printf(" -%s", s.c_str());
        std::printf("\n");
    }
    return 0;
}

}  // namespace

namespace {

constexpr float kDt = 1.0f / 72;
constexpr float kDeg = 3.14159265f / 180;

FxView viewOf(const PreviewCamera& cam) {
    FxView v;
    std::memcpy(v.eye, cam.pos, sizeof(v.eye));
    v.fwd[0] = std::sin(cam.heading) * std::cos(cam.pitch), v.fwd[1] = std::cos(cam.heading) * std::cos(cam.pitch), v.fwd[2] = std::sin(cam.pitch);
    return v;
}
std::vector<float> numbers(const std::string& s) {
    std::vector<float> out;
    for (size_t i = 0; i < s.size();) {
        out.push_back(float(std::atof(s.c_str() + i)));
        const size_t c = s.find(',', i);
        i = c == std::string::npos ? s.size() : c + 1;
    }
    return out;
}

int sheet(int argc, char** argv) {
    EsmFile esm;
    GameData gd;
    if (!openAll(argv[2], esm, gd)) return 1;
    CellScene empty;
    for (int k = 0; k < 3; ++k) empty.ambientG[k] = 0.7f;
    for (int a = 5; a < argc; ++a) {
        std::string path = argv[a];
        float seconds = 0, away = 0;
        if (const size_t c = path.rfind(':'); c != std::string::npos && c > 2) {
            const std::vector<float> n = numbers(path.substr(c + 1));
            seconds = n.empty() ? 0 : n[0], away = n.size() > 1 ? n[1] : 0;
            path.resize(c);
        }
        BurstFx b(gd, BurstFx::addOnsOf(esm));
        b.wantImages = true;
        b.maxTexture = 512;
        const int model = b.want(path);
        if (!b.hasArt(model)) { std::printf("%s: nada que pintar\n", path.c_str()); continue; }
        float m[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        BurstSpec spec;
        spec.hold = seconds;
        b.launch(model, m, spec);
        const Placement& p = b.scene.placements[0];
        PreviewCamera cam;
        const float d = away > 0 ? away : std::clamp(p.radius * 1.2f, 25.0f, 700.0f);
        cam.pos[0] = d, cam.pos[1] = std::clamp(p.center[1], -d, d) * (away > 0 ? 0.0f : 0.5f), cam.pos[2] = std::clamp(p.center[2], -d, d) * (away > 0 ? 0.0f : 0.5f);
        cam.heading = -90 * kDeg;
        const float length = seconds > 0 ? seconds : b.modelLength(model);
        const std::string name = path.substr(path.find_last_of("\\/") + 1);
        std::printf("%s: dura %.2f s, radio %.0f, %zu formas, %zu sistemas, luz %s\n", path.c_str(), double(length), double(p.radius),
                    b.scene.models[0].shapes.size(), b.scene.models[0].fx ? b.scene.models[0].fx->systems.size() : size_t(0), "-");
        FxFrame frame;
        float t = 0;
        int shot = 0;
        for (float at : {0.015f, 0.08f, 0.2f, 0.5f, 1.0f, 2.0f}) {
            FxView v = viewOf(cam);
            for (; t < at; t += kDt) {
                b.tick(kDt);
                frame.begin(v);
                b.update(v, frame, [](int i) { return uint32_t(i + 1); });
                frame.finish();
            }
            PreviewFx pfx;
            pfx.frame = &frame, pfx.burst = &b.scene, pfx.burstFx = &b.fx(), pfx.burstImages = &b.images;
            setPreviewFx(&pfx);
            renderPreview(empty, {}, cam, 320, 320, std::string(argv[4]) + "_" + name + "_" + std::to_string(shot++) + ".png");
            setPreviewFx(nullptr);
            std::printf("   %.2f s: %d partículas, vivo %d\n", double(t), frame.particles, b.active());
        }
    }
    return 0;
}

// La celda con sus personajes posados, las armas que se ven y las luces breves encima, para la vista previa
struct Stage {
    const GameData& gd;
    std::map<std::string, int> tex;
    std::vector<Image> images;
    int texture(CellScene& sc, std::string t) {
        if (t.empty()) return -1;
        t = BsaArchive::normalize(t);
        if (t.rfind("textures\\", 0) != 0) t = "textures\\" + t;
        auto [it, fresh] = tex.try_emplace(t, int(sc.textures.size()));
        if (fresh) {
            sc.textures.push_back(t);
            images.emplace_back();
            std::vector<uint8_t> buf;
            if (gd.read(t, buf)) decodeDds(buf.data(), buf.size(), images.back(), 512);
        }
        return it->second;
    }
    void addModel(CellScene& sc, const std::string& path, const float m[16], const PreviewCamera& cam) {
        NifModel nif, keep;
        if (!loadHeldModel(gd, meshKey(path), nif)) return;
        std::vector<int> ti;
        for (NifShape& s : nif.shapes) {
            if (s.startsHidden || s.positions.empty()) continue;
            ti.push_back(texture(sc, s.diffuse));
            keep.shapes.push_back(std::move(s));
        }
        Placement p{};
        p.model = int(sc.models.size());
        std::memcpy(p.m, m, sizeof(p.m));
        std::memcpy(p.center, &m[12], sizeof(p.center));
        p.radius = 60;
        (void)cam;
        sc.models.push_back(std::move(keep));
        sc.shapeTexture.push_back(ti);
        sc.modelRig.push_back(-1);
        relight(sc, p);
        sc.placements.push_back(p);
    }
};

int photo(int argc, char** argv) {
    if (argc < 6) return 2;
    const std::string cell = argv[4], base = argv[5];
    std::string gun = "Weap10mmPistol", who, boom, theirs;
    std::vector<float> at, moments{0.02f, 0.1f, 0.3f, 1.0f}, apart;
    float yaw = 1e9f, pitch = 0, dist = 220;
    int shots = 1;
    bool his = false, brawl = false, cut = false, head = false;
    for (int i = 6; i < argc; ++i) {
        const std::string a = argv[i];
        const char* v = i + 1 < argc ? argv[i + 1] : "";
        if (a == "--arma") gun = v, ++i;
        else if (a == "--en") at = numbers(v), ++i;
        else if (a == "--rumbo") yaw = float(std::atof(v)) * kDeg, ++i;
        else if (a == "--cabeceo") pitch = float(std::atof(v)) * kDeg, ++i;
        else if (a == "--tiros") shots = std::atoi(v), ++i;
        else if (a == "--momentos") moments = numbers(v), ++i;
        else if (a == "--a") who = v, ++i;
        else if (a == "--dist") dist = float(std::atof(v)), ++i;
        else if (a == "--explota") boom = v, ++i;
        else if (a == "--aparte") apart = numbers(v), ++i;
        else if (a == "--suyo") his = true;
        else if (a == "--con") theirs = v, ++i;
        else if (a == "--pelea") his = brawl = true;
        else if (a == "--corta") cut = true;
        else if (a == "--cabeza") head = true;
        else return 2;
    }
    EsmFile esm;
    GameData gd;
    if (!openAll(argv[2], esm, gd)) return 1;
    CellScene sc;
    std::string err;
    if (!buildCell(esm, gd, cell, sc, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
    CollisionWorld cw;
    cw.build(sc);
    // Al que se pide, activado aunque lo tenga que activar un guion
    if (!who.empty())
        for (Placement& p : sc.placements)
            if (const Record* r = p.actor && p.baseId ? esm.byFormId(p.baseId) : nullptr; r && esm.editorId(*r).find(who) != std::string::npos) p.hidden = p.disabled = false;
    placeActorsOnGround(sc, cw);
    CombatWorld w(esm, gd);
    w.bursts().wantImages = true;
    w.bursts().maxTexture = 512;
    w.log = [](const std::string& s) { std::printf("%s\n", s.c_str()); };
    w.setScene(&sc, &cw);
    Combatant* target = nullptr;
    for (const Combatant& c : w.combatants())
        if (!who.empty() && c.edid.find(who) != std::string::npos && !c.off && !target) target = w.combatant(c.ref);
    if (!who.empty() && !target) {
        std::fprintf(stderr, "no está %s; hay:", who.c_str());
        for (const Combatant& c : w.combatants()) std::fprintf(stderr, " %s", c.edid.c_str());
        std::fprintf(stderr, "\n");
        return 1;
    }
    if (target && !theirs.empty()) {
        const Record* r = esm.byEditorId(theirs);
        if ((!r && theirs != "nada") || !w.setActorWeapon(target->ref, r ? r->formId : 0)) { std::fprintf(stderr, "no puede llevar %s\n", theirs.c_str()); return 1; }
    }
    float feet[3] = {sc.spawn[0], sc.spawn[1], sc.spawn[2]};
    if (at.size() == 3) std::memcpy(feet, at.data(), sizeof(feet));
    if (yaw > 1e8f) yaw = sc.spawnYaw;
    if (target) {
        // Delante de él, donde haya sitio
        for (int k = 0; k < 24 && at.empty(); ++k) {
            const float a = target->yaw + float((k + 1) / 2 * (k & 1 ? 1 : -1)) * 15 * kDeg;
            const float to[3] = {std::sin(a), std::cos(a), 0}, from[3] = {target->pos[0], target->pos[1], target->pos[2] + 70};
            CollisionWorld::RayHit h;
            if (cw.raycast(from, to, dist + 40, h)) continue;
            feet[0] = target->pos[0] + to[0] * dist, feet[1] = target->pos[1] + to[1] * dist, feet[2] = target->pos[2];
            break;
        }
        yaw = std::atan2(target->pos[0] - feet[0], target->pos[1] - feet[1]);
        if (!his) target->restrained = true;
    }
    float z;
    if (cw.groundHeight(feet[0], feet[1], feet[2] + 60, feet[2] - 200, z)) feet[2] = z;
    PreviewCamera cam;
    std::memcpy(cam.pos, feet, sizeof(feet));
    cam.pos[2] += 112;
    cam.heading = yaw, cam.pitch = pitch, cam.fovDeg = 90;
    if (target) {
        const float to = target->pos[2] + target->height * (head ? 0.93f : 0.65f) - cam.pos[2];
        cam.pitch = std::atan2(to, std::hypot(target->pos[0] - feet[0], target->pos[1] - feet[1]));
    }
    // El arma en la mano derecha: 45 u por delante, 12 a la derecha y 22 por debajo de los ojos, apuntando a lo que se mira
    const Record* gr = esm.byEditorId(gun);
    if (!gr || !w.equipPlayerWeapon(gr->formId)) { std::fprintf(stderr, "no hay arma %s\n", gun.c_str()); return 1; }
    const WeaponStats ws = *w.playerWeapon();
    PlayerCombatInput in;
    std::memcpy(in.feet, feet, sizeof(feet));
    std::memcpy(in.eye, cam.pos, sizeof(feet));
    in.weaponPose = true;
    const FxView look = viewOf(cam);
    const float side[3] = {std::cos(cam.heading), -std::sin(cam.heading), 0};
    for (int k = 0; k < 3; ++k) in.grip[k] = cam.pos[k] + look.fwd[k] * 45 + side[k] * 12 - (k == 2 ? 22.0f : 0.0f);
    CollisionWorld::RayHit seen;
    float far = cw.raycast(cam.pos, look.fwd, 5000, seen) ? seen.t : 1000;
    if (target) far = std::hypot(target->pos[0] - feet[0], target->pos[1] - feet[1]);
    float dir[3], aimAt[3];
    for (int k = 0; k < 3; ++k) aimAt[k] = cam.pos[k] + look.fwd[k] * far, dir[k] = aimAt[k] - in.grip[k];
    float gunM[16];
    aimMatrix(in.grip, dir, false, 0, gunM);
    std::memcpy(in.aim, &gunM[4], sizeof(in.aim));
    NifModel gm;
    loadHeldModel(gd, meshKey(ws.model), gm);
    const int pn = gm.findNode("ProjectileNode");
    if (pn >= 0) {
        // Muchas armas traen el cañón por X: se gira para que apunte a donde se mira
        const float* n = gm.nodes[size_t(pn)].world.t;
        if (std::fabs(n[0]) > std::fabs(n[1])) {
            const float s = n[0] < 0 ? -1.0f : 1.0f;
            float x[3], y[3];
            std::memcpy(x, &gunM[0], sizeof(x)), std::memcpy(y, &gunM[4], sizeof(y));
            for (int k = 0; k < 3; ++k) gunM[k] = y[k] * s, gunM[4 + k] = -x[k] * s;
        }
    }
    for (int k = 0; k < 3; ++k) {
        in.muzzle[k] = in.grip[k] + in.aim[k] * 25;
        if (pn >= 0) {
            const float* n = gm.nodes[size_t(pn)].world.t;
            in.muzzle[k] = in.grip[k] + gunM[k] * n[0] + gunM[4 + k] * n[1] + gunM[8 + k] * n[2];
        }
        in.tip[k] = in.muzzle[k];
    }
    PreviewCamera eye = cam;  // desde donde se mira
    if (apart.size() >= 2) {
        const float a = cam.heading + apart[0] * kDeg;
        const float e[3] = {aimAt[0] - std::sin(a) * apart[1], aimAt[1] - std::cos(a) * apart[1], aimAt[2] + (apart.size() > 2 ? apart[2] : apart[1] * 0.35f)};
        std::memcpy(eye.pos, e, sizeof(e));
        eye.heading = a;
        eye.pitch = std::atan2(aimAt[2] - e[2], apart[1]);
    }
    Stage stage{gd, {}, {}};
    for (const std::string& t : sc.textures) {
        stage.tex[t] = int(stage.images.size());
        stage.images.emplace_back();
        std::vector<uint8_t> buf;
        if (gd.read(t, buf)) decodeDds(buf.data(), buf.size(), stage.images.back(), 512);
    }
    FxFrame frame, marks;
    float t = 0;
    auto notePoses = [&] {
        for (const Combatant& c : w.combatants()) {
            if (c.off || c.placement < 0) continue;
            const Placement& p = sc.placements[size_t(c.placement)];
            const int ri = sc.modelRig[size_t(p.model)];
            if (ri < 0) continue;
            std::vector<NifXform> world;
            if (!w.actorPose(&sc, c.placement, world)) rigWorld(sc.rigs[size_t(ri)], t, world);
            w.notePose(&sc, c.placement, world);
        }
    };
    double worst = 0;
    auto step = [&] {
        w.setAnimTime(t);
        w.playerInput(in);
        w.tick(kDt);
        notePoses();
        FxView v = viewOf(eye);
        v.dt = kDt, v.time = t;
        const auto a = std::chrono::steady_clock::now();
        frame.begin(v);
        w.bursts().update(v, frame, [&](int i) { return uint32_t(stage.images.size() + size_t(i) + 1); });
        frame.finish();
        worst = std::max(worst, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - a).count());
        t += kDt;
    };
    for (int i = 0; i < 40; ++i) step();
    if (target) w.setRestrained(target->ref, !his);
    const float height = aimAt[2] - (target ? target->pos[2] : 0);
    auto follow = [&] {
        if (!brawl || !target || apart.size() < 2) return;
        const float c[3] = {target->pos[0], target->pos[1], target->pos[2] + height};
        eye.pos[0] = c[0] - std::sin(eye.heading) * apart[1], eye.pos[1] = c[1] - std::cos(eye.heading) * apart[1];
        eye.pos[2] = c[2] + (apart.size() > 2 ? apart[2] : apart[1] * 0.35f);
    };
    auto act = [&] {
        if (brawl) return;
        if (!boom.empty()) {
            const Record* x = esm.byEditorId(boom);
            float p[3];
            for (int k = 0; k < 3; ++k) p[k] = aimAt[k] - look.fwd[k] * 5;
            if (x) w.explode(x->formId, p, kHookPlayerRef);
        } else if (cut && target) {
            for (const BodyPartDef& p : target->bodyParts->parts) if (p.severable() && p.limb == (head ? 1 : 3)) { w.cutLimb(target->ref, p.limb); break; }
        } else if (his && target) w.fireWeapon(target->ref, 0, kHookPlayerRef);
        else w.playerFired(ws.formId, in.muzzle, in.aim);
    };
    const float pause = std::max(ws.shotInterval(), 0.05f);
    for (int k = 0; k + 1 < shots; ++k) { act(); for (float s = 0; s < pause; s += kDt) step(); }
    act();
    float since = 0;
    for (size_t shot = 0; shot < moments.size(); ++shot) {
        if (brawl && target && moments[shot] > 0 && !w.isInCombat(target->ref)) w.startCombat(target->ref, kHookPlayerRef);
        for (; since < moments[shot]; since += kDt) step();
        follow();
        if (brawl && target)
            std::printf("  %s: estado %d, clip %d (%s) a los %.2f s, a %.0f del jugador, arma %s%s\n", target->edid.c_str(), int(target->state), target->anim.clip,
                        w.nameOfClip(*target).c_str(), double(target->anim.t), std::hypot(target->pos[0] - feet[0], target->pos[1] - feet[1]),
                        target->hasWeapon ? target->weapon.edid.c_str() : "ninguna", target->weaponShown ? " (se ve)" : "");
        CellScene out = sc;
        if (brawl && target) {
            for (size_t i = 0; i < out.placements.size(); ++i) {
                Placement& p = out.placements[i];
                p.hidden = int(i) != target->placement;
                p.lightCount = 0;
            }
            out.fogFar = out.fogNear = 0;
            for (int k = 0; k < 3; ++k) out.ambientG[k] = 0.75f, out.directionalG[k] = 0.6f;
        }
        out.lights.reserve(sc.lights.size() + 3);
        for (const PointLight& L : w.bursts().lights()) {
            out.lights.push_back(L);
            for (Placement& p : out.placements) {
                float d2 = 0;
                for (int k = 0; k < 3; ++k) d2 += (p.center[k] - L.pos[k]) * (p.center[k] - L.pos[k]);
                if (std::sqrt(d2) > L.radius + p.radius) continue;
                if (p.lightCount < kMaxLightsPerObject) ++p.lightCount;
                p.lights[p.lightCount - 1] = int(out.lights.size()) - 1;
            }
        }
        for (const Combatant& c : w.combatants()) {
            if (c.off || c.placement < 0) continue;
            Placement& p = out.placements[size_t(c.placement)];
            const int ri = sc.modelRig[size_t(p.model)];
            const float dx = p.m[12] - eye.pos[0], dy = p.m[13] - eye.pos[1];
            if (ri < 0 || dx * dx + dy * dy > 1500.0f * 1500.0f) continue;
            std::vector<NifXform> world;
            if (!w.actorPose(&sc, c.placement, world)) rigWorld(sc.rigs[size_t(ri)], t, world);
            NifModel m = sc.models[size_t(p.model)];
            const std::pair<const std::vector<NifXform>*, const NifModel*> ctx{&world, sc.rigs[size_t(ri)].skeleton.get()};
            poseSkinnedShapes(m, [](const void* cx, const std::string& bone, NifXform& x) {
                const auto& q = *static_cast<const std::pair<const std::vector<NifXform>*, const NifModel*>*>(cx);
                const int n = q.second->findNode(bone);
                if (n < 0 || size_t(n) >= q.first->size()) return false;
                x = (*q.first)[size_t(n)];
                return true;
            }, &ctx);
            out.shapeTexture.push_back(out.shapeTexture[size_t(p.model)]);
            out.modelRig.push_back(-1);
            p.model = int(out.models.size());
            out.models.push_back(std::move(m));
        }
        std::vector<HeldWeapon> held;
        w.heldWeapons(held);
        for (const HeldWeapon& h : held) stage.addModel(out, h.model, h.m, eye);
        if (!brawl) stage.addModel(out, ws.model, gunM, eye);
        // Las texturas de los efectos van detrás de todas las demás: se rehace el último fotograma con esa cuenta
        std::vector<Image> extra = w.bursts().images;
        const size_t own = stage.images.size();
        FxView v = viewOf(eye);
        frame.begin(v);
        w.bursts().update(v, frame, [&](int i) { return uint32_t(own + size_t(i) + 1); });
        frame.finish();
        std::map<std::string, uint32_t> markTex;
        w.marks().build(eye.pos, v.fwd, &sc, marks, [&](const std::string& path) {
            auto [it, fresh] = markTex.try_emplace(path, 0);
            if (fresh) {
                std::vector<uint8_t> buf;
                std::string k = BsaArchive::normalize(path);
                if (k.rfind("textures\\", 0) != 0) k = "textures\\" + k;
                extra.emplace_back();
                if (gd.read(k, buf)) decodeDds(buf.data(), buf.size(), extra.back(), 512);
                it->second = uint32_t(own + extra.size());
            }
            return it->second;
        });
        PreviewFx pfx;
        pfx.frame = &frame, pfx.burst = &w.bursts().scene, pfx.burstFx = &w.bursts().fx(), pfx.burstImages = &extra, pfx.marks = &marks;
        setPreviewFx(&pfx);
        const std::string file = base + "_" + std::to_string(shot) + ".png";
        renderPreview(out, stage.images, eye, 960, 720, file);
        setPreviewFx(nullptr);
        std::printf("%s a los %.2f s: %d efectos, %d partículas en %zu lotes, %d marcas, %zu luces\n", file.c_str(), double(since), w.bursts().active(),
                    frame.particles, frame.batches.size(), w.marks().count(), w.bursts().lights().size());
    }
    int waiting = w.bursts().modelsWaiting();
    size_t bytes = 0;
    for (const Image& im : w.bursts().images) bytes += im.rgba.size();
    std::printf("%d modelos listos, %d esperando, %zu texturas (%.1f MB a 512); CPU de los efectos, el peor fotograma %.3f ms\n", w.bursts().modelsReady(),
                waiting, w.bursts().images.size(), double(bytes) / 1048576, worst);
    return 0;
}

// Un tiroteo cargado, sin parar 10 s: el jugador y hasta doce personajes a tiros y una explosión cada medio segundo
int cost(int argc, char** argv) {
    EsmFile esm;
    GameData gd;
    CellScene sc;
    std::string err;
    if (!openAll(argv[2], esm, gd) || !buildCell(esm, gd, argv[4], sc, &err)) { std::fprintf(stderr, "error %s\n", err.c_str()); return 1; }
    CollisionWorld cw;
    cw.build(sc);
    placeActorsOnGround(sc, cw);
    CombatWorld w(esm, gd);
    w.setScene(&sc, &cw);
    const char* guns[] = {"WeapAssaultRifle", "WeapLaserRifle", "WeapShotgunCombat", "WeapPlasmaRifle", "Weap10mmSubmachineGun"};
    std::vector<uint32_t> who;
    for (const Combatant& c : w.combatants()) if (!c.off && !c.creature && who.size() < 12) who.push_back(c.ref);
    for (size_t i = 0; i < who.size(); ++i) if (const Record* r = esm.byEditorId(guns[i % 5])) w.setActorWeapon(who[i], r->formId);
    const Record* mine = esm.byEditorId("WeapAssaultRifle");
    if (mine) w.equipPlayerWeapon(mine->formId);
    PlayerCombatInput in;
    std::memcpy(in.feet, sc.spawn, sizeof(in.feet)), std::memcpy(in.eye, sc.spawn, sizeof(in.eye));
    in.eye[2] += 112;
    in.weaponPose = true;
    PreviewCamera cam;
    std::memcpy(cam.pos, in.eye, sizeof(cam.pos));
    cam.heading = sc.spawnYaw;
    FxView v = viewOf(cam);
    for (int k = 0; k < 3; ++k) in.aim[k] = v.fwd[k], in.muzzle[k] = in.eye[k] + v.fwd[k] * 60 - (k == 2 ? 20.0f : 0.0f);
    CollisionWorld::RayHit wall;
    const float far = std::min(500.0f, cw.raycast(in.eye, v.fwd, 500, wall) ? wall.t - 10 : 500.0f);
    const Record* boom = esm.byEditorId("GrenadeFragExplosion");
    SceneFx cellFx;
    FxFrame frame, marks;
    double sum[3] = {}, top[3] = {}, t = 0;
    int n = 0, parts = 0, batches = 0, shapes = 0, live = 0, lights = 0, quads = 0;
    long total = 0;
    auto ms = [](auto a) { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - a).count(); };
    for (int f = 0; f < 72 * 10; ++f, t += kDt) {
        w.setAnimTime(float(t));
        w.playerInput(in);
        if (f % 8 == 0 && mine) w.playerFired(mine->formId, in.muzzle, in.aim);
        if (!who.empty() && f % 3 == 0) w.fireWeapon(who[size_t(f / 3) % who.size()], 0, kHookPlayerRef);
        if (f % 36 == 0 && boom) {
            const float p[3] = {in.eye[0] + v.fwd[0] * far * 0.8f, in.eye[1] + v.fwd[1] * far * 0.8f, in.feet[2] + 10};
            w.explode(boom->formId, p, 0);
        }
        w.tick(kDt);
        v.dt = kDt, v.time = t;
        double now[3];
        auto a = std::chrono::steady_clock::now();
        frame.begin(v);
        w.bursts().update(v, frame, [](int i) { return uint32_t(i + 1); });
        now[0] = ms(a);
        cellFx.update(sc, v, frame, [](int i) { return uint32_t(i + 1000); }, [](uint32_t, float[3]) {});
        frame.finish();
        now[1] = ms(a);
        a = std::chrono::steady_clock::now();
        w.marks().build(v.eye, v.fwd, &sc, marks, [](const std::string& s) { return uint32_t(1 + s.size()); });
        now[2] = ms(a);
        if (f < 72) continue;
        for (int k = 0; k < 3; ++k) sum[k] += now[k], top[k] = std::max(top[k], now[k]);
        ++n;
        total += frame.particles;
        int drawn = 0;
        const CellScene& bs = w.bursts().scene;
        for (size_t i = 0; i < bs.placements.size(); ++i) {
            if (bs.placements[i].hidden) continue;
            const auto* st = w.bursts().fx().shapes(int(i));
            const auto& ss = bs.models[size_t(bs.placements[i].model)].shapes;
            for (size_t s = 0; s < ss.size(); ++s) drawn += !ss[s].indices.empty() && !(st && (*st)[s].hidden);
        }
        parts = std::max(parts, frame.particles), batches = std::max(batches, int(frame.batches.size() + marks.batches.size()));
        shapes = std::max(shapes, drawn), live = std::max(live, w.bursts().active()), lights = std::max(lights, int(w.bursts().lights().size()));
        quads = std::max(quads, int(marks.vertices.size() / 4));
    }
    std::printf("%s: %zu personajes a tiros, el jugador y una explosión cada 0,5 s; %d fotogramas\n", argv[4], who.size(), n);
    std::printf("partículas a la vista: media %.0f, máximo %d (tope %d); efectos vivos %d (tope %d); luces %d (tope %d); marcas %d (%d cuadrados)\n",
                double(total) / std::max(1, n), parts, kFxMaxQuads, live, BurstFx::kMaxActive, lights, BurstFx::kMaxLights, w.marks().count(), quads);
    std::printf("dibujados por ojo, lo peor: %d formas de efectos y %d lotes de partículas y marcas\n", shapes, batches);
    const char* what[] = {"efectos de golpe", "todos los efectos, con el orden", "marcas"};
    for (int k = 0; k < 3; ++k) std::printf("CPU del PC, %s: media %.3f ms, peor %.3f ms\n", what[k], sum[k] / std::max(1, n), top[k]);
    return 0;
}

}  // namespace

int disparosCommand(int argc, char** argv) {
    if (argc < 4) return 2;
    const std::string what = argv[3];
    if (what == "inventario") return inventory(argv[2]);
    if (what == "hoja" && argc > 5) return sheet(argc, argv);
    if (what == "foto") return photo(argc, argv);
    if (what == "coste" && argc > 4) return cost(argc, argv);
    return 2;
}
