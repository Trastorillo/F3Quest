// Personajes de la partida (hilo personaje): valores de actor (S.P.E.C.I.A.L., habilidades, salud...), inventario de
// cada personaje y contenedor, habilidades destacadas, notas, experiencia, y los menús del personaje (libro
// S.P.E.C.I.A.L., habilidades destacadas, nombre, Pip-Boy y contenedores).
//
// Implementa los enchufes de world/hooks.h: ActorHooks (valores e inventario) y MenuHooks (menús). Se enchufa con
//   GameHooks h; h.actors = &character; h.character = &character; world.setHooks(h);
// Lo que las gafas tienen que hacer con él está en android/pipboy.h.
#pragma once
#include <cstdint>
#include <functional>
#include <map>
#include <random>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

#include "data/esm.h"
#include "world/char_menus.h"
#include "world/effects.h"
#include "world/hooks.h"
#include "world/inventory.h"
#include "world/player_stats.h"
#include "world/quest.h"
#include "world/weapon.h"

namespace f3 {

class CharacterSystem : public ActorHooks, public MenuHooks {
public:
    static constexpr uint32_t kPlayerRef = 0x14, kPlayerBase = 0x7;

    explicit CharacterSystem(const EsmFile& esm);
    bool load(std::string* error = nullptr);

    // ---- ActorHooks
    double getAV(uint32_t ref, int a) override;
    double getBaseAV(uint32_t ref, int a) override;
    void setAV(uint32_t ref, int a, double v) override;
    void forceAV(uint32_t ref, int a, double v) override;
    void modAV(uint32_t ref, int a, double d) override;
    void restoreAV(uint32_t ref, int a, double d) override;
    void damageAV(uint32_t ref, int a, double d) override;
    int level(uint32_t ref) override;
    void setSPECIALPoints(int points) override;
    void setTagSkills(int count) override;
    void setPlayerTagSkill(int a) override;
    bool isTagSkill(int a) override;
    double miscStat(int index) override;
    void modMiscStat(int index, double delta) override;
    void rewardXP(int xp) override;
    void rewardKarma(int karma) override;
    void addItem(uint32_t ref, uint32_t item, int count, bool silent) override;
    void removeItem(uint32_t ref, uint32_t item, int count, bool silent) override;
    void removeAllItems(uint32_t ref, uint32_t dest) override;
    int itemCount(uint32_t ref, uint32_t item) override;  // item puede ser una lista FLST
    void equipItem(uint32_t ref, uint32_t item, bool noUnequip, bool silent) override;
    void unequipItem(uint32_t ref, uint32_t item, bool silent) override;
    bool isEquipped(uint32_t ref, uint32_t item) override;
    std::vector<uint32_t> equipped(uint32_t ref) override;
    std::vector<uint32_t> itemsOf(uint32_t ref) override;
    void addNote(uint32_t note) override;
    void removeNote(uint32_t note) override;
    void playNote(uint32_t note);  // Pip-Boy: si es de voz, suena
    bool notePlayable(uint32_t note);
    void resetInventory(uint32_t ref) override;
    void forget(uint32_t ref) override;
    // Efectos, ventajas, niveles y combate (src/world/character_effects.cpp)
    bool hasPerk(uint32_t ref, uint32_t perk) override;
    void addPerk(uint32_t perk) override;
    void removePerk(uint32_t perk) override;
    void addSpell(uint32_t ref, uint32_t spell) override;
    void removeSpell(uint32_t ref, uint32_t spell) override;
    bool hasSpell(uint32_t ref, uint32_t spell) override;
    void castOnSelf(uint32_t ref, uint32_t spell) override { cast(ref, spell); }
    void dispel(uint32_t ref, uint32_t spell) override;
    bool hasMagicEffect(uint32_t ref, uint32_t mgef) override;
    void timePassed(double hours, bool sleeping) override;
    bool levelUpPending() override { return pendingLevels_ > 0; }
    double xpForNextLevel() override { return player().xpForLevel(player().level() + 1); }
    void radiate(uint32_t ref, double rads) override;
    float itemCondition(uint32_t ref, uint32_t item) override { return inventory(ref).condition(item); }
    void setItemCondition(uint32_t ref, uint32_t item, float c) override { inventory(ref).setCondition(item, c); }
    void hit(HitInfo& h) override;
    double weaponSpread(uint32_t who, uint32_t weapon, double minSpread, double spread, double def) override;
    void weaponFired(uint32_t who, uint32_t weapon) override;

