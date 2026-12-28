#include "world/player_stats.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>

#include "world/esm_text.h"
#include "world/leveled.h"

namespace f3 {
namespace {

uint32_t rd32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | (uint32_t(p[3]) << 24); }
uint16_t rd16(const uint8_t* p) { return uint16_t(p[0] | (p[1] << 8)); }
float rdf(const uint8_t* p) {
    float f;
    std::memcpy(&f, p, 4);
    return f;
}

std::string lower(std::string s) {
    for (char& c : s) c = char(std::tolower(uint8_t(c)));
    return s;
}

// Nombres del código (coinciden con los editor ID de los AVIF quitando "AV")
const char* const kNames[av::Count] = {
    "Aggression", "Confidence", "Energy", "Responsibility", "Mood",
    "Strength", "Perception", "Endurance", "Charisma", "Intelligence", "Agility", "Luck",
    "ActionPoints", "CarryWeight", "CritChance", "HealRate", "Health", "MeleeDamage", "DamageResist", "PoisonResist",
    "RadResist", "SpeedMult", "Fatigue", "Karma", "XP",
    "PerceptionCondition", "EnduranceCondition", "LeftAttackCondition", "RightAttackCondition",
    "LeftMobilityCondition", "RightMobilityCondition", "BrainCondition",
    "Barter", "BigGuns", "EnergyWeapons", "Explosives", "Lockpick", "Medicine", "MeleeWeapons", "Repair", "Science",
    "SmallGuns", "Sneak", "Speech", "Throwing", "Unarmed",
    "InventoryWeight", "Paralysis", "Invisibility", "Chameleon", "NightEye", "DetectLifeRange", "FireResist",
    "WaterBreathing", "RadiationRads", "BloodyMess", "UnarmedDamage", "Assistance", "ElectricResist", "FrostResist",
    "EnergyResist", "EmpResist",
    "Variable01", "Variable02", "Variable03", "Variable04", "Variable05", "Variable06", "Variable07", "Variable08",
    "Variable09", "Variable10",
    "IgnoreCrippledLimbs"};

// Plantilla (ACBS, bytes 22-23): qué se hereda del TPLT
constexpr uint16_t kTplTraits = 0x1, kTplStats = 0x2, kTplBaseData = 0x80;
constexpr uint32_t kAcbsFemale = 0x1, kAcbsPcLevelMult = 0x80;

}  // namespace

namespace av {

int governing(int s) {
    switch (s) {
        case Barter: case Speech: return Charisma;
        case BigGuns: case Unarmed: return Endurance;
        case EnergyWeapons: case Explosives: case Lockpick: return Perception;
        case Medicine: case Repair: case Science: return Intelligence;
        case MeleeWeapons: return Strength;
        case SmallGuns: case Sneak: case Throwing: return Agility;
        default: return -1;
    }
}

const char* codeName(int a) { return a >= 0 && a < Count ? kNames[a] : ""; }

int byName(const std::string& s0) {
    std::string s = lower(s0);
    if (s.rfind("av", 0) == 0 && s.size() > 2) {
        // "AVStrength": se prueba primero sin el prefijo
        std::string t = s.substr(2);
        for (int a = 0; a < Count; ++a)
            if (lower(kNames[a]) == t) return a;
    }
    for (int a = 0; a < Count; ++a)
        if (lower(kNames[a]) == s) return a;
    return -1;
}

}  // namespace av

// ------------------------------------------------------------------ StatsDb

bool StatsDb::load(const EsmFile& esm, std::string* error) {
    esm_ = &esm;
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    int avif = 0;
    for (const Record& r : esm.records()) {
        bool isAvif = r.type == fourcc("AVIF"), isGmst = r.type == fourcc("GMST");
        if (!isAvif && !isGmst) continue;
        if (!esm.subRecords(r, subs, scratch)) continue;
        std::string edid;
        for (const SubRecord& s : subs)
            if (s.type == fourcc("EDID")) edid = zstring(s);
        if (isGmst) {
            if (edid.size() < 2) continue;
            for (const SubRecord& s : subs) {
                if (s.type != fourcc("DATA") || s.size < 4) continue;
                if (edid[0] == 'f') gmst_[lower(edid)] = rdf(s.data);
                else if (edid[0] == 'i') gmst_[lower(edid)] = float(int32_t(rd32(s.data)));
            }
            continue;
        }
        int a = av::byName(edid);
        if (a < 0) continue;
        ++avif;
        AvText& t = text_[size_t(a)];
        for (const SubRecord& s : subs) {
            if (s.type == fourcc("FULL")) t.name = gameTextToUtf8(s.data, s.size);
            else if (s.type == fourcc("ANAM")) t.abbrev = gameTextToUtf8(s.data, s.size);
            else if (s.type == fourcc("DESC")) t.desc = gameTextToUtf8(s.data, s.size);
            else if (s.type == fourcc("ICON")) t.icon = zstring(s);
        }
    }
    if (avif == 0) {
        if (error) *error = "no hay registros AVIF";
        return false;
    }
    return true;
}

