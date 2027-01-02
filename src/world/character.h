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
#include <memory>
#include <random>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

#include "data/esm.h"
#include "world/char_menus.h"
#include "world/character_crime.h"
#include "world/effects.h"
#include "world/hooks.h"
#include "world/inventory.h"
#include "world/player_stats.h"
#include "world/quest.h"
#include "world/weapon.h"

namespace f3 {

struct CollisionTri;
class CabinRadio;

class CharacterSystem : public ActorHooks, public MenuHooks, public CrimeListener {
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
    bool drunk() override;
    void setOrigamiFound(int n) override { origamiFound_ = n; }
    std::vector<uint32_t> questsFollowed() const override { return menus_.followed(); }
    void followQuests(const std::vector<uint32_t>& all) override { menus_.follow(all); }
    int origamiFound() const { return origamiFound_; }
    void rewardXP(int xp) override;
    void rewardKarma(int karma) override;
    void addItem(uint32_t ref, uint32_t item, int count, bool silent) override;
    void removeItem(uint32_t ref, uint32_t item, int count, bool silent) override;
    void removeAllItems(uint32_t ref, uint32_t dest) override;
    int itemCount(uint32_t ref, uint32_t item) override;  // item puede ser una lista FLST
    bool canLend(uint32_t item) override;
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
    double perkEntry(int point, double v, uint32_t target, uint32_t weapon, int limb) override { return perkValue(point, v, target, weapon, limb); }

    double getPermanentAV(uint32_t ref, int a) override { return stats(ref).permanent(a); }
    void resetHealth(uint32_t ref) override { stats(ref).resetHealth(); }
    double gameSetting(const std::string& name, double fallback) override { return statsDb_.gmst(name, float(fallback)); }
    bool hasNote(uint32_t note) override;
    void save(SaveWriter& w) override;  // src/world/savegame.cpp
    bool load(SaveReader& r) override;
    bool loadVisit(SaveReader& theirs, SaveReader& mine) override;
    void savePlayer(SaveWriter& w) override;
    void saveNewcomer(SaveWriter& w) override;
    bool loadBack(SaveReader& home, SaveReader& visit) override;
    void importItems(uint32_t ref, uint32_t base, const std::vector<FosItem>& items) override;  // src/world/import_pc.cpp
    void importPc(const FosPlayer& me, int level, const std::vector<uint32_t>& stats, const std::set<uint32_t>& read) override;
    void playerBody(bool female, bool toddler, bool young) override { female_ = female, toddler_ = toddler, young_ = young; }
    float pcCondition(uint32_t form, float health) override;
    void exportPc(PcPlayer& out) override;  // src/world/export_pc.cpp
    bool exportItems(uint32_t ref, PcItems& out) override;
    void exportItemRefs(std::set<uint32_t>& out) override;

    // ---- MenuHooks: kSpecialBook (arg: puntos en total; 0 = los de SetSPECIALPoints o 40; negativo: esos de más), kTagSkills (arg:
    // cuántas; 0 = las de SetTagSkills o 3; negativo: esas de más), kPipboy. kName: false (sigue el cartel del mundo).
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

