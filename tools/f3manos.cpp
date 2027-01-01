// f3info manos <Data>: los gestos con las manos (world/vr_hands) sin gafas.
//   Un jugador de mentira mueve las manos: guarda y saca armas de la cadera y la espalda, se clava el estimulante y sujeta un
//   rifle con las dos manos. Después, con las armas del juego: que cada una cuelgue hacia abajo y pegada al cuerpo, y que a
//   las de mira se les encuentre la lente. Y que guardar un arma y sacarla no la recargue.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <set>
#include <string>
#include <vector>

#include "data/bsa.h"
#include "data/esm.h"
#include "data/game_files.h"
#include "data/nif.h"
#include "world/actor.h"
#include "world/cell.h"
#include "world/collision.h"
#include "world/combat.h"
#include "world/player_body.h"
#include "world/vr_hands.h"
#include "world/weapon.h"

using namespace f3;
bool openGameData(const EsmFile& esm, const std::string& dir, GameData& gd, std::string* err);

namespace {

int bad = 0;
void check(bool ok, const char* what) {
    std::printf("  %s  %s\n", ok ? "ok " : "MAL", what);
    bad += !ok;
}

constexpr uint32_t kPistol = 0x10, kRifle = 0x20, kShotgun = 0x21, kKnife = 0x11, kStim = 0x30;

struct Sim {
    VrHands h;
    VrHandsInput in;
    std::set<uint32_t> bag{kPistol, kRifle, kShotgun, kKnife};
    int stims = 1, used = 0;
    float buzz[2] = {0, 0};

    Sim() {
        in.dt = 1 / 72.0f, in.enabled = true, in.bodyYaw = 0.7f;
        in.head[0] = 100, in.head[1] = -50, in.head[2] = 120;
        in.has = [this](uint32_t w) { return bag.count(w) != 0; };
        in.isLong = [](uint32_t w) { return w >= 0x20; };
        in.stimpak = [this] { return stims > 0 ? kStim : 0u; };
        for (int i = 0; i < 2; ++i) in.hand[i].valid = true;
        away(0), away(1);
    }
    void set(int hand, const float p[3]) {
        std::memcpy(in.hand[hand].pos, p, sizeof(in.hand[hand].pos));
        for (int k = 0; k < 3; ++k) in.hand[hand].wrist[k] = p[k], in.hand[hand].elbow[k] = p[k] - (k == 2 ? 18.0f : 0.0f);
    }
    // Delante, a un lado, donde no hay ningún sitio
    void away(int hand) {
        const float c = std::cos(in.bodyYaw), s = std::sin(in.bodyYaw), r = hand ? 18.0f : -18.0f;
        const float p[3] = {in.head[0] + c * r - s * 35, in.head[1] + s * r + c * 35, in.head[2] - 20};
        set(hand, p);
    }
    void slot(int hand, int s) {
        float p[3];
        VrHands::place(s, in.head, in.bodyYaw, in.scale, p);
        set(hand, p);
    }
    void chest(int hand) {
        float p[3];
        VrHands::chest(in.head, in.bodyYaw, in.scale, p);
        set(hand, p);
    }
    VrHandsOutput step() {
        const VrHandsOutput o = h.update(in);
        if (o.change) in.weapon = o.equip, in.weaponLong = o.equip >= 0x20;
        if (o.inject) --stims, ++used;
        for (int i = 0; i < 2; ++i) buzz[i] = o.buzz[i];
        return o;
    }
    VrHandsOutput press(int hand) {
        in.hand[hand].grip = false, step();
        in.hand[hand].grip = true;
        const VrHandsOutput o = step();
        in.hand[hand].grip = false;
        const VrHandsOutput after = step();
        (void)after;
        return o;
    }
};

float len(const float v[3]) { return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); }

