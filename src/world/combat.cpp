#include "combat.h"
#include "net/protocol.h"
#include "world/player_body.h"
#include "world/inventory.h"
#include "world/leveled.h"

#include "data/charset.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <tuple>

#include "data/bsa.h"
#include "world/actor.h"
#include "world/collision.h"
#include "world/idle.h"

namespace f3 {

void combatThink(CombatWorld& w, Combatant& a, float dt);  // combat_ai.cpp

namespace {

constexpr float kPi = 3.14159265f;
uint32_t u32(const uint8_t* p) { return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }
uint16_t u16(const uint8_t* p) { return uint16_t(p[0] | p[1] << 8); }
float len3(const float* v) { return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); }
std::string lower(std::string s) {
    for (char& c : s) c = char(std::tolower(uint8_t(c)));
    return s;
}
// Punto del mundo de un punto del actor (matriz de la colocación, en columnas)
void xform(const float* m, const float* p, float* o) {
    for (int r = 0; r < 3; ++r) o[r] = m[r] * p[0] + m[4 + r] * p[1] + m[8 + r] * p[2] + m[12 + r];
}
// Distancia entre el rayo o + d·t (t en [0, maxT]) y el segmento ab: devuelve t y la distancia al cuadrado
float raySegment(const float* o, const float* d, float maxT, const float* a, const float* b, float& t) {
    float u[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]};
    float w[3] = {o[0] - a[0], o[1] - a[1], o[2] - a[2]};
    float A = 1, B = d[0] * u[0] + d[1] * u[1] + d[2] * u[2], C = u[0] * u[0] + u[1] * u[1] + u[2] * u[2];
    float D = d[0] * w[0] + d[1] * w[1] + d[2] * w[2], E = u[0] * w[0] + u[1] * w[1] + u[2] * w[2];
    float den = A * C - B * B, s, q;
    if (den < 1e-6f) {
        s = 0;
        q = C > 1e-6f ? E / C : 0;
    } else {
        s = (B * E - C * D) / den;
        q = (A * E - B * D) / den;
    }
    s = std::clamp(s, 0.0f, maxT);
    q = C > 1e-6f ? std::clamp((s * B + E) / C, 0.0f, 1.0f) : 0.0f;
    float p1[3], p2[3];
    for (int i = 0; i < 3; ++i) {
        p1[i] = o[i] + d[i] * s;
        p2[i] = a[i] + u[i] * q;
    }
    t = s;
    float dd = 0;
    for (int i = 0; i < 3; ++i) dd += (p1[i] - p2[i]) * (p1[i] - p2[i]);
    return dd;
}
// Parte del cuerpo de un hueso por su nombre (personas y criaturas: Bip01 ...)
int partOfBone(const std::string& name) {
    std::string n = lower(name);
    if (n.find("head") != std::string::npos || n.find("neck") != std::string::npos) return kPartHead;
    bool right = n.find(" r ") != std::string::npos || n.find("right") != std::string::npos;
    bool arm = n.find("arm") != std::string::npos || n.find("hand") != std::string::npos ||
               n.find("clavicle") != std::string::npos || n.find("finger") != std::string::npos;
    bool leg = n.find("thigh") != std::string::npos || n.find("calf") != std::string::npos ||
               n.find("foot") != std::string::npos || n.find("toe") != std::string::npos || n.find("leg") != std::string::npos;
    if (arm) return right ? kPartRightArm : kPartLeftArm;
    if (leg) return right ? kPartRightLeg : kPartLeftLeg;
    return kPartTorso;
}
// Multiplicador de daño por parte (aproximado: la cabeza duele el doble, las extremidades algo menos)
}  // namespace

float partMult(int part) {
    switch (part) {
        case kPartHead: return 2.0f;
        case kPartTorso: return 1.0f;
        default: return 0.75f;
    }
}

const char* bodyPartName(int part) {
    static const char* n[] = {"tronco", "cabeza", "brazo izq.", "brazo der.", "pierna izq.", "pierna der."};
    return part >= 0 && part < kPartCount ? n[part] : "?";
}

static constexpr uint32_t kGetHitImad = 0x162;  // GetHit: fijo en el motor
CombatWorld::CombatWorld(const EsmFile& esm, const GameData& data) : esm_(esm), data_(data), anims_(data), bursts_(data, BurstFx::addOnsOf(esm)) {
    autoKillSeconds = 0;  // aquí hay combate de verdad
    ImageEffect hit;
    if (loadImageEffect(esm, kGetHitImad, hit) && hit.duration > 0) flashTime_ = hit.duration;
    if (readWeapon(esm, 0x1F4, fists_)) fistImpact_ = fists_.impactData;
    else fists_.formId = 0;
    fists_.soundSwingOrEmpty = soundNamed("WPNHandSwing");  // el de sus animaciones (h2hattackleft_a.kf...)
}
CombatWorld::~CombatWorld() = default;

// Vibración del arma al disparar, la de sus datos. Los dos motores de un mando de consola son aquí uno: el más fuerte.
// Muchas no la traen: una corta, para notar que ha salido el tiro
void CombatWorld::shotHaptic(const WeaponStats& w) {
    if (!onHaptic) return;
    const float a = std::max(w.rumble[0], w.rumble[1]);
    if (a > 0 && w.rumbleTime > 0) onHaptic(std::min(1.0f, a), std::min(0.5f, w.rumbleTime));
    else onHaptic(0.4f, 0.05f);
}

float CombatWorld::rnd() {
    rng_ ^= rng_ << 13;
    rng_ ^= rng_ >> 17;
    rng_ ^= rng_ << 5;
    return float(rng_ & 0xFFFFFF) / float(0x1000000);
}

Combatant* CombatWorld::combatant(uint32_t ref) {
    for (Combatant& c : actors_)
        if (c.ref == ref) return &c;
    return nullptr;
}

// ------------------------------------------------------------------ datos del ESM

namespace {
struct Subs {
    std::vector<SubRecord> s;
    std::vector<uint8_t> scratch;
    const SubRecord* get(uint32_t t) const {
        for (const SubRecord& x : s)
            if (x.type == t) return &x;
        return nullptr;
    }
};
// Lo que le toca de una lista por niveles (LeveledScope), o el propio registro
const Record* firstOf(const EsmFile& esm, uint32_t id, uint32_t type) {
    return esm.byFormId(pickLeveled(esm, id, type));
}
// Registro del que sale un grupo de datos, siguiendo la plantilla (TPLT) mientras su indicador lo diga
const Record* fromTemplate(const EsmFile& esm, const Record* r, uint16_t flag) {
    for (int depth = 0; r && depth < 16; ++depth) {
        Subs sb;
        if (!esm.subRecords(*r, sb.s, sb.scratch)) return r;
        const SubRecord* acbs = sb.get(fourcc("ACBS"));
        const SubRecord* tplt = sb.get(fourcc("TPLT"));
        if (!acbs || acbs->size < 24 || !tplt || tplt->size < 4) return r;
        if (!(u16(acbs->data + 22) & flag)) return r;
        uint32_t t = u32(tplt->data);
        const Record* next = firstOf(esm, t, r->type);
        if (!next) return r;
        r = next;
    }
    return r;
}
// Carpeta del esqueleto de una criatura y las animaciones especiales que pide su ficha
void creatureFolder(Combatant& c, const Record& model, const EsmFile& esm) {
    Subs s;
    if (!esm.subRecords(model, s.s, s.scratch)) return;
    if (const SubRecord* m = s.get(fourcc("MODL"))) {
        const std::string path = BsaArchive::normalize(std::string(reinterpret_cast<const char*>(m->data), strnlen(reinterpret_cast<const char*>(m->data), m->size)));
        const size_t sl = path.rfind('\\');
        c.animDir = "meshes\\" + (sl == std::string::npos ? std::string() : path.substr(0, sl + 1));
    }
    const auto list = [&](uint32_t type, std::vector<std::string>& out) {
        const SubRecord* k = s.get(type);
        std::string one;
        for (uint32_t i = 0; k && i < k->size; ++i) {
            if (k->data[i]) one += char(std::tolower(k->data[i]));
            else if (!one.empty()) out.push_back(std::move(one)), one.clear();
        }
        if (!one.empty()) out.push_back(one);
    };
    list(fourcc("KFFZ"), c.specialAnims);
    list(fourcc("NIFZ"), c.pieces);
}
}  // namespace

void CombatWorld::loadStats(Combatant& c, const Record& base) {
    c.creature = base.type == fourcc("CREA");
    c.edid = esm_.editorId(base);
    Subs sb;
    if (esm_.subRecords(base, sb.s, sb.scratch))
        if (const SubRecord* f = sb.get(fourcc("FULL"))) c.name = gameTextToUtf8(f->data, f->size);
    // Datos de base (ACBS): esencial, velocidad, nivel
    const Record* rb = fromTemplate(esm_, &base, 0x80);
    if (c.name.empty())  // los de lista por niveles se llaman como el que les ha tocado
        if (Subs s; esm_.subRecords(*rb, s.s, s.scratch))
            if (const SubRecord* f = s.get(fourcc("FULL"))) c.name = gameTextToUtf8(f->data, f->size);
    int level = 1;
    if (c.creature) creatureFolder(c, *fromTemplate(esm_, &base, 0x40), esm_);
    if (Subs s; esm_.subRecords(*rb, s.s, s.scratch))
        if (const SubRecord* a = s.get(fourcc("ACBS")); a && a->size >= 24) {
            uint32_t fl = u32(a->data);
            c.essential = (fl & 0x02) != 0;
            c.immobile = c.creature && (fl & 0x800000) != 0;
            c.swims = !c.creature || (fl & 0x11) != 0;
            c.flies = c.creature && (fl & 0x20) != 0;
            c.speedMult = std::clamp(u16(a->data + 14) / 100.0f, 0.3f, 3.0f);
            level = int16_t(u16(a->data + 8));
            if (fl & 0x80) level = std::max(1, level / 1000);  // nivel relativo al del jugador (nivel 1)
        }
    // Estadísticas (DATA) y habilidades
    const Record* rs = fromTemplate(esm_, &base, 0x02);
    if (Subs s; esm_.subRecords(*rs, s.s, s.scratch)) {
        if (const SubRecord* d = s.get(fourcc("DATA"))) {
            if (c.creature && d->size >= 17) {
                c.combatSkill = d->data[1];
                c.maxHealth = u16(d->data + 4);
                c.unarmedDamage = int16_t(u16(d->data + 8));
            } else if (!c.creature && d->size >= 11) {
                // salud base + Resistencia × fAVDNPCHealthEnduranceMult + niveles × fAVDNPCHealthLevelMult, como ActorStats
                c.maxHealth = float(int32_t(u32(d->data)) + d->data[6] * 5 + (std::max(1, level) - 1) * 5);
                c.unarmedDamage = 2 + d->data[4] / 2;
            }
        }
        if (const SubRecord* k = s.get(fourcc("DNAM")); k && !c.creature && k->size >= 14)
            c.combatSkill = std::max<int>(k->data[9], k->data[6]) * 2 + 20;  // armas pequeñas o cuerpo a cuerpo
    }
    c.maxHealth = std::clamp(c.maxHealth, 1.0f, 5000.0f);
    c.health = c.maxHealth;
    if (c.creature)
        if (Subs s; esm_.subRecords(*fromTemplate(esm_, &base, 0x01), s.s, s.scratch))
            if (const SubRecord* k = s.get(fourcc("CNAM")); k && k->size >= 4) c.impactData = u32(k->data);
    // Partes del cuerpo: las de la criatura (PNAM) o las de las personas (DefaultBodyPartData)
    {
        uint32_t bptd = 0x1D;
        if (c.creature) {
            const Record* rm = fromTemplate(esm_, &base, 0x01);
            if (Subs s; esm_.subRecords(*rm, s.s, s.scratch))
                if (const SubRecord* pn = s.get(fourcc("PNAM")); pn && pn->size >= 4) bptd = u32(pn->data);
        }
        auto it = bodyCache_.find(bptd);
        if (it == bodyCache_.end()) it = bodyCache_.emplace(bptd, readBodyParts(esm_, bptd)).first;
        c.bodyParts = it->second;
    }
    // IA (AIDT)
    const Record* ra = fromTemplate(esm_, &base, 0x10);
    if (Subs s; esm_.subRecords(*ra, s.s, s.scratch))
        if (const SubRecord* a = s.get(fourcc("AIDT")); a && a->size >= 20) {
            c.aggression = a->data[0];
            c.confidence = a->data[1];
            c.assistance = a->data[14];
            if (a->data[15]) c.aggroRadius = float(int32_t(u32(a->data + 16)));
        }
    // Facciones
    const Record* rf = fromTemplate(esm_, &base, 0x04);
    if (Subs s; esm_.subRecords(*rf, s.s, s.scratch))
        for (const SubRecord& x : s.s)
            if (x.type == fourcc("SNAM") && x.size >= 5) c.factions.push_back(u32(x.data));
    ItemDb items(esm_);
    const std::vector<std::pair<uint32_t, int>> carried = items.contents(base.formId, currentSpawn().level);
    // Las que puede usar. Una criatura, solo aquellas con las que su esqueleto sabe pelear: las demás son botín
    for (const auto& [form, n] : carried) addArm(c, c.arms, form);
    c.wielder = c.creature && (!c.arms.empty() || data_.exists(c.animDir + "2hmaim.kf"));
    c.bites = c.wielder && !anims_.creatureArmed(c.animDir, nullptr, nullptr, c.specialAnims)->attacks.empty();
    if (!c.creature || c.wielder) {
        // Estilo de combate (ZNAM -> CSTY, CSSD): qué clase de arma quiere y hasta dónde le parece que llega
        const Record* rz = fromTemplate(esm_, &base, 0x01);
        if (Subs s; esm_.subRecords(*rz, s.s, s.scratch))
            if (const SubRecord* z = s.get(fourcc("ZNAM")); z && z->size >= 4)
                if (const Record* cs = esm_.byFormId(u32(z->data)); cs && cs->type == fourcc("CSTY"))
                    if (Subs t; esm_.subRecords(*cs, t.s, t.scratch))
                        if (const SubRecord* d = t.get(fourcc("CSSD")); d && d->size >= 48) {
                            c.weaponRule = int(std::min<uint32_t>(u32(d->data + 40), 2));
                            float m;
                            std::memcpy(&m, d->data + 44, 4);
                            if (m > 0) c.rangeMult = m;
                            const auto f32 = [&](int at) { float v; std::memcpy(&v, d->data + at, 4); return v; };
                            c.coverRadius = f32(0), c.coverChance = f32(4) / 100;
                            c.coverWait[0] = f32(8), c.coverWait[1] = f32(12);
                            c.fireFor[0] = f32(24), c.fireFor[1] = f32(28);
                            if (const SubRecord* f = t.get(fourcc("CSTD")); f && f->size >= 82) c.style = u16(f->data + 80);
                        }
        // La mejor de las que puede usar (combat_arms.cpp)
        for (Combatant::Arm& m : c.arms)
            m.hasAmmo = !m.w.usesAmmo() || std::any_of(carried.begin(), carried.end(), [&](const auto& i) {
                if (i.first == m.w.ammo) return true;
                const std::vector<uint32_t> list = items.formList(m.w.ammo);
                return std::find(list.begin(), list.end(), i.first) != list.end();
            });
        if (const uint32_t best = bestArm(c, -1))
            for (const Combatant::Arm& m : c.arms)
                if (m.w.formId == best) c.weapon = m.w, c.hasWeapon = true;
    }
    // Lo que pesa la ropa que se pone (la frena al correr)
    if (!c.creature) {
        Inventory worn;
        for (const auto& [form, n] : items.contents(base.formId, currentSpawn().level)) worn.add(form, n);
        worn.autoEquip(items);
        for (uint32_t form : worn.equippedArmor(items))
            if (const ItemInfo* in = items.item(form)) c.armorWeight += in->weight * float(worn.count(form));
    }
    // ¿Servoarmadura? (ARMO, BMDT: ranura del cuerpo 0x4 e indicador general 0x20)
    if (!c.creature)
        for (const auto& [form, n] : items.contents(base.formId, currentSpawn().level)) {
            const Record* r = esm_.byFormId(form);
            Subs a;
            if (!r || r->type != fourcc("ARMO") || !esm_.subRecords(*r, a.s, a.scratch)) continue;
            if (const SubRecord* b = a.get(fourcc("BMDT")); b && b->size >= 5 && (u32(b->data) & 0x4) && (b->data[4] & 0x20)) c.servoArmor = true;
        }
    // Sonidos de la criatura (CSDT tipo + CSDI sonido): 5 alerta, 6 ataque, 7 golpe, 8 muerte
    if (c.creature) {
        const Record* rm = &base;
        for (int depth = 0; rm && depth < 4; ++depth) {
            Subs s;
            if (!esm_.subRecords(*rm, s.s, s.scratch)) break;
            int type = -1;
            bool any = false;
            uint32_t cscr = 0;
            for (const SubRecord& x : s.s) {
                if (x.type == fourcc("CSDT") && x.size >= 4) type = int(u32(x.data));
                else if (x.type == fourcc("CSDI") && x.size >= 4) {
                    any = true;
                    uint32_t snd = u32(x.data);
                    if (type == 5 && !c.soundAware) c.soundAware = snd;
                    if (type == 6 && !c.soundAttack) c.soundAttack = snd;
                    if (type == 7 && !c.soundHit) c.soundHit = snd;
                    if (type == 8 && !c.soundDeath) c.soundDeath = snd;
                } else if (x.type == fourcc("CSCR") && x.size >= 4) cscr = u32(x.data);
            }
            if (any || !cscr) break;
            rm = esm_.byFormId(cscr);
        }
    }
}

bool CombatWorld::isRestrained(uint32_t actor) { return restrained_.count(actor) != 0; }
void CombatWorld::setRestrained(uint32_t actor, bool on) {
    if (on) restrained_.insert(actor);
    else restrained_.erase(actor);
    if (Combatant* c = combatant(actor)) c->restrained = on;
}
void CombatWorld::setAlert(uint32_t actor, bool alert) {
    if (Combatant* c = combatant(actor)) c->alert = alert;
}

void CombatWorld::setEnemy(uint32_t a, uint32_t b) {
    relOverride_[a][b] = 1;
    relOverride_[b][a] = 1;
}
void CombatWorld::setAlly(uint32_t a, uint32_t b) {
    relOverride_[a][b] = 2;
    relOverride_[b][a] = 2;
}
void CombatWorld::addToFaction(uint32_t ref, uint32_t faction, int rank) { extraFactions_[ref][faction] = rank; }

// ------------------------------------------------------------------ escena