std::string StatsDb::name(int a) const {
    if (a < 0 || a >= av::Count) return "?";
    const std::string& n = text_[size_t(a)].name;
    return n.empty() || n == " " ? av::codeName(a) : n;
}

std::string StatsDb::abbrev(int a) const {
    if (a < 0 || a >= av::Count) return "?";
    const std::string& n = text_[size_t(a)].abbrev;
    return n.empty() ? name(a) : n;
}

std::string StatsDb::description(int a) const { return a >= 0 && a < av::Count ? text_[size_t(a)].desc : ""; }
std::string StatsDb::icon(int a) const { return a >= 0 && a < av::Count ? text_[size_t(a)].icon : ""; }

float StatsDb::gmst(const std::string& n, float fallback) const {
    auto it = gmst_.find(lower(n));
    return it == gmst_.end() ? fallback : it->second;
}

bool StatsDb::actorBase(uint32_t npcForm, ActorBase& out) const {
    out = {};
    if (!esm_) return false;
    const Record* r = esm_->byFormId(npcForm);
    if (!r || (r->type != fourcc("NPC_") && r->type != fourcc("CREA"))) return false;
    return baseRec(*r, out, 0);
}

bool StatsDb::baseRec(const Record& npc, ActorBase& out, int depth) const {
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (depth > 6 || !esm_->subRecords(npc, subs, scratch)) return false;
    out.valid = true;
    out.npc = npc.formId;
    out.creature = npc.type == fourcc("CREA");
    uint16_t tpl = 0;
    uint32_t tplId = 0, flags = 0;
    for (const SubRecord& s : subs) {
        if (s.type == fourcc("ACBS") && s.size >= 24) {
            flags = rd32(s.data);
            out.fatigue = rd16(s.data + 4);
            int16_t lv = int16_t(rd16(s.data + 8));
            out.pcLevelMult = (flags & kAcbsPcLevelMult) != 0;
            if (out.pcLevelMult) out.levelMult = float(lv) / 1000.0f;
            else out.level = lv < 1 ? 1 : lv;
            out.karma = rdf(s.data + 16);
            tpl = rd16(s.data + 22);
        } else if (s.type == fourcc("TPLT") && s.size >= 4) {
            tplId = rd32(s.data);
        }
    }
    // Plantilla: otro personaje, o el que le toca de una lista por nivel
    ActorBase tb;
    bool hasTpl = false;
    if (tplId && tpl)
        if (const Record* t = esm_->byFormId(pickLeveled(*esm_, tplId, npc.type))) hasTpl = baseRec(*t, tb, depth + 1);
    bool tplTraits = hasTpl && (tpl & kTplTraits), tplStats = hasTpl && (tpl & kTplStats),
         tplBase = hasTpl && (tpl & kTplBaseData), tplAi = hasTpl && (tpl & 0x10);
    if (tplAi) out.aggression = tb.aggression, out.confidence = tb.confidence;
    out.female = tplTraits ? tb.female : (flags & kAcbsFemale) != 0;
    for (const SubRecord& s : subs) {
        if (s.type == fourcc("AIDT") && s.size >= 2 && !tplAi) out.aggression = s.data[0], out.confidence = s.data[1];
        else if (s.type == fourcc("RNAM") && s.size >= 4 && !tplTraits) out.race = rd32(s.data);
        else if (s.type == fourcc("CNAM") && s.size >= 4 && !tplTraits) out.cls = rd32(s.data);
        else if (s.type == fourcc("DATA") && s.size >= 17 && out.creature) {
            if (tplStats) continue;
            // Criatura: tipo, habilidad de combate, magia, sigilo, salud (u16), daño, S.P.E.C.I.A.L.
            out.health = rd16(s.data + 4);
            for (int i = 0; i < 7; ++i) out.special[i] = s.data[10 + i];
            for (int i = 0; i < 14; ++i) out.skills[i] = s.data[1];
            out.skills[av::Sneak - av::Barter] = s.data[3];
        } else if (s.type == fourcc("DATA") && s.size >= 11 && !tplStats) {
            out.health = int32_t(rd32(s.data));
            for (int i = 0; i < 7; ++i) out.special[i] = s.data[4 + i];
        } else if (s.type == fourcc("DNAM") && s.size >= 28 && !tplStats) {
            for (int i = 0; i < 14; ++i) {
                out.skills[i] = s.data[i];
                out.skillOffsets[i] = s.data[14 + i];
            }
        }
    }
    if (tplTraits) {
        out.race = tb.race;
        out.cls = tb.cls;
    }
    if (tplStats) {
        out.health = tb.health;
        std::memcpy(out.special, tb.special, sizeof(out.special));
        std::memcpy(out.skills, tb.skills, sizeof(out.skills));
        std::memcpy(out.skillOffsets, tb.skillOffsets, sizeof(out.skillOffsets));
        out.level = tb.level;
        out.pcLevelMult = tb.pcLevelMult;
        out.levelMult = tb.levelMult;
    }
    if (tplBase) {
        out.karma = tb.karma;
        out.fatigue = tb.fatigue;
    }
    // Raza: DATA empieza con 7 pares (código de valor de actor, extra); 0xFF = ninguno
    if (const Record* race = out.race ? esm_->byFormId(out.race) : nullptr; race && race->type == fourcc("RACE")) {
        std::vector<SubRecord> rs;
        std::vector<uint8_t> rscratch;
        if (esm_->subRecords(*race, rs, rscratch))
            for (const SubRecord& s : rs)
                if (s.type == fourcc("DATA") && s.size >= 14) {
                    for (int i = 0; i < 7; ++i) {
                        int code = int8_t(s.data[i * 2]), boost = int8_t(s.data[i * 2 + 1]);
                        if (code >= 0 && code < av::Count && boost) out.raceBoosts.push_back({code, boost});
                    }
                    break;
                }
    }
    return true;
}