void holsters() {
    std::printf("armas en el cuerpo\n");
    Sim s;
    s.in.weapon = kPistol;
    s.away(1);
    check(!s.press(1).change && s.in.weapon == kPistol, "lejos del cuerpo el agarre no guarda nada");
    s.slot(1, VrHands::kRightHip);
    VrHandsOutput o = s.press(1);
    check(o.change && !o.equip && o.taken[1] && s.h.slot(VrHands::kRightHip) == kPistol && !s.in.weapon, "la pistola, a la cadera derecha");
    s.slot(1, VrHands::kLeftHip);
    check(!s.press(1).change, "con la mano vacía, un sitio vacío no hace nada");
    s.slot(1, VrHands::kRightHip);
    o = s.press(1);
    check(o.change && o.equip == kPistol && !s.h.slot(VrHands::kRightHip), "y de vuelta a la mano");
    // Mantener el agarre apretado después de guardarla no agarra otra cosa
    s.in.hand[1].grip = true;
    s.step();
    s.away(1);
    check(s.step().taken[1], "sin soltar el agarre, no coge nada más");
    s.in.hand[1].grip = false;
    s.step();
    s.in.hand[1].grip = true;
    check(!s.step().taken[1], "al volver a apretarlo, sí");
    s.in.hand[1].grip = false;
    s.step();
    // Desde el Pip-Boy
    s.h.reset();
    s.in.weapon = kPistol, s.in.weaponLong = false, s.step();
    s.in.weapon = kRifle, s.in.weaponLong = true, s.step();
    check(s.h.slot(VrHands::kRightHip) == kPistol, "al elegir otra en el Pip-Boy, la de antes va a la cadera");
    s.in.weapon = kKnife, s.in.weaponLong = false, s.step();
    check(s.h.slot(VrHands::kRightShoulder) == kRifle, "y el rifle, al hombro");
    s.slot(1, VrHands::kRightShoulder);
    o = s.press(1);
    check(o.equip == kRifle && s.h.slot(VrHands::kRightShoulder) == kKnife, "con otra en la mano, se cambian");
    s.bag.erase(kKnife), s.step();
    check(!s.h.slot(VrHands::kRightShoulder), "lo que ya no lleva encima deja su sitio libre");
    s.in.locked = true, s.slot(1, VrHands::kLeftHip);
    check(!s.press(1).change && s.in.weapon == kRifle, "la que no se puede quitar se queda en la mano");
    s.in.locked = false, s.in.enabled = false;
    check(!s.press(1).change, "con un menú delante, nada");
    s.in.enabled = true, s.in.holsters = false;
    check(!s.press(1).change, "con la opción quitada, nada");
    // Sin mandos: el gesto la saca y la guarda sin llevar la mano al cuerpo
    {
        Sim q;
        const auto gesture = [&](bool draw) { q.in.draw = draw, q.in.stow = !draw; const VrHandsOutput did = q.step(); q.in.draw = q.in.stow = false; q.step(); return did; };
        q.in.weapon = kPistol, q.step();
        check(gesture(false).change && !q.in.weapon && q.h.slot(VrHands::kRightHip) == kPistol, "el gesto de guardar la deja en la cadera");
        check(!gesture(false).change, "sin arma, no hace nada");
        check(gesture(true).equip == kPistol && !q.h.slot(VrHands::kRightHip), "el de sacar, de vuelta a la mano");
        check(!gesture(true).change, "con ella ya en la mano, nada");
        q.in.weapon = kRifle, q.in.weaponLong = true, q.step();
        gesture(false);
        check(gesture(true).equip == kRifle, "saca la última que tuvo");
        gesture(false), q.bag.erase(kRifle), q.step();
        check(gesture(true).equip == kPistol, "y si ya no la lleva, otra de las del cuerpo");
        q.in.locked = true;
        check(!gesture(false).change && q.in.weapon == kPistol, "la que no se puede quitar no se guarda");
        q.in.locked = false, gesture(false), q.in.hand[1].busy = true;
        check(!gesture(true).change, "con otra cosa en la mano no se saca");
        Sim none;
        none.in.draw = true;
        check(!none.step().change, "sin armas, nada");
    }
    // Con todos los sitios llenos
    {
        constexpr uint32_t kGrenade = 0x12, kNew = 0x13;
        Sim f;
        f.bag.insert({kGrenade, kNew});
        const auto fill = [&] {
            f.h.reset(), f.in.hand[1].grip = false, f.away(1);
            f.in.weapon = kNew, f.in.weaponLong = false;
            f.h.setSlot(VrHands::kRightHip, kPistol), f.h.setSlot(VrHands::kLeftHip, kGrenade);
            f.h.setSlot(VrHands::kRightShoulder, kRifle), f.h.setSlot(VrHands::kLeftShoulder, kShotgun);
            f.step();
        };
        const auto hold = [&](float s) {
            VrHandsOutput last;
            f.in.hand[1].grip = true;
            for (int i = 0; i < int(s * 72); ++i)
                if (const VrHandsOutput o = f.step(); o.change) last = o;
            return last;
        };
        fill(), f.slot(1, VrHands::kLeftHip), hold(0.3f), f.in.hand[1].grip = false, f.step();
        check(f.in.weapon == kGrenade && f.h.slot(VrHands::kLeftHip) == kNew, "sitios llenos: un toque cambia la de la mano por la del sitio");
        fill(), f.slot(1, VrHands::kLeftHip);
        o = hold(1.5f);
        check(o.change && !o.equip && !f.in.weapon && f.h.slot(VrHands::kLeftHip) == kNew, "sin soltar, la nueva se queda en el sitio y la de antes va al inventario");
        check(f.h.slot(VrHands::kRightHip) == kPistol && f.h.slot(VrHands::kRightShoulder) == kRifle && f.h.slot(VrHands::kLeftShoulder) == kShotgun, "y las demás no se mueven");
        check(f.step().taken[1] && !f.in.weapon, "seguir apretando no hace nada más");
        fill(), f.slot(1, VrHands::kLeftHip), hold(0.3f), f.away(1), hold(1.5f);
        check(f.in.weapon == kGrenade, "sacarla y llevársela sin soltar el agarre no la guarda");
        fill(), f.in.weapon = 0, f.step(), f.h.setSlot(VrHands::kRightHip, kPistol), f.slot(1, VrHands::kRightHip), hold(1.5f);
        check(!f.in.weapon && !f.h.slot(VrHands::kRightHip), "con la mano vacía, sin soltar, el sitio se vacía");
        fill(), f.in.weapon = kKnife, f.step();
        check(f.h.slot(VrHands::kRightHip) == kPistol && f.h.slot(VrHands::kLeftHip) == kGrenade, "elegir otra en el Pip-Boy no quita ninguna de las que lleva");
        // El agarre lejos del cuerpo: al inventario y de vuelta, sin tocar las fundas
        const auto toggle = [&] { f.in.toggle = true; const VrHandsOutput did = f.step(); f.in.toggle = false; f.step(); return did; };
        const auto same = [&] {
            return f.h.slot(VrHands::kRightHip) == kPistol && f.h.slot(VrHands::kLeftHip) == kGrenade && f.h.slot(VrHands::kRightShoulder) == kRifle &&
                   f.h.slot(VrHands::kLeftShoulder) == kShotgun;
        };
        fill();
        o = toggle();
        check(o.change && !o.equip && !f.in.weapon && same(), "sitios llenos: el agarre en cualquier parte la guarda en el inventario");
        check(toggle().equip == kNew && f.in.weapon == kNew && same(), "y otro la devuelve a la mano");
        f.h.setSlot(VrHands::kRightHip, 0), toggle();
        check(!f.in.weapon && !f.h.slot(VrHands::kRightHip), "con un sitio libre, tampoco lo ocupa");
        toggle(), f.in.locked = true;
        check(!toggle().change && f.in.weapon == kNew, "la que no se puede quitar, tampoco así");
        f.in.locked = false;
    }
    // Vibra al llegar y no a cada paso
    Sim b;
    b.in.weapon = kPistol;
    int times = 0;
    for (int i = 0; i < 72 * 6; ++i) {
        if (i / 20 % 2) b.slot(1, VrHands::kRightHip);
        else b.away(1);
        b.step(), times += b.buzz[1] > 0;
    }
    check(times == 1, "al bracear no vibra a cada paso");
}