void CombatWorld::setScene(CellScene* scene, CollisionWorld* cw) {
    // Lo que queda en la celda que se deja: salud de los vivos
    for (const Combatant& c : actors_) healthKeep_[c.ref] = c.health;
    for (const Combatant& c : actors_) keepRagdoll(c);
    grabbed_ = 0;
    actors_.clear();
    remount_ = false;
    projectiles_.clear();
    effects_.clear();
    bursts_.clear();
    objectFires_.clear();
    objectHits_.clear();
    queued_.clear();
    wantImpactFx(fistImpact_);
    marks_.clear();
    spouts_.clear();
    mines_.clear();
    casings_.clear();
    vatsCancel();
    areas_.clear();
    animReport_.clear();
    index_.clear();
    materials_.clear();
    aware_.clear();
    noises_.clear();
    havePrevFeet_ = false;
    if (scene) addArea(scene, cw);
    exterior_ = false;  // una celda interior (el exterior entra por addArea)
}

void CombatWorld::addArea(CellScene* scene, CollisionWorld* cw) {
    if (!scene) return;
    exterior_ = true;
    areas_.push_back({scene, cw});
    registerScene(scene, cw);
}

void CombatWorld::removeArea(const CellScene* scene) {
    for (size_t i = 0; i < actors_.size();) {
        if (actors_[i].scene != scene) { ++i; continue; }
        healthKeep_[actors_[i].ref] = actors_[i].health;
        keepRagdoll(actors_[i]);
        actors_.erase(actors_.begin() + long(i));
    }
    for (size_t i = 0; i < areas_.size();)
        if (areas_[i].scene == scene) areas_.erase(areas_.begin() + long(i));
        else ++i;
    for (auto it = materials_.begin(); it != materials_.end();)
        if (it->first.first == scene) it = materials_.erase(it);
        else ++it;
    mines_.erase(std::remove_if(mines_.begin(), mines_.end(), [scene](const Mine& m) { return m.scene == scene; }), mines_.end());
    rebuildIndex();
}

bool CombatWorld::setActorWeapon(uint32_t ref, uint32_t weapon) {
    Combatant* c = combatant(ref);
    if (!c || !c->scene || c->placement < 0) return false;
    if (!weapon && c->wielder) {  // una criatura, con las manos vacías
        wield(*c, 0);
        return c->fixedWeapon = true;
    }
    WeaponStats w;
    if (!readWeapon(esm_, weapon, w)) return false;
    if (c->creature && !canWield(*c, w)) return false;
    c->weapon = w;
    wantWeaponFx(w);
    c->hasWeapon = c->fixedWeapon = true;
    const Placement& p = c->scene->placements[size_t(c->placement)];
    int ri = p.model >= 0 && size_t(p.model) < c->scene->modelRig.size() ? c->scene->modelRig[size_t(p.model)] : -1;
    std::shared_ptr<const KfAnim> idle = ri >= 0 ? c->scene->rigs[size_t(ri)].anim : nullptr;
    c->anims = animsFor(*c, idle);
    if (ri >= 0) setupHolster(*c, c->scene->rigs[size_t(ri)]);
    return true;
}

const ActorRig* CombatWorld::rigOf(const Combatant& c) const {
    if (!c.scene || c.placement < 0) return nullptr;
    const int model = c.scene->placements[size_t(c.placement)].model;
    const int ri = model >= 0 && size_t(model) < c.scene->modelRig.size() ? c.scene->modelRig[size_t(model)] : -1;
    return ri < 0 ? nullptr : &c.scene->rigs[size_t(ri)];
}

void CombatWorld::rebuildIndex() {
    index_.clear();
    for (size_t i = 0; i < actors_.size(); ++i) index_[{actors_[i].scene, actors_[i].placement}] = i;
}

Combatant* CombatWorld::byPlacement(const CellScene* scene, int placement) {
    auto it = index_.find({scene, placement});
    if (it != index_.end() && it->second < actors_.size() && actors_[it->second].scene == scene &&
        actors_[it->second].placement == placement)
        return &actors_[it->second];
    // La lista cambió sin avisar (no debería): se rehace
    for (const Combatant& c : actors_)
        if (c.scene == scene && c.placement == placement) {
            rebuildIndex();
            return &actors_[index_[{scene, placement}]];
        }
    return nullptr;
}

// De qué huesos cuelga el arma sacada y guardada, según las marcas "prn:" de sus animaciones (ver WeaponHold)
void CombatWorld::setupHolster(Combatant& c, const ActorRig& rig) {
    if (!rig.skeleton) return;
    c.weaponNode = rig.skeleton->findNode("Weapon");
    c.rounds = c.hasWeapon ? std::max(1, c.weapon.clipSize) : 0;
    c.gripNode = c.holsterNode = c.backpackNode = c.gloveNode = -1;
    c.eyeUp = Combatant::kNoEye;
    if (!c.hasWeapon || !c.anims) return;
    if (c.weapon.embedded()) {
        // Parte del cuerpo: el tiro sale de su nodo. Las que no se mueven miran desde ahí (las del techo cuelgan por debajo)
        const int at = c.weapon.node.empty() ? -1 : rig.skeleton->findNode(c.weapon.node);
        c.nodeLocal = {};
        if (at >= 0) c.weaponNode = at;
        // En el Protectron no es del esqueleto: viene en una pieza aparte, que dice de qué hueso cuelga
        for (size_t i = 0; at < 0 && i < c.pieces.size() && !c.weapon.node.empty(); ++i) {
            std::vector<uint8_t> bytes;
            NifModel m;
            if (!data_.read(c.animDir + c.pieces[i], bytes) || !loadNif(bytes.data(), bytes.size(), m, nullptr)) continue;
            const int n = m.findNode(c.weapon.node);
            for (int k = n; k >= 0; k = m.nodes[size_t(k)].parent)
                if (const int bone = m.nodes[size_t(k)].prn.empty() ? -1 : rig.skeleton->findNode(m.nodes[size_t(k)].prn); bone >= 0) {
                    c.weaponNode = bone, c.nodeLocal = m.nodes[size_t(n)].world;
                    break;
                }
            if (n >= 0) break;
        }
        if (c.immobile && c.weaponNode >= 0 && c.anims->aim) {
            std::map<std::string, KfKey> keys;
            std::vector<NifXform> world;
            PoseFix fix = rig.fix;
            c.anims->aim->sample(0, keys);
            poseSkeleton(*rig.skeleton, keys, world, &fix);
            if (size_t(c.weaponNode) < world.size()) c.eyeUp = (world[size_t(c.weaponNode)] * c.nodeLocal).t[2] * c.scale;
        }
        return;
    }
    if (c.weaponNode < 0) return;
    if (std::string bone; c.weapon.anim == kAnimHandToHand) {
        c.glove = gloveModel(esm_, data_, c.weapon, bone);
        if (!bone.empty()) c.gloveNode = rig.skeleton->findNode(bone);
    }
    if (!c.anims->grip.bone.empty()) c.gripNode = rig.skeleton->findNode(c.anims->grip.bone);
    if (!c.anims->holster.bone.empty()) c.holsterNode = rig.skeleton->findNode(c.anims->holster.bone);
    std::tie(c.unfoldAt, c.foldAt) = c.weapon.anim == kAnimMelee1H || c.weapon.anim == kAnimMelee2H ? foldTimes(c.weapon.model, c.creature ? *anims_.humanSet(int(c.weapon.anim), nullptr) : *c.anims) : std::pair{-1.0f, -1.0f};
    if (c.weapon.anim == 8)  // pesadas (2hh): ametralladora, lanzallamas y láser gatling llevan mochila
        if (const std::string& bone = backpackBone(c.weapon.model); !bone.empty()) c.backpackNode = rig.skeleton->findNode(bone);
}

bool CombatWorld::rayWorld(const float o[3], const float dir[3], float maxDist, CollisionWorld::RayHit& hit,
                           const CellScene** scene) const {
    const bool wall = rayObjects(o, dir, maxDist, hit, scene);
    CollisionWorld::RayHit land;
    if (!rayTerrain(o, dir, wall ? hit.t : maxDist, land)) return wall;
    hit = land;
    if (scene) *scene = nullptr;
    return true;
}

bool CombatWorld::rayObjects(const float o[3], const float dir[3], float maxDist, CollisionWorld::RayHit& hit,
                             const CellScene** scene) const {
    bool any = false;
    for (const Area& a : areas_) {
        CollisionWorld::RayHit h;
        if (!a.cw || !a.cw->raycast(o, dir, maxDist, h)) continue;
        any = true;
        maxDist = h.t;
        hit = h;
        if (scene) *scene = a.scene;
    }
    return any;
}

bool CombatWorld::groundAt(float x, float y, float zTop, float zBottom, float& z) const {
    bool any = false;
    for (const Area& a : areas_) {
        float g;
        if (a.cw && a.cw->groundHeight(x, y, zTop, zBottom, g) && (!any || g > z)) z = g, any = true;
    }
    float h;
    if (terrain && exterior_ && terrain(x, y, h) && h <= zTop && h >= zBottom && (!any || h > z)) z = h, any = true;
    return any;
}

bool CombatWorld::clearLine(const float a[3], const float b[3]) const {
    for (const Area& r : areas_)
        if (r.cw && !r.cw->lineOfSight(a, b)) return false;
    return !terrainBetween(a, b);
}

void CombatWorld::walking(uint32_t actor, float speed) {
    if (Combatant* c = combatant(actor)) c->walk = speed;
}

bool CombatWorld::steer(const Combatant& a, const float to[3], float& dx, float& dy) {
    dx = to[0] - a.pos[0];
    dy = to[1] - a.pos[1];
    float next[3];
    if (dx * dx + dy * dy > 60 * 60 && query && query->navStep(a.ref, a.pos, to, next)) {
        float x = next[0] - a.pos[0], y = next[1] - a.pos[1];
        if (query->ashore(a.ref)) {  // en la orilla se queda
            dx = dy = 0;
            return true;
        }
        if (x * x + y * y > 1) {
            dx = x, dy = y;
            return true;
        }
    }
    return false;
}

void CombatWorld::registerScene(CellScene* scene_, CollisionWorld* cw_) {
    std::set<std::string> reported;
    for (size_t pi = 0; pi < scene_->placements.size(); ++pi) {
        const Placement& p = scene_->placements[pi];
        if (!p.actor && p.looks && brokenFx_.insert(p.baseId).second) {  // lo que se rompe: su fuego y su explosión, ya leídos
            Destruction d;
            if (readDestruction(esm_, p.baseId, d)) for (const DestroyStage& g : d.stages) wantBlastFx(g.explosion);
            for (int k = 0; k <= p.looks; ++k)
                for (const NifStageSpot& s : scene_->models[size_t(scene_->placements[pi + size_t(k)].model)].stages)
                    if (!s.blast) bursts_.want(bursts_.addOn(s.addOn));
        }
        if (!p.actor || !p.refId) continue;
        const Record* base = esm_.byFormId(p.baseId);
        if (!base || (base->type != fourcc("NPC_") && base->type != fourcc("CREA"))) continue;
        Combatant c;
        c.ref = p.refId;
        c.base = p.baseId;
        c.placement = int(pi);
        c.scene = scene_;
        c.cw = cw_;
        LeveledScope leveled(c.ref);
        loadStats(c, *base);
        c.restrained = restrained_.count(c.ref) != 0;
        auto hk = healthKeep_.find(c.ref);
        if (hk != healthKeep_.end()) c.health = std::min(hk->second, c.maxHealth);
        readHealth(c);
        c.scale = std::sqrt(p.m[0] * p.m[0] + p.m[1] * p.m[1] + p.m[2] * p.m[2]);
        if (!(c.scale > 0.01f)) c.scale = 1;
        float cp[3];
        // Desactivado al montar la celda no tiene cilindro en la colisión: su tamaño sale igual del modelo. Con los 120
        // por defecto, la ayuda al apuntar llevaba los tiros por encima de la cucaracha del cumpleaños
        if (!cw_ || !cw_->actorCylinderOf(int(pi), cp, c.radius, c.height)) actorSize(*scene_, p, c.radius, c.height);
        c.modelHeight = c.height / c.scale;
        syncFromScene(c);
        // Animaciones
        int ri = p.model >= 0 && size_t(p.model) < scene_->modelRig.size() ? scene_->modelRig[size_t(p.model)] : -1;
        std::shared_ptr<const KfAnim> idle = ri >= 0 ? scene_->rigs[size_t(ri)].anim : nullptr;
        if (c.creature) {
            const std::string folder = c.animDir + (c.hasWeapon ? " con " + std::string(weaponAnimPrefix(int(c.weapon.anim))) : "");
            c.anims = animsFor(c, idle);
            if (reported.insert(folder).second) {
                animReport_.push_back(folder + ": " + std::to_string(c.anims->loaded.size()) + " animaciones");
                for (const std::string& m : c.anims->missing) animReport_.push_back("  falta " + m);
            }
        } else {
            c.anims = animsFor(c, idle);
            std::string k = "persona " + std::to_string(c.hasWeapon ? int(c.weapon.anim) : -1);
            if (reported.insert(k).second) {
                animReport_.push_back(k + ": " + std::to_string(c.anims->loaded.size()) + " animaciones");
                for (const std::string& m : c.anims->missing) animReport_.push_back("  falta " + m);
            }
        }
        if (ri >= 0) setupHolster(c, scene_->rigs[size_t(ri)]);
        c.senseTime = float(actors_.size() % 14) / 14 * 0.2f;  // que no miren todos en el mismo fotograma
        actors_.push_back(std::move(c));
        Combatant& a = actors_.back();
        if (a.hasWeapon) wantWeaponFx(a.weapon);
        wantImpactFx(a.impactData);
        wantBodyFx(a);
        // Los que ya murieron en otra visita, o están muertos desde el principio: tendidos
        if (const Record* placed = esm_.byFormId(a.ref); placed && placedDead(esm_, *placed)) markBornDead(a.ref);
        if (dead_.count(a.ref)) {
            a.health = 0;
            a.state = Combatant::kDead;
            a.driven = true;
            // Con la que murió en la mano, no con la que elegiría ahora
            if (a.hasWeapon && !a.weapon.embedded() && actors && query && query->isActor(a.ref))
                for (uint32_t form : actors->equipped(a.ref))
                    if (std::any_of(a.arms.begin(), a.arms.end(), [form](const Combatant::Arm& m) { return m.w.formId == form; })) wield(a, form);
            if (!a.anims->deaths.empty()) {
                a.anim.play(a.anims->deaths[0], kClipDeath, false, 1, 0);
                a.anim.reverse = !a.anims->deathReverse.empty() && a.anims->deathReverse[0];
                a.anim.t = a.anims->deaths[0]->duration;
            } else if (a.anims->getUp) {
                a.anim.play(a.anims->getUp, kClipDeath, false, 1, 0);
                a.anim.reverse = true;
                a.anim.t = a.anims->getUp->duration;
            } else {
                a.anim.flip = 1;
                a.anim.flipHeight = a.modelHeight;
            }
            restoreRagdoll(a);
            if (!a.ragdoll) placeCorpse(a);
            if (cw_) cw_->setActorSolid(a.placement, false);
        }
    }
    rebuildIndex();
    registerMines(scene_);
}

void CombatWorld::syncFromScene(Combatant& c) {
    CellScene* scene_ = c.scene;
    if (!scene_ || c.placement < 0) return;
    const Placement& p = scene_->placements[size_t(c.placement)];
    c.pos[0] = p.m[12];
    c.pos[1] = p.m[13];
    c.pos[2] = p.m[14];
    c.yaw = std::atan2(p.m[4], p.m[5]);
    c.off = p.hidden;
    if (!c.off) noteWater(c);
}

void CombatWorld::writePlacement(Combatant& c) {
    CellScene* scene_ = c.scene;
    if (!scene_ || c.placement < 0) return;
    Placement& p = scene_->placements[size_t(c.placement)];
    float s = c.scale;
    float cz = std::cos(-c.yaw), sz = std::sin(-c.yaw);
    float d[3] = {c.pos[0] - p.m[12], c.pos[1] - p.m[13], c.pos[2] - p.m[14]};
    float m[16] = {cz * s, sz * s, 0, 0, -sz * s, cz * s, 0, 0, 0, 0, s, 0, c.pos[0], c.pos[1], c.pos[2], 1};
    std::memcpy(p.m, m, sizeof(m));
    for (int i = 0; i < 3; ++i) p.center[i] += d[i];
    if (c.cw) c.cw->updateActor(c.placement, c.pos);
    noteWater(c);
    if (d[0] != 0 || d[1] != 0 || d[2] != 0) {
        if (events) events->actorMoved(c.ref, c.pos, c.yaw);
        if (onActorMoved) onActorMoved(c.ref, c.pos, c.yaw);
    }
}

void CombatWorld::restWorld(const Combatant& c, std::vector<NifXform>& world) {
    CellScene* scene_ = c.scene;
    world.clear();
    if (!scene_ || c.placement < 0) return;
    const Placement& p = scene_->placements[size_t(c.placement)];
    int ri = p.model >= 0 && size_t(p.model) < scene_->modelRig.size() ? scene_->modelRig[size_t(p.model)] : -1;
    if (ri < 0) return;
    rigWorld(scene_->rigs[size_t(ri)], animTime_ + p.animPhase, world);
}