// ------------------------------------------------------------------ ActorStats

void ActorStats::init(const ActorBase& b, const StatsDb& db, bool isPlayer) {
    b_ = b;
    db_ = &db;
    player_ = isPlayer;
    level_ = b.pcLevelMult ? 1 : b.level;
    set_.fill(0);
    mod_.fill(0);
    damage_.fill(0);
    hasSet_.fill(false);
    skillExtra_.fill(0);
    magic_.fill(0);
    init_ = true;
}

double ActorStats::derived(int a) const {
    auto g = [&](const char* n, float f) { return db_ ? double(db_->gmst(n, f)) : double(f); };
    auto sp = [&](int s) { return base(s); };  // el S.P.E.C.I.A.L. puede venir de SetAV
    if (av::isSpecial(a)) return b_.special[a - av::Strength];
    if (av::isSkill(a)) {
        int i = a - av::Barter;
        double v;
        if (player_) {
            int gov = av::governing(a);
            std::string baseName = std::string("fAVDSkill") + av::codeName(a) + "Base";
            v = g(baseName.c_str(), 2) + (gov >= 0 ? sp(gov) * g("fAVDSkillPrimaryBonusMult", 2) : 0) +
                std::ceil(sp(av::Luck) * g("fAVDSkillLuckBonusMult", 0.5f));
            if (tags_.count(a)) v += g("fAVDTagSkillBonus", 15);
        } else {
            v = b_.skills[i];
        }
        for (const auto& [code, boost] : b_.raceBoosts)
            if (code == a) v += boost;
        return v;
    }
    switch (a) {
        case av::Health:
            if (player_)
                return b_.health + sp(av::Endurance) * g("fAVDHealthEnduranceMult", 20) +
                       g("fAVDHealthEnduranceOffset", 0) + (level_ - 1) * g("fAVDHealthLevelMult", 10);
            if (b_.creature) return b_.health;
            return b_.health + sp(av::Endurance) * g("fAVDNPCHealthEnduranceMult", 5) +
                   (level_ - 1) * g("fAVDNPCHealthLevelMult", 5);
        case av::ActionPoints:
            return g("fAVDActionPointsBase", 65) + sp(av::Agility) * g("fAVDActionPointsMult", 2);
        case av::CarryWeight:
            return g("fAVDCarryWeightsBase", 150) + sp(av::Strength) * g("fAVDCarryWeightMult", 10);
        case av::CritChance: return g("fAVDCritLuckBase", 0) + sp(av::Luck) * g("fAVDCritLuckMult", 1);
        case av::MeleeDamage:
            return g("fAVDMeleeDamageStrengthOffset", 0) + sp(av::Strength) * g("fAVDMeleeDamageStrengthMult", 0.5f);
        case av::UnarmedDamage:
            return g("fAVDUnarmedDamageBase", 0.5f) + base(av::Unarmed) * g("fAVDUnarmedDamageMult", 0.05f);
        case av::Karma: return b_.karma;
        case av::Fatigue: return b_.fatigue;
        case av::SpeedMult: return 100;
        case av::PerceptionCondition: case av::EnduranceCondition: case av::LeftAttackCondition:
        case av::RightAttackCondition: case av::LeftMobilityCondition: case av::RightMobilityCondition:
        case av::BrainCondition:
            return 100;
        case av::Aggression: return player_ ? 0 : b_.aggression;
        case av::Confidence: return player_ ? 0 : b_.confidence;
        default: return 0;
    }
}

