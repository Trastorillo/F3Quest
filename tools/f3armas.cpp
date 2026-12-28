// f3info armas <Data> --poses <salida.png> <NPC>[=ARMA]
//     Tira de un personaje (EditorID de su NPC_) con su arma, tal como la coloca CombatWorld (la misma cuenta que en las
//     gafas): guardada (frente, derecha, espalda, izquierda), andando con ella guardada, sacándola antes y después de la
//     marca Attach, sacada (frente, derecha, espalda) y muerto. =ARMA le cambia el arma.
//     Con --apuntando detrás: sacada y apuntando quieto (derecha), andando con ella (derecha, frente) y atacando (derecha, frente,
//     espalda). Dice dónde quedan el arma y la mano, en unidades del actor.
// f3info armas <Data> --piezas [ARMA...]   piezas que se mueven ("##...") de las armas de cuerpo a cuerpo (todas, o esas): dónde
//     las trae el modelo y dónde las dejan las animaciones de su clase al empezar y al acabar
// f3info armas <Data> --mano [ARMA...]   cada arma de cuerpo a cuerpo (todas, o esas) en la mano del jugador: que no pierda formas
//     que el juego pinta, que tenga sus texturas, que la palma quede en el arma y que asome del puño lo que mide su modelo sacado
// f3info armas <Data> --quien <filtro>...   personajes cuyo EditorID lleva el filtro y arma que les toca
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "data/bsa.h"
#include "data/dds.h"
#include "data/esm.h"
#include "preview.h"
#include "world/actor.h"
#include "world/cell.h"
#include "world/combat.h"
#include "world/combat_anim.h"
#include "world/player_body.h"

using namespace f3;

namespace {
std::string low(std::string s) {
    for (char& c : s) c = char(std::tolower(uint8_t(c)));
    return s;
}

// Copia del modelo con la piel ya deformada por la pose, para la vista previa
NifModel baked(const NifModel& src, const std::vector<NifXform>& world) {
    NifModel m = src;
    std::vector<NifXform> pal;
    for (NifShape& sh : m.shapes) {
        skinPalette(sh.skin, world, pal);
        for (size_t v = 0; v * 3 + 2 < sh.rawPositions.size() && v * 4 + 3 < sh.skin.vBone.size(); ++v) {
            float o[3] = {0, 0, 0}, on[3] = {0, 0, 0};
            for (size_t k = 0; k < 4; ++k) {
                const float g = sh.skin.vWeight[v * 4 + k];
                const uint16_t b = sh.skin.vBone[v * 4 + k];
                if (g <= 0 || b >= pal.size()) continue;
                float q[3];
                pal[b].apply(&sh.rawPositions[v * 3], q);
                for (int c = 0; c < 3; ++c) o[c] += g * q[c];
                if (sh.rawNormals.size() != sh.rawPositions.size()) continue;
                pal[b].applyDir(&sh.rawNormals[v * 3], q);
                for (int c = 0; c < 3; ++c) on[c] += g * q[c];
            }
            for (size_t c = 0; c < 3; ++c) {
                sh.positions[v * 3 + c] = o[c];
                if (sh.normals.size() == sh.positions.size()) sh.normals[v * 3 + c] = on[c];
            }
        }
    }
    return m;
}
}  // namespace