void stimpak() {
    std::printf("estimulante en el pecho\n");
    Sim s;
    s.in.weapon = kPistol;
    s.chest(1);
    s.press(1);
    check(s.h.stimHand() < 0, "la mano que lleva el arma no lo coge");
    s.away(1), s.chest(0);
    s.in.hand[0].grip = true;
    VrHandsOutput o = s.step();
    check(s.h.stimHand() == 0 && o.taken[0] && !o.inject, "la izquierda lo saca del pecho");
    for (int i = 0; i < 40; ++i) s.step();
    check(s.used == 0 && s.h.stimHand() == 0, "quieto en el pecho no se lo clava");
    // Al otro brazo
    float p[3];
    for (int k = 0; k < 3; ++k) p[k] = (s.in.hand[1].elbow[k] + s.in.hand[1].wrist[k]) * 0.5f;
    std::memcpy(s.in.hand[0].pos, p, sizeof(p));
    o = s.step();
    check(o.inject == kStim && s.used == 1 && s.h.stimHand() < 0, "en el antebrazo derecho, sí");
    for (int i = 0; i < 40; ++i) s.step();
    check(s.used == 1, "una sola vez");
    s.in.hand[0].grip = false, s.step();
    s.chest(0);
    s.in.hand[0].grip = true, s.step();
    check(s.h.stimHand() < 0 && s.buzz[0] > 0.7f, "sin estimulantes, avisa y no saca nada");
    s.in.hand[0].grip = false, s.stims = 2, s.step();
    s.in.hand[0].grip = true, s.step();
    s.away(0), s.step();
    s.in.hand[0].grip = false, s.step();
    check(s.h.stimHand() < 0 && s.stims == 2, "si lo suelta no lo gasta");
    s.chest(0), s.in.hand[0].grip = true, s.step();
    s.away(0), s.step(), s.chest(0);
    check(s.step().inject == kStim, "apartándolo y volviendo al pecho, también se lo clava");
    Sim ally;
    int doses = 0;
    ally.in.helpCompanion = [&](uint32_t item, const float*) { if (item != kStim) return false; ++doses; return true; };
    ally.chest(0), ally.in.hand[0].grip = true;
    for (int i = 0; i < 40; ++i) ally.step();
    check(!doses, "no cura al compañero sin apartar la mano del pecho");
    ally.away(0);
    for (int i = 0; i < 40; ++i) ally.step();
    check(doses == 1 && !ally.used && ally.h.stimHand() < 0, "una dosis al compañero sin inyectar al jugador");
}