bool CombatWorld::actorPose(const CellScene* scene, int placement, std::vector<NifXform>& world) {
    Combatant* cp = byPlacement(scene, placement);
    if (!cp || !cp->driven) return false;
    // Mientras usa un mueble manda su animación, incluso al terminar de mezclar la marcha.
    if (query && cp->state != Combatant::kDead && cp->state != Combatant::kDown && query->gettingUp(cp->ref)) return false;
    Combatant& c = *cp;
    CellScene* scene_ = c.scene;
    const Placement& p = scene_->placements[size_t(placement)];
    int ri = p.model >= 0 && size_t(p.model) < scene_->modelRig.size() ? scene_->modelRig[size_t(p.model)] : -1;
    if (ri < 0) return false;
    const ActorRig& rig = scene_->rigs[size_t(ri)];
    drivenPose(c, rig, c.anim, world);
    // Muñones de los miembros cortados (en su hueso, antes de quitar el miembro del dibujo)
    c.gore.clear();
    if (c.limbsGone && c.bodyParts && !c.ashed && world.size() == rig.skeleton->nodes.size())
        for (const BodyPartDef& bp : c.bodyParts->parts) {
            if (!((c.limbsGone >> bp.limb) & 1) || bp.goreModel.empty() || bp.limb == kLimbTorso) continue;
            const std::string& bone = bp.goreBone.empty() ? bp.node : bp.goreBone;
            for (size_t i = 0; i < rig.skeleton->nodes.size(); ++i) {
                if (rig.skeleton->nodes[i].name != bone) continue;
                const NifXform& x = world[i];
                float m[16] = {x.r[0] * x.s, x.r[3] * x.s, x.r[6] * x.s, 0, x.r[1] * x.s, x.r[4] * x.s, x.r[7] * x.s, 0,
                               x.r[2] * x.s, x.r[5] * x.s, x.r[8] * x.s, 0, x.t[0], x.t[1], x.t[2], 1};
                HeldWeapon g;
                g.scene = c.scene;
                g.model = bp.goreModel;
                for (int col = 0; col < 4; ++col)
                    for (int row = 0; row < 4; ++row) {
                        float v = 0;
                        for (int k = 0; k < 4; ++k) v += p.m[k * 4 + row] * m[col * 4 + k];
                        g.m[col * 4 + row] = v;
                    }
                c.gore.push_back(std::move(g));
                break;
            }
        }
    hideGone(c, rig, world);
    // Apuntar arriba o abajo: gira desde Bip01 Spine1 hacia arriba alrededor del eje lateral del cuerpo
    if (std::fabs(c.aimPitch) > 0.02f && c.state != Combatant::kDead && c.state != Combatant::kDown) {
        const NifModel& skel = *rig.skeleton;
        int sp = -1;
        for (size_t i = 0; i < skel.nodes.size() && sp < 0; ++i)
            if (skel.nodes[i].name == (c.immobile ? "Bip01 Pitch" : "Bip01 Spine1")) sp = int(i);  // las torretas, su bisagra
        if (sp >= 0 && world.size() == skel.nodes.size()) {
            const float a = c.aimPitch, ca = std::cos(a), sa = std::sin(a);
            const float R[9] = {1, 0, 0, 0, ca, -sa, 0, sa, ca};  // Rx: el frente (+Y) sube hacia +Z
            const float o[3] = {world[size_t(sp)].t[0], world[size_t(sp)].t[1], world[size_t(sp)].t[2]};
            for (size_t i = 0; i < skel.nodes.size(); ++i) {
                bool under = false;
                for (int k = int(i); k >= 0 && !under; k = skel.nodes[size_t(k)].parent) under = k == sp;
                if (!under) continue;
                NifXform& x = world[i];
                float d[3] = {x.t[0] - o[0], x.t[1] - o[1], x.t[2] - o[2]};
                for (int r = 0; r < 3; ++r) x.t[r] = o[r] + R[r * 3] * d[0] + R[r * 3 + 1] * d[1] + R[r * 3 + 2] * d[2];
                float m[9];
                for (int r = 0; r < 3; ++r)
                    for (int col = 0; col < 3; ++col)
                        m[r * 3 + col] = R[r * 3] * x.r[col] + R[r * 3 + 1] * x.r[3 + col] + R[r * 3 + 2] * x.r[6 + col];
                std::memcpy(x.r, m, sizeof(m));
            }
        }
    }
    return true;
}

bool Combatant::unfolded() const {
    if (unfoldAt < 0) return false;
    if (weaponOut) return anim.clip != kClipEquip || anim.finished() || anim.t >= unfoldAt;
    return anim.clip == kClipUnequip && !anim.finished() && anim.t < foldAt;
}

NifXform CombatWorld::weaponPlace(const Combatant& c, const std::vector<NifXform>& world) const {
    const NifXform& node = world[size_t(c.weaponNode)];
    if (!c.anims) return node;
    const CombatAnimSet& s = *c.anims;
    const auto valid = [&](int n) { return n >= 0 && size_t(n) < world.size(); };
    // Sacándola o guardándola: la pista del arma va respecto a la funda o a la mano según se haya pasado la marca
    const bool drawing = c.weaponOut && c.anim.clip == kClipEquip && !c.anim.finished();
    const bool stowing = !c.weaponOut && c.anim.clip == kClipUnequip && !c.anim.finished();
    NifXform local;
    if ((drawing || stowing) && c.anim.cur && weaponTrack(*c.anim.cur, c.anim.t, local)) {
        const bool stowed = drawing ? c.anim.t < s.attachTime : c.anim.t >= s.detachTime;
        const int bone = stowed ? c.holsterNode : c.gripNode;
        if (stowed && s.keepsInHand) local = s.grip.local;
        if (valid(bone)) return world[size_t(bone)] * local;
    }
    if (!c.weaponOut && valid(c.holsterNode)) return world[size_t(c.holsterNode)] * s.holster.local;
    if (!valid(c.gripNode)) return node;
    // Sacada: el nodo del esqueleto (que cuelga de la mano) vale si la animación lo mueve; si no, donde lo dejó sacarla
    const ActorRig* rig = nullptr;
    if (c.scene && c.placement >= 0) {
        const int m = c.scene->placements[size_t(c.placement)].model;
        const int ri = m >= 0 && size_t(m) < c.scene->modelRig.size() ? c.scene->modelRig[size_t(m)] : -1;
        if (ri >= 0) rig = &c.scene->rigs[size_t(ri)];
    }
    const bool moved = c.driven && !c.ragdoll && c.anim.cur &&
                       std::any_of(c.anim.cur->tracks.begin(), c.anim.cur->tracks.end(), [](const KfTrack& k) { return k.node == "weapon"; });
    if (moved && rig && rig->skeleton && rig->skeleton->nodes[size_t(c.weaponNode)].parent == c.gripNode) return node;
    return world[size_t(c.gripNode)] * s.grip.local;
}

void CombatWorld::notePose(const CellScene* scene, int placement, const std::vector<NifXform>& world, const std::vector<IdleObject>* objects) {
    Combatant* cp = byPlacement(scene, placement);
    if (!cp) return;
    Combatant& c = *cp;
    c.weaponShown = false;
    const float* pm = scene->placements[size_t(placement)].m;
    const auto toWorld = [pm](const NifXform& x, float* out) {
        const float m[16] = {x.r[0] * x.s, x.r[3] * x.s, x.r[6] * x.s, 0, x.r[1] * x.s, x.r[4] * x.s, x.r[7] * x.s, 0,
                             x.r[2] * x.s, x.r[5] * x.s, x.r[8] * x.s, 0, x.t[0], x.t[1], x.t[2], 1};
        for (int col = 0; col < 4; ++col)
            for (int row = 0; row < 4; ++row) {
                float v = 0;
                for (int k = 0; k < 4; ++k) v += pm[k * 4 + row] * m[col * 4 + k];
                out[col * 4 + row] = v;
            }
    };
    c.props.clear();
    if (objects)
        for (const IdleObject& o : *objects) {
            HeldWeapon& h = c.props.emplace_back();
            h.scene = scene, h.owner = c.ref, h.model = o.model;
            toWorld(o.at, h.m);
        }
    if (!c.hasWeapon || (c.weapon.model.empty() && !c.weapon.embedded() && c.gloveNode < 0) || c.weaponNode < 0 || size_t(c.weaponNode) >= world.size())
        return;
    // Al muerto que le han quitado el arma ya no se le ve
    if (c.state == Combatant::kDead && !c.fixedWeapon && !c.weapon.embedded() && actors && query && query->isActor(c.ref) &&
        !actors->itemCount(c.ref, c.weapon.formId))
        return;
    // Las nudilleras se ponen como un guante: cuelgan del dedo y solo se ven mientras están sacadas
    if (c.gloveNode >= 0 && size_t(c.gloveNode) < world.size()) {
        const bool moving = c.anims && !c.anim.finished();
        const bool on = moving && c.weaponOut && c.anim.clip == kClipEquip      ? c.anim.t >= c.anims->attachTime
                        : moving && !c.weaponOut && c.anim.clip == kClipUnequip ? c.anim.t < c.anims->detachTime
                                                                                : c.weaponOut;
        if (!on) return;
        toWorld(world[size_t(c.gloveNode)], c.weaponM);
        c.weaponShown = true;
        return;
    }
    toWorld(c.weapon.embedded() ? world[size_t(c.weaponNode)] * c.nodeLocal : weaponPlace(c, world), c.weaponM);
    if (c.backpackNode >= 0 && size_t(c.backpackNode) < world.size()) toWorld(world[size_t(c.backpackNode)], c.backpackM);
    c.weaponShown = true;
}

bool CombatWorld::drawWeapon(Combatant& a) {
    if (a.weaponOut) return a.anim.clip == kClipEquip && !a.anim.finished();
    a.weaponOut = true;
    if (!a.hasWeapon || !a.anims || !a.anims->equip) return false;
    playClip(a, kClipEquip, false, 1, 0.15f);
    sound(a.weapon.soundEquip, a.pos);
    return true;
}

bool CombatWorld::holsterWeapon(Combatant& a) {
    if (!a.weaponOut) return a.anim.clip == kClipUnequip && !a.anim.finished();
    a.weaponOut = false;
    if (!a.hasWeapon || !a.anims || !a.anims->unequip || a.state == Combatant::kDead) return false;
    playClip(a, kClipUnequip, false, 1, 0.15f);
    sound(a.weapon.soundUnequip, a.pos);
    return true;
}

void CombatWorld::reloadActor(Combatant& a) {
    a.rounds = std::max(1, a.weapon.clipSize);
    if (spendsAmmo(a)) a.rounds = std::min(a.rounds, actors->itemCount(a.ref, a.weapon.ammo));
    if (!a.anims || a.anims->reloads.empty()) {
        a.attackCd = std::max(a.attackCd, a.weapon.reloadTime);
        return;
    }
    // La animación dura lo que dice el arma (más o menos)
    playClip(a, kClipReload, false, 1, 0.1f);
    if (a.anim.clip == kClipReload && a.anim.cur && a.anim.cur->duration > 0)
        a.anim.rate = std::clamp(a.anim.cur->duration / std::max(0.3f, a.weapon.reloadTime), 0.6f, 1.8f);
    say("  " + a.edid + " recarga");
}

void CombatWorld::playBase(Combatant& a, int clip, float rate) {
    if (!a.anims || clip < 0) {
        a.anim.setBase(nullptr);
        return;
    }
    const CombatAnimSet& s = *a.anims;
    std::shared_ptr<const KfAnim> k;
    switch (clip) {
        case kClipWalk: k = s.walk; break;
        case kClipRun: k = s.run; break;
        case kClipLeft: k = s.left ? s.left : s.run; break;
        case kClipRight: k = s.right ? s.right : s.run; break;
        case kClipBack: k = s.back ? s.back : s.run; break;
        case kClipTurnLeft: k = s.turnLeft; break;
        case kClipTurnRight: k = s.turnRight; break;
        case kClipWalkRest: k = s.walkRest; break;
        case kClipRunRest: k = s.runRest; break;
        default: break;
    }
    if (a.swimming)
        if (const auto& swim = s.swimClip(clip)) k = swim;
    a.anim.setBase(k, rate);
}

void CombatWorld::playClip(Combatant& a, int clip, bool loop, float rate, float fade, bool restart) {
    if (!a.anims) return;
    std::shared_ptr<const KfAnim> k;
    const CombatAnimSet& s = *a.anims;
    size_t deathPick = 0;
    switch (clip) {
        case kClipIdle: k = a.anims->aim ? a.anims->aim : a.anims->idle; break;
        case kClipWalk: k = a.anims->walk; break;
        case kClipRun: k = a.anims->run; break;
        case kClipHit: k = a.anims->hit; break;
        case kClipReload: {
            size_t i = a.hasWeapon ? a.weapon.reloadAnim : 0;
            if (i < s.reloads.size() && s.reloads[i]) k = s.reloads[i];
            else
                for (const auto& r : s.reloads)
                    if (r) { k = r; break; }
            break;
        }
        case kClipRest: k = a.anims->idle; break;
        case kClipEquip: k = s.equip; break;
        case kClipUnequip: k = s.unequip; break;
        case kClipTurnLeft: k = s.turnLeft; break;
        case kClipTurnRight: k = s.turnRight; break;
        case kClipLeft: k = s.left ? s.left : s.run; break;
        case kClipRight: k = s.right ? s.right : s.run; break;
        case kClipBack: k = s.back ? s.back : s.run; break;
        case kClipAid: k = s.aid; break;
        case kClipBlock: k = s.block; break;
        case kClipBlockHit: k = s.blockHit ? s.blockHit : s.block; break;
        case kClipWalkRest: k = s.walkRest; break;
        case kClipRunRest: k = s.runRest; break;
        case kClipAttack:
            if (!a.anims->attacks.empty()) k = a.anims->attacks[size_t(rnd() * a.anims->attacks.size()) % a.anims->attacks.size()];
            break;
        case kClipDeath:
            if (!a.anims->deaths.empty()) {
                deathPick = size_t(rnd() * a.anims->deaths.size()) % a.anims->deaths.size();
                k = a.anims->deaths[deathPick];
            }
            break;
        case kClipGetUp:
            // La caída que hizo, hacia delante (acaba de pie)
            if (a.anim.clip == kClipDeath && a.anim.reverse) k = a.anim.cur;
    }
    if (a.swimming)
        if (const auto& swim = s.swimClip(clip)) k = swim;
    if (!k) k = a.anims->idle;
    if (!k) return;
    a.anim.steady = a.wielder;
    const bool fresh = restart || k != a.anim.cur || clip != a.anim.clip || a.anim.finished();
    a.anim.play(k, clip, loop, rate, fade, restart);
    if (clip == kClipDeath && deathPick < s.deathReverse.size() && s.deathReverse[deathPick] && k == s.deaths[deathPick]) {
        a.anim.reverse = true;
        a.anim.deathFixed = false;
    }
    if (clip == kClipAttack && s.attackFrom > 0) a.anim.t = std::min(s.attackFrom, k->duration);  // ya dando vueltas
    // Moviéndose con el arma fuera, de cintura para arriba apunta. Con un tiro o una recarga encima da igual: mandan más
    if (s.layered) {
        const bool moving = clip == kClipWalk || clip == kClipRun || clip == kClipLeft || clip == kClipRight || clip == kClipBack || clip == kClipTurnLeft || clip == kClipTurnRight;
        if (moving && a.weaponOut) a.anim.setOver(s.aim);
        else if (clip != kClipAttack && clip != kClipReload && clip != kClipHit) a.anim.setOver(nullptr);
    }
    a.driven = true;
    if (fresh && onClip) onClip(a, clip, anims_.nameOf(k.get()));
}

// ------------------------------------------------------------------ hostilidad

namespace {
// Relaciones de una facción (FACT XNAM: facción, modificador, reacción 0 neutral / 1 enemigo / 2 aliado / 3 amigo)
const std::vector<std::pair<uint32_t, int>>& factionRelations(const EsmFile& esm, uint32_t fac) {
    static std::map<const EsmFile*, std::map<uint32_t, std::vector<std::pair<uint32_t, int>>>> cache;
    auto& m = cache[&esm];
    auto it = m.find(fac);
    if (it != m.end()) return it->second;
    auto& v = m[fac];
    if (const Record* r = esm.byFormId(fac); r && r->type == fourcc("FACT")) {
        Subs s;
        if (esm.subRecords(*r, s.s, s.scratch))
            for (const SubRecord& x : s.s)
                if (x.type == fourcc("XNAM") && x.size >= 12) v.push_back({u32(x.data), int(u32(x.data + 8))});
    }
    return v;
}
}  // namespace

int CombatWorld::reaction(const Combatant& a, uint32_t other) const {
    // Compañeros del jugador (SetPlayerTeammate): de su lado, también para los que no saben de ellos
    if (query && ((other == kHookPlayerRef && query->isTeammate(a.ref)) || (a.ref != other && query->isTeammate(other) &&
                                                                          query->isTeammate(a.ref))))
        return 2;
    if (query)
        if (int r = query->reaction(a.ref, other); r >= 0) return r;
    auto inFaction = [&](uint32_t ref, uint32_t fac) -> bool {
        if (query) return query->factionRank(ref, fac) >= 0;
        auto ex = extraFactions_.find(ref);
        if (ex != extraFactions_.end() && ex->second.count(fac)) return true;
        for (const Combatant& c : actors_)
            if (c.ref == ref) return std::find(c.factions.begin(), c.factions.end(), fac) != c.factions.end();
        return false;
    };
    bool enemy = false, friendly = false;
    int best = 0;
    for (uint32_t fa : a.factions) {
        auto consider = [&](uint32_t x, int r) {
            if (!inFaction(other, x)) return;
            if (r == 1) enemy = true;
            else if (r >= 2) { friendly = true; best = std::max(best, r); }
        };
        auto ov = relOverride_.find(fa);
        if (ov != relOverride_.end())
            for (const auto& [x, r] : ov->second) consider(x, r);
        for (const auto& [x, r] : factionRelations(esm_, fa)) {
            if (ov != relOverride_.end() && ov->second.count(x)) continue;
            consider(x, r);
        }
    }
    if (enemy) return 1;
    return friendly ? best : 0;
}

bool CombatWorld::wouldAttack(const Combatant& a, uint32_t other) const {
    const int r = reaction(a, other);
    if (r >= 2) return false;
    // Quien está de parte del jugador no va a por sus compañeros porque no los conozca (las torretas pasadas a su bando)
    if (r == 0 && other != kHookPlayerRef && query && query->isTeammate(other) && reaction(a, kHookPlayerRef) >= 2) return false;
    switch (a.aggression) {
        case 0: return guards(a) && !(query && query->isUnconscious(a.ref));  // los de radio de agresión; sin sentido, apagados
        case 1: return r == 1;  // agresivo: inicia la pelea con enemigos, no con neutrales
        default: return true;
    }
}

bool CombatWorld::wary(const Combatant& a, uint32_t other) const {
    if (!guards(a)) return false;
    if (a.aggression == 0) return wouldAttack(a, other);
    if (reaction(a, other) != 0 || (query && query->isUnconscious(a.ref))) return false;
    return other == kHookPlayerRef || !query || !query->isTeammate(other) || reaction(a, kHookPlayerRef) < 2;
}

bool CombatWorld::hostileTo(const Combatant& a, uint32_t other) const {
    // Los de agresividad 0 no buscan pelea; lo de su radio, en warnThink (combat_ai.cpp)
    return a.grudges.count(other) || (a.aggression > 0 && wouldAttack(a, other));
}

bool CombatWorld::trespassed(const Combatant& a, uint32_t other) const {
    if (!wary(a, other)) return false;
    const auto near = [&](const Target& t) { return t.valid && std::hypot(t.pos[0] - a.pos[0], t.pos[1] - a.pos[1], t.pos[2] - a.pos[2]) < a.aggroRadius; };
    return near(targetOf(other)) || (other == kHookPlayerRef && (near(guests_[0].at) || near(guests_[1].at)));
}

