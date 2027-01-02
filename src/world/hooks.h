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

#include "world/export_pc.h"

namespace f3net { struct Actors; struct Pose; struct Fight; }

namespace f3net { struct SceneNews; struct Use; struct Party; }

namespace f3 {

class SaveWriter;
class SaveReader;
struct FosItem;
struct FosPlayer;

constexpr uint32_t kHookPlayerRef = 0x14;

struct Condition;  // src/world/quest.h

// Lo que los menús del personaje (mapa, esperar, radio, comercio, cerraduras, terminales) piden al mundo.
// Lo implementa GameWorld (src/world/world_player.cpp).
class WorldServices {
public:
    virtual ~WorldServices() = default;
    struct Place {
        uint32_t ref = 0;
        std::string name;
        int type = 0, state = 0;        // 1 señalado, 2 descubierto
        float pos[3] = {0, 0, 0};
    };
    struct Station {
        uint32_t ref = 0;
        std::string name;
        float signal = 1;               // 0-1
    };
    virtual std::vector<Place> places() = 0;
    virtual bool playerOnMap(float pos[3], float& yaw) = 0;  // false: dentro de un interior
    virtual bool canFastTravel(std::string* why) = 0;
    virtual bool fastTravel(uint32_t place) = 0;
    virtual bool canWait(std::string* why) = 0;
    virtual bool canVisit(std::string* why) { return canWait(why); }  // irse a la partida de un amigo
    virtual void notify(const std::string& text) { (void)text; }     // un aviso en pantalla
    virtual bool visitingFriend() const { return false; }             // está en ella
    virtual void passHours(double hours, bool sleeping) = 0;
    virtual std::string clock() = 0;                          // "14:30, día 3"
    virtual std::vector<Station> stations() = 0;
    virtual uint32_t station() const = 0;                     // la que suena (0: apagada)
    virtual void tune(uint32_t ref) = 0;
    virtual uint32_t merchantStock(uint32_t merchant) = 0;    // de dónde sale lo que vende (él mismo, si no tiene caja)
    virtual int itemValue(uint32_t form) = 0;                 // valor que le ha puesto un guion (-1: el suyo)
    virtual int lockLevel(uint32_t ref) = 0;                  // 0 abierta, 1-100, 255 solo con llave
    virtual bool jammed(uint32_t ref) = 0;                    // cerradura o terminal que ya no se puede intentar
    virtual void lockPicked(uint32_t ref) = 0;
    virtual void lockBroken(uint32_t ref) = 0;                // al forzarla mal: ya no se puede con ganzúa
    virtual int terminalOf(uint32_t ref) = 0;                 // -1 abierto, 0-100 de Ciencia, 255 contraseña
    virtual void terminalDone(uint32_t ref, bool hacked) = 0; // true: abierto; false: bloqueado
    virtual void dropItem(uint32_t form, int count, float condition) = 0;  // aparece a los pies del jugador
    // Mapas del Pip-Boy: el mundo que enseña el grande, las puertas de donde está el jugador, y dónde se señala una
    // referencia (worldMap: en el mapa grande; si no, en el local). Si está en otro sitio, la puerta que lleva a él
    virtual uint32_t mapWorld() { return 0; }
    virtual std::string placeOf(uint32_t cell) { (void)cell; return {}; }  // su nombre, como lo dicen las puertas
    virtual std::string playerTitle() { return {}; }                      // cómo se llama el jugador
    virtual std::string fillText(const std::string& s) { return s; }      // &PCName; y otras marcas de los textos
    virtual std::vector<Place> doors() { return {}; }
    virtual bool targetAt(uint32_t ref, bool worldMap, float pos[3]) { (void)ref; (void)worldMap; (void)pos; return false; }
    // Niebla del mapa local, en cuadros de kFogStep de donde está el jugador. lookAround apunta los que tiene cerca;
    // seenAt dice cuánto se ha visto alrededor de una esquina de la cuadrícula: 0 nada, 1 sus cuatro cuadros
    static constexpr float kFogStep = 256;
    virtual void lookAround() {}
    virtual float seenAt(int cornerX, int cornerY) { (void)cornerX; (void)cornerY; return 1; }
    // Marcador del jugador: uno solo. En el mapa grande va en las coordenadas de ese mapa; en el local, en las del
    // sitio donde está (y si se puso en otro, sale la puerta que lleva hasta él)
    virtual bool marker(bool worldMap, float pos[3]) { (void)worldMap; (void)pos; return false; }
    virtual void setMarker(bool worldMap, float x, float y) { (void)worldMap; (void)x; (void)y; }
    virtual void clearMarker() {}
    // Balizas de los amigos que se han encontrado (help_signal.h): como marker(), dónde se señala cada una
    struct FriendMark {
        uint32_t id = 0;                // para viajar hasta él (SaveMenu::travelTo)
        std::string name;               // del amigo
        bool onMap = true;              // false: en otro mapa (solo en el grande). Se puede ir igual
        bool here = false;              // está en esta misma partida: es él, no su baliza
        float pos[3] = {0, 0, 0};
    };
    virtual std::vector<FriendMark> friendMarks(bool worldMap) { (void)worldMap; return {}; }
    // De visita (friend_items.h). takeFromFriend: true si se le ha pedido (llegará luego); leaveWithFriend: se puede dejar allí;
    // movedInBox: el jugador ha pasado algo de un contenedor a otro (put: cuántos ha metido, 0 si ha sacado)
    virtual bool takeFromFriend(uint32_t box, uint32_t form, int n) { (void)box; (void)form; (void)n; return false; }
    virtual bool leaveWithFriend(uint32_t form) { (void)form; return true; }
    virtual void movedInBox(uint32_t box, uint32_t form, int put, float condition) { (void)box; (void)form; (void)put; (void)condition; }
    // De visita, cerrar un trato (objeto y cuántos): total, lo que paga el jugador, o lo que le dan si es negativo. true si es de visita:
    // lo cierra el amigo, y llega luego
    using Lot = std::vector<std::pair<uint32_t, int>>;
    virtual bool dealWithFriend(uint32_t merchant, const Lot& buys, const Lot& sells, int total) { (void)merchant; (void)buys; (void)sells; (void)total; return false; }
    virtual uint32_t notePlaying() { return 0; }  // holocinta que está sonando
    virtual void stopNote() {}
};

// Los objetos que pasan entre el invitado y el anfitrión (friend_items.h). Lo llama GameWorld
class VisitTrade {
public:
    virtual ~VisitTrade() = default;
    // Del invitado: coger uno suelto o mirar un contenedor; sacar de él; y lo que ya ha metido o soltado
    virtual void ask(uint32_t ref, bool box) = 0;
    virtual void takeFrom(uint32_t box, uint32_t form, int n) = 0;
    virtual void putIn(uint32_t box, uint32_t form, int n, float condition) = 0;
    virtual void drop(uint32_t form, int n, float condition, uint32_t cell, const float pos[3]) = 0;
    virtual void askShop(uint32_t merchant) = 0;  // qué vende, y luego cerrar un trato con él
    virtual void barter(uint32_t merchant, const std::vector<std::pair<uint32_t, int>>& buys, const std::vector<std::pair<uint32_t, int>>& sells, int total) = 0;
    virtual bool lookOnly() const { return false; }  // solo ha venido a mirar: ni coge ni deja
    virtual void refuse(bool leaving) = 0;     // eso no se puede coger, o dejar
    // De los dos: puertas, cerraduras y ordenadores (net/use.h)
    virtual void use(const f3net::Use& u) = 0;
    // Del anfitrión: un objeto que ya no está en el suelo, uno nuevo, y un contenedor que ha tocado
    virtual void doorChanged(uint32_t ref, bool open) = 0;
    virtual void gone(uint32_t ref) = 0;
    virtual void placed(uint32_t ref) = 0;
    virtual void boxChanged(uint32_t box) = 0;
    // Del anfitrión: el escenario (net/scene.h)
    virtual void groupPlayed(uint32_t ref, int group) = 0;
    virtual void refShown(uint32_t ref, bool on) = 0;
    virtual void refMoved(uint32_t ref) = 0;       // dónde está se mira al contarlo
    virtual void refBroken(uint32_t ref, float left) = 0;
    virtual void soundAt(uint32_t ref, uint32_t soun) = 0;
    virtual void megatonGone() = 0;
    virtual void said(const f3net::SceneNews& n) = 0;  // alguien empieza una frase, o se calla a medias
    virtual void whale(const f3net::SceneNews& n) = 0;
    virtual void toast(bool drunk) { (void)drunk; }  // el invitado: le hace (o ya no) efecto el alcohol
    // La campaña entre todos (net/party.h): a quien se esté atendiendo, a todos, o a uno
    virtual void party(const f3net::Party& p) { (void)p; }
    virtual void partyAll(const f3net::Party& p) { party(p); }
    virtual void partyTo(int seat, const f3net::Party& p) { (void)seat, party(p); }
};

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
    // Trato de a hacia b por sus facciones (FACT XNAM y SetEnemy/SetAlly): 0 neutral, 1 enemigo, 2 aliado, 3 amigo;
    // -1 si el mundo no lo sabe. El jugador y los suyos (SetPlayerTeammate) cuentan como aliados.
    virtual int reaction(uint32_t a, uint32_t b) { (void)a; (void)b; return -1; }
    // Compañero del jugador (SetPlayerTeammate): lucha contra quien luche contra él
    virtual bool isTeammate(uint32_t ref) { (void)ref; return false; }
    virtual bool guestTarget(uint32_t ref) { (void)ref; return false; }  // un invitado puede herirlo aunque no sea enemigo de nadie
    virtual bool powerArmorTrained() const { return true; }  // al jugador le han enseñado a llevar servoarmadura
    // a atacaría a b nada más verlo: por sus facciones y su agresividad (0 nunca, 1 a enemigos, 2 también a neutrales,
    // 3 a todos)
    bool hostile(uint32_t a, uint32_t b) {
        const int r = reaction(a, b), agg = int(actorValue(a, 0));
        if (agg <= 0 || isUnconscious(a)) return false;
        return agg >= 3 || r == 1 || (agg == 2 && r <= 0);
    }
    virtual bool isEssential(uint32_t ref) { (void)ref; return false; }    // cae, pero no muere
    virtual bool questCompleted(uint32_t quest) { (void)quest; return false; }  // acabada, bien o mal
    virtual bool isDead(uint32_t ref) { (void)ref; return false; }
    virtual bool isGhost(uint32_t ref) { (void)ref; return false; }        // SetGhost: no recibe daño
    virtual bool isUnconscious(uint32_t ref) { (void)ref; return false; }  // ni anda ni pelea
    virtual bool isFrozen(uint32_t ref) { (void)ref; return false; }       // IA parada: ni se mueve su animación
    // Ajuste Extra Gestures. Sin él, al recibir un golpe, un tirón de vez en cuando
    virtual bool gestures() const { return false; }
    // El .kf con el que acusa un golpe en esa parte (ya tullida), del árbol IDLE. "": ninguno
    virtual std::string hitIdle(uint32_t ref, int limb) { (void)ref; (void)limb; return {}; }
    virtual bool gettingUp(uint32_t ref) { (void)ref; return false; }      // aún en un asiento: primero se levanta
    // Valor de actor (pasa por ActorHooks); comodidad para el combate
    virtual double actorValue(uint32_t ref, int av) = 0;
    // Ajuste del juego (GMST) del ESM; fallback si no está o no hay mundo (f3info)
    virtual double gameSetting(const std::string& name, double fallback) { (void)name; return fallback; }
    virtual std::string editorId(uint32_t form) = 0;
    // Condiciones de los datos (ventajas, efectos) sobre un personaje y, si la hay, su víctima
    virtual bool conditions(const std::vector<Condition>& c, uint32_t subject, uint32_t target) {
        (void)c; (void)subject; (void)target;
        return true;
    }
    virtual WorldServices* services() { return nullptr; }
    virtual bool playerSneaking() const { return false; }
    // Qué sabe observer de target (0 no lo ve, 1 lo nota, 2 lo ha perdido, 3 lo ve); -1 si el mundo no lo lleva
    virtual int detectionLevel(uint32_t observer, uint32_t target) { (void)observer; (void)target; return -1; }
    // El radio de agresión de actor vale ahora contra target: su paquete lo deja y ninguno está en una escena o una charla
    virtual bool radiusApplies(uint32_t actor, uint32_t target) { (void)actor; (void)target; return true; }
    // Navegación (src/world/navmesh): hacia dónde tiene que andar ahora un personaje que está en from para llegar a
    // to sin atravesar paredes. false: no hay malla o no hay camino (que vaya recto).
    virtual bool navStep(uint32_t actor, const float from[3], const float to[3], float next[3]) {
        (void)actor; (void)from; (void)to; (void)next;
        return false;
    }
    // Ha llegado a la orilla y de ahí no pasa: no sabe nadar y no hay otro camino hacia donde pidió ir a navStep
    virtual bool ashore(uint32_t actor) { (void)actor; return false; }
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
    // Avisa a quien ha entrado en su radio de agresión (number: 1 el primero): su frase, si los datos la traen
    virtual void warned(uint32_t ref, uint32_t target, int number) { (void)ref; (void)target; (void)number; }
    // El combate ha movido a uno de los suyos (el mundo guarda dónde está; la vista ya lo sabe)
    virtual void actorMoved(uint32_t ref, const float pos[3], float yaw) { (void)ref; (void)pos; (void)yaw; }
    // El jugador coge o suelta algo con la mano (OnGrab / OnRelease del objeto)
    virtual void grabbed(uint32_t ref, bool grab) = 0;
    // De visita: ha caído un enemigo de los dos (experiencia); el anfitrión ve a ref aquí, que en esta copia no está (base 0: aún
    // no se sabe qué es; false: hay que preguntárselo); ya no lo ve; y ha dejado de estar sentado
    virtual void friendKill(uint32_t ref) { (void)ref; }
    virtual bool friendAppears(uint32_t ref, uint32_t base, const float pos[3], float yaw) { (void)ref; (void)base; (void)pos; (void)yaw; return true; }
    virtual void friendLeaves(uint32_t ref) { (void)ref; }
    virtual void friendStands(uint32_t ref) { (void)ref; }
    // Un objeto (diana, arma...) recibe un disparo: OnHit / OnHitWith de una referencia que no es personaje
    virtual void objectHit(uint32_t ref, uint32_t attacker, uint32_t weapon) { actorHit(ref, attacker, weapon); }
    // Una mina del mundo ha saltado; y el jugador pone una (devuelve su referencia, para poder recogerla y guardarla)
    virtual void mineGone(uint32_t ref) { (void)ref; }
    virtual uint32_t mineLaid(uint32_t weapon, const float pos[3]) { (void)weapon; (void)pos; return 0; }
    // Por dónde ha pasado un tiro: lo que hay en el aire, como el gas, no lo para pero lo recibe
    virtual void shotThrough(const float from[3], const float to[3], uint32_t attacker, uint32_t weapon) {
        (void)from; (void)to; (void)attacker; (void)weapon;
    }
    // Una explosión alcanza a un objeto
    virtual void objectBlast(uint32_t ref, uint32_t base, uint32_t owner, float damage) { (void)ref; (void)base; (void)owner; (void)damage; }
    // Un objeto pasa a llevarlo alguien, se lo pone, se lo quita o lo suelta: los bloques de su guion
    enum ItemEvent { kAdded = 3, kEquipped = 4, kUnequipped = 5, kDropped = 6 };
    virtual void itemEvent(uint32_t owner, uint32_t item, ItemEvent what) { (void)owner; (void)item; (void)what; }
    // Se ha quedado sin salud por algo que no es un golpe (veneno, radiación, un guion): muere, salvo los esenciales
    virtual void healthGone(uint32_t ref, uint32_t cause) { (void)ref; (void)cause; }
    // Ventaja que pone una etapa de misión
    virtual void perkStage(uint32_t quest, int stage) { (void)quest; (void)stage; }
    // Guion de un efecto de magia: block 17 empieza, 18 acaba, 19 sigue. instance: sus variables
    virtual void effectScript(uint32_t ref, uint32_t instance, uint32_t script, int block, float seconds) {
        (void)ref; (void)instance; (void)script; (void)block; (void)seconds;
    }
    // Efecto que deja sin moverse a un personaje (parálisis)
    virtual void paralyzed(uint32_t ref, bool on) { (void)ref; (void)on; }
    // V.A.T.S.: aparece ahí el Mysterious Stranger (su referencia, o 0), y se va
    virtual uint32_t strangerComes(const float pos[3], float yaw) { (void)pos; (void)yaw; return 0; }
    virtual void strangerLeaves(uint32_t ref) { (void)ref; }
    // El jugador pone una holocinta en el Pip-Boy: suena (NOTE de voz: su tema de diálogo)
    virtual void notePlayed(uint32_t note) { (void)note; }
};