void twoHands() {
    std::printf("el arma con las dos manos\n");
    Sim s;
    s.in.weapon = kRifle, s.in.weaponLong = true;
    const float right[3] = {110, -20, 95}, left[3] = {110, 5, 95};
    s.set(1, right), s.set(0, left);
    const auto weapon = [&] {
        for (int k = 0; k < 3; ++k) s.in.grip[k] = right[k], s.in.tip[k] = right[k] + (k == 1 ? 55.0f : 0.0f);
    };
    weapon();
    s.in.hand[0].grip = true;
    check(s.step().taken[0] && s.h.twoHanded(), "la izquierda agarra el guardamanos");
    // Giro del mando al agarrar: cualquiera; no puede saltar
    const float a = 0.5f, c = std::cos(a), n = std::sin(a);
    float rot[9] = {1, 0, 0, 0, c, -n, 0, n, c}, start[9], lp[3], lr[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    std::memcpy(start, rot, sizeof(rot));
    std::memcpy(lp, left, sizeof(lp));
    s.h.steady(1 / 72.0f, right, rot, lp, lr);
    s.h.steady(1 / 72.0f, right, rot, lp, lr);
    float jump = 0;
    for (int i = 0; i < 9; ++i) jump = std::max(jump, std::fabs(rot[i] - start[i]));
    check(jump < 0.002f, "al agarrarla no salta");
    // Sube la izquierda: el cañón va detrás aunque la derecha no gire
    const float up[3] = {110, 4, 105};
    for (int i = 0; i < 72; ++i) {
        std::memcpy(rot, start, sizeof(rot)), std::memcpy(lp, up, sizeof(lp));
        s.h.steady(1 / 72.0f, right, rot, lp, lr);
    }
    float to[3], want[3];
    for (int k = 0; k < 3; ++k) to[k] = lp[k] - right[k], want[k] = up[k] - right[k];
    const float cosine = (to[0] * want[0] + to[1] * want[1] + to[2] * want[2]) / len(to) / len(want);
    check(cosine > 0.9999f, "el cañón va hacia la mano izquierda");
    check(std::fabs(len(to) - 25) < 0.1f, "la izquierda queda pegada al arma");
    float ortho = 0;
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) {
            float d = 0;
            for (int k = 0; k < 3; ++k) d += rot[i * 3 + k] * rot[j * 3 + k];
            ortho = std::max(ortho, std::fabs(d - (i == j ? 1.0f : 0.0f)));
        }
    check(ortho < 1e-3f, "el giro sigue siendo un giro");
    s.in.hand[0].grip = false, s.step();
    check(!s.h.twoHanded(), "al soltar el agarre, la suelta");
    s.in.hand[0].grip = true, s.step();
    const float far[3] = {110, 60, 95};
    s.set(0, far), s.step();
    check(!s.h.twoHanded(), "y si se aparta mucho");
    s.in.hand[0].grip = false, s.step(), s.set(0, left);
    // Una pesada: la mano, donde la pone el juego, lejos de la línea del cañón
    const float side[3] = {92, 5, 95};
    s.set(0, side), s.in.hand[0].grip = true, s.step();
    check(!s.h.twoHanded(), "lejos del cañón no la agarra");
    s.in.hand[0].grip = false, s.step();
    const float by[3] = {102, 5, 95};  // a 8 unidades: con el mando basta, sin mandos es cerrar la mano al aire
    s.set(0, by), s.in.closer = 0.7f, s.in.hand[0].grip = true, s.step();
    check(!s.h.twoHanded(), "sin mandos hay que tocarla");
    s.in.hand[0].grip = false, s.step();
    const float on[3] = {105, 5, 95};
    s.set(0, on), s.in.hand[0].grip = true, s.step();
    check(s.h.twoHanded(), "y tocándola, la agarra");
    s.in.closer = 1, s.in.hand[0].grip = false, s.step(), s.set(0, side);
    s.in.hasFore = true, std::memcpy(s.in.fore, side, sizeof(side)), s.in.hand[0].grip = true, s.step();
    check(s.h.twoHanded(), "salvo que el juego la coja por ahí");
    s.in.hand[0].grip = false, s.step();
    s.in.hasFore = false, s.in.gap = 2, s.in.hand[0].grip = true, s.step();
    check(s.h.twoHanded(), "o que toque su modelo");
    s.in.hand[0].grip = false, s.in.gap = 1e9f, s.step(), s.set(0, left);
    s.in.weapon = kPistol, s.in.weaponLong = false;
    s.in.hand[0].grip = true, s.step();
    check(!s.h.twoHanded(), "una pistola no se sujeta así");
}