uint32_t CombatWorld::warningAt(uint32_t ref) {
    const Combatant* c = combatant(ref);
    return c ? groupOf(c->warnAt) : 0;
}

CombatWorld::Target CombatWorld::targetOf(uint32_t ref) const {
    if (isVisitor(ref)) return guests_[kVisitor - ref].at;
    Target t;
    t.ref = ref;
    if (ref == kHookPlayerRef) {
        if (playerDead_ || !haveInput_) return t;
        std::memcpy(t.pos, input_.feet, sizeof(t.pos));
        std::memcpy(t.eye, input_.eye, sizeof(t.eye));
        t.radius = 18;
        t.valid = true;
        return t;
    }
    for (const Combatant& c : actors_)
        if (c.ref == ref) {
            if (c.off || c.state == Combatant::kDead) return t;
            std::memcpy(t.pos, c.pos, sizeof(t.pos));
            eyeOf(c, t.eye);
            t.radius = c.radius;
            t.valid = true;
        }
    return t;
}

void CombatWorld::eyeOf(const Combatant& a, float out[3]) const {
    out[0] = a.pos[0];
    out[1] = a.pos[1];
    out[2] = a.pos[2] + (a.eyeUp < Combatant::kNoEye ? a.eyeUp : std::max(8.0f, a.height * 0.85f));
}

bool CombatWorld::canSee(const Combatant& a, const float eye[3]) const {
    float e[3];
    eyeOf(a, e);
    return clearLine(e, eye);
}

bool CombatWorld::seesTarget(Combatant& a, const Target& t, float dt) {
    a.sightTime -= dt;
    if (a.sightTime > 0 && a.sightOf == t.ref) return a.sight;
    a.sightOf = t.ref;
    a.sightTime = 0.08f + 0.005f * float(a.ref % 9);  // cada uno a su ritmo, para que no miren todos a la vez
    return a.sight = canSee(a, t.eye);
}

void CombatWorld::beginCombat(Combatant& a, uint32_t target) {
    if (a.state == Combatant::kDead || a.state == Combatant::kDown || dead_.count(a.ref) || target == a.ref) return;
    bool was = fighting_.count(a.ref) != 0;
    fighting_[a.ref] = target;
    // Contra el jugador (lo ha visto, le han pegado o lo manda un guion): sabe dónde está; si no lo ve, lo busca
    if (target == kHookPlayerRef && haveInput_) {
        Awareness& w = aware_[a.ref];
        w.meter = std::max(w.meter, 100.0f);
        if (w.level != kSeen) w.level = kLost, w.since = 0;
        std::memcpy(w.last, visitorActs_ && guests_[acting_].at.ref ? guests_[acting_].at.pos : input_.feet, sizeof(w.last));
        w.hasLast = true;
    }
    if (a.state == Combatant::kIdle) {
        a.state = Combatant::kChase;
        a.stateTime = 0;
        a.attackCd = 0.3f + rnd() * 0.5f;
    }
    if (!was) {
        fightTime_[a.ref] = 0;
        if (a.soundAware) sound(a.soundAware, a.pos);
        say("  combate: " + a.edid + " ataca a " + (target == kHookPlayerRef ? std::string("jugador") : (query ? query->editorId(target) : std::to_string(target))) +
            (target != kHookPlayerRef ? "" : a.grudges.count(target) ? " (le ha dado)" : reaction(a, target) == 1 ? " (enemigo)" : " (neutral)"));
        if (events) events->combatStarted(a.ref, target);
    }
}

void CombatWorld::startCombat(uint32_t actor, uint32_t target) {
    if (!target) target = kHookPlayerRef;
    if (Combatant* c = combatant(actor)) beginCombat(*c, target);
    else CombatHooks::startCombat(actor, target);
}

void CombatWorld::stopCombat(uint32_t actor) {
    CombatHooks::stopCombat(actor);
    friendHits_.erase(actor);
    attacked_.erase(actor);
    if (Combatant* c = combatant(actor)) {
        if (c->state != Combatant::kDead && c->state != Combatant::kDown) {
            c->state = Combatant::kIdle;
            c->grudges.clear();
            c->threatTime = 0, c->scared = c->searching = false, c->fireTime = -1, c->searches = 0;
            playClip(*c, kClipIdle, true);
        }
    }
}

// ------------------------------------------------------------------ daño y muerte

ImpactMaterial CombatWorld::materialAt(const CellScene* scene, int placement) {
    // Sin colocación: el suelo del exterior (tierra) o algo de la celda sin modelo (piedra)
    if (!scene || placement < 0 || size_t(placement) >= scene->placements.size()) return areas_.size() > 1 ? kMatDirt : kMatStone;
    int model = scene->placements[size_t(placement)].model;
    if (model < 0 || size_t(model) >= scene->modelKeys.size()) return kMatStone;
    auto it = materials_.find({scene, model});
    if (it != materials_.end()) return ImpactMaterial(it->second);
    std::vector<std::string> tex;
    if (size_t(model) < scene->shapeTexture.size())
        for (int ti : scene->shapeTexture[size_t(model)])
            if (ti >= 0 && size_t(ti) < scene->textures.size()) tex.push_back(scene->textures[size_t(ti)]);
    ImpactMaterial m = guessMaterial(scene->modelKeys[size_t(model)], tex);
    materials_[{scene, model}] = m;
    return m;
}

void CombatWorld::assistFriends(const Combatant& victim, uint32_t attacker) {
    for (Combatant& h : actors_) {
        if (h.ref == victim.ref || h.ref == attacker || h.off || h.assistance <= 0) continue;
        if (h.state == Combatant::kDead || h.state == Combatant::kDown || fighting_.count(h.ref)) continue;
        float dx = h.pos[0] - victim.pos[0], dy = h.pos[1] - victim.pos[1];
        if (dx * dx + dy * dy > 1500.0f * 1500.0f) continue;
        // Nadie defiende a otro de su propio bando: un compañero no ayuda contra el jugador ni contra los suyos
        if (reaction(h, attacker) == 2) continue;
        int r = reaction(h, victim.ref);
        bool sameFaction = false;
        for (uint32_t f : h.factions)
            sameFaction |= std::find(victim.factions.begin(), victim.factions.end(), f) != victim.factions.end();
        // asistencia 1: ayuda a los aliados; 2: también a los amigos
        if (r == 2 || sameFaction || (h.assistance >= 2 && r == 3)) {
            h.grudges.insert(attacker);
            beginCombat(h, attacker);
        }
    }
}

void CombatWorld::readHealth(Combatant& c) {
    if (!actors) return;
    const float most = float(actors->getPermanentAV(c.ref, 16));
    if (most <= 0) return;
    c.maxHealth = most;
    c.health = std::min(most, float(actors->getAV(c.ref, 16)));
}

float CombatWorld::strike(uint32_t attacker, uint32_t target, uint32_t weapon, bool melee, float damage, float critDamage,
                          float critChance, float& limb) {
    if (!actors) return rnd() < 0.05f * critChance ? damage + critDamage : damage;
    if (target != kHookPlayerRef) {
        const Combatant* v = combatant(target);
        if (!v || v->state == Combatant::kDead || (v->state == Combatant::kDown && v->health <= 0) ||
            (query && query->isGhost(target)))
            return 0;
    }
    ActorHooks::HitInfo h;
    h.attacker = attacker, h.target = target, h.weapon = weapon;
    h.melee = melee;
    h.damage = damage, h.critDamage = critDamage, h.critChance = critChance, h.limb = limb;
    // Por sorpresa: agachado y el objetivo no lo ve (como el juego: no basta con que no esté peleando)
    h.sneak = attacker == kHookPlayerRef && query && query->playerSneaking() && detectionLevel(target, kHookPlayerRef) != kSeen;
    actors->hit(h);
    limb = float(h.limb);
    if (Combatant* v = combatant(target)) v->lastCrit = h.critical;
    if (h.critical && attacker == kHookPlayerRef) say(h.sneak ? "  crítico por sorpresa" : "  crítico");
    return float(h.damage);
}

void CombatWorld::applyDamage(Combatant& v, float dmg, int part, uint32_t attacker, uint32_t weapon, float limbMult) {
    if (v.state == Combatant::kDead || (v.state == Combatant::kDown && v.health <= 0) || dmg <= 0) return;
    if (query && query->isGhost(v.ref)) return;
    v.lastHitLimb = limbOfBodyPart(part);
    v.lastExplosive = explosiveHit_;
    v.lastWeapon = weapon;
    if (query) v.essential = query->isEssential(v.ref);
    float d = dmg * partMult(part) * (attacker == kHookPlayerRef ? byPlayer : 1.0f);
    if (actors) actors->damageAV(v.ref, 16, d);
    v.health -= d;
    readHealth(v);
    v.limb[part] = std::max(0.0f, v.limb[part] - d * limbMult * 100.0f / std::max(v.maxHealth, 1.0f));
    v.lastDamage = d;
    v.lastAttacker = attacker;
    if (attacker == kHookPlayerRef) watched_ = v.ref, watchLeft_ = kWatchHold;  // su salud, en el visor
    // Para los guiones: le han atacado, y si fue un amigo (fuego amigo: las frases de "cuidado con dónde disparas")
    if (attacker && attacker != v.ref) {
        attacked_.insert(v.ref);
        const Combatant* a = combatant(attacker);
        const bool friendly = attacker == kHookPlayerRef ? (query && query->isTeammate(v.ref)) || reaction(v, attacker) >= 2
                                                         : a && reaction(v, attacker) >= 2;
        if (friendly && combatTarget(v.ref) != attacker) ++friendHits_[v.ref];
    }
    for (int k = 0; k < kPartCount; ++k)
        if (v.limb[k] <= 0 && !(v.crippledSaid & (1 << k)) && k != kPartTorso) {
            v.crippledSaid |= uint8_t(1 << k);
            say("  " + v.edid + ": " + bodyPartName(k) + " tullido");
        }
    say("  " + v.edid + " recibe " + std::to_string(int(std::lround(d))) + " en " + bodyPartName(part) + " (salud " +
        std::to_string(int(std::max(0.0f, v.health))) + "/" + std::to_string(int(v.maxHealth)) + ")");
    if (events) events->actorHit(v.ref, attacker, weapon);
    if (v.soundHit) sound(v.soundHit, v.pos);
    if (v.health <= 0) {
        if (v.essential) {
            // Esencial: cae inconsciente un rato y se levanta
            v.health = 0;
            v.state = Combatant::kDown;
            v.downTime = 10;
            CombatHooks::stopCombat(v.ref);
            playClip(v, kClipDeath, false, 1, 0.1f);
            say("  " + v.edid + " queda inconsciente (esencial)");
        } else {
            v.killLimb = v.lastHitLimb;
            die(v, attacker);
        }
        return;
    }
    // Acusa el golpe si no está atacando. Como el original (Actor::HitMe), solo en una parte ya tullida, y el gesto sale del
    // árbol IDLE, también el de cada criatura. Sin el ajuste Extra Gestures, un tirón de vez en cuando
    std::shared_ptr<const KfAnim> hk;
    if (query && query->gestures()) {
        if (v.limb[part] <= 0)
            if (const std::string kf = query->hitIdle(v.ref, v.lastHitLimb); !kf.empty()) hk = anims_.load(BsaArchive::normalize("meshes\\" + kf));
    } else if (v.anims && rnd() < 0.6f) {
        hk = v.anims->hitPart[std::clamp(part, 0, 5)];
        if (!hk) hk = v.anims->hit;
    }
    if (v.state != Combatant::kMelee && v.state != Combatant::kBlock && hk && hk->duration > 0 &&
        !(v.anim.clip == kClipEquip && !v.anim.finished())) {
        v.anim.play(hk, kClipHit, false, 1, 0.08f, true);
        v.driven = true;
        if (onClip) onClip(v, kClipHit, anims_.nameOf(hk.get()));
        v.hitStun = std::min(0.5f, hk->duration);
    }
    // Responde o huye, y avisa a los suyos
    // Un disparo de los suyos que se cruza no es una pelea nueva (fuego amigo)
    bool friendly = false;
    if (attacker && attacker != kHookPlayerRef)
        if (const Combatant* at = combatant(attacker)) {
            friendly = reaction(v, attacker) >= 2;
            for (uint32_t f : v.factions)
                friendly |= std::find(at->factions.begin(), at->factions.end(), f) != at->factions.end();
        }
    // Un compañero del jugador aguanta los tiros que se le escapan al jugador
    if (attacker == kHookPlayerRef && query && query->isTeammate(v.ref)) friendly = true;
    if (attacker && attacker != v.ref && !friendly) {
        v.grudges.insert(attacker);
        if (!fighting_.count(v.ref)) beginCombat(v, attacker);
        assistFriends(v, attacker);
    }
}

// La caída sin física: la animación de muerte o, si no la trae, al suelo de golpe
void CombatWorld::dropAnimated(Combatant& v) {
    if (v.anims && !v.anims->deaths.empty()) {
        playClip(v, kClipDeath, false, 1, 0.1f);
    } else if (v.anims && v.anims->getUp) {
        // Sin animación de muerte pero con la de levantarse (la cucaracha): esa, al revés, y se queda tendida
        v.anim.play(v.anims->getUp, kClipDeath, false, 2.2f, 0.1f);
        v.anim.reverse = true;
        v.anim.deathFixed = false;
        v.driven = true;
        if (onClip) onClip(v, kClipDeath, anims_.nameOf(v.anims->getUp.get()) + " (al revés)");
    } else {
        // Sin animación de muerte ni sitio para otra caída con física: al suelo desde su postura de reposo, como al volver a la celda
        v.anim = CombatAnimState{};
        v.anim.flip = 0;
        v.anim.flipHeight = v.modelHeight;
        v.driven = true;
    }
}

void CombatWorld::die(Combatant& v, uint32_t killer) {
    vatsKill_ |= vatsMode_ == 2 && killer == kHookPlayerRef && !stranger_.ref;
    // Cómo queda tendido: el golpe de frente lo tira de espaldas (boca arriba); de lado, sobre el otro costado
    {
        uint8_t lie = 1;
        float from[3];
        bool have = false;
        if (killer == kHookPlayerRef) std::memcpy(from, visitorActs_ ? guests_[acting_].at.pos : input_.feet, sizeof(from)), have = haveInput_ || visitorActs_;
        else if (const Combatant* k = combatant(killer)) std::memcpy(from, k->pos, sizeof(from)), have = true;
        if (have) {
            const float ang = std::remainder(std::atan2(from[0] - v.pos[0], from[1] - v.pos[1]) - v.yaw, 6.2831853f);
            if (std::fabs(ang) > 2.0f) lie &= ~1u;           // por la espalda: cae de bruces
            if (ang < 0) lie |= 2;  // desde su izquierda lo empuja a la derecha: cae sobre ese costado, el izquierdo arriba
        }
        lying_[v.ref] = lie;
    }
    v.health = 0;
    v.state = Combatant::kDead;
    v.stateTime = 0;
    v.anim.sloped = v.anim.deathFixed = false;
    dead_.insert(v.ref);
    fighting_.erase(v.ref);
    fightTime_.erase(v.ref);
    if (v.soundDeath) sound(v.soundDeath, v.pos);
    // Con física si está cerca; si no, la animación
    float going[3] = {v.moveDir[0] * v.moveSpeed, v.moveDir[1] * v.moveSpeed, 0};
    if (v.pushTime > 0) {  // lo acaba de empujar una explosión
        const float sp = std::sqrt(v.push[0] * v.push[0] + v.push[1] * v.push[1]);
        going[0] = v.push[0] * 0.6f, going[1] = v.push[1] * 0.6f, going[2] = sp * 0.3f;
    }
    if (startRagdoll(v, going)) {
        v.pushTime = 0;
        if (haveHit_) {
            bodyHit(v, hitAt_, hitDir_, v.lastDamage);
        } else if (const Combatant* k = combatant(killer); (k || (killer == kHookPlayerRef && haveInput_)) && !v.lastExplosive) {
            // Golpe cuerpo a cuerpo: desde quien lo da, a la altura del pecho
            const float* f = k ? k->pos : visitorActs_ ? guests_[acting_].at.pos : input_.feet;
            float d[3] = {v.pos[0] - f[0], v.pos[1] - f[1], 0};
            const float l = std::max(1.0f, std::sqrt(d[0] * d[0] + d[1] * d[1]));
            d[0] /= l, d[1] /= l;
            const float at[3] = {v.pos[0], v.pos[1], v.pos[2] + v.height * 0.7f};
            bodyHit(v, at, d, v.lastDamage);
        }
    } else {
        dropAnimated(v);
    }
    if (v.cw) v.cw->setActorSolid(v.placement, false);
    say("  " + v.edid + " muere");
    // Crítico de un arma de energía que desintegra (su efecto se llama así): ceniza o baba (plasma)
    bool melted = false;
    if (v.lastCrit && v.lastWeapon) {
        WeaponStats w;
        if (readWeapon(esm_, v.lastWeapon, w) && w.critEffect)
            if (const Record* e = esm_.byFormId(w.critEffect)) {
                const std::string n = esm_.editorId(*e);
                if (n.find("Disintegrat") != std::string::npos) {
                    attachAshPile(v.ref, 0);
                    if (n.find("Plasma") != std::string::npos) v.ashModel = "Effects\\GooPile01.NIF";
                    melted = true;
                }
            }
    }
    if (!melted) dismember(v);
    if (visited() && (killer == kHookPlayerRef || (killer && query && query->isTeammate(killer)))) {  // la experiencia, para los dos
        f3net::Fight e;
        e.type = f3net::Fight::Kill, e.attacker = v.ref;
        sendVisit(e);
    }
    if (events) events->actorDied(v.ref, killer);
    // Quien luchaba contra él busca otro
    std::vector<uint32_t> free;
    for (const auto& [a, t] : fighting_)
        if (t == v.ref) free.push_back(a);
    for (uint32_t a : free) {
        if (Combatant* c = combatant(a)) c->think = 0;  // la IA busca otro objetivo o deja el combate
        else CombatHooks::stopCombat(a);
    }
}

void CombatWorld::kill(uint32_t ref, uint32_t killer) {
    if (Combatant* c = combatant(ref)) {
        if (c->state != Combatant::kDead) die(*c, killer);
        return;
    }
    CombatHooks::kill(ref, killer);
}

void CombatWorld::resurrect(uint32_t ref) {
    CombatHooks::resurrect(ref);
    if (Combatant* c = combatant(ref)) {
        setHealth(ref, c->maxHealth);
        for (float& l : c->limb) l = 100;
        c->limbsGone = 0;
        c->crippledSaid = 0;
        c->ashed = false;
        c->gore.clear();
        c->state = Combatant::kIdle;
        c->anim = CombatAnimState{};
        c->driven = false;
        c->ragdoll.reset();
        fallen_.erase(ref);
        if (c->cw) c->cw->setActorSolid(c->placement, true);
    }
}

