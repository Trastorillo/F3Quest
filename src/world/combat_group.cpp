// Lo que hacen juntos los que pelean del mismo lado (CombatWorld).
//
// En el juego, los de un mismo bando que pelean forman un grupo de combate, y aquí se cuenta igual:
//   - Si uno ve al jugador, lo saben todos; y quien lo ha perdido va al último sitio donde lo vio cualquiera.
//   - Si allí no está, buscan alrededor: primero entre los radios fCombatSearch*Min y Medium, y después de dos intentos
//     entre Medium y Max.
//   - Huyen según lo que valen los dos bandos, no según su propia salud: la fuerza de cada uno es el daño por segundo que
//     hace por lo que aguanta. Si la de los suyos entre la del otro bando no llega a lo que pide su confianza, se va; si
//     vuelve a llegar, vuelve. Se repasa cada fCombatThreatRatioUpdateTime. Los frenéticos (agresividad 3) no huyen.
//     A esa cuenta se le suma el ánimo, entre fCombatConfidenceModifierMax (entero) y Min (en las últimas). Sin él, todo lo
//     cauto huía del jugador nada más verlo: las cucarachas del Refugio no le hacían ningún daño.
//   - Al huir buscan dónde esconderse lejos (fCombatFlee*CoverDistance) y si no hay, corren fCombatFleeNormalDistance;
//     allí esperan fCombatFleeWaitTime.
// Estimado: que el ánimo salga de la salud que le queda, los puntos que se prueban, cuánto se tarda en dar un sitio por imposible, y el golpe por segundo de quien va
// sin arma. Sin hacer: salir por una puerta cercana, y las estrategias de grupo (flanquear, avanzar, replegarse).
#include <algorithm>
#include <cmath>
#include <cstring>

#include "world/combat.h"
#include "world/player_stats.h"

