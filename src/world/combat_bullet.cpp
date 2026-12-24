// Cámara que sigue la bala en V.A.T.S. (Settings > V.A.T.S. > Bullet Camera; de fábrica, apagada).
// En el original la eligen los datos (CPTH y CAMS): con pistola o rifle, solo en el tiro que mata y de lejos, y siempre
// con los misiles. Allí la cámara gira y adelanta a la bala. Aquí está hecha para no marear en las gafas: se entra y se sale
// en negro, va en línea recta y siempre a la misma velocidad, no gira nunca (la cabeza mira a donde quiera y el horizonte
// está recto) y se para antes del blanco. Nada de esto mueve al jugador: solo dice desde dónde se pinta (android/main.cpp).
// Mientras vuela, el mundo está parado (el original lo deja al 3 o 4 %), así que el combate sale igual con ella y sin ella.
#include "world/combat.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace f3 {
namespace {
constexpr float kFadeOut = 0.2f, kFadeIn = 0.25f, kWiden = 0.5f;  // s
constexpr float kSpeed = 420;                         // de la cámara, unidades/s (6 m/s, como la bala del original)
constexpr float kFlyMin = 0.6f, kFlyMax = 2.5f;       // s hasta pararse la cámara; el máximo es el del original
constexpr float kNearest = 280;                       // más cerca no hay nada que seguir (4 m)
constexpr float kBehind = 10, kAhead = 45, kAheadBlast = 130;  // la cámara sale por detrás del cañón, con la bala delante
constexpr float kStop = 170, kStopBlast = 300;        // a esto del blanco se para
constexpr float kBeside = 7, kAbove = 6;             // a un lado de la línea del tiro y por encima
constexpr float kPast = 300;                          // si falla, lo que se la ve seguir más allá del blanco
constexpr float kSeeFall = 0.9f;                      // s del mundo (3 de verdad) para verlo caer
constexpr float kBulletScale = 3;                     // la del juego es diminuta
float len3(const float* a) { return std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]); }
}  // namespace

// Las balas llevan una trazadora de varios metros que, desde detrás, tapa la vista
std::string CombatWorld::bulletModel(const WeaponStats& w) {
    return w.projectile.hitscan && !w.projectile.model.empty() ? w.projectile.model + BurstFx::kNearBullet : w.projectile.model;
}

bool CombatWorld::bulletFollows(VatsPlan& p) {
    const WeaponStats& w = playerWeapon_;
    const Combatant* c = combatant(p.shot.ref);
    // Ni rayos ni llamas: no hay bala
    if (!bulletCamera || playerDead_ || !c || w.projectile.type == 4 || w.projectile.type == 8 || w.projectile.model.empty()) return false;
    const float to[3] = {p.end[0] - p.from[0], p.end[1] - p.from[1], p.end[2] - p.from[2]};
    if (len3(to) < kNearest) return false;
    if (bulletCamera == 2 || p.missile) return true;
    if (!p.hit || c->essential) return false;
    vatsRoll(p);  // el daño se sabe ya; se le hace al llegar
    return p.damage * partMult(bodyPartOfLimb(p.shot.limb)) * byPlayer >= c->health;
}

void CombatWorld::bulletStart(const VatsPlan& p) {
    bullet_.plan = p;
    bullet_.weapon = playerWeapon_;
    bullet_.phase = BulletFlight::kLeave;
}

// Ya en negro: dispara y pone la cámara detrás de la bala
void CombatWorld::bulletLaunch() {
    BulletFlight& b = bullet_;
    const VatsPlan& p = b.plan;
    vatsShoot(p, false);
    const Combatant* c = combatant(p.shot.ref);
    // Hasta dónde llega: la parte elegida o, si falla o es un misil, lo primero que toca
    float end = 0;
    for (int k = 0; k < 3; ++k) end += (p.end[k] - p.from[k]) * p.dir[k];
    const float target = end;
    if (p.missile) end = rayShot(p.from, p.dir, playerWeapon_.projectile.range, kHookPlayerRef, 1.3f, false).t;
    else if (!p.hit) end = aimShot(p.from, p.dir, std::max(playerWeapon_.projectile.range, 4000.0f), kHookPlayerRef).t;
    end = std::min(end, target + kPast);
    const float reach = std::min(target, end);
    const float stop = std::min(p.missile ? kStopBlast : std::max(kStop, (c ? c->radius : 0) + 130), reach * 0.5f);
    const float flat = std::max(1e-3f, std::hypot(p.dir[0], p.dir[1])), run = reach - stop + kBehind;
    // Lo que brilla (plasma) o echa humo, más lejos: de cerca taparía la vista
    b.big = !playerWeapon_.projectile.hitscan;
    const float ahead = b.big ? kAheadBlast : kAhead;
    // A la derecha, a la izquierda o en la misma línea del tiro: donde no haya paredes
    for (const float side : {1.0f, -1.0f, 0.0f}) {
        const float right = kBeside * side, up = side != 0 ? kAbove : 0;
        const float off[3] = {p.dir[1] / flat * right, -p.dir[0] / flat * right, up};
        for (int k = 0; k < 3; ++k) {
            b.camFrom[k] = p.from[k] - p.dir[k] * kBehind + off[k];
            b.camTo[k] = b.camFrom[k] + p.dir[k] * run;
            b.from[k] = p.from[k] + p.dir[k] * (ahead - kBehind);
            b.to[k] = p.from[k] + p.dir[k] * end;
        }
        CollisionWorld::RayHit h;
        if (side == 0 || !rayWorld(b.camFrom, p.dir, run + 15, h)) break;
    }
    b.time = 0;
    b.stops = std::clamp(run / kSpeed, kFlyMin, kFlyMax);
    // La bala va delante, siempre a la misma distancia; al pararse la cámara, sigue ella sola hasta donde da
    b.lasts = b.stops * std::max(run, end + kBehind - ahead) / run;
    b.phase = BulletFlight::kFly;
    b.burst = 0;
    bulletView_.on = true;
    bulletView_.tunnel = 1;
    ++bulletView_.shot;
    std::memcpy(bulletView_.dir, p.dir, sizeof bulletView_.dir);
    say("  V.A.T.S.: la cámara sigue la bala, " + std::to_string(int(run)) + " unidades en " + std::to_string(int(b.lasts * 1000)) + " ms");
}