static int partsCommand(int argc, char** argv, const EsmFile& esm, const GameData& gd) {
    CombatAnimLibrary lib(gd);
    std::vector<std::string> done;
    for (const Record& r : esm.records()) {
        WeaponStats w;
        if (r.type != fourcc("WEAP") || !readWeapon(esm, r.formId, w) || w.model.empty() || w.anim > kAnimMelee2H) continue;
        if (argc > 4 && std::none_of(argv + 4, argv + argc, [&](const char* a) { return w.edid == a; })) continue;
        std::string key = BsaArchive::normalize(w.model);
        if (key.rfind("meshes\\", 0) != 0) key = "meshes\\" + key;
        if (std::find(done.begin(), done.end(), key) != done.end()) continue;
        done.push_back(key);
        NifModel m;
        if (!loadHeldModel(gd, key, m)) continue;
        bool any = false;
        for (const NifNode& n : m.nodes) {
            if (n.name.rfind("##", 0) != 0) continue;
            if (!any) std::printf("%s (%s)\n", w.edid.c_str(), key.c_str());
            any = true;
            std::printf("  %-18s modelo (%.2f %.2f %.2f)\n", n.name.c_str(), n.local.t[0], n.local.t[1], n.local.t[2]);
            for (const char* dir : {"meshes\\characters\\_male\\", "meshes\\characters\\_1stperson\\"})
                for (const char* clip : {"equip", "aim", "idle", "attackright_a", "attackpower", "blockidle", "unequip", "holster"}) {
                    const auto a = lib.load(std::string(dir) + weaponAnimPrefix(int(w.anim)) + clip + ".kf");
                    if (!a) continue;
                    std::map<std::string, KfKey> k0, k1;
                    a->sample(0, k0), a->sample(a->duration, k1);
                    const auto i0 = k0.find(low(n.name)), i1 = k1.find(low(n.name));
                    if (i0 == k0.end() || i1 == k1.end()) continue;
                    const KfKey &p = i0->second, &q = i1->second;
                    std::printf("    %-9s %-14s (%.2f %.2f %.2f) -> (%.2f %.2f %.2f)%s%s  giro %.2f %.2f %.2f %.2f\n", dir[18] == '_' && dir[19] == 'm' ? "3.a" : "1.a", clip,
                                p.t[0], p.t[1], p.t[2], q.t[0], q.t[1], q.t[2], q.hasT ? "" : " sin sitio", q.hasR ? "" : " sin giro", q.q[0], q.q[1], q.q[2], q.q[3]);
                    // Cuándo se mueve, entre las marcas de cogerla y soltarla
                    float from = -1, to = -1;
                    std::map<std::string, KfKey> k;
                    for (float t = 0; t <= a->duration; t += 1.0f / 60) {
                        a->sample(t, k);
                        const float* at = k[low(n.name)].t;
                        const auto far = [&](const KfKey& o) { return std::fabs(at[0] - o.t[0]) + std::fabs(at[1] - o.t[1]) + std::fabs(at[2] - o.t[2]); };
                        if (from < 0 && far(p) > 0.05f) from = t;
                        if (far(q) > 0.05f) to = t;
                    }
                    if (from >= 0) std::printf("              se mueve de %.2f a %.2f s, de %.2f\n", from, to, a->duration);
                    for (const auto& [t, mark] : a->textKeys)
                        if (from >= 0 && (low(mark).rfind("attach", 0) == 0 || low(mark).rfind("detach", 0) == 0)) std::printf("              %.2f s: %.40s\n", t, mark.c_str());
                }
        }
    }
    return 0;
}

