// Pelear juntos en la partida de un amigo (CombatWorld, "de visita"). Manda el anfitrión: sus enemigos piensan, pegan y mueren
// en sus gafas. El invitado tiene una copia que va detrás (applyActors), dispara y golpea sobre ella, y le cuenta al otro lo
// que ha hecho (guestShot, guestSwing...); el daño lo hace siempre el anfitrión (takeGuest), y solo a quien ya es su enemigo.
// Ver net/protocol.h (Actors, Fight) y friend_visit.h.
#include <algorithm>
#include <cmath>
#include <cstring>

#include "net/protocol.h"
#include "world/combat.h"

namespace f3 {
using f3net::Fight;

namespace {

constexpr float kMostPower = 40;      // un crítico de las ventajas más altas no llega
constexpr float kArm = 400;           // de los ojos del invitado a su arma, contando lo que tardan en llegar las posturas
constexpr float kReach = 350;         // hasta quien golpea
constexpr float kMostShift = 300;     // lo que puede haberse movido alguien desde que el invitado lo vio
constexpr float kBurst = 1.5f;        // s de tiros que pueden llegar juntos, tras un corte
constexpr size_t kMostMail = 64;

float dist3(const float* a, const float* b) { return std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]); }

}  // namespace

// ------------------------------------------------------------------ los dos

void CombatWorld::resetVisitFight(int seat) {
    guests_[seat] = {};
    if (seat || std::any_of(guests_ + 1, guests_ + kGuests, [](const Guest& g) { return g.place != 0; })) return;  // lo demás es de todos
    busy_ = fell_ = visitorActs_ = lookOnly_ = false;
    shown_.clear(), askedFor_.clear();
}

void CombatWorld::sendVisit(Fight e, int only, int except) {
    for (int seat = 0; seat < kGuests; ++seat) {
        Guest& g = guests_[seat];
        if (!g.place || g.out.size() >= kMostMail || (only >= 0 && seat != only) || seat == except) continue;
        e.place = g.place;
        g.out.push_back(e);
    }
}

void CombatWorld::visitFight(int seat, const f3net::Pose* peer, bool guest, bool busy, std::vector<Fight>& messages) {
    Guest& g = guests_[seat];
    std::vector<Fight> in;
    in.swap(messages);
    if (!peer || !peer->place || guest != frozen_) {  // no están en el mismo sitio
        g.at.valid = false;
        g.place = 0;
        g.out.clear(), g.later.clear(), g.seen.clear();
        return;
    }
    if (g.place != peer->place) {
        g.place = peer->place;
        g.out.clear(), g.later.clear(), g.seen.clear();
        if (std::count_if(guests_, guests_ + kGuests, [](const Guest& o) { return o.place != 0; }) == 1) shown_.clear();  // ninguno más
        askedFor_.clear();
        g.away = g.told = false;
    }
    // Con un menú delante no se le toca; y si el mundo del anfitrión está parado, el invitado no gasta balas
    busy_ = busy || (!guest && (playerDead_ || vatsMode_ != 0));
    if (busy_ != g.told) {
        g.told = busy_;
        Fight e;
        e.type = busy_ ? Fight::Away : Fight::Here;
        sendVisit(e, seat);
    }
    for (const Fight& e : in) {
        if (e.place != g.place) continue;
        if (e.type == Fight::Away || e.type == Fight::Here) g.away = e.type == Fight::Away;
        else if (guest) takeHost(e);
        else if (g.later.size() < kMostMail) g.later.push_back(e);
    }
    if (!guest) {
        g.at.ref = visitorRef(seat);
        std::memcpy(g.at.eye, peer->eye, sizeof(g.at.eye));
        g.at.pos[0] = peer->eye[0], g.at.pos[1] = peer->eye[1], g.at.pos[2] = peer->feetZ;
        g.at.radius = CollisionWorld::kRadius;
        g.at.valid = !g.away && !lookOnly_;
        if (!busy_ && !areas_.empty()) {  // sin parar el mundo a medias de un menú: los guiones de quien muere esperan
            std::vector<Fight> now;
            now.swap(g.later);
            act(seat, 1);
            for (const Fight& e : now) takeGuest(e);
            visitorActs_ = false;
        }
    }
    messages.swap(g.out);
}