    // ---- Partidas guardadas (menú de pausa y de muerte): lo pone la vista. Al elegir una línea se cierra el
    // menú y se llama a la función; la vista lo hace en cuanto el mundo deja (GameWorld::canSave).
    struct SaveMenu {
        std::function<std::vector<std::pair<std::string, std::string>>()> list;  // (nombre, texto), la última primero
        std::function<void(const std::string& name)> save;                       // "": una nueva
        std::function<void(const std::string& name)> load;
        std::function<bool(const std::string& name)> remove;       // borrarla
        std::function<SaveCard(const std::string& name)> card;     // de quién es, cuándo se guardó y su foto
        // Jugar sentado o de pie (menú de pausa): cómo está y cambiarlo
        std::function<bool()> seated;
        std::function<void()> toggleSeated;
        std::function<void()> settings;  // Ajustes, delante de la pausa (que sigue abierta)
        // Baliza de ayuda del cooperativo (help_signal.h): si está puesta, ponerla o quitarla, y buscar las de los amigos
        std::function<bool()> beaconOn, searching;
        std::function<void()> toggleBeacon, detectBeacons;
        std::function<std::string(int& left)> roomLeft;  // con alguien ya en la partida y sitio para más: cuántos, y el código (vacío: no lo hay)
        // Por internet (si no, vacías): el código de la baliza propia, y escribir el de un amigo
        std::function<std::string()> friendCode;
        std::function<void()> enterCode;
        // Balizas públicas (si no, vacías): poner la propia; pedir la lista, lo que hay (note: qué decir si no hay nada) y elegir una;
        // y los bloqueados
        struct PublicRow { std::string name, level, place; };
        std::function<void()> togglePublic, lookPublic, unblockAll;
        std::function<void(int)> blockStranger;  // cuál de los dos que puede haber con uno, como en stranger, friendAction y toggleFriend
        std::function<std::vector<PublicRow>(std::string& note)> publicBeacons;
        std::function<void(int)> answerPublic;
        std::function<int()> blockedPlayers;
        std::function<std::string(int)> friendAction;
        std::function<void(int)> toggleFriend;
        std::function<std::vector<std::string>()> contacts;
        std::function<void(int)> forgetContact;
        std::function<std::string(int)> contactMeta;
        // Con el amigo delante: enseñarle el nombre de Meta propio, si ya se ha hecho, y el que ha enseñado él (de quién y cuál; vacío: ninguno)
        std::function<void()> shareMeta;
        std::function<bool()> metaShared;
        std::function<std::vector<std::pair<std::string, std::string>>()> friendMetas;
        // Chat de voz con el amigo: si se tiene puesto (y de quién es el otro, y cómo lo tiene), cambiarlo, y el micrófono
        std::function<bool(std::vector<std::pair<std::string, std::string>>& theirs)> voice;
        std::function<std::string()> mic;
        std::function<void()> toggleVoice, toggleMic;
        // Con un desconocido en la partida propia: su nombre (vacío: no lo hay), si puede coger cosas, y cambiarlo
        std::function<std::string(int)> stranger;
        std::function<bool()> mayTake;
        std::function<void(bool)> allowItems;
        // Viajar a la partida del amigo (WorldServices::FriendMark::id), si se está con él, y volver cada uno a la suya
        std::function<void(uint32_t id)> travelTo;
        std::function<bool()> together;
        // La página PORT DEV (world/bug_marks.h). Sin toggleLaser no sale: solo la tiene quien ha puesto su clave. Con el modo apagado (on), solo
        // se puede encender
        struct PortDev {
            std::function<bool()> on;
            std::function<void()> toggleOn;
            std::function<bool()> laser;
            std::function<void()> toggleLaser, nextKind, undo;
            std::function<std::string()> kind, last;   // last: la última marca de la sesión; vacío, ninguna
            std::function<int()> count;
            std::function<bool()> outside;             // fuera se puede adelantar la hora del cielo, para ver otra luz
            std::function<void()> skipHours;
            std::function<std::string()> farTest;      // lo que cuestan las sombras lejanas (far_test.h)
            std::function<void()> startFarTest;
            std::function<int()> skipped;              // cuántas lleva adelantadas
            // Volar, y con qué aspecto se va a las visitas de Live Report
            std::function<bool()> jetpack;
            std::function<std::string()> snow;
            std::function<void()> cycleSnow;
            std::function<void()> toggleJetpack, nextAvatar;
            std::function<std::string()> avatar;
            // Live Reports: si se atienden, el que espera (de quién, y nivel, sitio y versión; vacío: ninguno), ir, o quitarlo
            std::function<std::string()> serving;
            std::function<void()> toggleServing, goToReport, unblock;
            std::function<std::pair<std::string, std::string>()> report;
            std::function<void(bool forGood)> dismiss;
        } dev;
        // Live Report (help_signal.h): 0, no se puede; 1, sí; 2, ya enviado. debugVisit: es la visita de Port Dev, que solo mira
        std::function<int()> liveReport;
        std::function<void()> toggleLiveReport;
        std::function<bool()> debugVisit;
        std::function<void()> goBack;
    } saves;

    // Las emisoras de internet de la radio del Pip-Boy (cabin_radio.h). nullptr: no hay
    CabinRadio* worldRadio = nullptr;

