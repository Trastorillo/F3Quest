// Detección y sigilo: qué sabe cada personaje del jugador (CombatWorld, ver combat.h "Detección").
//
// Cada personaje lleva un medidor de sospecha hacia el jugador que sube con lo que ve y oye y baja solo. Según el
// medidor y si lo tiene a la vista queda en uno de cuatro estados, los del juego: no lo ha visto (OCULTO), lo ha
// notado (ATENCIÓN: se gira hacia donde lo oyó), lo ve (PELIGRO) o lo ha perdido de vista después de verlo (va a
// buscarlo donde lo vio por última vez y al rato se rinde).
//
// Lo que cuenta (los números que hay en el ESM salen de sus GMST, el resto es nuestro):
//   - Vista: el cono de su mirada, línea de vista hasta la cabeza o el pecho del jugador, distancia hasta
//     fSneakMaxDistance (por fSneakExteriorDistanceMult fuera), la luz que le da al jugador (fSneakLightMult),
//     si anda o corre (fSneakRunningMult), su Percepción. Invisibilidad la anula y Camaleón la reduce.
//   - Oído: pasos (más fuertes corriendo, más flojos agachado, con las botas: fSneakBootWeightBase/Mult), que a
//     través de paredes llegan muy apagados (fSneakSoundLosMult); disparos y explosiones (makeNoise), que se oyen
//     lejos y también tras las paredes.
//   - Agachado: el jugador resta su habilidad de Sigilo (fSneakSkillMult) y fSneakBaseValue. De pie, quien lo
//     tiene delante con luz lo ve enseguida.
#include "world/combat.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "world/effects.h"
#include "world/player_stats.h"