void head() {
    std::printf("la cabeza inclinada\n");
    // Mirando 60° hacia abajo con yaw 0: gira alrededor del cuello, que no se mueve
    const float a = -1.05f, c = std::cos(a), s = std::sin(a), eye0[3] = {0, 0, 120};
    // Columnas: derecha, arriba y atrás, en el mundo del juego (adelante = +Y)
    const float rot[9] = {1, 0, 0, 0, -s, -c, 0, c, -s}, flat[9] = {1, 0, 0, 0, 0, -1, 0, 1, 0};
    float still[3], eye[3], level[3];
    VrHands::levelHead(eye0, flat, 0, 1, still);
    float off = 0;
    for (int k = 0; k < 3; ++k) off = std::max(off, std::fabs(still[k] - eye0[k]));
    check(off < 1e-3f, "derecha, son los ojos");
    const float neck[3] = {0, -6, 113};
    for (int k = 0; k < 3; ++k) eye[k] = neck[k] + rot[k * 3 + 1] * 7 - rot[k * 3 + 2] * 6;
    VrHands::levelHead(eye, rot, 0, 1, level);
    off = 0;
    for (int k = 0; k < 3; ++k) off = std::max(off, std::fabs(level[k] - eye0[k]));
    check(off < 1e-2f && eye[2] < 113, "mirándose la cadera, los sitios no se mueven");
}