float CombatWorld::healthPercentage(uint32_t ref) const {
    if (ref == kHookPlayerRef) return playerHealth() / std::max(1.0f, playerMaxHealth());
    for (const Combatant& c : actors_)
        if (c.ref == ref) return std::max(0.0f, c.health) / std::max(1.0f, c.maxHealth);
    if (dead_.count(ref)) return 0;
    auto it = healthKeep_.find(ref);
    return it != healthKeep_.end() ? -1.0f : -1.0f;
}

float CombatWorld::health(uint32_t ref) const {
    if (ref == kHookPlayerRef) return playerHealth();
    for (const Combatant& c : actors_)
        if (c.ref == ref) return std::max(0.0f, c.health);
    return dead_.count(ref) ? 0.0f : -1.0f;
}

void CombatWorld::setHealth(uint32_t ref, float h) {
    if (ref == kHookPlayerRef) {
        ownHealth_ = h;
        return;
    }
    if (Combatant* c = combatant(ref)) {
        if (actors) {
            const double d = std::min(h, c->maxHealth) - actors->getAV(ref, 16);
            if (d > 0) actors->restoreAV(ref, 16, d);
            else if (d < 0) actors->damageAV(ref, 16, -d);
        }
        c->health = std::min(h, c->maxHealth);
        if (c->health <= 0 && c->state != Combatant::kDead) die(*c, 0);
    }
}

// ------------------------------------------------------------------ jugador

float CombatWorld::playerMaxHealth() const {
    if (actors && actors->getBaseAV(kHookPlayerRef, 16) > 0) return float(actors->getPermanentAV(kHookPlayerRef, 16));
    return ownMaxHealth_;
}
float CombatWorld::playerHealth() const {
    if (actors && actors->getBaseAV(kHookPlayerRef, 16) > 0) return float(actors->getAV(kHookPlayerRef, 16));
    return ownHealth_ < 0 ? ownMaxHealth_ : ownHealth_;
}

void CombatWorld::damagePlayer(float amount, uint32_t attacker, uint32_t weapon) {
    (void)weapon;
    if (playerDead_ || playerSheltered || (frozen_ && !visitorArmed()) || amount <= 0) return;
    if (attacker && attacker != kHookPlayerRef) amount *= toPlayer;
    if (frozen_ && amount >= playerHealth()) {
        // De visita no se muere: se vuelve vivo a la partida propia (FriendVisit)
        amount = std::max(0.f, playerHealth() - 1.f);
        fell_ = true;
        say("  el visitante cae");
    }
    if (actors && actors->getBaseAV(kHookPlayerRef, 16) > 0) actors->damageAV(kHookPlayerRef, 16, amount);
    else ownHealth_ = playerHealth() - amount;
    // El original desenfoca los bordes (IMAD GetHit), igual con cualquier daño, y se apaga a ritmo constante. Aquí, el
    // borde teñido: ni desenfoque ni mover la vista, que en VR marea
    flash_ = 1;
    if (onShake) onShake(std::min(1.0f, 0.45f + amount / 20.0f), 0.15f);
    say("  el jugador recibe " + std::to_string(int(std::lround(amount))) + (attacker && query ? " de " + query->editorId(attacker) : std::string()) +
        " (salud " + std::to_string(int(std::max(0.0f, playerHealth()))) + ")");
    if (playerHealth() <= 0) playerDies();
}

// Sin salud, o con toda la radiación que se aguanta
void CombatWorld::playerDies() {
    if (playerDead_) return;
    if (!onPlayerDeath || frozen_) {
        CombatHooks::playerDies();
        if (frozen_) fell_ = true;  // veneno, radiación... también se vuelve
        return;
    }
    playerDead_ = true;
    bulletStop(false);  // se muere desde los ojos
    say("  el jugador muere");
    onPlayerDeath();
}

// Aparece en otro sitio (viaje, puerta, partida cargada): lo que hubiera a medias en V.A.T.S. se deja. De un sitio del
// exterior a otro no pasa por setScene, y con los blancos ya lejos el mundo se quedaba parado hasta pulsar B
void CombatWorld::playerArrived() {
    bulletStop(false);
    vatsCancel();
}

void CombatWorld::revivePlayer() {
    if (!playerDead_) return;
    playerDead_ = false;
    flash_ = 0;
    triggerWas_ = true;
    vatsCancel();
    say("  el jugador vuelve a la vida");
}

bool CombatWorld::equipPlayerWeapon(uint32_t weap) {
    WeaponStats w;
    if (!readWeapon(esm_, weap, w)) return false;
    if (playerWeapon_.formId == weap) return true;
    if (playerWeapon_.usesAmmo()) clips_[playerWeapon_.formId] = clip_;
    playerWeapon_ = w;
    holdThrow_ = false, gripN_ = 0, swingAge_ = 1;
    wantWeaponFx(w);
    wantCasing(w);
    clip_ = w.usesAmmo() ? std::min(w.clipSize, playerAmmoCount()) : 0;
    if (const auto left = clips_.find(weap); left != clips_.end()) clip_ = std::min(clip_, left->second);
    {
        // La animación de recarga de su tipo (1hpreloada.kf...): de ella salen los sonidos de la recarga
        static const char* kPrefix[] = {"h2h", "1hm", "2hm", "1hp", "1hp", "2hr", "2ha", "2hl", "2hh", "2hl", "1gt", "1lm", "1md"};
        const std::string dir = "meshes\\characters\\_male\\";
        const std::string pre = w.anim < 13 ? kPrefix[w.anim] : "h2h";
        playerReloadKf_ = anims_.load(dir + pre + "reload" + char('a' + w.reloadAnim) + ".kf");
        if (!playerReloadKf_) playerReloadKf_ = anims_.load(dir + pre + "reloada.kf");
        int n = 0;
        if (playerReloadKf_)
            for (const auto& k : playerReloadKf_->textKeys) n += k.second.rfind("Sound:", 0) == 0;
        if (n) say("  recarga con " + std::to_string(n) + " sonidos (" + anims_.nameOf(playerReloadKf_.get()) + ")");
    }
    shotCd_ = 0.3f;
    reloadLeft_ = 0;
    sound(w.soundEquip, nullptr);
    say("  el jugador empuña " + w.edid + " (daño " + std::to_string(w.damage) + ", cargador " + std::to_string(clip_) + "/" +
        std::to_string(w.clipSize) + ")");
    return true;
}

void CombatWorld::unequipPlayerWeapon() {
    if (playerWeapon_.formId) sound(playerWeapon_.soundUnequip, nullptr);
    if (playerWeapon_.usesAmmo()) clips_[playerWeapon_.formId] = clip_;
    playerWeapon_ = {};
    clip_ = 0;
}

int CombatWorld::playerAmmoCount() const {
    if (!playerWeapon_.ammo) return 0;
    if (actors) {
        int n = actors->itemCount(kHookPlayerRef, playerWeapon_.ammo);
        auto it = ammo_.find(playerWeapon_.ammo);
        return std::max(n, it == ammo_.end() ? 0 : it->second);
    }
    auto it = ammo_.find(playerWeapon_.ammo);
    return it == ammo_.end() ? 0 : it->second;
}
int CombatWorld::thrownLeft() const { return actors ? actors->itemCount(kHookPlayerRef, playerWeapon_.formId) : ownThrown_; }
int CombatWorld::reserve() const { return std::max(0, playerAmmoCount() - clip_); }
void CombatWorld::addAmmo(uint32_t ammo, int count) { ammo_[ammo] += count; }
void CombatWorld::useAmmo(int n) {
    auto it = ammo_.find(playerWeapon_.ammo);
    if (it != ammo_.end() && it->second > 0) it->second = std::max(0, it->second - n);
    else if (actors) actors->removeItem(kHookPlayerRef, playerWeapon_.ammo, n, true);
}

uint32_t CombatWorld::soundNamed(const std::string& edid) {
    auto it = soundIds_.find(edid);
    if (it != soundIds_.end()) return it->second;
    const Record* r = esm_.byEditorId(edid);
    const uint32_t id = r && r->type == fourcc("SOUN") ? r->formId : 0;
    soundIds_[edid] = id;
    return id;
}

void CombatWorld::keySounds(const KfAnim& k, float t0, float t1, const float* pos) {
    if (t1 == t0) return;
    for (const auto& [kt, name] : k.textKeys) {
        const bool in = t1 > t0 ? (kt > t0 && kt <= t1) : (kt > t0 || kt <= t1);
        if (!in || name.size() < 7 || name.compare(0, 6, "Sound:") != 0) continue;
        size_t b = 6;
        while (b < name.size() && name[b] == ' ') ++b;
        sound(soundNamed(name.substr(b)), pos);
    }
}

void CombatWorld::playerInput(const PlayerCombatInput& in) {
    input_ = in;
    haveInput_ = true;
    // Sin pelear (DisablePlayerControls) tampoco hay V.A.T.S.: si se quita a medias, se sale
    if (!in.fight || frozen_) {
        bulletStop(true);
        if (vatsMode_ != 0) vatsCancel();
        vatsWas_ = in.vats;
        leftTap_ = false;
        return;
    }
    vatsInput(in);
}

void CombatWorld::playerFired(uint32_t weapon, const float from[3], const float dir[3]) {
    if (weapon && weapon != playerWeapon_.formId) equipPlayerWeapon(weapon);
    if (!playerWeapon_.formId) return;
    fireOnce(from, dir);
}

void CombatWorld::fireOnce(const float from[3], const float dir[3]) {
    const WeaponStats& w = playerWeapon_;
    notePlayerAction(3);
    sound(w.soundShoot2D ? w.soundShoot2D : w.soundShoot3D, nullptr);
    muzzleFlash(w, from, dir, kHookPlayerRef);
    recoil_ = 1;
    shotHaptic(w);
    ejectCasing(from, dir);
    // El ruido del disparo (detection.cpp): los que están cerca lo oyen aunque no lo vean y se ponen a buscar; si
    // lo ven, atacan. Las armas silenciadas casi no suenan.
    if (!frozen_) makeNoise(from, w.melee() ? 25.0f : 110.0f, w.melee() ? 400.0f : 2600.0f);
    float spread = w.minSpread + w.spread * 0.25f;
    if (actors) {
        spread = float(actors->weaponSpread(kHookPlayerRef, w.formId, w.minSpread, w.spread, spread));
        actors->weaponFired(kHookPlayerRef, w.formId);
    }
    if (frozen_) guestShot(w, from, dir, spread);
    else fireRounds(w, from, dir, spread, false);
}

void CombatWorld::fireRounds(const WeaponStats& w, const float from[3], const float dir[3], float spread, bool visitor) {
    for (int i = 0; i < w.numProjectiles; ++i) {
        // Dispersión: en VR la puntería es la de la mano, así que solo una parte de la del arma
        float cone = steadyShots ? 0 : spread * kPi / 180.0f * 0.5f;
        float a = rnd() * 2 * kPi, r = std::sqrt(rnd()) * std::tan(cone);
        float up[3] = {0, 0, 1};
        if (std::fabs(dir[2]) > 0.9f) up[0] = 1, up[2] = 0;
        float s1[3] = {dir[1] * up[2] - dir[2] * up[1], dir[2] * up[0] - dir[0] * up[2], dir[0] * up[1] - dir[1] * up[0]};
        float l = len3(s1);
        for (float& v : s1) v /= l;
        float s2[3] = {dir[1] * s1[2] - dir[2] * s1[1], dir[2] * s1[0] - dir[0] * s1[2], dir[0] * s1[1] - dir[1] * s1[0]};
        float d[3];
        for (int k = 0; k < 3; ++k) d[k] = dir[k] + s1[k] * r * std::cos(a) + s2[k] * r * std::sin(a);
        float dl = len3(d);
        for (float& v : d) v /= dl;
        if (instantShot(w)) {
            traceShot(from, d, w.projectile.range, kHookPlayerRef, w.formId, w.pelletDamage(), float(w.critDamage),
                      w.critChanceMult, w.limbDamageMult, w.impactData, visitor);
            shotTrail(w, from, shotEnd_, visitor ? 0 : kHookPlayerRef);
            if (i == 0) noteShot(kHookPlayerRef, w, from, shotEnd_, visitor ? acting_ : -1);  // el del invitado lo ve el otro
        } else {
            Projectile p;
            std::memcpy(p.pos, from, sizeof(p.pos));
            for (int k = 0; k < 3; ++k) p.vel[k] = d[k] * w.projectile.speed;
            p.life = w.projectile.range / w.projectile.speed;
            p.gravity = w.projectile.gravity;
            p.owner = kHookPlayerRef;
            p.visitor = visitor, p.seat = acting_, p.crit = visitor && visitorCrit_, p.power = visitor ? visitorPower_ : 1;
            p.weapon = w.formId;
            p.impactData = w.impactData;
            p.damage = w.pelletDamage();
            p.critDamage = float(w.critDamage);
            p.critChance = w.critChanceMult;
            p.limbMult = w.limbDamageMult;
            if (w.projectile.explosion) p.explosion = w.projectile.explosionId;
            p.model = w.projectile.model;
            if (!visitor && p.explosion) noteThrow(p);
            else if (i == 0 && !p.explosion) {
                float to[3];
                for (int k = 0; k < 3; ++k) to[k] = from[k] + d[k] * std::min(w.projectile.range, 4000.0f);
                noteShot(kHookPlayerRef, w, from, to, visitor ? acting_ : -1);
            }
            projectiles_.push_back(p);
            showProjectile(projectiles_.back());
        }
    }
}

// Los rayos (láser) también llegan al momento, salvo los que explotan
bool CombatWorld::instantShot(const WeaponStats& w) {
    return w.projectile.hitscan || !w.projectileId || (w.projectile.type == 4 && !w.projectile.explosionId);
}

bool CombatWorld::hitBones(const Combatant& c, const float o[3], const float d[3], float maxDist, float radiusScale,
                           float& tOut, int& part) const {
    CellScene* scene_ = c.scene;
    if (!scene_ || c.placement < 0 || c.ashed) return false;
    // Antes, el cilindro (con holgura): la mayoría de los rayos no pasan ni cerca
    {
        float ox = o[0] - c.pos[0], oy = o[1] - c.pos[1];
        float r = c.radius * 1.6f + 10;
        if (c.state == Combatant::kDead) r = std::max(r, c.height * 0.8f);  // tendido ocupa más
        float A = d[0] * d[0] + d[1] * d[1], B = 2 * (ox * d[0] + oy * d[1]), C = ox * ox + oy * oy - r * r;
        if (A > 1e-9f) {
            float disc = B * B - 4 * A * C;
            if (disc < 0) return false;
            float t1 = (-B + std::sqrt(disc)) / (2 * A);
            if (t1 < 0) return false;
        } else if (C > 0) {
            return false;
        }
    }
    std::vector<NifXform> world;
    const Placement& p = scene_->placements[size_t(c.placement)];
    int ri = p.model >= 0 && size_t(p.model) < scene_->modelRig.size() ? scene_->modelRig[size_t(p.model)] : -1;
    if (ri < 0) return false;
    const ActorRig& rig = scene_->rigs[size_t(ri)];
    if (c.driven) {
        CombatAnimState st = c.anim;
        drivenPose(c, rig, st, world);
    } else {
        const_cast<CombatWorld*>(this)->restWorld(c, world);
    }
    const NifModel& skel = *rig.skeleton;
    if (world.size() != skel.nodes.size()) return false;
    float best = maxDist;
    bool found = false;
    float s = c.scale;
    float h = c.modelHeight;
    for (size_t i = 0; i < skel.nodes.size(); ++i) {
        int pa = skel.nodes[i].parent;
        if (pa < 0) continue;
        const std::string& nm = skel.nodes[i].name;
        const std::string& pn = skel.nodes[size_t(pa)].name;
        if (nm.rfind("Bip01", 0) != 0 || pn.rfind("Bip01", 0) != 0 || pn == "Bip01" || nm.find("Nub") != std::string::npos) continue;
        int pt = partOfBone(pn);
        if (pt != kPartTorso && c.limbsGone && ((c.limbsGone >> limbOfBodyPart(pt)) & 1)) continue;  // ya no está
        float rad;
        if (c.creature) rad = (pt == kPartTorso || pt == kPartHead) ? std::max(3.0f, h * 0.3f) : std::max(2.0f, h * 0.12f);
        else rad = pt == kPartHead ? 8.0f : pt == kPartTorso ? 11.0f : (pt == kPartLeftLeg || pt == kPartRightLeg) ? 6.0f : 4.5f;
        rad *= s * radiusScale;
        float a[3], b[3];
        xform(p.m, world[size_t(pa)].t, a);
        xform(p.m, world[i].t, b);
        float t;
        float dd = raySegment(o, d, best, a, b, t);
        if (dd <= rad * rad && t < best) {
            best = t;
            part = pt;
            found = true;
        }
    }
    if (found) tOut = best;
    return found;
}

// Ayuda al apuntar del jugador: si el disparo pasa cerca de alguien vivo y a la vista, se desvía hacia el centro de
// su cuerpo, como mucho fAutoAimMaxDegrees grados y hasta fAutoAimMaxDistance unidades (ajustes del juego en el ESM).
// Sin mira y con el arma en la mano, una cucaracha (huesos de 3 unidades de grosor) era casi imposible de tocar.
bool CombatWorld::autoAim(const float from[3], float dir[3]) const {
    const float maxDeg = float(query ? query->gameSetting("fAutoAimMaxDegrees", 3.0) : 3.0);
    const float maxDist = float(query ? query->gameSetting("fAutoAimMaxDistance", 1800.0) : 1800.0);
    if (maxDeg <= 0 || maxDist <= 0) return false;
    const float cosMax = std::cos(maxDeg * 3.14159265f / 180.0f);
    float best = cosMax, to[3] = {0, 0, 0};
    bool found = false;
    for (const Combatant& c : actors_) {
        if (c.off || c.state == Combatant::kDead) continue;
        const float center[3] = {c.pos[0], c.pos[1], c.pos[2] + c.height * 0.5f};
        float d[3] = {center[0] - from[0], center[1] - from[1], center[2] - from[2]};
        const float l = len3(d);
        if (l < 1 || l > maxDist) continue;
        for (float& v : d) v /= l;
        const float cosA = d[0] * dir[0] + d[1] * dir[1] + d[2] * dir[2];
        if (cosA <= best) continue;
        CollisionWorld::RayHit h;
        if (rayWorld(from, d, l - c.radius, h)) continue;  // detrás de una pared
        best = cosA;
        std::memcpy(to, d, sizeof(to));
        found = true;
    }
    if (found) std::memcpy(dir, to, sizeof(to));
    return found;
}