    // Palabras de los terminales: el texto de menus\falloutdict.txt (lo pone la vista) y las de un largo dado
    void setDictionary(const std::vector<uint8_t>& text);
    std::vector<std::string> words(size_t letters) const;

    // Geometría que toca una caja, de donde está el jugador (para el mapa local): la pone la vista
    std::function<void(const float lo[3], const float hi[3], std::vector<CollisionTri>& out)> sceneTriangles;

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

    // ---- Delitos y sigilo (src/world/character_crime.cpp)
    enum class Crime { Steal, Pickpocket, Trespass, Murder, Cannibal, Assault };
    void takingItem(uint32_t ref) override;
    void tookFromFriend(uint32_t ref) override;
    void actorKilled(uint32_t ref, uint32_t killer) override;
    void actorAssaulted(uint32_t ref) override;
    void forgiveCrimes();  // las facciones olvidan a los tres días sin delitos ni peleas con el jugador
    bool factionAngry(uint32_t faction) override { return crime_.angry.count(faction) != 0; }
    bool pickpocket(uint32_t actor) override;
    bool activateChoice(uint32_t ref) override;
    bool ignoresCrime(uint32_t actor) override { return crime_.ignore.count(actor) != 0; }
    double crimeCall(const std::string& fn, uint32_t self, uint32_t form0, uint32_t form1, double num0,
                     double num1) override;
    int minorCrimes() const { return crime_.minor; }
    int majorCrimes() const { return crime_.major; }
    int bounty(uint32_t faction) const { auto i = crime_.gold.find(faction); return i == crime_.gold.end() ? 0 : i->second; }
    bool trespassing() const { return trespassing_; }
    int trespassWarning() const { return warning_; }
    bool pickpocketing(uint32_t ref) const { return pickpocketing_.count(ref) != 0; }
    int pickpocketChance(uint32_t actor, uint32_t form, int n);
    bool detectedBy(uint32_t actor);          // ese personaje ve al jugador ahora (con su Sigilo si va agachado)
    std::vector<uint32_t> witnesses();        // los que le ven ahora
    // Un delito: cuenta, karma, recompensa y quien lo ve (si va con el dueño) ataca. victim: a quién (0 nadie);
    // seenBy: testigo seguro (al que se le roba del bolsillo)
    void commitCrime(Crime c, uint32_t owner, uint32_t victim, int value, uint32_t seenBy = 0);
    // Elegir entre lo que dan las ventajas al activar (Mister Sandman, Caníbal) y lo de siempre
    std::vector<std::string> activationChoices() const;
    void chooseActivation(int index);         // la última es lo de siempre
    uint32_t crimeOwnerOf(uint32_t ref);      // dueño de una referencia (o de su celda); 0 si es de nadie o suyo

    // ---- Menús
    CharacterMenus& menus() { return menus_; }
    const CharacterMenus& menus() const { return menus_; }
    bool pipBoyAvailable();      // lo lleva puesto y no es un bebé
    void closeMenu();            // cierra el menú abierto (avisa al mundo si lo abrió él)

    // ---- Para la vista
    void tell(const std::string& s) { notice(s); }
    double random() { return roll(); }
    std::vector<std::string> takeNotices();  // "Pip-Boy 3000 añadido"... se vacía al leerlo
    void dressDead() override;
    std::set<uint32_t> takeUndressed() { return std::exchange(undressed_, {}); }  // muertos a los que les han quitado ropa: montarlos otra vez
    bool takeBodyDirty();                    // la ropa del jugador ha cambiado: montar otra vez el cuerpo
    std::vector<uint32_t> playerOutfit();    // ARMO puestas, en orden (para buildPlayerBody)
    uint32_t playerWeapon();
    bool playerLocked(uint32_t item) { return actor(kPlayerRef).locked.count(item) != 0; }  // no se lo puede quitar
    float playerEquippedWeight();            // lo que pesa lo que lleva puesto y el arma (frena al moverse)
    bool playerFemale() const { return female_; }
    bool playerToddler() const { return toddler_; }
    bool playerYoung() const { return young_; }