void models(const EsmFile& esm, const GameData& gd) {
    std::printf("las armas del juego\n");
    int n = 0, wrong = 0, scopes = 0, blind = 0;
    std::set<std::string> done;
    for (const Record& r : esm.records()) {
        if (r.type != fourcc("WEAP")) continue;
        WeaponStats w;
        if (!readWeapon(esm, r.formId, w) || w.lyingModel().empty() || !w.playable()) continue;
        if (w.edid == "DLC05WeapClawArm") continue;  // la pinza de un robot, de dos metros
        const bool scoped = (w.flags1 & 4) && scopeZoom(w.sightFov) > 1.1f;
        if (!done.insert(w.lyingModel() + (scoped ? "+" : "")).second) continue;
        std::string key = BsaArchive::normalize(w.lyingModel()), why;
        if (key.rfind("meshes\\", 0) != 0) key = "meshes\\" + key;
        NifModel m;
        if (!loadHeldModel(gd, key, m, &why)) continue;
        ++n;
        const HolsterFit f = holsterFit(m);
        const float eye[3] = {0, 0, 120};
        for (int slot = 0; slot < VrHands::kSlots; ++slot) {
            float t[16], lo = 1e9f, hi = -1e9f, out = 0, det;
            holsterPlace(f, slot, eye, 0, 1, t);
            for (const NifShape& sh : m.shapes)
                for (size_t i = 0; !sh.skinned && i + 2 < sh.positions.size(); i += 3) {  // con piel no se pinta
                    const float* p = &sh.positions[i];
                    float q[3];
                    for (int k = 0; k < 3; ++k) q[k] = t[k] * p[0] + t[4 + k] * p[1] + t[8 + k] * p[2] + t[12 + k];
                    lo = std::min(lo, q[2]), hi = std::max(hi, q[2]);
                    out = std::max(out, std::hypot(q[0], q[1]));
                }
            det = t[0] * (t[5] * t[10] - t[6] * t[9]) - t[4] * (t[1] * t[10] - t[2] * t[9]) + t[8] * (t[1] * t[6] - t[2] * t[5]);
            float along = 0;
            for (int k = 0; k < 3; ++k) along += t[k * 4 + 2] * f.along[k];
            if (along > -0.8f || std::fabs(det - 1) > 1e-3f || out > 75) {
                ++wrong;
                std::printf("    %s en el sitio %d: punta %.2f, giro %.3f, de %.0f a %.0f, a %.0f del eje\n", w.edid.c_str(), slot, along, det, lo, hi, out);
            }
        }
        if (!scoped) continue;
        ++scopes;
        const ScopeFit s = scopeFit(m);
        blind += !s.ok;
        std::printf("    %-32s %.1f aumentos, lente (%.1f, %.1f, %.1f) radio %.1f; se ven %.1f grados%s\n", w.edid.c_str(), scopeZoom(w.sightFov), s.lens[0],
                    s.lens[1], s.lens[2], s.radius, scopeFov(scopeLens(s.radius), scopeZoom(w.sightFov)) * 57.2958f, s.ok ? "" : "  SIN LENTE");
    }
    std::printf("  %d modelos, %d con mira\n", n, scopes);
    check(n > 80 && !wrong, "todas cuelgan hacia abajo, del derecho y cerca del cuerpo");
    check(scopes > 2 && !blind, "a todas las de mira se les encuentra la lente");
    const float lens[3] = {0, 12, 100}, dir[3] = {0, 1, 0};
    const float on[2][3] = {{-2, 0, 100}, {2.4f, 0, 100}}, aside[2][3] = {{-12, 10, 100}, {-8, 10, 100}}, front[2][3] = {{-2, 24, 100}, {2, 24, 100}};
    check(atScope(on, lens, dir, 1, false) && !atScope(aside, lens, dir, 1, false) && !atScope(front, lens, dir, 1, false),
          "se mira por ella desde detrás, no de lado ni por delante");
}