CombatWorld::ShotHit CombatWorld::rayShot(const float from[3], const float dir[3], float maxDist, uint32_t owner, float radiusScale,
                                          bool deadToo) const {
    ShotHit s;
    std::memcpy(s.dir, dir, sizeof(s.dir));
    s.wall = rayWorld(from, dir, maxDist, s.wh, &s.scene);
    s.t = s.wall ? s.wh.t : maxDist;
    for (size_t i = 0; i < actors_.size(); ++i) {
        const Combatant& c = actors_[i];
        if (c.off || c.ref == owner || (!deadToo && c.state == Combatant::kDead)) continue;
        float t;
        int pt = kPartTorso;
        if (hitBones(c, from, dir, s.t, radiusScale, t, pt) && t < s.t) s.t = t, s.actor = int(i), s.part = pt;
    }
    return s;
}

// Como en el original, la ayuda no toca un tiro que ya da en alguien vivo: apuntando a la cabeza se iba al torso. En
// V.A.T.S. los fallos ya vienen torcidos a propósito y se queda como estaba
CombatWorld::ShotHit CombatWorld::aimShot(const float from[3], const float dir[3], float maxDist, uint32_t owner) const {
    if (owner == kHookPlayerRef && vatsMode_ != 0) {
        float d[3] = {dir[0], dir[1], dir[2]};
        autoAim(from, d);
        return rayShot(from, d, maxDist, owner);
    }
    ShotHit s = rayShot(from, dir, maxDist, owner);
    if (owner != kHookPlayerRef || (s.actor >= 0 && actors_[size_t(s.actor)].state != Combatant::kDead)) return s;
    float d[3] = {dir[0], dir[1], dir[2]};
    return autoAim(from, d) ? rayShot(from, d, maxDist, owner) : s;
}

bool CombatWorld::traceShot(const float from[3], const float dirIn[3], float maxDist, uint32_t owner, uint32_t weapon,
                            float damage, float critDamage, float critChance, float limbMult, uint32_t impactData, bool visitor) {
    // El tiro del invitado ya viene apuntado; con algo de holgura, por lo que tarda en llegar
    const ShotHit shot = visitor ? rayShot(from, dirIn, maxDist, owner, 1.4f) : aimShot(from, dirIn, maxDist, owner);
    const float* dir = shot.dir;
    const CollisionWorld::RayHit& wh = shot.wh;
    const CellScene* scene_ = shot.scene;
    const bool wall = shot.wall;
    Combatant* hitC = shot.actor >= 0 ? &actors_[size_t(shot.actor)] : nullptr;
    const int part = shot.part;
    const float hitT = shot.t;
    float p[3] = {from[0] + dir[0] * hitT, from[1] + dir[1] * hitT, from[2] + dir[2] * hitT};
    std::memcpy(shotEnd_, p, sizeof(shotEnd_));
    if (events) events->shotThrough(from, p, owner, weapon);
    if (hitC) {
        if (visitor && hitC->state != Combatant::kDead && !visitorMayHurt(*hitC)) return true;
        float back[3] = {-dir[0], -dir[1], -dir[2]};
        bodyImpact(p, back, impactData, *hitC);
        if (hitC->state == Combatant::kDead) {  // ya muerto: el cuerpo encaja el tiro
            bodyHit(*hitC, p, dir, damage);
            return true;
        }
        if (frozen_) {  // de visita solo se ve: el daño lo hace el anfitrión
            shotRef_ = hitC->ref;
            return true;
        }
        // Lo del invitado ya trae sus habilidades: ni las ventajas ni el sigilo del anfitrión
        float dmg = visitor ? strike(0, hitC->ref, weapon, false, damage * visitorPower_, 0, 0, limbMult)
                            : strike(owner, hitC->ref, weapon, false, damage, critDamage, critChance, limbMult);
        if (visitor) hitC->lastCrit = visitorCrit_;
        std::memcpy(hitAt_, p, sizeof(hitAt_));
        std::memcpy(hitDir_, dir, sizeof(hitDir_));
        haveHit_ = true;
        applyDamage(*hitC, dmg, part, owner, weapon, limbMult);
        haveHit_ = false;
        return true;
    }
    if (wall) {
        wallImpact(p, wh.n, dir, impactData, scene_, wh.placement);
        if (visitor || frozen_) return true;
        // Objetos con guion (dianas, botellas): OnHit
        if (events && scene_ && wh.placement >= 0 && size_t(wh.placement) < scene_->placements.size() &&
            scene_->placements[size_t(wh.placement)].refId)
            events->objectHit(scene_->placements[size_t(wh.placement)].refId, owner, weapon), shootMine(scene_->placements[size_t(wh.placement)].refId);
        return true;
    }
    return false;
}

void CombatWorld::meleeHit(const WeaponStats& w, Combatant& c, int part, const float at[3], const float d[3], float k) {
    const float back[3] = {-d[0], -d[1], -d[2]};
    if (frozen_) {  // de visita: lo decide el anfitrión
        bodyImpact(at, back, w.impactData, c);
        guestSwing(w, c, part, k, at);
        return;
    }
    // Se cubre con el arma y mira hacia el jugador: para casi todo el golpe
    const float fx = input_.feet[0] - c.pos[0], fy = input_.feet[1] - c.pos[1];
    if (c.state == Combatant::kBlock && fx * std::sin(c.yaw) + fy * std::cos(c.yaw) > 0) {
        k *= 0.25f;
        playClip(c, kClipBlockHit, false, 1, 0.05f, true);
        sound(c.weapon.soundBlock, at);
        const ImpactInfo& ii = impact(w.impactData, kMatMetal);  // arma contra arma
        float m[16];
        aimMatrix(at, back, true, 0, m);
        BurstSpec spark;
        spark.hold = ii.duration, spark.whole = true;
        bursts_.launch(bursts_.want(ii.model), m, spark);
        sound(ii.sound, at);
        say("  " + c.edid + " para el golpe");
    } else {
        bodyImpact(at, back, w.impactData, c);
    }
    float limb = w.limbDamageMult;
    float dmg = strike(kHookPlayerRef, c.ref, w.formId, true, float(w.damage) * k, float(w.critDamage), w.critChanceMult, limb);
    if (w.damage <= 0) dmg *= k;  // los puños no hacen daño por sí mismos: todo viene de la habilidad
    applyDamage(c, dmg, part, kHookPlayerRef, w.formId, limb);
}

// Sin arma: puñetazos con las dos manos. Cada una, con su gatillo apretado, por lo mismo que en updateMelee
void CombatWorld::updateFists(float dt) {
    // ~2,4 m/s con el brazo; más de 17 no es un golpe: el mando ha saltado, o el jugador ha girado de golpe
    constexpr float kPunchSpeed = 170, kJump = 1200, kKnuckles = 8;
    const WeaponStats& w = fists_;
    const bool held[2] = {input_.vats || input_.fistShut[0], (input_.trigger > 0.55f && !input_.triggerBlocked) || input_.fistShut[1]};
    if (input_.vats) leftHeld_ += dt;
    for (int h = 0; h < 2; ++h) {
        Fist& f = fist_[h];
        f.cd = std::max(0.0f, f.cd - dt);
        if (!input_.fistPose[h] || !w.formId || dt <= 0) {
            f.have = false, f.left = 0;
            continue;
        }
        const float* at = input_.fist[h];
        float d[3] = {at[0] - f.was[0], at[1] - f.was[1], at[2] - f.was[2]}, from[3], speed = 0;
        std::memcpy(from, f.was, sizeof(from));
        if (f.have) {
            float own[3];
            for (int k = 0; k < 3; ++k) own[k] = d[k] - (input_.eye[k] - fistEye_[k]);
            speed = len3(own) / dt;
        }
        std::memcpy(f.was, at, sizeof(f.was));
        const bool moved = f.have && speed < kJump;
        f.have = true;
        if (!moved) {
            f.left = 0;
            continue;
        }
        if (held[h] && speed > kPunchSpeed && f.left <= 0 && f.cd <= 0) {
            f.left = 0.3f, f.hit = false, f.speed = 0;
            if (h == 0) leftTap_ = false;
            notePlayerAction(1);
            sound(w.soundSwingOrEmpty, nullptr);
        }
        if (f.left <= 0) continue;
        f.left -= dt, f.speed = std::max(f.speed, speed);
        const float l = len3(d);
        if (!f.hit && l > 0.2f) {
            for (float& v : d) v /= l;
            for (Combatant& c : actors_) {
                if (c.off || c.state == Combatant::kDead) continue;
                float t;
                int part = kPartTorso;
                if (!hitBones(c, from, d, l + kKnuckles, 1.6f, t, part)) continue;
                f.hit = true;
                const float p[3] = {from[0] + d[0] * t, from[1] + d[1] * t, from[2] + d[2] * t};
                meleeHit(w, c, part, p, d, std::clamp(f.speed / 250.0f, 0.6f, 1.5f));
                if (auto& buzz = h ? onHaptic : onLeftHaptic) buzz(0.9f, 0.12f);
                break;
            }
        }
        if (f.left <= 0) f.cd = std::max(0.15f, w.shotInterval() * 0.5f);
    }
    std::memcpy(fistEye_, input_.eye, sizeof(fistEye_));
}

void CombatWorld::updateMelee(float dt) {
    const WeaponStats& w = playerWeapon_;
    swingCd_ = std::max(0.0f, swingCd_ - dt);
    if (!input_.weaponPose) {
        havePrevTip_ = false;
        return;
    }
    float speed = 0;
    if (havePrevTip_ && dt > 0) {
        float d[3] = {input_.tip[0] - prevTip_[0], input_.tip[1] - prevTip_[1], input_.tip[2] - prevTip_[2]};
        speed = len3(d) / dt;
    }
    // Golpe: la punta del arma va deprisa (~3 m/s) con el gatillo apretado. Sin el gatillo, cualquier gesto rápido
    // de la mano (señalar, apoyarse, coger algo) era un puñetazo: en el cumpleaños se pegaba al padre sin querer
    const float kSwingSpeed = 210.0f;
    const bool fist = input_.trigger > 0.55f && !input_.triggerBlocked;
    if (fist && speed > kSwingSpeed && swingLeft_ <= 0 && swingCd_ <= 0) {
        swingLeft_ = 0.3f;
        swingHit_ = false;
        notePlayerAction(1);
        swingSpeed_ = speed;
        sound(w.soundSwingOrEmpty, nullptr);
    }
    if (swingLeft_ > 0) {
        swingLeft_ -= dt;
        swingSpeed_ = std::max(swingSpeed_, speed);
        if (!swingHit_) {
            // El arma de la empuñadura a la punta (y el barrido desde la punta anterior)
            const float* segs[2][2] = {{input_.grip, input_.tip}, {havePrevTip_ ? prevTip_ : input_.tip, input_.tip}};
            for (auto& sg : segs) {
                float d[3] = {sg[1][0] - sg[0][0], sg[1][1] - sg[0][1], sg[1][2] - sg[0][2]};
                float l = len3(d);
                if (l < 0.5f) continue;
                for (float& v : d) v /= l;
                for (Combatant& c : actors_) {
                    if (c.off || c.state == Combatant::kDead) continue;
                    float t;
                    int part = kPartTorso;
                    if (!hitBones(c, sg[0], d, l, 1.6f, t, part)) continue;
                    swingHit_ = true;
                    const float p[3] = {sg[0][0] + d[0] * t, sg[0][1] + d[1] * t, sg[0][2] + d[2] * t};
                    meleeHit(w, c, part, p, d, std::clamp(swingSpeed_ / 300.0f, 0.6f, 1.5f));
                    if (onHaptic) onHaptic(0.9f, 0.12f);
                    break;
                }
                if (swingHit_) break;
            }
        }
        if (swingLeft_ <= 0) swingCd_ = std::max(0.15f, w.shotInterval() * 0.5f);
    }
    std::memcpy(prevTip_, input_.tip, sizeof(prevTip_));
    havePrevTip_ = true;
}

void CombatWorld::updatePlayerWeapon(float dt) {
    shotCd_ = std::max(0.0f, shotCd_ - dt);
    const bool punches = !playerWeapon_.formId && !playerDead_ && haveInput_ && input_.fight && vatsMode_ == 0;
    if (punches) updateFists(dt);
    else for (Fist& f : fist_) f = {};
    if (!playerWeapon_.formId || playerDead_ || !haveInput_) {
        triggerWas_ = false;
        return;
    }
    const WeaponStats& w = playerWeapon_;
    if (!input_.fight) {  // ni dispara ni golpea; al volver, el gatillo que siga apretado no cuenta
        triggerWas_ = true;
        havePrevTip_ = false;
        swingLeft_ = 0;
        return;
    }
    if (vatsMode_ != 0) {  // en V.A.T.S. el gatillo pone disparos en la cola
        triggerWas_ = true;
        return;
    }
    if (w.thrown()) {
        playerThrow(dt);
        return;
    }
    if (w.mine()) {
        dropMine();
        return;
    }
    if (w.melee()) {
        updateMelee(dt);
        return;
    }
    // Recarga (X, o sola al vaciar el cargador), con los sonidos de su animación al ritmo de la recarga
    if (reloadLeft_ > 0) {
        const float before = reloadLeft_;
        reloadLeft_ -= dt;
        if (playerReloadKf_ && playerReloadKf_->duration > 0) {
            const float k = playerReloadKf_->duration / std::max(0.1f, w.reloadTime);
            keySounds(*playerReloadKf_, (w.reloadTime - before) * k, (w.reloadTime - std::max(0.0f, reloadLeft_)) * k, nullptr);
        }
        if (reloadLeft_ <= 0) {
            clip_ = std::min(w.clipSize, playerAmmoCount());
            reloadLeft_ = 0;
            if (onHaptic) onHaptic(0.3f, 0.05f);
        }
    } else if (input_.reload && clip_ < w.clipSize && reserve() > 0) {
        reloadLeft_ = w.reloadTime;
        if (onHaptic) onHaptic(0.25f, 0.04f);
    }
    bool pressed = input_.trigger > 0.55f && !input_.triggerBlocked;
    bool edge = pressed && !triggerWas_;
    triggerWas_ = pressed;
    if (!(edge || (w.automatic() && pressed)) || shotCd_ > 0 || reloadLeft_ > 0 || !input_.weaponPose) return;
    shotCd_ = w.shotInterval();
    if (w.usesAmmo() && clip_ <= 0) {
        sound(w.soundSwingOrEmpty, nullptr);  // clic de cargador vacío
        if (reserve() > 0) reloadLeft_ = w.reloadTime;
        return;
    }
    float from[3];
    shotStart(from);
    fireOnce(from, input_.aim);
    if (w.usesAmmo()) {
        clip_ -= w.ammoUse;
        useAmmo(w.ammoUse);
    }
}

// Con el cañón atravesando una pared o metido en la tierra, el disparo da ahí. La mano puede asomar por una esquina
// sin que los ojos la vean; bajo tierra, no
void CombatWorld::shotStart(float from[3]) const {
    float hand[3] = {input_.grip[0], input_.grip[1], input_.grip[2]}, land;
    std::memcpy(from, input_.muzzle, sizeof(hand));
    if (exterior_ && terrain && terrain(hand[0], hand[1], land) && hand[2] < land && stayOut(input_.eye, hand)) std::memcpy(from, hand, sizeof(hand));
    else stayOut(hand, from);
}

bool CombatWorld::playerAimDot(AimDot& out) {
    const WeaponStats& w = playerWeapon_;
    if (!haveInput_ || !input_.weaponPose || !input_.fight || playerDead_ || vatsMode_ != 0 || reloadLeft_ > 0) return false;
    if (!w.formId || w.melee() || w.thrown() || w.mine()) return false;
    float from[3], dir[3] = {input_.aim[0], input_.aim[1], input_.aim[2]};
    shotStart(from);
    ShotHit s;
    if (instantShot(w)) {
        s = aimShot(from, dir, w.projectile.range, kHookPlayerRef);
    } else {
        // Lo que vuela sale sin ayuda. Los que explotan rozan de más y no se paran en los muertos (flyProjectile)
        const bool blast = w.projectile.explosion && w.projectile.explosionId;
        const float scale = blast ? 1.3f : 1.0f, speed = std::max(w.projectile.speed, 1.0f);
        if (w.projectile.gravity <= 0) {
            s = rayShot(from, dir, w.projectile.range, kHookPlayerRef, scale, !blast);
        } else {
            // En arco, con la misma caída que da flyProjectile: a tramos de ocho fotogramas a 72 y, donde
            // toca, fotograma a fotograma (el tramo recto se separa del arco y el punto quedaría corrido)
            constexpr float kStep = 1.0f / 72;
            constexpr int kEach = 8;
            const float drop = w.projectile.gravity * CollisionWorld::kGravity * kStep * kStep * 0.5f;
            const float start[3] = {from[0], from[1], from[2]};
            const int last = std::min(int(w.projectile.range / speed / kStep), 72 * 6);
            auto stretch = [&](int a, int b) {
                float l = 0;
                for (int k = 0; k < 3; ++k) {
                    from[k] = start[k] + input_.aim[k] * speed * kStep * float(a) - (k == 2 ? drop * float(a) * float(a + 1) : 0.0f);
                    const float to = start[k] + input_.aim[k] * speed * kStep * float(b) - (k == 2 ? drop * float(b) * float(b + 1) : 0.0f);
                    dir[k] = to - from[k], l += dir[k] * dir[k];
                }
                l = std::sqrt(l);
                for (float& v : dir) v /= std::max(l, 1e-3f);
                s = rayShot(from, dir, l, kHookPlayerRef, scale, !blast);
                return s.wall || s.actor >= 0;
            };
            for (int n = 0; n < last; n += kEach) {
                if (!stretch(n, n + kEach)) continue;
                bool hit = false;
                for (int k = n; k < n + 2 * kEach && !hit; ++k) hit = stretch(k, k + 1);
                if (hit) break;
            }
        }
    }
    if (!s.wall && s.actor < 0) return false;
    out.ref = 0, out.part = s.part;
    if (s.actor >= 0) {
        // El rayo se mide contra los huesos, que van por dentro: el punto, en la piel o la ropa que se ve
        const Combatant& c = actors_[size_t(s.actor)];
        out.ref = c.ref;
        float skin;
        if (bodySurface(c, from, s.dir, s.t + 30, skin) && (!s.wall || skin < s.wh.t)) s.t = skin;
    }
    for (int k = 0; k < 3; ++k) out.pos[k] = from[k] + s.dir[k] * s.t;
    return true;
}

