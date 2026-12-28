// Valores de actor (S.P.E.C.I.A.L., habilidades, salud, puntos de acción, nivel...) del jugador y de los personajes.
//
// Los códigos son los de los guiones (GetAV/SetAV llevan un u16 sin etiqueta con este número). Los nombres que se
// enseñan salen de los registros AVIF del ESM (FULL) y las fórmulas de los GMST fAVD*; los valores de cada
// personaje, de su NPC_ (DATA: salud y S.P.E.C.I.A.L.; DNAM: habilidades; ACBS: nivel y karma), con su plantilla
// (TPLT) y los extras de su raza (RACE DATA).
//
// Cada valor tiene tres partes, como en el juego:
//   base      lo que pone SetAV (o lo que sale de los datos o de la fórmula, si nadie lo ha puesto);
//   modif.    lo que suman ModAV y los efectos que duran;
//   daño      lo que restan DamageAV y los golpes; RestoreAV lo devuelve (nunca por encima de base + modif.).
// y aparte, la magia: lo que suman ahora mismo las habilidades, la ropa y los efectos que duran. La calcula entera
// el personaje (character_effects.cpp) y no se guarda.
// GetAV = base + modif. + magia - daño. GetBaseAV = base. GetPermanentAV = base + modif. + magia
// La radiación (RadiationRads) va al revés: DamageAV la sube y RestoreAV la baja.
//
// Del jugador, las habilidades, la salud, los puntos de acción y la carga salen del S.P.E.C.I.A.L. con las fórmulas
// del juego (si se cambia el S.P.E.C.I.A.L. cambian también), más las habilidades destacadas (+15) y los puntos
// que se hayan puesto a mano.
#pragma once
#include <array>
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

#include "data/esm.h"

namespace f3 {

namespace av {
enum : int {
    Aggression = 0, Confidence, Energy, Responsibility, Mood,
    Strength = 5, Perception, Endurance, Charisma, Intelligence, Agility, Luck,
    ActionPoints = 12, CarryWeight, CritChance, HealRate, Health, MeleeDamage, DamageResist, PoisonResist,
    RadResist, SpeedMult, Fatigue, Karma, XP,
    PerceptionCondition = 25, EnduranceCondition, LeftAttackCondition, RightAttackCondition,
    LeftMobilityCondition, RightMobilityCondition, BrainCondition,
    Barter = 32, BigGuns, EnergyWeapons, Explosives, Lockpick, Medicine, MeleeWeapons, Repair, Science,
    SmallGuns, Sneak, Speech, Throwing, Unarmed,
    InventoryWeight = 46, Paralysis, Invisibility, Chameleon, NightEye, DetectLifeRange, FireResist,
    WaterBreathing, RadiationRads, BloodyMess, UnarmedDamage, Assistance, ElectricResist, FrostResist,
    EnergyResist, EmpResist,
    Variable01 = 62,  // ... Variable10 = 71
    IgnoreCrippledLimbs = 72,
    Count = 73
};
constexpr int kSpecialFirst = Strength, kSpecialCount = 7;
constexpr int kSkillFirst = Barter, kSkillCount = 14;  // Throwing (44) no se usa en Fallout 3
inline bool isSpecial(int a) { return a >= Strength && a <= Luck; }
inline bool isSkill(int a) { return a >= Barter && a <= Unarmed; }
inline bool usedSkill(int a) { return isSkill(a) && a != Throwing; }
// Atributo del que depende cada habilidad (o -1)
int governing(int skill);
// Nombre en el código (el editor ID del AVIF sin "AV"): "Strength", "SmallGuns"... "" si no lo hay
const char* codeName(int a);
// Código por su nombre (con o sin "AV" delante, sin distinguir mayúsculas), o -1
int byName(const std::string& s);
}  // namespace av

// Lo que el ESM dice de un personaje (NPC_, ya con su plantilla resuelta) o del jugador
struct ActorBase {
    bool valid = false;
    uint32_t npc = 0, race = 0, cls = 0;
    bool female = false;
    bool creature = false;      // CREA
    int level = 1;
    bool pcLevelMult = false;   // nivel = nivel del jugador × levelMult
    float levelMult = 1;
    int health = 0;             // DATA: salud base
    int special[7] = {5, 5, 5, 5, 5, 5, 5};
    int skills[14] = {};        // DNAM: valores (los de los NPC ya calculados por el editor)
    int skillOffsets[14] = {};
    float karma = 0;
    int fatigue = 0;
    int aggression = 0, confidence = 2;  // AIDT
    // RACE DATA: extras de habilidades (código -> cuánto)
    std::vector<std::pair<int, int>> raceBoosts;
};

// Datos comunes: nombres (AVIF), fórmulas (GMST) y lectura de los NPC_
class StatsDb {
public:
    bool load(const EsmFile& esm, std::string* error = nullptr);
    const EsmFile* esm() const { return esm_; }