const WeaponStats* CombatWorld::weaponOf(uint32_t form) {
    auto [it, fresh] = shotWeapons_.try_emplace(form);
    if (fresh) {
        if (!readWeapon(esm_, form, it->second)) it->second.formId = 0;
        else wantWeaponFx(it->second);
    }
    return it->second.formId ? &it->second : nullptr;
}

// Algo que vuela y explota: el otro lo ve volar (y si es del invitado, el anfitrión lo hace volar de verdad)
void CombatWorld::noteThrow(const Projectile& p) {
    if (!visited() || !p.explosion) return;
    const WeaponStats* w = weaponOf(p.weapon);
    if (!w) return;
    Fight e;
    bool crit = false;
    e.type = Fight::Throw, e.weapon = p.weapon;
    std::memcpy(e.from, p.pos, sizeof(e.from));
    std::memcpy(e.dir, p.vel, sizeof(e.dir));
    e.amount = frozen_ ? visitPower(*w, float(w->damage), 0, crit) : 1;
    sendVisit(e);
}

void CombatWorld::projectileBlast(const Projectile& p, const float at[3]) {
    if (!p.visitor) return explodeAt(p.explosion, at, p.owner, p.weapon);
    if (frozen_) return;  // la del anfitrión llega cuando le explota a él
    act(p.seat, p.power), quietBlast_ = true;  // el invitado ya ha visto la suya; los otros, no
    explodeAt(p.explosion, at, visitorRef(p.seat), p.weapon);
    visitorActs_ = quietBlast_ = false;
}

// ------------------------------------------------------------------ el anfitrión

bool CombatWorld::visitorMayHurt(const Combatant& c) {
    if (query && query->isTeammate(c.ref)) return false;
    if (hostileTo(c, kHookPlayerRef) || trespassed(c, kHookPlayerRef) || (query && query->guestTarget(c.ref))) return true;
    const uint32_t t = fighting_.count(c.ref) ? fighting_[c.ref] : 0;
    return t && (t == kHookPlayerRef || (query && query->isTeammate(t)));
}

// Está donde dice, y no dispara más deprisa que su arma
bool CombatWorld::guestMayAct(const WeaponStats& w, const float from[3]) {
    Guest& g = guests_[acting_];
    if (dist3(from, g.at.eye) > kArm) return false;
    const float at = std::max(g.nextShot, clock_ - kBurst);
    if (at > clock_ + 0.05f) return false;
    g.nextShot = at + (w.melee() ? 0.15f : w.thrown() || w.mine() ? 0.5f : w.shotInterval() * 0.9f);
    return true;
}