// ------------------------------------------------------------------ hilo personaje

// Contadores del Pip-Boy que lleva el motor (los demás los suman los guiones)
enum : int { kMinesDisarmed = 11, kPocketsPicked = 13, kParalyzingPunches = 21, kStrangerVisits = 25 };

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
    virtual double getPermanentAV(uint32_t ref, int av) { return getBaseAV(ref, av); }
    virtual void resetHealth(uint32_t ref) { restoreAV(ref, 16, 1e9); }
    // Ajuste del juego (GMST) por su nombre; fallback si no está
    virtual double gameSetting(const std::string& name, double fallback) { (void)name; return fallback; }
    virtual double xpForNextLevel() { return 0; }
    // Niveles subidos que el jugador aún no ha repartido (menú de subir de nivel)
    virtual bool levelUpPending() { return false; }
    // Radiación que recibe alguien (antes de su resistencia)
    virtual void radiate(uint32_t ref, double rads) { (void)ref; (void)rads; }

    // ---- Combate: lo que cambian las habilidades, el estado del arma, la ropa y las ventajas
    struct HitInfo {
        uint32_t attacker = 0, target = 0, weapon = 0;
        bool melee = false;
        bool sneak = false;    // el objetivo no se lo espera
        double damage = 0;     // entra: el del arma; sale: el que se quita de la salud
        double critDamage = 0, critChance = 0;  // del arma: daño y multiplicador de la probabilidad
        bool critical = false;                   // sale
        double limb = 1;       // sale: multiplicador de las partes del cuerpo
        bool blow = false;     // solo lo que pone el que pega: ni la armadura del otro ni los efectos del arma (los pone otro mundo)
    };
    virtual void hit(HitInfo& h) { (void)h; }
    // Dispersión (grados) con la habilidad del que dispara; def: la que tendría sin este enchufe
    virtual double weaponSpread(uint32_t who, uint32_t weapon, double minSpread, double spread, double def) {
        (void)who; (void)weapon; (void)minSpread; (void)spread;
        return def;
    }
    virtual void weaponFired(uint32_t who, uint32_t weapon) { (void)who; (void)weapon; }  // se desgasta
    // Lo que dejan las ventajas del jugador en ese punto del juego (effects.h, entry). limb: valor de actor de la parte del
    // cuerpo a la que se apunta en V.A.T.S. (25 la cabeza), o -1
    virtual double perkEntry(int point, double v, uint32_t target = 0, uint32_t weapon = 0, int limb = -1) {
        (void)point; (void)target; (void)weapon; (void)limb;
        return v;
    }
    // Esperar o dormir: pasan horas de golpe (efectos que se acaban; dormir cura)
    virtual void timePassed(double hours, bool sleeping) { (void)hours; if (sleeping) resetHealth(0x14); }

    // Creación de personaje (CG01 libro, CG03 G.O.A.T., CG04 Vault101ExitScript)
    virtual void setSPECIALPoints(int points);          // SetSPECIALPoints: puntos para repartir en el libro
    virtual void setTagSkills(int count);               // SetTagSkills: cuántas habilidades destacadas elegir
    virtual void setPlayerTagSkill(int av);             // SetPlayerTagSkill: el G.O.A.T. destaca una habilidad
    virtual bool isTagSkill(int av);
    // Estadísticas varias del Pip-Boy (GetPCMiscStat / ModPCMiscStat): índice del juego
    virtual double miscStat(int index) { (void)index; return 0; }
    virtual bool drunk() { return false; }  // al jugador le está haciendo efecto el alcohol
    virtual void setOrigamiFound(int n) { (void)n; }  // figuras de origami con la nota leída, para las estadísticas
    // La misión que sigue la brújula (0: sin elegir) y, detrás, las conocidas en el orden en que llegaron
    virtual std::vector<uint32_t> questsFollowed() const { return {}; }
    virtual void followQuests(const std::vector<uint32_t>& all) { (void)all; }
    virtual void modMiscStat(int index, double delta) { (void)index; (void)delta; }
    virtual bool hasPerk(uint32_t ref, uint32_t perk) { (void)ref; return perks_.count(perk) != 0; }
    virtual void addPerk(uint32_t perk) { ++perks_[perk]; }
    virtual void removePerk(uint32_t perk) { perks_.erase(perk); }
    // Efectos de magia (SPEL, ENCH, ALCH): AddSpell/RemoveSpell, CastImmediateOnSelf, Dispel
    virtual void addSpell(uint32_t ref, uint32_t spell) { spells_[ref].insert(spell); }
    virtual void removeSpell(uint32_t ref, uint32_t spell) { spells_[ref].erase(spell); }
    virtual bool hasSpell(uint32_t ref, uint32_t spell) { auto i = spells_.find(ref); return i != spells_.end() && i->second.count(spell); }
    virtual void castOnSelf(uint32_t ref, uint32_t spell) { (void)ref; (void)spell; }
    virtual void dispel(uint32_t ref, uint32_t spell) { (void)ref; (void)spell; }
    virtual bool hasMagicEffect(uint32_t ref, uint32_t mgef) { (void)ref; (void)mgef; return false; }
    virtual void rewardXP(int xp) { (void)xp; }
    virtual void rewardKarma(int karma) { (void)karma; }

    // Inventario. silent: sin aviso en pantalla. AddItem con una lista (FLST/LVLI) la resuelve quien implementa.
    virtual void addItem(uint32_t ref, uint32_t item, int count, bool silent);
    virtual void removeItem(uint32_t ref, uint32_t item, int count, bool silent);
    // RemoveAllItems: todo fuera; si dest != 0, a esa referencia (contenedor o personaje)
    virtual void removeAllItems(uint32_t ref, uint32_t dest);
    virtual int itemCount(uint32_t ref, uint32_t item);
    virtual bool canLend(uint32_t item) { (void)item; return true; }  // puede pasar a la partida de un amigo: ni de misión, ni llaves...
    // EquipItem: noUnequip = el jugador no se lo puede quitar; UnequipItem
    virtual void equipItem(uint32_t ref, uint32_t item, bool noUnequip, bool silent);
    virtual void unequipItem(uint32_t ref, uint32_t item, bool silent);
    virtual bool isEquipped(uint32_t ref, uint32_t item);
    // Lo que lleva puesto (para pintar el cuerpo: traje del refugio de niño, Pip-Boy...)
    virtual std::vector<uint32_t> equipped(uint32_t ref);
    virtual void addNote(uint32_t note) { notes_.insert(note); }
    virtual bool hasNote(uint32_t note) { return notes_.count(note) != 0; }
    virtual void removeNote(uint32_t note) { notes_.erase(note); }
    // Lo que tenía al principio, otra vez (ResetInventory, contenedor que se restablece)
    virtual std::vector<uint32_t> itemsOf(uint32_t ref);  // qué objetos lleva (bases)
    virtual void resetInventory(uint32_t ref) { items_.erase(ref); equipped_.erase(ref); }
    // El mundo lo ha devuelto a como estaba en los datos (celda restablecida): valores e inventario
    virtual void forget(uint32_t ref) { resetInventory(ref); }
    // Partida cargada, y ya se sabe quién está muerto: los que han perdido ropa se montan sin ella
    virtual void dressDead() {}
    // Estado (0-1) de un arma o una ropa que lleva
    virtual float itemCondition(uint32_t ref, uint32_t item) { (void)ref; (void)item; return 1; }
    virtual void setItemCondition(uint32_t ref, uint32_t item, float c) { (void)ref; (void)item; (void)c; }
    // El Pip-Boy (ResetPipboyManager, PipBoyRadioOff): avisos sin efecto por defecto
    virtual void pipboyReset() {}
    virtual void pipboyRadioOff() {}

    // Guardar y cargar la partida (src/world/savegame.h). load() sustituye todo el estado.
    virtual void save(SaveWriter& w);
    virtual bool load(SaveReader& r);
    // De una partida de PC (src/world/import_pc.cpp): lo que lleva alguien, el jugador, y el estado (0-1) de un objeto
    virtual void importItems(uint32_t ref, uint32_t base, const std::vector<FosItem>& items) { (void)ref; (void)base; (void)items; }
    virtual void importPc(const FosPlayer& me, int level, const std::vector<uint32_t>& stats, const std::set<uint32_t>& read) { (void)me; (void)level; (void)stats; (void)read; }
    virtual void playerBody(bool female, bool toddler, bool young) { (void)female; (void)toddler; (void)young; }
    // Y para devolverla (src/world/export_pc.cpp)
    virtual void exportPc(PcPlayer& out) { (void)out; }
    virtual bool exportItems(uint32_t ref, PcItems& out) { (void)ref; (void)out; return false; }  // false: nadie ha mirado lo que lleva
    virtual void exportItemRefs(std::set<uint32_t>& out) { (void)out; }
    virtual float pcCondition(uint32_t form, float health) { (void)form; (void)health; return 1; }
    // De visita: los demás, como en theirs (la partida del amigo); el jugador, como en mine (la suya)
    virtual bool loadVisit(SaveReader& theirs, SaveReader& mine) { return load(theirs) && load(mine); }
    // El personaje del online (GameWorld::onlineGame): solo el jugador, sin nada de los demás; y uno recién salido del Refugio
    virtual void savePlayer(SaveWriter& w) { save(w); }
    virtual void saveNewcomer(SaveWriter& w) { save(w); }
    // De vuelta: todo como en home, pero el jugador, como acabó la visita
    virtual bool loadBack(SaveReader& home, SaveReader& visit) { return loadVisit(home, visit); }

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
    std::map<uint32_t, int> perks_;                  // ventaja -> rango
    std::map<uint32_t, std::set<uint32_t>> spells_;
    int specialPoints_ = 0, tagCount_ = 0;
};