    // ---- Ventajas y niveles
    EffectDb& effects() { return effects_; }
    double perkValue(int point, double v, uint32_t target = 0, uint32_t weapon = 0, int limb = -1);  // lo que cambian las del jugador
    void dropDeathItems(uint32_t dead);  // lo que suelta cualquiera al morir, lo mate quien lo mate
    void giveDeathItems(uint32_t dead);  // lo que ponen en los que mata (Contract Killer, Lawbringer)
    int perkRank(uint32_t perk) const { auto i = perks_.find(perk); return i == perks_.end() ? 0 : i->second; }
    const std::map<uint32_t, int>& perkRanks() const { return perks_; }
    bool perkAllowed(uint32_t perk);       // la puede coger ahora
    std::vector<uint32_t> perkChoices();
    int pendingLevels() const { return pendingLevels_; }
    int skillPoints();                     // los que da subir de nivel
    void levelUp(const std::map<int, int>& points, uint32_t perk);  // reparte uno de los niveles pendientes
    void autoLevelUp();                    // sin menú (f3info): a las destacadas y la primera ventaja
    std::vector<std::pair<std::string, std::string>> effectList();  // lo que le afecta ahora (para el Pip-Boy)
    // limb: la parte del cuerpo a la que va el estimulante (valor de actor); -1: a todo
    void cast(uint32_t ref, uint32_t source, uint32_t caster = 0, int limb = -1);

    // ---- Comercio, reparar y soltar
    static constexpr uint32_t kCaps = 0xF, kLockpick = 0xA, kPipBoy = 0x15038, kPipBoyGlove = 0x25B83;
    double itemWorth(uint32_t form, float condition);
    double price(uint32_t form, float condition, bool buying);  // lo que no llega a una chapa va por décimas
    using Lot = std::vector<std::pair<uint32_t, int>>;          // objeto y cuántos
    int dealTotal(uint32_t merchant, const Lot& buys, const Lot& sells);  // lo que paga el jugador; negativo, lo que le dan
    bool deal(uint32_t merchant, const Lot& buys, const Lot& sells);      // todo de una vez, con las chapas de la diferencia
    bool trade(uint32_t merchant, uint32_t form, bool buying) {           // una unidad
        return buying ? deal(merchant, {{form, 1}}, {}) : deal(merchant, {}, {{form, 1}});
    }
    bool mayGive(uint32_t form);           // se puede dejar o vender
    int merchantCaps(uint32_t merchant);
    uint32_t stockOf(uint32_t merchant);   // de dónde sale lo que vende
    float repairLimit(uint32_t who);       // hasta qué estado sabe reparar (0-1)
    int repairCost(uint32_t form, uint32_t who);
    bool repairBy(uint32_t form, uint32_t who);   // pagando
    bool canRepair(uint32_t form);         // con otro igual
    bool repairOwn(uint32_t form, uint32_t part = 0);  // part: con cuál (0: la primera que sirva)
    // Con qué se puede arreglar algo de lo que se lleva: otro igual o uno de su lista de recambios (REPL)
    std::vector<uint32_t> repairParts(uint32_t form);
    float repairResult(uint32_t form, uint32_t part);  // estado en que quedaría (0-1)
    bool dropItem(uint32_t form, int n = 0);  // n 0: uno, o todos si es munición o chapas
    const WeaponStats* weaponStats(uint32_t form);  // nullptr: no es un arma
    double weaponPower(uint32_t who, uint32_t weapon, double damage, bool melee);  // con su habilidad y el estado del arma