void CombatWorld::takeGuest(const Fight& e) {
    if (e.type == Fight::Ask) {
        const Combatant* c = combatant(e.attacker);
        if (!c || c->off) return;
        Fight s;
        s.type = Fight::Spawn, s.attacker = c->ref, s.weapon = c->base, s.amount = c->yaw;
        std::memcpy(s.from, c->pos, sizeof(s.from));
        return sendVisit(s, acting_);
    }
    if (lookOnly_) return;
    const WeaponStats* w = weaponOf(e.weapon);
    if (!w) return;
    visitorPower_ = std::clamp(e.amount, 0.0f, kMostPower);
    visitorCrit_ = e.critical;
    if (e.type == Fight::Shot) return receiveShot(e);
    if (e.type == Fight::Swing) return receiveSwing(e);
    if (e.type != Fight::Throw && e.type != Fight::Mine) return;
    if (!w->projectile.explosionId || !guestMayAct(*w, e.from)) return;
    Fight seen = e;  // el otro invitado también la ve
    seen.amount = 1, seen.attacker = 0;
    if (e.type == Fight::Mine) {
        if (!w->mine()) return;
        sendVisit(seen, -1, acting_);
        Mine m;
        m.weapon = *w, m.owner = visitorRef(acting_), m.power = visitorPower_;
        std::memcpy(m.pos, e.from, sizeof(m.pos));
        m.armTime = 2;
        mines_.push_back(m);
        return;
    }
    if (w->mine() || w->melee()) return;
    sendVisit(seen, -1, acting_);
    Projectile p;
    std::memcpy(p.pos, e.from, sizeof(p.pos));
    std::memcpy(p.vel, e.dir, sizeof(p.vel));
    p.visitor = true, p.seat = acting_, p.power = visitorPower_;
    p.owner = kHookPlayerRef, p.weapon = w->formId, p.impactData = w->impactData;
    p.damage = float(w->damage), p.critDamage = p.critChance = 0, p.limbMult = 1;
    p.explosion = w->projectile.explosionId;
    p.bounce = w->thrown();
    if (p.bounce) {
        p.gravity = w->projectile.gravity > 0 ? w->projectile.gravity : 1;
        p.life = w->projectile.timer > 0.2f ? w->projectile.timer : 3;
        p.model = !w->projectile.model.empty() ? w->projectile.model : w->model;
    } else {
        p.gravity = w->projectile.gravity;
        p.life = w->projectile.range / std::max(1.0f, w->projectile.speed);
        p.model = w->projectile.model;
        sound(w->soundShoot3D, e.from);
        makeNoise(e.from, 110, 2600);
    }
    projectiles_.push_back(p);
    showProjectile(projectiles_.back());
}

void CombatWorld::receiveShot(const Fight& e) {
    const WeaponStats& w = *weaponOf(e.weapon);
    if (w.melee() || w.thrown() || w.mine() || (!instantShot(w) && (w.projectile.speed <= 0 || w.projectile.explosion)) || !guestMayAct(w, e.from)) return;
    sound(w.soundShoot3D, e.from);
    muzzleFlash(w, e.from, e.dir, 0);
    makeNoise(e.from, 110, 2600);
    // A quien le ha dado ya no está justo donde lo veía: el tiro va con él
    float from[3] = {e.from[0], e.from[1], e.from[2]};
    if (const Combatant* c = e.attacker ? combatant(e.attacker) : nullptr; c && !c->off && instantShot(w)) {
        const float d = dist3(c->pos, e.seen);
        float to[3];
        for (int k = 0; k < 3; ++k) to[k] = from[k] + c->pos[k] - e.seen[k];
        if (d < kMostShift && clearLine(from, to)) std::memcpy(from, to, sizeof(from));
    }
    // Una bala sale por donde ha salido allí; los perdigones se reparten otra vez
    fireRounds(w, from, e.dir, w.numProjectiles > 1 ? w.minSpread + w.spread * 0.25f : 0, true);
}

void CombatWorld::receiveSwing(const Fight& e) {
    const WeaponStats& w = *weaponOf(e.weapon);
    const Target& by = guests_[acting_].at;
    Combatant* c = combatant(e.attacker);
    if (!w.melee() || !c || c->off || c->state == Combatant::kDead || dist3(c->pos, by.pos) > kReach || !visitorMayHurt(*c)) return;
    if (!guestMayAct(w, by.eye)) return;
    float at[3], back[3] = {by.eye[0] - c->pos[0], by.eye[1] - c->pos[1], 0};
    for (int k = 0; k < 3; ++k) at[k] = e.from[k] + (dist3(c->pos, e.seen) < kMostShift ? c->pos[k] - e.seen[k] : 0);
    const float l = std::max(1.0f, std::hypot(back[0], back[1]));
    back[0] /= l, back[1] /= l;
    float k = visitorPower_;
    if (c->state == Combatant::kBlock && back[0] * std::sin(c->yaw) + back[1] * std::cos(c->yaw) > 0) {
        k *= 0.25f;
        playClip(*c, kClipBlockHit, false, 1, 0.05f, true);
        sound(c->weapon.soundBlock, at);
    } else {
        bodyImpact(at, back, w.impactData, *c);
    }
    makeNoise(at, 25, 400);
    float limb = w.limbDamageMult;
    const float dmg = strike(0, c->ref, w.formId, true, std::max(float(w.damage), 1.0f) * k, 0, 0, limb);
    c->lastCrit = e.critical;
    applyDamage(*c, dmg, std::min<int>(e.part, kPartCount - 1), kHookPlayerRef, w.formId, limb);
}