// ------------------------------------------------------------------ hilo combate

class CombatHooks {
public:
    virtual ~CombatHooks() = default;
    void attach(WorldQuery* q, WorldEvents* e, ActorHooks* a) { query = q, events = e, actors = a; }

    // Un personaje anda por su cuenta (paquetes de IA) a speed unidades/s; 0: se ha parado. Para su animación.
    virtual void walking(uint32_t actor, float speed) { (void)actor; (void)speed; }
    // El agua: hasta qué hondura se mete andando (0: nada o vuela, la cruza), y a qué altura van sus pies andando por pos
    virtual float wade(uint32_t actor) { (void)actor; return 0; }
    virtual bool sinks(uint32_t actor, const float pos[3]) { (void)actor; (void)pos; return false; }  // yendo a pos dejaría de hacer pie
    virtual float waterLine(uint32_t actor, const float pos[3]) { (void)actor; return pos[2]; }
    // Cada fotograma, después de los paquetes de IA. El combate mueve a los suyos y decide golpes y muertes.
    virtual void tick(float dt);
    // Pelear juntos (combat_visit.cpp). Anfitrión: lo que ve el invitado; invitado: ponerlo en su copia
    virtual void collectActors(int seat, const float*, f3net::Actors&) { (void)seat; }
    virtual void applyActors(const f3net::Actors&) {}
    // Los recados: entran los del otro, salen los propios. peer: el otro, si está a la vista. busy: con un menú delante
    // seat: cuál de los invitados (el invitado, siempre 0)
    virtual void visitFight(int seat, const f3net::Pose* peer, bool guest, bool busy, std::vector<f3net::Fight>& mail) { (void)seat; (void)peer; (void)guest; (void)busy; (void)mail; }
    virtual void visitLook(bool only) { (void)only; }     // el invitado solo mira: ni pelea, ni le ven, ni le pueden dar
    virtual bool visitorArmed() const { return false; }   // el invitado puede pelear, y le pueden dar
    virtual bool visitorFell() const { return false; }    // lo han tumbado: que se vuelva a su partida
    virtual void visitorUp() {}                            // o, en una campaña, que se levante
    virtual void resetVisitFight(int seat) { (void)seat; }
    // De visita en la partida de un amigo: nadie pelea, y al jugador no le pasa nada
    void setFrozen(bool on) {
        resetVisitFight(0), resetVisitFight(1);
        frozen_ = on;
        if (on) fighting_.clear(), fightTime_.clear();
    }
    // StartCombat: actor ataca a target (0: a quien quiera, el jugador si está cerca)
    virtual void startCombat(uint32_t actor, uint32_t target);
    virtual void stopCombat(uint32_t actor);
    virtual bool isInCombat(uint32_t actor);
    virtual uint32_t combatTarget(uint32_t actor);
    // ¿Está atacando a alguien que tiene a ref como objetivo? (IsCombatTarget)
    virtual bool isCombatTarget(uint32_t ref);
    virtual bool isDead(uint32_t ref);
    const std::set<uint32_t>& deadRefs() const { return dead_; }
    void markDead(uint32_t ref) { dead_.insert(ref); }  // ya lo estaba en una partida de PC: sin que pase nada
    // Cadáver colocado en los datos: muerto, salvo que un guion lo haya resucitado (los protectrones de RobCo, MS03). risen se guarda
    void markBornDead(uint32_t ref) { if (!risen.count(ref)) dead_.insert(ref); }
    std::set<uint32_t> risen;
    // GetDeadCount: cuántos con esa base han muerto
    virtual int deadCount(uint32_t base);
    // Kill / KillActor: muere ya (el mundo recibe actorDied)
    virtual void kill(uint32_t ref, uint32_t killer);
    virtual void resurrect(uint32_t ref);
    // SetAlert
    virtual void setAlert(uint32_t actor, bool alert) { (void)actor; (void)alert; }
    // StopCombatAlarmOnActor: deja de pelear él y todos los que le atacan
    virtual void stopCombatAlarm(uint32_t actor);
    // El jugador dispara (las gafas): arma y rayo en unidades del juego. Por defecto no hace nada.
    virtual void playerFired(uint32_t weapon, const float from[3], const float dir[3]) {
        (void)weapon; (void)from; (void)dir;
    }
    // Restraint (SetRestrained): no se mueve ni ataca
    virtual void setRestrained(uint32_t actor, bool on) {
        if (on) held_.insert(actor);
        else held_.erase(actor);
    }
    virtual bool isRestrained(uint32_t actor) { return held_.count(actor) != 0; }
    // A quién está avisando porque ha entrado en su radio de agresión (0: a nadie). Mientras, no sigue su paquete
    virtual uint32_t warningAt(uint32_t actor) { (void)actor; return 0; }
    virtual bool lineOfSight(uint32_t a, uint32_t b) { (void)a; (void)b; return true; }
    // GetKnockedState: 0 de pie, 1 en el suelo (inconsciente o despedido), 2 levantándose
    virtual int knockedState(uint32_t ref) { (void)ref; return 0; }
    // GetFriendHit: veces que le ha dado un amigo en este combate; GetAttacked: le han atacado en este combate
    virtual int friendHits(uint32_t ref) { (void)ref; return 0; }
    virtual bool attacked(uint32_t ref) { (void)ref; return false; }
    // Acción del jugador (GetLastPlayerAction / IsPlayerActionActive): 0 nada, 1 golpe cuerpo a cuerpo, 2 lanzar granada,
    // 3 disparar, 4 poner mina, 6 saltar. active: la está haciendo ahora
    virtual int playerAction(bool* active) { if (active) *active = false; return 0; }
    virtual void notePlayerAction(int action) { (void)action; }
    // Gestos (world_manners.cpp). Carpeta de su esqueleto ("creatures\\ghoul"); "" si no se sabe
    virtual std::string animFolder(uint32_t ref) { (void)ref; return {}; }
    virtual bool alerted(uint32_t ref) { (void)ref; return false; }   // le han avisado, o ha notado algo y aún no pelea
    virtual bool cowering(uint32_t ref) { (void)ref; return false; }  // huye y ya no va a ningún sitio
    virtual bool taunt(uint32_t ref, const std::string& kf) { (void)ref; (void)kf; return false; }  // un gesto en plena pelea, si está quieto
    // Muerto tendido: boca arriba (IsFacingUp) y sobre el costado derecho (IsLeftUp)
    virtual bool facingUp(uint32_t ref) { (void)ref; return true; }
    virtual bool leftUp(uint32_t ref) { (void)ref; return false; }
    // TriggerScreenBlood y SetRumble: el destello rojo y la vibración del mando
    virtual void screenBlood(int amount) { (void)amount; }
    virtual void rumble(float amplitude, float seconds) { (void)amplitude; (void)seconds; }
    // GetDetectionLevel: qué sabe actor de target (0 no lo ve, 1 lo nota, 2 lo ha perdido, 3 lo ve)
    virtual int detectionLevel(uint32_t actor, uint32_t target) { return lineOfSight(actor, target) ? 3 : 0; }
    // Un personaje dispara su arma (FireWeapon, UseWeapon) hacia target (0: hacia delante). Por defecto, sin
    // combate de verdad: un personaje al que se dispara así cae (Charon y Ahzrukhal)
    virtual void fireWeapon(uint32_t actor, uint32_t weapon, uint32_t target);
    // El jugador se ha quedado sin salud sin que nadie le pegue
    virtual void playerDies() { if (actors) actors->resetHealth(kHookPlayerRef), actors->restoreAV(kHookPlayerRef, 54, 1000); }
    // --- Funciones de guion del combate (hilo combate; por defecto no hacen nada)
    // GetVATSMode: 0 fuera, 1 eligiendo blancos, 2 disparando. SetVATSTarget ref 0/1: se le puede apuntar o no.
    virtual int vatsMode() { return 0; }
    virtual void setVatsTarget(uint32_t ref, bool on) { (void)ref; (void)on; }
    // Partes del cuerpo como en el juego: 0 tronco, 1 cabeza 1, 2 cabeza 2, 3 brazo izq. 1, 4 brazo izq. 2,
    // 5 brazo der. 1, 6 brazo der. 2, 7 pierna izq. 1... 13 cerebro, 14 arma. -1: ninguna.
    virtual bool isLimbGone(uint32_t ref, int limb) { (void)ref; (void)limb; return false; }  // IsLimbGone
    virtual int hitLocation(uint32_t ref) { (void)ref; return -1; }                            // GetHitLocation
    virtual int killingBlowLimb(uint32_t ref) { (void)ref; return -1; }                        // GetKillingBlowLimb
    // PushActorAway ref (desde from) con fuerza
    virtual void pushActorAway(uint32_t ref, uint32_t from, float force) { (void)ref; (void)from; (void)force; }
    // AttachAshPile: el muerto se vuelve un montón de ceniza (0) o de baba (1); base: el ACTI del montón (0 si no)
    virtual void attachAshPile(uint32_t ref, uint32_t base) { (void)ref; (void)base; }
    // DisableAllMines: las minas de la celda (o de ref) dejan de explotar
    virtual void disableAllMines(uint32_t ref) { (void)ref; }
    // Una explosión (EXPL) en pos que causa owner (PlaceAtMe de una explosión, un arma o una mina)
    virtual void explode(uint32_t expl, const float pos[3], uint32_t owner) { (void)expl; (void)pos; (void)owner; }
    // Un objeto que se rompe (world/destruction.h) llega a una etapa: arde lo que diga su modelo y, si explosion no es 0,
    // estalla. pos: dónde está, por si no se ve. stage < 0: vuelve a estar entero
    virtual void objectStage(uint32_t ref, const float pos[3], int stage, uint32_t explosion, uint32_t owner) {
        (void)ref; (void)pos; (void)stage; (void)explosion; (void)owner;
    }