// Las que se despliegan al sacarlas (la porra y la navaja), y cómo se coge un estimulante
void held(const EsmFile& esm, const GameData& gd) {
    std::printf("lo que lleva en la mano\n");
    const auto top = [&](const char* edid, const char* how) {
        const Record* r = esm.byEditorId(edid);
        WeaponStats w;
        NifModel m;
        if (!r || !readWeapon(esm, r->formId, w)) return -1e9f;
        std::string key = BsaArchive::normalize(w.model);
        if (key.rfind("meshes\\", 0) != 0) key = "meshes\\" + key;
        float hi = -1e9f;
        if (loadHeldModel(gd, key + how, m))
            for (const NifShape& sh : m.shapes)
                for (size_t i = 1; i < sh.positions.size(); i += 3) hi = std::max(hi, sh.positions[i]);
        return hi;
    };
    PlayerBody body;
    std::string err;
    if (!buildPlayerBody(esm, gd, body, &err)) return check(false, err.c_str());
    for (const auto& [edid, folds] : std::vector<std::pair<const char*, bool>>{{"WeapPoliceBaton", true}, {"WeapSwitchblade", true}, {"WeapKnife", false}, {"WeapLeadPipe", false}}) {
        const float in = top(edid, ""), out = top(edid, "#sacada:1hm");
        const bool ok = loadPlayerWeapon(esm, gd, edid, body, &err);
        std::printf("    %-16s punta a %.1f guardada, %.1f sacada, %.1f en la mano del jugador\n", edid, in, out, body.tip[1]);
        check(ok && (folds ? out > in + 5 : out == in) && std::fabs(body.tip[1] - out) < 0.5f, folds ? "se despliega al sacarla" : "no cambia");
    }
    check(body.hasStimFingers, "están los dedos de coger un estimulante");
    std::vector<NifXform> rest;
    rigWorld(body.rig, 0, rest);
    for (int h = 0; h < 2; ++h) {
        float m[16], palm[3], side[3], off = 0, along = 0, l = 0;
        const NifXform& hand = rest[size_t(body.hand[h])];
        stimpakPlace(body, h, hand, m);
        hand.apply(body.palm[h], palm);
        for (int k = 0; k < 3; ++k) side[k] = rest[size_t(body.fingers[h][3][0])].t[k] - rest[size_t(body.fingers[h][0][0])].t[k], l += side[k] * side[k];
        for (int k = 0; k < 3; ++k) along -= m[8 + k] * side[k] / std::sqrt(l), off += (m[12 + k] - palm[k]) * (m[12 + k] - palm[k]);
        const float det = m[0] * (m[5] * m[10] - m[6] * m[9]) - m[4] * (m[1] * m[10] - m[2] * m[9]) + m[8] * (m[1] * m[6] - m[2] * m[5]);
        check(along > 0.9f && std::sqrt(off) < 8 && det > 0, h ? "el estimulante en la derecha: en el puño y la aguja hacia el meñique" : "y en la izquierda");
    }
}