void CombatWorld::hitVisitor(uint32_t visitor, uint32_t attacker, uint32_t weapon, float damage, bool melee) {
    const int seat = int(kVisitor - visitor);
    if (!guests_[seat].at.valid || frozen_ || attacker == kHookPlayerRef || damage <= 0) return;
    Fight e;
    e.type = Fight::Hurt, e.attacker = attacker, e.weapon = weapon;
    e.amount = damage, e.melee = melee;
    sendVisit(e, seat);
}

uint32_t CombatWorld::preferVisitor(const Combatant& a) {
    uint32_t best = 0;
    float bestD = 6000;
    for (const Guest& g : guests_) {
        if (!g.at.valid) continue;
        const float d = dist3(a.pos, g.at.pos);
        if (d > bestD || (a.sightOf == g.at.ref && a.sightTime > 0 ? !a.sight : !canSee(a, g.at.eye))) continue;
        best = g.at.ref, bestD = d;
    }
    if (!best || !haveInput_ || playerDead_ || bestD < dist3(a.pos, input_.feet) || !canSee(a, input_.eye) || detectionLevel(a.ref, kHookPlayerRef) != kSeen) return best;
    return 0;
}

// Los tiros que ve el invitado: los que quepan, sin que una ametralladora se lleve los de todos
void CombatWorld::noteShot(uint32_t who, const WeaponStats& w, const float from[3], const float to[3], int except) {
    if (frozen_ || !w.formId) return;
    f3net::SeenShot s;
    s.who = who, s.weapon = w.formId;
    std::memcpy(s.from, from, sizeof(s.from));
    std::memcpy(s.to, to, sizeof(s.to));
    for (int seat = 0; seat < kGuests; ++seat) {
        std::vector<f3net::SeenShot>& seen = guests_[seat].seen;
        if (seat == except || !guests_[seat].place || seen.size() >= f3net::kMaxSeen) continue;
        if (std::count_if(seen.begin(), seen.end(), [&](const f3net::SeenShot& o) { return o.who == who; }) < 2) seen.push_back(s);
    }
}