double ActorStats::base(int a) const {
    if (!valid(a)) return 0;
    if (player_ && av::isSkill(a)) return derived(a) + skillExtra_[size_t(a - av::Barter)];
    return hasSet_[size_t(a)] ? set_[size_t(a)] : derived(a);
}

double ActorStats::permanent(int a) const { return valid(a) ? base(a) + mod_[size_t(a)] + magic_[size_t(a)] : 0; }

double ActorStats::get(int a) const {
    if (!valid(a)) return 0;
    const double v = permanent(a) - damage_[size_t(a)];
    if (av::isSpecial(a)) return std::clamp(v, 1.0, std::max(10.0, base(a)));
    if (av::isSkill(a)) return std::clamp(v, 0.0, std::max(100.0, base(a)));
    return v;
}

void ActorStats::setBase(int a, double v) {
    if (!valid(a)) return;
    if (player_ && av::isSkill(a)) {
        // Habilidad del jugador: se guarda lo que se aparta de la fórmula (puntos puestos, libros), para que siga
        // al S.P.E.C.I.A.L. y a las destacadas
        skillExtra_[size_t(a - av::Barter)] = v - derived(a);
        return;
    }
    set_[size_t(a)] = v;
    hasSet_[size_t(a)] = true;
}

void ActorStats::modify(int a, double d) {
    if (valid(a)) mod_[size_t(a)] += d;
}

void ActorStats::force(int a, double v) {
    if (!valid(a)) return;
    mod_[size_t(a)] += v - get(a);
}

void ActorStats::damage(int a, double d) {
    if (!valid(a)) return;
    if (a == av::RadiationRads) {
        setBase(a, std::clamp(base(a) + d, 0.0, 1000.0));
        return;
    }
    damage_[size_t(a)] = std::max(0.0, damage_[size_t(a)] + d);
}

void ActorStats::restore(int a, double d) {
    if (!valid(a)) return;
    if (a == av::RadiationRads) {
        damage(a, -d);
        return;
    }
    damage_[size_t(a)] = std::max(0.0, damage_[size_t(a)] - d);
}

void ActorStats::resetHealth() {
    damage_[av::Health] = 0;
    for (int a = av::PerceptionCondition; a <= av::BrainCondition; ++a) damage_[size_t(a)] = 0;
}

double ActorStats::healthFraction() const {
    double p = permanent(av::Health);
    return p > 0 ? std::max(0.0, get(av::Health) / p) : 0;
}

double ActorStats::xpForLevel(int level) const {
    // Del nivel L al L+1 hacen falta iXPLevelUpBase + iXPLevelUpMult · (L - 1)
    double b = db_ ? db_->gmst("iXPLevelUpBase", 200) : 200, m = db_ ? db_->gmst("iXPLevelUpMult", 150) : 150;
    double total = 0;
    for (int l = 1; l < level; ++l) total += b + m * (l - 1);
    return total;
}

int ActorStats::maxLevel() const { return db_ ? int(db_->gmst("iMaxCharacterLevel", 20)) : 20; }

int ActorStats::addXP(double xp) {
    setBase(av::XP, base(av::XP) + xp);
    int up = 0;
    while (level_ < maxLevel() && base(av::XP) >= xpForLevel(level_ + 1)) {
        ++level_;
        ++up;
    }
    return up;
}

}  // namespace f3
