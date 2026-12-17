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
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

#include "data/esm.h"
#include "world/char_menus.h"
#include "world/hooks.h"
#include "world/inventory.h"
#include "world/player_stats.h"
#include "world/quest.h"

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

    // ---- Menús
    CharacterMenus& menus() { return menus_; }
    const CharacterMenus& menus() const { return menus_; }
    bool pipBoyAvailable();      // lo lleva puesto y no es un bebé
    void closeMenu();            // cierra el menú abierto (avisa al mundo si lo abrió él)

    // ---- Para la vista
    std::vector<std::string> takeNotices();  // "Pip-Boy 3000 añadido"... se vacía al leerlo
    bool takeBodyDirty();                    // la ropa del jugador ha cambiado: montar otra vez el cuerpo
    std::vector<uint32_t> playerOutfit();    // ARMO puestas, en orden (para buildPlayerBody)
    uint32_t playerWeapon();
    bool playerFemale() const { return female_; }
    bool playerToddler() const { return toddler_; }
    bool playerYoung() const { return young_; }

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
    void applyEffects(uint32_t ref, const ItemInfo& in);
    void outfitChanged(uint32_t ref) { if (ref == kPlayerRef) bodyDirty_ = true; }

    const EsmFile& esm_;
    StatsDb statsDb_;
    ItemDb items_;
    std::unordered_map<uint32_t, Actor> actors_;
    CharacterMenus menus_;
    std::function<void()> menuDone_;
    std::vector<std::string> notices_;
    std::vector<uint32_t> noteList_;
    std::vector<TempEffect> temps_;
    std::unordered_map<int, double> misc_;
    std::vector<int> tagOrder_;  // orden de SetPlayerTagSkill (las más antiguas salen primero)
    bool bodyDirty_ = true;
    void itemEvent(uint32_t ref, uint32_t item, WorldEvents::ItemEvent what);
    bool female_ = false, toddler_ = false, young_ = false;
    const QuestDb* questDb_ = nullptr;
    const std::set<std::pair<uint32_t, uint32_t>>* shown_ = nullptr;
    const std::set<std::pair<uint32_t, uint32_t>>* done_ = nullptr;
};

}  // namespace f3