    virtual void save(SaveWriter& w);
    virtual bool load(SaveReader& r);

    WorldQuery* query = nullptr;
    WorldEvents* events = nullptr;
    ActorHooks* actors = nullptr;
    std::function<void(const std::string&)> log;

    // Versión por defecto: un enemigo que lleva este tiempo en combate contra el jugador muere solo (para que la
    // huida de CG04 avance sin combate de verdad). 0: nunca.
    // Además, los enemigos que se encuentran (por facciones) pelean: gana el bando del jugador
    bool autoFights = false;
    float autoKillSeconds = 6.0f;

protected:
    bool frozen_ = false;
    std::map<uint32_t, uint32_t> fighting_;  // actor -> objetivo
    float lookTime_ = 0;
    std::map<uint32_t, float> fightTime_;
    std::set<uint32_t> dead_;
    std::set<uint32_t> held_;  // SetRestrained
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
    kContainer,     // contenedor, muerto o compañero: arg es la referencia
    kBarter,        // comerciar: arg es la referencia del comerciante
    kRepair,        // ShowRepairMenu: arg es quien repara
    kWait,          // esperar o dormir (arg 1: dormir)
    kLevelUp,       // subir de nivel
    kLockpick,      // forzar una cerradura: arg es la referencia
    kHack,          // piratear un terminal: arg es la referencia
    kMap,           // mapa (ShowMap): arg es el marcador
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
