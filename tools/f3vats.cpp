// f3info vats <carpeta Data> <celda> <salida> [filtro] [--arma EDID] [--lejos n]
// V.A.T.S. como el original (world/vats_view.h): pone al jugador delante del primer personaje cuyo EditorID contiene el
// filtro, entra, y maneja los mandos como en las gafas. Comprueba que se llega a todas las partes con el stick, la cola,
// los puntos, deshacer, disparar y salir. Deja <salida>_ojos.png (lo que se ve), <salida>_malla.png y _lienzo.png.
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
    std::string who, weapon = "Weap10mmPistol", err;
    float away = 300;
    for (int i = 5; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--arma" && i + 1 < argc) weapon = argv[++i];
        else if (a == "--lejos" && i + 1 < argc) away = float(std::atof(argv[++i]));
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
    w.setScene(&sc, &cw);
    w.vatsClassic = true;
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
    for (const Combatant& c : w.combatants()) {  // los personajes, posados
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

    // --- Disparar y salir
    const size_t queued = w.vatsShots().size();
    frame([](PlayerCombatInput& p) { p.accept = true; });
    check(w.vatsMode() == 2 && queued > 0, "A dispara la cola");
    int frames = 0;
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