namespace f3 {

namespace {
constexpr float kTwoPi = 6.2831853f;
// Cobarde y temerario: 1000 y 0 (documentación del GECK); los otros, sus GMST
constexpr float kConfidence[] = {1000, 0.375f, 0.1875f, 0.0375f, 0};
constexpr float kGroupEvery = 0.2f;
constexpr float kSearchGiveUp = 6;  // segundos para llegar a un sitio de búsqueda
}  // namespace

int CombatWorld::groupDetection(Combatant& a, float last[3]) {
    const auto mine = aware_.find(a.ref);
    const int own = mine == aware_.end() ? int(kUnseen) : mine->second.level;
    if (clock_ >= a.groupTime) {
        a.groupTime = clock_ + kGroupEvery;
        a.groupLevel = kUnseen;
        float freshest = 1e9f;
        for (const Combatant& o : actors_) {
            if (o.off || o.state == Combatant::kDead) continue;
            const auto f = fighting_.find(o.ref);
            if (f == fighting_.end() || f->second != kHookPlayerRef || !sameSide(a, o.ref)) continue;
            const auto w = aware_.find(o.ref);
            if (w == aware_.end() || w->second.level < kLost) continue;
            a.groupLevel = std::max(a.groupLevel, w->second.level);
            const float age = w->second.level == kSeen ? 0 : w->second.since;
            if (w->second.hasLast && age < freshest) freshest = age, std::memcpy(a.groupLast, w->second.last, sizeof a.groupLast);
        }
    }
    const int level = std::max(own, a.groupLevel);
    if (own == kSeen || a.groupLevel == kUnseen) {
        if (mine != aware_.end()) std::memcpy(last, mine->second.last, sizeof mine->second.last);
    } else {
        std::memcpy(last, a.groupLast, sizeof a.groupLast);
    }
    return level;
}

// Otro sitio donde mirar, alrededor de donde lo perdieron
bool CombatWorld::searchSpot(Combatant& a, const float around[3]) {
    const auto g = [&](const char* n, double d) { return float(query ? query->gameSetting(n, d) : d); };
    const bool wide = a.searches >= 2;
    const float lo = exterior_ ? (wide ? g("fCombatSearchExteriorMediumRadius", 1024) : g("fCombatSearchExteriorMinRadius", 512))
                               : (wide ? g("fCombatSearchInteriorMediumRadius", 512) : g("fCombatSearchInteriorMinRadius", 256));
    const float hi = exterior_ ? (wide ? g("fCombatSearchExteriorMaxRadius", 2048) : g("fCombatSearchExteriorMediumRadius", 1024))
                               : (wide ? g("fCombatSearchInteriorMaxRadius", 1024) : g("fCombatSearchInteriorMediumRadius", 512));
    for (int k = 0; k < 6; ++k) {
        const float ang = rnd() * kTwoPi, r = lo + rnd() * (hi - lo);
        float p[3] = {around[0] + std::sin(ang) * r, around[1] + std::cos(ang) * r, 0};
        if (!groundAt(p[0], p[1], around[2] + 200, around[2] - 300, p[2])) continue;
        std::memcpy(a.goal, p, sizeof p);
        ++a.searches;
        a.goalTime = kSearchGiveUp;
        return true;
    }
    return false;
}

float CombatWorld::strengthOf(uint32_t ref) const {
    float hurts = 0, health = 0;
    if (ref == kHookPlayerRef) {
        if (playerDead_) return 0;
        health = playerHealth();
        if (playerWeapon_.formId) {
            Combatant::Arm m;
            m.w = playerWeapon_;
            if (const auto x = explosionCache_.find(m.w.projectile.explosionId); x != explosionCache_.end()) m.blastDamage = x->second.damage;
            Combatant me;
            me.ref = kHookPlayerRef;
            hurts = armScore(me, m);
        } else {
            hurts = query ? 1 + float(query->actorValue(kHookPlayerRef, av::MeleeDamage)) : 5;
        }
    } else {
        const Combatant* c = combatant(ref);
        if (!c || c->off || c->state == Combatant::kDead) return 0;
        health = c->health;
        hurts = float(c->unarmedDamage);
        if (!c->creature && c->hasWeapon) {
            const auto m = std::find_if(c->arms.begin(), c->arms.end(), [&](const Combatant::Arm& x) { return x.w.formId == c->weapon.formId; });
            if (m != c->arms.end()) hurts = armScore(*c, *m);
        }
    }
    const float armor = query ? std::clamp(float(query->actorValue(ref, av::DamageResist)) / 100, 0.0f, 0.85f) : 0;
    return std::max(0.0f, hurts) * std::max(0.0f, health) / (1 - armor);
}

float CombatWorld::threatRatio(const Combatant& a, uint32_t target) const {
    float ours = strengthOf(a.ref), theirs = strengthOf(target);
    const Combatant* enemy = combatant(target);
    for (const Combatant& o : actors_) {
        if (o.ref == a.ref || o.ref == target || o.off || o.state == Combatant::kDead || o.state == Combatant::kDown || !fighting_.count(o.ref)) continue;
        if (o.state != Combatant::kFlee && sameSide(a, o.ref)) ours += strengthOf(o.ref);
        else if (target == kHookPlayerRef ? query && query->isTeammate(o.ref) : enemy && sameSide(*enemy, o.ref)) theirs += strengthOf(o.ref);
    }
    return theirs > 0 ? ours / theirs : 1e6f;
}

bool CombatWorld::wantsToFlee(Combatant& a, uint32_t target) {
    if (clock_ >= a.threatTime) {
        const auto g = [&](const char* n, double d) { return float(query ? query->gameSetting(n, d) : d); };
        a.threatTime = clock_ + g("fCombatThreatRatioUpdateTime", 7.5);
        const int c = std::clamp(a.confidence, 0, 4);
        const float low = g("fCombatConfidenceModifierMin", -0.25), high = g("fCombatConfidenceModifierMax", 1);
        const float mood = low + (high - low) * std::clamp(a.health / std::max(a.maxHealth, 1.0f), 0.0f, 1.0f);
        a.scared = a.aggression < 3 && threatRatio(a, target) + mood < kConfidence[c];
    }
    return a.scared;
}

bool CombatWorld::fleeSpot(Combatant& a, const Target& t) {
    const auto g = [&](const char* n, double d) { return float(query ? query->gameSetting(n, d) : d); };
    const float lo = g("fCombatFleeMinCoverDistance", 1000), hi = g("fCombatFleeMaxCoverDistance", 2000), far = g("fCombatFleeNormalDistance", 1400);
    const float away = std::atan2(a.pos[0] - t.pos[0], a.pos[1] - t.pos[1]);
    bool any = false;
    // Un sitio que no se vea; si no sale ninguno, el primero de los de correr sin más
    for (int k = 0; k < 14; ++k) {
        const bool hide = k < 8;
        if (!hide && any) break;
        const float ang = away + (rnd() - 0.5f) * (hide ? 2.4f : 0.4f * float(k - 7)), r = hide ? lo + rnd() * (hi - lo) : far;
        float p[3] = {a.pos[0] + std::sin(ang) * r, a.pos[1] + std::cos(ang) * r, 0};
        if (!groundAt(p[0], p[1], a.pos[2] + 400, a.pos[2] - 600, p[2])) continue;
        const float head[3] = {p[0], p[1], p[2] + a.height * 0.85f};
        if (hide && clearLine(t.eye, head)) continue;
        std::memcpy(a.goal, p, sizeof p);
        any = true;
        break;
    }
    // Sin sitio (un interior pequeño, el borde de lo cargado): hacia el otro lado y ya se verá
    if (!any)
        for (int k = 0; k < 3; ++k) a.goal[k] = a.pos[k] + (k == 0 ? std::sin(away) : k == 1 ? std::cos(away) : 0) * far;
    a.goalTime = 10;
    a.stuckTime = 0;
    return any;
}

// Un sitio cerca donde el objetivo no lo vea, el más cercano de los que se prueban
bool CombatWorld::coverSpot(Combatant& a, const Target& t) {
    const float most = std::min(a.coverRadius, 700.0f);
    float eye[3];
    eyeOf(a, eye);
    for (int i = 0; i < 12; ++i) {
        const float ang = rnd() * kTwoPi, r = 80 + (most - 80) * float(i) / 12;
        if (r > most) break;
        float p[3] = {a.pos[0] + std::sin(ang) * r, a.pos[1] + std::cos(ang) * r, 0};
        if (!groundAt(p[0], p[1], a.pos[2] + 80, a.pos[2] - 120, p[2])) continue;
        const float head[3] = {p[0], p[1], p[2] + a.height * 0.85f}, waist[3] = {p[0], p[1], p[2] + a.height * 0.5f};
        const float now = std::hypot(a.pos[0] - t.pos[0], a.pos[1] - t.pos[1]);
        if (std::hypot(p[0] - t.pos[0], p[1] - t.pos[1]) < std::min(300.0f, now)) continue;  // no encima de él
        if (clearLine(t.eye, head) || !clearLine(eye, waist)) continue;
        std::memcpy(a.goal, p, sizeof p);
        a.goalTime = 4;
        return true;
    }
    return false;
}

}  // namespace f3
