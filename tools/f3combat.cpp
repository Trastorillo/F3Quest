// Órdenes de f3info para el combate (src/world/combat.*):
//   f3info armas <Data> [EDID...]       lo que se lee de cada arma (WEAP y su PROJ)
//   f3info combate <Data> <celda> [segundos] [--activar filtro]... [--arma EDID] [--municion n] [--enemigo FACT]
//                  [--quieto] [--precision] [--dificultad 0-4]
//       Monta la celda, activa los personajes cuyo editor ID contiene el filtro, pone al jugador cerca de ellos con
//       el arma y simula: el jugador apunta y dispara solo (o golpea si el arma es de cuerpo a cuerpo y se acerca),
//       la IA ataca, se escribe cada golpe, muerte y la salud del jugador.
//       --enemigo: mete al jugador en esa facción (CG04: Vault101SecurityEnemyFaction).
//       --companero filtro: los que encajen son compañeros del jugador (SetPlayerTeammate): luchan a su lado.
//       --precision: dispara a la cabeza y al tronco de cada uno y dice qué parte tocó.
//       --animaciones: cada animación que empieza un personaje (fichero .kf) y dónde lleva el arma (mano o funda).
//   f3info armas <Data> --nodo [--esqueleto ruta] kf...   dónde deja cada .kf el nodo Weapon (funda o mano)
//   f3info armas <Data> --modelo nif...                    formas y texturas de un modelo de efecto
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "data/bsa.h"
#include "data/esm.h"
#include "data/game_files.h"
#include "world/character.h"
#include "world/actor.h"
#include "world/cell.h"
#include "world/collision.h"
#include "world/combat.h"
#include "world/combat_anim.h"
#include "preview.h"
#include "world/game_options.h"
#include "world/weapon.h"

using namespace f3;
bool openGameData(const EsmFile& esm, const std::string& dir, GameData& gd, std::string* err);  // tools/f3info.cpp

namespace {

// Lo mínimo del mundo para --companero: quiénes van con el jugador; lo demás, lo que ya sabe el combate
struct TeammateQuery : WorldQuery {
    CombatWorld* w = nullptr;
    std::vector<uint32_t> mates;
    bool refPos(uint32_t, float*) override { return false; }
    uint32_t refBase(uint32_t) override { return 0; }
    uint32_t refCell(uint32_t) override { return 0; }
    bool refEnabled(uint32_t) override { return true; }
    bool isActor(uint32_t) override { return true; }
    uint32_t playerCell() override { return 0; }
    std::vector<uint32_t> actorsInPlayerCell() override { return {}; }
    std::vector<uint32_t> playerFactions;
    int factionRank(uint32_t ref, uint32_t fac) override {
        if (ref == kHookPlayerRef) return std::count(playerFactions.begin(), playerFactions.end(), fac) ? 0 : -1;
        const Combatant* c = w->combatant(ref);
        return c && std::count(c->factions.begin(), c->factions.end(), fac) ? 0 : -1;
    }
    double actorValue(uint32_t ref, int av) override {
        const Combatant* c = av == 0 ? w->combatant(ref) : nullptr;
        if (av == av::Perception) return 5;                          // sin personajes: los de un personaje normal
        if (av == av::Sneak) return ref == kHookPlayerRef ? sneakSkill : 15;
        return c ? c->aggression : 0;
    }
    std::string editorId(uint32_t ref) override {
        const Combatant* c = w->combatant(ref);
        return c ? c->edid : ref == kHookPlayerRef ? "jugador" : std::string();
    }
    bool isTeammate(uint32_t ref) override { return std::find(mates.begin(), mates.end(), ref) != mates.end(); }
    bool sneaking = false;
    double sneakSkill = 15;
    bool playerSneaking() const override { return sneaking; }
};

// f3info sigilo <Data> <celda> [--activar EDID]: para el primer personaje hostil, el jugador en varios sitios (delante,
// detrás, lejos, de pie o agachado, quieto o andando) y cuánto tarda en notarlo y en verlo (detection.cpp)
int stealthCommand(const std::string& dir, const std::string& cellName, const std::vector<std::string>& enable,
                   const std::string& who);

std::string lowerStr(std::string s) {
    for (char& c : s) c = char(std::tolower(uint8_t(c)));
    return s;
}

void printWeapon(const WeaponStats& w) {
    std::printf("%-22s %08X \"%s\" anim %u, daño %d, cargador %d, munición %s (%08X)\n", w.edid.c_str(), w.formId,
                w.name.c_str(), w.anim, w.damage, w.clipSize, w.ammoName.c_str(), w.ammo);
    std::printf("    %s%s, alcance %.2f, cadencia %.2f/s, disparos/s %.2f, entre disparos %.2f s, recarga %.2f s, "
                "dispersión %.2f+%.2f°, crítico +%d ×%.2f, partes ×%.2f\n",
                w.melee() ? "cuerpo a cuerpo" : "de fuego", w.automatic() ? " automática" : "", w.reach, w.fireRate,
                w.attackShotsPerSec, w.shotInterval(), w.reloadTime, w.minSpread, w.spread, w.critDamage,
                w.critChanceMult, w.limbDamageMult);
    std::printf("    sonidos: disparo 3D %08X, 2D %08X, golpe/vacío %08X, equipar %08X, impactos %08X\n", w.soundShoot3D,
                w.soundShoot2D, w.soundSwingOrEmpty, w.soundEquip, w.impactData);
    if (w.projectileId)
        std::printf("    proyectil %s: %s, velocidad %.0f, alcance %.0f, gravedad %.2f, fogonazo %.3f s %s\n",
                    w.projectile.edid.c_str(), w.projectile.hitscan ? "instantáneo" : "viaja", w.projectile.speed,
                    w.projectile.range, w.projectile.gravity, w.projectile.muzzleFlashTime,
                    w.projectile.muzzleFlashModel.c_str());
}

bool openData(const std::string& dir, EsmFile& esm, GameData& gd) {
    std::string err;
    if (!esm.load(dir + "/Fallout3.esm", &err)) {
        std::fprintf(stderr, "error: %s\n", err.c_str());
        return false;
    }
    for (const char* n : {"Fallout - Meshes.bsa", "Fallout - Textures.bsa", "Fallout - Misc.bsa"}) {
        auto a = std::make_unique<BsaArchive>();
        if (!a->open(dir + "/" + n, &err)) {
            std::fprintf(stderr, "error: %s\n", err.c_str());
            return false;
        }
        gd.addArchive(std::move(a));
    }
    return true;
}

}  // namespace

int armasPosesCommand(int argc, char** argv, const EsmFile& esm, const GameData& gd);  // f3armas.cpp

