// f3info vats <carpeta Data> <celda> <salida> [filtro] [--arma EDID] [--lejos n] [--bala 1|2 [--salud n] [--corte arma|pelea|muerte|celda|sitio|menu[+]]] [--viaje 1|2]
// V.A.T.S. como el original (world/vats_view.h): pone al jugador delante del primer personaje cuyo EditorID contiene el
// filtro, entra, y maneja los mandos como en las gafas. Comprueba que se llega a todas las partes con el stick, la cola,
// los puntos, deshacer, disparar y salir. Deja <salida>_ojos.png (lo que se ve), <salida>_malla.png y _lienzo.png.
// --bala: con la cámara que sigue la bala (1, el tiro que mata; 2, todos). Comprueba que no se mueve a tirones, que solo se
// cambia de sitio en negro, que no gira y que no atraviesa nada, y deja <salida>_bala_*.png. --salud: la que le queda al blanco
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "data/bsa.h"
#include "data/dds.h"
#include "data/esm.h"
#include "preview.h"
#include "world/actor.h"
#include "world/cell.h"
#include "world/collision.h"
#include "world/combat.h"
#include "world/text_depth.h"
#include "world/vats_view.h"

using namespace f3;

bool openGameData(const EsmFile& esm, const std::string& dir, GameData& gd, std::string* err);