// ------------------------------------------------------------------ IA: lo que necesita de aquí

void CombatWorld::faceTowards(Combatant& a, const float p[3], float dt) {
    float want = std::atan2(p[0] - a.pos[0], p[1] - a.pos[1]);
    float d = std::remainder(want - a.yaw, 2 * kPi);
    float step = 6.0f * dt;
    a.yaw += std::clamp(d, -step, step);
}

bool CombatWorld::moveActor(Combatant& a, float dx, float dy, float speed, float dt) {
    if (preciseMoves) return movePrecise(a, dx, dy, speed, dt);
    if (a.immobile) return false;
    float l = std::sqrt(dx * dx + dy * dy);
    if (l < 1e-4f || speed <= 0 || dt <= 0) return false;
    dx /= l;
    dy /= l;
    float step = speed * dt;
    // Prueba la dirección y, si hay pared delante, a los lados
    static const float tries[] = {0, 0.6f, -0.6f, 1.2f, -1.2f};
    for (float tr : tries) {
        float c = std::cos(tr), s = std::sin(tr);
        float mx = dx * c - dy * s, my = dx * s + dy * c;
        if (!areas_.empty()) {
            float o[3] = {a.pos[0], a.pos[1], a.pos[2] + std::clamp(a.height * 0.5f, 6.0f, 40.0f)};
            float d[3] = {mx, my, 0};
            CollisionWorld::RayHit h;
            const CellScene* in = nullptr;
            if (rayObjects(o, d, a.radius + step + 4, h, &in)) {
                // Lleva un rato parado contra algo que el camino atraviesa: pasa, como cuando anda por su cuenta. Las puertas, no
                const uint32_t what = in && h.placement >= 0 && query ? query->refBase(in->placements[size_t(h.placement)].refId) : 0;
                const Record* base = what ? esm_.byFormId(what) : nullptr;
                if (a.pushOn <= 0 || tr != 0 || !base || base->type == fourcc("DOOR") || base->type == fourcc("STAT") || base->type == fourcc("SCOL")) continue;
            }
        }
        float nx = a.pos[0] + mx * step, ny = a.pos[1] + my * step, nz = a.pos[2];
        if (!areas_.empty()) {
            float g = 0;
            bool any = groundAt(nx, ny, a.pos[2] + CollisionWorld::kStepHeight, a.pos[2] - 150, g);
            if (!waterStep(a, nx, ny, dt, g, any) || !any) continue;
            nz = g;
        }
        // No meterse en otros (ni en el jugador)
        bool blocked = false;
        for (const Combatant& o : actors_) {
            if (&o == &a || o.off || o.state == Combatant::kDead) continue;
            float ex = nx - o.pos[0], ey = ny - o.pos[1], minD = a.radius + o.radius;
            if (ex * ex + ey * ey < minD * minD && ex * mx + ey * my < 0) { blocked = true; break; }
        }
        if (!blocked && haveInput_) {
            float ex = nx - input_.feet[0], ey = ny - input_.feet[1], minD = a.radius + CollisionWorld::kRadius;
            if (ex * ex + ey * ey < minD * minD && ex * mx + ey * my < 0) blocked = true;
        }
        if (blocked || a.undoes(dx, dy, mx, my)) continue;
        a.way[0] = mx, a.way[1] = my, a.wayAge = 0;
        a.pos[0] = nx;
        a.pos[1] = ny;
        a.pos[2] = nz;
        a.moveSpeed = speed;
        a.moveDir[0] = mx;
        a.moveDir[1] = my;
        return true;
    }
    return false;
}

// Lo sólido que guarda cada personaje: con cuánto margen, y cuánto puede subir o bajar sin volver a buscarlo. kLevel: lo que
// sube o baja un paso llano
constexpr float kCloseMargin = 24.0f, kCloseRise = 8.0f, kLevel = 6.0f;

// Las alturas del cuerpo que chocan: por encima de lo que se sube de un paso, y sin la cabeza (un dintel o una lámpara no
// paran a nadie). Los más altos que una persona se agachan: si no, un supermutante no pasaba por muchas puertas
void CombatWorld::bodySpan(const Combatant& a, float& lo, float& hi) {
    lo = std::min(CollisionWorld::kStepHeight + 2, a.height * 0.5f);
    hi = std::max(lo + 4, std::min(a.height, CollisionWorld::kHeight) * 0.85f);
}

float CombatWorld::bodyGap(const Combatant& a, float x, float y, float z, float reach, float near[2]) const {
    float lo, hi;
    bodySpan(a, lo, hi);
    for (const CollisionTri& t : a.close) bodyGapTo(t, x, y, z + lo, z + hi, reach, near);
    return reach;
}

bool CombatWorld::crossesWall(const Combatant& a, float x, float y) const {
    const float d[2] = {x - a.pos[0], y - a.pos[1]};
    float span[2];
    bodySpan(a, span[0], span[1]);
    const float x0 = std::min(x, a.pos[0]), x1 = std::max(x, a.pos[0]), y0 = std::min(y, a.pos[1]), y1 = std::max(y, a.pos[1]);
    for (const CollisionTri& t : a.close) {
        if (std::max({t.a[0], t.b[0], t.c[0]}) < x0 || std::min({t.a[0], t.b[0], t.c[0]}) > x1 || std::max({t.a[1], t.b[1], t.c[1]}) < y0 ||
            std::min({t.a[1], t.b[1], t.c[1]}) > y1) continue;
        const float e1[3] = {t.b[0] - t.a[0], t.b[1] - t.a[1], t.b[2] - t.a[2]}, e2[3] = {t.c[0] - t.a[0], t.c[1] - t.a[1], t.c[2] - t.a[2]};
        // Por detrás es que sale de dentro de algo
        const float facing = d[0] * (e1[1] * e2[2] - e1[2] * e2[1]) + d[1] * (e1[2] * e2[0] - e1[0] * e2[2]);
        if (facing >= -1e-6f) continue;
        for (float h : {span[0], (span[0] + span[1]) * 0.5f, span[1]}) {
            // El tramo contra el triángulo (Möller-Trumbore, con d horizontal)
            const float p[3] = {d[1] * e2[2], -d[0] * e2[2], d[0] * e2[1] - d[1] * e2[0]};
            const float det = e1[0] * p[0] + e1[1] * p[1] + e1[2] * p[2];
            if (std::fabs(det) < 1e-8f) continue;
            const float s[3] = {a.pos[0] - t.a[0], a.pos[1] - t.a[1], a.pos[2] + h - t.a[2]};
            const float u = (s[0] * p[0] + s[1] * p[1] + s[2] * p[2]) / det;
            if (u < 0 || u > 1) continue;
            const float q[3] = {s[1] * e1[2] - s[2] * e1[1], s[2] * e1[0] - s[0] * e1[2], s[0] * e1[1] - s[1] * e1[0]};
            const float v = (d[0] * q[0] + d[1] * q[1]) / det, at = (e2[0] * q[0] + e2[1] * q[1] + e2[2] * q[2]) / det;
            if (v >= 0 && u + v <= 1 && at >= 0 && at <= 1) return true;
        }
    }
    return false;
}

// Suelo para un paso. Una rendija entre dos piezas no lo tira abajo: con suelo a los dos lados, se pisa entre ellos
bool CombatWorld::stepGround(const Combatant& a, float x, float y, float& z) const {
    const float top = a.pos[2] + CollisionWorld::kStepHeight, low = a.pos[2] - CollisionWorld::kStepHeight;
    const bool any = groundAt(x, y, top, a.pos[2] - 150, z);
    if (any && z >= low) return true;
    const float r = std::min(a.radius, CollisionWorld::kRadius);
    for (int k = 0; k < 4; ++k) {
        const float ang = float(k) * 0.7853982f, ox = std::cos(ang) * r, oy = std::sin(ang) * r;
        float g, h;
        if (!groundAt(x + ox, y + oy, top, low, g) || !groundAt(x - ox, y - oy, top, low, h) || std::fabs(g - h) > CollisionWorld::kStepHeight) continue;
        z = (g + h) * 0.5f;
        return true;
    }
    return any;
}

// Con el ajuste Solid NPCs in Combat encendido: cuenta con lo que abulta el cuerpo y no atraviesa nada
bool CombatWorld::movePrecise(Combatant& a, float dx, float dy, float speed, float dt) {
    if (a.immobile) return false;
    float l = std::sqrt(dx * dx + dy * dy);
    if (l < 1e-4f || speed <= 0 || dt <= 0) return false;
    // Pasos cortos: con un fotograma largo no se salta una pared fina
    if (const int n = int(std::ceil(speed * dt / 9.0f)); n > 1 && !areas_.empty()) {
        const float from[2] = {a.pos[0], a.pos[1]};
        int done = 0;
        while (done < n && movePrecise(a, dx, dy, speed, dt / float(n))) ++done;
        if (!done) return false;
        const float mx = a.pos[0] - from[0], my = a.pos[1] - from[1], m = std::sqrt(mx * mx + my * my);
        a.moveSpeed = m / dt;
        if (m > 1e-4f) a.moveDir[0] = mx / m, a.moveDir[1] = my / m;
        return true;
    }
    // Rodeado: no se vuelve a mirar todo en cada fotograma
    if ((a.blockedWait -= dt) > 0) return false;
    dx /= l;
    dy /= l;
    const float step = speed * dt;
    // Lo que abulta: con holgura si cabe y, si no, encogido, que el camino pasa por sitios justos
    const float full = std::clamp(a.radius * 0.9f, 6.0f, 36.0f), tight = std::min(full, 12.0f), wide = a.squeeze ? std::min(full, 20.0f) : full;
    float near[2];
    // Lo sólido que hay cerca. Buscarlo es lo más caro: se coge con margen y sirve mientras no salga de ahí
    // Si los rodeos fallan, aparta lo suelto (un carrito); las barricadas y lo demás que está fijo no se atraviesan nunca
    const CollisionWorld::Which which = a.running && a.pushOn > 0 ? CollisionWorld::kFixed : CollisionWorld::kClosed;
    uint64_t key = uint64_t(which) + 1;
    for (const Area& r : areas_) if (r.cw) key = key * 1099511628211ull + r.cw->version();
    const float need = wide + step * 2, gone = std::max(std::fabs(a.pos[0] - a.closeAt[0]), std::fabs(a.pos[1] - a.closeAt[1]));
    if (a.closeKey != key || gone + need > a.closeReach || std::fabs(a.pos[2] - a.closeAt[2]) > kCloseRise) {
        a.close.clear();
        a.closeKey = key, a.closeReach = need + kCloseMargin;
        std::memcpy(a.closeAt, a.pos, sizeof(a.closeAt));
        const float lo[3] = {a.pos[0] - a.closeReach, a.pos[1] - a.closeReach, a.pos[2] - 4 - kCloseRise};
        const float hi[3] = {a.pos[0] + a.closeReach, a.pos[1] + a.closeReach, a.pos[2] + a.height + CollisionWorld::kStepHeight + kCloseRise};
        for (const Area& r : areas_) if (r.cw) r.cw->trianglesIn(lo, hi, a.close, which);
    }
    // Con sitio de sobra para el paso, aunque suba o baje un poco, no hay nada que mirar al probarlo
    bool open = false;
    float now = wide;
    if (!areas_.empty()) {
        float zLo, zHi, room = wide + step + 0.01f;
        bodySpan(a, zLo, zHi);
        open = true;
        for (const CollisionTri& t : a.close)
            if (bodyGapTo(t, a.pos[0], a.pos[1], a.pos[2] + zLo - kLevel, a.pos[2] + zHi + kLevel, room, near)) { open = false; break; }
        if (!open) now = bodyGap(a, a.pos[0], a.pos[1], a.pos[2], wide, near);
    }
    // No meterse en otros (ni en el jugador)
    const auto crowded = [&](float nx, float ny, float mx, float my) {
        for (const Combatant& o : actors_) {
            if (&o == &a || o.off || o.state == Combatant::kDead) continue;
            const float ex = nx - o.pos[0], ey = ny - o.pos[1], minD = a.radius + o.radius;
            if (ex * ex + ey * ey < minD * minD && ex * mx + ey * my < 0) return true;
        }
        if (!haveInput_) return false;
        const float ex = nx - input_.feet[0], ey = ny - input_.feet[1], minD = a.radius + CollisionWorld::kRadius;
        return ex * ex + ey * ey < minD * minD && ex * mx + ey * my < 0;
    };
    // Prueba la dirección y, si no puede, a los lados
    static const float kAhead[] = {0, 0.6f, -0.6f, 1.2f, -1.2f}, kAround[] = {0.6f, 1.2f, 1.8f, 2.4f, 0};
    const bool around = a.running && a.detourTime > 0;  // rodeando: siempre por el mismo lado, aunque tenga que ir hacia atrás
    for (float body : {wide, tight}) {
        for (int k = 0; k < 5; ++k) {
            const float tr = around ? kAround[k] * a.detourSide : kAhead[k];
            const float c = std::cos(tr), s = std::sin(tr);
            float mx = dx * c - dy * s, my = dx * s + dy * c;
            float nx = a.pos[0] + mx * step, ny = a.pos[1] + my * step, nz = a.pos[2];
            if (crowded(nx, ny, mx, my)) continue;  // lo más barato, primero
            if (!areas_.empty()) {
                float g = 0;
                bool any = stepGround(a, nx, ny, g);
                if (!waterStep(a, nx, ny, dt, g, any) || !any) continue;
                // Al bajar de un salto, el canto que deja atrás no cuenta: se mira a la altura de la que viene
                const bool drop = g < a.pos[2] - CollisionWorld::kStepHeight;
                const float at = drop ? a.pos[2] : g;
                if (!open || std::fabs(at - a.pos[2]) > kLevel) {
                    // Resbala por lo que toca. Si ya estaba más pegado que eso, basta con no arrimarse más
                    const float keep = std::min(body, now);
                    const float straight[2] = {nx, ny};
                    float gap = bodyGap(a, nx, ny, at, keep, near);
                    for (int turn = 0; turn < 4 && gap < keep - 0.01f && gap > 1e-3f; ++turn) {
                        const float out = (keep - gap) / gap;
                        nx += (nx - near[0]) * out, ny += (ny - near[1]) * out;
                        gap = bodyGap(a, nx, ny, at, keep, near);
                    }
                    if (gap < keep - 0.5f) continue;
                    float ex = nx - a.pos[0], ey = ny - a.pos[1];
                    const float went = std::sqrt(ex * ex + ey * ey);
                    if (ex * mx + ey * my < step * 0.25f || went > step * 1.5f || crossesWall(a, nx, ny)) continue;
                    if (went > 1e-4f) mx = ex / went, my = ey / went;
                    if (nx != straight[0] || ny != straight[1]) {  // ha resbalado: otro suelo
                        any = stepGround(a, nx, ny, g);
                        if (!waterStep(a, nx, ny, dt, g, any) || !any) continue;
                    }
                }
                nz = g;
            }
            if (crowded(nx, ny, mx, my) || a.undoes(dx, dy, mx, my)) continue;
            a.way[0] = mx, a.way[1] = my, a.wayAge = 0;
            a.moveSpeed = std::hypot(nx - a.pos[0], ny - a.pos[1]) / dt;
            a.pos[0] = nx;
            a.pos[1] = ny;
            a.pos[2] = nz;
            a.moveDir[0] = mx;
            a.moveDir[1] = my;
            return true;
        }
        if (areas_.empty() || tight >= wide) break;
    }
    a.blockedWait = 0.05f;
    return false;
}

void CombatWorld::meleeStrike(Combatant& a, uint32_t target) {
    Target t = targetOf(target);
    if (!t.valid) return;
    float dx = t.pos[0] - a.pos[0], dy = t.pos[1] - a.pos[1];
    float reach = a.radius + t.radius + a.meleeReach() + 15;
    if (dx * dx + dy * dy > reach * reach || std::fabs(t.pos[2] - a.pos[2]) > 90) return;  // se apartó a tiempo
    // Sin pared en medio (una ventana o una reja no se atraviesan de un mordisco)
    float mid[3] = {t.pos[0], t.pos[1], t.pos[2] + std::min(40.0f, (t.eye[2] - t.pos[2]) * 0.5f)};
    if (!canSee(a, mid) && !canSee(a, t.eye)) return;
    // Probabilidad de acertar según la habilidad
    if (rnd() > std::clamp(0.55f + a.combatSkill / 250.0f, 0.4f, 0.95f)) return;
    float dmg = !a.hasWeapon || !a.weapon.melee() ? float(a.unarmedDamage) : float(a.weapon.damage);
    dmg *= 0.8f + rnd() * 0.4f;
    const bool armed = a.hasWeapon && a.weapon.melee();
    float limb = 1;
    if (isVisitor(target)) return hitVisitor(target, a.ref, armed ? a.weapon.formId : 0, dmg, true);
    if (actors) dmg = strike(a.ref, target, armed ? a.weapon.formId : 0, true, dmg, armed ? float(a.weapon.critDamage) : 0,
                             armed ? a.weapon.critChanceMult : 0, limb);
    if (target == kHookPlayerRef) {
        damagePlayer(dmg, a.ref, a.hasWeapon ? a.weapon.formId : 0);
    } else if (Combatant* v = combatant(target)) {
        // Dónde da: un rayo del pecho del que golpea al del otro, contra sus huesos
        float from[3] = {a.pos[0], a.pos[1], a.pos[2] + a.height * (a.creature ? 0.5f : 0.7f)};
        float to[3] = {v->pos[0], v->pos[1], v->pos[2] + v->height * (0.35f + rnd() * 0.55f)};
        float d[3] = {to[0] - from[0], to[1] - from[1], to[2] - from[2]};
        float l = len3(d);
        int part = kPartTorso;
        float bt = 0;
        if (l > 1) {
            for (float& x : d) x /= l;
            if (hitBones(*v, from, d, l + v->radius * 2, 1.4f, bt, part)) {
                float p[3] = {from[0] + d[0] * bt, from[1] + d[1] * bt, from[2] + d[2] * bt};
                float back[3] = {-d[0], -d[1], -d[2]};
                bodyImpact(p, back, armed ? a.weapon.impactData : a.creature ? a.impactData : fistImpact_, *v);
            }
        }
        applyDamage(*v, dmg, part, a.ref, a.hasWeapon ? a.weapon.formId : 0, limb);
    }
}

void CombatWorld::rangedShot(Combatant& a, uint32_t target) {
    Target t = targetOf(target);
    if (!t.valid) return;
    float aimAt[3] = {t.pos[0], t.pos[1], t.pos[2] + (t.eye[2] - t.pos[2]) * 0.7f};
    shoot(a, a.weapon, target, aimAt);
}