void CombatWorld::collectActors(int seat, const float* eye, f3net::Actors& frame) {
    using A = f3net::ActorState;
    frame.all.clear(), frame.shots.clear();
    if (frozen_) return;
    std::memcpy(frame.origin, eye, sizeof(frame.origin));
    // Primero los que pelean y los cercanos; los muertos, al final
    std::vector<std::pair<float, size_t>> near;
    for (size_t i = 0; i < actors_.size(); ++i) {
        const Combatant& a = actors_[i];
        if (!a.ref || a.maxHealth <= 0) continue;
        if (a.off) {  // ha desaparecido: se dice durante un rato, por si se pierde algún paquete
            auto it = shown_.find(a.ref);
            if (it == shown_.end()) continue;
            if (clock_ - it->second > 2) { shown_.erase(it); continue; }
            near.emplace_back(0.0f, i);
            continue;
        }
        const float d = dist3(eye, a.pos);
        if (d > 12000) continue;
        shown_[a.ref] = clock_;
        near.emplace_back(d * (a.state == Combatant::kDead ? 10.0f : fighting_.count(a.ref) ? 0.3f : 1.0f), i);
    }
    const size_t n = std::min(near.size(), f3net::kMaxActors);
    std::partial_sort(near.begin(), near.begin() + long(n), near.end());
    for (size_t i = 0; i < n; ++i) {
        Combatant& a = actors_[near[i].second];
        A s;
        s.ref = a.ref;
        std::memcpy(s.pos, a.off ? eye : a.pos, sizeof(s.pos));
        s.yaw = a.yaw;
        s.maximum = a.maxHealth;
        s.health = std::clamp(a.health, 0.0f, s.maximum);
        s.armed = a.weaponOut;
        s.weapon = a.hasWeapon ? a.weapon.formId : 0;
        s.limbs = uint16_t(a.limbsGone);
        if (a.off) s.action = A::Gone;
        else if (a.state == Combatant::kDead) {
            s.action = A::Dead, s.health = 0;
            s.goo = a.ashed && a.ashModel.find("Goo") != std::string::npos, s.ash = a.ashed && !s.goo;
        }
        else if (a.state == Combatant::kDown) s.action = A::Down;
        else if (a.driven && a.anim.clip == kClipHit && !a.anim.finished()) s.action = A::Hit;
        else if (a.driven && a.anim.clip == kClipAttack && !a.anim.finished()) s.action = A::Attack;
        else if (a.moveSpeed > 1) s.action = a.moveSpeed > 170 ? A::Run : A::Walk;
        else if (fighting_.count(a.ref)) s.action = A::Aim;
        if (s.action == A::Hit || s.action == A::Attack) {
            if (a.remoteAction == int(s.action) && a.anim.t < a.beatT) a.beat = (a.beat + 1) & 7;  // otra vez desde el principio
            a.beatT = a.anim.t;
        }
        a.remoteAction = int(s.action);
        s.beat = a.beat;
        frame.all.push_back(s);
    }
    frame.shots.swap(guests_[seat].seen);
}

// ------------------------------------------------------------------ el invitado

// Lo que multiplican al daño de su arma sus habilidades, el estado del arma y las ventajas, con el crítico ya echado
float CombatWorld::visitPower(const WeaponStats& w, float damage, uint32_t target, bool& critical) {
    critical = false;
    if (!actors || (damage <= 0 && !w.melee())) return 1;
    ActorHooks::HitInfo h;
    h.attacker = kHookPlayerRef, h.target = target, h.weapon = w.formId;
    h.melee = w.melee(), h.blow = true;
    h.damage = damage;
    if (!w.projectile.explosionId) h.critDamage = w.critDamage, h.critChance = w.critChanceMult;
    actors->hit(h);
    critical = h.critical;
    return std::clamp(float(h.damage) / std::max(damage, 1.0f), 0.01f, kMostPower);  // los puños: de por sí, 0
}

void CombatWorld::guestShot(const WeaponStats& w, const float from[3], const float dir[3], float spread) {
    shotRef_ = 0;
    fireRounds(w, from, dir, spread, false);
    if (!visitorArmed() || w.projectile.explosion) return;  // lo que explota lo cuenta noteThrow
    Fight e;
    e.type = Fight::Shot, e.weapon = w.formId, e.attacker = shotRef_;
    std::memcpy(e.from, from, sizeof(e.from));
    std::memcpy(e.dir, dir, sizeof(e.dir));
    if (instantShot(w) && w.numProjectiles <= 1) {  // por donde ha ido de verdad, con la dispersión y la ayuda
        const float l = dist3(shotEnd_, from);
        if (l > 1)
            for (int k = 0; k < 3; ++k) e.dir[k] = (shotEnd_[k] - from[k]) / l;
    }
    if (const Combatant* c = shotRef_ ? combatant(shotRef_) : nullptr) std::memcpy(e.seen, c->pos, sizeof(e.seen));
    e.amount = visitPower(w, w.pelletDamage(), shotRef_, e.critical);
    sendVisit(e);
}