    // ---- API
    ActorStats& stats(uint32_t ref, uint32_t base = 0);
    Inventory& inventory(uint32_t ref, uint32_t base = 0);
    ActorStats& player() { return stats(kPlayerRef); }
    Inventory& playerInventory() { return inventory(kPlayerRef); }
    void setSpecial(const int values[7]);
    void setTags(const std::set<int>& skills);
    bool useItem(uint32_t form, int limb = -1);  // del jugador: ponerse/quitarse, tomar (limb: véase cast), leer
    // n < 0: todos. paid: comprado, no es robar aunque la caja de la tienda tenga dueño
    int transfer(uint32_t container, uint32_t form, int n, bool toPlayer, bool paid = false);
    const std::vector<uint32_t>& noteList() const { return noteList_; }
    bool noteRead(uint32_t note) const { return readNotes_.count(note) != 0; }
    void markRead(uint32_t note) { readNotes_.insert(note); }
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
    std::set<std::string> dictionary_;
    void trace(const std::string& s) { if (log) log(s); }
    void outfitChanged(uint32_t ref, bool worn = true) { if (ref == kPlayerRef && worn) bodyDirty_ = true; dirtyMagic_.insert(ref); }
    bool isWeapon(uint32_t item) { const ItemInfo* in = items_.item(item); return in && in->kind == ItemKind::Weapon; }  // no cambia la ropa: el cuerpo no se rehace
    bool allowed(const std::vector<Condition>& c, uint32_t ref, uint32_t target = 0);
    void refreshMagic(uint32_t ref);
    void change(uint32_t ref, const Effect& e, double amount, int spellType);  // al momento
    void hurt(uint32_t ref, double amount, uint32_t cause);
    void startEffect(ActiveEffect a, const Effect& e);
    void endEffect(const ActiveEffect& a);
    void stopEffects(uint32_t ref, uint32_t source);
    void tickEffects(float dt);
    void wear(uint32_t ref, uint32_t form, double amount);
    double roll() { return std::uniform_real_distribution<double>(0, 1)(dice_); }

    const EsmFile& esm_;
    StatsDb statsDb_;
    ItemDb items_;
    std::unordered_map<uint32_t, Actor> actors_;
    CharacterMenus menus_;
    float questClock_ = 0;
    std::function<void()> menuDone_;
    std::vector<std::string> notices_;
    int origamiFound_ = 0;  // lo guarda GameWorld
    bool useRepairKit();
    std::vector<uint32_t> noteList_;
    std::set<uint32_t> readNotes_;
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
    std::set<uint32_t> undressed_;
    void clothesTaken(uint32_t ref);
    void itemEvent(uint32_t ref, uint32_t item, WorldEvents::ItemEvent what);
    bool female_ = false, toddler_ = false, young_ = false;
    bool dead_ = false;
    float deathLeft_ = 0, deathTime_ = 0;
    bool openOwnMenu(void (CharacterMenus::*openFn)());
    // Delitos (se guardan)
    struct CrimeState {
        int minor = 0, major = 0;
        std::map<uint32_t, int> gold;                  // facción -> recompensa (lo robado o el daño)
        std::set<uint32_t> angry, ignore, noPickpocket, eaten, murdered;
        std::map<uint32_t, uint32_t> cellOwner;        // SetCellOwnership
        std::map<uint32_t, bool> cellPublic;           // SetCellPublicFlag
        template <class A>
        void persist(A& a);
    } crime_;
    // Lo que no se guarda
    CrimeWorld* crimeWorld_ = nullptr;
    const void* crimeQuery_ = nullptr;
    float crimeTimer_ = 0, noise_ = 0, sandman_ = 0, cannibal_ = 0;
    int warning_ = 0, seenSecs_ = 0;
    bool trespassing_ = false;
    uint32_t lastCell_ = 0;
    std::set<uint32_t> pickpocketing_;
    std::set<uint32_t> attackedMe_;  // le han atacado (o se les ha mandado): matarlos no es asesinato
    std::set<uint32_t> assaulted_;   // ya se contó la agresión (una por personaje)
    struct PerkChoice {
        std::string label;
        std::shared_ptr<ScriptCode> script;
    };
    std::vector<PerkChoice> choices_;
    uint32_t choiceTarget_ = 0;
    CrimeWorld* crimeWorld();
    void tickCrime(float dt);
    bool onOwnerSide(uint32_t witness, uint32_t owner);
    bool isMine(uint32_t owner);
    std::vector<uint32_t> factionsOf(uint32_t npcBase);
    bool tracksCrime(uint32_t faction);
    const QuestDb* questDb_ = nullptr;
    const std::set<std::pair<uint32_t, uint32_t>>* shown_ = nullptr;
    const std::set<std::pair<uint32_t, uint32_t>>* done_ = nullptr;
};

}  // namespace f3
