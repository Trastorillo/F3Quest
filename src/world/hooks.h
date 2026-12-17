// Enchufes entre el mundo de la partida (GameWorld: misiones, guiones, diálogo, paquetes de IA) y los sistemas que
// hacen otros hilos:
//   - ActorHooks   (hilo personaje): valores de actor, S.P.E.C.I.A.L., habilidades, inventario, notas.
//   - CombatHooks  (hilo combate):   combate, daño, muerte.
//   - MenuHooks    (hilos caras y personaje): editor de cara, libro S.P.E.C.I.A.L., habilidades destacadas.
//
// Cómo se usa:
//   - GameWorld llama a estas funciones cuando un guion o una condición las pide (GetAV, AddItem, StartCombat...).
//   - Cada hilo hace una clase hija y la enchufa con GameWorld::setHooks (lo hacen android/game_vr.cpp para las
//     gafas y tools/f3script.cpp para "f3info partida"; pedid al hilo infancia o al coordinador esa línea).
//   - Lo que no se enchufa usa las clases de aquí tal cual (hooks.cpp): guardan lo mínimo en memoria y escriben en
//     la traza, para que las misiones avancen. No hace falta llamar al padre desde la clase hija.
//   - Los sistemas avisan al mundo con WorldEvents (alguien muere, recibe un golpe, entra o sale de combate) y le
//     preguntan con WorldQuery (dónde está una referencia, qué personajes hay cerca...).
//
// Convenciones:
//   - ref: formID de la referencia (REFR/ACHR/ACRE). El jugador es kPlayerRef (0x14).
//   - item, base: formID del registro base (WEAP, ARMO, MISC, BOOK, NOTE, NPC_, CREA, FLST...).
//   - av: código de valor de actor tal como viene en el bytecode (u16 sin etiqueta de GetAV, SetAV...). Algunos:
//     5-11 S.P.E.C.I.A.L. (Fuerza..Suerte), 12 puntos de acción, 16 salud, 25-31 partes del cuerpo,
//     32-45 habilidades (Trueque 32 ... Sin armas 45). La tabla completa es cosa del hilo personaje.
//   - Unidades del juego (1 unidad ~ 1,43 cm), ángulos en radianes.
//   - Todo se llama desde el hilo del juego (el mismo que GameWorld::tick); nada de hilos aquí.
#pragma once
#include <cstdint>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace f3 {

class SaveWriter;
class SaveReader;

constexpr uint32_t kHookPlayerRef = 0x14;

// Lo que los sistemas pueden preguntar al mundo (lo implementa GameWorld)
class WorldQuery {
public:
    virtual ~WorldQuery() = default;
    virtual bool refPos(uint32_t ref, float out[3]) = 0;  // false si no existe
    virtual uint32_t refBase(uint32_t ref) = 0;           // NAME de la referencia (0 si no existe)
    virtual uint32_t refCell(uint32_t ref) = 0;           // celda donde está ahora
    virtual bool refEnabled(uint32_t ref) = 0;
    virtual bool isActor(uint32_t ref) = 0;               // NPC_ o CREA
    virtual uint32_t playerCell() = 0;
    // Personajes y criaturas activados de la celda del jugador
    virtual std::vector<uint32_t> actorsInPlayerCell() = 0;
    // Facción (GetInFaction): rango en la facción o -1 si no está (de la base y de AddToFaction)
    virtual int factionRank(uint32_t ref, uint32_t faction) = 0;
    // Valor de actor (pasa por ActorHooks); comodidad para el combate
    virtual double actorValue(uint32_t ref, int av) = 0;
    virtual std::string editorId(uint32_t form) = 0;
    // Navegación (src/world/navmesh): hacia dónde tiene que andar ahora un personaje que está en from para llegar a
    // to sin atravesar paredes. false: no hay malla o no hay camino (que vaya recto).
    virtual bool navStep(uint32_t actor, const float from[3], const float to[3], float next[3]) {
        (void)actor; (void)from; (void)to; (void)next;
        return false;
    }
};

// Lo que los sistemas avisan al mundo (lo implementa GameWorld: corre los bloques de guion y las condiciones)
class WorldEvents {
public:
    virtual ~WorldEvents() = default;
    // Bloque OnDeath del muerto (killer puede ser 0). GetDead/GetDeadCount los responde CombatHooks.
    virtual void actorDied(uint32_t ref, uint32_t killer) = 0;
    // Bloques OnHit (attacker) y OnHitWith (weapon)
    virtual void actorHit(uint32_t ref, uint32_t attacker, uint32_t weapon) = 0;
    // Bloques OnStartCombat (target) y OnCombatEnd
    virtual void combatStarted(uint32_t ref, uint32_t target) = 0;
    virtual void combatEnded(uint32_t ref) = 0;
    // El combate ha movido a uno de los suyos (el mundo guarda dónde está; la vista ya lo sabe)
    virtual void actorMoved(uint32_t ref, const float pos[3], float yaw) { (void)ref; (void)pos; (void)yaw; }
    // El jugador coge o suelta algo con la mano (OnGrab / OnRelease del objeto)
    virtual void grabbed(uint32_t ref, bool grab) = 0;
    // Un objeto (diana, arma...) recibe un disparo: OnHit / OnHitWith de una referencia que no es personaje
    virtual void objectHit(uint32_t ref, uint32_t attacker, uint32_t weapon) { actorHit(ref, attacker, weapon); }
};