void CombatWorld::guestSwing(const WeaponStats& w, const Combatant& c, int part, float k, const float at[3]) {
    if (!visitorArmed()) return;
    Fight e;
    e.type = Fight::Swing, e.weapon = w.formId, e.attacker = c.ref, e.part = uint8_t(part), e.melee = true;
    std::memcpy(e.from, at, sizeof(e.from));
    std::memcpy(e.seen, c.pos, sizeof(e.seen));
    e.amount = std::min(kMostPower, visitPower(w, float(w.damage), c.ref, e.critical) * k);
    sendVisit(e);
}

void CombatWorld::takeHost(const Fight& e) {
    const WeaponStats* w = e.type == Fight::Throw || e.type == Fight::Mine ? weaponOf(e.weapon) : nullptr;
    switch (e.type) {
        case Fight::Hurt: {
            if (!visitorArmed()) return;
            float limb = 1;
            const uint32_t by = combatant(e.attacker) ? e.attacker : 0;
            damagePlayer(strike(by, kHookPlayerRef, e.weapon, e.melee, e.amount, 0, 0, limb), e.attacker, e.weapon);
            return;
        }
        case Fight::Kill:
            if (events) events->friendKill(e.attacker);
            return;
        case Fight::Spawn:
            if (events) events->friendAppears(e.attacker, e.weapon, e.from, e.amount);
            return;
        case Fight::Blast: {
            const ExplosionStats* x = explosionStats(e.weapon);
            if (!x) return;
            showBlast(*x, e.from, true);
            sound(x->sound, e.from), sound(x->sound2, e.from);
            for (Mine& m : mines_) {  // la mina que ha saltado
                if (m.off || dist3(m.pos, e.from) > 40) continue;
                m.off = true;
                if (m.placement >= 0 && m.scene) m.scene->placements[size_t(m.placement)].hidden = true;
            }
            const float d = haveInput_ ? dist3(input_.feet, e.from) : 1e9f, reach = std::max(x->radius, x->imageEffect ? x->imageRadius : 0);
            if (d < reach && onShake) onShake(0.15f + 0.6f * (1 - d / reach), 0.3f);
            if (d < reach && x->imageEffect && onImageEffect) onImageEffect(x->imageEffect, 1 - d / reach);
            return;
        }
        case Fight::Mine: {
            if (!w || !w->mine()) return;
            Mine m;
            m.weapon = *w;
            std::memcpy(m.pos, e.from, sizeof(m.pos));
            mines_.push_back(m);
            return;
        }
        case Fight::Throw: {
            if (!w || w->mine() || w->melee()) return;
            Projectile p;
            std::memcpy(p.pos, e.from, sizeof(p.pos));
            std::memcpy(p.vel, e.dir, sizeof(p.vel));
            p.visitor = true;  // solo se ve: la explosión llega aparte
            p.owner = 0, p.weapon = w->formId, p.impactData = w->impactData;
            p.damage = p.critDamage = p.critChance = 0, p.limbMult = 1;
            p.explosion = w->projectile.explosionId;
            p.bounce = w->thrown();
            p.gravity = p.bounce && w->projectile.gravity <= 0 ? 1 : w->projectile.gravity;
            p.life = !p.bounce ? w->projectile.range / std::max(1.0f, w->projectile.speed) : w->projectile.timer > 0.2f ? w->projectile.timer : 3;
            p.model = p.bounce && w->projectile.model.empty() ? w->model : w->projectile.model;
            if (!p.bounce) sound(w->soundShoot3D, e.from);
            projectiles_.push_back(p);
            showProjectile(projectiles_.back());
            return;
        }
        default: return;
    }
}

