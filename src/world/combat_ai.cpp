// IA de combate: cada personaje de la celda decide en cada fotograma.
//   - Fuera de combate: los agresivos miran de vez en cuando si ven a un enemigo cerca y lo atacan.
//   - Criaturas y armas de cuerpo a cuerpo: acercarse corriendo y golpear (morder) al llegar.
//   - Armas de fuego: acercarse hasta tener al objetivo a tiro y a la vista, y disparar en ráfagas cortas. Cada
//     tanto (CSTY) buscan un sitio cerca donde el objetivo no los vea, esperan y vuelven a asomarse.
//   - Lo que saben entre todos del jugador, dónde lo buscan y cuándo huyen: combat_group.cpp.
#include <algorithm>
#include <cmath>

#include "world/collision.h"
#include "world/combat.h"

namespace f3 {
namespace {

constexpr float kSuppress = 2;  // segundos
constexpr float kBlocked = 0.7f;
constexpr float kStuck = 0.5f;    // con preciseMoves: segundos sin avanzar hasta rodear lo que haya delante
constexpr int kDetours = 3;       // rodeos seguidos sin salir de ahí hasta apartar lo suelto

bool usesMelee(const Combatant& a) { return !a.hasWeapon || a.weapon.melee(); }

// Nadando no se lleva el arma en la mano: ni dispara ni golpea con ella hasta que hace pie
bool handsFull(const Combatant& a) { return a.swimming && a.hasWeapon && !a.weapon.embedded(); }

// A cuánto avanzan las animaciones de moverse que tocan ahora
float strideOf(const Combatant& a, bool run, bool rest) {
    if (!a.anims) return 0;
    if (a.swimming && a.anims->swim) return run && a.anims->swimFast ? a.anims->swimFastSpeed : a.anims->swimSpeed;
    return run ? (rest ? a.anims->runRestSpeed : a.anims->runSpeed) : a.anims->walkRestSpeed;
}

// Las que no se cortan para correr o quedarse quieto (se acaban antes)
bool busyClip(const Combatant& a) {
    switch (a.anim.clip) {
        case kClipAttack:
        case kClipAid:
        case kClipReload: case kClipHit: case kClipEquip: case kClipUnequip: case kClipBlockHit: case kClipGetUp:
            return !a.anim.finished();
        case kClipTaunt:  // encogido, hasta que se mueva
            return a.moveSpeed <= 1 && (a.anim.loop ? a.state == Combatant::kFlee && a.fleeWait > 0 : !a.anim.finished());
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
        const float stride = strideOf(a, true, false);
        float nominal = stride > 10 ? stride : a.creature ? 260.0f : 230.0f;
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
        if (!w.hostileTo(a, CombatWorld::groupOf(ref))) return;
        CombatWorld::Target t = w.targetOf(ref);
        if (!t.valid) return;
        float dx = t.pos[0] - a.pos[0], dy = t.pos[1] - a.pos[1], dz = t.pos[2] - a.pos[2];
        float d2 = dx * dx + dy * dy + dz * dz;
        // Al jugador solo si lo ha detectado (detection.cpp: vista, oído, luz, sigilo); a los demás, si los ve
        if (d2 >= bestD) return;
        if (ref == kHookPlayerRef ? w.detectionLevel(a.ref, kHookPlayerRef) != CombatWorld::kSeen : !w.canSee(a, t.eye)) return;
        bestD = d2;
        best = CombatWorld::groupOf(ref);
    };
    consider(kHookPlayerRef);
    for (int seat = 0; seat < CombatWorld::kGuests; ++seat)
        if (const uint32_t g = CombatWorld::visitorRef(seat); w.targetOf(g).valid) consider(g);
    for (const Combatant& o : w.all())
        if (o.ref != a.ref && !o.off && o.state != Combatant::kDead) consider(o.ref);
    return best;
}

// Radio de agresión (AIDT) de los que no buscan pelea. Como el original: cuando nota dentro a un neutral o enemigo, deja lo
// que hacía, saca el arma, se vuelve hacia él y le avisa; si llega a la mitad del radio lo ataca en el acto, y si sigue
// dentro repite el aviso cada fWarningTimer (5 s) hasta 1 + iGuardWarnings (3) y al plazo siguiente, a los 15 s, lo ataca.
// Para notarlo tiene que detectarlo; ya avisado, solo cuenta la distancia. Si sale, vuelve a lo suyo y se olvida.
// true: está avisando (o acaba de atacar).
bool warnThink(CombatWorld& w, Combatant& a, float dt) {
    const auto g = [&](const char* n, double d) { return float(w.query ? w.query->gameSetting(n, d) : d); };
    const auto asRef = [](uint32_t ref) { return CombatWorld::groupOf(ref); };
    const auto inside = [&](uint32_t ref, float radius, float* d2 = nullptr) {
        const CombatWorld::Target t = w.targetOf(ref);
        if (!t.valid) return false;
        const float dx = t.pos[0] - a.pos[0], dy = t.pos[1] - a.pos[1], dz = t.pos[2] - a.pos[2], d = dx * dx + dy * dy + dz * dz;
        if (d2) *d2 = d;
        if (d >= radius * radius || !w.wary(a, asRef(ref)) || (w.query && w.query->isUnconscious(asRef(ref)))) return false;
        if (const Combatant* o = w.combatant(ref); o && o->state == Combatant::kDown) return false;
        return !w.query || w.query->radiusApplies(a.ref, asRef(ref));
    };
    const bool able = CombatWorld::guards(a) && !a.restrained && !(w.query && (w.query->isTeammate(a.ref) || w.query->gettingUp(a.ref)));
    const uint32_t before = a.warnAt;
    if (a.warnAt && (!able || !inside(a.warnAt, a.aggroRadius))) a.warnAt = 0;
    a.warnScan -= dt;
    if (!a.warnAt && able && a.warnScan <= 0) {
        a.warnScan = 0.2f;  // como la detección del jugador (detection.cpp)
        float best = 0, d2 = 0;
        const auto consider = [&](uint32_t ref) {
            if (!inside(ref, a.aggroRadius, &d2) || (a.warnAt && d2 >= best)) return;
            if (ref == kHookPlayerRef ? w.detectionLevel(a.ref, ref) != CombatWorld::kSeen : !w.canSee(a, w.targetOf(ref).eye)) return;
            best = d2, a.warnAt = ref;
        };
        consider(kHookPlayerRef);
        for (int seat = 0; seat < CombatWorld::kGuests; ++seat) consider(CombatWorld::visitorRef(seat));
        for (const Combatant& o : w.all())
            if (o.ref != a.ref) consider(o.ref);
        a.warnings = 0;
    }
    if (!a.warnAt) {
        if (before) w.playClip(a, kClipIdle, true, 1, 0.3f);  // y de ahí vuelve a lo que hacía
        return false;
    }
    const uint32_t who = asRef(a.warnAt);
    const auto attack = [&] {
        a.warnAt = 0;
        w.beginCombat(a, who);
        return true;
    };
    if (a.warnings) a.warnTime += dt;
    if (inside(a.warnAt, a.aggroRadius * g("fGuardPackageAttackRadiusMult", 0.5))) return attack();
    if (!a.warnings || a.warnTime >= g("fWarningTimer", 5)) {
        if (a.warnings > int(g("iGuardWarnings", 2))) return attack();
        ++a.warnings, a.warnTime = 0;
        w.say("  " + a.edid + " avisa a " + (who == kHookPlayerRef || !w.query ? std::string("jugador") : w.query->editorId(who)) + " (" + std::to_string(a.warnings) + ")");
        if (w.events) w.events->warned(a.ref, who, a.warnings);
    }
    w.drawWeapon(a);
    w.faceTowards(a, w.targetOf(a.warnAt).pos, dt);
    locomotion(w, a, dt);
    return true;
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

// runTo con el ajuste Solid NPCs in Combat encendido
bool runPrecise(CombatWorld& w, Combatant& a, const float to[3], float speed, float dt) {
    float gx, gy;
    const bool path = w.steer(a, to, gx, gy);
    if (path && gx == 0 && gy == 0) {  // en la orilla, sin poder seguir
        w.faceTowards(a, to, dt);
        return false;
    }
    // Lleva un rato sin salir del sitio (contra algo, o yendo y viniendo): lo rodea, primero por un lado y luego por el otro, cada
    // vez más rato. Si ni así, aparta lo suelto que tenga delante
    const float gone = std::hypot(a.pos[0] - a.anchor[0], a.pos[1] - a.anchor[1]);
    if (gone > 90) a.detours = 0;
    if (gone > (a.detours ? 90.0f : 30.0f)) a.anchor[0] = a.pos[0], a.anchor[1] = a.pos[1], a.blockedFor = 0;
    else if (a.detourTime <= 0 && a.pushOn <= 0 && (a.blockedFor += dt) > kStuck) {
        a.blockedFor = a.blockedWait = 0;
        if (path && a.detours >= kDetours) a.detours = 0, a.pushOn = 0.6f;
        else a.detours = a.detours % kDetours + 1, a.detourSide = -a.detourSide, a.detourTime = 0.4f * float(a.detours), a.wayAge = 1;
    }
    a.squeeze = path && std::hypot(gx, gy) < 60, a.running = true;
    const bool moved = w.moveActor(a, gx, gy, speed, dt);
    a.squeeze = a.running = false;
    if (!moved) return false;
    const float ahead[3] = {a.pos[0] + gx, a.pos[1] + gy, a.pos[2]};
    w.faceTowards(a, ahead, dt * 3);
    return true;
}

// Va hacia to corriendo, mirando hacia donde anda. false si no ha podido dar un paso
bool runTo(CombatWorld& w, Combatant& a, const float to[3], float speed, float dt) {
    if (w.preciseMoves) return runPrecise(w, a, to, speed, dt);
    float gx, gy;
    const bool path = w.steer(a, to, gx, gy);
    a.pushOn = std::max(0.0f, a.pushOn - dt);
    if (path && gx == 0 && gy == 0) {  // en la orilla, sin poder seguir
        w.faceTowards(a, to, dt);
        return false;
    }
    if (!w.moveActor(a, gx, gy, speed, dt)) {
        if (path && (a.blockedFor += dt) > kBlocked) a.blockedFor = 0, a.pushOn = 0.6f;
        return false;
    }
    a.blockedFor = 0;
    const float ahead[3] = {a.pos[0] + gx, a.pos[1] + gy, a.pos[2]};
    w.faceTowards(a, ahead, dt * 3);
    return true;
}

float between(CombatWorld& w, const float r[2]) { return r[0] + w.rnd() * std::max(0.0f, r[1] - r[0]); }

}  // namespace

void combatThink(CombatWorld& w, Combatant& a, float dt) {
    a.stateTime += dt;
    a.think -= dt;
    a.wayAge += dt;
    a.attackCd = std::max(0.0f, a.attackCd - dt);
    if (w.preciseMoves) a.pushOn = std::max(0.0f, a.pushOn - dt), a.detourTime = std::max(0.0f, a.detourTime - dt);
    if (a.state != Combatant::kBlock && a.blockTime < 0) a.blockTime = std::min(0.0f, a.blockTime + dt);

    // Inconsciente (esencial): se levanta al rato con algo de salud
    if (a.state == Combatant::kDown) {
        a.warnAt = 0;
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
    if (a.state == Combatant::kDead || (w.query && w.query->isUnconscious(a.ref))) {
        a.warnAt = 0;
        // Un guion lo ha dejado sin sentido con la celda ya cargada: suelta la postura de combate y vuelve a la de la escena
        if (a.state == Combatant::kIdle && a.driven && !a.ragdoll && !w.holsterWeapon(a)) {
            if (a.anim.clip == kClipIdle || a.anim.clip == kClipRest) a.driven = a.anim.blend < 1 || a.anim.flip >= 0;
            else if ((a.anim.clip != kClipHit && a.anim.clip != kClipGetUp) || a.anim.finished()) w.playClip(a, kClipRest, true, 1, 0.3f);
        }
        return;
    }
    if (w.query && a.think <= 0) a.aggression = int(w.query->actorValue(a.ref, 0));  // SetAV Aggression

    uint32_t tref = w.combatTarget(a.ref);
    bool fighting = w.isInCombat(a.ref);

    // Fuera de combate: los agresivos vigilan
    if (fighting) a.warnAt = 0;
    if (!fighting) {
        if (a.state != Combatant::kIdle) {
            a.state = Combatant::kIdle;
            a.blockTime = 0;
            w.playClip(a, kClipIdle, true, 1, 0.3f);
        }
        // Levantándose del suelo: que acabe
        if (a.anim.clip == kClipGetUp && !a.anim.finished()) return;
        if (a.driven && a.anim.clip == kClipGetUp) w.playClip(a, kClipRest, true, 1, 0.3f);
        if ((CombatWorld::guards(a) || a.warnAt) && warnThink(w, a, dt)) return;
        // Guarda el arma (y espera a que acabe); si va andando, las piernas siguen andando por debajo
        if (w.holsterWeapon(a)) {
            if (a.walk > 1 && a.anims) {
                bool run = a.walk > 150;
                float nominal = strideOf(a, run, true);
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
            float nominal = strideOf(a, run, true);
            if (nominal < 10) nominal = run ? 230.0f : 85.0f;
            w.playClip(a, run ? kClipRunRest : kClipWalkRest, true, std::clamp(a.walk / (nominal * a.scale), 0.4f, 2.0f), 0.25f);
            a.moveSpeed = a.walk;
        } else if (a.driven && (a.anim.clip == kClipWalkRest || a.anim.clip == kClipRunRest || a.anim.clip == kClipWalk ||
                                a.anim.clip == kClipRun)) {
            w.playClip(a, kClipRest, true, 1, 0.3f);
        } else if (a.swimming && a.anims && a.anims->swimIdle && a.anim.cur != a.anims->swimIdle) {
            w.playClip(a, kClipRest, true, 1, 0.3f);
        }
        if (a.driven && a.anim.blend >= 1 && a.anim.clip == kClipRest && !a.swimming) {
            if (a.anims && a.anims->swimIdle && a.anim.cur == a.anims->swimIdle) w.playClip(a, kClipRest, true, 1, 0.3f);  // ya hace pie
            else a.driven = false;
        }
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
    if (const uint32_t g = tref == kHookPlayerRef ? w.preferVisitor(a) : 0) tref = g;
    CombatWorld::Target t = w.targetOf(tref);
    if (!t.valid) {
        uint32_t e = lookForEnemy(w, a, 2500);
        if (e) {
            w.beginCombat(a, e);
            const uint32_t g = e == kHookPlayerRef ? w.preferVisitor(a) : 0;
            tref = g ? g : e;
            t = w.targetOf(tref);
        } else {
            w.stopCombat(a.ref);
            // Los del radio de agresión miran ya si hay otro dentro: lo que ven ahora, antes de que dejen de mirar hacia allí
            a.warnScan = 0;
            if (CombatWorld::guards(a)) warnThink(w, a, dt);
            return;
        }
    }
    if (a.restrained) {
        locomotion(w, a, dt);
        return;
    }
    // Un estimulante, o lo que lleve que cure (combat_items.cpp)
    if ((a.state != Combatant::kFlee || a.fleeWait > 0) && a.state != Combatant::kMelee && w.aidThink(a, dt)) return;
    // Elige con qué pelear, según lo lejos que está
    // Para cambiar a una de cuerpo a cuerpo (o a los puños) no se para: va hacia él mientras; con las demás, sí
    const float away = std::hypot(t.pos[0] - a.pos[0], t.pos[1] - a.pos[1]);
    const auto closeIn = [&] {
        if (away < a.radius + t.radius + 50 || !runTo(w, a, t.pos, w.runSpeed(a), dt)) w.faceTowards(a, t.pos, dt);
        locomotion(w, a, dt);
    };
    const bool full = handsFull(a);
    if (full && w.holsterWeapon(a) && a.state == Combatant::kMelee) a.state = Combatant::kChase;
    if (!full && w.chooseArm(a, away, dt)) {
        const auto next = std::find_if(a.arms.begin(), a.arms.end(), [&](const Combatant::Arm& m) { return m.w.formId == a.nextArm; });
        if (next == a.arms.end() || next->w.melee()) closeIn();
        else w.faceTowards(a, t.pos, dt);
        return;
    }
    // Saca el arma antes de nada (mirando al objetivo)
    if (!full && w.drawWeapon(a)) {
        if (usesMelee(a) && a.state != Combatant::kFlee) closeIn();
        else w.faceTowards(a, t.pos, dt);
        return;
    }
    // Una granada: es lo que mejor le va, o para sacarlo de donde se ha escondido
    if (!full && a.state != Combatant::kFlee && a.state != Combatant::kMelee && w.grenadeThink(a, t, dt)) {
        locomotion(w, a, dt);
        return;
    }
    // Recargar no lo para: se sigue moviendo (los brazos recargan, las piernas andan por debajo); solo no dispara
    const bool reloading = a.anim.clip == kClipReload && !a.anim.finished();
    // Acaba de esconderse: los que disparan siguen un par de segundos contra donde estaba (fuego de cobertura)
    const bool suppress = !usesMelee(a) && !a.weapon.thrown() && a.seenOnce && !a.inSight && a.hidden < kSuppress && a.state != Combatant::kFlee &&
                          a.state != Combatant::kCover && !a.weapon.projectile.explosionId;
    // El jugador se les ha perdido a todos (detection.cpp): va a donde lo vieron u oyeron por última vez y, si allí no está,
    // lo busca alrededor hasta que se rinde
    if (tref == kHookPlayerRef && a.state != Combatant::kFlee) {
        float last[3] = {a.pos[0], a.pos[1], a.pos[2]};
        const int lv = w.groupDetection(a, last);
        if (lv != CombatWorld::kSeen && lv != CombatWorld::kLost) {
            w.say("  " + a.edid + " deja de buscar al jugador");
            w.stopCombat(a.ref);
            return;
        }
        if (lv == CombatWorld::kSeen && (a.searching || a.searches)) a.searching = false, a.searches = 0, a.goalTime = 0;
        if (lv == CombatWorld::kLost && !suppress) {
            a.state = Combatant::kChase;
            if (a.immobile) {  // no puede ir: mira hacia donde estaba
                w.faceTowards(a, last, dt);
                locomotion(w, a, dt);
                return;
            }
            const float* to = a.searching ? a.goal : last;
            const bool there = std::hypot(to[0] - a.pos[0], to[1] - a.pos[1]) < 60;
            a.goalTime -= dt;
            if (there || (a.searching && a.goalTime <= 0)) {
                if (!there || a.lookAround <= 0) {
                    a.searching = w.searchSpot(a, last);
                    a.lookAround = 1.0f + w.rnd();
                } else {
                    a.lookAround -= dt;
                    a.yaw += dt * 1.8f;  // allí: mira alrededor
                }
            } else if (!runTo(w, a, to, w.runSpeed(a) * 0.7f, dt)) {
                a.goalTime -= dt * 5;  // no puede pasar: antes lo deja
                if (!a.searching && a.goalTime < -5) a.searching = w.searchSpot(a, last);
            }
            locomotion(w, a, dt);
            return;
        }
    }
    float dx = t.pos[0] - a.pos[0], dy = t.pos[1] - a.pos[1];
    float dist = std::sqrt(dx * dx + dy * dy);
    float gap = dist - a.radius - t.radius;

    // Huir, o volver, según lo que valen los dos bandos (combat_group.cpp)
    if (!a.immobile && w.wantsToFlee(a, CombatWorld::groupOf(tref)) != (a.state == Combatant::kFlee) && a.state != Combatant::kMelee) {
        const bool flee = a.state != Combatant::kFlee;
        a.state = flee ? Combatant::kFlee : Combatant::kChase;
        a.stateTime = a.fleeWait = 0;
        if (flee) w.fleeSpot(a, t);
        w.say("  " + a.edid + (flee ? " huye" : " vuelve a la pelea"));
    }
    if (a.hitStun > 0) {
        w.faceTowards(a, t.pos, dt);
        return;
    }
    if (full && a.state != Combatant::kFlee) {  // hacia él, hasta donde haga pie
        a.state = Combatant::kChase;
        closeIn();
        return;
    }
    switch (a.state) {
        case Combatant::kFlee: {
            a.goalTime -= dt;
            const bool there = std::hypot(a.goal[0] - a.pos[0], a.goal[1] - a.pos[1]) < 60;
            if (!there && a.goalTime > 0 && a.stuckTime < 1) {
                if (runTo(w, a, a.goal, w.runSpeed(a), dt)) a.stuckTime = 0;
                else a.stuckTime += dt;
                break;
            }
            // Allí (o donde se ha quedado): si aún lo ve, a otro sitio; si no, espera y se acaba
            a.fleeWait += dt;
            if (w.query ? a.fleeWait > float(w.query->gameSetting("fCombatFleeWaitTime", 30)) : a.fleeWait > 30) {
                w.stopCombat(a.ref);
                break;
            }
            w.faceTowards(a, t.pos, dt);
            if ((a.lookAround -= dt) <= 0) {
                a.lookAround = 0.5f;
                if (dist < 600 || w.canSee(a, t.eye)) w.fleeSpot(a, t), a.fleeWait = 0;
            }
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
            bool lands = a.anim.progress() >= 0.45f;
            if (a.anims)
                if (const auto it = a.anims->hitTimes.find(a.anim.cur.get()); it != a.anims->hitTimes.end()) lands = a.anim.t >= it->second;
            if (!a.attackHitDone && lands) {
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
            a.goalTime -= dt;
            if (std::hypot(a.goal[0] - a.pos[0], a.goal[1] - a.pos[1]) > 20 && a.goalTime > 0) {
                if (!runTo(w, a, a.goal, w.runSpeed(a), dt)) a.goalTime = 0;
                break;
            }
            a.goalTime = 0;
            w.faceTowards(a, t.pos, dt);
            // A cubierto recarga; lo que espera lo dice su estilo
            if (a.weapon.usesAmmo() && a.rounds < a.weapon.clipSize && !reloading && w.hasRounds(a) && a.waitTime > a.weapon.reloadTime) w.reloadActor(a);
            if ((a.waitTime -= dt) <= 0) {  // asoma otra vez
                a.state = Combatant::kChase;
                a.stateTime = 0;
                a.fireTime = -1;
            }
            break;
        }
        default: {
            if (usesMelee(a)) {
                if (gap > a.meleeReach() || !w.seesTarget(a, t, dt)) {
                    a.state = Combatant::kChase;
                    if (!runTo(w, a, t.pos, w.runSpeed(a), dt)) w.faceTowards(a, t.pos, dt);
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
                float maxR = a.weapon.maxRange > 100 ? a.immobile ? a.weapon.maxRange : std::min(a.weapon.maxRange, 1800.0f) : 1200.0f;
                const bool see = dist <= maxR && w.seesTarget(a, t, dt);  // si no llega, va a acercarse igual
                const bool blind = !see && suppress;
                const float* mark = blind ? a.seenAt : t.pos;
                if (blind) dx = mark[0] - a.pos[0], dy = mark[1] - a.pos[1];
                const bool safe = !see || w.launchSafe(a, t.pos, tref);
                if ((!see && !blind) || dist > maxR) {
                    a.state = Combatant::kChase;
                    if (!runTo(w, a, t.pos, w.runSpeed(a), dt) && a.immobile) w.faceTowards(a, t.pos, dt);
                } else if (!a.immobile && (dist < 120 || (!safe && dist < 1200))) {
                    w.moveActor(a, -dx, -dy, w.runSpeed(a) * 0.5f, dt);  // demasiado cerca: un paso atrás
                    w.faceTowards(a, t.pos, dt);
                } else {
                    a.state = Combatant::kShoot;
                    w.faceTowards(a, mark, dt);
                    float facing = std::remainder(std::atan2(dx, dy) - a.yaw, 6.2831853f);
                    // Entre ráfagas, a veces un paso de lado
                    const auto sidestep = [&] {
                        if (w.rnd() >= 0.5f) return;
                        a.strafeTime = 0.5f + w.rnd() * 0.6f;
                        a.strafeSide = w.rnd() < 0.5f ? -1.0f : 1.0f;
                    };
                    if (a.weapon.thrown()) {
                        // Con una granada en la mano: ya la lanza grenadeThink
                    } else if (a.weapon.usesAmmo() && a.rounds <= 0 && !reloading && !w.hasRounds(a)) {
                        a.armTime = 0;  // sin munición: otra arma, y si no hay, a puñetazos
                    } else if (a.weapon.usesAmmo() && a.rounds <= 0 && !reloading) {
                        w.reloadActor(a);
                        a.burst = 0;
                        sidestep();  // mientras recarga no dispara: como entre ráfagas
                    } else if (!reloading && safe && a.attackCd <= 0 && std::fabs(facing) < 0.3f) {
                        // Animación de disparo (el retroceso) y el tiro al empezarla
                        w.playClip(a, kClipAttack, false, a.weapon.attackMult, 0.05f, true);
                        if (blind) {
                            const float at[3] = {mark[0], mark[1], mark[2] + 80};
                            w.shoot(a, a.weapon, 0, at);
                        } else {
                            w.rangedShot(a, tref);
                        }
                        w.spendRounds(a);
                        if (++a.burst >= 3) {
                            a.burst = 0;
                            a.attackCd = 1.2f + w.rnd();
                            sidestep();
                        } else {
                            a.attackCd = std::max(0.35f, a.weapon.shotInterval() * 2.5f);
                        }
                        // Tiro a tiro, las criaturas no disparan otra vez hasta acabar la animación (la torreta y la ametralladora, sí)
                        if (a.creature && !a.weapon.automatic() && a.anim.cur) a.attackCd = std::max(a.attackCd, (a.anim.cur->duration - a.anim.t) / std::max(0.1f, a.anim.rate));
                    } else if (a.strafeTime > 0) {
                        a.strafeTime -= dt;
                        // A la derecha de donde mira: (cos yaw, -sin yaw)
                        float sx = std::cos(a.yaw) * a.strafeSide, sy = -std::sin(a.yaw) * a.strafeSide;
                        if (!w.moveActor(a, sx, sy, w.runSpeed(a) * 0.45f, dt)) a.strafeTime = 0;
                    }
                    // Dispara lo que dice su estilo y se pone a cubierto, si le toca y hay dónde
                    if (a.fireTime < 0) a.fireTime = between(w, a.fireFor);
                    if ((a.fireTime -= dt) <= 0) {
                        a.fireTime = -1;
                        if (!a.immobile && w.rnd() < a.coverChance && w.coverSpot(a, t)) {
                            a.state = Combatant::kCover;
                            a.stateTime = 0;
                            a.waitTime = between(w, a.coverWait);
                            w.say("  " + a.edid + " se pone a cubierto");
                        }
                    }
                }
            }
            break;
        }
    }
    locomotion(w, a, dt);
}

}  // namespace f3