// ------------------------------------------------------------------ hilo personaje

class ActorHooks {
public:
    virtual ~ActorHooks() = default;
    void attach(WorldQuery* q, WorldEvents* e) { query = q, events = e; }

    // Valores de actor. getAV: valor actual; getBaseAV: el base. setAV/forceAV cambian el base (ForceAV también el
    // actual); modAV suma al base; restoreAV quita daño; damageAV resta del actual.
    virtual double getAV(uint32_t ref, int av);
    virtual double getBaseAV(uint32_t ref, int av);
    virtual void setAV(uint32_t ref, int av, double value);
    virtual void forceAV(uint32_t ref, int av, double value) { setAV(ref, av, value); }
    virtual void modAV(uint32_t ref, int av, double delta);
    virtual void restoreAV(uint32_t ref, int av, double amount);
    virtual void damageAV(uint32_t ref, int av, double amount);
    virtual int level(uint32_t ref) { (void)ref; return 1; }

    // Creación de personaje (CG01 libro, CG03 G.O.A.T., CG04 Vault101ExitScript)
    virtual void setSPECIALPoints(int points);          // SetSPECIALPoints: puntos para repartir en el libro
    virtual void setTagSkills(int count);               // SetTagSkills: cuántas habilidades destacadas elegir
    virtual void setPlayerTagSkill(int av);             // SetPlayerTagSkill: el G.O.A.T. destaca una habilidad
    virtual bool isTagSkill(int av);
    // Estadísticas varias del Pip-Boy (GetPCMiscStat / ModPCMiscStat): índice del juego
    virtual double miscStat(int index) { (void)index; return 0; }
    virtual void modMiscStat(int index, double delta) { (void)index; (void)delta; }
    virtual bool hasPerk(uint32_t ref, uint32_t perk) { (void)ref; (void)perk; return false; }
    virtual void rewardXP(int xp) { (void)xp; }
    virtual void rewardKarma(int karma) { (void)karma; }

    // Inventario. silent: sin aviso en pantalla. AddItem con una lista (FLST/LVLI) la resuelve quien implementa.
    virtual void addItem(uint32_t ref, uint32_t item, int count, bool silent);
    virtual void removeItem(uint32_t ref, uint32_t item, int count, bool silent);
    // RemoveAllItems: todo fuera; si dest != 0, a esa referencia (contenedor o personaje)
    virtual void removeAllItems(uint32_t ref, uint32_t dest);
    virtual int itemCount(uint32_t ref, uint32_t item);
    // EquipItem: noUnequip = el jugador no se lo puede quitar; UnequipItem
    virtual void equipItem(uint32_t ref, uint32_t item, bool noUnequip, bool silent);
    virtual void unequipItem(uint32_t ref, uint32_t item, bool silent);
    virtual bool isEquipped(uint32_t ref, uint32_t item);
    // Lo que lleva puesto (para pintar el cuerpo: traje del refugio de niño, Pip-Boy...)
    virtual std::vector<uint32_t> equipped(uint32_t ref);
    virtual void addNote(uint32_t note) { notes_.insert(note); }
    virtual bool hasNote(uint32_t note) { return notes_.count(note) != 0; }
    // El Pip-Boy (ResetPipboyManager, PipBoyRadioOff): avisos sin efecto por defecto
    virtual void pipboyReset() {}
    virtual void pipboyRadioOff() {}

    // Guardar y cargar la partida (src/world/savegame.h). load() sustituye todo el estado.
    virtual void save(SaveWriter& w);
    virtual bool load(SaveReader& r);

    WorldQuery* query = nullptr;
    WorldEvents* events = nullptr;
    // Traza (la pone GameWorld)
    std::function<void(const std::string&)> log;

protected:
    // Estado mínimo de la versión por defecto
    std::map<std::pair<uint32_t, int>, double> base_, damage_;
    std::map<uint32_t, std::map<uint32_t, int>> items_;
    std::map<uint32_t, std::set<uint32_t>> equipped_;
    std::set<int> tags_;
    std::set<uint32_t> notes_;
    int specialPoints_ = 0, tagCount_ = 0;
};