// Cae como allí, pero sin guiones ni experiencia: eso es cosa del anfitrión. live: se le ha visto vivo
void CombatWorld::visitorDeath(Combatant& a, const f3net::ActorState& s, bool live) {
    dead_.insert(a.ref);
    a.state = Combatant::kDead;
    a.anim.sloped = a.anim.deathFixed = false;
    a.health = 0;
    a.driven = true;
    a.remoteLeft = 0;
    a.weaponOut = s.armed;
    if (live && a.soundDeath) sound(a.soundDeath, a.pos);
    const float going[3] = {0, 0, 0};
    if (!s.ash && !s.goo && live && startRagdoll(a, going)) {
        // De espaldas a quien mira: el golpe exacto no se sabe
    } else if (a.anims && !a.anims->deaths.empty()) {
        playClip(a, kClipDeath, false, 1, 0.1f);
    } else if (a.anims && a.anims->getUp) {
        a.anim.play(a.anims->getUp, kClipDeath, false, 2.2f, 0.1f);
        a.anim.reverse = true;
        a.anim.deathFixed = false;
    } else {
        a.anim.flip = live ? 0.0f : 1.0f, a.anim.flipHeight = a.modelHeight;
    }
    if (a.cw) a.cw->setActorSolid(a.placement, false);
    if (s.ash || s.goo) {
        attachAshPile(a.ref, 0);
        if (s.goo) a.ashModel = "Effects\\GooPile01.NIF";
    } else if (s.limbs && a.bodyParts) {
        for (const BodyPartDef& p : a.bodyParts->parts) {
            if (p.limb < 0 || p.limb >= 16 || !((s.limbs >> p.limb) & 1)) continue;
            if (live) loseLimb(a, p, p.explodable());
            else a.limbsGone |= 1u << p.limb;
        }
    }
}

void CombatWorld::applyActors(const f3net::Actors& frame) {
    if (!frozen_) return;
    using A = f3net::ActorState;
    for (const A& s : frame.all) {
        Combatant* ptr = combatant(s.ref);
        if (s.action == A::Gone) {
            if (ptr && !ptr->off && events) events->friendLeaves(s.ref);
            continue;
        }
        if (!ptr || ptr->off) {  // aquí no está: ha aparecido allí, o ha venido de otro sitio
            auto [it, fresh] = askedFor_.try_emplace(s.ref, clock_);
            if (!fresh && clock_ - it->second < 2) continue;
            it->second = clock_;
            if (events && !events->friendAppears(s.ref, 0, s.pos, s.yaw)) {
                Fight e;
                e.type = Fight::Ask, e.attacker = s.ref;
                sendVisit(e);
            }
            continue;
        }
        Combatant& a = *ptr;
        if (a.state == Combatant::kDead) {
            // Un paquete atrasado no lo revive; si allí sigue vivo, sí
            if (s.action == A::Dead) a.remoteAlive = 0;
            else if (a.remoteAlive <= 0) a.remoteAlive = clock_;
            else if (clock_ - a.remoteAlive > 1.5f) a.remoteAlive = 0, a.remoteAction = -1, resurrect(a.ref);
            continue;
        }
        const bool first = a.remoteAt < 0;
        const float gap = first ? 0.1f : std::clamp(clock_ - a.remoteAt, 0.1f, 0.4f);
        a.remoteAt = clock_;
        a.health = s.health;
        a.maxHealth = s.maximum;
        a.weaponOut = s.armed;
        if (s.weapon && s.weapon != a.remoteWeapon) {
            a.remoteWeapon = s.weapon;
            if (!a.hasWeapon || a.weapon.formId != s.weapon) setActorWeapon(a.ref, s.weapon);
        } else if (!s.weapon && a.wielder && a.hasWeapon) {  // allí pelea con las manos vacías
            a.remoteWeapon = 0;
            setActorWeapon(a.ref, 0);
        }
        const float dist = dist3(a.pos, s.pos);
        if ((dist > 25 || s.action > A::Rest) && events) events->friendStands(a.ref);
        std::memcpy(a.remotePos, s.pos, sizeof(s.pos));
        a.remoteYaw = s.yaw;
        a.remoteLeft = gap;
        if (dist > 400 || s.action == A::Dead) {
            std::memcpy(a.pos, s.pos, sizeof(a.pos));
            a.yaw = s.yaw;
            a.remoteLeft = 0;
            writePlacement(a);
        }
        if (s.action == A::Dead) {
            visitorDeath(a, s, !first);
            continue;
        }
        if (a.remoteAction == int(s.action) && a.beat == s.beat) continue;
        const bool resting = a.remoteAction < 0 && !a.driven && s.action == A::Rest;
        a.remoteAction = int(s.action), a.beat = s.beat;
        if (resting) continue;
        a.state = s.action == A::Down ? Combatant::kDown : Combatant::kIdle;
        int clip = kClipRest;
        switch (s.action) {
            case A::Aim: clip = kClipIdle; break;
            case A::Run: clip = s.armed ? kClipRun : kClipRunRest; break;
            case A::Walk: clip = s.armed ? kClipWalk : kClipWalkRest; break;
            case A::Attack: clip = kClipAttack; break;
            case A::Hit: clip = kClipHit; break;
            case A::Down: clip = kClipDeath; break;
            default: break;
        }
        playClip(a, clip, s.action < A::Attack, 1, 0.08f, true);
    }
    for (const f3net::SeenShot& s : frame.shots) {
        const WeaponStats* w = weaponOf(s.weapon);
        const float l = dist3(s.from, s.to);
        if (!w || l < 1) continue;
        const float dir[3] = {(s.to[0] - s.from[0]) / l, (s.to[1] - s.from[1]) / l, (s.to[2] - s.from[2]) / l};
        sound(w->soundShoot3D, s.from);
        muzzleFlash(*w, s.from, dir, 0);
        shotTrail(*w, s.from, s.to, s.who);
        CollisionWorld::RayHit h;
        const CellScene* scene = nullptr;
        if (instantShot(*w) && rayWorld(s.from, dir, l + 8, h, &scene)) wallImpact(s.to, h.n, dir, w->impactData, scene, h.placement);
    }
}

