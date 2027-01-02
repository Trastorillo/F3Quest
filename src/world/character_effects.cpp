// Del personaje, lo que cambia con el tiempo y con las ventajas: efectos de magia (medicinas, comida, venenos, ropa
// encantada, radiación, adicciones), ventajas, subir de nivel, y las cuentas del combate y del comercio.
// Los datos los lee EffectDb (effects.h); los ajustes son GMST del ESM.
#include <algorithm>
#include <array>
#include <cmath>

#include "world/character.h"
#include "world/leveled.h"

namespace f3 {
namespace {

constexpr int kMaxRads = 1000;
// Lo que le llega a la salud cuando el estimulante se pone en una parte del cuerpo. En el juego es una fracción fija
// ("un poco"), pero su valor no se conoce: este es nuestro
constexpr double kLimbToHealth = 0.25;
constexpr double kMaxResist = 85;       // % como mucho de resistencia a la radiación o al veneno
constexpr int kConditionOr = 0x1;       // CTDA: "o" con la siguiente
enum { kIsForm = 72, kWeaponAnimType = 108, kWeaponSkillType = 109, kInList = 372, kVatsValue = 408 };  // condiciones que se miran aquí
constexpr uint32_t kVatsTargetPart = 5;
enum MiscStat { kStimpaks = 6, kChemsTaken = 9, kTimesAddicted = 10 };

// Valores que una habilidad puesta va curando o dañando, en vez de subir el máximo
bool pool(int a) {
    return a == av::Health || a == av::ActionPoints || a == av::RadiationRads ||
           (a >= av::PerceptionCondition && a <= av::BrainCondition);
}

}  // namespace

bool CharacterSystem::allowed(const std::vector<Condition>& c, uint32_t ref, uint32_t target) {
    return c.empty() || !query || query->conditions(c, ref, target);
}

const WeaponStats* CharacterSystem::weaponStats(uint32_t form) {
    if (!form) return nullptr;
    auto it = weapons_.find(form);
    if (it == weapons_.end()) {
        it = weapons_.emplace(form, WeaponStats{}).first;
        if (!readWeapon(esm_, form, it->second)) it->second.formId = 0;
    }
    return it->second.formId ? &it->second : nullptr;
}

// ------------------------------------------------------------------ ventajas

double CharacterSystem::perkValue(int point, double v, uint32_t target, uint32_t weapon, int limb) {
    // Pestaña 0: el jugador; 1: el arma, si la hay; las demás, el otro
    auto conditionOk = [&](int tab, const Condition& c) {
        if (c.function == kVatsValue) return c.param1 == kVatsTargetPart && (int(c.param2) == limb) == (c.value != 0);
        // El tipo de arma lo preguntan al jugador (la que lleva): si se sabe cuál es, esa
        if (c.function == kWeaponAnimType && weapon && tab < 2) {
            const WeaponStats* w = weaponStats(weapon);
            return (weaponAnimGroup(w ? w->anim : 0) == int(c.value)) == (c.op == 0);
        }
        if (tab == 1 && weapon) {
            const WeaponStats* w = weaponStats(weapon);
            bool yes = false;
            if (c.function == kWeaponSkillType) yes = w && w->skill == c.param1;
            else if (c.function == kIsForm) yes = weapon == c.param1;
            else if (c.function == kInList) {
                const std::vector<uint32_t> l = items_.formList(c.param1);
                yes = std::find(l.begin(), l.end(), weapon) != l.end();
            }
            return yes == (c.value != 0);
        }
        return tab == 0 ? allowed({c}, kPlayerRef, target) : target && allowed({c}, target, kPlayerRef);
    };
    auto tabOk = [&](int tab, const std::vector<Condition>& cs) {
        bool group = false;
        for (size_t i = 0; i < cs.size(); ++i) {
            group = group || conditionOk(tab, cs[i]);
            if ((cs[i].flags & kConditionOr) && i + 1 < cs.size()) continue;
            if (!group) return false;
            group = false;
        }
        return true;
    };
    std::vector<const PerkEffect*> on;
    for (const auto& [id, rank] : perks_) {
        const Perk* p = effects_.perk(id);
        if (!p) continue;
        for (const PerkEffect& e : p->effects) {
            if (e.kind != 2 || e.point != point || e.rank != rank - 1) continue;
            bool ok = true;
            for (const auto& [tab, cs] : e.conditions) ok = ok && tabOk(tab, cs);
            if (ok) on.push_back(&e);
        }
    }
    std::stable_sort(on.begin(), on.end(), [](const PerkEffect* a, const PerkEffect* b) { return a->priority > b->priority; });
    for (const PerkEffect* e : on) {
        if (e->function == 1) v = e->value;
        else if (e->function == 2) v += e->value;
        else if (e->function == 3) v *= e->value;
    }
    return v;
}

void CharacterSystem::dropDeathItems(uint32_t dead) {
    if (dead == kPlayerRef) return;
    Actor& a = actor(dead);
    LeveledScope scope(dead);
    uint32_t h = spawnSeed(a.base);
    for (const auto& [form, n] : items_.deathItems(a.base, currentSpawn().level)) {
        h = h * 1664525u + 1013904223u;
        a.inv.add(form, n, 0.35f + 0.5f * float(h >> 16) / 65535.0f);  // gastado, como lo que llevan
        trace("  (personaje) " + formName(a.base) + " suelta " + formName(form) + " x" + std::to_string(n));
    }
    menus_.boxChanged(dead);
}

void CharacterSystem::giveDeathItems(uint32_t dead) {
    for (const auto& [id, rank] : perks_) {
        const Perk* p = effects_.perk(id);
        if (!p) continue;
        for (const PerkEffect& e : p->effects) {
            if (e.kind != 2 || e.point != entry::DeathItems || !e.list || e.rank != rank - 1) continue;
            bool ok = true;
            for (const auto& [tab, cs] : e.conditions) ok = ok && allowed(cs, tab == 0 ? kPlayerRef : dead, tab == 0 ? dead : kPlayerRef);
            if (!ok) continue;
            addItem(dead, e.list, 1, true);
            trace("  (personaje) " + p->edid + " deja algo en " + formName(baseOf(dead)));
        }
    }
}

bool CharacterSystem::hasPerk(uint32_t ref, uint32_t perk) { return ref == kPlayerRef && perkRank(perk) > 0; }

void CharacterSystem::addPerk(uint32_t perk) {
    const Perk* p = effects_.perk(perk);
    int& rank = perks_[perk];
    if (p && rank >= p->ranks) return;
    const int now = ++rank;
    if (!p) return;
    trace("  (personaje) ventaja " + p->edid + " (rango " + std::to_string(now) + ")");
    if (!p->hidden) notice("Perk: " + p->name);
    if (events)
        for (const PerkEffect& e : p->effects)
            if (e.kind == 0 && e.rank == now - 1) events->perkStage(e.form, e.stage);
    refreshMagic(kPlayerRef);
    menus_.touch();
}

void CharacterSystem::removePerk(uint32_t perk) {
    if (!perks_.erase(perk)) return;
    refreshMagic(kPlayerRef);
    menus_.touch();
}

bool CharacterSystem::perkAllowed(uint32_t perk) {
    const Perk* p = effects_.perk(perk);
    return p && p->playable && !p->hidden && !p->trait && player().level() >= p->minLevel && perkRank(perk) < p->ranks &&
           allowed(p->conditions, kPlayerRef);
}

std::vector<uint32_t> CharacterSystem::perkChoices() {
    std::vector<uint32_t> out;
    for (uint32_t p : effects_.playablePerks())
        if (perkAllowed(p)) out.push_back(p);
    return out;
}

int CharacterSystem::skillPoints() {
    const double intel = std::clamp(player().permanent(av::Intelligence), 1.0, 10.0);
    const double n = statsDb_.gmst("iLevelUpSkillPointsBase", 11) + (intel - 1) * statsDb_.gmst("iLevelUpSkillPointsInterval", 1);
    return int(perkValue(entry::SkillPoints, n) + 0.5);
}

void CharacterSystem::levelUp(const std::map<int, int>& points, uint32_t perk) {
    if (pendingLevels_ <= 0) return;
    --pendingLevels_;
    for (const auto& [skill, n] : points)
        if (av::usedSkill(skill) && n > 0) player().setBase(skill, std::min(100.0, player().base(skill) + n));
    if (perk && perkAllowed(perk)) addPerk(perk);
    menus_.touch();
}

void CharacterSystem::autoLevelUp() {
    while (pendingLevels_ > 0) {
        std::map<int, int> pts;
        int left = skillPoints();
        std::vector<int> order(player().tags().begin(), player().tags().end());
        for (int a = av::kSkillFirst; a < av::kSkillFirst + av::kSkillCount; ++a)
            if (av::usedSkill(a) && !player().tagged(a)) order.push_back(a);
        while (left > 0) {
            bool any = false;
            for (int a : order)
                if (left > 0 && player().base(a) + pts[a] < 100) {
                    ++pts[a], --left, any = true;
                    if (!player().tagged(a)) break;
                }
            if (!any) break;
        }
        const std::vector<uint32_t> perks = perkChoices();
        levelUp(pts, perks.empty() ? 0 : perks.front());
    }
}

// ------------------------------------------------------------------ magia

// Lo que suma ahora cada valor de actor: todo desde cero
void CharacterSystem::refreshMagic(uint32_t ref) {
    Actor& a = actor(ref);
    dirtyMagic_.erase(ref);
    std::array<double, av::Count> m{};
    std::vector<std::pair<int, double>> flow;
    std::set<std::pair<uint32_t, int>> scripts;  // efectos sin duración que llevan guion o paralizan
    auto always = [&](uint32_t form, bool own) {
        const EffectSource* s = effects_.source(form);
        if (!s) return;
        for (size_t i = 0; i < s->effects.size(); ++i) {
            const Effect& e = s->effects[i];
            if (e.target != 0 || !allowed(e.conditions, ref)) continue;
            if (e.kind == EffectKind::Script || e.kind == EffectKind::Paralysis) {
                if (own) scripts.insert({form, int(i)});
                continue;
            }
            if (e.kind == EffectKind::Invisibility) {
                m[av::Invisibility] += 1;
                continue;
            }
            if (e.kind != EffectKind::Value || e.av < 0 || e.av >= av::Count) continue;
            const double v = e.detrimental ? -e.magnitude : e.magnitude;
            if (pool(e.av) && !e.recover) flow.push_back({e.av, v});
            else m[size_t(e.av)] += v;
        }
    };
    if (auto it = spells_.find(ref); it != spells_.end())
        for (uint32_t s : it->second) always(s, true);
    if (ref != kPlayerRef)
        for (uint32_t s : effects_.actorSpells(a.base)) always(s, false);
    for (const InvEntry& e : a.inv.items())
        if (e.equipped)
            if (const ItemInfo* in = items_.item(e.form); in && in->kind == ItemKind::Apparel)
                if (uint32_t en = effects_.enchantment(e.form)) always(en, true);  // el guion de lo puesto, a cualquiera (el collar)
    if (ref == kPlayerRef) {
        for (const auto& [id, rank] : perks_)
            if (const Perk* p = effects_.perk(id))
                for (const PerkEffect& e : p->effects)
                    if (e.kind == 1 && e.rank == rank - 1) always(e.form, true);
        uint32_t sick = 0;
        int stage = 0;
        for (const auto& [rads, spell] : effects_.radiationStages())
            if (a.stats.get(av::RadiationRads) >= rads && rads < kMaxRads) sick = spell, stage = rads;
        if (sick) always(sick, true);
        if (stage != radStage_) {
            if (stage > radStage_)
                if (const EffectSource* s = effects_.source(sick)) notice(s->name);
            radStage_ = stage;
        }
        // La abstinencia no se nota mientras dura la sustancia
        for (uint32_t w : addicted_) {
            bool eased = false;
            for (const ActiveEffect& x : active_)
                if (const EffectSource* s = x.ref == ref ? effects_.source(x.source) : nullptr; 
                    s && s->withdrawal == w && size_t(x.index) < s->effects.size() && s->effects[size_t(x.index)].av >= 0)
                    eased = true;  // (el que lleva la cuenta del consumo, sin valor, dura 30 horas y no alivia)
            if (!eased) always(w, true);
        }
    }
    for (const ActiveEffect& x : active_) {
        if (x.ref != ref || x.left < 0) continue;
        const EffectSource* s = effects_.source(x.source);
        if (!s || size_t(x.index) >= s->effects.size()) continue;
        const Effect& e = s->effects[size_t(x.index)];
        if (e.kind == EffectKind::Invisibility) m[av::Invisibility] += 1;
        else if (e.kind == EffectKind::Value && e.recover && e.av >= 0 && e.av < av::Count)
            m[size_t(e.av)] += e.detrimental ? -x.amount : x.amount;
    }
    const double before = a.stats.get(av::Health);
    a.stats.setMagic(m);
    // Perder salud máxima deja con un hilo de vida, no mata
    if (const double now = a.stats.get(av::Health); before > 0 && now <= 0) a.stats.restore(av::Health, 1 - now);
    a.perSecond = std::move(flow);
    // Los que llevan guion empiezan y acaban con lo que los pone
    std::vector<ActiveEffect> over;
    for (size_t i = 0; i < active_.size();) {
        const ActiveEffect x = active_[i];
        if (x.ref != ref || x.left >= 0 || scripts.erase({x.source, x.index})) {
            ++i;
            continue;
        }
        active_.erase(active_.begin() + long(i));
        over.push_back(x);
    }
    for (const ActiveEffect& x : over) endEffect(x);
    for (const auto& [form, i] : scripts) {
        ActiveEffect x;
        x.ref = ref, x.source = form, x.index = i, x.left = -1;
        startEffect(x, effects_.source(form)->effects[size_t(i)]);
    }
    if (ref == kPlayerRef) menus_.touch();
}

void CharacterSystem::startEffect(ActiveEffect a, const Effect& e) {
    a.instance = nextInstance_++;
    active_.push_back(a);
    if (!events) return;
    if (e.kind == EffectKind::Script && e.script) events->effectScript(a.ref, a.instance, e.script, 17, 0);
    if (e.kind == EffectKind::Paralysis) events->paralyzed(a.ref, true);
}

void CharacterSystem::endEffect(const ActiveEffect& a) {
    const EffectSource* s = effects_.source(a.source);
    if (!s || !events || size_t(a.index) >= s->effects.size()) return;
    const Effect& e = s->effects[size_t(a.index)];
    if (e.kind == EffectKind::Script && e.script) events->effectScript(a.ref, a.instance, e.script, 18, 0);
    if (e.kind == EffectKind::Paralysis) events->paralyzed(a.ref, false);
}

// Quita los que duran de una fuente
void CharacterSystem::stopEffects(uint32_t ref, uint32_t source) {
    std::vector<ActiveEffect> over;
    for (size_t i = 0; i < active_.size();) {
        if (active_[i].ref != ref || active_[i].source != source || active_[i].left < 0) {
            ++i;
            continue;
        }
        over.push_back(active_[i]);
        active_.erase(active_.begin() + long(i));
    }
    for (const ActiveEffect& a : over) endEffect(a);
}

void CharacterSystem::hurt(uint32_t ref, double amount, uint32_t cause) {
    const double before = stats(ref).get(av::Health);
    damageAV(ref, av::Health, amount);
    if (before > 0 && stats(ref).get(av::Health) <= 0 && events) events->healthGone(ref, cause);
}

void CharacterSystem::change(uint32_t ref, const Effect& e, double amount, int spellType) {
    if (e.av < 0 || amount <= 0) return;
    if (!e.detrimental) {
        restoreAV(ref, e.av, amount);
        return;
    }
    const int resist = e.resist < 0 && spellType == 5 ? int(av::PoisonResist) : e.resist;
    if (resist >= 0) amount *= 1 - std::clamp(getAV(ref, resist), 0.0, kMaxResist) / 100;
    if (e.av == av::Health) hurt(ref, amount, 0);
    else damageAV(ref, e.av, amount);
}

bool CharacterSystem::drunk() {
    constexpr uint32_t kAlcohol = 0x0006698C;  // WithdrawalAlcohol: la abstinencia de la cerveza, el vino, el vodka... y solo de ellos
    for (const ActiveEffect& x : active_)
        if (const EffectSource* s = x.ref == kPlayerRef && x.left > 0 ? effects_.source(x.source) : nullptr;
            s && s->withdrawal == kAlcohol && size_t(x.index) < s->effects.size() && s->effects[size_t(x.index)].av >= 0)
            return true;
    return false;
}

void CharacterSystem::cast(uint32_t ref, uint32_t source, uint32_t caster, int limb) {
    (void)caster;
    const EffectSource* s = effects_.source(source);
    if (!s) return;
    double boost = 1, longer = 1;
    if (ref == kPlayerRef) {
        if (s->medicine)
            boost += statsDb_.gmst("fMagicMedicineSkillMult", 2) * std::clamp(getAV(ref, av::Medicine), 0.0, 100.0) / 100;
        if (s->withdrawal) {
            longer = perkValue(entry::ChemDuration, 1);
            modMiscStat(kChemsTaken, 1);
        }
    }
    stopEffects(ref, source);  // la misma sustancia otra vez no se suma: empieza de nuevo
    for (size_t i = 0; i < s->effects.size(); ++i) {
        const Effect& e = s->effects[i];
        if (!allowed(e.conditions, ref)) continue;
        ActiveEffect a;
        a.ref = ref, a.source = source, a.index = int(i);
        a.left = float(e.duration * longer);
        a.amount = e.magnitude * (e.detrimental ? 1 : boost);
        if (e.av == av::RadiationRads && e.detrimental && ref == kPlayerRef && s->spellType < 0)
            a.amount = perkValue(entry::DrinkRadiation, a.amount);
        switch (e.kind) {
            case EffectKind::Stimpak:  // además de la salud, las heridas
                if (limb >= av::PerceptionCondition && limb <= av::BrainCondition) {
                    // A una parte: toda la cura va a ella y a la salud solo le llega un resto
                    restoreAV(ref, limb, a.amount);
                    restoreAV(ref, av::Health, a.amount * kLimbToHealth);
                } else {
                    for (int b = av::PerceptionCondition; b <= av::BrainCondition; ++b) restoreAV(ref, b, a.amount);
                    restoreAV(ref, av::Health, a.amount);
                }
                if (ref == kPlayerRef) modMiscStat(kStimpaks, 1);
                break;
            case EffectKind::CureAddiction:
                if (ref == kPlayerRef) addicted_.clear();
                break;
            case EffectKind::Script:
                // Sin duración: su guion corre de una vez (empieza y acaba)
                if (e.duration > 0) startEffect(a, e);
                else if (events && e.script) {
                    const uint32_t id = nextInstance_++;
                    events->effectScript(ref, id, e.script, 17, 0);
                    events->effectScript(ref, id, e.script, 18, 0);
                }
                break;
            case EffectKind::Value:
                if (e.duration > 0) startEffect(a, e);
                else change(ref, e, a.amount, s->spellType);
                break;
            case EffectKind::Paralysis:
            case EffectKind::Invisibility:
                if (e.duration > 0) startEffect(a, e);
                break;
            default: break;
        }
    }
    if (ref == kPlayerRef && s->withdrawal && s->addiction > 0 && !addicted_.count(s->withdrawal) &&
        roll() < perkValue(entry::AddictionChance, s->addiction)) {
        addicted_.insert(s->withdrawal);
        modMiscStat(kTimesAddicted, 1);
        const EffectSource* w = effects_.source(s->withdrawal);
        notice(w && !w->name.empty() ? w->name : "You are addicted");
    }
    refreshMagic(ref);
}

void CharacterSystem::addSpell(uint32_t ref, uint32_t spell) {
    const EffectSource* s = effects_.source(spell);
    if (ref == kPlayerRef && s && s->spellType == 10) addicted_.insert(spell);
    else spells_[ref].insert(spell);
    refreshMagic(ref);
}

void CharacterSystem::removeSpell(uint32_t ref, uint32_t spell) {
    spells_[ref].erase(spell);
    if (ref == kPlayerRef) addicted_.erase(spell);
    refreshMagic(ref);
}

bool CharacterSystem::hasSpell(uint32_t ref, uint32_t spell) {
    auto i = spells_.find(ref);
    return (i != spells_.end() && i->second.count(spell)) || (ref == kPlayerRef && addicted_.count(spell));
}

void CharacterSystem::dispel(uint32_t ref, uint32_t spell) {
    stopEffects(ref, spell);
    refreshMagic(ref);
}

bool CharacterSystem::hasMagicEffect(uint32_t ref, uint32_t mgef) {
    auto has = [&](uint32_t form) {
        if (const EffectSource* s = effects_.source(form))
            for (const Effect& e : s->effects)
                if (e.mgef == mgef) return true;
        return false;
    };
    for (const ActiveEffect& a : active_)
        if (a.ref == ref)
            if (const EffectSource* s = effects_.source(a.source);
                s && size_t(a.index) < s->effects.size() && s->effects[size_t(a.index)].mgef == mgef)
                return true;
    if (auto it = spells_.find(ref); it != spells_.end())
        for (uint32_t s : it->second)
            if (has(s)) return true;
    if (ref == kPlayerRef)
        for (uint32_t s : addicted_)
            if (has(s)) return true;
    return false;
}

std::vector<std::pair<std::string, std::string>> CharacterSystem::effectList() {
    std::vector<std::pair<std::string, std::string>> out;
    auto text = [&](const Effect& e, double v) {
        return statsDb_.abbrev(e.av) + (e.detrimental ? " -" : " +") + std::to_string(int(v));
    };
    auto add = [&](uint32_t form, const std::string& name) {
        const EffectSource* s = effects_.source(form);
        if (!s) return;
        for (const Effect& e : s->effects)
            if (e.kind == EffectKind::Value && e.av >= 0 && allowed(e.conditions, kPlayerRef))
                out.push_back({name.empty() ? s->name : name, text(e, e.magnitude)});
    };
    for (const ActiveEffect& a : active_) {
        const EffectSource* s = a.ref == kPlayerRef && a.left >= 0 ? effects_.source(a.source) : nullptr;
        if (!s || size_t(a.index) >= s->effects.size()) continue;
        const Effect& e = s->effects[size_t(a.index)];
        if (e.kind == EffectKind::Value && e.av >= 0)
            out.push_back({s->name, text(e, a.amount) + " (" + std::to_string(int(a.left)) + " s)"});
    }
    uint32_t sick = 0;
    for (const auto& [rads, spell] : effects_.radiationStages())
        if (player().get(av::RadiationRads) >= rads && rads < kMaxRads) sick = spell;
    if (sick) add(sick, "");
    for (uint32_t w : addicted_) add(w, "");
    for (const InvEntry& e : playerInventory().items())
        if (const ItemInfo* in = e.equipped ? items_.item(e.form) : nullptr; in && in->kind == ItemKind::Apparel)
            if (uint32_t en = effects_.enchantment(e.form)) add(en, in->name);
    return out;
}

void CharacterSystem::tickEffects(float dt) {
    if (dt <= 0) return;
    // Los guiones de los efectos pueden poner y quitar otros: se va por su número, no por su sitio
    std::vector<uint32_t> ids;
    for (const ActiveEffect& a : active_) ids.push_back(a.instance);
    for (uint32_t id : ids) {
        auto find = [&] { return std::find_if(active_.begin(), active_.end(), [&](const ActiveEffect& x) { return x.instance == id; }); };
        auto it = find();
        if (it == active_.end()) continue;
        const ActiveEffect a = *it;
        const EffectSource* s = effects_.source(a.source);
        if (!s || size_t(a.index) >= s->effects.size()) {
            active_.erase(it);
            continue;
        }
        const Effect& e = s->effects[size_t(a.index)];
        const float step = a.left < 0 ? dt : std::min(dt, a.left);
        if (e.kind == EffectKind::Value && !e.recover) change(a.ref, e, a.amount * step, s->spellType);
        else if (e.kind == EffectKind::Script && e.script && events) events->effectScript(a.ref, a.instance, e.script, 19, dt);
        it = find();
        if (it == active_.end() || it->left < 0) continue;
        it->left -= dt;
        if (it->left > 0) continue;
        active_.erase(it);
        endEffect(a);
        dirtyMagic_.insert(a.ref);
    }
    magicTimer_ -= dt;
    if (magicTimer_ <= 0) {
        magicTimer_ = 0.5f;
        dirtyMagic_.insert(kPlayerRef);  // sus condiciones cambian solas (la hora, dónde está, la salud)
    }
    ids.assign(dirtyMagic_.begin(), dirtyMagic_.end());
    for (uint32_t id : ids) {
        if (id == kPlayerRef || (query && query->isActor(id))) refreshMagic(id);
        dirtyMagic_.erase(id);
    }
    secondTimer_ += dt;
    if (secondTimer_ < 1) return;
    const double secs = secondTimer_;
    secondTimer_ = 0;
    std::vector<std::pair<uint32_t, std::pair<int, double>>> flow;
    for (const auto& [id, a] : actors_)
        for (const auto& f : a.perSecond) flow.push_back({id, f});
    std::sort(flow.begin(), flow.end());
    for (const auto& [id, f] : flow) {
        if (stats(id).get(av::Health) <= 0) continue;  // a los muertos, nada
        const double v = f.second * secs;
        if (v > 0) restoreAV(id, f.first, v);
        else if (f.first == av::Health) hurt(id, -v, 0);
        else damageAV(id, f.first, -v);
    }
}

void CharacterSystem::radiate(uint32_t ref, double rads) {
    if (ref != kPlayerRef || rads <= 0) return;
    rads *= 1 - std::clamp(getAV(ref, av::RadResist), 0.0, kMaxResist) / 100;
    damageAV(ref, av::RadiationRads, rads);
    if (stats(ref).get(av::RadiationRads) >= kMaxRads && events) events->healthGone(ref, 0);
}

void CharacterSystem::timePassed(double hours, bool sleeping) {
    // Los efectos cuentan segundos de verdad: el reloj del juego va 30 veces más deprisa
    const float secs = float(hours * 3600 / 30);
    for (ActiveEffect& a : active_)
        if (a.left > 0) a.left = std::max(0.01f, a.left - secs);
    if (sleeping) player().resetHealth();
    dirtyMagic_.insert(kPlayerRef);
    menus_.touch();
}

// ------------------------------------------------------------------ combate

double CharacterSystem::weaponPower(uint32_t who, uint32_t weapon, double dmg, bool melee) {
    const WeaponStats* w = weaponStats(weapon);
    auto g = [&](const char* n, float f) { return double(statsDb_.gmst(n, f)); };
    const int skill = w ? int(w->skill) : int(av::Unarmed);
    if (av::isSkill(skill))
        dmg *= g("fDamageSkillBase", 0.5f) + g("fDamageSkillMult", 0.5f) * std::clamp(getAV(who, skill), 0.0, 100.0) / 100;
    if (w && w->health > 0) {
        const double c = inventory(who).condition(weapon);
        dmg *= melee ? g("fDamageMeleeWeapCondBase", 0.5f) + g("fDamageMeleeWeapCondMult", 0.5f) * c
                     : g("fDamageGunWeapCondBase", 0.66f) + g("fDamageGunWeapCondMult", 0.34f) * c;
    }
    if (melee) dmg += getAV(who, skill == av::Unarmed ? av::UnarmedDamage : av::MeleeDamage);
    return dmg;
}

void CharacterSystem::hit(HitInfo& h) {
    const bool mine = h.attacker == kPlayerRef;
    if (h.target == kPlayerRef && h.attacker) attackedMe_.insert(h.attacker);  // defenderse no es asesinato
    const WeaponStats* w = weaponStats(h.weapon);
    auto g = [&](const char* n, float f) { return double(statsDb_.gmst(n, f)); };
    double dmg = h.damage;
    if (h.attacker && (w || mine)) dmg = weaponPower(h.attacker, h.weapon, dmg, h.melee);
    if (mine) {
        dmg = perkValue(entry::WeaponDamage, dmg, h.target, h.weapon);
        const double chance = perkValue(entry::CritChance, getAV(h.attacker, av::CritChance) / 100 * h.critChance, h.target, h.weapon);
        h.critical = h.sneak || roll() < chance;
        if (h.critical) dmg += perkValue(entry::CritDamage, h.critDamage, h.target, h.weapon);
        if (h.sneak) dmg *= g("fCombatDamageBonusSneakingMult", 2);
    } else if (h.attacker) {
        double chance = getAV(h.attacker, av::CritChance) / 100 * h.critChance;
        if (h.target == kPlayerRef) chance = perkValue(entry::EnemyCritChance, chance, h.attacker);
        h.critical = roll() < chance;
        if (h.critical) dmg += h.critDamage;
    }
    if (h.target == kPlayerRef) h.limb *= perkValue(entry::LimbDamage, 1);
    if (h.blow) {
        if (mine && w && h.melee) wear(kPlayerRef, h.weapon, dmg * g("fDamageToWeaponMeleeMult", 0.05f));
        h.damage = dmg;
        return;
    }
    const double dr = std::clamp(getAV(h.target, av::DamageResist), 0.0, g("fMaxArmorRating", 85));
    const double stopped = dmg * dr / 100;
    if (h.target == kPlayerRef && stopped > 0) {
        // La ropa que para el golpe se gasta
        std::vector<uint32_t> worn;
        for (const InvEntry& e : playerInventory().items())
            if (const ItemInfo* in = e.equipped ? items_.item(e.form) : nullptr; in && in->dr > 0 && in->health > 0)
                worn.push_back(e.form);
        for (uint32_t f : worn) wear(kPlayerRef, f, stopped * g("fDamageToArmorPercentage", 0.35f) / double(worn.size()));
    }
    if (mine && w && h.melee) wear(kPlayerRef, h.weapon, dmg * g("fDamageToWeaponMeleeMult", 0.05f));
    h.damage = std::max(0.0, dmg - stopped);
    // Armas con veneno, fuego...: sus efectos, a quien toca
    if (const uint32_t en = w ? effects_.enchantment(h.weapon) : 0; en && h.target) cast(h.target, en, h.attacker);
}

double CharacterSystem::weaponSpread(uint32_t who, uint32_t weapon, double minSpread, double spread, double def) {
    const WeaponStats* w = weaponStats(weapon);
    if (!w || !av::isSkill(int(w->skill))) return def;
    const double skill = std::clamp(getAV(who, int(w->skill)), 0.0, 100.0);
    const double k = statsDb_.gmst("fGunSpreadSkillBase", 0.5f) + statsDb_.gmst("fGunSpreadSkillMult", -0.005f) * skill;
    const double s = minSpread + spread * std::max(0.0, k);
    return who == kPlayerRef ? perkValue(entry::GunSpread, s, 0, weapon) : s;
}

void CharacterSystem::weaponFired(uint32_t who, uint32_t weapon) {
    const WeaponStats* w = who == kPlayerRef ? weaponStats(weapon) : nullptr;
    if (!w || w->melee()) return;
    const char* n = w->skill == uint32_t(av::EnergyWeapons) ? "fDamageToWeaponEnergyMult"
                    : w->anim == kAnimLauncher              ? "fDamageToWeaponLauncherMult"
                                                            : "fDamageToWeaponGunMult";
    wear(who, weapon, std::max(1, w->damage) * statsDb_.gmst(n, 0.03f));
}

void CharacterSystem::wear(uint32_t ref, uint32_t form, double amount) {
    const ItemInfo* in = items_.item(form);
    Inventory& inv = inventory(ref);
    if (!in || in->health <= 0 || !inv.count(form)) return;
    const float before = inv.condition(form), now = float(before - amount / in->health);
    inv.setCondition(form, now);
    if (before > 0 && now <= 0) {
        unequipItem(ref, form, true);
        if (ref == kPlayerRef) notice(in->name + " has broken");
    }
}

// ------------------------------------------------------------------ comercio y reparaciones

double CharacterSystem::itemWorth(uint32_t form, float condition) {
    const ItemInfo* in = items_.item(form);
    if (!in) return 0;
    double v = in->value;
    if (WorldServices* ws = query ? query->services() : nullptr)
        if (int x = ws->itemValue(form); x >= 0) v = x;
    return in->health > 0 ? v * condition : v;
}

double CharacterSystem::price(uint32_t form, float condition, bool buying) {
    if (form == kCaps) return 1;
    const double barter = std::clamp(getAV(kPlayerRef, av::Barter), 0.0, 100.0) / 100, v = itemWorth(form, condition);
    if (buying) {
        const double p = v * (statsDb_.gmst("fBarterBuyBase", 1.55f) + statsDb_.gmst("fBarterBuyMult", -0.45f) * barter);
        return std::max(1, int(perkValue(entry::BuyPrice, p) + 0.5));
    }
    const double p = v * (statsDb_.gmst("fBarterSellBase", 0.45f) + statsDb_.gmst("fBarterSellMult", 0.45f) * barter);
    return p > 1 ? std::floor(p + 0.5) : std::floor(p * 10 + 0.5) / 10;
}

uint32_t CharacterSystem::stockOf(uint32_t merchant) {
    WorldServices* ws = query ? query->services() : nullptr;
    return ws ? ws->merchantStock(merchant) : merchant;
}

int CharacterSystem::merchantCaps(uint32_t merchant) {
    const uint32_t box = stockOf(merchant);
    return inventory(box).count(kCaps) + (box != merchant ? inventory(merchant).count(kCaps) : 0);
}

// La cuenta de todo el trato se redondea al final, como en el juego: diez balas de media chapa son cinco
int CharacterSystem::dealTotal(uint32_t merchant, const Lot& buys, const Lot& sells) {
    Inventory &stock = inventory(stockOf(merchant)), &mine = playerInventory();
    double total = 0;
    for (const auto& [f, n] : buys) total += price(f, stock.condition(f), true) * n;
    for (const auto& [f, n] : sells) total -= price(f, mine.condition(f), false) * n;
    return int(std::floor(total + 1e-6));
}

bool CharacterSystem::deal(uint32_t merchant, const Lot& buys, const Lot& sells) {
    const uint32_t box = stockOf(merchant);
    if (buys.empty() && sells.empty()) return false;
    for (const auto& [f, n] : buys)
        if (const ItemInfo* in = items_.item(f); !in || !in->lootable() || f == kCaps || n <= 0 || inventory(box).count(f) < n) return false;
    for (const auto& [f, n] : sells)
        if (!items_.item(f) || f == kCaps || n <= 0 || !mayGive(f) || playerInventory().count(f) < n) return false;
    const int total = dealTotal(merchant, buys, sells);
    if (playerInventory().count(kCaps) < total) {
        notice("You don't have enough caps");
        return false;
    }
    if (merchantCaps(merchant) < -total) {
        notice("They don't have enough caps");
        return false;
    }
    WorldServices* ws = query ? query->services() : nullptr;
    if (ws && ws->dealWithFriend(merchant, buys, sells, total)) return true;  // de visita
    for (const auto& [f, n] : sells) transfer(box, f, n, false, true);
    for (const auto& [f, n] : buys) transfer(box, f, n, true, true);
    if (total > 0) {
        removeItem(kPlayerRef, kCaps, total, true);
        inventory(box).add(kCaps, total);
    } else if (total < 0) {
        const int fromBox = std::min(-total, inventory(box).count(kCaps));
        if (fromBox > 0) inventory(box).remove(kCaps, fromBox);
        if (-total > fromBox) inventory(merchant).remove(kCaps, -total - fromBox);
        addItem(kPlayerRef, kCaps, -total, true);
    }
    return true;
}

// Reparar, con el estado de 0 a 10 como lo cuenta el juego. De estos ajustes el ESM solo trae fRepairSkillMax; los
// demás valores son los que da la documentación del GECK para el programa
float CharacterSystem::repairLimit(uint32_t who) {
    const double base = statsDb_.gmst("fRepairSkillBase", 4), top = statsDb_.gmst("fRepairSkillMax", 10);
    const double skill = std::clamp(getAV(who, av::Repair), 0.0, 100.0) / 100;
    return float(std::clamp((base + (top - base) * skill) / 10, 0.0, 1.0));
}

int CharacterSystem::repairCost(uint32_t form, uint32_t who) {
    const float c = playerInventory().condition(form), top = repairLimit(who);
    const ItemInfo* in = items_.item(form);
    if (!in || in->health <= 0 || c >= top - 0.005f) return 0;
    return std::max(1, int(itemWorth(form, 1) * (top - c) * statsDb_.gmst("fItemRepairCostMult", 2) * 0.5 + 0.5));
}

bool CharacterSystem::repairBy(uint32_t form, uint32_t who) {
    const int cost = playerInventory().count(form) ? repairCost(form, who) : 0;
    if (!cost) return false;
    if (playerInventory().count(kCaps) < cost) {
        notice("You don't have enough caps");
        return false;
    }
    removeItem(kPlayerRef, kCaps, cost, true);
    if (who != kPlayerRef) inventory(who).add(kCaps, cost);
    playerInventory().setCondition(form, repairLimit(who));
    menus_.touch();
    return true;
}

std::vector<uint32_t> CharacterSystem::repairParts(uint32_t form) {
    std::vector<uint32_t> out;
    const Inventory& inv = playerInventory();
    const ItemInfo* in = items_.item(form);
    if (!in || in->health <= 0 || !inv.count(form)) return out;
    const uint32_t kind = in->type, list = in->repairList;
    if (inv.count(form) > 1) out.push_back(form);
    if (!list) return out;
    const std::vector<uint32_t> ok = items_.formList(list);
    for (const InvEntry& e : inv.items()) {
        if (e.form == form || e.equipped || std::find(ok.begin(), ok.end(), e.form) == ok.end()) continue;
        const ItemInfo* o = items_.item(e.form);
        if (o && o->type == kind && o->health > 0 && o->playable && !o->quest) out.push_back(e.form);
    }
    return out;
}

// La mejor de las dos más lo que ponen las manos y un poco de la peor, sin pasar de lo que da la habilidad
float CharacterSystem::repairResult(uint32_t form, uint32_t part) {
    const double a = playerInventory().condition(form) * 10, b = playerInventory().condition(part) * 10;
    const double lo = statsDb_.gmst("fRepairMin", 0.5), hi = statsDb_.gmst("fRepairMax", 2);
    const double skill = std::clamp(getAV(kPlayerRef, av::Repair), 0.0, 100.0) / 100;
    const double c = std::max(a, b) + lo + (hi - lo) * skill + std::min(a, b) * statsDb_.gmst("fRepairScavengeMult", 0.05);
    return float(std::min(c / 10, double(repairLimit(kPlayerRef))));
}

bool CharacterSystem::canRepair(uint32_t form) {
    const float c = playerInventory().condition(form);
    for (uint32_t part : repairParts(form))
        if (std::lround(repairResult(form, part) * 100) > std::lround(c * 100)) return true;
    return false;
}

bool CharacterSystem::repairOwn(uint32_t form, uint32_t part) {
    const std::vector<uint32_t> parts = repairParts(form);
    if (!part && !parts.empty()) part = parts.front();
    if (std::find(parts.begin(), parts.end(), part) == parts.end()) return false;
    const float c = repairResult(form, part);
    if (std::lround(c * 100) <= std::lround(playerInventory().condition(form) * 100)) return false;
    playerInventory().remove(part, 1);
    playerInventory().setCondition(form, c);
    menus_.touch();
    return true;
}

bool CharacterSystem::dropItem(uint32_t form, int count) {
    const ItemInfo* in = items_.item(form);
    WorldServices* ws = query ? query->services() : nullptr;
    const int have = playerInventory().count(form);
    if (!in || !ws || in->quest || !in->playable || !have || actor(kPlayerRef).locked.count(form) || !ws->leaveWithFriend(form)) return false;
    const int n = count > 0 ? std::min(count, have) : in->kind == ItemKind::Ammo || form == kCaps ? have : 1;
    const bool off = playerInventory().equipped(form) && have <= n;
    if (off) itemEvent(kPlayerRef, form, WorldEvents::kUnequipped);
    const float condition = playerInventory().condition(form);
    playerInventory().remove(form, n);
    if (off) outfitChanged(kPlayerRef);
    itemEvent(kPlayerRef, form, WorldEvents::kDropped);
    ws->dropItem(form, n, condition);
    menus_.touch();
    return true;
}

}  // namespace f3