static int inHandCommand(int argc, char** argv, const EsmFile& esm, const GameData& gd) {
    PlayerBody body;
    std::string err;
    if (!buildPlayerBody(esm, gd, body, &err) || !loadPlayerLocomotion(gd, body, &err)) std::printf("cuerpo: %s\n", err.c_str());
    if (!body.valid()) return 1;
    int bad = 0, seen = 0;
    for (const Record& r : esm.records()) {
        WeaponStats w;
        if (r.type != fourcc("WEAP") || !readWeapon(esm, r.formId, w) || w.model.empty() || w.anim > kAnimMelee2H) continue;
        if (argc > 4 ? std::none_of(argv + 4, argv + argc, [&](const char* a) { return w.edid == a; }) : !w.playable()) continue;
        ++seen;
        std::string key = BsaArchive::normalize(w.model), why, wrong;
        if (key.rfind("meshes\\", 0) != 0) key = "meshes\\" + key;
        NifModel raw;
        std::vector<uint8_t> bytes;
        if (!gd.read(key, bytes) || !loadNif(bytes.data(), bytes.size(), raw, nullptr)) { std::printf("MAL  %s: no se lee %s\n", w.edid.c_str(), key.c_str()); ++bad; continue; }
        if (!loadPlayerWeapon(esm, gd, w.edid, body, &why)) { std::printf("MAL  %s: %s\n", w.edid.c_str(), why.c_str()); ++bad; continue; }
        std::string lost;
        for (const NifShape& sh : raw.shapes) {
            const bool kept = std::any_of(body.weapon.shapes.begin(), body.weapon.shapes.end(), [&](const NifShape& k) { return k.block == sh.block; });
            if (!kept) lost += " " + sh.name + (sh.skinned ? "(piel)" : sh.startsHidden ? "(escondida)" : sh.propertyTypes.find("Shader") == std::string::npos ? "(sin sombreador)" : "(?)");
        }
        for (const NifShape& sh : body.weapon.shapes) {
            std::string t = BsaArchive::normalize(sh.diffuse);
            if (t.rfind("textures\\", 0) != 0) t = "textures\\" + t;
            if (sh.name.rfind("##VisCtrl", 0) == 0) continue;  // una mota de décimas que solo lleva el interruptor de los efectos
            if (sh.diffuse.empty() || !gd.exists(t)) {
                float a[3] = {1e9f, 1e9f, 1e9f}, b[3] = {-1e9f, -1e9f, -1e9f};
                for (size_t i = 0; i < sh.positions.size(); ++i) a[i % 3] = std::min(a[i % 3], sh.positions[i]), b[i % 3] = std::max(b[i % 3], sh.positions[i]);
                char box[160];
                std::snprintf(box, sizeof box, " (de %.1f %.1f %.1f a %.1f %.1f %.1f, alfa %.2f, mezcla %d, %s)", a[0], a[1], a[2], b[0], b[1], b[2], sh.materialAlpha, int(sh.alphaBlend), sh.propertyTypes.c_str());
                wrong += " sin textura " + sh.name + " " + sh.diffuse + box;
            }
        }
        // En la mano quieta: la palma, en el espacio del arma, y lo que asoma por el lado de la punta
        BodyPoseInput in;
        in.eye[0] = in.eye[1] = 0, in.eye[2] = 120, in.headYaw = 0, in.feetZ = 0;
        in.hand[0] = in.hand[1] = true, in.weaponDrawn = true;
        in.handPos[0][0] = -13, in.handPos[1][0] = 13;
        const float rot[9] = {1, 0, 0, 0, 0, -1, 0, 1, 0};  // el mando de frente
        for (int h = 0; h < 2; ++h) in.handPos[h][1] = 32, in.handPos[h][2] = 100, std::memcpy(in.handRot[h], rot, sizeof(rot));
        BodyPoseState st;
        std::vector<NifXform> world;
        posePlayerBody(body, st, in, 0, world);
        float palmW[3], palm[3], lo = 1e9f, hi = -1e9f, near2 = 1e9f;
        world[size_t(body.hand[1])].apply(body.palm[1], palmW);
        world[size_t(body.weaponBone)].inverse().apply(palmW, palm);
        for (const NifShape& sh : body.weapon.shapes)
            for (size_t i = 0; i + 2 < sh.positions.size(); i += 3) {
                const float* p = &sh.positions[i];
                lo = std::min(lo, p[1]), hi = std::max(hi, p[1]);
                near2 = std::min(near2, std::hypot(p[0] - palm[0], p[1] - palm[1], p[2] - palm[2]));
            }
        // Las piezas que despliega la animación de sacarla ya no están donde las trae el modelo
        KfAnim equip;
        if (gd.read(weaponEquipPath(weaponAnimPrefix(int(w.anim))), bytes) && loadKf(bytes.data(), bytes.size(), equip) && unfoldTime(equip, raw) >= 0) {
            std::map<std::string, KfKey> end;
            equip.sample(equip.duration, end);
            for (const NifNode& n : body.weapon.nodes)
                if (const auto k = end.find(low(n.name)); n.name.rfind("##", 0) == 0 && k != end.end() && k->second.hasT) {
                    const float* t = k->second.t;
                    const bool out = std::hypot(n.local.t[0] - t[0], n.local.t[1] - t[1], n.local.t[2] - t[2]) < 0.1f;
                    (out ? lost : wrong) += (out ? "  sacada " : " plegada ") + n.name;
                }
        }
        std::printf("%-4s %-34s formas %zu/%zu  largo %.1f  asoma %.1f  palma a %.1f (%.1f %.1f %.1f)%s%s%s\n", wrong.empty() ? "OK" : "MAL", w.edid.c_str(), body.weapon.shapes.size(),
                    raw.shapes.size(), hi - lo, hi - palm[1], near2, palm[0], palm[1], palm[2], lost.empty() ? "" : " |", lost.c_str(), wrong.c_str());
        bad += !wrong.empty();
    }
    std::printf("%d armas, %d mal\n", seen, bad);
    return bad ? 1 : 0;
}