    double getPermanentAV(uint32_t ref, int a) override { return stats(ref).permanent(a); }
    void resetHealth(uint32_t ref) override { stats(ref).resetHealth(); }
    double gameSetting(const std::string& name, double fallback) override { return statsDb_.gmst(name, float(fallback)); }
    bool hasNote(uint32_t note) override;
    void save(SaveWriter& w) override;  // src/world/savegame.cpp
    bool load(SaveReader& r) override;

    // ---- MenuHooks: kSpecialBook (arg: puntos en total; 0 = los de SetSPECIALPoints o 40), kTagSkills (arg:
    // cuántas; 0 = las de SetTagSkills o 3), kPipboy. kName: false (sigue el cartel del mundo).
    bool open(GameMenu menu, int arg, std::function<void()> done) override;

    // ---- Más enganches del mundo
    // El jugador activa una referencia cuyo base es un objeto (se recoge: quien llama la desactiva) o un contenedor
    // (se abre su menú; mientras, pausesGame()).
    enum class Activation { None, PickedUp, Container };
    Activation activate(uint32_t ref, uint32_t base = 0);
    static bool isActivatable(uint32_t baseRecordType);
    void tick(float dt);
    // Hay un menú del personaje abierto (libro, habilidades, contenedor o Pip-Boy): el mundo va en MenuMode
    bool pausesGame() const { return menus_.open(); }
    void attachQuests(const QuestDb* db, const std::set<std::pair<uint32_t, uint32_t>>* shown,
                      const std::set<std::pair<uint32_t, uint32_t>>* done);
    // Funciones de guion que no pasan por los enchufes pero el personaje necesita ver (SexChange, SetPCToddler,
    // SetPCYoung): el mundo puede llamarlo con el nombre y el argumento; si no, se ponen a mano.
    void setPlayerFemale(bool f) { if (female_ != f) { female_ = f; bodyDirty_ = true; } }
    void setPlayerToddler(bool t) { toddler_ = t; }
    void setPlayerYoung(bool y) { if (young_ != y) { young_ = y; bodyDirty_ = true; } }

    // ---- Partidas guardadas en el Pip-Boy (DATOS, PARTIDA): lo pone la vista. Al elegir una línea se cierra el
    // Pip-Boy y se llama a la función; la vista lo hace en cuanto el mundo deja (GameWorld::canSave).
    struct SaveMenu {
        std::function<std::vector<std::pair<std::string, std::string>>()> list;  // (nombre, texto), la última primero
        std::function<void(const std::string& name)> save;                       // "": una nueva
        std::function<void(const std::string& name)> load;
    } saves;

    // ---- Muerte y pausa (src/world/character.cpp)
    // La vista abre aquí un menú propio parando el mundo (GameWorld::holdMenu): open recibe a quién avisar al
    // cerrarlo y devuelve si se ha abierto. Sin ella, o si el mundo no puede, el menú se abre sin parar nada.
    std::function<bool(const std::function<bool(std::function<void()>)>& open)> holdWorld;
    void playerDied();             // el combate dice que ha muerto: fundido y, al rato, el menú para cargar
    bool playerDead() const { return dead_; }
    float deathFade() const;       // 0-1: cuánto tapa el fundido de la muerte (la vista lo pinta)
    bool openPauseMenu();          // seguir, guardar o cargar
    void loadingAfterDeath() { deathLeft_ = 3; }  // si al rato no ha cargado, vuelve el menú
    void revive();                 // sin partidas: sigue con toda la salud

