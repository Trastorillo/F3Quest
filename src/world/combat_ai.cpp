// IA de combate: cada personaje de la celda decide en cada fotograma.
//   - Fuera de combate: los agresivos miran de vez en cuando si ven a un enemigo cerca y lo atacan.
//   - Criaturas y armas de cuerpo a cuerpo: acercarse corriendo y golpear (morder) al llegar.
//   - Armas de fuego: acercarse hasta tener al objetivo a tiro y a la vista, y disparar en ráfagas cortas; con poca
//     salud buscan un sitio cerca donde el objetivo no los vea, esperan y vuelven a asomarse.
//   - Huyen si la salud baja de lo que aguanta su confianza (cobarde, prudente, normal, valiente, temerario).
#include <algorithm>
#include <cmath>

#include "world/collision.h"
#include "world/combat.h"

namespace f3 {
namespace {

float fleeThreshold(int confidence) {
    static const float k[] = {1.01f, 0.5f, 0.3f, 0.1f, 0.0f};
    return k[std::clamp(confidence, 0, 4)];
}

bool usesMelee(const Combatant& a) { return a.creature || !a.hasWeapon || a.weapon.melee(); }

// Las que no se cortan para correr o quedarse quieto (se acaban antes)
bool busyClip(const Combatant& a) {
    switch (a.anim.clip) {
        case kClipAttack:
        case kClipReload: case kClipHit: case kClipEquip: case kClipUnequip: case kClipBlockHit: case kClipGetUp:
            return !a.anim.finished();
        default:
            return false;
    }
}

// Anima según lo que hace: correr (hacia delante, de lado o hacia atrás según hacia dónde va respecto a donde mira),
// girar si se da la vuelta sin moverse, o el reposo de combate
void locomotion(CombatWorld& w, Combatant& a, float dt) {
    const bool busy = busyClip(a);
    if (busy && a.state == Combatant::kDead) return;
    if (!busy && a.state == Combatant::kBlock) {
        w.playClip(a, a.anims && a.anims->block ? kClipBlock : kClipIdle, true, 1, 0.12f);
        return;
    }
    if (a.moveSpeed > 1) {
        float nominal = a.anims && a.anims->runSpeed > 10 ? a.anims->runSpeed : a.creature ? 260.0f : 230.0f;
        float rate = std::clamp(a.moveSpeed / (nominal * a.scale), 0.5f, 2.0f);
        // Hacia dónde va respecto a donde mira: adelante, atrás, derecha o izquierda
        float f = a.moveDir[0] * std::sin(a.yaw) + a.moveDir[1] * std::cos(a.yaw);
        float r = a.moveDir[0] * std::cos(a.yaw) - a.moveDir[1] * std::sin(a.yaw);
        int clip = kClipRun;
        if (f < -0.7f && a.anims && a.anims->back) clip = kClipBack;
        else if (std::fabs(r) > 0.7f && a.anims && (r > 0 ? a.anims->right : a.anims->left)) clip = r > 0 ? kClipRight : kClipLeft;
        // Con una acción encima (recarga, disparo, sacar el arma, golpe): las piernas siguen corriendo por debajo
        if (busy) w.playBase(a, clip, rate);
        else w.playClip(a, clip, true, rate, 0.15f);
        return;
    }
    if (busy) {
        w.playBase(a, -1);
        return;
    }
    // Girando en el sitio (yaw crece hacia la derecha)
    float turn = dt > 0 ? std::remainder(a.yaw - a.yawBefore, 6.2831853f) / dt : 0;
    if (std::fabs(turn) > 1.2f && a.anims && (turn > 0 ? a.anims->turnRight : a.anims->turnLeft)) {
        w.playClip(a, turn > 0 ? kClipTurnRight : kClipTurnLeft, true, 1, 0.15f);
        return;
    }
    // Recién girado: sigue con el giro un momento si ya iba (evita parpadeos entre giro y reposo)
    if ((a.anim.clip == kClipTurnLeft || a.anim.clip == kClipTurnRight) && std::fabs(turn) > 0.3f) return;
    w.playClip(a, kClipIdle, true, 1, 0.25f);
}

// Busca un enemigo que vea (el jugador o otro personaje). 0 si ninguno.
uint32_t lookForEnemy(CombatWorld& w, Combatant& a, float range) {
    uint32_t best = 0;
    float bestD = range * range;
    auto consider = [&](uint32_t ref) {
        if (!w.hostileTo(a, ref)) return;
        CombatWorld::Target t = w.targetOf(ref);
        if (!t.valid) return;
        float dx = t.pos[0] - a.pos[0], dy = t.pos[1] - a.pos[1], dz = t.pos[2] - a.pos[2];
        float d2 = dx * dx + dy * dy + dz * dz;
        // Al jugador solo si lo ha detectado (detection.cpp: vista, oído, luz, sigilo); a los demás, si los ve
        if (d2 >= bestD) return;
        if (ref == kHookPlayerRef ? w.detectionLevel(a.ref, kHookPlayerRef) != CombatWorld::kSeen : !w.canSee(a, t.eye)) return;
        bestD = d2;
        best = ref;
    };
    consider(kHookPlayerRef);
    for (const Combatant& o : w.all())
        if (o.ref != a.ref && !o.off && o.state != Combatant::kDead) consider(o.ref);
    return best;
}

// Compañero del jugador: el más cercano que luche contra el jugador (o al que el jugador ha atacado). 0 si ninguno.
uint32_t playerEnemy(CombatWorld& w, Combatant& a, float range) {
    uint32_t best = 0;
    float bestD = range * range;
    for (const Combatant& o : w.all()) {
        if (o.ref == a.ref || o.off || o.state == Combatant::kDead) continue;
        if (w.combatTarget(o.ref) != kHookPlayerRef && !o.grudges.count(kHookPlayerRef)) continue;
        if (w.query && w.query->isTeammate(o.ref)) continue;
        const float dx = o.pos[0] - a.pos[0], dy = o.pos[1] - a.pos[1], dz = o.pos[2] - a.pos[2];
        const float d2 = dx * dx + dy * dy + dz * dz;
        if (d2 < bestD) bestD = d2, best = o.ref;
    }
    return best;
}

// Un sitio cerca (150-320 unidades) donde el objetivo no lo vea
bool findCover(CombatWorld& w, Combatant& a, const CombatWorld::Target& t, float out[3]) {
    for (int i = 0; i < 12; ++i) {
        float ang = w.rnd() * 6.2831853f, r = 150 + w.rnd() * 170;
        float p[3] = {a.pos[0] + std::sin(ang) * r, a.pos[1] + std::cos(ang) * r, a.pos[2] + a.height * 0.8f};
        // Que se pueda llegar en línea recta y que el objetivo no vea el sitio
        float to[3] = {p[0], p[1], a.pos[2] + a.height * 0.5f};
        if (!w.canSee(a, to)) continue;
        Combatant probe = a;
        probe.pos[0] = p[0];
        probe.pos[1] = p[1];
        if (w.canSee(probe, t.eye)) continue;
        out[0] = p[0];
        out[1] = p[1];
        out[2] = a.pos[2];
        return true;
    }
    return false;
}

}  // namespace

void combatThink(CombatWorld& w, Combatant& a, float dt) {
    a.stateTime += dt;
    a.think -= dt;
    a.attackCd = std::max(0.0f, a.attackCd - dt);
    if (a.state != Combatant::kBlock && a.blockTime < 0) a.blockTime = std::min(0.0f, a.blockTime + dt);

    // Inconsciente (esencial): se levanta al rato con algo de salud
    if (a.state == Combatant::kDown) {
        a.downTime -= dt;
        if (a.downTime <= 0) {
            if (a.health <= 0) w.setHealth(a.ref, a.maxHealth * 0.5f);  // esencial que vuelve en sí
            a.state = Combatant::kIdle;
            a.anim.deathFixed = false;
            // Se levanta con la animación de la caída hacia delante (si cayó con una); si no, mezcla al reposo
            if (a.anim.clip == kClipDeath && a.anim.reverse) w.playClip(a, kClipGetUp, false, 1, 0.1f);
            else w.playClip(a, kClipIdle, true, 1, 0.6f);
            w.say("  " + a.edid + " vuelve en sí");
        }
        return;
    }
    if (a.state == Combatant::kDead || (w.query && w.query->isUnconscious(a.ref))) return;
    if (w.query && a.think <= 0) a.aggression = int(w.query->actorValue(a.ref, 0));  // SetAV Aggression

    uint32_t tref = w.combatTarget(a.ref);
    bool fighting = w.isInCombat(a.ref);

    // Fuera de combate: los agresivos vigilan
    if (!fighting) {
        if (a.state != Combatant::kIdle) {
            a.state = Combatant::kIdle;
            a.blockTime = 0;
            w.playClip(a, kClipIdle, true, 1, 0.3f);
        }
        // Levantándose del suelo: que acabe
        if (a.anim.clip == kClipGetUp && !a.anim.finished()) return;
        if (a.driven && a.anim.clip == kClipGetUp) w.playClip(a, kClipRest, true, 1, 0.3f);
        // Guarda el arma (y espera a que acabe); si va andando, las piernas siguen andando por debajo
        if (w.holsterWeapon(a)) {
            if (a.walk > 1 && a.anims) {
                bool run = a.walk > 150;
                float nominal = run ? a.anims->runRestSpeed : a.anims->walkRestSpeed;
                if (nominal < 10) nominal = run ? 230.0f : 85.0f;
                w.playBase(a, run ? kClipRunRest : kClipWalkRest, std::clamp(a.walk / (nominal * a.scale), 0.4f, 2.0f));
            } else {
                w.playBase(a, -1);
            }
            return;
        }
        if (a.driven && a.anim.clip == kClipUnequip) w.playClip(a, kClipRest, true, 1, 0.3f);
        // Anda por un paquete de IA: animación de andar o correr a su velocidad, con el arma guardada
        if (a.walk > 1 && a.anims) {
            bool run = a.walk > 150;
            float nominal = run ? a.anims->runRestSpeed : a.anims->walkRestSpeed;
            if (nominal < 10) nominal = run ? 230.0f : 85.0f;
            w.playClip(a, run ? kClipRunRest : kClipWalkRest, true, std::clamp(a.walk / (nominal * a.scale), 0.4f, 2.0f), 0.25f);
            a.moveSpeed = a.walk;
        } else if (a.driven && (a.anim.clip == kClipWalkRest || a.anim.clip == kClipRunRest || a.anim.clip == kClipWalk ||
                                a.anim.clip == kClipRun)) {
            w.playClip(a, kClipRest, true, 1, 0.3f);
        }
        if (a.driven && a.anim.blend >= 1 && a.anim.clip == kClipRest) a.driven = false;
        // Vuelve a manos del reposo de la escena cuando acaba de mezclar
        if (a.driven && a.anim.blend >= 1 && a.anim.clip == kClipIdle && a.anim.flip < 0) a.driven = false;
        // Compañero: a por quien luche contra el jugador, aunque no sea agresivo
        if (!a.restrained && a.think <= 0 && w.query && w.query->isTeammate(a.ref))
            if (uint32_t e = playerEnemy(w, a, 3000)) {
                a.think = 0.4f + w.rnd() * 0.3f;
                w.say("  " + a.edid + " ayuda al jugador");
                w.beginCombat(a, e);
                return;
            }
        if (a.aggression > 0 && !a.restrained && a.think <= 0) {
            a.think = 0.4f + w.rnd() * 0.3f;
            float range = std::max(a.aggroRadius, a.alert ? 2500.0f : 1000.0f);
            // Al jugador lo busca en todo lo que alcanza la detección (lo que lo deja verlo ya lo dice ella)
            if (w.detectionLevel(a.ref, kHookPlayerRef) == CombatWorld::kSeen) range = std::max(range, 6000.0f);
            if (uint32_t e = lookForEnemy(w, a, range)) {
                w.beginCombat(a, e);
                return;
            }
        }
        // Lo ha notado (un ruido, una sombra) y le es hostil: se vuelve hacia allí, quieto, a mirar
        if (a.aggression > 0 && !a.restrained && a.walk <= 1 && !(w.query && w.query->gettingUp(a.ref)) && w.hostileTo(a, kHookPlayerRef)) {
            const int lv = w.detectionLevel(a.ref, kHookPlayerRef);
            float last[3];
            if ((lv == CombatWorld::kNoticed || lv == CombatWorld::kLost) && w.lastKnown(a.ref, last)) w.faceTowards(a, last, dt);
        }
        return;
    }

    // En un asiento, primero se levanta: su postura es la del asiento, no la del combate
    if (w.query && w.query->gettingUp(a.ref)) {
        a.driven = false;
        return;
    }

    // Objetivo: si murió o desapareció, otro que vea; si no hay, se acaba el combate
    CombatWorld::Target t = w.targetOf(tref);
    if (!t.valid) {
        uint32_t e = lookForEnemy(w, a, 2500);
        if (e) {
            w.beginCombat(a, e);
            t = w.targetOf(e);
            tref = e;
        } else {
            w.stopCombat(a.ref);
            return;
        }
    }
    if (a.restrained) {
        locomotion(w, a, dt);
        return;
    }
    // Elige con qué pelear, según lo lejos que está
    if (w.chooseArm(a, std::hypot(t.pos[0] - a.pos[0], t.pos[1] - a.pos[1]), dt)) {
        w.faceTowards(a, t.pos, dt);
        return;
    }
    // Saca el arma antes de nada (mirando al objetivo)
    if (w.drawWeapon(a)) {
        w.faceTowards(a, t.pos, dt);
        return;
    }
    // Recargar no lo para: se sigue moviendo (los brazos recargan, las piernas andan por debajo); solo no dispara
    const bool reloading = a.anim.clip == kClipReload && !a.anim.finished();
    // El jugador se le ha perdido (detection.cpp): va a donde lo vio u oyó por última vez y, si allí no está, se rinde
    if (tref == kHookPlayerRef && a.state != Combatant::kFlee) {
        const int lv = w.detectionLevel(a.ref, kHookPlayerRef);
        float last[3];
        if (lv != CombatWorld::kSeen && lv != CombatWorld::kLost) {
            w.say("  " + a.edid + " deja de buscar al jugador");
            w.stopCombat(a.ref);
            return;
        }
        if (lv == CombatWorld::kLost && w.lastKnown(a.ref, last)) {
            float lx = last[0] - a.pos[0], ly = last[1] - a.pos[1];
            if (lx * lx + ly * ly > 60 * 60) {
                a.state = Combatant::kChase;
                float gx, gy;
                w.steer(a, last, gx, gy);
                if (w.moveActor(a, gx, gy, w.runSpeed(a) * 0.7f, dt)) {
                    float ahead[3] = {a.pos[0] + gx, a.pos[1] + gy, a.pos[2]};
                    w.faceTowards(a, ahead, dt * 3);
                }
            } else {
                a.yaw += dt * 1.2f;  // allí: mira alrededor
            }
            locomotion(w, a, dt);
            return;
        }
    }
    float dx = t.pos[0] - a.pos[0], dy = t.pos[1] - a.pos[1];
    float dist = std::sqrt(dx * dx + dy * dy);
    float gap = dist - a.radius - t.radius;

    // Huir
    float hp = a.health / std::max(1.0f, a.maxHealth);
    if (hp < fleeThreshold(a.confidence) && a.state != Combatant::kFlee) {
        a.state = Combatant::kFlee;
        a.stateTime = 0;
        w.say("  " + a.edid + " huye");
    }
    if (a.hitStun > 0) {
        w.faceTowards(a, t.pos, dt);
        return;
    }
    switch (a.state) {
        case Combatant::kFlee: {
            if (w.moveActor(a, -dx, -dy, w.runSpeed(a), dt)) a.yaw = std::atan2(-dx, -dy);
            if (a.stateTime > 8 && dist > 1200) w.stopCombat(a.ref);
            break;
        }
        case Combatant::kBlock: {
            // Se cubre mientras el jugador da golpes cerca; luego vuelve a atacar
            w.faceTowards(a, t.pos, dt);
            a.blockTime -= dt;
            if (a.blockTime <= 0) {
                a.state = Combatant::kChase;
                a.attackCd = std::min(a.attackCd, 0.15f);  // contraataca enseguida
                a.blockTime = -1.0f;                        // y tarda un poco en volver a cubrirse
            }
            break;
        }
        case Combatant::kMelee: {
            w.faceTowards(a, t.pos, dt);
            float p = a.anim.progress();
            if (!a.attackHitDone && p >= 0.45f) {
                a.attackHitDone = true;
                w.meleeStrike(a, tref);
            }
            if (a.anim.finished() || a.anim.clip != kClipAttack) {
                a.state = Combatant::kChase;
                a.attackCd = (a.creature ? 0.5f : 0.7f) + w.rnd() * 0.6f;
            }
            break;
        }
        case Combatant::kCover: {
            float gx = a.goal[0] - a.pos[0], gy = a.goal[1] - a.pos[1];
            if (gx * gx + gy * gy > 20 * 20 && a.stateTime < 4) {
                w.steer(a, a.goal, gx, gy);
                if (w.moveActor(a, gx, gy, w.runSpeed(a), dt)) a.yaw = std::atan2(gx, gy);
            } else {
                w.faceTowards(a, t.pos, dt);
                if (a.stateTime > 3.0f + w.rnd() * 0.02f) {  // asoma otra vez
                    a.state = Combatant::kChase;
                    a.stateTime = 0;
                }
            }
            break;
        }
        default: {
            if (usesMelee(a)) {
                float reach = (a.creature ? 30.0f : 50.0f * (a.hasWeapon ? a.weapon.reach : 1.0f));
                bool see = w.canSee(a, t.eye);
                if (gap > reach || !see) {
                    a.state = Combatant::kChase;
                    float gx, gy;
                    w.steer(a, t.pos, gx, gy);
                    if (w.moveActor(a, gx, gy, w.runSpeed(a), dt)) {
                        float ahead[3] = {a.pos[0] + gx, a.pos[1] + gy, a.pos[2]};
                        w.faceTowards(a, ahead, dt * 3);
                    } else w.faceTowards(a, t.pos, dt);
                } else {
                    w.faceTowards(a, t.pos, dt);
                    // El jugador lanza un golpe: los que pelean con arma de cuerpo a cuerpo a veces se cubren
                    if (tref == kHookPlayerRef && w.playerSwinging() && a.anims && a.anims->block && a.blockTime >= 0 &&
                        w.rnd() < 0.55f) {
                        a.state = Combatant::kBlock;
                        a.stateTime = 0;
                        a.blockTime = 0.6f + w.rnd() * 0.5f;
                        break;
                    }
                    if (a.attackCd <= 0) {
                        a.state = Combatant::kMelee;
                        a.stateTime = 0;
                        a.attackHitDone = false;
                        w.playClip(a, kClipAttack, false, a.hasWeapon ? a.weapon.attackMult : 1.0f, 0.1f);
                        if (a.soundAttack) w.sound(a.soundAttack, a.pos);
                        else if (a.hasWeapon) w.sound(a.weapon.soundSwingOrEmpty, a.pos);
                        return;
                    }
                }
            } else {
                // Arma de fuego
                float maxR = a.weapon.maxRange > 100 ? std::min(a.weapon.maxRange, 1800.0f) : 1200.0f;
                bool see = w.canSee(a, t.eye);
                if (!see || dist > maxR) {
                    a.state = Combatant::kChase;
                    float gx, gy;
                    w.steer(a, t.pos, gx, gy);
                    if (w.moveActor(a, gx, gy, w.runSpeed(a), dt)) {
                        float ahead[3] = {a.pos[0] + gx, a.pos[1] + gy, a.pos[2]};
                        w.faceTowards(a, ahead, dt * 3);
                    }
                } else if (dist < 120) {
                    w.moveActor(a, -dx, -dy, w.runSpeed(a) * 0.5f, dt);  // demasiado cerca: un paso atrás
                    w.faceTowards(a, t.pos, dt);
                } else {
                    a.state = Combatant::kShoot;
                    w.faceTowards(a, t.pos, dt);
                    float facing = std::remainder(std::atan2(dx, dy) - a.yaw, 6.2831853f);
                    // Entre ráfagas, a veces un paso de lado
                    const auto sidestep = [&] {
                        if (w.rnd() >= 0.5f) return;
                        a.strafeTime = 0.5f + w.rnd() * 0.6f;
                        a.strafeSide = w.rnd() < 0.5f ? -1.0f : 1.0f;
                    };
                    if (a.weapon.usesAmmo() && a.rounds <= 0 && !reloading) {
                        w.reloadActor(a);
                        a.burst = 0;
                        sidestep();  // mientras recarga no dispara: como entre ráfagas
                    } else if (!reloading && a.attackCd <= 0 && std::fabs(facing) < 0.3f) {
                        // Animación de disparo (el retroceso) y el tiro al empezarla
                        w.playClip(a, kClipAttack, false, a.weapon.attackMult, 0.05f, true);
                        w.rangedShot(a, tref);
                        a.rounds -= std::max<int>(1, a.weapon.ammoUse);
                        if (++a.burst >= 3) {
                            a.burst = 0;
                            a.attackCd = 1.2f + w.rnd();
                            sidestep();
                        } else {
                            a.attackCd = std::max(0.35f, a.weapon.shotInterval() * 2.5f);
                        }
                    } else if (a.strafeTime > 0) {
                        a.strafeTime -= dt;
                        // A la derecha de donde mira: (cos yaw, -sin yaw)
                        float sx = std::cos(a.yaw) * a.strafeSide, sy = -std::sin(a.yaw) * a.strafeSide;
                        if (!w.moveActor(a, sx, sy, w.runSpeed(a) * 0.45f, dt)) a.strafeTime = 0;
                    }
                    // Con poca salud, a cubierto un rato
                    if (hp < 0.5f && a.stateTime > 2.5f && w.rnd() < dt * 0.8f && findCover(w, a, t, a.goal)) {
                        a.state = Combatant::kCover;
                        a.stateTime = 0;
                        w.say("  " + a.edid + " se pone a cubierto");
                    }
                }
            }
            break;
        }
    }
    locomotion(w, a, dt);
}

}  // namespace f3