// ------------------------------------------------------------------ hilo combate

class CombatHooks {
public:
    virtual ~CombatHooks() = default;
    void attach(WorldQuery* q, WorldEvents* e, ActorHooks* a) { query = q, events = e, actors = a; }

    // Un personaje anda por su cuenta (paquetes de IA) a speed unidades/s; 0: se ha parado. Para su animación.
    virtual void walking(uint32_t actor, float speed) { (void)actor; (void)speed; }
    // Cada fotograma, después de los paquetes de IA. El combate mueve a los suyos y decide golpes y muertes.
    virtual void tick(float dt);
    // StartCombat: actor ataca a target (0: a quien quiera, el jugador si está cerca)
    virtual void startCombat(uint32_t actor, uint32_t target);
    virtual void stopCombat(uint32_t actor);
    virtual bool isInCombat(uint32_t actor);
    virtual uint32_t combatTarget(uint32_t actor);
    // ¿Está atacando a alguien que tiene a ref como objetivo? (IsCombatTarget)
    virtual bool isCombatTarget(uint32_t ref);
    virtual bool isDead(uint32_t ref);
    // GetDeadCount: cuántos con esa base han muerto
    virtual int deadCount(uint32_t base);
    // Kill / KillActor: muere ya (el mundo recibe actorDied)
    virtual void kill(uint32_t ref, uint32_t killer);
    virtual void resurrect(uint32_t ref);
    // Relaciones que cambian los guiones (SetEnemy, SetAlly, SetAlert, StopCombatAlarmOnActor)
    virtual void setEnemy(uint32_t factionA, uint32_t factionB) { (void)factionA; (void)factionB; }
    virtual void setAlly(uint32_t factionA, uint32_t factionB) { (void)factionA; (void)factionB; }
    virtual void setAlert(uint32_t actor, bool alert) { (void)actor; (void)alert; }
    virtual void stopCombatAlarm(uint32_t actor) { stopCombat(actor); }
    // El jugador dispara (las gafas): arma y rayo en unidades del juego. Por defecto no hace nada.
    virtual void playerFired(uint32_t weapon, const float from[3], const float dir[3]) {
        (void)weapon; (void)from; (void)dir;
    }
    // Restraint (SetRestrained): no se mueve ni ataca
    virtual void setRestrained(uint32_t actor, bool on) { (void)actor; (void)on; }
    virtual bool isRestrained(uint32_t actor) { (void)actor; return false; }

    virtual void save(SaveWriter& w);
    virtual bool load(SaveReader& r);

    WorldQuery* query = nullptr;
    WorldEvents* events = nullptr;
    ActorHooks* actors = nullptr;
    std::function<void(const std::string&)> log;

    // Versión por defecto: un enemigo que lleva este tiempo en combate contra el jugador muere solo (para que la
    // huida de CG04 avance sin combate de verdad). 0: nunca.
    float autoKillSeconds = 6.0f;

protected:
    std::map<uint32_t, uint32_t> fighting_;  // actor -> objetivo
    std::map<uint32_t, float> fightTime_;
    std::set<uint32_t> dead_;
};

// ------------------------------------------------------------------ menús (hilos caras y personaje)

// Menús que abren los guiones y que el jugador cierra. Mientras uno está abierto el mundo está en MenuMode.
// open() devuelve false si ese menú no existe todavía: el mundo pone un cartel con un botón "Continuar".
// Si devuelve true, quien lo implementa llama a done() una vez cuando el jugador termina.
enum class GameMenu {
    kRace,          // ShowRaceMenu: editor de cara (hilo caras)
    kSpecialBook,   // ShowSPECIALBookMenu / libro "You're SPECIAL!" (hilo personaje)
    kTagSkills,     // ShowTagSkillsMenu (hilo personaje)
    kName,          // ShowNameMenu / GetPlayerName (hilo personaje)
    kPipboy,        // Pip-Boy (hilo personaje)
};

class MenuHooks {
public:
    virtual ~MenuHooks() = default;
    // arg: lo que trae la llamada (ShowRaceMenu lleva a veces un modo; 0 si nada)
    virtual bool open(GameMenu menu, int arg, std::function<void()> done) {
        (void)menu; (void)arg; (void)done;
        return false;
    }
};

// Los enchufes que usa un GameWorld. Los punteros nulos usan la versión por defecto de GameWorld.
struct GameHooks {
    ActorHooks* actors = nullptr;
    CombatHooks* combat = nullptr;
    MenuHooks* race = nullptr;      // editor de cara
    MenuHooks* character = nullptr; // libro S.P.E.C.I.A.L., habilidades, nombre, Pip-Boy
};

}  // namespace f3