// Todas las largas con cañón se cogen con la izquierda por donde el juego, y todas las de puño se ven
void grabs(const EsmFile& esm, const GameData& gd) {
    std::printf("las largas con las dos manos, y las de puño\n");
    PlayerBody body;
    std::string err;
    if (!buildPlayerBody(esm, gd, body, &err)) return check(false, err.c_str());
    int longs = 0, bad2 = 0, fists = 0, unseen = 0;
    std::set<std::string> done;
    for (const Record& r : esm.records()) {
        WeaponStats w;
        if (r.type != fourcc("WEAP") || !readWeapon(esm, r.formId, w) || !w.playable()) continue;
        const bool fist = w.anim == kAnimHandToHand, isLong = weaponIsLong(w.anim) && !w.melee();
        if ((!fist && !isLong) || (!w.model.empty() && !done.insert(w.model).second)) continue;
        // Los puños sin nada (Fists) y el arma que da nombre a la trampa de gas no tienen ningún modelo en el juego
        if (fist && w.lyingModel().empty() && bipedModels(esm, r.formId).empty()) continue;
        const bool ok = loadPlayerWeapon(esm, gd, w.edid, body, &err);
        if (fist) {
            ++fists, unseen += !ok;
            std::printf("    %-30s %s, MODL '%s', MOD4 '%s', %zu puestos, %zu formas %s\n", w.edid.c_str(), ok ? "se ve" : "NO SE VE", w.model.c_str(),
                        w.worldModel.c_str(), bipedModels(esm, r.formId).size(), body.weapon.shapes.size(), ok ? "" : err.c_str());
            continue;
        }
        if (!ok) continue;
        ++longs;
        const float* f = body.foreGrip;
        float l = 0, t = 0, d = 0, far = 0;
        for (int k = 0; k < 3; ++k) l += body.muzzle[k] * body.muzzle[k], t += body.muzzle[k] * f[k];
        t = std::clamp(t / std::max(l, 1e-3f), 0.0f, 1.0f);
        for (int k = 0; k < 3; ++k) d += (f[k] - t * body.muzzle[k]) * (f[k] - t * body.muzzle[k]), far += f[k] * f[k];
        d = std::sqrt(d), far = std::sqrt(far);
        const bool fits = body.hasForeGrip && far > 9 && weaponGap(body, NifXform(), f) < 4;  // la palma, en el arma
        bad2 += !fits;
        std::printf("    %-30s tipo %u: izquierda del juego (%.1f %.1f %.1f), a %.1f de la derecha y %.1f del cañón%s, a %.1f del modelo; boca (%.1f %.1f %.1f)%s\n",
                    w.edid.c_str(), w.anim, f[0], f[1], f[2], far, d, d > 10 ? " (ANTES NO SE PODIA)" : "", weaponGap(body, NifXform(), f), body.muzzle[0], body.muzzle[1],
                    body.muzzle[2], fits ? "" : "  MAL");
    }
    check(longs > 10 && !bad2, "todas las largas se agarran por donde el juego");
    check(fists > 2 && !unseen, "todas las de puño se ven en la mano");
}

// Guardar un arma y volver a sacarla no la recarga
void clip(const EsmFile& esm, const GameData& gd) {
    std::printf("el cargador\n");
    CellScene sc;
    CollisionWorld cw;
    std::string err;
    if (!buildCell(esm, gd, "Vault101a", sc, &err)) return check(false, err.c_str());
    cw.build(sc);
    CombatWorld w(esm, gd);
    w.setScene(&sc, &cw);
    const Record* pistol = esm.byEditorId("Weap10mmPistol");
    const Record* rifle = esm.byEditorId("WeapHuntingRifle");
    WeaponStats a, b;
    if (!pistol || !rifle || !readWeapon(esm, pistol->formId, a) || !readWeapon(esm, rifle->formId, b)) return check(false, "faltan las armas");
    w.addAmmo(a.ammo, 100), w.addAmmo(b.ammo, 100);
    w.equipPlayerWeapon(a.formId);
    const int full = w.clip();
    PlayerCombatInput in;
    std::memcpy(in.feet, sc.spawn, sizeof(in.feet)), std::memcpy(in.eye, sc.spawn, sizeof(in.eye)), std::memcpy(in.muzzle, sc.spawn, sizeof(in.muzzle));
    in.weaponPose = true, in.eye[2] += 112, in.muzzle[2] += 100;
    for (int i = 0; i < 72 * 4 && w.clip() > full - 3; ++i) in.trigger = i % 30 < 5 ? 1.0f : 0.0f, w.playerInput(in), w.tick(1 / 72.0f);
    const int left = w.clip();
    w.unequipPlayerWeapon(), w.equipPlayerWeapon(b.formId), w.equipPlayerWeapon(a.formId);
    std::printf("    %d de %d; guardada y sacada, %d\n", left, full, w.clip());
    check(full == a.clipSize && left == full - 3 && w.clip() == left, "al guardarla y sacarla quedan las mismas balas");
}

}  // namespace

int manosCommand(int argc, char** argv) {
    if (argc < 3) return 2;
    bad = 0;
    holsters(), stimpak(), twoHands(), head();
    EsmFile esm;
    GameData gd;
    std::string err;
    if (!loadGame(esm, argv[2], &err) || !openGameData(esm, argv[2], gd, &err)) {
        std::printf("%s\n", err.c_str());
        return 1;
    }
    models(esm, gd);
    held(esm, gd);
    grabs(esm, gd);
    clip(esm, gd);
    std::printf(bad ? "%d comprobaciones mal\n" : "manos: todo bien\n", bad);
    return bad ? 1 : 0;
}
