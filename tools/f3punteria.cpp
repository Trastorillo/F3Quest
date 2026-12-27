// f3info punteria <Data> armas                  hacia dónde apunta cada arma con cañón, antes (34° fijos y el tiro con el gesto del
//                                               retroceso) y ahora, con varias posturas, y si el eje del cañón es el de su malla
// f3info punteria <Data> tiros <celda> [NPC]    el punto rojo y dónde da el tiro de verdad: paredes, cuerpos, cabeza, ayuda de
//                                               apuntado, dispersión, lo que tapa al punto y lo que cuesta
// f3info punteria <Data> fuera <mundo> <x> <y>  lo mismo en el exterior, contra el terreno y los objetos
// f3info punteria <Data> foto <salida> [EDID]... cada arma desde los ojos y de lado, antes y ahora: en verde, la dirección del
//                                               mando; en rojo, la del tiro
// f3info punteria <Data> balas <salida> [EDID]... las balas junto al arma, desde los ojos, con varias posturas (world/ammo_label.h)
// f3info punteria <Data> cerca                  las texturas de primera persona de todas las armas: existen y son mejores
// f3info punteria <Data> punto <celda> <salida> [NPC]  el punto rojo en la celda, visto con los dos ojos
#include <algorithm>
#include <array>
#include <functional>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <random>
#include <set>
#include <string>
#include <vector>

#include "data/bsa.h"
#include "data/dds.h"
#include "data/esm.h"
#include "data/game_files.h"
#include "preview.h"
#include "world/actor.h"
#include "world/aim_dot.h"
#include "world/ammo_label.h"
#include "world/cell.h"
#include "world/collision.h"
#include "world/combat.h"
#include "world/exterior.h"
#include "world/player_body.h"
#include "world/weapon.h"

using namespace f3;