int combatCommand(const std::string& cmd, int argc, char** argv) {
    if (cmd == "escorpiones") {
        if (argc < 3) return 2;
        EsmFile esm;
        GameData gd;
        if (!openData(argv[2], esm, gd)) return 1;
        int bad = 0;
        for (const char* scorpion : {"CrRadscorpion1Small", "CrRadscorpion2Large"}) {
            for (bool scripted : {false, true}) {
                CellScene sc;
                CombatWorld w(esm, gd);
                for (const char* name : {scorpion, "Raider3RifleHM"}) {
                    const Record* base = esm.byEditorId(name);
                    if (!base) return 1;
                    Placement p{};
                    p.actor = true;
                    p.baseId = base->formId;
                    p.refId = 0xff001000u + uint32_t(sc.placements.size());
                    p.m[0] = p.m[5] = p.m[10] = p.m[15] = 1;
                    p.m[13] = sc.placements.empty() ? 0.f : 160.f;
                    sc.placements.push_back(p);
                }
                w.setScene(&sc, nullptr);
                PlayerCombatInput input{};
                input.feet[1] = input.eye[1] = 1500;
                input.eye[2] = 110;
                w.playerInput(input);
                if (w.combatants().size() != 2) return 1;
                const auto& a = w.combatants()[0];
                const uint32_t raider = sc.placements[1].refId;
                if (scripted) w.startCombat(a.ref, kHookPlayerRef);
                for (int i = 0; i < 60 && w.combatTarget(a.ref) != raider; ++i) w.tick(1.f / 30);
                const bool ok = w.combatTarget(a.ref) == (scripted ? kHookPlayerRef : raider);
                std::printf("%s %s agr=%d reaccion=%d objetivo=%08X %s\n", scorpion, scripted ? "guion" : "libre",
                            a.aggression, w.reaction(a, raider), w.combatTarget(a.ref), ok ? "bien" : "MAL");
                bad += !ok;
            }
        }
        return bad ? 1 : 0;
    }
    if (cmd != "armas" && cmd != "combate" && cmd != "capas" && cmd != "sigilo" && cmd != "cabeza" && cmd != "andar") return -1;
    if (cmd == "cabeza") {
        // f3info cabeza <Data>: piezas rígidas de la cabeza (boca, dientes, lengua, ojos), en números: giro de sus
        // nodos y caja en el espacio de su modelo. Las variantes de una misma pieza tienen que salir parecidas
        if (argc < 3) return 2;
        EsmFile esm;
        GameData gd;
        if (!openData(argv[2], esm, gd)) return 1;
        for (const char* part : {"mouth", "teethlower", "teethupper", "tongue", "eyeleft"})
            for (const char* kind : {"human", "humanfemale", "humanchild", "humanchildfemale"}) {
                const std::string path = std::string("meshes\\characters\\head\\") + part + kind + ".nif";
                std::vector<uint8_t> buf;
                NifModel m;
                std::string err;
                if (!gd.read(path, buf)) { std::printf("%s%s: no está\n", part, kind); continue; }
                if (!loadNif(buf.data(), buf.size(), m, &err)) { std::printf("%s%s: %s\n", part, kind, err.c_str()); continue; }
                alignHeadPart(m);
                auto rot = [](const NifXform& x) {
                    std::printf("[%.2f %.2f %.2f | %.2f %.2f %.2f | %.2f %.2f %.2f] t(%.2f %.2f %.2f)", x.r[0], x.r[1], x.r[2],
                                x.r[3], x.r[4], x.r[5], x.r[6], x.r[7], x.r[8], x.t[0], x.t[1], x.t[2]);
                };
                std::printf("%s%s\n", part, kind);
                for (const NifNode& n : m.nodes) std::printf("  nodo %-22s ", n.name.c_str()), rot(n.local), std::puts("");
                for (const NifShape& sh : m.shapes) {
                    float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f};
                    for (size_t i = 0; i < sh.positions.size(); ++i) lo[i % 3] = std::min(lo[i % 3], sh.positions[i]), hi[i % 3] = std::max(hi[i % 3], sh.positions[i]);
                    std::printf("  forma %-21s ", sh.name.c_str()), rot(sh.local);
                    std::printf("%s\n    caja x %.2f..%.2f  y %.2f..%.2f  z %.2f..%.2f\n", sh.skinned ? " con piel" : "", lo[0], hi[0], lo[1], hi[1], lo[2], hi[2]);
                }
            }
        return 0;
    }
    if (cmd == "andar") {
        // f3info andar <Data> <celda>: a cada persona se le dice que anda (como hace un paquete de IA) y se mide cuánto
        // se separan los pies en dos segundos; parado, casi nada
        if (argc < 4) return 2;
        EsmFile esm;
        GameData gd;
        if (!openData(argv[2], esm, gd)) return 1;
        CellScene sc;
        std::string err;
        if (!buildCell(esm, gd, argv[3], sc, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
        for (Placement& p : sc.placements)
            if (p.actor) p.hidden = p.disabled = false;
        CollisionWorld cw;
        cw.build(sc);
        CombatWorld w(esm, gd);
        w.setScene(&sc, &cw);
        std::vector<uint32_t> who;
        for (const Combatant& c : w.combatants())
            if (!c.creature) who.push_back(c.ref);
        // Con y sin volver a montar la escena mientras andan (cambio de ropa o de cara)
        for (int round = 0; round < 3; ++round) {
            if (round == 1) for (uint32_t r : who) w.walking(r, 85);
            if (round == 2) w.setScene(nullptr, nullptr), w.setScene(&sc, &cw);
            std::map<uint32_t, float> swing;
            for (int f = 0; f < 60; ++f) {
                if (round == 2) for (uint32_t r : who) w.walking(r, 85);  // GameWorld::walkStep avisa en cada paso
                w.tick(1 / 30.0f);
                for (const Combatant& c : w.combatants()) {
                    if (c.creature) continue;
                    std::vector<NifXform> pose;
                    const ActorRig& rig = sc.rigs[size_t(sc.modelRig[size_t(sc.placements[size_t(c.placement)].model)])];
                    if (!w.actorPose(&sc, c.placement, pose)) rigWorld(rig, f / 30.0f, pose);
                    const int l = rig.skeleton->findNode("Bip01 L Foot"), r = rig.skeleton->findNode("Bip01 R Foot");
                    if (l < 0 || r < 0) continue;
                    float dx = pose[size_t(l)].t[0] - pose[size_t(r)].t[0], dy = pose[size_t(l)].t[1] - pose[size_t(r)].t[1];
                    swing[c.ref] = std::max(swing[c.ref], std::sqrt(dx * dx + dy * dy));
                }
            }
            int moving = 0;
            std::string some;
            for (const Combatant& c : w.combatants()) {
                if (c.creature) continue;
                moving += swing[c.ref] > 25;
                if (some.size() < 300 && round == 1 && swing[c.ref] <= 25) some += " " + c.edid + "(clip " + std::to_string(c.anim.clip) + ")";
            }
            std::printf("%s: %d de %zu dan pasos%s%s\n", round == 0 ? "parados" : round == 1 ? "andando" : "andando, escena montada otra vez",
                        moving, who.size(), some.empty() ? "" : "; quietos:", some.c_str());
        }
        for (const std::string& s : w.animReport()) std::printf("  %s\n", s.c_str());
        return 0;
    }
    if (cmd == "sigilo") {
        if (argc < 4) return 2;
        std::vector<std::string> en;
        std::string who;
        for (int i = 4; i < argc; ++i) {
            std::string a = argv[i];
            if (a == "--activar" && i + 1 < argc) en.push_back(argv[++i]);
            else if (a == "--quien" && i + 1 < argc) who = argv[++i];
        }
        return stealthCommand(argv[2], argv[3], en, who);
    }
    if (argc < 3) return 2;
    std::string dir = argv[2];

    if (cmd == "capas") {
        // f3info capas <carpeta Data> [salida.png] [prefijo 1hp|2hr...]: animación por capas. Muñecos de palo (de lado)
        // de correr, recargar y las dos a la vez, y cuánto se aparta cada hueso de la que debería mandar en él.
        EsmFile esm;
        GameData gd;
        if (!openData(dir, esm, gd)) return 1;
        std::string out = argc > 3 ? argv[3] : "capas.png";
        int wa = 3;  // 1hp
        if (argc > 4) {
            static const char* kP[] = {"h2h", "1hm", "2hm", "1hp", "1hp", "2hr", "2ha", "2hl", "2hh", "2hl", "1gt", "1lm", "1md"};
            for (int i = 0; i < 13; ++i)
                if (std::string(argv[4]) == kP[i]) { wa = i; break; }
        }
        std::vector<uint8_t> bytes;
        auto skel = std::make_shared<NifModel>();
        if (!gd.read("meshes\\characters\\_male\\skeleton.nif", bytes) || !loadNif(bytes.data(), bytes.size(), *skel)) {
            std::printf("sin esqueleto\n");
            return 1;
        }
        CombatAnimLibrary lib(gd);
        auto set = lib.humanSet(wa, lib.load("meshes\\characters\\_male\\locomotion\\mtidle.kf"));
        if (!set || !set->run || set->reloads.empty() || !set->reloads[0]) { std::printf("faltan animaciones\n"); return 1; }
        ActorRig rig;
        rig.skeleton = skel;
        rig.anim = set->aim ? set->aim : set->idle;
        {
            std::map<std::string, KfKey> k;
            if (rig.anim) rig.anim->sample(0, k);
            std::vector<NifXform> w;
            poseSkeleton(*skel, k, w, &rig.fix);
        }
        auto reload = set->reloads[0];
        std::printf("correr: %s (%.2f s), recargar: %s (%.2f s)\n", lib.nameOf(set->run.get()).c_str(), set->run->duration,
                    lib.nameOf(reload.get()).c_str(), reload->duration);
        const int kFrames = 4;
        const int W = 300 * 3, H = 340 * kFrames;
        std::vector<uint8_t> rgb(size_t(W) * H * 3, 255);
        auto line = [&](float x0, float y0, float x1, float y1, uint8_t r, uint8_t g, uint8_t b) {
            int n = int(std::max(std::fabs(x1 - x0), std::fabs(y1 - y0))) + 1;
            for (int i = 0; i <= n; ++i) {
                float f = float(i) / float(n);
                int x = int(x0 + (x1 - x0) * f), y = int(y0 + (y1 - y0) * f);
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx) {
                        int px = x + dx, py = y + dy;
                        if (px < 0 || py < 0 || px >= W || py >= H) continue;
                        uint8_t* p = &rgb[(size_t(py) * W + px) * 3];
                        p[0] = r; p[1] = g; p[2] = b;
                    }
            }
        };
        auto isLeg = [](const std::string& n) {
            std::string l = n;
            for (char& c : l) c = char(std::tolower(uint8_t(c)));
            return l.find("thigh") != std::string::npos || l.find("calf") != std::string::npos ||
                   l.find("foot") != std::string::npos || l.find("toe") != std::string::npos;
        };
        auto draw = [&](const std::vector<NifXform>& w, int col, int row) {
            float ox = col * 300.0f + 150.0f, oy = row * 340.0f + 320.0f, sc = 2.2f;
            line(col * 300.0f + 20, oy, col * 300.0f + 280, oy, 200, 200, 200);  // suelo
            for (size_t i = 0; i < skel->nodes.size(); ++i) {
                const NifNode& n = skel->nodes[i];
                if (n.parent < 0 || n.name.rfind("Bip01", 0) != 0) continue;
                if (skel->nodes[size_t(n.parent)].name == "Bip01" || n.name.find("NonAccum") != std::string::npos) continue;
                const float* a = w[i].t;
                const float* b = w[size_t(n.parent)].t;
                bool leg = isLeg(n.name);
                // De lado: adelante (+Y) a la derecha, arriba (+Z) arriba
                line(ox + b[1] * sc, oy - b[2] * sc, ox + a[1] * sc, oy - a[2] * sc, leg ? 30 : 200, leg ? 90 : 60, leg ? 200 : 40);
            }
            int wn = skel->findNode("Weapon");
            if (wn >= 0) {
                const float* a = w[size_t(wn)].t;
                line(ox + a[1] * sc - 4, oy - a[2] * sc, ox + a[1] * sc + 4, oy - a[2] * sc, 0, 0, 0);
            }
        };
        double legErr = 0, upErr = 0;
        for (int f = 0; f < kFrames; ++f) {
            float fr = (f + 0.5f) / kFrames;
            // Correr solo
            CombatAnimState run;
            run.play(set->run, kClipRun, true, 1, 0);
            run.t = fr * set->run->duration;
            std::vector<NifXform> wRun, wRel, wMix;
            combatPose(rig, run, wRun);
            // Recargar solo
            CombatAnimState rel;
            rel.play(reload, kClipReload, false, 1, 0);
            rel.t = fr * reload->duration;
            combatPose(rig, rel, wRel);
            // Las dos: recarga arriba, correr debajo (como en la partida)
            CombatAnimState mix;
            mix.play(reload, kClipReload, false, 1, 0);
            mix.setBase(set->run, 1);
            mix.advance(1.0f);  // la capa de abajo entra del todo
            mix.t = fr * reload->duration;
            mix.baseT = fr * set->run->duration;
            combatPose(rig, mix, wMix);
            draw(wRun, 0, f);
            draw(wRel, 1, f);
            draw(wMix, 2, f);
            for (size_t i = 0; i < skel->nodes.size(); ++i) {
                const std::string& n = skel->nodes[i].name;
                if (n.rfind("Bip01", 0) != 0 || n == "Bip01") continue;
                // Las piernas, relativas a la pelvis, como al correr; el resto, relativo a la pelvis, como al recargar
                int pv = skel->findNode("Bip01 Pelvis");
                auto rel3 = [&](const std::vector<NifXform>& w, int k) { return w[i].t[k] - w[size_t(pv)].t[k]; };
                double d = 0;
                const auto& ref = isLeg(n) ? wRun : wRel;
                for (int k = 0; k < 3; ++k) d += std::pow(rel3(wMix, k) - rel3(ref, k), 2);
                d = std::sqrt(d);
                if (isLeg(n)) legErr = std::max(legErr, d);
                else if (n.find("Spine") != std::string::npos || n.find("Arm") != std::string::npos ||
                         n.find("Hand") != std::string::npos || n.find("Head") != std::string::npos)
                    upErr = std::max(upErr, d);
            }
        }
        std::printf("por capas: piernas a %.2f de las de correr, tronco/brazos/cabeza a %.2f de los de recargar (máximo)\n",
                    legErr, upErr);
        if (!writePng(out, W, H, rgb)) return 1;
        std::printf("%s: columnas correr | recargar | las dos por capas; filas: 4 momentos\n", out.c_str());
        return 0;
    }

    if (cmd == "armas" && argc > 3 && std::string(argv[3]) == "--modelo") {
        // Lo que se lee de un modelo de efecto (fogonazo, impacto): formas, texturas y mezcla
        EsmFile esm;
        GameData gd;
        if (!openData(dir, esm, gd)) return 1;
        for (int i = 4; i < argc; ++i) {
            std::vector<uint8_t> bytes;
            NifModel m;
            std::string why, p = BsaArchive::normalize(argv[i]);
            if (p.rfind("meshes\\", 0) != 0) p = "meshes\\" + p;
            if (!gd.read(p, bytes) || !loadNif(bytes.data(), bytes.size(), m, &why)) { std::printf("%s: %s\n", p.c_str(), why.c_str()); continue; }
            std::printf("%s: %zu formas, %zu nodos\n", p.c_str(), m.shapes.size(), m.nodes.size());
            for (const NifShape& s : m.shapes)
                std::printf("  %zu vértices, %zu índices, textura %s, mezcla %d (%d,%d), alfa %d, sin luz %d\n", s.positions.size() / 3,
                            s.indices.size(), s.diffuse.c_str(), int(s.alphaBlend), int(s.blendSrc), int(s.blendDst),
                            int(s.alphaTest), int(s.unlit));
        }
        return 0;
    }
    if (cmd == "armas" && argc > 3 && (std::string(argv[3]) == "--poses" || std::string(argv[3]) == "--quien" || std::string(argv[3]) == "--piezas" || std::string(argv[3]) == "--mano")) {
        EsmFile esm;
        GameData gd;
        std::string err;  // con los DLC, que traen las suyas
        if (!loadGame(esm, dir, &err) || !openGameData(esm, dir, gd, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
        return armasPosesCommand(argc, argv, esm, gd);
    }
    if (cmd == "armas" && argc > 3 && std::string(argv[3]) == "--pista") {
        // f3info armas <Data> --pista: marcas prn/Attach/Detach de cada .kf de personas y, en las de sacar y guardar (o
        // en las que se nombren), la pista del nodo Weapon tal como viene: respecto a su padre de cada momento
        EsmFile esm;
        GameData gd;
        if (!openData(dir, esm, gd)) return 1;
        std::vector<uint8_t> bytes;
        for (const std::string& path : gd.list("meshes\\characters\\_male\\", ".kf")) {
            KfAnim kf;
            if (!gd.read(path, bytes) || !loadKf(bytes.data(), bytes.size(), kf)) continue;
            std::string marks;
            for (const auto& [kt, kn] : kf.textKeys) {
                std::string l = lowerStr(kn);
                char b[80];
                if (l.rfind("prn", 0) == 0 || l.rfind("attach", 0) == 0 || l.rfind("detach", 0) == 0)
                    std::snprintf(b, sizeof(b), " [%.2f %s]", kt, kn.substr(0, 40).c_str()), marks += b;
            }
            const KfTrack* tr = nullptr;
            for (const KfTrack& t : kf.tracks)
                if (t.node == "weapon") tr = &t;
            bool named = path.find("equip.kf") != std::string::npos || path.find("holster.kf") != std::string::npos;
            for (int i = 4; i < argc; ++i) named |= path.find(lowerStr(argv[i])) != std::string::npos;
            if (marks.empty() && !named) continue;
            if (path.find("holster.kf") != std::string::npos) {
                std::printf("%s: %zu pistas:", path.c_str() + 24, kf.tracks.size());
                for (const KfTrack& t : kf.tracks) std::printf(" %s(%d)", t.node.c_str(), t.priority);
                std::printf("\n");
            }
            std::printf("%s (%.2f s) Weapon %s%d%s\n", path.c_str() + 24, kf.duration, tr ? "prioridad " : "sin pista ", tr ? tr->priority : 0, marks.c_str());
            if (!named || !tr) continue;
            float last[3] = {1e9f, 0, 0};
            for (float t = 0; t <= kf.duration + 0.001f; t += 1.0f / 30) {
                std::map<std::string, KfKey> pose;
                kf.sample(std::min(t, kf.duration), pose);
                const KfKey& k = pose["weapon"];
                float d = std::fabs(k.t[0] - last[0]) + std::fabs(k.t[1] - last[1]) + std::fabs(k.t[2] - last[2]);
                if (d > 1) std::printf("    %.2f s: %.1f %.1f %.1f  giro %.2f %.2f %.2f %.2f\n", t, k.t[0], k.t[1], k.t[2], k.q[0], k.q[1], k.q[2], k.q[3]);
                std::copy(k.t, k.t + 3, last);
            }
        }
        return 0;
    }
    if (cmd == "armas" && argc > 3 && std::string(argv[3]) == "--nodo") {
        // Dónde deja cada animación el nodo Weapon (respecto a la pelvis y a la mano derecha), al principio y al final:
        // así se ve si la animación lleva el arma a la funda o a la mano
        EsmFile esm;
        GameData gd;
        if (!openData(dir, esm, gd)) return 1;
        std::vector<uint8_t> bytes;
        NifModel skel;
        std::string skelPath = "meshes\\characters\\_male\\skeleton.nif";
        for (int i = 4; i < argc; ++i)
            if (std::string(argv[i]) == "--esqueleto" && i + 1 < argc) skelPath = argv[++i];
        if (!gd.read(skelPath, bytes) || !loadNif(bytes.data(), bytes.size(), skel)) { std::printf("sin %s\n", skelPath.c_str()); return 1; }
        int wn = skel.findNode("Weapon"), hand = skel.findNode("Bip01 R Hand"), pelvis = skel.findNode("Bip01 Pelvis");
        std::printf("Weapon %d (cuelga de %s), mano %d, pelvis %d\n", wn,
                    wn >= 0 && skel.nodes[size_t(wn)].parent >= 0 ? skel.nodes[size_t(skel.nodes[size_t(wn)].parent)].name.c_str() : "-",
                    hand, pelvis);
        for (const auto& n : skel.nodes)
            if (n.name.rfind("Bip01", 0) != 0) std::printf("  nodo %s (de %s)\n", n.name.c_str(), n.parent >= 0 ? skel.nodes[size_t(n.parent)].name.c_str() : "-");
        for (int i = 4; i < argc; ++i) {
            std::string a = argv[i];
            if (a == "--esqueleto") { ++i; continue; }
            std::string path = a.rfind("meshes", 0) != 0 ? "meshes\\characters\\_male\\" + a : a;
            KfAnim kf;
            if (!gd.read(path, bytes) || !loadKf(bytes.data(), bytes.size(), kf)) { std::printf("%-40s no está\n", a.c_str()); continue; }
            for (float f : {0.0f, 0.5f, 1.0f}) {
                std::map<std::string, KfKey> pose;
                kf.sample(kf.duration * f, pose);
                std::vector<NifXform> world;
                poseSkeleton(skel, pose, world);
                auto at = [&](int n, int k) { return n >= 0 && size_t(n) < world.size() ? world[size_t(n)].t[k] : 0.0f; };
                float dh = 0;
                for (int k = 0; k < 3; ++k) dh += (at(wn, k) - at(hand, k)) * (at(wn, k) - at(hand, k));
                // Arriba del nodo raíz del esqueleto (Bip01): para ver si un cuerpo está boca arriba
                int root = skel.findNode("Bip01");
                float up = pelvis >= 0 ? world[size_t(pelvis)].r[8] : 0;  // eje Z de la pelvis hacia arriba
                std::printf("%-34s %3.0f%% (%.2f s) arma (%6.1f %6.1f %6.1f), a %5.1f de la mano; raíz z %.0f, pelvis z %.1f, Z pelvis %.2f %.2f %.2f\n",
                            a.c_str(), f * 100, kf.duration, at(wn, 0) - at(pelvis, 0), at(wn, 1) - at(pelvis, 1),
                            at(wn, 2) - at(pelvis, 2), std::sqrt(dh), at(root, 2), at(pelvis, 2), world[size_t(pelvis)].r[2], world[size_t(pelvis)].r[5], up);
            }
            for (const auto& [kt, kn] : kf.textKeys) std::printf("    marca %.2f s: %s\n", kt, kn.c_str());
        }
        return 0;
    }
    if (cmd == "armas") {
        EsmFile esm;
        std::string err;
        if (!esm.load(dir + "/Fallout3.esm", &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
        if (argc > 5 && std::string(argv[3]) == "--foto") {
            // f3info armas <Data> --foto <EDID> <salida.png>: el modelo del arma, de lado
            GameData gd;
            EsmFile e;
            if (!openData(dir, e, gd)) return 1;
            const Record* r = e.byEditorId(argv[4]);
            if (!r) { std::printf("no está %s\n", argv[4]); return 1; }
            CellScene sc;
            RefPlace p;
            p.ref = 0xFF000801, p.base = r->formId;
            addPlaced(e, gd, {p}, sc);
            for (int k = 0; k < 3; ++k) sc.ambient[k] = 0.35f, sc.directional[k] = 0.5f;
            sc.directionalDir[0] = 0.3f, sc.directionalDir[1] = -0.7f, sc.directionalDir[2] = 0.6f;
            sc.fogFar = sc.fogNear = 0;
            syncLightingGamma(sc);
            std::vector<Image> imgs(sc.textures.size());
            std::vector<uint8_t> buf;
            for (size_t i = 0; i < imgs.size(); ++i)
                if (gd.read(sc.textures[i], buf)) decodeDds(buf.data(), buf.size(), imgs[i], 512);
            PreviewCamera cam;
            cam.pos[0] = 12, cam.pos[1] = -42, cam.pos[2] = 4;
            cam.heading = 0;
            std::printf("%zu formas\n", sc.models.empty() ? size_t(0) : sc.models[0].shapes.size());
            return renderPreview(sc, imgs, cam, 1280, 720, argv[5]) ? 0 : 1;
        }
        if (argc > 3 && std::string(argv[3]) == "--piezas") {
            // f3info armas <Data> --piezas: qué formas de cada modelo de arma están escondidas al empezar (no van en la mano)
            GameData gd;
            EsmFile again;
            if (!openData(dir, again, gd)) return 1;
            int hidden = 0, bare = 0, all = 0;
            for (const std::string& path : gd.list("meshes\\weapons\\", ".nif")) {
                std::vector<uint8_t> buf;
                NifModel m;
                if (!gd.read(path, buf) || !loadNif(buf.data(), buf.size(), m)) continue;
                if (!m.nodes.empty()) {  // la raíz girada o movida: el juego la pone a cero al colgarla (loadNif, ignoreRoot)
                    const NifXform& x = m.nodes[0].local;
                    const float far = std::fabs(x.t[0]) + std::fabs(x.t[1]) + std::fabs(x.t[2]), turn = x.r[0] + x.r[4] + x.r[8];
                    if (far > 0.05f || turn < 2.99f)
                        std::printf("%s: raíz movida %.1f %.1f %.1f, traza del giro %.2f, escala %.2f\n", path.c_str(), x.t[0], x.t[1], x.t[2], turn, x.s);
                }
                size_t off = 0;
                std::string which;
                for (const NifShape& sh : m.shapes)
                    if (sh.startsHidden) ++off, which += " " + sh.name;
                ++all;
                if (!off) continue;
                ++hidden;
                bare += off == m.shapes.size();
                std::printf("%s: %zu de %zu formas escondidas:%s\n", path.c_str(), off, m.shapes.size(), which.c_str());
            }
            std::printf("%d modelos, %d con piezas escondidas, %d se quedarían sin nada\n", all, hidden, bare);
            return 0;
        }
        std::vector<std::string> names;
        for (int i = 3; i < argc; ++i) names.push_back(argv[i]);
        if (names.empty()) names = {"CG02WeapBBGun", "WeapBBGun", "Weap10mmPistol", "WeapPoliceBaton", "WeapBaseballBat"};
        for (const std::string& n : names) {
            WeaponStats w;
            std::string why;
            if (!readWeapon(esm, n, w, &why)) { std::printf("%s: %s\n", n.c_str(), why.c_str()); continue; }
            printWeapon(w);
        }
        return 0;
    }

    // combate
    if (argc < 4) return 2;
    std::string cellName = argv[3];
    float seconds = argc > 4 && argv[4][0] != '-' ? float(std::atof(argv[4])) : 30.0f;
    std::vector<std::string> enable;
    std::string weapon = "Weap10mmPistol", enemyFaction, npcWeapon, mate;
    int ammo = 60;
    bool character = false;  // --personaje: con habilidades, armadura y desgaste (CharacterSystem)
    bool still = false, precision = false, verbose = false, animLog = false;
    bool vats = false, pushTest = false;  // --vats: dispara con V.A.T.S.; --empujar: PushActorAway al primero
    std::string explosionTest;            // --explosion EDID: explota junto al primer enemigo a los 2 s
    GameOptions level;
    for (int i = 4; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--activar" && i + 1 < argc) enable.push_back(lowerStr(argv[++i]));
        else if (a == "--arma" && i + 1 < argc) weapon = argv[++i];
        else if (a == "--municion" && i + 1 < argc) ammo = std::atoi(argv[++i]);
        else if (a == "--enemigo" && i + 1 < argc) enemyFaction = argv[++i];
        else if (a == "--companero" && i + 1 < argc) mate = lowerStr(argv[++i]);
        else if (a == "--quieto") still = true;
        else if (a == "--precision") precision = true;
        else if (a == "--dificultad" && i + 1 < argc) level.difficulty = std::atoi(argv[++i]);
        else if (a == "--detalle") verbose = true;
        else if (a == "--animaciones") animLog = true;
        else if (a == "--personaje") character = true;
        else if (a == "--arma-npc" && i + 1 < argc) npcWeapon = argv[++i];
        else if (a == "--vats") vats = true;
        else if (a == "--empujar") pushTest = true;
        else if (a == "--explosion" && i + 1 < argc) explosionTest = argv[++i];
    }
    EsmFile esm;
    GameData gd;
    if (!openData(dir, esm, gd)) return 1;
    CellScene sc;
    std::string err;
    if (!buildCell(esm, gd, cellName, sc, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
    // Activar los pedidos
    for (Placement& p : sc.placements) {
        if (!p.actor || !p.hidden) continue;
        const Record* b = esm.byFormId(p.baseId);
        std::string ed = b ? lowerStr(esm.editorId(*b)) : "";
        for (const std::string& f : enable)
            if (ed.find(f) != std::string::npos) p.hidden = p.disabled = false;
    }
    CollisionWorld cw;
    cw.build(sc);
    placeActorsOnGround(sc, cw);

    CombatWorld w(esm, gd);
    w.byPlayer = level.damageByPlayer(), w.toPlayer = level.damageToPlayer();
    float t = 0;
    w.log = [&](const std::string& s) { std::printf("%6.2f %s\n", t, s.c_str()); };
    w.onPlayerDeath = [&] { std::printf("%6.2f EL JUGADOR HA MUERTO\n", t); };
    int sounds = 0, haptics = 0;
    w.onSound = [&](uint32_t id, const float*) {
        ++sounds;
        if (animLog)
            if (const Record* r = esm.byFormId(id); r && esm.editorId(*r).find("Reload") != std::string::npos)
                std::printf("%6.2f     sonido %s\n", t, esm.editorId(*r).c_str());
    };
    w.onHaptic = [&](float, float) { ++haptics; };
    w.onShake = [&](float a, float s) { std::printf("  sacudida de los mandos: %.2f durante %.2f s\n", a, s); };
    w.onImageEffect = [&](uint32_t imad, float k) {
        const Record* r = esm.byFormId(imad);
        std::printf("  efecto de imagen %s al %.0f %%\n", r ? esm.editorId(*r).c_str() : "?", k * 100);
    };
    CharacterSystem cs(esm);
    if (character) {
        if (!cs.load(&err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
        w.attach(nullptr, nullptr, &cs);
        if (const Record* wp = esm.byEditorId(weapon)) cs.addItem(kHookPlayerRef, wp->formId, 1, true), cs.equipItem(kHookPlayerRef, wp->formId, false, true);
    }
    static const char* kClipNames[] = {"reposo de combate", "andar", "correr", "ataque", "golpe recibido", "muerte", "recarga",
                                       "reposo", "sacar arma", "guardar arma", "girar izq.", "girar der.", "paso izq.",
                                       "paso der.", "atrás", "cubrirse", "golpe parado", "andar (arma guardada)",
                                       "correr (arma guardada)", "levantarse", "estimulante"};
    int clipsSeen = 0;
    if (animLog)
        w.onClip = [&](const Combatant& a, int clip, const std::string& file) {
            ++clipsSeen;
            std::string f = file;
            size_t sl = f.rfind("_male\\");
            if (sl != std::string::npos) f = f.substr(sl + 6);
            std::printf("%6.2f     anim %s: %s (%s)\n", t, a.edid.c_str(), clip >= 0 && clip < kClipCount ? kClipNames[clip] : "?", f.c_str());
        };
    TeammateQuery tq;
    tq.w = &w;
    w.setScene(&sc, &cw);
    if (!mate.empty()) {
        for (const Combatant& c : w.combatants())
            if (lowerStr(c.edid).find(mate) != std::string::npos) tq.mates.push_back(c.ref), std::printf("compañero: %s\n", c.edid.c_str());
        if (tq.mates.empty()) std::printf("ningún personaje encaja con %s\n", mate.c_str());
        w.attach(&tq, nullptr, character ? &cs : nullptr);
    }
    if (const Record* pf = esm.byEditorId("PlayerFaction")) w.addToFaction(kHookPlayerRef, pf->formId, 0), tq.playerFactions.push_back(pf->formId);
    if (!enemyFaction.empty()) {
        if (const Record* f = esm.byEditorId(enemyFaction)) w.addToFaction(kHookPlayerRef, f->formId, 0), tq.playerFactions.push_back(f->formId);
        else std::printf("no está la facción %s\n", enemyFaction.c_str());
    }

    // --arma-npc: las personas activadas llevan esa arma (para probar la IA con armas de fuego)
    if (!npcWeapon.empty())
        for (const Combatant& c0 : w.combatants())
            if (!c0.creature && !enable.empty())
                for (const std::string& f : enable)
                    if (lowerStr(c0.edid).find(f) != std::string::npos) {
                        if (const Record* nw = esm.byEditorId(npcWeapon)) w.setActorWeapon(c0.ref, nw->formId);
                    }
    // Quiénes hay
    int active = 0;
    std::printf("%-30s %6s %5s %4s %4s %4s %-20s %s\n", "personaje", "salud", "agr.", "conf", "asis", "rad", "arma", "facciones");
    for (const Combatant& c : w.combatants()) {
        if (c.off) continue;
        ++active;
        std::string facs;
        for (uint32_t f : c.factions)
            if (const Record* r = esm.byFormId(f)) facs += esm.editorId(*r) + " ";
        std::printf("%-30s %6.0f %5d %4d %4d %4.0f %-20s %s%s\n", c.edid.c_str(), c.maxHealth, c.aggression, c.confidence,
                    c.assistance, c.radius, c.hasWeapon ? c.weapon.edid.c_str() : (c.creature ? "(muerde)" : "(puños)"),
                    facs.c_str(), c.essential ? " ESENCIAL" : "");
    }
    std::printf("%d activos de %zu\n", active, w.combatants().size());
    for (const std::string& s : w.animReport()) std::printf("  anim %s\n", s.c_str());

    // Jugador: en el inicio de la celda, o a ~600 unidades del primer activo que lo odie
    WeaponStats first;  // con un arma de cuerpo a cuerpo se empieza al lado
    if (const Record* r = esm.byEditorId(weapon)) readWeapon(esm, r->formId, first);
    const float away = first.formId && first.melee() ? 75.0f : 500.0f;
    float feet[3] = {sc.spawn[0], sc.spawn[1], sc.spawn[2]};
    auto wanted = [&](const Combatant& c) {
        if (enable.empty()) return true;
        for (const std::string& f : enable)
            if (lowerStr(c.edid).find(f) != std::string::npos) return true;
        return false;
    };
    for (const Combatant& c : w.combatants()) {
        if (c.off || !wanted(c)) continue;
        for (int k = 0; k < 8; ++k) {
            float a = k * 0.785f;
            float p[3] = {c.pos[0] + std::sin(a) * away, c.pos[1] + std::cos(a) * away, c.pos[2]};
            float g;
            if (!cw.groundHeight(p[0], p[1], p[2] + 60, p[2] - 200, g)) continue;
            p[2] = g;
            float e1[3] = {p[0], p[1], g + 110}, e2[3] = {c.pos[0], c.pos[1], c.pos[2] + c.height * 0.6f};
            if (!cw.lineOfSight(e1, e2)) continue;
            std::memcpy(feet, p, sizeof(feet));
            k = 99;
        }
        break;
    }
    std::printf("jugador en (%.0f, %.0f, %.0f)\n", feet[0], feet[1], feet[2]);
    const Record* wr = esm.byEditorId(weapon);
    if (wr) {
        WeaponStats ws;
        readWeapon(esm, wr->formId, ws);
        printWeapon(ws);
        if (ws.ammo) w.addAmmo(ws.ammo, ammo);
        w.equipPlayerWeapon(wr->formId);
    }

    if (precision) {
        // A la cabeza y al pecho de cada uno, desde los ojos del jugador
        int ok = 0, tests = 0;
        for (const Combatant& c : w.combatants()) {
            if (c.off) continue;
            for (float hf : {0.92f, 0.6f}) {
                float eye[3] = {feet[0], feet[1], feet[2] + 110};
                float aim[3] = {c.pos[0], c.pos[1], c.pos[2] + c.height * hf};
                float d[3] = {aim[0] - eye[0], aim[1] - eye[1], aim[2] - eye[2]};
                float l = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
                for (float& v : d) v /= l;
                Combatant* cc = w.combatant(c.ref);
                float before = cc->health;
                w.playerFired(0, eye, d);
                ++tests;
                bool see = cw.lineOfSight(eye, aim);
                if (!see) --tests;
                else if (cc->health < before) ++ok;
                std::printf("  disparo a %s al %.0f%% de su altura: %s\n", c.edid.c_str(), hf * 100,
                            !see ? "no se ve (pared)" : cc->health < before ? "acierta" : "falla");
                w.resurrect(c.ref);
                w.stopCombat(c.ref);
            }
        }
        std::printf("precisión: %d de %d\n", ok, tests);
    }

    const float dt = 1.0f / 72;
    float vz = 0, fireT = 0, swingT = 0;
    int shots = 0;
    for (; t < seconds; t += dt) {
        // Objetivo del jugador: el vivo más cercano que esté en combate o sea hostil
        const Combatant* tgt = nullptr;
        const Combatant* hidden = nullptr;
        float best = 1e18f, bestHidden = 1e18f;
        for (const Combatant& c : w.combatants()) {
            if (c.off || c.state == Combatant::kDead || c.state == Combatant::kDown || tq.isTeammate(c.ref)) continue;
            if (!w.isInCombat(c.ref) && !w.hostileTo(c, kHookPlayerRef) && !(wanted(c) && !enable.empty())) continue;
            float dx = c.pos[0] - feet[0], dy = c.pos[1] - feet[1], d2 = dx * dx + dy * dy;
            float e1[3] = {feet[0], feet[1], feet[2] + 100}, e2[3] = {c.pos[0], c.pos[1], c.pos[2] + c.height * 0.5f};
            float e3[3] = {c.pos[0], c.pos[1], c.pos[2] + c.height * 0.95f};
            if (!cw.lineOfSight(e1, e2) && !cw.lineOfSight(e1, e3)) {
                // No se ve: se apunta como destino por si no hay ninguno a la vista
                if (d2 < bestHidden) { bestHidden = d2; hidden = &c; }
                continue;
            }
            if (d2 < best) { best = d2; tgt = &c; }
        }
        if (!tgt && hidden && !still) {
            float dx = hidden->pos[0] - feet[0], dy = hidden->pos[1] - feet[1], l = std::sqrt(dx * dx + dy * dy);
            cw.move(feet, dx / l * 140 * dt, dy / l * 140 * dt, vz, dt);
        }
        PlayerCombatInput in;
        std::memcpy(in.feet, feet, sizeof(in.feet));
        in.eye[0] = feet[0];
        in.eye[1] = feet[1];
        in.eye[2] = feet[2] + 110;
        const WeaponStats* pw = w.playerWeapon();
        if (tgt && pw && !w.playerDead()) {
            float aim[3] = {tgt->pos[0], tgt->pos[1], tgt->pos[2] + tgt->height * 0.7f};
            in.weaponPose = true;
            in.muzzle[0] = feet[0];
            in.muzzle[1] = feet[1];
            in.muzzle[2] = feet[2] + 95;
            float d[3] = {aim[0] - in.muzzle[0], aim[1] - in.muzzle[1], aim[2] - in.muzzle[2]};
            float l = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            for (int k = 0; k < 3; ++k) in.aim[k] = d[k] / l;
            for (int k = 0; k < 3; ++k) in.grip[k] = in.muzzle[k] - in.aim[k] * 10, in.tip[k] = in.muzzle[k];
            if (pw->melee()) {
                // Acercarse y dar golpes de arriba abajo delante del objetivo
                float dist = std::sqrt(best);
                if (dist > 60 && !still) cw.move(feet, d[0] / l * 200 * dt, d[1] / l * 200 * dt, vz, dt);
                swingT += dt;
                float ph = std::fmod(swingT, 0.8f) / 0.8f;
                float hx = feet[0] + in.aim[0] * 25, hy = feet[1] + in.aim[1] * 25, hz = feet[2] + 100;
                float down = ph < 0.3f ? ph / 0.3f : 0.0f;  // golpe rápido, luego vuelta lenta
                float up = ph >= 0.3f ? (ph - 0.3f) / 0.7f : 0.0f;
                float k = ph < 0.3f ? down : 1 - up;
                in.grip[0] = hx; in.grip[1] = hy; in.grip[2] = hz - 50 * k;
                in.tip[0] = hx + in.aim[0] * (20 + 40 * k); in.tip[1] = hy + in.aim[1] * (20 + 40 * k);
                in.tip[2] = hz + 35 - 85 * k;
            } else if (!vats) {
                fireT += dt;
                if (fireT > 0.45f) { fireT = 0; in.trigger = 1; ++shots; }
                if (w.clip() == 0 && w.reserve() > 0) in.reload = true;
            }
        } else if (!still) {
            cw.move(feet, 0, 0, vz, dt);
        }
        w.playerInput(in);
        // V.A.T.S.: entra, enseña blancos y partes, llena la cola apuntando a la cabeza (o al tronco) y dispara
        if (vats && tgt && w.vatsMode() == 0 && w.actionPoints() >= (pw ? pw->actionCost() : 20) && w.vatsEnter()) {
            for (const auto& vt : w.vatsTargets()) {
                std::printf("%6.2f     V.A.T.S. %s a %.0f:", t, vt.name.c_str(), vt.dist);
                for (const auto& vp : vt.parts) std::printf(" %s %.0f%%", vp.name.c_str(), vp.chance * 100);
                std::printf("\n");
            }
            const auto& parts = w.vatsTargets()[size_t(w.vatsTargetIndex())].parts;
            int want = -1;
            for (size_t k = 0; k < parts.size(); ++k)
                if (parts[k].limb == 1 && parts[k].chance > 0.25f) want = int(k);
            while (want >= 0 && w.vatsPartIndex() != want) w.vatsSelect(0, 1);
            while (w.vatsAddShot()) {}
            std::printf("%6.2f     V.A.T.S.: %zu disparos, quedan %.0f puntos\n", t, w.vatsShots().size(), w.vatsPointsLeft());
            w.vatsExecute();
        }
        if (!explosionTest.empty() && t < 2 && t + dt >= 2 && tgt) {
            const Record* ex = esm.byEditorId(explosionTest);
            float at[3] = {tgt->pos[0] + 30, tgt->pos[1], tgt->pos[2]};
            if (ex) w.explode(ex->formId, at, kHookPlayerRef);
            else std::printf("no hay %s\n", explosionTest.c_str());
        }
        if (pushTest && t < 1 && t + dt >= 1 && tgt) w.pushActorAway(tgt->ref, kHookPlayerRef, 120);
        w.tick(dt * w.timeScale());
        // Como en las gafas: la pose con la que se pinta cada personaje coloca su arma (mano o funda)
        std::vector<NifXform> pose;
        for (const Combatant& c : w.combatants()) {
            if (c.off || c.placement < 0) continue;
            const Placement& p = sc.placements[size_t(c.placement)];
            int ri = p.model >= 0 && size_t(p.model) < sc.modelRig.size() ? sc.modelRig[size_t(p.model)] : -1;
            if (ri < 0) continue;
            if (!w.actorPose(&sc, c.placement, pose)) rigWorld(sc.rigs[size_t(ri)], t + p.animPhase, pose);
            w.notePose(&sc, c.placement, pose);
            if (animLog && c.weaponShown && std::fmod(t, 3.0f) < dt) {
                // Dónde va el arma respecto a los pies, y si es la mano
                const float* m = c.weaponM;
                std::printf("%6.2f     arma de %s %s: (%.0f, %.0f, %.0f) respecto a los pies, inclinación %.0f°\n", t,
                            c.edid.c_str(), c.weaponOut ? "en la mano" : "guardada", m[12] - c.pos[0], m[13] - c.pos[1],
                            m[14] - c.pos[2], c.aimPitch * 57.3f);
            }
        }
        if (verbose && std::fmod(t, 2.0f) < dt) {
            for (const Combatant& c : w.combatants()) {
                if (c.off || c.state == Combatant::kDead) continue;
                float dx = c.pos[0] - feet[0], dy = c.pos[1] - feet[1];
                float e1[3] = {feet[0], feet[1], feet[2] + 100}, e2[3] = {c.pos[0], c.pos[1], c.pos[2] + c.height * 0.5f};
                std::string why;
                {
                    float d[3] = {e2[0] - e1[0], e2[1] - e1[1], e2[2] - e1[2]};
                    float l = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
                    for (float& v : d) v /= l;
                    CollisionWorld::RayHit h;
                    if (cw.raycast(e1, d, l - 1, h) && h.placement >= 0)
                        why = " tapa " + sc.modelKeys[size_t(sc.placements[size_t(h.placement)].model)] + " a " +
                              std::to_string(int(h.t)) + " de " + std::to_string(int(l));
                }
                std::printf("%6.2f     %s a %.0f (dz %.0f), alto %.0f, estado %d, %s%s\n", t, c.edid.c_str(), std::sqrt(dx * dx + dy * dy),
                            c.pos[2] - feet[2], c.height, int(c.state), cw.lineOfSight(e1, e2) ? "se ve" : "no se ve", why.c_str());
            }
        }
    }
    int dead = 0, alive = 0;
    for (const Combatant& c : w.combatants()) {
        if (c.off) continue;
        (c.state == Combatant::kDead ? dead : alive)++;
    }
    if (character)
        std::printf("arma del jugador al %.1f%%\n", double(w.playerWeapon() ? cs.itemCondition(kHookPlayerRef, w.playerWeapon()->formId) : 0) * 100);
    if (animLog) std::printf("%d animaciones empezadas\n", clipsSeen);
    for (const Combatant& c : w.combatants()) {
        if (!c.limbsGone && !c.ashed && !c.crippledSaid) continue;
        std::printf("cuerpo de %s:%s", c.edid.c_str(), c.ashed ? " ceniza" : "");
        for (int k = 0; k < kLimbCount; ++k)
            if ((c.limbsGone >> k) & 1) std::printf(" sin %s;", limbName(k));
        for (int k = 1; k < kPartCount; ++k)
            if (c.crippled(k)) std::printf(" %s tullido;", bodyPartName(k));
        std::printf("\n");
    }
    if (w.explosions()) std::printf("%d explosiones\n", w.explosions());
    std::printf("fin: %d muertos, %d vivos; jugador con %.0f de %.0f; %d gatillazos, cargador %d + %d; %d sonidos, %d vibraciones\n",
                dead, alive, w.playerHealth(), w.playerMaxHealth(), shots, w.clip(), w.reserve(), sounds, haptics);
    return 0;
}

namespace {

int stealthCommand(const std::string& dir, const std::string& cellName, const std::vector<std::string>& enable0,
                   const std::string& who) {
    EsmFile esm;
    GameData gd;
    if (!openData(dir, esm, gd)) return 1;
    std::vector<std::string> enable;
    for (const std::string& e : enable0) enable.push_back(lowerStr(e));
    CellScene sc;
    std::string err;
    if (!buildCell(esm, gd, cellName, sc, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
    for (Placement& p : sc.placements) {
        if (!p.actor || !p.hidden) continue;
        const Record* b = esm.byFormId(p.baseId);
        std::string ed = b ? lowerStr(esm.editorId(*b)) : "";
        for (const std::string& f : enable)
            if (ed.find(f) != std::string::npos) p.hidden = p.disabled = false;
    }
    CollisionWorld cw;
    cw.build(sc);
    placeActorsOnGround(sc, cw);
    struct Case { const char* name; float ang, dist; bool sneak; float speed; float light; };
    // ang: 0 delante de él, 180 detrás. light < 0: la de la escena
    const Case cases[] = {
        {"de pie, delante, 600", 0, 600, false, 0, -1},
        {"de pie, delante, 1800", 0, 1800, false, 0, -1},
        {"de pie, detrás, 300, quieto", 180, 300, false, 0, -1},
        {"de pie, detrás, 300, andando", 180, 300, false, 120, -1},
        {"de pie, detrás, 300, corriendo", 180, 300, false, 350, -1},
        {"agachado, delante, 600, quieto", 0, 600, true, 0, -1},
        {"agachado, delante, 600, quieto, oscuro", 0, 600, true, 0, 0.05f},
        {"agachado, delante, 600, quieto, mucha luz", 0, 600, true, 0, 1.0f},
        {"agachado, delante, 200, andando", 0, 200, true, 80, -1},
        {"agachado, detrás, 150, andando", 180, 150, true, 80, -1},
        {"agachado, delante, 200, andando, luz media", 0, 200, true, 80, 0.5f},
        {"agachado, delante, 600, quieto, Sigilo 80", 0, 600, true, 0, -1},
        {"agachado, detrás, 300, dispara", 180, 300, true, 0, -1},
    };
    float t = 0;
    for (const Case& k : cases) {
        CombatWorld w(esm, gd);
        TeammateQuery q;
        q.w = &w;
        q.sneaking = k.sneak;
        q.sneakSkill = std::strstr(k.name, "Sigilo 80") ? 80 : 15;
        w.attach(&q, nullptr, nullptr);
        if (const Record* pf = esm.byEditorId("PlayerFaction")) w.addToFaction(kHookPlayerRef, pf->formId, 0), q.playerFactions.push_back(pf->formId);
        w.setScene(&sc, &cw);
        std::vector<std::string> log;
        w.log = [&](const std::string& s) { char b[16]; std::snprintf(b, sizeof b, "%5.1f", t); log.push_back(b + s); };
        // El observador: el pedido, o el primero activo que odie al jugador
        Combatant* a = nullptr;
        for (Combatant& c : w.all()) {
            if (c.off || c.state == Combatant::kDead) continue;
            if (!who.empty() ? lowerStr(c.edid).find(lowerStr(who)) != std::string::npos : w.hostileTo(c, kHookPlayerRef)) { a = &c; break; }
        }
        if (!a) { std::printf("no hay ningún personaje hostil activo en %s\n", cellName.c_str()); return 1; }
        const uint32_t ref = a->ref;
        // Que no se mueva por su cuenta: sitio y mirada fijos (solo se mide lo que nota)
        const float apos[3] = {a->pos[0], a->pos[1], a->pos[2]};
        // Un sitio a esa distancia que se vea desde sus ojos (sin paredes); él mira según el caso (delante o de espaldas)
        float dirAng = a->yaw, feet[3] = {apos[0], apos[1], apos[2]};
        bool found = false;
        for (int s = 0; s < 32 && !found; ++s) {
            float d = a->yaw + s * 0.19635f;
            float p[3] = {apos[0] + std::sin(d) * k.dist, apos[1] + std::cos(d) * k.dist, apos[2]}, g;
            if (!cw.groundHeight(p[0], p[1], p[2] + 80, p[2] - 200, g)) continue;
            p[2] = g;
            float e1[3] = {apos[0], apos[1], apos[2] + 100}, e2[3] = {p[0], p[1], g + 60};
            if (!cw.lineOfSight(e1, e2)) continue;
            dirAng = d, std::memcpy(feet, p, sizeof(feet)), found = true;
        }
        if (!found) std::printf("(sin sitio a la vista a %.0f) ", k.dist);
        const float yaw = dirAng - k.ang * 3.14159265f / 180;
        const float dt = 1.0f / 30;
        float firstNotice = -1, firstSee = -1, walked = 0;
        int lastLv = 0;
        for (t = 0; t < 6; t += dt) {
            PlayerCombatInput in;
            float f[3] = {feet[0], feet[1], feet[2]};
            if (k.speed > 0) {
                walked += k.speed * dt;
                float side = std::fmod(walked, 200.0f) - 100;  // va y viene de lado a lado
                f[0] += std::cos(dirAng) * side, f[1] -= std::sin(dirAng) * side;
            }
            std::memcpy(in.feet, f, sizeof(in.feet));
            in.eye[0] = f[0], in.eye[1] = f[1], in.eye[2] = f[2] + (k.sneak ? 70 : 115);
            w.playerInput(in);
            if (std::strstr(k.name, "dispara") && t > 2 && t - dt <= 2) {
                float d[3] = {0, 0, 1};
                w.makeNoise(in.eye, 110, 2600);
                (void)d;
            }
            if (k.light >= 0) w.overrideLight(k.light);
            w.tick(dt);
            // Sin moverse del sitio; mientras no note nada, mirando hacia donde dice el caso (si lo nota, se gira solo)
            if (Combatant* c = w.combatant(ref)) w.placeActor(ref, apos, w.detectionLevel(ref, kHookPlayerRef) == 0 ? yaw : c->yaw);
            int lv = w.detectionLevel(ref, kHookPlayerRef);
            if (lv >= 1 && firstNotice < 0) firstNotice = t;
            if (lv == 3 && firstSee < 0) firstSee = t;
            lastLv = lv;
            if (firstSee >= 0) break;
        }
        {
            float e1[3] = {apos[0], apos[1], apos[2] + 100}, e2[3] = {feet[0], feet[1], feet[2] + 100};
            std::printf("[%s yaw %.2f, línea de vista %d, amb %.2f %.2f %.2f, %zu luces] ", a ? w.combatant(ref)->edid.c_str() : "", yaw,
                        int(cw.lineOfSight(e1, e2)), sc.ambient[0], sc.ambient[1], sc.ambient[2], sc.lights.size());
        }
        std::printf("%-42s luz %.2f: ", k.name, w.playerLight());
        if (firstSee >= 0) std::printf("lo VE a los %.1f s", firstSee);
        else if (firstNotice >= 0) std::printf("lo NOTA a los %.1f s, no lo ve", firstNotice);
        else std::printf("OCULTO los 6 s");
        std::printf(" (%s)\n", CombatWorld::detectionName(lastLv));
        (void)log;
    }
    return 0;
}

}  // namespace