    std::string name(int a) const;          // FULL del AVIF (UTF-8) o, si no tiene, su nombre del código
    std::string abbrev(int a) const;        // ANAM del AVIF, o el nombre
    std::string description(int a) const;   // DESC del AVIF (puede ir vacío)
    std::string icon(int a) const;          // ICON del AVIF (ruta de textura), puede ir vacío
    float gmst(const std::string& name, float fallback) const;

    // NPC_ o CREA con su plantilla (TPLT) resuelta. false si no es ninguno de los dos.
    bool actorBase(uint32_t npcForm, ActorBase& out) const;

private:
    struct AvText { std::string name, abbrev, desc, icon; };
    const EsmFile* esm_ = nullptr;
    std::array<AvText, av::Count> text_{};
    std::unordered_map<std::string, float> gmst_;  // en minúsculas
    bool baseRec(const Record& npc, ActorBase& out, int depth) const;
};

// Valores de actor de un personaje (o del jugador)
class ActorStats {
public:
    void init(const ActorBase& b, const StatsDb& db, bool isPlayer);
    bool initialized() const { return init_; }
    bool isPlayer() const { return player_; }

    double get(int a) const;            // GetAV
    double base(int a) const;           // GetBaseAV
    double scripted(int a) const { return a >= 0 && a < av::Count ? mod_[size_t(a)] : 0; }  // lo que suman ModAV y ForceAV
    double permanent(int a) const;      // GetPermanentAV
    double damageOf(int a) const { return valid(a) ? damage_[size_t(a)] : 0; }
    void setBase(int a, double v);      // SetAV
    void modify(int a, double d);       // ModAV
    void force(int a, double v);        // ForceAV: queda en v (cambiando el modificador)
    void damage(int a, double d);       // DamageAV (d > 0 resta)
    void restore(int a, double d);      // RestoreAV
    void setMagic(const std::array<double, av::Count>& m) { magic_ = m; }
    double magicOf(int a) const { return valid(a) ? magic_[size_t(a)] : 0; }
    void resetHealth();                 // ResetHealth: sin daño en la salud ni en las partes del cuerpo
    double healthFraction() const;      // GetHealthPercentage (0-1)

    int level() const { return level_; }
    void setLevel(int l) { level_ = l < 1 ? 1 : l; }

    // Jugador: habilidades destacadas (+fAVDTagSkillBonus cada una)
    const std::set<int>& tags() const { return tags_; }
    void setTags(const std::set<int>& t) { tags_ = t; }
    bool tagged(int skill) const { return tags_.count(skill) != 0; }

    // Jugador: experiencia. Devuelve cuántos niveles se suben.
    int addXP(double xp);
    int maxLevel() const;
    double xpForLevel(int level) const;  // experiencia total para llegar a ese nivel

    template <class A>
    void persist(A& a);  // src/world/savegame.cpp

private:
    static bool valid(int a) { return a >= 0 && a < av::Count; }
    double derived(int a) const;  // lo que sale de los datos o de la fórmula, sin SetAV
    bool init_ = false, player_ = false;
    const StatsDb* db_ = nullptr;
    ActorBase b_;
    int level_ = 1;
    std::array<double, av::Count> set_{}, mod_{}, damage_{}, magic_{};
    std::array<bool, av::Count> hasSet_{};
    std::array<double, av::kSkillCount> skillExtra_{};  // jugador: habilidad - fórmula
    std::set<int> tags_;
};

}  // namespace f3
