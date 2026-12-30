// Delitos y sigilo del jugador: robar (lo que tiene dueño, suelto o en un contenedor), robar del bolsillo, allanar,
// testigos que le ven (con su Sigilo si va agachado), recompensa y facciones que se enfadan, karma, y las ventajas
// que dan a elegir al activar (Mister Sandman, Caníbal). Lo que pregunta al mundo va por CrimeWorld
// (character_crime.h; GameWorld lo da en world_crime.cpp).
//
// Los valores salen de los GMST del ESM cuando los hay (fKarmaModStealing, fPickPocket*, fSneakMaxDistance,
// fSneakSkillMult, fKarmaModKillingEvilActor). Lo demás es nuestro: los tres avisos, la recompensa que enfada a la
// facción (500) y el karma por matar a alguien bueno o neutral. Cuándo una celda es allanamiento: world_doors.cpp.
#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_map>

#include "world/character.h"
#include "world/esm_text.h"
#include "world/savegame.h"

namespace f3 {
namespace {

uint32_t rd32c(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | (uint32_t(p[3]) << 24); }
float rdf(const uint8_t* p) {
    uint32_t u = rd32c(p);
    float f;
    std::memcpy(&f, &u, 4);
    return f;
}

constexpr uint32_t kP = CharacterSystem::kPlayerRef;
constexpr double kForgiveDays = 3;
// Cuándo fue lo último (horas de juego), junto a su recompensa en CrimeState::gold: así la partida sigue valiendo en versiones anteriores
constexpr uint32_t kWhen = 0x80000000u;
constexpr int kEntryActivate = 0x1B;  // punto de entrada de las ventajas: activar (añade una opción)

// Opción de activar de una ventaja (PRKE de punto de entrada Activate): condiciones por pestaña (0 el jugador,
// 1 lo que se activa), la etiqueta (EPF2), si va sin preguntar (EPF3 0x1) y su guion incrustado
struct ActivateEntry {
    std::vector<Condition> owner, target;
    std::string label;
    bool immediate = false;
    std::shared_ptr<ScriptCode> script;
};

const std::vector<ActivateEntry>& activateEntries(const EsmFile& esm, uint32_t perk) {
    static std::unordered_map<uint32_t, std::vector<ActivateEntry>> cache;
    auto it = cache.find(perk);
    if (it != cache.end()) return it->second;
    std::vector<ActivateEntry>& out = cache[perk];
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    const Record* r = esm.byFormId(perk);
    if (!r || r->type != fourcc("PERK") || !esm.subRecords(*r, subs, scratch)) return out;
    bool inEntry = false, activate = false;
    int tab = 0;
    ActivateEntry cur;
    for (size_t i = 0; i < subs.size(); ++i) {
        const SubRecord& s = subs[i];
        if (s.type == fourcc("PRKE") && s.size >= 1) {
            inEntry = true;
            activate = false;
            tab = 0;
            cur = ActivateEntry{};
            activate = s.data[0] == 2;  // de momento solo "puede ser"; DATA dice el punto
        } else if (!inEntry) {
            continue;
        } else if (s.type == fourcc("DATA") && s.size >= 2) {
            activate = activate && s.data[0] == kEntryActivate;
        } else if (s.type == fourcc("PRKC") && s.size >= 1) {
            tab = int(int8_t(s.data[0]));
        } else if (s.type == fourcc("CTDA")) {
            Condition c;
            if (readCondition(s, c)) (tab == 0 ? cur.owner : cur.target).push_back(c);
        } else if (s.type == fourcc("EPF2")) {
            cur.label = gameTextToUtf8(s.data, s.size);
        } else if (s.type == fourcc("EPF3") && s.size >= 1) {
            cur.immediate = (s.data[0] & 0x1) != 0;
        } else if (s.type == fourcc("SCHR")) {
            auto sc = std::make_shared<ScriptCode>();
            i = readScriptSubs(subs, i, *sc) - 1;
            cur.script = sc;
        } else if (s.type == fourcc("PRKF")) {
            if (activate && cur.script) out.push_back(cur);
            inEntry = false;
        }
    }
    return out;
}

}  // namespace

template <class A>
void CharacterSystem::CrimeState::persist(A& a) {
    io(a, minor, major, gold, angry, ignore, noPickpocket, eaten, murdered, cellOwner, cellPublic);
}
template void CharacterSystem::CrimeState::persist(SaveWriter&);
template void CharacterSystem::CrimeState::persist(SaveReader&);

// El mundo: el de la WorldQuery que nos ha dado, si sabe de delitos. Se vuelve a mirar si cambia de mundo.
CrimeWorld* CharacterSystem::crimeWorld() {
    if (crimeQuery_ != query) {
        crimeQuery_ = query;
        crimeWorld_ = dynamic_cast<CrimeWorld*>(query);
        if (crimeWorld_) crimeWorld_->crimeListener = this;
    }
    return crimeWorld_;
}

bool CharacterSystem::isMine(uint32_t owner) {
    if (!owner || owner == kPlayerBase || owner == kPlayerRef) return true;
    const Record* r = esm_.byFormId(owner);
    return r && r->type == fourcc("FACT") && query && query->factionRank(kPlayerRef, owner) >= 0;
}

uint32_t CharacterSystem::crimeOwnerOf(uint32_t ref) {
    CrimeWorld* cw = crimeWorld();
    if (!cw || !query) return 0;
    if (query->isActor(ref)) return 0;  // lo que lleva un muerto no es de la casa
    uint32_t o = cw->refOwner(ref);
    if (!o) {
        const uint32_t cell = query->refCell(ref);
        auto it = crime_.cellOwner.find(cell);
        o = it != crime_.cellOwner.end() ? it->second : cw->cellOwnerData(cell);
    }
    return isMine(o) ? 0 : o;
}

std::vector<uint32_t> CharacterSystem::factionsOf(uint32_t npcBase) {
    static std::unordered_map<uint32_t, std::vector<uint32_t>> cache;
    auto it = cache.find(npcBase);
    if (it != cache.end()) return it->second;
    std::vector<uint32_t>& out = cache[npcBase];
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (const Record* r = esm_.byFormId(npcBase); r && esm_.subRecords(*r, subs, scratch))
        for (const SubRecord& s : subs)
            if (s.type == fourcc("SNAM") && s.size >= 4) out.push_back(rd32c(s.data));
    return out;
}

// FACT DATA: el segundo byte 0x1 es "lleva la cuenta de los delitos"
bool CharacterSystem::tracksCrime(uint32_t faction) {
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (const Record* r = esm_.byFormId(faction); r && r->type == fourcc("FACT") && esm_.subRecords(*r, subs, scratch))
        for (const SubRecord& s : subs)
            if (s.type == fourcc("DATA") && s.size >= 2) return (s.data[1] & 0x1) != 0;
    return false;
}

bool CharacterSystem::onOwnerSide(uint32_t witness, uint32_t owner) {
    if (!owner || !query) return false;
    if (baseOf(witness) == owner || witness == owner) return true;
    const Record* r = esm_.byFormId(owner);
    if (r && r->type == fourcc("FACT")) return query->factionRank(witness, owner) >= 0;
    for (uint32_t f : factionsOf(owner))
        if (query->factionRank(witness, f) >= 0) return true;
    return false;
}

bool CharacterSystem::detectedBy(uint32_t a) {
    if (!query) return false;
    float pa[3], pp[3];
    if (!query->refPos(a, pa) || !query->refPos(kPlayerRef, pp)) return false;
    const double d = std::sqrt(double(pa[0] - pp[0]) * (pa[0] - pp[0]) + double(pa[1] - pp[1]) * (pa[1] - pp[1]) +
                               double(pa[2] - pp[2]) * (pa[2] - pp[2]));
    const double maxD = statsDb_.gmst("fSneakMaxDistance", 2500);
    if (d > maxD) return false;
    // El combate lleva la detección de verdad (vista, oído, luz, sigilo: detection.cpp): un testigo es quien ve
    if (int lv = query->detectionLevel(a, kPlayerRef); lv >= 0) return lv == 3;
    if (!query->playerSneaking()) return true;
    const double per = getAV(a, av::Perception), sneak = getAV(kPlayerRef, av::Sneak);
    double chance = (1 - d / maxD) * (60 + 4 * per) - sneak * statsDb_.gmst("fSneakSkillMult", 0.5f) + (noise_ > 0 ? 30 : 0);
    chance = std::clamp(chance, 0.0, 95.0);
    return roll() * 100 < chance;
}

std::vector<uint32_t> CharacterSystem::witnesses() {
    std::vector<uint32_t> out;
    CrimeWorld* cw = crimeWorld();
    if (!cw) return out;
    for (uint32_t o : cw->onlookers())
        if (!crime_.ignore.count(o) && detectedBy(o)) out.push_back(o);
    return out;
}

void CharacterSystem::commitCrime(Crime c, uint32_t owner, uint32_t victim, int value, uint32_t seenBy) {
    static const char* const kName[] = {"robo", "robo del bolsillo", "allanamiento", "asesinato", "canibalismo", "agresión"};
    if (c == Crime::Steal || c == Crime::Pickpocket) rewardKarma(int(statsDb_.gmst("fKarmaModStealing", -5)));
    std::vector<uint32_t> ws = witnesses();
    if (seenBy && std::find(ws.begin(), ws.end(), seenBy) == ws.end()) ws.push_back(seenBy);
    if (ws.empty()) {
        trace(std::string(kName[int(c)]) + " sin testigos");
        return;
    }
    const bool major = c == Crime::Murder || c == Crime::Cannibal;
    ++(major ? crime_.major : crime_.minor);
    CrimeWorld* cw = crimeWorld();
    int attackers = 0;
    for (uint32_t w : ws)
        if (c == Crime::Cannibal || w == victim || onOwnerSide(w, owner)) {
            if (cw) cw->attackPlayer(w);
            attackedMe_.insert(w);
            ++attackers;
        }
    // Recompensa en las facciones que llevan la cuenta (las del dueño)
    std::vector<uint32_t> facts;
    if (const Record* r = esm_.byFormId(owner); r && r->type == fourcc("FACT")) facts.push_back(owner);
    else facts = factionsOf(owner);
    for (uint32_t f : facts) {
        if (!tracksCrime(f)) continue;
        int& g = crime_.gold[f];
        g += std::max(value, major ? 1000 : 10);
        if (major || g >= 500) crime_.angry.insert(f);
        if (cw) crime_.gold[f | kWhen] = int(cw->daysNow() * 24);
    }
    static const char* const kShown[] = {"stealing", "pickpocketing", "trespassing", "murder", "cannibalism", "assault"};
    notice("You were caught: " + std::string(kShown[int(c)]));
    trace(std::string(kName[int(c)]) + ": " + std::to_string(ws.size()) + " testigos, " + std::to_string(attackers) +
          " atacan");
}

// ---------------------------------------------------------------- robar

void CharacterSystem::takingItem(uint32_t ref) {
    const uint32_t owner = crimeOwnerOf(ref);
    if (!owner) return;
    const uint32_t base = baseOf(ref);
    const ItemInfo* in = items_.item(base);
    commitCrime(Crime::Steal, owner, 0, in ? int(in->value) : 1);
}

// En la partida de un amigo nadie mira, pero robar sigue siendo robar
void CharacterSystem::tookFromFriend(uint32_t ref) {
    if (crimeOwnerOf(ref)) rewardKarma(int(statsDb_.gmst("fKarmaModStealing", -5)));
}

int CharacterSystem::pickpocketChance(uint32_t actor, uint32_t form, int n) {
    const ItemInfo* in = items_.item(form);
    const double value = (in ? in->value : 1) * std::max(1, n);
    double c = statsDb_.gmst("fPickPocketActorSkillBase", 40) +
               statsDb_.gmst("fPickPocketActorSkillMult", 0.6f) * getAV(kPlayerRef, av::Sneak) +
               statsDb_.gmst("fPickPocketTargetSkillMult", -0.6f) * getAV(actor, av::Sneak) +
               statsDb_.gmst("fPickPocketAmountMult", -0.5f) * std::sqrt(value) * 2;
    return int(std::clamp(c, 5.0, double(statsDb_.gmst("fPickPocketMaxChance", 85))));
}

bool CharacterSystem::pickpocket(uint32_t actor) {
    if (crime_.noPickpocket.count(actor)) {
        tell(formName(baseOf(actor)) + " has already caught you.");  // sNoPickPocketAgain
        return false;  // hablará con él
    }
    pickpocketing_.insert(actor);
    return true;
}

// ---------------------------------------------------------------- matar

void CharacterSystem::actorKilled(uint32_t ref, uint32_t killer) {
    dropDeathItems(ref);
    if (killer != kPlayerRef || !query || crime_.murdered.count(ref)) return;
    crime_.murdered.insert(ref);
    giveDeathItems(ref);
    const uint32_t base = baseOf(ref);
    // Karma del muerto (ACBS +16) y si iba contra el jugador
    double karma = 0;
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (const Record* r = esm_.byFormId(base); r && r->type == fourcc("NPC_") && esm_.subRecords(*r, subs, scratch))
        for (const SubRecord& s : subs)
            if (s.type == fourcc("ACBS") && s.size >= 20) karma = rdf(s.data + 16);
    CrimeWorld* cw = crimeWorld();
    const bool enemy = query->reaction(ref, kPlayerRef) == 1 || query->hostile(ref, kPlayerRef) ||
                       attackedMe_.count(ref) || (cw && cw->fightingPlayer(ref));
    const Record* r = esm_.byFormId(base);
    if (!r || r->type != fourcc("NPC_")) return;  // las criaturas no cuentan
    if (karma < 0) {
        rewardKarma(int(statsDb_.gmst("fKarmaModKillingEvilActor", 100)));
        return;
    }
    if (enemy) return;
    rewardKarma(karma > 0 ? -100 : -25);
    commitCrime(Crime::Murder, base, ref, 0);
}

// Pegar a alguien que no iba contra el jugador: delito menor (la víctima lo ve siempre y se defiende)
void CharacterSystem::actorAssaulted(uint32_t ref) {
    if (!query || dead_ || assaulted_.count(ref) || crime_.murdered.count(ref)) return;
    const uint32_t base = baseOf(ref);
    const Record* r = esm_.byFormId(base);
    if (!r || r->type != fourcc("NPC_")) return;  // las criaturas no cuentan
    CrimeWorld* cw = crimeWorld();
    const bool enemy = query->reaction(ref, kPlayerRef) == 1 || query->hostile(ref, kPlayerRef) ||
                       attackedMe_.count(ref) || (cw && cw->fightingPlayer(ref));
    if (enemy) return;
    assaulted_.insert(ref);
    commitCrime(Crime::Assault, base, ref, 40, ref);
}

// ---------------------------------------------------------------- activar con ventajas

bool CharacterSystem::activateChoice(uint32_t ref) {
    CrimeWorld* cw = crimeWorld();
    if (!cw || !query || dead_) return false;
    choices_.clear();
    for (const auto& [perk, rank] : perks_) {
        (void)rank;
        for (const ActivateEntry& e : activateEntries(esm_, perk)) {
            if (!query->conditions(e.owner, kPlayerRef, ref) || !query->conditions(e.target, ref, kPlayerRef)) continue;
            if (e.immediate) {
                cw->runPerkScript(*e.script, ref);
                return true;
            }
            choices_.push_back({e.label, e.script});
        }
    }
    if (choices_.empty()) return false;
    const bool actor = query->isActor(ref);
    choices_.push_back({actor ? (getAV(ref, av::Health) <= 0 ? "SEARCH" : "TALK") : "ACTIVATE", nullptr});
    choiceTarget_ = ref;
    return openOwnMenu(&CharacterMenus::openChoice);
}

std::vector<std::string> CharacterSystem::activationChoices() const {
    std::vector<std::string> out;
    for (const PerkChoice& c : choices_) out.push_back(c.label);
    return out;
}

void CharacterSystem::chooseActivation(int index) {
    const uint32_t target = choiceTarget_;
    std::shared_ptr<ScriptCode> sc = size_t(index) < choices_.size() ? choices_[size_t(index)].script : nullptr;
    closeMenu();
    CrimeWorld* cw = crimeWorld();
    if (!cw || !target) return;
    if (sc) cw->runPerkScript(*sc, target);
    else cw->activateDefault(target);
}

// ---------------------------------------------------------------- funciones de guion

double CharacterSystem::crimeCall(const std::string& fn, uint32_t self, uint32_t form0, uint32_t form1, double num0,
                                  double num1) {
    const bool player = self == kPlayerRef || self == 0;
    if (fn == "GetMinorCrimeCount") return player ? crime_.minor : 0;
    if (fn == "GetMajorCrimeCount") return player ? crime_.major : 0;
    if (fn == "IsTrespassing") return player && trespassing_;
    if (fn == "GetTrespassWarningLevel") return player ? warning_ : 0;
    if (fn == "IgnoreCrime") {
        if (num0 != 0) crime_.ignore.insert(self);
        else crime_.ignore.erase(self);
        return 0;
    }
    if (fn == "GetIgnoreCrime") return crime_.ignore.count(self);
    if (fn == "SetCellOwnership") {
        crime_.cellOwner[form0] = form1;
        return 0;
    }
    if (fn == "SetCellPublicFlag") {
        crime_.cellPublic[form0] = num1 != 0;
        return 0;
    }
    if (fn == "CreateDetectionEvent") {
        noise_ = 3;
        return 0;
    }
    if (fn == "ClearFactionPlayerEnemyFlag") {
        crime_.angry.erase(form0);
        crime_.gold.erase(form0), crime_.gold.erase(form0 | kWhen);
        return 0;
    }
    if (fn == "ClearActorsFactionsPlayerEnemyFlag") {
        for (uint32_t f : factionsOf(baseOf(self))) crime_.angry.erase(f), crime_.gold.erase(f), crime_.gold.erase(f | kWhen);
        return 0;
    }
    if (fn == "StartMisterSandman") {  // en el dormido: lo mata el jugador sin ruido
        sandman_ = 2;
        if (CrimeWorld* cw = crimeWorld()) cw->killActor(self, kPlayerRef);
        return 0;
    }
    if (fn == "StartCannibal") {  // en el cadáver
        cannibal_ = 2;
        crime_.eaten.insert(self);
        commitCrime(Crime::Cannibal, 0, self, 0);
        return 0;
    }
    if (fn == "GetSandman") return sandman_ > 0;
    if (fn == "GetCannibal") return cannibal_ > 0;
    if (fn == "HasBeenEaten") return crime_.eaten.count(self);
    (void)num1;
    return 0;
}

// ---------------------------------------------------------------- olvidar

void CharacterSystem::forgiveCrimes() {
    CrimeWorld* cw = crimeWorld();
    if (!cw || !query || crime_.gold.empty()) return;
    const int now = int(cw->daysNow() * 24);
    std::vector<uint32_t> over;
    for (const auto& [f, g] : crime_.gold) {
        (void)g;
        if (f & kWhen) continue;
        auto when = crime_.gold.find(f | kWhen);
        bool again = when == crime_.gold.end() || when->second > now;  // de una partida anterior: desde ahora
        if (!again && crime_.angry.count(f))
            for (uint32_t a : query->actorsInPlayerCell()) again = again || (query->factionRank(a, f) >= 0 && cw->fightingPlayer(a));
        if (again) crime_.gold[f | kWhen] = now;  // añadir a un map no estropea el recorrido
        else if (now - when->second >= kForgiveDays * 24) over.push_back(f);
    }
    for (uint32_t f : over) {
        trace("olvidan los delitos: " + formName(f) + (crime_.angry.count(f) ? " (ya no atacan)" : ""));
        crime_.angry.erase(f), crime_.gold.erase(f), crime_.gold.erase(f | kWhen);
    }
}

// ---------------------------------------------------------------- allanamiento

void CharacterSystem::tickCrime(float dt) {
    noise_ = std::max(0.0f, noise_ - dt);
    sandman_ = std::max(0.0f, sandman_ - dt);
    cannibal_ = std::max(0.0f, cannibal_ - dt);
    if ((crimeTimer_ += dt) < 1) return;
    crimeTimer_ = 0;
    CrimeWorld* cw = crimeWorld();
    if (!cw || !query || dead_) return;
    forgiveCrimes();
    const uint32_t cell = query->playerCell();
    if (cell != lastCell_) {
        lastCell_ = cell;
        warning_ = seenSecs_ = 0;
        trespassing_ = false;
    }
    auto ow = crime_.cellOwner.find(cell);
    const uint32_t owner = ow != crime_.cellOwner.end() ? ow->second : cw->cellOwnerData(cell);
    auto pu = crime_.cellPublic.find(cell);
    const bool pub = pu != crime_.cellPublic.end() ? pu->second : cw->cellPublicData(cell);
    // Con dueño y sin ser pública, solo se puede estar si sus puertas con llave las ha abierto quien puede (los
    // tenderos, con sus paquetes a su hora): no hay un horario fijo
    const bool restricted = owner && !isMine(owner) && !pub && cw->cellShut(cell);
    if (!restricted) {
        trespassing_ = false;
        warning_ = seenSecs_ = 0;
        return;
    }
    uint32_t seer = 0;
    for (uint32_t w : witnesses())
        if (onOwnerSide(w, owner)) seer = w;
    if (!seer) return;
    trespassing_ = true;
    const int level = std::min(3, 1 + ++seenSecs_ / 5);
    if (level <= warning_) return;
    warning_ = level;
    if (level == 1) notice("You are trespassing");
    else if (level == 2) notice("Leave now");
    else commitCrime(Crime::Trespass, owner, 0, 0, seer);
}

}  // namespace f3