namespace f3 {

namespace {

constexpr float kTwoPi = 6.2831853f;
constexpr float kNoticeAt = 25;    // medidor: lo nota
constexpr float kSeeAt = 100;      // lo ve
constexpr float kMeterMax = 140;
constexpr float kGiveUp = 18;      // segundos buscándolo antes de rendirse
constexpr float kThinkEvery = 0.2f;

float lum(const float c[3]) { return 0.3f * c[0] + 0.59f * c[1] + 0.11f * c[2]; }

}  // namespace

float CombatWorld::lightAt(const float p[3]) const {
    // Luz que le llega a un punto: la de la escena más cercana (ambiente, sol o luz direccional y luces puntuales)
    float best = 0;
    bool any = false;
    for (const Area& ar : areas_) {
        const CellScene& sc = *ar.scene;
        float c[3];
        for (int k = 0; k < 3; ++k) c[k] = sc.ambient[k] + sc.directional[k] * std::max(0.0f, sc.directionalDir[2]) * 0.8f;
        const auto add = [&](const PointLight& L) {
            float d[3] = {L.pos[0] - p[0], L.pos[1] - p[1], L.pos[2] - p[2]};
            float d2 = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
            float att = 1.0f - d2 / (L.radius * L.radius);
            if (att <= 0) return;
            for (int k = 0; k < 3; ++k) c[k] += L.color[k] * att * 0.7f;
        };
        for (const PointLight& L : sc.lights) add(L);
        if (const PointLight* lamp = bursts_.lamp()) add(*lamp);  // con la luz del Pip-Boy se le ve más
        best = std::max(best, std::pow(std::max(0.0f, lum(c)), 1 / 2.2f));  // la escena va en lineal: a lo que se ve
        any = true;
    }
    return any ? std::clamp(best, 0.0f, 1.5f) : 0.5f;
}

void CombatWorld::makeNoise(const float pos[3], float loudness, float range) {
    Noise n;
    std::memcpy(n.pos, pos, sizeof(n.pos));
    n.loud = loudness;
    n.range = range;
    noises_.push_back(n);
}

float CombatWorld::detectScore(const Combatant& a, bool& sight, bool& heard) const {
    sight = heard = false;
    const float* feet = input_.feet;
    const float dx = feet[0] - a.pos[0], dy = feet[1] - a.pos[1], dz = feet[2] - a.pos[2];
    const float d = std::sqrt(dx * dx + dy * dy + dz * dz);
    auto g = [&](const char* name, double def) { return float(query ? query->gameSetting(name, def) : def); };
    const float maxD = g("fSneakMaxDistance", 2500) * (exterior_ ? g("fSneakExteriorDistanceMult", 2) : 1.0f);
    const bool sneaking = query && query->playerSneaking();
    const float per = query ? float(query->actorValue(a.ref, av::Perception)) : 5;
    const float sneakSkill = query ? float(query->actorValue(kHookPlayerRef, av::Sneak)) : 15;
    // Movimiento del jugador: quieto, andando o corriendo
    const float moveF = playerSpeed_ < 15 ? 0.7f : (input_.running || playerSpeed_ > 260) && !(sneaking && quietRun_) ? g("fSneakRunningMult", 1.5) : 1.0f;
    float score = 0;
    if (d < maxD) {
        const float distF = 1 - d / maxD;
        // Vista: delante (±95º del todo, hasta ±135º de reojo), sin pared por medio
        float ang = std::fabs(std::remainder(std::atan2(dx, dy) - a.yaw, kTwoPi));
        float coneF = ang < 1.66f ? 1.0f : ang < 2.36f ? 0.4f : 0.0f;
        if (a.state != Combatant::kIdle) coneF = std::max(coneF, 0.6f);  // en guardia mira a todos lados
        const float invis = query ? float(query->actorValue(kHookPlayerRef, av::Invisibility)) : 0;
        const float cham = query ? float(query->actorValue(kHookPlayerRef, av::Chameleon)) : 0;
        if (invis > 0) coneF = 0;
        if (coneF > 0) {
            float e[3];
            eyeOf(a, e);
            float chest[3] = {feet[0], feet[1], feet[2] + (input_.eye[2] - feet[2]) * 0.6f};
            if (clearLine(e, input_.eye) || clearLine(e, chest)) {
                const float lightF = std::clamp(playerLight_ * g("fSneakLightMult", 1.4), 0.08f, 1.4f);
                float s = (60 + 6 * per) * distF * lightF * moveF * coneF;
                if (d < 350) s += 40 * (1 - d / 350) * coneF;  // muy cerca se ve aunque haya poca luz
                s *= 1 - std::clamp(cham, 0.0f, 100.0f) / 100;
                if (!sneaking) s += 60 * coneF * (cham > 0 ? 0.3f : 1.0f);
                score = s;
                sight = true;
            }
        }
        // Oído: los pasos
        if (playerSpeed_ >= 15) {
            float e[3], ear[3] = {feet[0], feet[1], feet[2] + 10};
            eyeOf(a, e);
            const float boots = g("fSneakBootWeightBase", 12) * g("fSneakBootWeightMult", 0.5) / 6;  // 1 con los de serie
            float h = 40 * moveF * boots * distF * distF * (sneaking ? 0.5f : 1.0f) * (0.6f + per / 12.5f);
            if (!clearLine(e, ear)) h *= g("fSneakSoundLosMult", 0.1);
            if (h > 3) heard = true;
            score = std::max(score, h);
        }
    }
    // Ruidos (disparos, explosiones): se oyen aunque no estén delante; las paredes los apagan a la mitad
    for (const Noise& n : noises_) {
        float nx = n.pos[0] - a.pos[0], ny = n.pos[1] - a.pos[1], nz = n.pos[2] - a.pos[2];
        float nd = std::sqrt(nx * nx + ny * ny + nz * nz);
        if (nd >= n.range) continue;
        float e[3];
        eyeOf(a, e);
        float h = n.loud * (1 - nd / n.range) * g("fSneakActionMult", 2);
        if (!clearLine(e, n.pos)) h *= 0.5f;
        if (h > 3) heard = true;
        score = std::max(score, h);
    }
    if (sneaking) score += g("fSneakBaseValue", -35) - sneakSkill * g("fSneakSkillMult", 0.5);
    return score;
}

void CombatWorld::updateDetection(float dt) {
    // Velocidad del jugador (por sus pies) y luz donde está
    if (havePrevFeet_ && dt > 0) {
        float dx = input_.feet[0] - prevFeet_[0], dy = input_.feet[1] - prevFeet_[1];
        float v = std::sqrt(dx * dx + dy * dy) / dt;
        if (v > 1500) v = 0;  // un salto de sitio (puerta, teletransporte)
        playerSpeed_ += (v - playerSpeed_) * std::min(1.0f, dt * 5);
    }
    std::memcpy(prevFeet_, input_.feet, sizeof(prevFeet_));
    havePrevFeet_ = haveInput_;
    if (!haveInput_) return;
    if (!actors_.empty()) {
        const Combatant& a = actors_[senseNext_++ % actors_.size()];
        if (playerSenses(a)) sensed_.insert(a.ref);
        else sensed_.erase(a.ref);
    }
    detectTimer_ += dt;
    const bool round = detectTimer_ >= kThinkEvery;
    if (round) {
        detectTimer_ = 0;
        float head[3] = {input_.feet[0], input_.feet[1], input_.feet[2] + 50};
        playerLight_ = lightOverride_ >= 0 ? lightOverride_ : lightAt(head);
        quietRun_ = actors && actors->perkEntry(entry::SilentRunning, 0) > 0;
    }
    // Cada uno mira cada 0,2 s, pero repartidos: todos a la vez eran 5 ms de golpe en el PC con 36 en el Yermo
    for (Combatant& a : actors_) {
        a.senseTime += dt;
        if (a.senseTime < kThinkEvery) continue;
        const float step = a.senseTime;
        a.senseTime = 0;
        if (a.off || a.state == Combatant::kDead || a.state == Combatant::kDown || a.restrained ||
            (query && query->isUnconscious(a.ref)) || (query && query->isTeammate(a.ref))) {
            aware_.erase(a.ref);
            continue;
        }
        Awareness& w = aware_[a.ref];
        bool sight = false, heard = false;
        float score = detectScore(a, sight, heard);
        // Ya peleando con el jugador y viéndolo: lo ve
        const bool fightingPlayer = fighting_.count(a.ref) && fighting_.at(a.ref) == kHookPlayerRef;
        if (fightingPlayer && sight) score = std::max(score, kSeeAt);
        if (score > 10) w.meter = std::min(kMeterMax, w.meter + (score - 10) * step * 2);
        else w.meter = std::max(0.0f, w.meter - step * (w.level == kSeen ? 8.0f : 15.0f));
        if (sight || heard) {
            w.last[0] = input_.feet[0], w.last[1] = input_.feet[1], w.last[2] = input_.feet[2];
            w.hasLast = true;
        }
        const int before = w.level;
        if (sight && w.meter >= kSeeAt) {
            w.level = kSeen;
            w.since = 0;
        } else if (w.level == kSeen || w.level == kLost) {
            // Lo veía: ahora lo ha perdido; lo busca un rato
            w.level = kLost;
            w.since = heard ? 0 : w.since + step;  // mientras lo oiga sigue buscando
            if (w.since > kGiveUp && w.meter < kSeeAt) w.level = w.meter >= kNoticeAt ? kNoticed : kUnseen;
        } else {
            w.level = w.meter >= kNoticeAt ? kNoticed : kUnseen;
        }
        if (w.level != before && log && (w.level == kSeen || before == kSeen || w.level == kLost))
            say("  detección: " + a.edid + " " + detectionName(before) + " -> " + detectionName(w.level));
    }
    for (Noise& n : noises_) n.age += dt;
    // Dos vueltas: cada uno oye el ruido dos veces, como cuando miraban todos a la vez
    noises_.erase(std::remove_if(noises_.begin(), noises_.end(), [](const Noise& n) { return n.age >= 2 * kThinkEvery; }), noises_.end());
    if (!round) return;
    int top = 0;
    for (const Combatant& a : actors_) {
        const auto it = aware_.find(a.ref);
        if (it == aware_.end()) continue;
        const Awareness& w = it->second;
        const auto f = fighting_.find(a.ref);
        const bool fightingPlayer = f != fighting_.end() && f->second == kHookPlayerRef;
        if (hostileTo(a, kHookPlayerRef) || trespassed(a, kHookPlayerRef)) top = std::max(top, w.level == kLost ? 1 : w.level);
        else if (fightingPlayer) top = std::max(top, w.level == kLost ? 1 : w.level);
    }
    // El indicador: el peor de los que le son hostiles (perdido cuenta como atención)
    playerDetect_ = top;
}

// Lo que nota el jugador. El juego usa aquí la misma fórmula que para los demás, con el jugador de observador, pero sus
// números no se conocen enteros: esta es la nuestra de detectScore (la parte de la Percepción y la distancia). A quien no
// tiene a la vista lo nota a un tercio de esa distancia. Mira a todos lados: la brújula ya solo enseña lo de delante.
bool CombatWorld::playerSenses(const Combatant& a) const {
    if (a.off || a.state == Combatant::kDead || a.ashed) return false;
    auto g = [&](const char* name, double def) { return float(query ? query->gameSetting(name, def) : def); };
    const float per = query ? float(query->actorValue(kHookPlayerRef, av::Perception)) : 5;
    const float maxD = g("fSneakMaxDistance", 2500) * (exterior_ ? g("fSneakExteriorDistanceMult", 2) : 1.0f);
    const float reach = maxD * std::clamp(1 - 45 / (60 + 6 * per), 0.0f, 1.0f);  // Percepción 1: 32 %; 5: 50 %; 10: 62 %
    const float dx = input_.feet[0] - a.pos[0], dy = input_.feet[1] - a.pos[1], dz = input_.feet[2] - a.pos[2];
    const float d = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (d > reach) return false;
    if (d < reach / 3) return true;
    float e[3];
    eyeOf(a, e);
    return clearLine(input_.eye, e);
}

bool CombatWorld::redToPlayer(const Combatant& a) const {
    const auto f = fighting_.find(a.ref);
    // En rojo también el neutral con radio de agresión, aunque esté lejos de él: así lo hace el juego
    return hostileTo(a, kHookPlayerRef) || wary(a, kHookPlayerRef) || (f != fighting_.end() && f->second == kHookPlayerRef);
}

// El enemigo vivo y a la vista más cerca de esa línea, con slack radianes de holgura alrededor del cuerpo
uint32_t CombatWorld::underRay(const float from[3], const float dir[3], float slack) const {
    constexpr float kFar = 6000;  // unos 85 metros
    std::vector<std::pair<float, const Combatant*>> near;
    for (const Combatant& a : actors_) {
        if (a.off || a.ashed || a.state == Combatant::kDead || a.health <= 0) continue;
        float to[3] = {a.pos[0] - from[0], a.pos[1] - from[1], 0};
        const float flat = std::hypot(to[0], to[1]);
        if (flat > kFar) continue;
        // El punto de su altura por el que pasa la línea
        const float run = std::max(std::hypot(dir[0], dir[1]), 0.05f);
        to[2] = std::clamp(from[2] + dir[2] / run * flat, a.pos[2], a.pos[2] + a.height) - from[2];
        const float l = std::max(std::sqrt(flat * flat + to[2] * to[2]), 1.0f);
        const float off = std::acos(std::clamp((to[0] * dir[0] + to[1] * dir[1] + to[2] * dir[2]) / l, -1.0f, 1.0f)) - std::atan2(a.radius, l);
        if (off < slack && redToPlayer(a)) near.push_back({std::max(off, 0.0f) + l * 1e-6f, &a});
    }
    std::sort(near.begin(), near.end(), [](const auto& x, const auto& y) { return x.first < y.first; });
    for (size_t i = 0; i < near.size() && i < 3; ++i) {
        float e[3];
        eyeOf(*near[i].second, e);
        if (clearLine(from, e)) return near[i].second->ref;
    }
    return 0;
}

bool CombatWorld::watchedFoe(float dt, const float eye[3], const float look[3], Watched& out) {
    watchLeft_ -= dt, watchWait_ -= dt;
    if (watchWait_ <= 0) {
        watchWait_ = 0.1f;
        constexpr float kDegree = 3.14159265f / 180;
        const bool gun = haveInput_ && input_.weaponPose && input_.fight && playerWeapon_.formId && !playerWeapon_.melee() &&
                         !playerWeapon_.thrown() && !playerWeapon_.mine();
        uint32_t ref = gun ? underRay(input_.muzzle, input_.aim, 1 * kDegree) : 0;
        if (!ref) {
            // Con uno recién apuntado o herido, mirar a otro no lo cambia
            const uint32_t seen = underRay(eye, look, 3 * kDegree);
            if (seen == watched_ || watchLeft_ <= 0) ref = seen;
        }
        if (ref) watched_ = ref, watchLeft_ = kWatchHold;
    }
    const Combatant* c = watchLeft_ > 0 && watched_ ? combatant(watched_) : nullptr;
    if (!c || c->off || c->ashed || c->state == Combatant::kDead || c->health <= 0) {
        watched_ = 0;
        return false;
    }
    out.ref = c->ref, out.name = c->name;
    out.hostile = redToPlayer(*c);
    out.health = std::clamp(c->health / std::max(1.0f, c->maxHealth), 0.0f, 1.0f);
    return true;
}

std::vector<CombatWorld::Sensed> CombatWorld::sensed() const {
    std::vector<Sensed> out;
    for (const Combatant& a : actors_) {
        if (!sensed_.count(a.ref) || a.off || a.state == Combatant::kDead) continue;
        Sensed s;
        s.ref = a.ref;
        std::memcpy(s.pos, a.pos, sizeof(s.pos));
        s.dist = std::hypot(a.pos[0] - input_.feet[0], a.pos[1] - input_.feet[1]);
        s.hostile = redToPlayer(a);
        out.push_back(s);
    }
    std::sort(out.begin(), out.end(), [](const Sensed& x, const Sensed& y) { return x.dist < y.dist; });
    return out;
}

const char* CombatWorld::detectionName(int level) {
    switch (level) {
        case kNoticed: return "lo nota";
        case kLost: return "lo ha perdido";
        case kSeen: return "lo ve";
        default: return "no lo ve";
    }
}

int CombatWorld::detectionLevel(uint32_t actor, uint32_t target) {
    if (target != kHookPlayerRef && target != 0) {
        // Entre personajes no se lleva medidor: lo ve si lo tiene delante y sin paredes
        const Combatant* a = combatant(actor);
        if (!a) return CombatHooks::detectionLevel(actor, target);
        Target t = targetOf(target);
        return t.valid && canSee(*a, t.eye) ? kSeen : kUnseen;
    }
    auto it = aware_.find(actor);
    if (it != aware_.end()) return it->second.level;
    return combatant(actor) ? kUnseen : CombatHooks::detectionLevel(actor, target);
}

bool CombatWorld::lastKnown(uint32_t actor, float out[3]) const {
    auto it = aware_.find(actor);
    if (it == aware_.end() || !it->second.hasLast) return false;
    std::memcpy(out, it->second.last, sizeof(it->second.last));
    return true;
}

}  // namespace f3