int armasPosesCommand(int argc, char** argv, const EsmFile& esm, const GameData& gd) {
    if (argc > 3 && std::string(argv[3]) == "--mano") return inHandCommand(argc, argv, esm, gd);
    if (argc > 3 && std::string(argv[3]) == "--piezas") return partsCommand(argc, argv, esm, gd);
    if (argc > 4 && std::string(argv[3]) == "--quien") {

        for (const Record& rec : esm.records()) {
            const Record* r = &rec;
            if (rec.type != fourcc("NPC_")) continue;
            const std::string e = low(esm.editorId(*r));
            bool wanted = false;
            for (int i = 4; i < argc; ++i) wanted |= e.find(low(argv[i])) != std::string::npos;
            if (!wanted) continue;
            CombatWorld w(esm, gd);
            CellScene one;
            RefPlace p;
            p.ref = 0xFF000801, p.base = r->formId;
            addPlaced(esm, gd, {p}, one);
            w.setScene(&one, nullptr);
            const Combatant* c = w.combatant(p.ref);
            std::printf("%08X %-34s %s\n", r->formId, esm.editorId(*r).c_str(),
                        !c ? "(sin modelo)" : c->hasWeapon ? (c->weapon.edid + " " + c->weapon.model + " tipo " + std::to_string(c->weapon.anim)).c_str() : "sin arma");
        }
        return 0;
    }
    if (argc < 6) return 2;
    std::string who = argv[5], weap;
    if (size_t eq = who.find('='); eq != std::string::npos) weap = who.substr(eq + 1), who.resize(eq);
    const Record* npc = esm.byEditorId(who);
    if (!npc || npc->type != fourcc("NPC_")) { std::fprintf(stderr, "no está %s\n", who.c_str()); return 1; }
    enum { kRest, kWalk, kDraw0, kDraw1, kOut, kDead, kWalkOut, kAiming };
    struct Col { int what; float yaw; };
    const bool aiming = argc > 6 && std::string(argv[6]) == "--apuntando";
    std::vector<Col> cols = {{kRest, 180}, {kRest, 90}, {kRest, 0}, {kRest, 270}, {kWalk, 90}, {kDraw0, 90}, {kDraw1, 90},
                        {kOut, 180}, {kOut, 90}, {kOut, 0}, {kDead, 90}};
    if (aiming) cols = {{kOut, 90}, {kWalkOut, 90}, {kWalkOut, 180}, {kAiming, 90}, {kAiming, 180}, {kAiming, 0}};
    const int n = int(cols.size());
    const float kStep = 95;
    CellScene sc;
    std::vector<RefPlace> refs;
    for (int i = 0; i < n; ++i) {
        RefPlace p;
        p.ref = 0xFF000801 + uint32_t(i), p.base = npc->formId;
        p.pos[0] = (float(i) - (n - 1) * 0.5f) * kStep;
        p.rot[2] = cols[i].yaw * 3.14159265f / 180;
        refs.push_back(p);
    }
    addPlaced(esm, gd, refs, sc);
    for (int k = 0; k < 3; ++k) sc.ambient[k] = 0.4f, sc.directional[k] = 0.6f;
    sc.directionalDir[0] = 0.4f, sc.directionalDir[1] = -0.7f, sc.directionalDir[2] = 0.6f;
    sc.fogNear = sc.fogFar = 0;
    syncLightingGamma(sc);
    CombatWorld w(esm, gd);
    w.setScene(&sc, nullptr);
    if (!weap.empty()) {
        const Record* r = esm.byEditorId(weap);
        for (int i = 0; i < n; ++i)
            if (!r || !w.setActorWeapon(refs[size_t(i)].ref, r->formId)) { std::fprintf(stderr, "no vale el arma %s\n", weap.c_str()); return 1; }
    }
    // Con listas al azar cada copia saldría con un arma distinta: todas con la de la primera
    if (const Combatant* first = w.combatant(refs[0].ref); first && first->hasWeapon)
        for (int i = 1; i < n; ++i) w.setActorWeapon(refs[size_t(i)].ref, first->weapon.formId);
    const float dt = 1.0f / 72;
    CellScene out = sc;
    for (int i = 0; i < n; ++i) {
        Combatant* c = w.combatant(refs[size_t(i)].ref);
        if (!c || !c->anims) { std::fprintf(stderr, "sin personaje\n"); return 1; }
        auto run = [&](float secs) { for (float t = 0; t < secs; t += dt) c->anim.advance(dt); };
        const int what = cols[i].what;
        c->driven = what != kRest;
        if (what == kWalk) w.playClip(*c, kClipWalkRest, true, 1, 0), run(0.5f);
        if (what >= kDraw0) {
            const bool anim = w.drawWeapon(*c);
            float mark = 0.3f;
            if (anim && c->anim.cur)
                for (const auto& [t, k] : c->anim.cur->textKeys)
                    if (low(k).rfind("attach", 0) == 0) mark = t;
            if (what == kDraw0) run(mark - 0.04f);
            else if (what == kDraw1) run(mark + 0.06f);
            else run(4);
            if (what >= kOut) w.playClip(*c, kClipIdle, true, 1, 0.2f), run(0.5f);
            if (what == kWalkOut) w.playClip(*c, kClipWalk, true, 1, 0.1f), run(0.6f);
            if (what == kAiming) w.playClip(*c, kClipAttack, false, 1, 0.05f), run(0.25f);
            if (what == kDead) {
                c->state = Combatant::kDead;
                w.playClip(*c, kClipDeath, false, 1, 0.1f);
                run(6);
            }
        }
        const Placement& p = sc.placements[size_t(c->placement)];
        const ActorRig& rig = sc.rigs[size_t(sc.modelRig[size_t(p.model)])];
        std::vector<NifXform> world;
        if (!w.actorPose(&sc, c->placement, world)) rigWorld(rig, 0, world);
        w.notePose(&sc, c->placement, world);
        if (const int hand = rig.skeleton ? rig.skeleton->findNode("Bip01 R Hand") : -1; aiming && hand >= 0 && c->weaponNode >= 0) {
            const NifXform x = w.weaponPlace(*c, world);
            const float* h = world[size_t(hand)].t;
            std::printf("  %d: mano %.1f %.1f %.1f, arma %.1f %.1f %.1f, cañón %.2f %.2f %.2f\n", i, h[0], h[1], h[2], x.t[0], x.t[1],
                        x.t[2], x.r[1], x.r[4], x.r[7]);
        }
        Placement q = p;
        q.model = int(out.models.size());
        out.models.push_back(baked(sc.models[size_t(p.model)], world));
        out.modelKeys.push_back("pose" + std::to_string(i));
        out.modelRig.push_back(-1);
        out.shapeTexture.push_back(sc.shapeTexture[size_t(p.model)]);
        out.placements[size_t(c->placement)] = q;
    }
    // Las armas, donde las pinta el combate
    std::vector<HeldWeapon> held;
    w.heldWeapons(held);

    for (const HeldWeapon& h : held) {
        std::string key = BsaArchive::normalize(h.model);
        if (key.rfind("meshes\\", 0) != 0) key = "meshes\\" + key;
        NifModel m, keep;
        if (!loadHeldModel(gd, key, m)) { std::fprintf(stderr, "no se lee %s\n", key.c_str()); continue; }
        std::vector<int> keepTex;
        for (NifShape& sh : m.shapes) {
            if (sh.startsHidden || sh.positions.empty()) continue;
            addMapTextures(out.textures, sh);
            std::string t = BsaArchive::normalize(sh.diffuse);
            if (!t.empty() && t.rfind("textures\\", 0) != 0) t = "textures\\" + t;
            keepTex.push_back(t.empty() ? -1 : int(out.textures.size()));
            if (!t.empty()) out.textures.push_back(t);
            keep.shapes.push_back(std::move(sh));
        }
        Placement q = out.placements[0];
        q.hidden = false;
        q.actor = false;
        q.model = int(out.models.size());
        std::memcpy(q.m, h.m, sizeof(q.m));
        std::memcpy(q.center, &h.m[12], sizeof(q.center));
        q.radius = 200;
        out.models.push_back(std::move(keep));
        out.modelKeys.push_back("arma");
        out.modelRig.push_back(-1);
        out.shapeTexture.push_back(keepTex);
        out.placements.push_back(q);
    }
    std::vector<Image> imgs(out.textures.size());
    std::vector<uint8_t> buf;
    std::map<std::string, size_t> done;
    for (size_t i = 0; i < imgs.size(); ++i) {
        auto it = done.find(out.textures[i]);
        if (it != done.end()) { imgs[i] = imgs[it->second]; continue; }
        if (gd.read(out.textures[i], buf)) decodeDds(buf.data(), buf.size(), imgs[i], 512);
        done[out.textures[i]] = i;
    }
    PreviewCamera cam;
    const float dist = 3000, half = (n + 1) * kStep * 0.5f;
    cam.pos[0] = kStep * 0.5f, cam.pos[1] = -dist, cam.pos[2] = 66;
    cam.heading = 0;
    cam.fovDeg = 2 * std::atan(half / dist) * 57.29578f;
    const Combatant* c = w.combatant(refs[0].ref);
    std::printf("%s: %s, tipo %u, %zu armas pintadas\n", who.c_str(), c->hasWeapon ? c->weapon.edid.c_str() : "sin arma", c->weapon.anim, held.size());
    const int W = n * 230;
    return renderPreview(out, imgs, cam, W, int(W * 150 / (2 * half)), argv[4]) ? 0 : 1;
}
