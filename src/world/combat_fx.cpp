// Lo que se ve de un combate: fogonazos, trazadoras, rayos, impactos según el material, explosiones, sangre y marcas.
// Todo sale de los datos del juego (PROJ, IPDS/IPCT, EXPL, BPTD) y lo pone en marcha BurstFx (world/fx_burst.h). Lo que
// los datos no traen no se pinta. Ver combat.h (CombatWorld, "Lo que se ve de un disparo").
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>

#include "world/combat.h"

namespace f3 {
namespace {

float dot3(const float* a, const float* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
float len3(const float* v) { return std::sqrt(dot3(v, v)); }
void xform(const float* m, const float* p, float* o) {
    for (int i = 0; i < 3; ++i) o[i] = m[i] * p[0] + m[4 + i] * p[1] + m[8 + i] * p[2] + m[12 + i];
}

// Azar de lo que solo se ve: aparte del del combate, para que pintar no cambie quién acierta
float chance() {
    static uint32_t seed = 0x2545F491u;
    seed ^= seed << 13, seed ^= seed >> 17, seed ^= seed << 5;
    return float(seed >> 8) / 16777216.0f;
}

// Comodidad en VR, no es un valor del juego: a menos de unos 4,5 m (lo que abulta su fuego) se aclara
constexpr float kBlastSoften = 320;
// Los datos no dicen cuánto dura la luz de una explosión: un golpe corto que se apaga, sin parpadeos
constexpr float kBlastHold = 0.12f, kBlastFade = 0.6f;

}  // namespace

const ImpactInfo& CombatWorld::impact(uint32_t impactData, ImpactMaterial m) {
    auto [it, fresh] = impacts_.try_emplace({impactData, int(m)});
    if (fresh && impactData) it->second = impactInfo(esm_, impactData, m);
    return it->second;
}

const PointLight* CombatWorld::lightInfo(uint32_t ligh) {
    if (!ligh) return nullptr;
    auto [it, fresh] = lightCache_.try_emplace(ligh);
    if (fresh && !lightOf(esm_, ligh, it->second)) it->second.radius = 0;
    return it->second.radius > 0 ? &it->second : nullptr;
}

// De qué está hecho por dentro: lo dice el chorro que echa al perder un miembro (sangre, bicho, brillante o robot)
ImpactMaterial CombatWorld::bodyMaterial(const Combatant& c) {
    if (!c.creature || !c.bodyParts) return kMatOrganic;
    auto [it, fresh] = bodyMaterials_.try_emplace(c.bodyParts->formId, kMatOrganic);
    if (!fresh) return it->second;
    for (const BodyPartDef& p : c.bodyParts->parts) {
        const Record* r = esm_.byFormId(p.severImpact ? p.severImpact : p.explodeImpact);
        if (!r) continue;
        std::string e = esm_.editorId(*r);
        for (char& ch : e) ch = char(std::tolower(static_cast<unsigned char>(ch)));
        if (e.find("robot") != std::string::npos) it->second = kMatMetal;
        else if (e.find("glow") != std::string::npos) it->second = kMatOrganicGlow;
        else if (e.find("bug") != std::string::npos || e.find("ant") != std::string::npos) it->second = kMatOrganicBug;
        break;
    }
    return it->second;
}

// ------------------------------------------------------------------ pedir los modelos por adelantado

void CombatWorld::wantImpactFx(uint32_t impactData) {
    if (!impactData || !wantedFx_.insert(impactData).second) return;
    for (int m = 0; m < kMatCount; ++m) bursts_.want(impact(impactData, ImpactMaterial(m)).model);
}

void CombatWorld::wantBlastFx(uint32_t expl) {
    if (!expl || !wantedFx_.insert(expl).second) return;
    if (const ExplosionStats* x = explosionStats(expl)) {
        bursts_.want(x->model);
        wantImpactFx(x->impactData);
    }
}

void CombatWorld::wantWeaponFx(const WeaponStats& w) {
    if (!w.formId || !wantedFx_.insert(w.formId).second) return;
    bursts_.want(w.projectile.muzzleFlashModel);
    // Las granadas y las minas se pintan como lo que llevan los personajes en la mano (heldWeapons)
    if (w.projectileId && w.projectile.type != 2) bursts_.want(w.projectile.model);
    wantBlastFx(w.projectile.explosionId);
    wantImpactFx(w.impactData);
}

void CombatWorld::wantBodyFx(const Combatant& c) {
    if (!c.bodyParts || !wantedFx_.insert(c.bodyParts->formId).second) return;
    for (const BodyPartDef& p : c.bodyParts->parts) {
        wantBlastFx(p.severExplosion), wantBlastFx(p.explodeExplosion);
        bursts_.want(impact(p.severImpact, kMatOrganic).model), bursts_.want(impact(p.explodeImpact, kMatOrganic).model);
    }
}

// ------------------------------------------------------------------ disparos

bool CombatWorld::gunMuzzle(const Combatant& a, float pos[3], float dir[3]) {
    if (!a.weaponShown || !a.hasWeapon) return false;
    if (a.weapon.embedded()) {  // el nodo de su cuerpo; el eje del nodo no siempre es el del cañón
        std::memcpy(pos, &a.weaponM[12], sizeof(float) * 3);
        std::memcpy(dir, a.shotDir, sizeof(float) * 3);
        return true;
    }
    GunPoints& g = gunPoints_[a.weapon.model];
    if (!g.known) {
        g.known = true;
        std::string key = BsaArchive::normalize(a.weapon.model);
        if (key.rfind("meshes\\", 0) != 0) key = "meshes\\" + key;
        NifModel m;
        const int n = loadHeldModel(data_, key, m) ? m.findNode("ProjectileNode") : -1;
        if (n >= 0) {
            // El cañón va por el eje en el que la boca está más lejos (como el arma del jugador, player_body.cpp)
            g.has = true;
            std::memcpy(g.muzzle, m.nodes[size_t(n)].world.t, sizeof(g.muzzle));
            int k = 1;
            for (int i = 0; i < 3; ++i) if (std::fabs(g.muzzle[i]) > std::fabs(g.muzzle[k])) k = i;
            g.axis[0] = g.axis[1] = g.axis[2] = 0;
            g.axis[k] = g.muzzle[k] < 0 ? -1.0f : 1.0f;
        }
    }
    if (!g.has) return false;
    xform(a.weaponM, g.muzzle, pos);
    for (int i = 0; i < 3; ++i) dir[i] = a.weaponM[i] * g.axis[0] + a.weaponM[4 + i] * g.axis[1] + a.weaponM[8 + i] * g.axis[2];
    const float l = len3(dir);
    if (l < 1e-4f) return false;
    for (int i = 0; i < 3; ++i) dir[i] /= l;
    return true;
}

void CombatWorld::muzzleFlash(const WeaponStats& w, const float from[3], const float dir[3], uint32_t owner) {
    const ProjectileStats& p = w.projectile;
    const float hold = std::max(p.muzzleFlashTime, 0.03f);  // dos fotogramas como poco
    const int model = bursts_.want(p.muzzleFlashModel);
    if (const auto on = bursts_.running(model, owner)) bursts_.extend(on, hold);  // ráfaga: el mismo, que sigue
    else if (model >= 0) {
        float m[16];
        aimMatrix(from, dir, false, 0, m);
        BurstSpec s;
        s.hold = hold;
        s.owner = owner;
        bursts_.launch(model, m, s);
    }
    if (const PointLight* l = lightInfo(p.muzzleLight)) {
        PointLight now = *l;
        for (int k = 0; k < 3; ++k) now.pos[k] = from[k] + dir[k] * 10;
        bursts_.light(now, hold, 0.05f);
    }
}

void CombatWorld::shotTrail(const WeaponStats& w, const float from[3], const float to[3], uint32_t owner) {
    const ProjectileStats& p = w.projectile;
    if (!w.projectileId || p.model.empty()) return;
    float d[3] = {to[0] - from[0], to[1] - from[1], to[2] - from[2]};
    const float dist = len3(d);
    if (dist < 5) return;
    const bool beam = p.type == 4, flame = p.type == 8;
    if (!beam && !flame && p.hitscan && chance() >= p.tracerChance) return;  // una bala sin trazadora no se ve
    const int model = bursts_.want(p.model);
    float m[16];
    aimMatrix(from, d, false, 0, m);
    BurstSpec s;
    if (beam) {
        s.length = dist;
        s.hold = p.muzzleFlashTime;
        s.fade = p.fadeTime;
    } else if (flame) {
        // Lanzallamas: una llamarada pegada a la boca mientras siga disparando
        const float hold = std::max(p.muzzleFlashTime, w.shotInterval() * 1.5f);
        if (const auto on = bursts_.running(model, owner)) { bursts_.extend(on, hold); return; }
        s.hold = hold;
        s.owner = owner;
    } else {
        s.speed = p.speed, s.travel = dist;
        s.stretch = p.hitscan;
    }
    const auto h = bursts_.launch(model, m, s);
    if (const PointLight* l = h ? lightInfo(p.light) : nullptr) bursts_.light(*l, 10, 0, h);
}

void CombatWorld::showProjectile(Projectile& p) {
    if (p.bounce || p.model.empty()) return;
    float m[16];
    aimMatrix(p.pos, p.vel, false, 0, m);
    if (p.burst) { bursts_.move(p.burst, m); return; }
    WeaponStats w;
    readWeapon(esm_, p.weapon, w);
    if (w.projectile.type == 4) {
        // Un rayo que explota: se ve entero desde el principio, hasta donde va a dar
        const float speed = std::max(len3(p.vel), 1.0f), d[3] = {p.vel[0] / speed, p.vel[1] / speed, p.vel[2] / speed};
        CollisionWorld::RayHit h;
        const float far = rayWorld(p.pos, d, 8000, h) ? h.t : 8000;
        const float to[3] = {p.pos[0] + d[0] * far, p.pos[1] + d[1] * far, p.pos[2] + d[2] * far};
        shotTrail(w, p.pos, to, p.owner);
        p.model.clear();
        return;
    }
    BurstSpec s;
    s.loop = true;
    p.burst = bursts_.launch(bursts_.want(p.model), m, s);  // 0 si aún no se ha leído: lo pinta heldWeapons
    if (!p.burst) return;
    if (const PointLight* l = lightInfo(w.projectile.light)) bursts_.light(*l, 60, 0, p.burst);
}

// ------------------------------------------------------------------ impactos y marcas

void CombatWorld::leaveMark(const ImpactInfo& info, const float p[3], const float n[3]) {
    if (info.noDecal || info.decal.empty()) return;
    // El alto de los datos es casi siempre el de fábrica del editor (8 a 32), también en quemaduras de seis metros: las
    // marcas del juego no salen aplastadas, así que manda el ancho
    const float w = info.decalW[0] + chance() * (info.decalW[1] - info.decalW[0]);
    marks_.add(&info.decal, p, n, w, w, chance() * 6.2832f, info.color, info.fourTiles ? int(chance() * 3.999f) : -1,
               [this](float x, float y, float near, float& z) { return groundAt(x, y, near + 60, near - 60, z); });
}

void CombatWorld::wallImpact(const float p[3], const float n[3], const float dir[3], uint32_t impactData, const CellScene* scene,
                             int placement) {
    const ImpactInfo& info = impact(impactData, materialAt(scene, placement));
    const int model = bursts_.want(info.model);
    // Los perdigones de un cartucho caen juntos: un solo efecto y un solo sonido, pero todas las marcas
    if (model < 0 || !bursts_.recent(model, p, info.spacing, 0.05f)) {
        sound(info.sound, p);
        float out[3] = {n[0], n[1], n[2]};
        if (info.orientation) {
            const float in = info.orientation == 2 ? 2 * dot3(dir, n) : 0;
            float r[3];
            for (int k = 0; k < 3; ++k) r[k] = info.orientation == 2 ? dir[k] - in * n[k] : -dir[k];
            const float l = len3(r);
            if (l > 1e-4f && dot3(r, n) / l < std::cos(info.angle * 0.0174533f)) std::memcpy(out, r, sizeof(out));
        }
        float m[16];
        aimMatrix(p, out, true, chance() * 6.2832f, m);
        BurstSpec s;
        s.hold = info.duration;
        s.whole = true;
        bursts_.launch(model, m, s);
    }
    leaveMark(info, p, n);
}

void CombatWorld::bodyImpact(const float p[3], const float back[3], uint32_t impactData, const Combatant& c) {
    const ImpactInfo& info = impact(impactData, bodyMaterial(c));
    const int model = bursts_.want(info.model);
    if (model >= 0 && bursts_.recent(model, p, info.spacing, 0.05f)) return;
    sound(info.sound, p);
    float m[16];
    aimMatrix(p, back, true, chance() * 6.2832f, m);
    BurstSpec s;
    s.hold = info.duration;
    s.whole = true;
    bursts_.launch(model, m, s);
}

// ------------------------------------------------------------------ explosiones

void CombatWorld::showBlast(const ExplosionStats& x, const float pos[3], bool harm) {
    const float up[3] = {0, 0, 1};
    float m[16];
    aimMatrix(pos, up, true, chance() * 6.2832f, m);
    BurstSpec s;
    s.soften = kBlastSoften;
    bursts_.launch(bursts_.want(x.model), m, s);
    if (const PointLight* l = lightInfo(x.light)) {
        PointLight now = *l;
        std::memcpy(now.pos, pos, sizeof(now.pos));
        now.pos[2] += 20;
        bursts_.light(now, kBlastHold, kBlastFade);
    }
    if (!harm || !x.impactData) return;  // la de un miembro: su sangre la pone spout()
    // Lo que levanta y la quemadura que deja, en lo más cercano que toca
    static const float kDirs[6][3] = {{0, 0, -1}, {1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}};
    CollisionWorld::RayHit best;
    const CellScene* scene = nullptr;
    const float* dir = nullptr;
    // Siempre desde fuera de lo que ha tocado: una granada está a 1,5 del suelo, y mirando desde más atrás se daría con su
    // cara de abajo. Solo hacia el suelo se empieza más arriba, por si lo que explota está algo hundido (minas)
    float reach = 114, at[3] = {0, 0, 0};
    for (const auto& d : kDirs) {
        const float back = d[2] < 0 ? 6.0f : 0.0f;
        const float from[3] = {pos[0] + blastOut_[0], pos[1] + blastOut_[1], pos[2] + blastOut_[2] + back};
        CollisionWorld::RayHit h;
        const CellScene* s = nullptr;
        if (!rayWorld(from, d, reach + back, h, &s)) continue;
        best = h, scene = s, dir = d, reach = std::max(h.t - back, 0.0f);
        for (int k = 0; k < 3; ++k) at[k] = from[k] + d[k] * h.t;
    }
    if (!dir) return;
    wallImpact(at, best.n, dir, x.impactData, scene, best.placement);
}

// ------------------------------------------------------------------ sangre de los miembros cortados

void CombatWorld::spout(const Combatant& c, const BodyPartDef& part, uint32_t impactData) {
    const ImpactInfo& info = impact(impactData, kMatOrganic);
    float at[3] = {c.pos[0], c.pos[1], c.pos[2] + c.height * 0.5f};
    bonePos(c, part.node, at);
    sound(info.sound, at);
    const float up[3] = {0, 0, 1};
    float m[16];
    aimMatrix(at, up, true, 0, m);
    BurstSpec s;
    s.hold = std::max(info.duration, 0.1f);
    const auto h = bursts_.launch(bursts_.want(info.model), m, s);
    if (spouts_.size() >= 8) spouts_.erase(spouts_.begin());
    spouts_.push_back({h, c.ref, part.node, &info, part.gorePos, 0.25f});
}

void CombatWorld::cutLimb(uint32_t ref, int limb) {
    Combatant* c = combatant(ref);
    if (const BodyPartDef* p = c && c->bodyParts ? c->bodyParts->byLimb(limb) : nullptr) loseLimb(*c, *p, false);
}

void CombatWorld::updateBursts(float dt) {
    // Los fogonazos y las llamaradas van con el arma
    bursts_.follow([this](uint32_t owner, float m[16]) {
        float pos[3], dir[3];
        if (owner == kHookPlayerRef) {
            if (!input_.weaponPose) return false;
            aimMatrix(input_.seen ? input_.seenMuzzle : input_.muzzle, input_.seen ? input_.seenAim : input_.aim, false, 0, m);
            return true;
        }
        const Combatant* c = combatant(owner);
        if (!c || !gunMuzzle(*c, pos, dir)) return false;
        aimMatrix(pos, dir, false, 0, m);
        return true;
    });
    // Los chorros, con el hueso cortado
    for (size_t i = 0; i < spouts_.size();) {
        Spout& s = spouts_[i];
        const Combatant* c = combatant(s.ref);
        const bool drips = s.drip > 0;
        const ActorRig* rig = nullptr;
        if (!c || c->ashed || (!drips && !bursts_.alive(s.burst)) || !poseOf(*c, spoutPose_, &rig)) {
            bursts_.stop(s.burst);
            spouts_.erase(spouts_.begin() + long(i));
            continue;
        }
        const int n = rig->skeleton->findNode(s.node);
        if (n >= 0) {
            const float* pm = c->scene->placements[size_t(c->placement)].m;
            // Los chorros salen por X, que es hacia donde van los huesos: va con los ejes del hueso
            const NifXform& b = spoutPose_[size_t(n)];
            float local[3], at[3], m[16] = {};
            b.apply(s.offset, local);
            xform(pm, local, at);
            for (int col = 0; col < 3; ++col) {
                const float axis[3] = {b.r[col], b.r[3 + col], b.r[6 + col]};
                for (int k = 0; k < 3; ++k) m[col * 4 + k] = pm[k] * axis[0] + pm[4 + k] * axis[1] + pm[8 + k] * axis[2];
            }
            std::memcpy(&m[12], at, sizeof(at));
            m[15] = 1;
            bursts_.move(s.burst, m);
            // Y salpica el suelo de debajo
            if (drips && (s.drip -= dt) <= 0 && s.info) {
                const float down[3] = {0, 0, -1};
                CollisionWorld::RayHit h;
                if (rayWorld(at, down, 200, h)) {
                    const float p[3] = {at[0], at[1], at[2] - h.t};
                    leaveMark(*s.info, p, h.n);
                }
            }
        }
        ++i;
    }
    bursts_.tick(dt);
    marks_.tick(dt);
}

}  // namespace f3