// Cada fotograma en la partida del amigo: su copia se mueve hasta donde la vio él, y el jugador usa su arma
void CombatWorld::visitTick(float dt) {
    flash_ = std::max(0.0f, flash_ - dt / flashTime_);
    recoil_ = std::max(0.0f, recoil_ - dt * 7);
    for (CombatEffect& e : effects_) e.age += dt;
    effects_.erase(std::remove_if(effects_.begin(), effects_.end(), [](const CombatEffect& e) { return e.age >= e.life; }), effects_.end());
    for (size_t i = 0; i < projectiles_.size();) {
        Projectile p = projectiles_[i];
        const bool gone = flyProjectile(p, dt);
        showProjectile(p);
        if (gone) bursts_.stop(p.burst), projectiles_.erase(projectiles_.begin() + long(i));
        else projectiles_[i++] = p;
    }
    updateExplosives(dt);
    updateBursts(dt);
    if (visitorArmed()) updatePlayerWeapon(dt);
    else triggerWas_ = true, havePrevTip_ = holdThrow_ = false, swingLeft_ = 0;
    for (Combatant& a : actors_) {
        if (!a.driven) syncFromScene(a);
        else a.off = a.scene->placements[size_t(a.placement)].hidden, a.anim.advance(dt);
        a.moveSpeed = 0;
        if (a.remoteLeft <= 0 || dt <= 0 || a.state == Combatant::kDead) continue;
        const float f = std::min(1.0f, dt / a.remoteLeft);
        for (int i = 0; i < 3; ++i) a.pos[i] += (a.remotePos[i] - a.pos[i]) * f;
        a.yaw = std::remainder(a.yaw + std::remainder(a.remoteYaw - a.yaw, 6.2831853f) * f, 6.2831853f);
        a.remoteLeft = std::max(0.0f, a.remoteLeft - dt);
        writePlacement(a);
    }
    updateRagdolls(dt);
}

}  // namespace f3