// Disparo que manda un guion (FireWeapon, UseWeapon): hacia el blanco, o hacia delante si no hay
void CombatWorld::fireWeapon(uint32_t actor, uint32_t weapon, uint32_t target) {
    Combatant* a = combatant(actor);
    if (!a || a->off || a->state == Combatant::kDead || a->state == Combatant::kDown) return;
    const WeaponStats* w = a->hasWeapon ? &a->weapon : nullptr;
    if (weapon && (!w || w->formId != weapon)) {
        auto it = shotWeapons_.find(weapon);
        if (it == shotWeapons_.end()) {
            it = shotWeapons_.emplace(weapon, WeaponStats{}).first;
            if (!readWeapon(esm_, weapon, it->second)) it->second.formId = 0;
        }
        w = it->second.formId ? &it->second : nullptr;
    }
    if (!w || w->melee()) return;
    const Target t = targetOf(target);
    float aimAt[3] = {a->pos[0] + std::sin(a->yaw) * 2000, a->pos[1] + std::cos(a->yaw) * 2000, a->pos[2] + a->height * 0.72f};
    if (target && t.valid) {
        aimAt[0] = t.pos[0], aimAt[1] = t.pos[1], aimAt[2] = t.pos[2] + (t.eye[2] - t.pos[2]) * 0.7f;
    } else if (target && query) {
        float p[3];
        if (query->refPos(target, p)) std::memcpy(aimAt, p, sizeof aimAt);
    }
    if (target) a->yaw = std::atan2(aimAt[0] - a->pos[0], aimAt[1] - a->pos[1]);
    shoot(*a, *w, t.valid ? target : 0, aimAt);
}

bool CombatWorld::stayOut(const float from[3], float to[3]) const {
    float d[3] = {to[0] - from[0], to[1] - from[1], to[2] - from[2]};
    const float l = len3(d);
    if (l < 1e-3f) return false;
    for (float& v : d) v /= l;
    CollisionWorld::RayHit h;
    if (!rayWorld(from, d, l, h)) return false;
    const float t = std::max(0.0f, h.t - 2);
    for (int k = 0; k < 3; ++k) to[k] = from[k] + d[k] * t;
    return true;
}

void CombatWorld::shoot(Combatant& a, const WeaponStats& w, uint32_t target, const float aimAt[3]) {
    // Boca del cañón: delante del arma que lleva en la mano (si se ha pintado), si no a la altura del pecho
    float fwd[2] = {std::sin(a.yaw), std::cos(a.yaw)};
    float muzzle[3] = {a.pos[0] + fwd[0] * (a.radius + 8), a.pos[1] + fwd[1] * (a.radius + 8), a.pos[2] + a.chestUp()};
    const float chest[3] = {a.pos[0], a.pos[1], a.pos[2] + a.chestUp()};
    float hand[3] = {a.weaponM[12], a.weaponM[13], a.weaponM[14]};
    const bool stuck = a.weaponShown && stayOut(chest, hand);  // la mano ya está al otro lado
    if (stuck) std::memcpy(muzzle, hand, sizeof(muzzle));
    else if (a.weaponShown) {
        float aim[3] = {aimAt[0] - a.weaponM[12], aimAt[1] - a.weaponM[13], aimAt[2] - a.weaponM[14]};
        float l = len3(aim);
        if (l > 1)
            for (int k = 0; k < 3; ++k) muzzle[k] = a.weaponM[12 + k] + aim[k] / l * 14.0f;
    }
    // La de verdad, si el arma la trae
    float barrel[3] = {0, 0, 0}, tip[3];
    const bool gun = &w == &a.weapon && gunMuzzle(a, tip, barrel);
    if (gun && !stuck) std::memcpy(muzzle, tip, sizeof(muzzle));
    if (!stuck) stayOut(a.weaponShown ? hand : chest, muzzle);
    float d[3] = {aimAt[0] - muzzle[0], aimAt[1] - muzzle[1], aimAt[2] - muzzle[2]};
    float dist = len3(d);
    for (float& v : d) v /= std::max(dist, 1e-3f);
    sound(w.soundShoot3D, muzzle);
    std::memcpy(a.shotDir, d, sizeof(d));
    muzzleFlash(w, muzzle, gun && !w.embedded() ? barrel : d, gun ? a.ref : 0);
    // Lo que cae por el camino (Fat Man) se apunta más alto, para que llegue
    if (float vel[3]; !w.projectile.hitscan && w.projectile.explosionId && w.projectile.gravity > 0.01f && throwArc(muzzle, aimAt, w, vel)) {
        const float v = std::max(1e-3f, len3(vel));
        for (int k = 0; k < 3; ++k) d[k] = vel[k] / v;
    }
    // Puntería: la bala sale con un error que depende de la habilidad y de la dispersión del arma (en grados), y lo
    // que toque el rayo es lo que recibe: pared, el blanco u otro que se cruce
    float sigma = 0.6f + w.minSpread * 0.5f + w.spread * 0.15f + (100.0f - std::clamp(float(a.combatSkill), 0.0f, 100.0f)) * 0.04f;
    if (a.crippled(kPartLeftArm) || a.crippled(kPartRightArm)) sigma *= 1.6f;  // brazo tullido: tiembla
    for (int shot = 0; shot < std::max(1, w.numProjectiles); ++shot) {
        float ang = sigma * kPi / 180.0f * std::sqrt(-2.0f * std::log(std::max(1e-4f, rnd())));
        float rot = rnd() * 2 * kPi;
        float up[3] = {0, 0, 1};
        float s1[3] = {d[1] * up[2] - d[2] * up[1], d[2] * up[0] - d[0] * up[2], d[0] * up[1] - d[1] * up[0]};
        float l1 = len3(s1);
        if (l1 < 1e-4f) s1[0] = 1, s1[1] = 0, s1[2] = 0, l1 = 1;
        for (float& v : s1) v /= l1;
        float s2[3] = {d[1] * s1[2] - d[2] * s1[1], d[2] * s1[0] - d[0] * s1[2], d[0] * s1[1] - d[1] * s1[0]};
        float dir[3];
        float ta = std::tan(ang);
        for (int k = 0; k < 3; ++k) dir[k] = d[k] + (s1[k] * std::cos(rot) + s2[k] * std::sin(rot)) * ta;
        float dl = len3(dir);
        for (float& v : dir) v /= dl;
        const float range = std::max(w.projectile.range, 4000.0f);
        // Misiles: vuelan y explotan al tocar algo
        if (!w.projectile.hitscan && w.projectileId && w.projectile.explosion && w.projectile.explosionId) {
            Projectile pr;
            std::memcpy(pr.pos, muzzle, sizeof(pr.pos));
            for (int k = 0; k < 3; ++k) pr.vel[k] = dir[k] * w.projectile.speed;
            pr.life = w.projectile.range / w.projectile.speed;
            pr.gravity = w.projectile.gravity;
            pr.owner = a.ref, pr.weapon = w.formId, pr.impactData = w.impactData;
            pr.damage = w.pelletDamage(), pr.critDamage = float(w.critDamage), pr.critChance = w.critChanceMult;
            pr.limbMult = w.limbDamageMult;
            pr.explosion = w.projectile.explosionId;
            pr.model = w.projectile.model;
            noteThrow(pr);
            projectiles_.push_back(pr);
            showProjectile(projectiles_.back());
            continue;
        }
        // Paredes
        CollisionWorld::RayHit wh;
        const CellScene* wallScene = nullptr;
        float best = range;
        bool wall = rayWorld(muzzle, dir, range, wh, &wallScene);
        if (wall) best = wh.t;
        // El jugador: su cilindro (de los pies a un poco por encima de los ojos)
        bool hitPlayer = false;
        uint32_t hitGuest = 0;
        auto testPlayer = [&](const float* feet, const float* eye, uint32_t guest) {
            const float r = CollisionWorld::kRadius;
            float ox = muzzle[0] - feet[0], oy = muzzle[1] - feet[1];
            float A = dir[0] * dir[0] + dir[1] * dir[1], B = 2 * (ox * dir[0] + oy * dir[1]), C = ox * ox + oy * oy - r * r;
            float disc = B * B - 4 * A * C;
            if (A > 1e-6f && disc >= 0) {
                float t0 = (-B - std::sqrt(disc)) / (2 * A);
                float z = muzzle[2] + dir[2] * t0;
                if (t0 > 0 && t0 < best && z >= feet[2] && z <= eye[2] + 12) {
                    best = t0;
                    hitPlayer = true, hitGuest = guest;
                }
            }
        };
        if (haveInput_ && !playerDead_) testPlayer(input_.feet, input_.eye, 0);
        for (const Guest& g : guests_)
            if (g.at.valid) testPlayer(g.at.pos, g.at.eye, g.at.ref);
        // Los personajes (por sus huesos)
        Combatant* hitC = nullptr;
        int part = kPartTorso;
        for (Combatant& c : actors_) {
            if (c.off || c.ref == a.ref) continue;
            float t;
            int pt = kPartTorso;
            if (hitBones(c, muzzle, dir, best, 1.0f, t, pt) && t < best) {
                best = t;
                hitC = &c;
                part = pt;
                hitPlayer = false;
            }
        }
        float p[3] = {muzzle[0] + dir[0] * best, muzzle[1] + dir[1] * best, muzzle[2] + dir[2] * best};
        if (events) events->shotThrough(muzzle, p, a.ref, w.formId);
        shotTrail(w, muzzle, p, a.ref);
        if (shot == 0) noteShot(a.ref, w, muzzle, p);
        float dmg = w.pelletDamage() * (0.85f + rnd() * 0.3f);
        float limb = w.limbDamageMult;
        if (hitPlayer && hitGuest) {
            hitVisitor(hitGuest, a.ref, w.formId, dmg, false);
        } else if (hitPlayer) {
            if (actors) dmg = strike(a.ref, kHookPlayerRef, w.formId, false, dmg, float(w.critDamage), w.critChanceMult, limb);
            damagePlayer(dmg, a.ref, w.formId);
        } else if (hitC) {
            float back[3] = {-dir[0], -dir[1], -dir[2]};
            bodyImpact(p, back, w.impactData, *hitC);
            if (actors) dmg = strike(a.ref, hitC->ref, w.formId, false, dmg, float(w.critDamage), w.critChanceMult, limb);
            applyDamage(*hitC, dmg, part, a.ref, w.formId, limb);
        } else if (wall) {
            wallImpact(p, wh.n, dir, w.impactData, wallScene, wh.placement);
            if (events && wallScene && wh.placement >= 0 && size_t(wh.placement) < wallScene->placements.size() &&
                wallScene->placements[size_t(wh.placement)].refId)
                events->objectHit(wallScene->placements[size_t(wh.placement)].refId, a.ref, w.formId);
        }
        (void)target;
    }
}

float CombatWorld::playerReloadProgress() const {
    if (reloadLeft_ <= 0 || !playerWeapon_.formId) return -1;
    return std::clamp(1.0f - reloadLeft_ / std::max(0.1f, playerWeapon_.reloadTime), 0.0f, 1.0f);
}

// ------------------------------------------------------------------ cada fotograma

void CombatWorld::tick(float dt) {
    clock_ += dt;
    // Tras cargar una partida: los personajes, otra vez desde las escenas montadas (load los suelta)
    if (remount_) {
        remount_ = false;
        actors_.clear();
        mines_.clear();
        for (const Area& r : std::vector<Area>(areas_)) registerScene(r.scene, r.cw);
    }
    if (areas_.empty()) {
        CombatHooks::tick(dt);  // sin escena no hay combate de verdad
        return;
    }
    if (frozen_) return visitTick(dt);
    flash_ = std::max(0.0f, flash_ - dt / flashTime_);
    recoil_ = std::max(0.0f, recoil_ - dt * 7.0f);
    for (CombatEffect& e : effects_) e.age += dt;
    effects_.erase(std::remove_if(effects_.begin(), effects_.end(), [](const CombatEffect& e) { return e.age >= e.life; }),
                   effects_.end());
    // Proyectiles en vuelo (una explosión puede añadir otros: por índice)
    for (size_t i = 0; i < projectiles_.size();) {
        Projectile p = projectiles_[i];
        const bool gone = flyProjectile(p, dt);
        showProjectile(p);
        if (gone) bursts_.stop(p.burst), projectiles_.erase(projectiles_.begin() + long(i));
        else projectiles_[i++] = p;
    }
    vatsTick(dt);
    updateExplosives(dt);
    updateObjects(dt);
    updateBursts(dt);
    updateDetection(dt);
    updatePlayerWeapon(dt);
    // Lo que cambian los guiones y los efectos en la salud de los demás
    if ((healthTimer_ += dt) > 0.5f) {
        healthTimer_ = 0;
        for (Combatant& a : actors_)
            if (a.state != Combatant::kDead && a.state != Combatant::kDown) readHealth(a);
    }
    for (Combatant& a : actors_) {
        bool wasOff = a.off;
        if (!a.driven) syncFromScene(a);
        else {
            // Andando por su cuenta, el sitio lo lleva el mundo; en combate, el combate
            if (!fighting_.count(a.ref) && a.state == Combatant::kIdle) syncFromScene(a);
            a.off = a.scene->placements[size_t(a.placement)].hidden;
        }
        if (a.off && !wasOff && fighting_.count(a.ref)) CombatHooks::stopCombat(a.ref);
        float before[4] = {a.pos[0], a.pos[1], a.pos[2], a.yaw};
        a.hitStun = std::max(0.0f, a.hitStun - dt);
        a.moveSpeed = 0;
        a.yawBefore = a.yaw;
        if (!a.off) combatThink(*this, a, dt);
        // Inclinación hacia el blanco (personas con arma de fuego en combate)
        {
            float want = 0;
            if (a.hasWeapon && !a.weapon.melee() && a.weaponOut && a.state != Combatant::kDead &&
                a.state != Combatant::kDown && fighting_.count(a.ref)) {
                uint32_t aimTarget = fighting_[a.ref];
                if (aimTarget == kHookPlayerRef && isVisitor(a.sightOf) && targetOf(a.sightOf).valid) aimTarget = a.sightOf;
                const Target t = targetOf(aimTarget);
                if (t.valid) {
                    float dx = t.pos[0] - a.pos[0], dy = t.pos[1] - a.pos[1];
                    float dz = t.pos[2] + (t.eye[2] - t.pos[2]) * 0.7f - (a.pos[2] + a.chestUp());
                    want = std::clamp(std::atan2(dz, std::max(30.0f, std::sqrt(dx * dx + dy * dy))), -0.8f, 0.8f);
                }
            }
            a.aimPitch += (want - a.aimPitch) * std::min(1.0f, dt * 6.0f);
        }
        // Empujón (explosión, PushActorAway): resbala por el suelo y se frena
        if (a.pushTime > 0 && !a.off && !a.ragdoll) {
            float sp = std::sqrt(a.push[0] * a.push[0] + a.push[1] * a.push[1]);
            if (sp > 1) moveActor(a, a.push[0], a.push[1], sp, dt);
            a.moveSpeed = 0;
            a.push[0] *= std::max(0.0f, 1 - 4 * dt), a.push[1] *= std::max(0.0f, 1 - 4 * dt);
            a.pushTime -= dt;
        }
        if (a.swimming && !a.off && !a.ragdoll && a.moveSpeed <= 0 && fighting_.count(a.ref)) riseAfloat(a, dt);
        if (a.driven && !a.ragdoll) {
            const KfAnim* k = a.anim.cur.get();
            const float t0 = a.anim.t;
            if (a.state == Combatant::kDead || !query || !query->isFrozen(a.ref)) a.anim.advance(dt);
            if (k && k == a.anim.cur.get() && !a.anim.reverse && !k->textKeys.empty() && !a.off) keySounds(*k, t0, a.anim.t, a.pos);
        }
        if (fighting_.count(a.ref)) fightTime_[a.ref] += dt;
        if (a.ragdoll) continue;  // su sitio lo lleva la caída (updateRagdolls)
        if (a.pos[0] != before[0] || a.pos[1] != before[1] || a.pos[2] != before[2] || a.yaw != before[3]) writePlacement(a);
    }
    updateRagdolls(dt);
}

int CombatWorld::knockedState(uint32_t ref) {
    const Combatant* c = combatant(ref);
    if (!c || c->state == Combatant::kDead) return 0;
    if (c->state == Combatant::kDown || c->pushTime > 0) return 1;
    if (c->anim.clip == kClipGetUp && !c->anim.finished()) return 2;
    return 0;
}

std::string CombatWorld::animFolder(uint32_t ref) {
    const Combatant* c = combatant(ref);
    if (!c) return {};
    std::string d = c->animDir;
    if (d.rfind("meshes\\", 0) == 0) d.erase(0, 7);
    while (!d.empty() && d.back() == '\\') d.pop_back();
    return d;
}

bool CombatWorld::alerted(uint32_t ref) {
    const Combatant* c = combatant(ref);
    if (!c || c->off || c->state == Combatant::kDead || c->state == Combatant::kDown) return false;
    if (c->alert || c->warnAt) return true;
    if (c->aggression <= 0 || !hostileTo(*c, kHookPlayerRef)) return false;
    const int lv = detectionLevel(ref, kHookPlayerRef);
    return lv == kNoticed || lv == kLost;
}

bool CombatWorld::cowering(uint32_t ref) {
    const Combatant* c = combatant(ref);
    return c && !c->off && c->state == Combatant::kFlee && c->fleeWait > 0 && c->moveSpeed <= 1;
}

// En plena pelea manda el combate: solo si está quieto y sin hacer otra cosa, y cualquier cosa que haga lo corta.
// kf vacío: solo dice si podría
bool CombatWorld::taunt(uint32_t ref, const std::string& kf) {
    Combatant* c = combatant(ref);
    if (!c || c->off || !c->anims || c->ragdoll || c->moveSpeed > 1 || c->swimming || c->anim.clip != kClipIdle || c->anim.blend < 1) return false;
    if (kf.empty()) return true;
    const auto k = anims_.load(BsaArchive::normalize("meshes\\" + kf));
    if (!k || k->duration <= 0) return false;
    c->anim.play(k, kClipTaunt, k->loopStart >= 0 && cowering(ref), 1, 0.25f, true);
    c->driven = true;
    if (onClip) onClip(*c, kClipTaunt, kf);
    return true;
}

bool CombatWorld::facingUp(uint32_t ref) {
    auto it = lying_.find(ref);
    return it == lying_.end() || (it->second & 1);
}

bool CombatWorld::leftUp(uint32_t ref) {
    auto it = lying_.find(ref);
    return it != lying_.end() && (it->second & 2);
}

}  // namespace f3