    // ---- Menús
    CharacterMenus& menus() { return menus_; }
    const CharacterMenus& menus() const { return menus_; }
    bool pipBoyAvailable();      // lo lleva puesto y no es un bebé
    void closeMenu();            // cierra el menú abierto (avisa al mundo si lo abrió él)

    // ---- Para la vista
    void tell(const std::string& s) { notice(s); }
    double random() { return roll(); }
    std::vector<std::string> takeNotices();  // "Pip-Boy 3000 añadido"... se vacía al leerlo
    bool takeBodyDirty();                    // la ropa del jugador ha cambiado: montar otra vez el cuerpo
    std::vector<uint32_t> playerOutfit();    // ARMO puestas, en orden (para buildPlayerBody)
    uint32_t playerWeapon();
    bool playerFemale() const { return female_; }
    bool playerToddler() const { return toddler_; }
    bool playerYoung() const { return young_; }

    // ---- Ventajas y niveles
    EffectDb& effects() { return effects_; }
    double perkValue(int point, double v, uint32_t target = 0, uint32_t weapon = 0);  // lo que cambian las del jugador
    int perkRank(uint32_t perk) const { auto i = perks_.find(perk); return i == perks_.end() ? 0 : i->second; }
    const std::map<uint32_t, int>& perkRanks() const { return perks_; }
    bool perkAllowed(uint32_t perk);       // la puede coger ahora
    std::vector<uint32_t> perkChoices();
    int pendingLevels() const { return pendingLevels_; }
    int skillPoints();                     // los que da subir de nivel
    void levelUp(const std::map<int, int>& points, uint32_t perk);  // reparte uno de los niveles pendientes
    void autoLevelUp();                    // sin menú (f3info): a las destacadas y la primera ventaja
    std::vector<std::pair<std::string, std::string>> effectList();  // lo que le afecta ahora (para el Pip-Boy)
    void cast(uint32_t ref, uint32_t source, uint32_t caster = 0);

    // ---- Comercio, reparar y soltar
    static constexpr uint32_t kCaps = 0xF, kLockpick = 0xA;
    double itemWorth(uint32_t form, float condition);
    int price(uint32_t form, float condition, bool buying);
    bool trade(uint32_t merchant, uint32_t form, bool buying);  // una unidad
    int merchantCaps(uint32_t merchant);
    uint32_t stockOf(uint32_t merchant);   // de dónde sale lo que vende
    float repairLimit(uint32_t who);       // hasta qué estado sabe reparar (0-1)
    int repairCost(uint32_t form, uint32_t who);
    bool repairBy(uint32_t form, uint32_t who);   // pagando
    bool canRepair(uint32_t form);         // con otro igual
    bool repairOwn(uint32_t form);
    bool dropItem(uint32_t form);

    // ---- API
    ActorStats& stats(uint32_t ref, uint32_t base = 0);
    Inventory& inventory(uint32_t ref, uint32_t base = 0);
    ActorStats& player() { return stats(kPlayerRef); }
    Inventory& playerInventory() { return inventory(kPlayerRef); }
    void setSpecial(const int values[7]);
    void setTags(const std::set<int>& skills);
    bool useItem(uint32_t form);  // del jugador: ponerse/quitarse, tomar, leer
    int transfer(uint32_t container, uint32_t form, int n, bool toPlayer);  // n < 0: todos
    const std::vector<uint32_t>& noteList() const { return noteList_; }
    int specialPoints() const { return specialPoints_; }
    int tagCount() const { return tagCount_; }