void CombatWorld::bulletPlace() {
    BulletFlight& b = bullet_;
    const float u = std::min(1.0f, b.time / b.lasts), cam = std::min(1.0f, b.time / b.stops);
    for (int k = 0; k < 3; ++k) {
        bulletView_.pos[k] = b.camFrom[k] + (b.camTo[k] - b.camFrom[k]) * cam;
        bulletView_.bullet[k] = b.from[k] + (b.to[k] - b.from[k]) * u;
    }
    float m[16];
    aimMatrix(bulletView_.bullet, b.plan.dir, false, 0, m);
    if (!b.big) for (int i = 0; i < 12; ++i) m[i] *= kBulletScale;
    if (b.burst) {
        bursts_.move(b.burst, m);
    } else {
        BurstSpec s;
        s.loop = true;
        b.burst = bursts_.launch(bursts_.want(bulletModel(playerWeapon_)), m, s);
    }
}

void CombatWorld::bulletRoom(const BulletView& v, const float head[3], float headYaw, float floor[3], float& yaw) {
    constexpr float kUnits = 70;  // por metro
    yaw = std::atan2(-v.dir[0], v.dir[1]) - headYaw;
    const float c = std::cos(yaw), s = std::sin(yaw), x = head[0] * kUnits, y = -head[2] * kUnits;
    floor[0] = v.pos[0] - (c * x - s * y);
    floor[1] = v.pos[1] - (s * x + c * y);
    floor[2] = v.pos[2] - head[1] * kUnits;
}

void CombatWorld::bulletHome() {
    if (!bulletView_.on) return;
    bulletView_.on = false;
    bulletView_.fade = 1;  // se vuelve en negro, y de ahí se aclara
    bullet_.phase = BulletFlight::kNone;
}

void CombatWorld::bulletCancel() {
    bursts_.stop(bullet_.burst);
    bullet_.burst = 0;
    bulletHome();
    bullet_.phase = BulletFlight::kNone;
}

void CombatWorld::bulletStop(bool land) {
    if (land && bullet_.phase == BulletFlight::kFly) {
        bullet_.phase = BulletFlight::kWatch;  // un misil sigue desde donde se le ve
        VatsPlan p = bullet_.plan;
        const WeaponStats now = playerWeapon_;
        playerWeapon_ = bullet_.weapon;
        vatsLand(p);
        playerWeapon_ = now;
    }
    bulletCancel();
}

void CombatWorld::bulletTick(float dt) {
    BulletFlight& b = bullet_;
    float& fade = bulletView_.fade;
    if (b.phase != BulletFlight::kFly || b.time >= b.stops) bulletView_.tunnel = std::max(0.0f, bulletView_.tunnel - dt / kWiden);
    auto clear = [&] { fade = std::max(0.0f, fade - dt / kFadeIn); };
    if ((b.phase == BulletFlight::kLeave || b.phase == BulletFlight::kFly) && playerWeapon_.formId != b.plan.weapon) bulletStop(true);
    switch (b.phase) {
        case BulletFlight::kNone: clear(); break;
        case BulletFlight::kLeave:
            fade = std::min(1.0f, fade + dt / kFadeOut);
            if (fade < 1) break;
            bulletLaunch();
            bulletPlace();
            break;
        case BulletFlight::kFly:
            clear();
            b.time += dt;
            bulletPlace();
            bursts_.tick(dt * kFireScale);  // el mundo está parado, pero el fogonazo se apaga y el misil deja su estela
            if (b.time < std::max(b.lasts, b.stops)) break;
            bursts_.stop(b.burst);
            b.burst = 0;
            b.phase = BulletFlight::kWatch;
            vatsLand(b.plan);
            if (const Combatant* c = combatant(b.plan.shot.ref); c && c->state == Combatant::kDead)
                vatsTimer_ = std::max(vatsTimer_, kSeeFall);
            break;
        case BulletFlight::kWatch:
            // Quieta, viendo cómo cae, lo que falte para el disparo siguiente o para el final
            if (vatsTimer_ <= kFadeOut * kFireScale) fade = std::min(1.0f, fade + dt / kFadeOut);
            else clear();
            break;
    }
}

}  // namespace f3