namespace {
using Clock = std::chrono::steady_clock;
constexpr float kDeg = 57.29578f;
const float kOld[3] = {0, -0.564642f, -0.825336f};  // 0,6 rad: como iba antes
int gBad = 0;
void check(bool ok, const std::string& what) { std::printf("%s %s\n", ok ? "bien" : "MAL ", what.c_str()); gBad += !ok; }

struct M3 { float m[9]; };
M3 mul(const M3& a, const M3& b) {
    M3 o{};
    for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) for (int k = 0; k < 3; ++k) o.m[i * 3 + j] += a.m[i * 3 + k] * b.m[k * 3 + j];
    return o;
}
M3 axis(int k, float deg) {
    const float c = std::cos(deg / kDeg), s = std::sin(deg / kDeg);
    if (k == 0) return {{1, 0, 0, 0, c, -s, 0, s, c}};
    if (k == 1) return {{c, 0, s, 0, 1, 0, -s, 0, c}};
    return {{c, -s, 0, s, c, 0, 0, 0, 1}};
}
void turn(const M3& a, const float v[3], float o[3]) { for (int i = 0; i < 3; ++i) o[i] = a.m[i * 3] * v[0] + a.m[i * 3 + 1] * v[1] + a.m[i * 3 + 2] * v[2]; }
float dot(const float* a, const float* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
void unit(float* v) { const float l = std::sqrt(dot(v, v)); for (int k = 0; k < 3; ++k) v[k] /= l > 0 ? l : 1; }
float angle(const float* a, const float* b) {
    const float c[3] = {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
    return std::atan2(std::sqrt(dot(c, c)), dot(a, b)) * kDeg;
}
float gap(const float* a, const float* b) { const float d[3] = {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; return std::sqrt(dot(d, d)); }

bool openAll(const std::string& dir, EsmFile& esm, GameData& gd) {
    std::string err;
    if (!loadGame(esm, dir, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return false; }
    for (const std::string& pl : esm.plugins())
        for (const std::string& n : pluginArchives(pl)) {
            auto a = std::make_unique<BsaArchive>();
            if (a->open(dir + "/" + n, &err)) gd.addArchive(std::move(a));
        }
    return true;
}

// El agarre que hace que el mando (su dirección de puntería) mire hacia 'heading' (sentido horario desde +Y) y 'pitch', con la
// muñeca ladeada 'roll'. En el mundo Z es arriba; en el agarre, Y
M3 gripFor(const float aim[3], float heading, float pitch, float roll) {
    const M3 stage{{1, 0, 0, 0, 0, -1, 0, 1, 0}};  // agarre recto -> mundo: -Z va a +Y, Y a Z
    const float down = std::atan2(-aim[1], -aim[2]) * kDeg, left = std::asin(-aim[0]) * kDeg;
    // Primero se deshace el ángulo de puntería: así -Z queda donde apuntaba aim
    const M3 undo = mul(axis(1, -left), axis(0, down));
    return mul(axis(2, -heading), mul(axis(0, pitch), mul(axis(1, roll), mul(stage, undo))));
}

struct Posture { const char* name; float pos[3]; float heading, pitch, roll; };
const Posture kPostures[] = {{"recto", {8, 38, 98}, 0, 0, 0},      {"arriba 40", {8, 34, 105}, 0, 40, 0},
                             {"abajo 45", {10, 32, 85}, 0, -45, 0}, {"ladeada 35", {6, 34, 95}, -20, 5, 35},
                             {"a un lado 60", {25, 25, 95}, 60, 0, 0}, {"no llega el brazo", {12, 75, 110}, 0, 5, 0},
                             {"cadera", {18, 15, 65}, 10, 10, -20}};

struct Aimed { float mando[3], visto[3], tiro[3], boca[3], bocaVista[3]; NifXform weapon; std::vector<NifXform> world; };
// aim: hacia dónde apunta el mando de verdad. before: como iba antes de medirlo
Aimed pose(const PlayerBody& b, const float aim[3], const Posture& p, float kick, bool before, bool pointing = false) {
    Aimed a;
    BodyPoseInput in;
    in.eye[0] = in.eye[1] = 0, in.eye[2] = 120, in.headYaw = 0, in.feetZ = 0;
    const M3 g = gripFor(aim, p.heading, p.pitch, p.roll);
    for (int h = 0; h < 2; ++h) in.hand[h] = true;
    const float left[3] = {-14, 30, 75};
    const M3 fist{{1, 0, 0, 0, 0, -1, 0, 1, 0}};
    std::memcpy(in.handPos[0], left, sizeof(left)), std::memcpy(in.handRot[0], fist.m, sizeof(fist.m));
    std::memcpy(in.handPos[1], p.pos, sizeof(p.pos)), std::memcpy(in.handRot[1], g.m, sizeof(g.m));
    std::memcpy(in.aim, before ? kOld : aim, sizeof(in.aim));
    in.weaponDrawn = b.hasWeapon();
    in.weaponKick = kick;
    if (pointing) in.grip[1] = in.thumb[1] = 1, in.index[1] = 0;
    else if (!in.weaponDrawn) in.grip[0] = in.grip[1] = 0.15f, in.index[1] = 0.35f, in.thumb[1] = 1;
    BodyPoseState st;
    posePlayerBody(b, st, in, 0, a.world);
    turn(g, aim, a.mando);
    if (!b.hasWeapon()) {  // mano vacía: del nudillo del índice a su última falange
        const float *k0 = a.world[size_t(b.fingers[1][0][0])].t, *k1 = a.world[size_t(b.fingers[1][0][2])].t;
        for (int k = 0; k < 3; ++k) a.tiro[k] = a.visto[k] = k1[k] - k0[k], a.boca[k] = a.bocaVista[k] = k1[k];
        unit(a.tiro), unit(a.visto);
        return a;
    }
    float x[3], y[3];
    a.weapon = a.world[size_t(b.weaponBone)];
    weaponPoints(b, a.weapon, a.bocaVista, a.visto, x, y);
    weaponPoints(b, before ? a.weapon : st.weaponStill, a.boca, a.tiro, x, y);
    return a;
}

// Ángulo entre el eje del cañón y el de los vértices que rodean la boca (-1: hay muy pocos)
float meshAxis(const PlayerBody& b) {
    const float *m = b.muzzle, *ax = b.barrel;
    const float reach = std::fabs(dot(m, ax));
    std::vector<std::array<float, 3>> near;
    for (const NifShape& s : b.weapon.shapes)
        for (size_t i = 0; i + 2 < s.positions.size(); i += 3) {
            const float d[3] = {s.positions[i] - m[0], s.positions[i + 1] - m[1], s.positions[i + 2] - m[2]};
            const float t = dot(d, ax);
            float r2 = dot(d, d) - t * t;
            if (t > 3 || t < -reach * 0.7f || r2 > 9) continue;
            near.push_back({d[0], d[1], d[2]});
        }
    if (near.size() < 12) return -1;
    // Centro de cada extremo: la caja de lo que hay en el tercio de delante y en el de atrás
    float lo = 1e9f, hi = -1e9f;
    for (const auto& p : near) { const float t = dot(p.data(), ax); lo = std::min(lo, t), hi = std::max(hi, t); }
    if (hi - lo < 4) return -1;
    float c[2][3], n[2][3];
    for (int e = 0; e < 2; ++e) for (int k = 0; k < 3; ++k) c[e][k] = 1e9f, n[e][k] = -1e9f;
    for (const auto& p : near) {
        const float t = (dot(p.data(), ax) - lo) / (hi - lo);
        const int e = t > 0.67f ? 1 : t < 0.33f ? 0 : -1;
        if (e < 0) continue;
        for (int k = 0; k < 3; ++k) c[e][k] = std::min(c[e][k], p[size_t(k)]), n[e][k] = std::max(n[e][k], p[size_t(k)]);
    }
    if (c[0][0] > 1e8f || c[1][0] > 1e8f) return -1;
    float d[3];
    for (int k = 0; k < 3; ++k) d[k] = (c[1][k] + n[1][k] - c[0][k] - n[0][k]) / 2;
    return angle(d, ax);
}

int guns(const std::string& dir) {
    EsmFile esm;
    GameData gd;
    if (!openAll(dir, esm, gd)) return 1;
    std::string err;
    PlayerBody b;
    if (!buildPlayerBody(esm, gd, b, &err)) { std::fprintf(stderr, "%s\n", err.c_str()); return 1; }
    HandAim h;
    const HandAim factory;
    {
        // La medida: lo imposible no entra, el temblor no se nota y otro mando sí
        const float back[3] = {0, 0, 1}, nan[3] = {NAN, 0, -1}, none[3] = {0, 0, 0}, good[3] = {-0.1f, -0.6f, -0.79f};
        check(!h.update(back) && !h.update(nan) && !h.update(none) && !h.measured, "medida: lo que no puede ser no entra");
        check(h.update(good) && h.measured, "medida: la primera buena entra");
        const float was[3] = {h.dir[0], h.dir[1], h.dir[2]};
        std::mt19937 r(1);
        bool still = true;
        for (int i = 0; i < 500; ++i) {
            float j[3];
            for (int k = 0; k < 3; ++k) j[k] = good[k] + (float(r() % 1000) / 1000 - 0.5f) * 0.012f;
            still = still && !h.update(j) && !std::memcmp(was, h.dir, sizeof(was));
        }
        check(still, "medida: con temblor no se mueve nada");
        int n = 0;
        while (n < 100 && !h.update(factory.dir)) ++n;
        check(n == 29, "medida: otro mando, a los 30 fotogramas");
    }
    std::printf("mando de prueba: %.1f grados hacia abajo y %.1f a la izquierda\n", factory.downDeg(), factory.leftDeg());
    // Peor caso de todas las posturas; con retroceso a tope el tiro de antes iba con el gesto
    std::printf("%-30s %-6s %6s | %-31s | %s\n", "", "", "", "ANTES", "AHORA");
    std::printf("%-30s %-6s %6s | %7s %7s %7s %7s | %7s %7s %7s %7s\n", "arma", "cañón", "malla", "arma", "cm10m", "retroc", "cm10m", "arma", "cm10m", "retroc", "cm10m");
    std::set<std::string> seen;
    int n = 0, odd = 0;
    float worst = 0, worstKick = 0, worstFlash = 0, turned = 0;
    // Las corrientes, por su nombre; luego, una de cada modelo que quede
    std::vector<uint32_t> list;
    for (const char* e : {"Weap10mmPistol", "WeapUniqueLawDog32CalPistol", "Weap44MagnumScoped", "WeapBBGun", "WeapHuntingRifle", "FollowersJerichoChineseAssaultRifle", "WeapAssaultRifle",
                          "WeapShotgunCombat", "WeapSniperRifle", "WeapLaserPistol", "WeapLaserRifle", "WeapPlasmaPistol", "WeapPlasmaRifle", "WeapMinigun",
                          "WeapGatlingLaser", "WeapFlamer", "WeapMissileLauncher", "WeapFatman"}) {
        if (const Record* r = esm.byEditorId(e)) list.push_back(r->formId);
        else std::printf("no hay %s\n", e);
    }
    for (const Record& r : esm.records()) if (r.type == fourcc("WEAP")) list.push_back(r.formId);
    for (const uint32_t id : list) {
        WeaponStats w;
        if (!readWeapon(esm, id, w) || w.anim < kAnimPistolBallistic || w.anim > kAnimLauncher || w.model.empty()) continue;
        if (!seen.insert(w.model).second) continue;
        if (!loadPlayerWeapon(esm, gd, w.edid, b, &err)) { std::printf("%-30s no se puede: %s\n", w.edid.c_str(), err.c_str()); continue; }
        ++n;
        float v[2][2] = {}, cm[2][2] = {};
        for (const Posture& p : kPostures)
            for (int now = 0; now < 2; ++now)
                for (int k = 0; k < 2; ++k) {
                    const Aimed a = pose(b, factory.dir, p, float(k), !now);
                    const float off = angle(a.mando, k ? a.tiro : a.visto);
                    v[now][k] = std::max(v[now][k], off);
                    cm[now][k] = std::max(cm[now][k], 1000 * std::tan(off / kDeg));
                    if (now && !k) worst = std::max(worst, std::max(off, angle(a.visto, a.tiro))), worstFlash = std::max(worstFlash, gap(a.boca, a.bocaVista));
                    if (now && k) {
                        const Aimed rest = pose(b, factory.dir, p, 0, false);
                        worstKick = std::max(worstKick, std::max(angle(rest.tiro, a.tiro), gap(rest.boca, a.boca)));
                    }
                    if (now && !k) {  // el arriba del arma, en el plano vertical del agarre
                        const M3 g = gripFor(factory.dir, p.heading, p.pitch, p.roll);
                        const float side[3] = {g.m[0], g.m[3], g.m[6]};
                        float up[3];
                        const float m[3] = {b.muzzle[0] - b.barrel[0] * dot(b.muzzle, b.barrel), b.muzzle[1] - b.barrel[1] * dot(b.muzzle, b.barrel), b.muzzle[2] - b.barrel[2] * dot(b.muzzle, b.barrel)};
                        float top[3] = {0, 0, 0};
                        int big = 0;
                        for (int q = 1; q < 3; ++q) if (std::fabs(m[q]) > std::fabs(m[big])) big = q;
                        if (std::fabs(m[big]) > 0.5f) {
                            top[big] = m[big] > 0 ? 1.0f : -1.0f;
                            a.weapon.applyDir(top, up);
                            unit(up);
                            turned = std::max(turned, std::fabs(std::asin(std::clamp(dot(up, side), -1.0f, 1.0f))) * kDeg);
                        }
                    }
                }
        // La malla: el nodo de la boca trae sus ejes, y el tubo, el suyo
        const int pn = b.weapon.findNode("ProjectileNode");
        const float mesh = meshAxis(b);
        float node = 90;
        if (pn >= 0)
            for (int c = 0; c < 3; ++c) {
                const NifXform& x = b.weapon.nodes[size_t(pn)].world;
                const float e[3] = {x.r[c], x.r[3 + c], x.r[6 + c]};
                const float a = angle(e, b.barrel);
                node = std::min(node, std::min(a, 180 - a));
            }
        const bool strange = pn < 0 || node > 2 || mesh > 3;
        odd += strange;
        char tube[16] = "-";
        if (mesh >= 0) std::snprintf(tube, sizeof tube, "%.1f", double(mesh));
        std::printf("%-30s %-6s %6s | %7.1f %7.0f %7.1f %7.0f | %7.2f %7.1f %7.2f %7.1f%s\n", w.edid.c_str(),
                    pn < 0 ? "sin" : std::fabs(b.barrel[0]) > 0.5f ? "X" : std::fabs(b.barrel[1]) > 0.5f ? "Y" : "Z", tube, v[0][0], cm[0][0], v[0][1], cm[0][1],
                    v[1][0], cm[1][0], v[1][1], cm[1][1], strange ? (pn < 0 ? "  sin ProjectileNode" : ("  mirar: nodo a " + std::to_string(node)).c_str()) : "");
    }
    std::printf("%d modelos, %d para mirar\n", n, odd);
    check(worst < 0.05f, "el cañón va a donde apunta el mando y el tiro por el cañón (peor " + std::to_string(worst) + " grados)");
    check(worstKick < 0.05f, "con el retroceso a tope sale del mismo sitio y hacia el mismo lado (peor " + std::to_string(worstKick) + ")");
    check(worstFlash < 0.01f, "sin gesto, la boca del tiro es la que se ve (peor " + std::to_string(worstFlash) + " unidades)");
    check(turned < 0.1f, "el arma no se alabea respecto al mando (peor " + std::to_string(turned) + " grados)");
    return gBad ? 1 : 0;
}

// ---------------------------------------------------------------- texturas de cerca
int closeUp(const char* dir) {
    EsmFile esm;
    GameData gd;
    if (!openAll(dir, esm, gd)) return 1;
    nifRelief = true;
    int weapons = 0, same = 0, bad = 0, noModel = 0;
    std::map<int, int> before, after;
    std::vector<uint8_t> buf;
    const auto side = [&](const std::string& path) {
        std::string k = BsaArchive::normalize(path);
        if (k.rfind("textures\\", 0) != 0) k = "textures\\" + k;
        Image im;
        return gd.read(k, buf) && decodeDds(buf.data(), buf.size(), im, 4096) ? std::max(im.width, im.height) : 0;
    };
    for (const Record& r : esm.records()) {
        if (r.type != fourcc("WEAP")) continue;
        WeaponStats w;
        NifModel m;
        if (!readWeapon(esm, r.formId, w) || w.model.empty()) { ++noModel; continue; }
        std::string key = BsaArchive::normalize(w.model);
        if (key.rfind("meshes\\", 0) != 0) key = "meshes\\" + key;
        if (!loadHeldModel(gd, key, m)) { ++noModel; continue; }
        const NifModel old = m;
        ++weapons;
        if (!closeTextures(esm, gd, r.formId, m)) { ++same; continue; }
        for (size_t i = 0; i < m.shapes.size(); ++i) {
            const NifShape &a = old.shapes[i], &b = m.shapes[i];
            for (const auto& [x, y] : {std::pair(&a.diffuse, &b.diffuse), std::pair(&a.relief, &b.relief), std::pair(&a.mirrorMask, &b.mirrorMask), std::pair(&a.glow, &b.glow)}) {
                if (*x == *y) continue;
                const int from = side(*x), to = side(*y);
                if (x == &a.diffuse) ++before[from], ++after[to];
                if (to < from || !to) ++bad, std::printf("  peor: %s %s: %s %d -> %s %d\n", w.edid.c_str(), b.name.c_str(), x->c_str(), from, y->c_str(), to);
            }
        }
    }
    std::printf("%d armas, %d sin cambio, %d sin modelo\nantes:", weapons, same, noModel);
    for (const auto& [k, n] : before) std::printf(" %d:%d", k, n);
    std::printf("\nahora:");
    for (const auto& [k, n] : after) std::printf(" %d:%d", k, n);
    std::printf("\n%d fallos\n", bad);
    return bad ? 1 : 0;
}

// ---------------------------------------------------------------- tiros
constexpr float kDt = 1.0f / 72;
struct Shooter {
    CombatWorld& w;
    PlayerCombatInput in;
    void aim(const float from[3], const float dir[3]) {
        std::memcpy(in.muzzle, from, sizeof(in.muzzle)), std::memcpy(in.aim, dir, sizeof(in.aim));
        for (int k = 0; k < 3; ++k) in.grip[k] = from[k] - dir[k] * 15, in.tip[k] = from[k];
        in.weaponPose = true;
    }
    void rest(int n) { in.trigger = 0; for (int i = 0; i < n; ++i) w.playerInput(in), w.tick(kDt); }
    // Aprieta el gatillo. wait: fotogramas hasta que llega lo que vuela
    bool fire(bool& dot, CombatWorld::AimDot& d, float end[3], int wait) {
        rest(1);
        in.trigger = 1;
        w.playerInput(in);
        dot = w.playerAimDot(d);
        const int was = w.clip();
        w.tick(kDt);
        const bool shot = w.clip() < was;
        std::memcpy(end, w.lastShot(), 3 * sizeof(float));
        rest(wait);
        if (wait > 1) std::memcpy(end, w.lastShot(), 3 * sizeof(float));
        return shot;
    }
    bool arm(const EsmFile& esm, const char* edid) {
        const Record* r = esm.byEditorId(edid);
        if (!r || !w.equipPlayerWeapon(r->formId)) return false;
        w.addAmmo(w.playerWeapon()->ammo, 100000);
        for (int i = 0; i < 72 * 12 && (w.clip() < w.playerWeapon()->clipSize || w.reloading()); ++i) in.reload = !w.reloading(), rest(1);
        in.reload = false;
        rest(60);
        return true;
    }
    void refill() {
        if (w.clip() > 2) return;
        for (int i = 0; i < 72 * 12 && (w.clip() < w.playerWeapon()->clipSize || w.reloading()); ++i) in.reload = !w.reloading(), rest(1);
        in.reload = false;
    }
};

struct Tally {
    int shots = 0, dots = 0, none = 0;
    float worst = 0;
    std::vector<float> gaps;
    std::string text() {
        std::sort(gaps.begin(), gaps.end());
        char b[200];
        std::snprintf(b, sizeof b, "%d tiros, %d con punto, entre punto e impacto: mediana %.3f, p95 %.3f, peor %.3f unidades", shots, dots,
                      gaps.empty() ? 0.0 : double(gaps[gaps.size() / 2]), gaps.empty() ? 0.0 : double(gaps[gaps.size() * 95 / 100]), double(worst));
        return b;
    }
};

// Al azar alrededor: contra paredes, objetos y terreno
Tally around(Shooter& s, const float at[3], int n, int wait, std::mt19937& rng, float lowest, float highest) {
    Tally t;
    for (int i = 0; i < n; ++i) {
        s.refill();
        s.rest(wait > 1 ? 0 : 90);  // la cadencia del arma
        const float h = float(rng() % 6283) / 1000, p = (lowest + (highest - lowest) * float(rng() % 1000) / 1000) / kDeg;
        const float d[3] = {std::sin(h) * std::cos(p), std::cos(h) * std::cos(p), std::sin(p)};
        float from[3] = {at[0] + d[0] * 25, at[1] + d[1] * 25, at[2] + d[2] * 25};
        s.aim(from, d);
        bool dot;
        CombatWorld::AimDot q;
        float end[3];
        if (!s.fire(dot, q, end, wait)) continue;
        ++t.shots;
        if (!dot) { ++t.none; continue; }
        ++t.dots;
        const float g = gap(q.pos, end);
        t.gaps.push_back(g), t.worst = std::max(t.worst, g);
    }
    return t;
}

double costOf(CombatWorld& w, int n) {
    CombatWorld::AimDot d;
    const auto a = Clock::now();
    for (int i = 0; i < n; ++i) w.playerAimDot(d);
    return std::chrono::duration<double, std::micro>(Clock::now() - a).count() / n;
}

// ¿Se ve el punto? Cuánto de su cuadrado queda delante de lo pintado, desde un ojo que no está en el cañón
void visibility(CombatWorld& w, Shooter& s, const float at[3], std::mt19937& rng, const std::function<bool(const float*, const float*, float)>& blocked) {
    int whole = 0, half = 0, hidden = 0, n = 0;
    const float eye[3] = {at[0] - 8, at[1] - 12, at[2] + 20};
    for (int i = 0; i < 2000; ++i) {
        const float h = float(rng() % 6283) / 1000, p = (float(rng() % 900) / 10 - 50) / kDeg;
        const float d[3] = {std::sin(h) * std::cos(p), std::cos(h) * std::cos(p), std::sin(p)};
        const float from[3] = {at[0] + d[0] * 25, at[1] + d[1] * 25, at[2] + d[2] * 25};
        s.aim(from, d);
        w.playerInput(s.in);
        CombatWorld::AimDot q;
        float c[4][3];
        if (!w.playerAimDot(q) || q.ref || !aimDotQuad(q.pos, eye, c)) continue;
        // Si algo tapa el sitio en el que da, visto desde el ojo, está bien que no se vea
        float to[3] = {q.pos[0] - eye[0], q.pos[1] - eye[1], q.pos[2] - eye[2]};
        const float l = std::sqrt(dot(to, to));
        unit(to);
        if (blocked(eye, to, l * 0.97f)) continue;
        ++n;
        int seen = 0;
        for (int a = 0; a < 7; ++a)
            for (int b = 0; b < 7; ++b) {
                float x[3];
                for (int k = 0; k < 3; ++k) x[k] = c[0][k] + (c[1][k] - c[0][k]) * (0.15f + 0.7f * float(a) / 6) + (c[3][k] - c[0][k]) * (0.15f + 0.7f * float(b) / 6) - eye[k];
                const float r = std::sqrt(dot(x, x));
                unit(x);
                seen += !blocked(eye, x, r);
            }
        if (seen == 49) ++whole; else if (seen >= 20) ++half; else ++hidden;
    }
    std::printf("punto a la vista: %d casos, entero %d, recortado %d, casi tapado %d\n", n, whole, half, hidden);
    check(n > 100 && hidden <= n / 100, "el punto no se hunde en la superficie en la que está");
}

int shots(int argc, char** argv) {
    if (argc < 5) return 2;
    EsmFile esm;
    GameData gd;
    if (!openAll(argv[2], esm, gd)) return 1;
    CellScene sc;
    std::string err;
    if (!buildCell(esm, gd, argv[4], sc, &err)) { std::fprintf(stderr, "%s\n", err.c_str()); return 1; }
    CollisionWorld cw;
    cw.build(sc);
    placeActorsOnGround(sc, cw);
    CombatWorld w(esm, gd);
    w.setScene(&sc, &cw);
    w.steadyShots = true;
    Shooter s{w, {}};
    std::mt19937 rng(7);
    std::memcpy(s.in.feet, sc.spawn, sizeof(s.in.feet)), std::memcpy(s.in.eye, sc.spawn, sizeof(s.in.eye));
    s.in.eye[2] += 112;
    float at[3] = {sc.spawn[0], sc.spawn[1], sc.spawn[2] + 90};
    // De momento, sin nadie: solo paredes
    std::vector<std::pair<uint32_t, bool>> away;
    for (const Combatant& c : w.combatants()) away.push_back({c.ref, c.off});
    for (auto& a : away) w.combatant(a.first)->off = true;
    for (const char* g : {"Weap10mmPistol", "WeapHuntingRifle", "WeapLaserPistol", "WeapPlasmaPistol", "WeapMissileLauncher", "WeapFatman"}) {
        if (!s.arm(esm, g)) { std::printf("no hay %s\n", g); continue; }
        const bool flies = !w.playerWeapon()->projectile.hitscan && w.playerWeapon()->projectile.type != 4;
        for (auto& a : away) w.combatant(a.first)->off = true;
        Tally t = around(s, at, flies ? 30 : 150, flies ? 200 : 1, rng, -50, 50);
        check(t.dots > 5 && !t.none && t.worst < 3, std::string("paredes, ") + g + " (gravedad " + std::to_string(w.playerWeapon()->projectile.gravity) + "): " + t.text());
        std::printf("     coste %.1f us\n", costOf(w, 500));
    }
    s.arm(esm, "Weap10mmPistol");
    visibility(w, s, at, rng, [&](const float* o, const float* d, float l) { CollisionWorld::RayHit h; return cw.raycast(o, d, l, h); });
    std::printf("coste, sin nadie delante: %.1f us\n", costOf(w, 2000));
    // Dispersión: la media, en el punto
    {
        w.steadyShots = false;
        const float d[3] = {0, 1, 0};
        CollisionWorld::RayHit h;
        float dir[3] = {d[0], d[1], 0};
        for (int k = 0; k < 16; ++k) {  // la pared más de frente y a buena distancia
            const float a = float(k) * 0.3927f, v[3] = {std::sin(a), std::cos(a), 0};
            if (cw.raycast(at, v, 3000, h) && h.t > 150) { std::memcpy(dir, v, sizeof(v)); break; }
        }
        const float side[3] = {dir[1], -dir[0], 0};
        double sx = 0, sz = 0, most = 0;
        int n = 0;
        for (int i = 0; i < 1500; ++i) {
            s.refill();
            s.aim(at, dir);
            bool dot;
            CombatWorld::AimDot q;
            float end[3];
            if (!s.fire(dot, q, end, 12)) continue;
            float e[3] = {end[0] - at[0], end[1] - at[1], end[2] - at[2]};
            unit(e);
            const double x = std::asin(::dot(e, side)) * kDeg, z = std::asin(e[2]) * kDeg;
            sx += x, sz += z, most = std::max(most, std::hypot(x, z)), ++n;
        }
        std::printf("dispersión de la 10mm: %d tiros, media %.3f grados a la derecha y %.3f hacia arriba, el más desviado %.2f\n", n, sx / n, sz / n, most);
        check(n > 1000 && std::hypot(sx / n, sz / n) < most * 0.06, "la dispersión es simétrica: el punto marca su centro");
        w.steadyShots = true;
    }
    // Cuerpos
    const std::string who = argc > 5 ? argv[5] : "";
    Combatant* c = nullptr;
    for (const Combatant& x : w.combatants())
        if (!c && !x.creature && (who.empty() || x.edid.find(who) != std::string::npos)) c = w.combatant(x.ref);
    if (!c) { std::printf("no hay nadie (%s)\n", who.c_str()); return 1; }
    const uint32_t ref = c->ref;
    // Muchos esperan ocultos a su misión: aquí se le ve, y el combate no lo vuelve a apartar
    sc.placements[size_t(c->placement)].hidden = sc.placements[size_t(c->placement)].disabled = false;
    c->off = false;
    w.setRestrained(ref, true);
    c->maxHealth = 5000;  // que aguante la tanda entera sin caer
    float spot[3] = {c->pos[0], c->pos[1], c->pos[2] + c->height * 0.6f}, out[3] = {0, 1, 0};
    for (int k = 0; k < 32; ++k) {
        const float a = float(k) * 0.19635f, v[3] = {std::sin(a), std::cos(a), 0};
        CollisionWorld::RayHit h;
        if (!cw.raycast(spot, v, 320, h)) { std::memcpy(out, v, sizeof(v)); break; }
    }
    const float gun[3] = {spot[0] + out[0] * 260, spot[1] + out[1] * 260, spot[2] + 10};
    std::memcpy(s.in.eye, gun, sizeof(gun)), std::memcpy(s.in.feet, gun, sizeof(gun));
    s.in.eye[2] += 20, s.in.feet[2] = c->pos[2];
    std::printf("contra %s, de %.0f de alto, a 260\n", c->edid.c_str(), c->height);
    // Cada parte por su hueso, y luego rozando por fuera
    CombatWorld::VatsBody body;
    w.vatsBody(ref, body);
    auto bone = [&](const char* name, float p[3]) {
        w.vatsBody(ref, body);
        const int i = body.rig->skeleton->findNode(name);
        if (i < 0) return false;
        const float* t = body.world[size_t(i)].t;
        for (int r = 0; r < 3; ++r) p[r] = body.place[r] * t[0] + body.place[4 + r] * t[1] + body.place[8 + r] * t[2] + body.place[12 + r];
        return true;
    };
    s.arm(esm, "WeapHuntingRifle");
    float aside = 0, deep = 0;
    int same = 0, all = 0, heads = 0, headShots = 0;
    float before[kPartCount];
    for (const char* name : {"Bip01 Head", "Bip01 Spine1", "Bip01 L Calf", "Bip01 R Calf", "Bip01 L Forearm", "Bip01 R Forearm"})
        for (int i = 0; i < 12; ++i) {
            s.refill();
            c = w.combatant(ref);
            w.setHealth(ref, c->maxHealth);
            for (float& l : c->limb) l = 100;
            s.rest(100);  // que vuelva a su postura
            float p[3], d[3];
            if (!bone(name, p)) continue;
            for (int k = 0; k < 3; ++k) d[k] = p[k] + (float(rng() % 100) / 100 - 0.5f) * 3 - gun[k];
            unit(d);
            s.aim(gun, d);
            std::memcpy(before, c->limb, sizeof(before));
            bool dot;
            CombatWorld::AimDot q;
            float end[3];
            if (!s.fire(dot, q, end, 1)) continue;
            c = w.combatant(ref);
            int hit = -1;
            for (int k = 0; k < kPartCount; ++k) if (c->limb[k] < before[k]) hit = k;
            ++all;
            const bool head = std::string(name) == "Bip01 Head";
            if (hit != q.part || (head && hit != kPartHead)) std::printf("     %s: punto en %d, tiro en %d, vida %.1f de %.1f\n", name, dot ? q.part : -2, hit, c->health, c->maxHealth);
            heads += head, headShots += head && hit == kPartHead && q.part == kPartHead;
            if (!dot || q.ref != ref) continue;
            same += hit == q.part;
            float v[3] = {end[0] - gun[0], end[1] - gun[1], end[2] - gun[2]}, u[3] = {q.pos[0] - gun[0], q.pos[1] - gun[1], q.pos[2] - gun[2]};
            const float t = std::sqrt(::dot(v, v)), along = ::dot(v, u) / t;
            aside = std::max(aside, std::sqrt(std::max(0.0f, ::dot(u, u) - along * along)));
            deep = std::max(deep, std::fabs(t - along));
        }
    std::printf("cuerpo: %d tiros, %d en la parte que decía el punto; fuera de la línea del tiro %.3f, a lo largo hasta %.1f (la piel frente al hueso)\n", all, same, aside, deep);
    check(all > 50 && same == all && aside < 0.3f, "cuerpo: el punto y el tiro van por la misma línea y a la misma parte");
    check(heads > 5 && headShots == heads, "a la cabeza da en la cabeza: " + std::to_string(headShots) + " de " + std::to_string(heads));
    // Ayuda: a un lado, sin tocarlo, hasta 6 grados
    {
        int helped = 0, agree = 0, tries = 0, beyond = 0;
        for (int i = 0; i < 60; ++i) {
            s.refill();
            c = w.combatant(ref);
            w.setHealth(ref, c->maxHealth);
            s.rest(100);
            const float mid[3] = {c->pos[0], c->pos[1], c->pos[2] + c->height * 0.5f}, off = (i % 2 ? 1.0f : -1.0f) * float(i) * 0.1f / kDeg;
            // De más lejos, que a 3 grados ya no lo toque
            float d0[3] = {mid[0] - gun[0], mid[1] - gun[1], mid[2] - gun[2]};
            const float l = std::sqrt(::dot(d0, d0));
            for (float& v : d0) v /= l;
            float far[3];
            CollisionWorld::RayHit h;
            const float back[3] = {-d0[0], -d0[1], -d0[2]};
            const float room = cw.raycast(gun, back, 900, h) ? h.t - 30 : 900;
            for (int k = 0; k < 3; ++k) far[k] = gun[k] - d0[k] * std::max(0.0f, room);
            float d[3] = {d0[0] * std::cos(off) + d0[1] * std::sin(off), d0[1] * std::cos(off) - d0[0] * std::sin(off), d0[2]};
            unit(d);
            const float hp = c->health;
            s.aim(far, d);
            bool dot;
            CombatWorld::AimDot q;
            float end[3];
            if (!s.fire(dot, q, end, 1)) continue;
            ++tries;
            const bool hurt = w.combatant(ref)->health < hp - 0.01f, says = dot && q.ref == ref;
            agree += hurt == says;
            helped += says && std::fabs(off) * kDeg > 2.0f, beyond += says && std::fabs(off) * kDeg > 5.0f;
        }
        check(tries > 50 && agree == tries && helped > 0 && !beyond,
              "ayuda de apuntado: el punto y el tiro coinciden en " + std::to_string(agree) + " de " + std::to_string(tries) + ", con ayuda en " + std::to_string(helped));
    }
    s.rest(100);
    float p[3], d[3];
    bone("Bip01 Spine1", p);
    for (int k = 0; k < 3; ++k) d[k] = p[k] - gun[k];
    unit(d);
    s.aim(gun, d);
    s.rest(1);
    std::printf("coste, apuntando a un cuerpo: %.1f us\n", costOf(w, 500));
    // Cuándo no sale
    CombatWorld::AimDot q;
    check(w.playerAimDot(q), "punto con el arma lista");
    s.in.fight = false, w.playerInput(s.in);
    check(!w.playerAimDot(q), "sin poder pelear, no hay punto");
    s.in.fight = true, s.in.weaponPose = false, w.playerInput(s.in);
    check(!w.playerAimDot(q), "sin arma en la mano, no hay punto");
    s.in.weaponPose = true;
    bool f;
    float e[3];
    s.fire(f, q, e, 30);
    s.in.reload = true, s.rest(2), s.in.reload = false;
    check(w.reloading() && !w.playerAimDot(q), "recargando, no hay punto");
    for (const char* g : {"WeapBaseballBat", "WeapKnife", "WeapGrenadeFrag", "WeapMineFrag", "WeapPowerFist"}) {
        const Record* r = esm.byEditorId(g);
        const bool ok = r && w.equipPlayerWeapon(r->formId);
        w.playerInput(s.in);
        check(ok && !w.playerAimDot(q), std::string("sin punto con ") + g);
    }
    std::printf("%d fallos\n", gBad);
    return gBad ? 1 : 0;
}

int outside(int argc, char** argv) {
    if (argc < 7) return 2;
    EsmFile esm;
    GameData gd;
    std::string err;
    if (!openAll(argv[2], esm, gd)) return 1;
    Worldspace ws;
    if (!ws.open(esm, argv[4], &err)) { std::fprintf(stderr, "%s\n", err.c_str()); return 1; }
    const int cx = std::atoi(argv[5]), cy = std::atoi(argv[6]);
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
    CombatWorld w(esm, gd);
    w.terrain = [&](float x, float y, float& z) {
        auto i = cells.find({cellCoord(x), cellCoord(y)});
        if (i == cells.end() || !i->second->hasLand) return false;
        z = i->second->terrain.heightAt(x, y);
        return true;
    };
    for (auto& [k, c] : cells) w.addArea(&c->scene, &c->collision);
    w.steadyShots = true;
    std::vector<uint32_t> all;
    for (const Combatant& c : w.combatants()) all.push_back(c.ref);
    for (uint32_t r : all) w.combatant(r)->off = true;
    float at[3] = {(float(cx) + 0.5f) * 4096, (float(cy) + 0.5f) * 4096, 0};
    if (!w.terrain(at[0], at[1], at[2])) return 1;
    for (auto& [k, c] : cells) { float z; if (c->collision.groundHeight(at[0], at[1], at[2] + 600, at[2], z)) at[2] = z; }
    Shooter s{w, {}};
    std::memcpy(s.in.feet, at, sizeof(at)), std::memcpy(s.in.eye, at, sizeof(at));
    s.in.eye[2] += 112, at[2] += 90;
    std::mt19937 rng(11);
    for (const char* g : {"Weap10mmPistol", "WeapLaserRifle", "WeapPlasmaRifle", "WeapMissileLauncher", "WeapFatman"}) {
        if (!s.arm(esm, g)) continue;
        const bool flies = !w.playerWeapon()->projectile.hitscan && w.playerWeapon()->projectile.type != 4;
        Tally t = around(s, at, flies ? 30 : 150, flies ? 460 : 1, rng, -40, 12);
        check(t.dots > 8 && t.worst < 4, std::string("fuera, ") + g + ": " + t.text() + ", al cielo o demasiado lejos " + std::to_string(t.none));
        const float flat[3] = {0, 0.996f, -0.087f};
        s.aim(at, flat), w.playerInput(s.in);
        std::printf("     coste %.1f us\n", costOf(w, 500));
    }
    s.arm(esm, "Weap10mmPistol");
    visibility(w, s, at, rng, [&](const float* o, const float* d, float l) {
        CollisionWorld::RayHit h;
        for (auto& [k, c] : cells) if (c->collision.raycast(o, d, l, h)) return true;
        return w.rayTerrain(o, d, l, h);
    });
    std::printf("%d fallos\n", gBad);
    return gBad ? 1 : 0;
}

// ---------------------------------------------------------------- capturas
void addPart(CellScene& sc, NifModel m, std::vector<int> tex) {
    sc.models.push_back(std::move(m));
    sc.shapeTexture.push_back(std::move(tex));
    sc.modelRig.push_back(-1);
    Placement p{};
    p.model = int(sc.models.size()) - 1;
    p.m[0] = p.m[5] = p.m[10] = p.m[15] = 1;
    p.radius = 1e6f;
    sc.placements.push_back(p);
}
NifShape flat(const float rgb[3]) {
    NifShape s;
    s.unlit = s.doubleSided = true;
    (void)rgb;
    return s;
}
void vertex(NifShape& s, const float p[3], const float rgb[3]) {
    for (int k = 0; k < 3; ++k) s.positions.push_back(p[k]);
    for (int k = 0; k < 3; ++k) s.colors.push_back(uint8_t(rgb[k] * 255));
    s.colors.push_back(255);
}
void ray(CellScene& sc, const float from[3], const float dir[3], float length, float r, const float rgb[3]) {
    NifModel m;
    NifShape s = flat(rgb);
    float a[3] = {dir[1], -dir[0], 0};
    unit(a);
    const float b[3] = {a[1] * dir[2] - a[2] * dir[1], a[2] * dir[0] - a[0] * dir[2], a[0] * dir[1] - a[1] * dir[0]};
    for (int e = 0; e < 2; ++e)
        for (int k = 0; k < 4; ++k) {
            const float x = (k == 0 || k == 3 ? -r : r), y = (k < 2 ? -r : r);
            float p[3];
            for (int c = 0; c < 3; ++c) p[c] = from[c] + dir[c] * length * float(e) + a[c] * x + b[c] * y;
            vertex(s, p, rgb);
        }
    for (int k = 0; k < 4; ++k) {
        const uint16_t i = uint16_t(k), j = uint16_t((k + 1) % 4);
        for (uint16_t v : {i, j, uint16_t(j + 4), i, uint16_t(j + 4), uint16_t(i + 4)}) s.indices.push_back(v);
    }
    m.shapes.push_back(std::move(s));
    addPart(sc, std::move(m), {-1});
}

void bakeInto(const std::vector<NifXform>& world, NifShape& sh) {
    std::vector<NifXform> pal;
    skinPalette(sh.skin, world, pal);
    const size_t nv = sh.rawPositions.size() / 3;
    sh.positions.assign(nv * 3, 0.0f);
    for (size_t v = 0; v < nv; ++v) {
        float tw = 0;
        for (size_t k = 0; k < 4; ++k) tw += std::max(0.0f, sh.skin.vWeight[v * 4 + k]);
        for (size_t k = 0; k < 4; ++k) {
            const float g = std::max(0.0f, sh.skin.vWeight[v * 4 + k]) / (tw > 0 ? tw : 1);
            if (g <= 0) continue;
            float o[3];
            pal[sh.skin.vBone[v * 4 + k]].apply(&sh.rawPositions[v * 3], o);
            for (size_t q = 0; q < 3; ++q) sh.positions[v * 3 + q] += g * o[q];
        }
    }
}

int photos(int argc, char** argv) {
    if (argc < 5) return 2;
    EsmFile esm;
    GameData gd;
    std::string err;
    if (!openAll(argv[2], esm, gd)) return 1;
    PlayerBody b;
    if (!buildPlayerBody(esm, gd, b, &err)) return 1;
    std::vector<std::string> names;
    for (int i = 5; i < argc; ++i) names.push_back(argv[i]);
    if (names.empty()) names = {"Weap10mmPistol", "WeapHuntingRifle"};
    const HandAim real;
    for (const std::string& n : names) {
        const bool bare = n == "mano";
        if (bare) { b = PlayerBody(); if (!buildPlayerBody(esm, gd, b, &err) || !loadPlayerLocomotion(gd, b, &err)) return 1; }
        else if (!loadPlayerWeapon(esm, gd, n, b, &err)) { std::fprintf(stderr, "%s\n", err.c_str()); continue; }
        std::vector<Image> imgs(b.textures.size());
        std::vector<uint8_t> buf;
        for (size_t i = 0; i < imgs.size(); ++i) if (gd.read(b.textures[i], buf)) decodeDds(buf.data(), buf.size(), imgs[i], 1024);
        for (int now = bare; now < 2; ++now)
            for (int kick = 0; kick < 2; ++kick) {
                const Posture p{"", {7, 36, 104}, 0, 0, 0};
                const Aimed a = pose(b, real.dir, p, bare ? 0.0f : float(kick), !now, bare && kick);
                if (bare) std::printf("mano %s, %s: el índice a %.1f grados del mando; %.1f arriba, %.1f a la derecha\n", kick ? "señalando" : "relajada", now ? "ahora" : "antes", angle(a.tiro, a.mando),
                                      (std::asin(a.tiro[2]) - std::asin(a.mando[2])) * kDeg, (std::atan2(a.tiro[0], a.tiro[1]) - std::atan2(a.mando[0], a.mando[1])) * kDeg);
                CellScene sc;
                sc.textures = b.textures;
                NifModel m;
                std::vector<int> ti;
                for (size_t i = 0; i < b.model.shapes.size(); ++i) {
                    if (!b.visible[i]) continue;
                    NifShape sh = b.model.shapes[i];
                    bakeInto(a.world, sh);
                    m.shapes.push_back(std::move(sh)), ti.push_back(b.shapeTexture[i]);
                }
                for (size_t i = 0; i < b.weapon.shapes.size(); ++i) {
                    NifShape sh = b.weapon.shapes[i];
                    for (size_t v = 0; v + 2 < sh.positions.size(); v += 3) { float o[3]; a.weapon.apply(&sh.positions[v], o); std::memcpy(&sh.positions[v], o, sizeof(o)); }
                    for (size_t v = 0; v + 2 < sh.normals.size(); v += 3) { float o[3]; a.weapon.applyDir(&sh.normals[v], o); std::memcpy(&sh.normals[v], o, sizeof(o)); }
                    sh.skinned = false;
                    m.shapes.push_back(std::move(sh)), ti.push_back(b.weaponTexture[i]);
                }
                addPart(sc, std::move(m), ti);
                const float green[3] = {0.1f, 1, 0.2f}, red[3] = {1, 0.1f, 0.05f};
                ray(sc, a.boca, a.mando, 400, 0.18f, green);
                ray(sc, a.boca, a.tiro, 400, 0.12f, red);
                for (int k = 0; k < 3; ++k) sc.ambient[k] = 0.5f, sc.directional[k] = 0.6f, sc.fogColor[k] = 0.1f;
                sc.directionalDir[0] = 0.4f, sc.directionalDir[1] = -0.5f, sc.directionalDir[2] = 0.75f;
                syncLightingGamma(sc);
                const std::string base = std::string(argv[4]) + "_" + n + (now ? "_ahora" : "_antes") + (kick ? (bare ? "_senala" : "_retroceso") : "");
                PreviewCamera eye;
                eye.pos[0] = 3, eye.pos[1] = 0, eye.pos[2] = 120, eye.heading = 0, eye.pitch = -0.2f, eye.fovDeg = 75;
                renderPreview(sc, imgs, eye, 800, 800, base + "_ojos.png");
                PreviewCamera side;
                side.pos[0] = 120, side.pos[1] = 55, side.pos[2] = 104, side.heading = -1.5707963f, side.pitch = 0, side.fovDeg = 55;
                renderPreview(sc, imgs, side, 800, 800, base + "_lado.png");
            }
    }
    return 0;
}

int dotPhoto(int argc, char** argv) {
    if (argc < 6) return 2;
    EsmFile esm;
    GameData gd;
    std::string err;
    if (!openAll(argv[2], esm, gd)) return 1;
    CellScene sc;
    if (!buildCell(esm, gd, argv[4], sc, &err)) { std::fprintf(stderr, "%s\n", err.c_str()); return 1; }
    const std::string who = argc > 6 ? argv[6] : "";
    for (Placement& p : sc.placements)
        if (const Record* b = p.actor && !who.empty() ? esm.byFormId(p.baseId) : nullptr; b && esm.editorId(*b).find(who) != std::string::npos) p.hidden = p.disabled = false;
    CollisionWorld cw;
    cw.build(sc);
    placeActorsOnGround(sc, cw);
    CombatWorld w(esm, gd);
    w.setScene(&sc, &cw);
    Shooter s{w, {}};
    if (!s.arm(esm, "Weap10mmPistol")) return 1;
    float look[3] = {sc.spawn[0], sc.spawn[1], sc.spawn[2] + 112}, h = sc.spawnYaw;
    const Combatant* c = nullptr;
    for (const Combatant& x : w.combatants()) if (!who.empty() && !c && x.edid.find(who) != std::string::npos) c = &x;
    if (c) {
        w.setRestrained(c->ref, true);
        const float spot[3] = {c->pos[0], c->pos[1], c->pos[2] + 80};
        for (int k = 0; k < 32; ++k) {
            const float a = float(k) * 0.19635f, v[3] = {std::sin(a), std::cos(a), 0};
            CollisionWorld::RayHit r;
            if (cw.raycast(spot, v, 190, r)) continue;
            look[0] = spot[0] + v[0] * 150, look[1] = spot[1] + v[1] * 150, look[2] = c->pos[2] + 112, h = a + 3.14159265f;
            break;
        }
    }
    std::vector<Image> imgs(sc.textures.size());
    std::vector<uint8_t> buf;
    for (size_t i = 0; i < imgs.size(); ++i) if (gd.read(sc.textures[i], buf)) decodeDds(buf.data(), buf.size(), imgs[i], 512);
    // Los personajes, en la postura que lleva el combate
    CellScene seen = sc;
    for (const Combatant& x : w.combatants()) {
        CombatWorld::VatsBody body;
        if (x.off || !w.vatsBody(x.ref, body)) continue;
        NifModel m = *body.model;
        for (NifShape& sh : m.shapes) if (!sh.rawPositions.empty() && sh.skin.vWeight.size() >= sh.rawPositions.size() / 3 * 4) bakeInto(body.world, sh);
        Placement& p = seen.placements[size_t(x.placement)];
        seen.shapeTexture.push_back(seen.shapeTexture[size_t(p.model)]);
        seen.modelRig.push_back(-1);
        seen.modelKeys.push_back("pose");
        p.model = int(seen.models.size());
        seen.models.push_back(std::move(m));
    }
    int shot = 0;
    for (float pitch : {-4.0f, 7.0f, -28.0f}) {
        const float d0 = h, p = pitch / kDeg;
        const float d[3] = {std::sin(d0) * std::cos(p), std::cos(d0) * std::cos(p), std::sin(p)}, right[3] = {std::cos(d0), -std::sin(d0), 0};
        float from[3];
        for (int k = 0; k < 3; ++k) from[k] = look[k] + d[k] * 45 + right[k] * 8 - (k == 2 ? 12.0f : 0.0f);
        std::memcpy(s.in.eye, look, sizeof(look)), std::memcpy(s.in.feet, look, sizeof(look));
        s.in.feet[2] -= 112;
        s.aim(from, d);
        w.playerInput(s.in);
        CombatWorld::AimDot q;
        const bool on = w.playerAimDot(q);
        std::printf("%d: %s a %.0f unidades, %s\n", shot, on ? "punto" : "sin punto", gap(q.pos, look), on && q.ref ? w.combatant(q.ref)->edid.c_str() : "pared");
        for (int e = 0; e < 2; ++e) {
            CellScene one = seen;
            PreviewCamera cam;
            for (int k = 0; k < 3; ++k) cam.pos[k] = look[k] + right[k] * (e ? 2.2f : -2.2f);
            cam.heading = h, cam.pitch = p * 0.7f, cam.fovDeg = 60;
            float o[4][3];
            if (on && aimDotQuad(q.pos, cam.pos, o)) {
                const float red[3] = {1, 0.1f, 0.05f};
                NifModel m;
                NifShape sh = flat(red);
                float mid[3];
                for (int k = 0; k < 3; ++k) mid[k] = (o[0][k] + o[2][k]) / 2;
                vertex(sh, mid, red);
                for (int i = 0; i < 20; ++i) {
                    const float x = std::cos(float(i) * 0.314159f) * 0.42f, y = std::sin(float(i) * 0.314159f) * 0.42f;  // el 84 % lleno
                    float v[3];
                    for (int k = 0; k < 3; ++k) v[k] = mid[k] + (o[1][k] - o[0][k]) * x + (o[3][k] - o[0][k]) * y;
                    vertex(sh, v, red);
                    for (uint16_t j : {uint16_t(0), uint16_t(1 + i), uint16_t(1 + (i + 1) % 20)}) sh.indices.push_back(j);
                }
                m.shapes.push_back(std::move(sh));
                one.modelKeys.push_back("punto");
                addPart(one, std::move(m), {-1});
            }
            renderPreview(one, imgs, cam, 900, 900, std::string(argv[5]) + "_" + std::to_string(shot) + (e ? "_der" : "_izq") + ".png");
        }
        ++shot;
    }
    return 0;
}

// Las balas junto al arma, desde los ojos
int ammoPhotos(int argc, char** argv) {
    if (argc < 5) return 2;
    EsmFile esm;
    GameData gd;
    std::string err;
    if (!openAll(argv[2], esm, gd)) return 1;
    PlayerBody b;
    if (!buildPlayerBody(esm, gd, b, &err)) return 1;
    std::vector<std::string> names;
    for (int i = 5; i < argc; ++i) names.push_back(argv[i]);
    if (names.empty()) names = {"Weap10mmPistol", "WeapHuntingRifle"};
    AmmoLabel label(gd);
    if (!label.ready()) return 1;
    const HandAim real;
    CombatWorld combat(esm, gd);
    for (const std::string& n : names) {
        const Record* rec = esm.byEditorId(n);
        if (!rec || !loadPlayerWeapon(esm, gd, n, b, &err)) { std::fprintf(stderr, "%s: %s\n", n.c_str(), err.c_str()); continue; }
        WeaponStats st;
        if (!readWeapon(esm, rec->formId, st)) continue;
        combat.addAmmo(st.ammo, 60);
        combat.equipPlayerWeapon(rec->formId);
        const std::string text = ammoText(combat);
        std::printf("%s: \"%s\", letra de %.0f de alto y %.0f de ancho\n", n.c_str(), text.c_str(), MenuDoc(gd).lineHeight(8), MenuDoc(gd).textWidth(8, text));
        if (text.empty()) continue;
        std::vector<Image> imgs(b.textures.size());
        std::vector<uint8_t> buf;
        for (size_t i = 0; i < imgs.size(); ++i) if (gd.read(b.textures[i], buf)) decodeDds(buf.data(), buf.size(), imgs[i], 512);
        std::vector<uint8_t> px;
        label.render(text, GameOptions::color(0), px);
        for (const Posture& p : kPostures) {
            const Aimed a = pose(b, real.dir, p, 0, false);
            CellScene sc;
            sc.textures = b.textures;
            NifModel m;
            std::vector<int> ti;
            for (size_t i = 0; i < b.model.shapes.size(); ++i) {
                if (!b.visible[i]) continue;
                NifShape sh = b.model.shapes[i];
                bakeInto(a.world, sh);
                m.shapes.push_back(std::move(sh)), ti.push_back(b.shapeTexture[i]);
            }
            for (size_t i = 0; i < b.weapon.shapes.size(); ++i) {
                NifShape sh = b.weapon.shapes[i];
                for (size_t v = 0; v + 2 < sh.positions.size(); v += 3) { float o[3]; a.weapon.apply(&sh.positions[v], o); std::memcpy(&sh.positions[v], o, sizeof(o)); }
                for (size_t v = 0; v + 2 < sh.normals.size(); v += 3) { float o[3]; a.weapon.applyDir(&sh.normals[v], o); std::memcpy(&sh.normals[v], o, sizeof(o)); }
                sh.skinned = false;
                m.shapes.push_back(std::move(sh)), ti.push_back(b.weaponTexture[i]);
            }
            addPart(sc, std::move(m), ti);
            for (int k = 0; k < 3; ++k) sc.ambient[k] = 0.5f, sc.directional[k] = 0.6f, sc.fogColor[k] = 0.1f;
            sc.directionalDir[0] = 0.4f, sc.directionalDir[1] = -0.5f, sc.directionalDir[2] = 0.75f;
            syncLightingGamma(sc);
            // La cabeza mira hacia el arma
            PreviewCamera eye;
            eye.pos[0] = 0, eye.pos[1] = 0, eye.pos[2] = 120, eye.fovDeg = 75;
            eye.heading = std::atan2(p.pos[0], p.pos[1]) * 0.7f;
            eye.pitch = std::atan2(p.pos[2] - 120, std::hypot(p.pos[0], p.pos[1])) * 0.7f;
            float at[16];
            label.place(b, a.weapon, eye.pos, -eye.heading, at);
            PreviewQuad q;
            for (int k = 0; k < 3; ++k) q.center[k] = at[12 + k], q.right[k] = at[k] / 2, q.up[k] = at[4 + k] / 2;
            q.w = AmmoLabel::kW, q.h = AmmoLabel::kH, q.rgba = &px;
            const std::vector<PreviewQuad> quads{q};
            setPreviewQuads(&quads);
            renderPreview(sc, imgs, eye, 640, 640, std::string(argv[4]) + "_" + n + "_" + p.name + ".png");
            setPreviewQuads(nullptr);
        }
    }
    return 0;
}
}  // namespace

int punteriaCommand(int argc, char** argv) {
    if (argc < 4) return 2;
    const std::string what = argv[3];
    if (what == "cerca") return closeUp(argv[2]);
    if (what == "armas") return guns(argv[2]);
    if (what == "tiros") return shots(argc, argv);
    if (what == "fuera") return outside(argc, argv);
    if (what == "foto") return photos(argc, argv);
    if (what == "balas") return ammoPhotos(argc, argv);
    if (what == "punto") return dotPhoto(argc, argv);
    return 2;
}