    StatsDb& statsDb() { return statsDb_; }
    ItemDb& items() { return items_; }
    const EsmFile& esm() const { return esm_; }
    const QuestDb* questDb() const { return questDb_; }
    const std::set<std::pair<uint32_t, uint32_t>>* objectivesShown() const { return shown_; }
    const std::set<std::pair<uint32_t, uint32_t>>* objectivesDone() const { return done_; }
    std::string formName(uint32_t form) const;  // FULL (UTF-8) o editor ID
    uint32_t baseOf(uint32_t ref);              // objeto base de una referencia (0x14 -> 0x7)

private:
    struct Actor {
        ActorStats stats;
        Inventory inv;
        bool invInit = false;
        uint32_t base = 0;
        std::set<uint32_t> locked;  // EquipItem ... 1: no se lo puede quitar
        std::vector<std::pair<int, double>> perSecond;  // habilidades que curan o dañan sin parar (no se guarda)
    };
    // Efecto en marcha: el index-ésimo de source sobre ref
    struct ActiveEffect {
        uint32_t ref = 0, source = 0;
        int index = 0;
        float left = 0;            // segundos; < 0: mientras dure lo que lo pone (habilidad, ropa)
        double amount = 0;
        uint32_t instance = 0;     // variables de su guion
        template <class A>
        void persist(A& a);
    };
    struct TempEffect {
        uint32_t ref = 0;
        int av = 0;
        double amount = 0;
        float left = 0;
        template <class A>
        void persist(A& a);
    };
    Actor& actor(uint32_t ref, uint32_t base = 0);
    void notice(const std::string& s) { notices_.push_back(s); }
    void trace(const std::string& s) { if (log) log(s); }
    void outfitChanged(uint32_t ref) { if (ref == kPlayerRef) bodyDirty_ = true; dirtyMagic_.insert(ref); }
    bool allowed(const std::vector<Condition>& c, uint32_t ref, uint32_t target = 0);
    void refreshMagic(uint32_t ref);
    void change(uint32_t ref, const Effect& e, double amount, int spellType);  // al momento
    void hurt(uint32_t ref, double amount, uint32_t cause);
    void startEffect(ActiveEffect a, const Effect& e);
    void endEffect(const ActiveEffect& a);
    void stopEffects(uint32_t ref, uint32_t source);
    void tickEffects(float dt);
    void wear(uint32_t ref, uint32_t form, double amount);
    const WeaponStats* weaponStats(uint32_t form);
    double roll() { return std::uniform_real_distribution<double>(0, 1)(dice_); }

    const EsmFile& esm_;
    StatsDb statsDb_;
    ItemDb items_;
    std::unordered_map<uint32_t, Actor> actors_;
    CharacterMenus menus_;
    std::function<void()> menuDone_;
    std::vector<std::string> notices_;
    std::vector<uint32_t> noteList_;
    std::vector<TempEffect> temps_;
    EffectDb effects_;
    std::vector<ActiveEffect> active_;
    std::set<uint32_t> addicted_;            // SPEL de abstinencia
    int pendingLevels_ = 0;
    uint32_t nextInstance_ = 0xFE000001;
    std::set<uint32_t> dirtyMagic_;
    std::unordered_map<uint32_t, WeaponStats> weapons_;
    std::mt19937 dice_{20771};
    float magicTimer_ = 0, secondTimer_ = 0, radsShown_ = 0;
    int radStage_ = 0;
    std::unordered_map<int, double> misc_;
    std::vector<int> tagOrder_;  // orden de SetPlayerTagSkill (las más antiguas salen primero)
    bool bodyDirty_ = true;
    void itemEvent(uint32_t ref, uint32_t item, WorldEvents::ItemEvent what);
    bool female_ = false, toddler_ = false, young_ = false;
    bool dead_ = false;
    float deathLeft_ = 0, deathTime_ = 0;
    bool openOwnMenu(void (CharacterMenus::*openFn)());
    const QuestDb* questDb_ = nullptr;
    const std::set<std::pair<uint32_t, uint32_t>>* shown_ = nullptr;
    const std::set<std::pair<uint32_t, uint32_t>>* done_ = nullptr;
};

}  // namespace f3