namespace {
double now() { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
std::string low(std::string s) {
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
}  // namespace

int vatsCommand(int argc, char** argv) {
    if (argc < 5) return 2;
    const std::string dir = argv[2], out = argv[4];
    int travel = 0;
    std::string who, weapon = "Weap10mmPistol", err, cut;
    float away = 300, health = 0;
    bool aiming = false;  // disparar la cola en el modo de apuntar con el arma
    int bullet = 0;
    for (int i = 5; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--apuntar") aiming = true;
        else if (a == "--arma" && i + 1 < argc) weapon = argv[++i];
        else if (a == "--lejos" && i + 1 < argc) away = float(std::atof(argv[++i]));
        else if (a == "--bala" && i + 1 < argc) bullet = std::atoi(argv[++i]);
        else if (a == "--corte" && i + 1 < argc) cut = argv[++i];
        else if (a == "--viaje" && i + 1 < argc) travel = std::atoi(argv[++i]);
        else if (a == "--salud" && i + 1 < argc) health = float(std::atof(argv[++i]));
        else who = low(a);
    }
    EsmFile esm;
    GameData gd;
    CellScene sc;
    if (!esm.load(dir + "/Fallout3.esm", &err) || !openGameData(esm, dir, gd, &err) || !buildCell(esm, gd, argv[3], sc, &err)) {
        std::fprintf(stderr, "error: %s\n", err.c_str());
        return 1;
    }
    for (Placement& p : sc.placements)
        if (p.actor && p.hidden && !who.empty())
            if (const Record* b = esm.byFormId(p.baseId); b && low(esm.editorId(*b)).find(who) != std::string::npos) p.hidden = p.disabled = false;
    CollisionWorld cw;
    cw.build(sc);
    placeActorsOnGround(sc, cw);
    int bad = 0;
    auto check = [&](bool ok, const std::string& what) { std::printf("%s %s\n", ok ? "bien" : "MAL ", what.c_str()); bad += !ok; };

    CombatWorld w(esm, gd);
    std::vector<std::string> sounds;
    w.onSound = [&](uint32_t id, const float*) {
        if (const Record* r = esm.byFormId(id)) if (const std::string e = esm.editorId(*r); e.rfind("UIVATS", 0) == 0) sounds.push_back(e);
    };
    if (bullet) w.bursts().wantImages = true;
    w.setScene(&sc, &cw);
    w.vatsClassic = true;
    w.bulletCamera = bullet;
    const Record* wr = esm.byEditorId(weapon);
    if (!wr) { std::fprintf(stderr, "no está %s\n", weapon.c_str()); return 1; }
    w.equipPlayerWeapon(wr->formId);
    if (const WeaponStats* ws = w.playerWeapon(); ws && ws->ammo) w.addAmmo(ws->ammo, 200);

    // Delante del personaje (o donde se le vea), mirándolo
    PlayerCombatInput in;
    const Combatant* target = nullptr;
    for (const Combatant& c : w.combatants()) {
        if (c.off || target || (!who.empty() && low(c.edid).find(who) == std::string::npos)) continue;
        for (int k = 0; k < 16 && !target; ++k) {
            const float a = -c.yaw + 0.35f + float(k / 2) * (k % 2 ? 0.39f : -0.39f);
            float p[3] = {c.pos[0] + std::sin(a) * away, c.pos[1] + std::cos(a) * away, c.pos[2]}, g;
            if (!cw.groundHeight(p[0], p[1], p[2] + 60, p[2] - 200, g)) continue;
            const float eye[3] = {p[0], p[1], g + 120}, at[3] = {c.pos[0], c.pos[1], c.pos[2] + c.height * 0.5f};
            if (!cw.lineOfSight(eye, at)) continue;
            in.feet[0] = p[0], in.feet[1] = p[1], in.feet[2] = g;
            std::memcpy(in.eye, eye, sizeof eye);
            in.look[0] = at[0] - eye[0], in.look[1] = at[1] - eye[1];
            target = &c;
        }
    }
    if (!target) { std::fprintf(stderr, "no hay a quién apuntar\n"); return 1; }
    const uint32_t first = target->ref;
    auto frame = [&](auto&& change) {  // un fotograma con el mando así y otro soltado
        PlayerCombatInput i = in;
        change(i);
        w.playerInput(i), w.tick(0.014f * w.timeScale());
        w.playerInput(in), w.tick(0.014f * w.timeScale());
    };
    w.playerInput(in), w.tick(0.014f);
    frame([](PlayerCombatInput& i) { i.vats = true; });
    check(w.vatsMode() == 1 && w.timeScale() == 0, "el gatillo izquierdo entra y para el mundo");
    if (w.vatsMode() != 1) return 1;
    // El modo de apuntar con el arma: B quita el último disparo, y sin ninguno sale
    w.vatsClassic = false;
    for (size_t i = 0; i < 12 && !w.vatsCanAdd(); ++i) frame([](PlayerCombatInput& p) { p.stick[1] = 1; });
    frame([](PlayerCombatInput& p) { p.trigger = 1; });
    const size_t one = w.vatsShots().size();
    frame([](PlayerCombatInput& p) { p.back = true; });
    check(one == 1 && w.vatsMode() == 1 && w.vatsShots().empty(), "apuntando con el arma, B quita el último disparo");
    frame([](PlayerCombatInput& p) { p.accept = true; });
    check(w.vatsMode() == 1, "y A sin cola no hace nada");
    frame([](PlayerCombatInput& p) { p.back = true; });
    check(w.vatsMode() == 0, "y B otra vez, sale");
    w.vatsClassic = true;
    sounds.clear();
    frame([](PlayerCombatInput& i) { i.vats = true; });
    if (w.vatsMode() != 1) return 1;
    const auto& ts = w.vatsTargets();
    for (size_t i = 0; i < ts.size() && ts[size_t(w.vatsTargetIndex())].ref != first; ++i) frame([](PlayerCombatInput& p) { p.stick[0] = 1; });
    check(ts[size_t(w.vatsTargetIndex())].ref == first, "el stick derecho llega al blanco");
    if (ts.size() > 1) {
        std::set<int> seen;
        for (size_t i = 0; i < ts.size(); ++i) seen.insert(w.vatsTargetIndex()), frame([](PlayerCombatInput& p) { p.stick[0] = 1; });
        check(seen.size() == ts.size() && ts[size_t(w.vatsTargetIndex())].ref == first, "recorre los " + std::to_string(ts.size()) + " blancos y vuelve");
    }
    const auto& t = ts[size_t(w.vatsTargetIndex())];
    std::printf("%s a %.1f m:", t.name.c_str(), t.dist / 70);
    for (const auto& p : t.parts) std::printf(" %s %d%%,", p.name.c_str(), int(std::lround(p.chance * 100)));
    std::puts("");
    // Desde el tronco, a cuántas partes se llega moviendo el stick en ocho direcciones
    {
        std::set<int> seen{w.vatsPartIndex()};
        std::vector<int> open{w.vatsPartIndex()};
        while (!open.empty()) {
            const int from = open.back();
            open.pop_back();
            for (int k = 0; k < 8; ++k) {
                while (w.vatsPartIndex() != from) w.vatsSelect(0, 1);
                frame([&](PlayerCombatInput& p) { p.leftStick[0] = std::sin(k * 0.785398f), p.leftStick[1] = std::cos(k * 0.785398f); });
                if (seen.insert(w.vatsPartIndex()).second) open.push_back(w.vatsPartIndex());
            }
        }
        check(seen.size() == t.parts.size(), "el stick izquierdo llega a " + std::to_string(seen.size()) + " de " + std::to_string(t.parts.size()) + " partes");
    }
    int head = 0;
    for (size_t k = 0; k < t.parts.size(); ++k) if (t.parts[k].limb == kLimbHead1) head = int(k);
    if (t.parts[size_t(head)].chance <= 0)  // tapada: la que mejor se vea
        for (size_t k = 0; k < t.parts.size(); ++k) if (t.parts[k].chance > t.parts[size_t(head)].chance) head = int(k);
    while (w.vatsPartIndex() != head) w.vatsSelect(0, 1);
    const float before = w.vatsPointsLeft(), cost = w.playerWeapon()->actionCost();
    const int fit = int(before / cost);
    for (int i = 0; i < fit + 2; ++i) frame([](PlayerCombatInput& p) { p.trigger = 1; });
    check(int(w.vatsShots().size()) == fit, "la cola se para al acabarse los puntos: " + std::to_string(w.vatsShots().size()) + " disparos de " + std::to_string(int(cost)));
    check(!w.vatsCanAdd() && !sounds.empty() && sounds.back() == "UIVATSInsufficientAP", "sin puntos, avisa");
    frame([](PlayerCombatInput& p) { p.back = true; });
    check(int(w.vatsShots().size()) == fit - 1 && w.vatsMode() == 1, "B quita el último");

    // --- Lo que se ve
    VatsModel mesh;
    double t0 = now();
    check(mesh.build(w, t, in.eye), "malla del blanco");
    const double tMesh = now() - t0;
    std::printf("malla: %zu vértices, %zu triángulos, %.1f ms; fondo %.2f\n", mesh.verts.size(), mesh.indices.size() / 3, tMesh, mesh.depth);
    VatsView view(gd);
    check(view.load(&err), "menus\\vats_menu.xml " + err);
    VatsScreen screen = VatsScreen::of(w, mesh);
    std::vector<uint8_t> px;
    view.render(screen, GameOptions::color(0), px);  // la primera lee letras y dibujos
    t0 = now();
    view.render(screen, GameOptions::color(0), px);
    std::printf("lienzo: %.1f ms\n", now() - t0);
    {
        std::vector<uint8_t> rgb;
        for (size_t i = 0; i < px.size(); i += 4) for (int c = 0; c < 3; ++c) rgb.push_back(uint8_t(px[i + c] * px[i + 3] / 255 + 40 * (255 - px[i + 3]) / 255));
        writePng(out + "_lienzo.png", VatsView::kW, VatsView::kH, rgb);
    }
    // La malla como un modelo más de la celda, sin luz ni textura, y un velo oscuro detrás
    float yaw = std::atan2(-in.look[0], in.look[1]);
    const float ahead = yaw;
    // Como en las gafas: más cerca si hay una pared o alguien donde iría (TextDepth)
    TextDepth depth;
    depth.begin(in.eye);
    depth.ray = [&](const float from[3], const float dir[3], float maxDist) {
        CollisionWorld::RayHit hit;
        return cw.raycast(from, dir, maxDist, hit) ? hit.t : -1.0f;
    };
    const float turn = vatsSide(depth.ray, in.eye, yaw, GameOptions().vatsMetres(), 1);
    yaw += turn;
    for (const Combatant& c : w.combatants()) {
        CombatWorld::VatsBody b;
        if (!c.off && c.placement >= 0 && w.vatsBody(c.ref, b)) depth.addActor(sc, sc.placements[size_t(c.placement)], b.world);
    }
    const float zero[3] = {0, 0, 0}, k = 1 / 70.0f;  // la sala, con la cabeza en el origen
    const float toStage[16] = {k, 0, 0, 0, 0, 0, -k, 0, 0, k, 0, 0, -in.eye[0] * k, -in.eye[2] * k, in.eye[1] * k, 1};
    depth.view(zero, toStage);
    const float own = GameOptions().vatsMetres(), far = own * (1 + mesh.depth), side = VatsView::kSpan * far;
    for (int i = 0; i < 30; ++i) depth.update(0.014f, {TextPanel::upright(yaw, side, side, far, -0.05f * far)});
    const float metres = std::min(own, depth.distance() / (1 + mesh.depth));
    std::printf("a %.2f m (lo suyo, %.2f), %.0f grados a la derecha\n", metres, own, -turn * 57.2958f);
    std::vector<Image> imgs(sc.textures.size());
    std::vector<uint8_t> buf;
    for (size_t i = 0; i < sc.textures.size(); ++i) if (gd.read(sc.textures[i], buf)) decodeDds(buf.data(), buf.size(), imgs[i], 256);
    CellScene& view3 = sc;
    std::vector<NifXform> pose;
    auto poseAll = [&] {
    std::vector<const Combatant*> all;
    for (const Combatant& c : w.combatants()) if (c.ref != first) all.push_back(&c);
    all.push_back(w.combatant(first));  // el último: si comparten modelo, manda su postura
    for (const Combatant* cp : all) {  // los personajes, posados
        const Combatant& c = *cp;
        if (c.off || c.placement < 0) continue;
        CombatWorld::VatsBody b;
        if (!w.vatsBody(c.ref, b)) continue;
        NifModel posed = *b.model;
        for (NifShape& sh : posed.shapes) {
            if (!sh.skinned || sh.skin.vBone.size() * 3 != sh.rawPositions.size() * 4) continue;
            std::vector<NifXform> pal;
            skinPalette(sh.skin, b.world, pal);
            for (size_t v = 0; v * 3 < sh.positions.size(); ++v) {
                float o[3] = {0, 0, 0}, q[3];
                for (size_t k = 0; k < 4; ++k) {
                    const size_t bone = sh.skin.vBone[v * 4 + k];
                    if (sh.skin.vWeight[v * 4 + k] <= 0 || bone >= pal.size()) continue;
                    pal[bone].apply(&sh.rawPositions[v * 3], q);
                    for (int r = 0; r < 3; ++r) o[r] += sh.skin.vWeight[v * 4 + k] * q[r];
                }
                std::memcpy(&sh.positions[v * 3], o, sizeof o);
            }
        }
        const Placement at = sc.placements[size_t(c.placement)];
        sc.models[size_t(at.model)] = std::move(posed);
    }
    };
    poseAll();
    const float* rgb = GameOptions::color(0);
    NifModel ghost;
    NifShape veil;
    veil.unlit = veil.alphaBlend = veil.doubleSided = true;
    const float half = VatsView::kSpan / 2;
    const std::vector<float> dark = vatsVeil(mesh.depth);
    for (size_t i = 0; i < dark.size(); i += 4) {
        veil.indices.push_back(uint16_t(i / 4));
        veil.positions.insert(veil.positions.end(), {dark[i], dark[i + 1], dark[i + 2]});
        for (int c : {0, 0, 0, int(dark[i + 3] * 255)}) veil.colors.push_back(uint8_t(c));
    }
    for (size_t from = 0; from < mesh.indices.size(); from += 60000) {  // los modelos usan índices de 16 bits
        NifShape s;
        s.unlit = true;
        for (size_t i = from; i < std::min(mesh.indices.size(), from + 60000); ++i) {
            const VatsVertex& v = mesh.verts[mesh.indices[i]];
            s.indices.push_back(uint16_t(i - from));
            s.positions.insert(s.positions.end(), v.p, v.p + 3), s.normals.insert(s.normals.end(), v.n, v.n + 3);
            const float l = vatsLight(v.n, int(v.limb) == t.parts[size_t(w.vatsPartIndex())].limb, 0.5f);
            for (int c = 0; c < 3; ++c) s.colors.push_back(uint8_t(std::min(255.0f, 255 * l * std::pow(rgb[c] / 255, 2.2f))));
            s.colors.push_back(255);
        }
        ghost.shapes.push_back(std::move(s));
    }
    ghost.shapes.push_back(veil);
    Placement ph;
    ph.model = int(view3.models.size());
    vatsPlace(in.eye, yaw, metres, 1, ph.m);
    view3.models.push_back(ghost), view3.modelRig.push_back(-1), view3.modelKeys.push_back("vats");
    if (view3.shapeTexture.size() < view3.models.size()) view3.shapeTexture.resize(view3.models.size());
    view3.shapeTexture.back().assign(ghost.shapes.size(), -1);
    std::memcpy(ph.center, &ph.m[12], sizeof ph.center);
    ph.radius = 100;
    view3.placements.push_back(ph);
    PreviewQuad q;
    for (int i = 0; i < 3; ++i) q.center[i] = ph.m[12 + i], q.right[i] = ph.m[i] * half, q.up[i] = ph.m[4 + i] * half;
    q.w = VatsView::kW, q.h = VatsView::kH, q.rgba = &px;
    const std::vector<PreviewQuad> quads{q};
    setPreviewQuads(&quads);
    PreviewCamera cam;
    std::memcpy(cam.pos, in.eye, sizeof cam.pos);
    cam.heading = -ahead, cam.exposure = 1.6f;
    cam.fovDeg = 96;  // más o menos lo que ve un ojo en las Quest 3
    renderPreview(view3, imgs, cam, 1400, 1300, out + "_ojos.png");
    cam.heading = -yaw, cam.pitch = -0.05f, cam.fovDeg = 44;
    renderPreview(view3, imgs, cam, 1000, 1000, out + "_malla.png");
    setPreviewQuads(nullptr);
    view3.placements.pop_back();

    // --- Eligiendo (1) o disparando (2), viaje o partida cargada de un sitio del exterior a otro: las celdas se cambian sueltas
    if (travel) {
        if (travel == 2) {
            frame([](PlayerCombatInput& p) { p.trigger = 1; });
            frame([](PlayerCombatInput& p) { p.accept = true; });
        }
        check(w.vatsMode() == travel, "V.A.T.S. en marcha al irse");
        w.removeArea(&sc);
        w.playerArrived();
        for (int i = 0; i < 10; ++i) frame([](PlayerCombatInput&) {});
        std::printf("tras llegar: modo %d, el mundo a %.2f, %zu tiros en la cola\n", w.vatsMode(), w.timeScale(), w.vatsShots().size());
        check(w.vatsMode() == 0 && w.timeScale() == 1 && w.vatsShots().empty(), "al llegar el mundo corre");
        w.addArea(&sc, &cw);  // y donde haya alguien se puede volver a entrar
        frame([](PlayerCombatInput& p) { p.vats = true; });
        check(w.vatsMode() == 1, "V.A.T.S. otra vez");
        std::printf("%s\n", bad ? "hay fallos" : "todo bien");
        return bad ? 1 : 0;
    }

    // --- Disparar y salir
    if (w.vatsShots().empty()) frame([](PlayerCombatInput& p) { p.trigger = 1; });
    const size_t queued = w.vatsShots().size();
    w.vatsClassic = !aiming;
    frame([](PlayerCombatInput& p) { p.accept = true; });
    w.vatsClassic = true;
    check(w.vatsMode() == 2 && queued > 0, "A dispara la cola");
    int frames = 0;
    if (bullet && !cut.empty()) {
        // Algo la interrumpe a mitad (arma, pelea, muerte, celda, sitio, menu): la vista vuelve al jugador y sin velo
        constexpr float kStep = 1 / 72.0f;
        const bool watch = cut.back() == '+';  // con +, cuando ya ha dado
        if (watch) cut.pop_back();
        w.onPlayerDeath = [] {};
        bool hits = false;  // la que va volando, acierta
        w.log = [&](const std::string& s) { if (s.find("acierta en") != s.npos) hits = true; else if (s.find("falla ") != s.npos) hits = false; };
        int n = 0;
        auto step = [&] { w.tick(kStep * w.timeScale()), w.playerInput(in), w.bulletTick(kStep); };
        while (++n < 5000 && !(w.bulletFlying() && w.bulletView().fade == 0)) step();
        if (watch) while (++n < 5000 && w.bulletFlying()) step();
        check(w.bulletView().on, "cámara en marcha");
        const float hp = w.combatant(first)->health;
        if (cut == "arma") w.unequipPlayerWeapon();
        else if (cut == "pelea") in.fight = false;
        else if (cut == "muerte") w.playerDies();
        else if (cut == "celda") w.setScene(nullptr, nullptr);
        else if (cut == "sitio") w.bulletStop(false);
        if (cut == "menu") {
            const float at = w.bulletView().pos[1];
            for (int i = 0; i < 100; ++i) w.tick(0), w.playerInput(in), w.bulletTick(0);
            check(w.bulletView().on && w.bulletView().pos[1] == at, "con un menú, la bala espera");
        } else {
            step();
            // Sin el arma (se rompe con ese tiro) se acaba de ver caer al blanco: el mundo ya corre
            check(!w.bulletView().on || (cut == "arma" && watch), "la vista, en el jugador en el mismo fotograma");
        }
        for (n = 0; n < 72 * 20 && (w.vatsMode() || w.bulletView().fade > 0); ++n) {
            step();
            if (cut == "muerte" && w.bulletView().on) { check(false, "muerto no se sigue ninguna"); break; }
        }
        for (int i = 0; i < 72; ++i) step();  // lo que le quede a un misil
        if ((cut == "arma" || cut == "pelea") && !watch && hits) check(w.combatant(first)->health < hp, "la bala disparada da igual");
        check(!w.bulletView().on && w.bulletView().fade == 0 && w.vatsMode() == 0 && w.timeScale() == 1, "acaba en el jugador, sin velo y a su velocidad");
        std::printf("%s\n", bad ? "hay fallos" : "todo bien");
        return bad ? 1 : 0;
    }
    if (bullet) {
        // Como en las gafas: 72 fotogramas por segundo, con la cabeza moviéndose un poco
        constexpr float kStep = 1 / 72.0f;
        if (health > 0) w.combatant(first)->health = health;
        CombatWorld::BulletView was;
        float room = 0, lastStep = 0, odd = 0, worstStep = 0, inFlight = 0, black = 0, headYaw = 0.4f, nearest = 1e9f;
        float head0[3] = {0, 1.6f, 0}, still[3];
        int followed = 0, cuts = 0, badCuts = 0, walls = 0, turned = 0, moved = 0, shot = 0;
        bool flying = false;
        float dirZ = 0;
        auto picture = [&](const std::string& name) {
            poseAll();
            const CombatWorld::BulletView& b = w.bulletView();
            PreviewCamera eye;
            std::memcpy(eye.pos, b.on ? b.pos : in.eye, sizeof eye.pos);
            eye.heading = b.on ? std::atan2(b.dir[0], b.dir[1]) : std::atan2(in.look[0], in.look[1]);
            eye.exposure = 1.6f, eye.fovDeg = 96;
            FxFrame frame;
            FxView v;
            std::memcpy(v.eye, eye.pos, sizeof v.eye);
            v.fwd[0] = std::sin(eye.heading), v.fwd[1] = std::cos(eye.heading), v.fwd[2] = 0;
            v.dt = 0;
            frame.begin(v);
            w.bursts().update(v, frame, [&](int i) { return uint32_t(imgs.size() + size_t(i) + 1); });
            frame.finish();
            PreviewFx fx;
            fx.frame = &frame, fx.burst = &w.bursts().scene, fx.burstFx = &w.bursts().fx(), fx.burstImages = &w.bursts().images;
            setPreviewFx(&fx);
            renderPreview(sc, imgs, eye, 1100, 1000, out + "_bala_" + name + ".png");
            setPreviewFx(nullptr);
        };
        int n = 0, seen = 0;
        for (; (w.vatsMode() == 2 || w.bulletView().fade > 0) && frames < 72 * 120; ++frames) {
            w.tick(kStep * w.timeScale());  // en las gafas, el mundo va antes que los mandos
            w.playerInput(in);
            w.bulletTick(kStep);
            const CombatWorld::BulletView& b = w.bulletView();
            black += b.fade >= 1 ? kStep : 0;
            if (b.on != was.on || (b.on && b.shot != was.shot)) ++cuts, badCuts += b.fade < 0.9f;
            const float head[3] = {head0[0] + 0.05f * std::sin(frames * 0.05f), head0[1], head0[2] + 0.03f * std::cos(frames * 0.04f)};
            float floor[3], yaw = 0;
            if (b.on) {
                CombatWorld::bulletRoom(b, head0, headYaw, floor, yaw);
                // El ojo, como stageToWorld: donde la cámara, más lo que se haya movido la cabeza
                const float c = std::cos(yaw), s = std::sin(yaw), x = head[0] * 70, y = -head[2] * 70;
                const float eye[3] = {floor[0] + c * x - s * y, floor[1] + s * x + c * y, floor[2] + head[1] * 70};
                moved += std::fabs(std::hypot(eye[0] - b.pos[0], eye[1] - b.pos[1]) - 70 * std::hypot(head[0] - head0[0], head[2] - head0[2])) > 0.05f ||
                         std::fabs(eye[2] - b.pos[2]) > 0.05f;
                const float look = yaw + headYaw, flat = std::hypot(b.dir[0], b.dir[1]);
                turned += (-std::sin(look) * b.dir[0] + std::cos(look) * b.dir[1]) / flat < 0.9999f;
                const Combatant* c0 = w.combatant(first);
                if (b.shot != was.shot || !was.on) {
                    ++followed, lastStep = odd = 0, room = yaw, shot = n = 0, dirZ = b.dir[2];
                    std::memcpy(still, c0->pos, sizeof still);
                } else {
                    turned += std::fabs(yaw - room) > 1e-5f;
                    const float d[3] = {b.pos[0] - was.pos[0], b.pos[1] - was.pos[1], b.pos[2] - was.pos[2]};
                    const float l = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
                    if (w.bulletFlying()) {
                        inFlight += kStep;
                        if (l < 1e-4f) continue;  // ya parada, y la bala a punto de dar
                        // El último paso, al pararse, puede quedarse corto: solo cuenta si después viene otro
                        worstStep = std::max(worstStep, odd);
                        odd = lastStep > 0 ? std::fabs(l - lastStep) : 0;
                        lastStep = l;
                        moved += w.timeScale() != 0 || std::memcmp(still, c0->pos, sizeof still) != 0;
                        CollisionWorld::RayHit h;
                        const float dir[3] = {d[0] / std::max(l, 1e-3f), d[1] / std::max(l, 1e-3f), d[2] / std::max(l, 1e-3f)};
                        walls += l > 1e-3f && cw.raycast(was.pos, dir, l + 5, h);
                        nearest = std::min(nearest, std::hypot(b.pos[0] - c0->pos[0], b.pos[1] - c0->pos[1]));
                    }
                }
                ++n;
                if (followed == 1 && w.bulletFlying() && (n == 20 || n == 45)) picture(n == 20 ? "1_sale" : "2_vuela");
                if (followed == 1 && flying && !w.bulletFlying()) seen = frames;
                if (seen && frames == seen + 5) picture("3_da");
                if (seen && frames == seen + 170) picture("4_cae");
            } else {
                lastStep = 0;
            }
            flying = w.bulletFlying();
            was = b;
        }
        const bool dead = w.combatant(first)->state == Combatant::kDead;
        std::printf("cámara de la bala: %d seguidas, %.1f s volando, %.1f s en negro, %.1f s en total; ángulo del tiro %.0f grados, a %.1f m del blanco%s\n",
                    followed, inFlight, black, frames * kStep, std::asin(dirZ) * 57.3f, nearest / 70, dead ? ", muerto" : "");
        const ProjectileStats& ps = w.playerWeapon()->projectile;
        check(ps.type == 4 || ps.type == 8 || (bullet == 1 && !dead && !ps.explosionId) ? followed == 0 : followed > 0, "sigue las que tiene que seguir");
        check(bullet == 2 || followed <= 1 || w.playerWeapon()->projectile.explosionId, "solo la que mata");
        check(worstStep < 0.01f, "velocidad constante");
        check(cuts % 2 == 0 || followed > 1, "va y vuelve"), check(badCuts == 0, "cambia de sitio solo en negro (" + std::to_string(cuts) + " veces)");
        check(turned == 0, "no gira y mira hacia el tiro");
        check(moved == 0, "la cabeza va libre, a su altura, y el mundo espera a la bala");
        check(walls == 0, "no atraviesa paredes");
        check(!w.bulletView().on && w.bulletView().fade == 0, "al acabar, otra vez en el sitio del jugador y sin velo");
        picture("5_vuelta");
    }
    for (; w.vatsMode() == 2 && frames < 72 * 60; ++frames) w.playerInput(in), w.tick(0.014f * w.timeScale());
    check(w.vatsMode() == 0 && w.vatsShots().empty() && sounds.back() == "UIVATSExit", "acaba y sale solo");
    check(w.actionPoints() < before, "ha gastado puntos: quedan " + std::to_string(int(w.actionPoints())) + " de " + std::to_string(int(before)));
    for (int i = 0; i < 72 * 40 && w.actionPoints() < w.maxActionPoints(); ++i) w.playerInput(in), w.tick(0.014f);
    if (w.combatant(first)->state != Combatant::kDead) {
        frame([](PlayerCombatInput& p) { p.vats = true; });
        if (w.vatsMode() == 1) {
            frame([](PlayerCombatInput& p) { p.back = true; });
            check(w.vatsMode() == 0, "B sin cola sale");
        }
    }
    std::printf("sonidos:");
    for (const std::string& s : std::set<std::string>(sounds.begin(), sounds.end())) std::printf(" %s", s.c_str());
    std::printf("\n%d fallos\n", bad);
    return bad ? 1 : 0;
}
