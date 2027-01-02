// Mundo de la partida: dónde está cada referencia, si está activada, su guion y sus valores de actor; el diálogo
// (SayTo, Say, SayToDone, opciones TCLT); los mensajes con botones y lo demás que los guiones piden al mundo.
// No pinta ni suena: se lo pide a un GameView (las gafas en android/, la consola en "f3info partida").
// Implementa el WorldHost de QuestRuntime, y lleva el QuestRuntime dentro.
#pragma once
#include <array>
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
#include "net/party.h"
#include "net/protocol.h"
#include "net/scene.h"
#include "net/use.h"
#include "script/quest_runtime.h"
#include "world/whale.h"
#include "world/campaign.h"
#include "world/character_crime.h"
#include "world/destruction.h"
#include "world/hooks.h"
#include "world/navmesh.h"
#include "world/quest.h"
#include "world/exterior.h"
#include "world/furniture.h"
#include "world/savegame.h"
#include "world/vertibird.h"
#include "world/wanderer.h"

namespace f3 {

// Una frase que empieza a decir alguien
struct SpeechLine {
    uint32_t speaker = 0, target = 0, topic = 0, info = 0;
    int response = 0;              // índice dentro de la INFO
    std::string text;              // subtítulo (UTF-8)
    std::string speakerName;       // FULL del personaje
    std::string voiceFolder;       // "sound\voice\fallout3.esm\maleuniquedad" (vacío si no tiene tipo de voz)
    std::string baseVoiceFolder;   // INFO del juego base modificada por un DLC que puede reutilizar la grabación
    bool conversation = false;     // de una charla con el jugador (subtítulos de diálogos; las demás, generales)
    std::string voiceSuffix;       // "_0001f381_1.ogg": el fichero de esa carpeta que acaba así
    bool silent = false;           // sin voz grabada: el subtítulo sale siempre (Trastorillo)
    bool caption = false;          // en la radio, con un sonido en vez de voz: enseñar también el texto
    float pos[3] = {0, 0, 0};      // dónde está quien habla (unidades del juego)
};

// Caja de mensaje (MESG), o un menú que todavía no existe (editor de cara, vídeo...) con un botón para seguir
struct MessageBox {
    enum Kind { kMessage, kNotification, kDialogue, kPlaceholder, kTerminal } kind = kMessage;
    uint32_t id = 0;
    std::string title, text;
    std::vector<std::string> buttons;  // vacío en las notificaciones
};

class GameView {
public:
    virtual ~GameView() = default;
    // El jugador va a otro punto (cell: formID de la celda; cellEdid su EditorID). yaw del juego (horario).
    virtual void movePlayer(uint32_t cell, const std::string& cellEdid, const float pos[3], float yaw) {
        (void)cell; (void)cellEdid; (void)pos; (void)yaw;
    }
    // Una referencia de la celda del jugador cambia de sitio (rot en radianes, del juego)
    virtual void moveRef(uint32_t ref, const float pos[3], const float rot[3]) { (void)ref; (void)pos; (void)rot; }
    virtual void enableRef(uint32_t ref, bool enabled) { (void)ref; (void)enabled; }
    // Lo que se rompe cambia de aspecto (world/destruction.h: Placement::look). since: segundos que hace
    virtual void setLook(uint32_t ref, int look, float since) { (void)ref; (void)look; (void)since; }
    // Empieza una frase. Devuelve cuánto dura (s), o < 0 si no lo sabe (se calcula por la longitud del texto).
    virtual float speak(const SpeechLine& l) { (void)l; return -1; }
    virtual void speechDone(uint32_t speaker) { (void)speaker; }
    virtual void hush(const SpeechLine& l) { (void)l; }  // calla esa frase (basta voiceSuffix)
    // Con botones: el juego espera a que el jugador elija (GameWorld::pressButton). Sin ellos, aviso breve.
    virtual void showMessage(const MessageBox& m) { (void)m; }
    virtual void playSound(uint32_t soun, const float* pos) { (void)soun; (void)pos; }
    virtual void playerControls(bool enabled) { (void)enabled; }
    // Puerta que se abre o se cierra (SetOpenState, o el jugador la activa y no está cerrada con llave)
    // instant: ya estaba así al cargar la partida o llegar a la celda; no se la ve moverse
    virtual void setOpenState(uint32_t ref, bool open, bool instant) { (void)ref; (void)open; (void)instant; }
    // Se está abriendo o cerrando ahora mismo
    virtual bool doorMoving(uint32_t ref) { (void)ref; return false; }
    // El jugador cambia de tamaño (SetScale: 0,4 de bebé) o anda como un bebé (SetPCToddler)
    virtual void playerScale(float scale, bool toddler) { (void)scale; (void)toddler; }
    // AgeRace: el jugador crece o vuelve a ser niño (age -1 niño, 0 adulto). La altura de los ojos y el cuerpo.
    virtual void playerAge(bool child) { (void)child; }
    // SexChange o el editor de cara: el sexo del jugador (cuerpo y ropa)
    virtual void playerSex(bool female) { (void)female; }
    // SetPCYoung: el jugador lleva el pelo de niño (la cara ya la cambia FaceState)
    virtual void playerYoung(bool young) { (void)young; }
    // FaceState ha cambiado (editor de cara, AgeRace, MatchRace...): hay que volver a montar a esos personajes
    virtual void facesChanged() {}
    // Efecto de imagen (ApplyImageSpaceModifier / imod): fundidos, destello de la cámara... on=false lo quita
    virtual void imageEffect(uint32_t imad, const std::string& edid, bool on) { (void)imad; (void)edid; (void)on; }
    // SetCellImageSpace: la imagen (IMGS) con la que se ve una celda interior (0: la suya del ESM)
    virtual void cellImageSpace(uint32_t cell, uint32_t imgs) { (void)cell; (void)imgs; }
    // TriggerLODApocalypse: Megatón ha volado; lo lejano tiene que verse destruido (también al cargar la partida)
    virtual void lodApocalypse() {}
    // Un personaje (o el jugador, 0x14: su esqueleto lleva la cámara de CG00) hace una animación suelta: EditorID del
    // IDLE, de un paquete, un guion (PlayIdle) o una frase. Vacía: la quita.
    // Devuelve cuánto dura, o < 0 si no se sabe.
    virtual float playAnim(uint32_t ref, const std::string& anim) { (void)ref; (void)anim; return -1; }
    // La que acaba de poner playAnim iba ya por ese segundo (partida guardada a mitad)
    virtual void animSince(uint32_t ref, float seconds) { (void)ref; (void)seconds; }
    // Un personaje se sienta, ya está sentado, se levanta o deja el asiento (y el jugador, 0x14, sin animaciones). Su
    // sitio llega aparte (moveRef). Devuelve cuánto dura la animación; 0 si no hay.
    virtual float sit(uint32_t ref, SitPhase phase, const SeatClips& clips) { (void)ref; (void)phase; (void)clips; return 0; }
    // ¿El jugador puede echar a andar desde ahí? (la colisión es de la vista)
    virtual bool roomToWalk(const float pos[3]) { (void)pos; return true; }
    // Marcas del modelo de un mueble (FURN), en su orden (world/furniture.h: furnitureMarks)
    virtual bool furnitureMarks(uint32_t base, std::vector<FurnitureMarker>& out) { (void)base; (void)out; return false; }
    // Vídeo (PlayBink): file es el nombre dentro de Data\\Video. done al acabar o saltarlo. false: no se puede (sale
    // un cartel); mientras, el mundo está en MenuMode.
    virtual bool playVideo(const std::string& file, std::function<void()> done) {
        (void)file; (void)done;
        return false;
    }
    // Escribir el nombre del jugador (ShowNameMenu). false: la vista no sabe (sale un cartel). done con el nombre, vacío
    // si se cancela; mientras, el mundo está en MenuMode.
    virtual bool askName(const std::string& now, std::function<void(const std::string&)> done) {
        (void)now; (void)done;
        return false;
    }
    // Aparece una referencia nueva (PlaceAtMe): base y sitio
    virtual void placed(uint32_t ref, uint32_t base, const float pos[3], const float rot[3]) {
        (void)ref; (void)base; (void)pos; (void)rot;
    }
    // Un personaje muere (para tumbarlo)
    virtual void actorDied(uint32_t ref) { (void)ref; }
    // Un guion le pone o le quita un efecto a la superficie de algo (world/magic_shader.h). seconds <= 0: hasta que lo quite
    virtual void magicShader(uint32_t ref, uint32_t efsh, bool on, float seconds) { (void)ref; (void)efsh; (void)on; (void)seconds; }
    // Se termina la creación de personaje: SetInCharGen 0 y StartQuest MS16 (la vista puede guardar la partida)
    virtual void charGenDone() {}
    // Se ha cargado una partida: hay que montar otra vez la celda del jugador, aunque ya esté en ella (las
    // referencias han cambiado). Igual que movePlayer en lo demás.
    virtual void loadCell(uint32_t cell, const std::string& cellEdid, const float pos[3], float yaw) {
        movePlayer(cell, cellEdid, pos, yaw);
    }
    // Animación del propio objeto (PlayGroup): cuánto dura, o < 0 si no se sabe (o aún no lo tiene montado: se le
    // vuelve a pedir al montarlo). since: segundos que hace que empezó.
    virtual float animGroup(uint32_t ref, int group, float since) {
        (void)ref; (void)group; (void)since;
        return -1;
    }
    // El grupo que lleva puesto el modelo de una base sin que nadie se lo pida, o < 0 (world/furniture.h: modelRestGroup)
    virtual int restGroup(uint32_t base) { (void)base; return -1; }
    virtual void playMusic(uint32_t musc) { (void)musc; }
    // La radio del Pip-Boy: una frase (voz) o, si soun no es 0, una canción. Suena en los oídos, no en un sitio.
    // Devuelve cuánto dura, o < 0 si no se sabe.
    virtual float radio(const SpeechLine& l, uint32_t soun) { (void)l; (void)soun; return -1; }
    virtual void radioStop() {}
    virtual bool radioBusy() { return false; }  // aún suena lo último (si radio() no supo cuánto dura)
    // ExitGame: se acabó la historia; se vuelve al menú del principio
    virtual void exitGame() {}
    // Trastorillo: abrir la página del autor en el navegador
    virtual void openCoffeePage() {}
    virtual void openPortsPage() {}  // el GitHub del autor
    virtual void whaleSings(const float pos[3]) { (void)pos; }  // world/whale.h
    // Buen momento para el guardado automático (celda nueva, Autosave de un guion): la vista llama a saveGame()
    virtual void autosave() {}
    // Índice de un mundo exterior, si la vista ya lo tiene abierto (si no, lo abre GameWorld)
    virtual std::shared_ptr<const Worldspace> worldspace(uint32_t world) { (void)world; return nullptr; }
    virtual void log(const std::string& s) { (void)s; }
};

class GameWorld : public WorldHost, public WorldQuery, public WorldEvents, public WorldServices, public CrimeWorld {
public:
    GameWorld(const EsmFile& esm, const QuestDb& db, GameView& view);

    // Partida nueva: el jugador en la celda cellEdid (Vault101d), StartQuest CG00 y su MenuMode (etapa 0)
    bool newGame(const std::string& cellEdid = "Vault101d", const std::string& quest = "CG00");
    // O ya fuera del Refugio, con lo de dentro hecho y contado por escrito (skip_vault.cpp)
    bool newGameOutside();
    bool skipping() const { return skip_ != kSkipNo; }        // aún haciendo el personaje
    std::function<void()> inviteFriends;                      // abrir la campaña antes de hacerlo (help_signal)
    std::function<bool()> inviting;                           // aún se está en ello
    // ---- Partidas guardadas (src/world/savegame.cpp)
    bool canSave() const;  // no hay menús abiertos ni un guion a medias
    bool aboard = false;   // pilotando el Vertibird: al cargar no estaría, y se caería desde donde fuera. Espera a que baje
    VertibirdFleet vertibirds;  // dónde está posado cada uno. Lo apunta android/main.cpp y se guarda con la partida
    std::vector<uint8_t> saveGame();
    // En vez de newGame, o en marcha: sustituye toda la partida y pide a la vista que monte la celda (loadCell)
    bool loadGame(const std::vector<uint8_t>& bytes, std::string* error = nullptr);
    bool importPc(const std::vector<uint8_t>& fos, std::string* error);  // lo de un .fos, sobre una partida vacía (import_pc.cpp)
    // Para devolverla al PC (export_pc.cpp): las referencias que no están como en los datos, y cómo está una
    void exportRefs(std::set<uint32_t>& out);
    bool exportRef(uint32_t id, PcRef& out);
    void exportPlace(uint32_t& world, uint32_t& cell, float pos[3], float rot[3]);
    const std::set<uint32_t>& exportSaid() const { return said_; }
    uint64_t pcBase = 0;  // de qué .fos salió (pcHash); se guarda con la partida. 0: empezó aquí
    // De visita en la partida de un amigo (friend_visit.h): el mundo pasa a ser el de theirs, su partida, con el personaje de
    // mine, la propia (saveGame). Se queda como estaba al llegar: ni guiones, ni peleas, ni horarios, ni guardar. Se vuelve
    // cargando mine. false: no se ha podido, y todo sigue como en mine
    // hero: con qué personaje se va (onlineGame o newcomerGame), que no es el de la partida propia
    bool visitGame(const std::vector<uint8_t>& mine, const std::vector<uint8_t>& hero, const std::vector<uint8_t>& theirs, std::string* error = nullptr);
    // El personaje del online: solo él (nombre, cara, estadísticas y lo que lleva), sin mundo ni misiones. onlineGame, el de
    // ahora; newcomerGame, uno de nivel 1 recién salido del Refugio, que se hace al llegar con los menús del juego
    std::vector<uint8_t> onlineGame();
    std::vector<uint8_t> newcomerGame();
    static std::string onlineName(const std::vector<uint8_t>& hero);  // vacío si no se lee
    void makeHero() { making_ = 0; }                  // nombre, cara, S.P.E.C.I.A.L. y habilidades, uno detrás de otro
    bool makingHero() const { return making_ >= 0; }
    bool visiting() const { return visiting_; }
    void visitDoorState(uint32_t id, bool open);
    static int onlineLevel(const std::vector<uint8_t>& hero);         // 0 si no lo dice (los de la 1.5)
    // La partida propia con el personaje como está ahora, de visita con él: para guardarla y para volver
    std::vector<uint8_t> carryHome(const std::vector<uint8_t>& home);
    void visitScene(const f3net::SceneNews& n);       // friend_items.cpp: lo que ha cambiado en el escenario del amigo
    static constexpr float kVoiceReach = 4000;        // unidades: más lejos no se oye una voz (f3a::voice), ni sale su subtítulo de visita
    bool visitingFriend() const override { return visiting_; }
    void notify(const std::string& text) override;
    // Se ha leído la nota de una figura de origami (world/origami.h). La primera vez cuenta, y cada tres dan un kit para la
    // servoarmadura y un trofeo. De visita no cuenta: es la partida del amigo
    void foundOrigami(const std::string& figure);
    // La ballena (world/whale.h). whaleTogether: el anfitrión, en cada fotograma en que ve al amigo
    void whaleTogether(float dt, float apart, int seat = 0);  // apart: unidades entre los dos. seat: cuál de los invitados
    void friendDrinks(int seat, bool on) { friendDrunk_[seat] = on; }  // lo cuenta el invitado
    bool guestDrunk(int seat) const { return friendDrunk_[seat]; }
    void guestSeat(int seat) { guestSeat_ = seat; }  // el anfitrión: de cuál de los invitados es lo que viene ahora
    const WhaleFlight& whale() const { return whale_; }
    const WhaleFlight* whaleHere() { return whale_.on && player().world == kWasteland ? &whale_ : nullptr; }  // para pintarla
    const WhaleSecret& whaleSecret() const { return whaleSecret_; }
    size_t origamiFound() const { return origamiFound_.size(); }
    int kitsOwed() const;  // los que tiene Trastorillo para el jugador (world/wanderer.h)
    bool canVisit(std::string* why = nullptr) override { return canVisit(why, false); }  // buen momento para irse
    bool canVisit(std::string* why, bool young);      // young: también antes de salir del Refugio
    // Los objetos de la visita (friend_items.cpp). trade: quien lleva el trato con el otro
    VisitTrade* trade = nullptr;
    enum class Lend { kNothing, kLoose, kBox, kShop };
    Lend lendKind(uint32_t id);                       // un objeto suelto, un contenedor o un muerto, o un comerciante
    bool sells(uint32_t id);                          // comercia ahora: alguna frase suya abre la tienda
    void openShop(uint32_t id);
    bool lendable(uint32_t form);                     // puede cambiar de partida
    bool missionThing(uint32_t form);
    bool mayLend(uint32_t id);                        // ese suelto, también por cuál es
    bool boxLocked(uint32_t id);
    // Puertas y ordenadores de la visita (friend_use.cpp)
    bool visitUsable(uint32_t id);                    // el invitado puede hacer algo con ella
    bool visitLock(uint32_t door);                    // el invitado, ante una puerta: true si estaba cerrada con llave, y ya se intenta abrir
    void hostAnswers(const f3net::Use& u);            // el invitado: lo que contesta el anfitrión
    void guestUses(const f3net::Use& u);              // el anfitrión: lo que pide el invitado
    std::vector<uint32_t> visitUsables();             // usables(), de visita
    // La campaña entre todos (campaign.cpp)
    Campaign campaign;                                // la de esta partida, con sus personajes: se guarda con ella
    bool together = false;                            // se está jugando ahora
    std::vector<uint8_t> campaignBytes();
    std::vector<uint8_t> worldFor(const std::function<bool(const Campaign::Member&)>& may, const std::string& owner = "");  // la partida para un invitado, solo con los que puede elegir. nullptr: sin campaña
    bool keepMember(uint32_t id, const std::string& owner, const std::vector<uint8_t>& hero);  // cómo está ese personaje ahora
    void autosaveSoon() { autosavePending_ = true; }
    bool partyDoor(uint32_t id);                      // el invitado quiere cruzarla: se le pregunta al anfitrión
    void partyNews(const f3net::Party& p);            // el invitado: lo que pasa en la campaña
    void partyAsks(int seat, const std::string& who, const f3net::Party& p);  // el anfitrión: lo que hace uno
    bool lying(uint32_t id, uint32_t& form, int& count, float& condition);  // qué hay ahí en el suelo
    void liftUp(uint32_t id);
    void putBack(uint32_t id, int count, float condition);
    uint32_t putDown(uint32_t id, uint32_t form, int count, float condition, uint32_t cell, const float pos[3]);  // id: 0, uno nuevo
    void openBox(uint32_t id);
    void openLocker();  // el armario del Vertibird. De visita se le pide al anfitrión
    bool canLend() const { return (canSave() || (skipping() && player().cell)) && !inCharGen_; }  // y para que entre otro en esta
    void visitMove(uint32_t space, const float pos[3], float yaw);  // detrás del amigo, a otro mundo o celda
    uint32_t bodySlots[4] = {0, 0, 0, 0};            // armas en la cadera y la espalda (vr_hands.h): van con la partida
    uint32_t loads() const { return loads_; }        // cuántas partidas se han empezado o cargado en este mundo
    SaveHeader saveHeader() const;
    // Nombre de un sitio para el jugador: FULL de la celda o, en el exterior, del mundo
    std::string placeName(uint32_t cell) const;
    static std::string textOf(const std::string& raw);  // texto del ESM en UTF-8

    // ---- Reloj del juego (globales GameHour, GameDay, GameMonth, GameYear, GameDaysPassed y TimeScale)
    double hour() const;
    double daysPassed() const;
    void advanceHours(double h);

    // Cada fotograma (o paso de la simulación). Mientras hay un menú abierto solo corren los MenuMode.
    void tick(float dt);
    // El jugador elige un botón del mensaje o del menú abierto
    void pressButton(int index);
    // El juego dice dónde está de verdad el jugador (se mueve con el mando)
    void setPlayerPos(const float pos[3], float yaw);
    // La vista del jugador la lleva una animación suya que empezó en base (PlayerCamera); nullptr: no. Lo que se guarda es base:
    // la cámara vuelve a contar desde ahí, no desde donde estuviera la cabeza
    void setPlayerCamera(const float* base, float yaw);
    // El mundo está parado: menús, avisos y el Pip-Boy (eligiendo respuesta, los demás siguen gesticulando)
    bool frozen() const { return hookMenu_ || (menuOpen() && menu_.kind != MessageBox::kDialogue); }
    // Hacia dónde mira: en las gafas, el giro del cuerpo (stick) más el de la cabeza. Lo usa GetHeadingAngle (la foto
    // del cumpleaños pide mirar a Jonas). Quien no lo dé, mira hacia donde está girado el cuerpo.
    void setPlayerLook(float yaw) { playerLook_ = yaw, playerLookSet_ = true; }
    float playerYaw() const { return player().rot[2]; }
    // El jugador se levanta del mueble (en las gafas, al empujar el stick un rato)
    void standUp();
    SeatClips seatClips(uint32_t who, uint32_t furnitureBase, int type);  // las animaciones que le tocan ahí
    bool standSpot(uint32_t furniture, int place, float out[3]);  // dónde queda al levantarse de ese sitio
    // La vista ya tiene cargada la celda del jugador (hasta entonces no corren los guiones de objeto)
    void cellReady(bool ready) { cellReady_ = ready; }
    int destructionStage(uint32_t ref);  // lo que se rompe (world/destruction.h): etapa, como GetDestructionStage
    int objectLook(uint32_t ref);        // y el aspecto que le toca (Placement::look)
    // Exterior: la vista acaba de montar la celda (x, y); el mundo le cuenta lo que ha cambiado en ella
    void exteriorCellShown(int x, int y);
    // Índice de un mundo exterior (se abre la primera vez)
    std::shared_ptr<const Worldspace> worldspace(uint32_t world);
    // El jugador activa una referencia (gatillo o A). Corre su OnActivate si lo tiene; si no, lo de siempre: una
    // puerta se abre o se cierra (salvo con llave). Devuelve false si el mundo no hace nada con ella (la vista
    // hace lo suyo, p. ej. cruzar una puerta a otra celda).
    bool activate(uint32_t ref);
    // Lo que se puede activar en la celda del jugador sin ser puerta ni personaje (el libro de CG01...)
    std::vector<uint32_t> usables();
    // El que se está mirando, por su cuerpo y no por su punto de referencia: de la bomba de Megatón, Harold o las teclas del
    // purificador ese punto queda dentro o a varios pasos. eye y dir: los ojos y hacia dónde miran, en el mundo. 0: ninguno
    uint32_t usableAhead(const float eye[3], const float dir[3]);
    // De lo que se tiene delante, lo que usa A. flat: el más centrado sin contar si se mira arriba o abajo, que con una silla
    // delante de su ordenador podía ser la silla mirando a la pantalla
    uint32_t pickUsable(uint32_t flat, const float eye[3], const float dir[3]);
    // Lo que se podría coger con la mano aquí (falta que su modelo tenga masa: LooseObjects::grabbable)
    std::vector<uint32_t> grabCandidates();
    // Lo que se aparta al andar contra ello, y todo lo que hay así aquí: lo mismo y los objetos móviles (MSTT: tablones, cajas,
    // carritos, esqueletos). Ni puertas, ni muebles, ni lo que en el original va clavado (STAT) aunque su modelo tenga masa
    bool pushable(uint32_t id);
    std::vector<uint32_t> pushCandidates();
    // Se ha parado ahí después de soltarlo: ese es su sitio (se guarda en la partida)
    void leftAt(uint32_t id, const float pos[3], const float rot[3]);
    // Solo se coge con la mano, no se activa (los juguetes de CG01: su OnActivate está vacío)
    bool grabOnly(uint32_t id);
    std::string grabText(uint32_t id);  // lo que se enseña al mirarlo
    // Disparadores (cajas XPRM con guion) de la celda del jugador, y si el jugador está dentro
    std::vector<uint32_t> triggers() const;
    bool playerInside(uint32_t trigger) const;
    bool hasActivate(uint32_t ref);
    // Conversación con el jugador (activar a un personaje): saludo y menú de temas. 0: tema GREETING.
    bool startConversation(uint32_t speaker, uint32_t topic);
    bool talkTo(uint32_t speaker);  // el jugador le habla: si está en una charla con otro personaje, la interrumpe
    bool skipDialogueLine();  // A: terminar una sola frase dirigida al jugador
    uint32_t conversationWith() const { return conversation_; }
    // Objetivos (misión, índice) mostrados y cumplidos
    const std::set<std::pair<uint32_t, uint32_t>>& objectivesShown() const { return objectivesShown_; }
    const std::set<std::pair<uint32_t, uint32_t>>& objectivesDone() const { return objectivesDone_; }
    float playerScale() const { return scale_; }
    bool playerToddler() const { return toddler_; }
    bool placeScreensOnly() const { return placeScreensOnly_; }  // cargas solo con las fichas del sitio (load_screens.h)

    bool menuOpen() const { return hookMenu_ || (menu_.kind != MessageBox::kNotification && !menu_.buttons.empty()); }
    const MessageBox& menu() const { return menu_; }
    const std::vector<uint32_t>& menuTopics() const { return menuTopics_; }  // kDialogue: tema de cada botón
    // Compañeros (companions.cpp): si su paquete es seguir al jugador; ejecutar el guion de una INFO (f3info)
    bool followsPlayer(uint32_t actor);
    void teammateChanged(uint32_t actor, bool on);
    // Funciones de guion de companions.cpp
    void waitIn(uint32_t actor, uint32_t pkg, bool on);           // Wait / StopWaiting <paquete>
    bool waitingIn(uint32_t actor, uint32_t pkg) const;
    void enterTrigger(uint32_t trigger, uint32_t who);           // EnterTrigger: como si who entrara en la caja
    bool isGreetingPlayer(uint32_t actor);                       // dice ahora un saludo al jugador
    int groupMemberCount(uint32_t actor);                        // su grupo de combate (él y los suyos que luchan)
    int groupTargetCount(uint32_t actor);                        // contra cuántos lucha ese grupo
    void runInfoScript(const DialogInfo& in, uint32_t speaker);
    void setScriptVar(uint32_t owner, uint32_t index, double v) { rt_.setRemoteVar(owner, index, v); }
    void setQuestStage(uint32_t quest, int stage) { rt_.setStage(quest, uint16_t(stage)); }
    void stopQuest(uint32_t quest) { rt_.stopQuest(quest); }
    const std::string& playerName() const { return playerName_; }
    // Un vídeo, con el mundo parado mientras dura (PlayBink, la introducción). false si la vista no puede.
    bool playVideo(const std::string& file);
    // ExitGame: al acabar los vídeos que quedan (el final pide el último y sale en el mismo fotograma)
    void exitGame();
    // Raza del jugador: la del editor de cara, o la del registro del jugador en el ESM
    uint32_t playerRace();
    bool controlsEnabled() const { return controls_; }
    bool fightingEnabled() const { return fightControls_ && (!visiting_ || hooks_.combat->visitorArmed()); }
    // El jugador puede activar (hablar, coger, abrir). Lo quita el sexto argumento de DisablePlayerControls: el
    // cumpleaños (CG02 5) no deja hablar con nadie hasta que acaba la bienvenida (CG02 12).
    bool activationEnabled() const { return activateControls_ && !visiting_; }
    uint32_t playerCellId() const { return player().cell; }
    std::string cellName(uint32_t cell) const;
    uint32_t baseOf(uint32_t id) { RefState* s = ref(id); return s ? s->base : 0; }
    QuestRuntime& quests() { return rt_; }
    const QuestRuntime& quests() const { return rt_; }
    // Funciones del mundo que se han pedido y aún no se hacen (nombre -> veces)
    const std::map<std::string, int>& unsupported() const { return unsupported_; }
    bool playerFemale() const { return female_; }

    // Enchufes de los otros hilos (hooks.h). Los nulos usan la versión por defecto.
    void setHooks(const GameHooks& h);
    ActorHooks& actorHooks() { return *hooks_.actors; }
    CombatHooks& combatHooks() { return *hooks_.combat; }
    // Un menú de los enchufes (editor de cara...) está abierto: el mundo está en MenuMode
    bool hookMenuOpen() const { return hookMenu_; }
    // Una pregunta que no es del guion, con la caja de mensajes del juego. done, con el botón elegido. false: ahora no puede salir
    static constexpr uint32_t kAsk = 0xFFFFFFFF;  // menu().id
    bool ask(const std::string& text, const std::vector<std::string>& buttons, std::function<void(int)> done, const std::string& title = {});
    // El jugador abre el Pip-Boy (B): pasa por el enchufe del personaje y el mundo va en MenuMode.
    // false si no se puede (no lo lleva, es un bebé o ya hay un menú abierto).
    bool openPipBoy();
    bool canUsePipBoy() const { return !hookMenu_ && !menuOpen() && pipBoyControls_; }  // también para su luz
    // Un menú propio de la vista o del personaje (muerte, pausa) que para el mundo hasta que avise con done.
    // false si ya hay uno de los enchufes abierto.
    template <class Open>
    bool holdMenu(const Open& open) {
        if (hookMenu_) return false;
        hookMenu_ = true;
        if (!open([this]() { hookMenu_ = false; })) hookMenu_ = false;
        return hookMenu_;
    }
    const QuestDb& questDb() const { return db_; }
    // Mueble libre (FURN, nadie sentado) más cercano a pos dentro de r unidades, en la celda del jugador; 0 si no hay
    uint32_t freeFurnitureNear(const float pos[3], float r);
    bool playerSitting() const { return player().sittingOn != 0; }
    uint32_t lookingAt(uint32_t actor);
    bool lookPoint(uint32_t actor, const float playerEye[3], float out[3]);
    // Con un mueble: sentándose, sentado o levantándose. La vista no lo pega al suelo de debajo.
    bool sitting(uint32_t id) {
        const RefState* s = ref(id);
        return s && s->sittingOn;
    }
    uint32_t seatOf(uint32_t id) { const RefState* s = ref(id); return s ? s->sittingOn : 0; }
    uint32_t seatGoal(uint32_t id) { const RefState* s = ref(id); return s ? s->furnitureGoal : 0; }  // al que va
    float yawOf(uint32_t id) { const RefState* s = ref(id); return s ? s->rot[2] : 0; }
    int seatStep(uint32_t id) { const RefState* s = ref(id); return s && s->sittingOn ? s->sitStep : 0; }
    // Se usa sin guion: terminal o mueble
    bool isTerminal(uint32_t ref);
    // Lo que se puede usar en la celda del jugador (guion con OnActivate o terminal), activado y sin ser personaje
    std::vector<uint32_t> usablesInPlayerCell();
    bool inCharGen() const { return inCharGen_; }
    bool playerChild() const { return child_; }
    bool enabled(uint32_t ref);
    // Personajes de la celda del jugador (activados o no)
    const std::vector<uint32_t>& actorsHere() const { return actors_; }
    // Paquete que sigue un personaje y si ya ha llegado (para el piloto de f3info)
    uint32_t currentPackage(uint32_t actor);
    // Personajes cuyo paquete de diálogo quiere hablar con el jugador (para el piloto de f3info)
    std::vector<uint32_t> wantToTalk();
    // El jugador dispara: from y dir en unidades del juego. Devuelve a quién da (combate por defecto) o 0.
    uint32_t playerFired(uint32_t weapon, const float from[3], const float dir[3]);
    uint32_t playerWeapon();                // arma que lleva equipada (0: ninguna)
    bool isCreature(uint32_t ref);
    bool shootable(uint32_t ref);           // diana, objeto con OnHit o personaje vivo
    // Para el piloto de f3info: las puertas de la celda del jugador que llevan a otra celda (XTEL)
    std::vector<std::pair<uint32_t, uint32_t>> doorsHere();  // (puerta, celda de destino)
    // El jugador cruza una puerta con destino (XTEL): MoveTo al otro lado. false si no tiene destino o está cerrada.
    bool useTeleportDoor(uint32_t door);
    bool isPassage(uint32_t id) { const RefState* s = ref(id); return s && s->teleport; }  // puerta que lleva a otro sitio
    // Puerta con destino de la celda del jugador por la que se va (camino más corto de puertas) a la celda dada;
    // 0 si ya está en ella o no hay camino
    uint32_t doorToward(uint32_t cell);
    bool doorLocked(uint32_t door);
    bool isLoadDoor(uint32_t r) { RefState* s = ref(r); return s && s->teleport; }  // lleva a otra celda
    void crossDoor(uint32_t door);          // la cruza sin preguntar (llave, guion)
    bool refRot(uint32_t ref, float out[3]);
    std::string useText(uint32_t ref);      // "Abrir: Taquilla", para enseñarlo al mirarlo de cerca
    bool sameSpaceAsPlayer(uint32_t ref);   // el mismo interior o el mismo mundo
    // Destinos de un objetivo (QSTA) que valen ahora: cumplen sus condiciones
    bool freeHands = false;  // se juega sin mandos: los avisos nombran gestos, no botones
    std::vector<uint32_t> objectiveTargets(uint32_t quest, int index);

    // Objeto que se puede coger, contenedor o cadáver de la celda del jugador (src/world/world_sim.cpp)
    bool isItem(uint32_t ref);
    // Una mina armada: las del mundo (PGRE) y las que ha puesto el jugador. Las que son un arma por ahí suelta, en una mesa
    // o en un estante, son un objeto más y no saltan
    bool isMine(uint32_t ref);
    bool isLoose(uint32_t ref) { return isItem(ref) || isMine(ref); }  // se coge del suelo
    bool disarm(uint32_t ref);
    uint32_t mineItem(uint32_t projectile);      // el arma que se guarda al desactivarla (0: no es una mina)
    bool isContainer(uint32_t ref);
    bool isDead(uint32_t ref) override { return hooks_.combat->isDead(ref); }
    std::string refName(uint32_t ref);      // para enseñarlo: el nombre de la base (o el que le ha puesto un guion)
    // Marcadores del mapa del mundo del jugador: descubiertos (2) o solo señalados (1)
    struct MapMarker {
        uint32_t ref = 0;
        std::string name;
        int type = 0, state = 0;
        float pos[3] = {0, 0, 0};
    };
    std::vector<MapMarker> mapMarkers(bool hidden = false);
    // Para la brújula (compass.h): marcadores del mundo donde está a menos de reach, también los que aún no salen en el
    // mapa (dentro de un interior, ninguno), y el norte de la celda: el giro de su NorthMarker (fuera, 0)
    std::vector<MapMarker> landmarks(float reach);
    float cellNorth();
    bool canFastTravel(std::string* why = nullptr) override;
    bool fastTravel(uint32_t marker) override;       // pasa el tiempo del viaje y aparece allí
    void passTime(double hours, bool sleeping = false);  // esperar o dormir
    bool canWait(std::string* why = nullptr) override { return canWait(why, false); }
    bool canWait(std::string* why, bool young);
    bool powerArmorTrained() const override { return x_.powerArmor; }
    void itemEvent(uint32_t owner, uint32_t item, ItemEvent what) override;
    void notePlayed(uint32_t note) override;
    void setPlayerSneaking(bool on) { sneaking_ = on; }
    // Lo que la vista sabe del jugador y de su alrededor cada fotograma (IsSwimming, IsInDangerousWater,
    // IsRaining, IsMoving e IsRunning del jugador)
    struct PlayerEnv {
        bool swimming = false, underwater = false, inWater = false, dangerousWater = false, raining = false;
        float speed = 0;  // unidades/s en horizontal
        bool running = false;  // corre, aunque agachado o herido no llegue a tanta velocidad
    };
    void setPlayerEnv(const PlayerEnv& e) { env_ = e; }
    const PlayerEnv& playerEnv() const { return env_; }
    // FadeSFX de un guion, para la vista: true (una vez) si se ha pedido; out: apagar los efectos (si no, volver)
    // La radio que se oye sale de un objeto del mundo (no del Pip-Boy): dónde está
    bool radioSpeaker(float pos[3]);
    bool outsideRadio = false;  // en el Pip-Boy suena una de internet: callan las radios del mundo
    // Personas (NPC_, no criaturas) que andan ahora por donde está el jugador: los pies y la velocidad (pasos)
    struct Mover {
        uint32_t id;
        float pos[3];
        float speed;
    };
    void movers(std::vector<Mover>& out);
    bool takeSfxFade(bool& out, float& seconds) {
        if (!sfxFade_) return false;
        out = sfxFadeOut_, seconds = sfxFadeSeconds_, sfxFade_ = false;
        return true;
    }
    bool playerSneaking() const override { return sneaking_; }
    int detectionLevel(uint32_t observer, uint32_t target) override;
    uint32_t merchantBox(uint32_t merchant);  // contenedor con lo que vende (0: lo que lleva encima)
    int lockLevel(uint32_t ref) override;     // 0 sin cerradura; 1-100; 255 solo con llave
    void unlock(uint32_t ref);
    std::string editorIdOf(uint32_t id) const { return name(id); }

    // ---- Sistemas del jugador (src/world/world_player.cpp)
    bool alwaysPersuade = false;              // los retos de Conversación salen siempre (piloto de f3info)
    double radiation() const { return radsNow_; }  // rads/s que recibe ahora, para el medidor
    // WorldServices
    std::vector<Place> places() override;
    bool playerOnMap(float pos[3], float& yaw) override;
    uint32_t mapWorld() override;
    std::string placeOf(uint32_t cell) override { return placeName(cell); }
    std::string playerTitle() override { return playerName_; }
    std::string fillText(const std::string& s) override { return expandText(s); }
    std::vector<Place> doors() override;
    bool targetAt(uint32_t ref, bool worldMap, float pos[3]) override;
    bool pointAt(uint32_t space, const float at[3], bool worldMap, float pos[3]);
    void lookAround() override;
    float seenAt(int cornerX, int cornerY) override;
    bool marker(bool worldMap, float pos[3]) override;
    void setMarker(bool worldMap, float x, float y) override;
    void clearMarker() override { x_.markerSpace = 0; }
    // Balizas de los amigos (cooperativo, help_signal.h): su marca en los mapas y su emisora. Son de otra partida: no se
    // guardan en esta, ni siquiera que se esté oyendo una
    struct Friend {
        uint32_t id = 0;                         // el de la red, distinto de 0
        std::string name;
        uint32_t space = 0;                      // mundo o celda interior donde está
        float pos[3] = {0, 0, 0};
        bool here = false;                       // se está jugando con él: es él, no su baliza
        bool down = false;                       // y ha caído (en la campaña)
    };
    void setFriends(const std::vector<Friend>& all);
    std::vector<FriendMark> friendMarks(bool worldMap) override;
    std::string refText(uint32_t ref);           // cómo está ahora, para corregir fallos (Port Dev)
    const std::vector<Friend>& friends() const { return friends_; }  // here: con quienes se está jugando
    bool friendAt(const Friend& f, bool worldMap, float pos[3]);  // false: no está en ese mapa, ni hay puerta que lleve
    uint32_t playerSpace(float pos[3]);          // mundo o celda del jugador, y dónde
    void radioSignal(bool found);                // los sonidos del juego al encontrar o perder una señal
    uint32_t notePlaying() override { return voiceRef_ ? noteNow_ : 0; }
    void stopNote() override;
    void passHours(double hours, bool sleeping) override;
    bool saveOnRest = false, saveOnWait = false, saveOnTravel = false;  // guardado automático (menú Ajustes)
    // Ajuste Extra Gestures: la gente de pie, las criaturas y los robots, los golpes, las amenazas y el miedo. Apagado, solo
    // los de hablar, comer y estar sentado: los demás suman animaciones en memoria
    static inline bool gesturesByDefault = true;  // las pruebas del PC pueden quitarlos (F3_GESTOS=0)
    bool moreGestures = gesturesByDefault;
    std::string clock() override;
    std::vector<Station> stations() override;
    uint32_t station() const override { return friendTuned_ ? friendTuned_ : x_.station; }
    void tune(uint32_t ref) override;
    uint32_t merchantStock(uint32_t merchant) override;
    int itemValue(uint32_t form) override;
    bool dealWithFriend(uint32_t merchant, const Lot& buys, const Lot& sells, int total) override;
    bool jammed(uint32_t ref) override;
    void lockPicked(uint32_t ref) override;
    void lockBroken(uint32_t ref) override;
    int terminalOf(uint32_t ref) override;
    void terminalDone(uint32_t ref, bool hacked) override;
    void dropItem(uint32_t form, int count, float condition) override;
    bool takeFromFriend(uint32_t box, uint32_t form, int n) override;
    bool leaveWithFriend(uint32_t form) override;
    void movedInBox(uint32_t box, uint32_t form, int put, float condition) override;

    // WorldHost
    double call(const ScriptCall& c) override;
    uint32_t conditionRef(uint32_t runOn, uint32_t subject) override;
    void questReset(uint32_t quest) override;
    void scriptsDone() override;

    // WorldQuery
    bool refPos(uint32_t ref, float out[3]) override;
    uint32_t refBase(uint32_t ref) override;
    uint32_t refCell(uint32_t ref) override;
    bool refEnabled(uint32_t ref) override { return enabled(ref); }
    bool isActor(uint32_t ref) override;
    // ---- Delitos (CrimeWorld, src/world/world_crime.cpp)
    uint32_t refOwner(uint32_t ref) override;
    uint32_t cellOwnerData(uint32_t cell) override;
    bool cellPublicData(uint32_t cell) override;
    bool cellShut(uint32_t cell) override;
    std::vector<uint32_t> onlookers() override;
    double hourNow() override { return hour(); }
    double daysNow() override { return daysPassed(); }
    void attackPlayer(uint32_t actor) override;
    bool fightingPlayer(uint32_t actor) override;
    void killActor(uint32_t actor, uint32_t killer) override;
    void runPerkScript(const ScriptCode& sc, uint32_t target) override;
    void activateDefault(uint32_t ref) override;
    double crimeFunction(const char* fn, uint32_t self, uint32_t form0, uint32_t form1, double num0, double num1) {
        return crimeListener ? crimeListener->crimeCall(fn, self, form0, form1, num0, num1) : 0;
    }
    uint32_t playerCell() override { return player().cell; }
    std::vector<uint32_t> actorsInPlayerCell() override;
    int factionRank(uint32_t ref, uint32_t faction) override;
    int reaction(uint32_t a, uint32_t b) override;
    bool isTeammate(uint32_t ref) override { return x_.teammates.count(ref) != 0; }
    bool guestTarget(uint32_t ref) override;          // campaign.cpp
    bool isEssential(uint32_t ref) override;
    bool questCompleted(uint32_t quest) override { return rt_.completed(quest); }
    bool isGhost(uint32_t ref) override { return x_.ghosts.count(ref) != 0; }
    // Sin sentido, o con la IA parada por un guion: ni anda ni pelea ni se entera de nada
    bool radiusApplies(uint32_t actor, uint32_t target) override;
    void warned(uint32_t ref, uint32_t target, int number) override;
    bool gestures() const override { return moreGestures; }
    std::string hitIdle(uint32_t ref, int limb) override;
    bool isUnconscious(uint32_t ref) override { return x_.unconscious.count(ref) != 0 || x_.noAi.count(ref) != 0; }
    bool isFrozen(uint32_t ref) override { return x_.noAi.count(ref) != 0; }
    bool gettingUp(uint32_t id) override { const RefState* s = ref(id); return s && s->sittingOn && s->sitStep; }
    double actorValue(uint32_t ref, int av) override { return hooks_.actors->getAV(ref, av); }
    double gameSetting(const std::string& n, double fallback) override { return hooks_.actors->gameSetting(n, fallback); }
    std::string editorId(uint32_t form) override { return name(form); }
    bool navStep(uint32_t actor, const float from[3], const float to[3], float next[3]) override;
    bool ashore(uint32_t actor) override { auto it = walkers_.find(actor); return it != walkers_.end() && it->second.ashore; }
    bool conditions(const std::vector<Condition>& c, uint32_t subject, uint32_t target) override;
    WorldServices* services() override { return this; }

    // WorldEvents
    void actorDied(uint32_t ref, uint32_t killer) override;
    uint32_t strangerComes(const float pos[3], float yaw) override;
    void strangerLeaves(uint32_t ref) override;
    void actorHit(uint32_t ref, uint32_t attacker, uint32_t weapon) override;
    void combatStarted(uint32_t ref, uint32_t target) override;
    void combatEnded(uint32_t ref) override;
    void grabbed(uint32_t ref, bool grab) override;  // OnGrab y OnRelease de su guion
    void friendKill(uint32_t ref) override;
    bool friendAppears(uint32_t ref, uint32_t base, const float pos[3], float yaw) override;
    void friendLeaves(uint32_t ref) override;
    void friendStands(uint32_t ref) override;
    void actorMoved(uint32_t ref, const float pos[3], float yaw) override;
    void healthGone(uint32_t ref, uint32_t cause) override;
    void perkStage(uint32_t quest, int stage) override;
    void effectScript(uint32_t ref, uint32_t instance, uint32_t script, int block, float seconds) override;
    void paralyzed(uint32_t ref, bool on) override;

private:
    struct RefState {
        uint32_t ref = 0, base = 0, cell = 0;
        uint32_t world = 0;       // mundo de la celda (0: interior); lo pone setCell
        float pos[3] = {0, 0, 0}, rot[3] = {0, 0, 0};
        bool enabled = true;      // activada de verdad (la suya y la de su padre de activación)
        bool selfEnabled = true;  // Enable/Disable sobre ella
        bool back = false;        // personaje recién activado: elige paquete de nuevo, también si dejó un viaje a medias. No se guarda
        uint32_t enableParent = 0;  // XESP
        bool enableOpposite = false;
        bool noSandbox = false;   // XIBS: nadie lo usa por su cuenta en un sandbox
        bool actor = false;
        bool creature = false;
        bool bornDead = false;    // cadáver colocado en los datos (placedDead)
        bool essential = false;   // ACBS 0x2
        bool child = false;       // su raza es de niño (IsChild)
        uint32_t race = 0, npcClass = 0;
        std::map<uint32_t, int> factions;  // SNAM de la base y AddToFaction
        uint32_t linkedRef = 0;   // XLKR
        uint32_t teleport = 0;    // XTEL: puerta de destino
        float teleportPos[6] = {0, 0, 0, 0, 0, 0};
        uint32_t talkingActor = 0;  // SetTalkingActivatorActor
        uint32_t sittingOn = 0;   // mueble que usa: desde que empieza a sentarse hasta que acaba de levantarse
        uint32_t furnitureGoal = 0;  // mueble al que va, ya pedido
        // Lo que sigue va en la sección SEAT de la partida (world_seat.cpp)
        int sitPlace = 0, goalPlace = 0;  // cuál de sus sitios
        uint8_t sitStep = 0;      // 2 sentándose, 3 sentado, 4 levantándose
        float sitLeft = 0;        // s que le quedan de esa animación
        bool sitLeave = false;    // en cuanto acabe de sentarse, se levanta
        bool talkedToPC = false;
        float waitLeft = 0;       // paquete de esperar: segundos que quedan
        uint32_t arrivedAt = 0;   // paquete con el que ya ha llegado
        bool packageTalked = false;  // paquete de diálogo: ya ha empezado a hablar
        bool atTalkSpot = false;     // y ya ha llegado a donde espera (no se guarda: se vuelve a mirar)
        uint32_t talkPackage = 0;    // paquete de diálogo cuya charla está en curso
        std::set<uint32_t> donePackages;  // "una vez al día" ya hechos
        bool female = false;
        uint32_t script = 0;     // SCRI de la base
        uint32_t voiceType = 0;  // VTCK
        uint32_t package = 0;    // AddScriptPackage
        std::string name;        // FULL de la base
        uint32_t baseType = 0;   // tipo de registro de la base (DOOR, ACTI, NPC_...)
        // Paquetes de IA: los de la base (PKID, en orden) y el que se está siguiendo
        std::vector<uint32_t> packages;
        uint32_t current = 0;
        bool packageDone = false;
        float evalTimer = 0;
        // Puertas
        bool open = false, locked = false;
        bool lockable = false;      // trae cerradura en el ESM (XLOC)
        bool inaccessible = false;  // de adorno (indicador 0x100 de su REFR): no la abre nadie, detrás no hay nada
        bool parentOnly = false;    // XAPD 1: solo la activa su padre (XAPR), no el jugador
        uint32_t lockKey = 0;
        uint8_t lockDiff = 0;       // XLOC: 0-100, 255 solo con llave
        int count = 1;              // XCNT
        uint32_t ownerForm = 0;     // XOWN
        // Disparador: caja (medias medidas, XPRM) y si el jugador está dentro
        bool trigger = false, inside = false;
        float box[3] = {0, 0, 0}, boxMid[3] = {0, 0, 0};  // medias medidas y centro, en sus ejes
        bool modelBox = false;  // la caja es la del modelo (trampas, gas): sin XPRM en la referencia
        // Dónde la pone el ESM, si la ha creado la partida (PlaceAtMe) y la huella de su estado recién leído
        uint32_t homeCell = 0;
        float homePos[3] = {0, 0, 0}, homeRot[3] = {0, 0, 0};
        bool placed = false;
        uint64_t pristine = 0;
        template <class A>
        void persist(A& a);
    };
    // Paquete de IA (PACK), lo poco que hace falta: ir a una referencia, con sus condiciones y sus guiones
    struct Package {
        uint32_t id = 0;
        uint8_t type = 0;            // 0 buscar, 1 seguir, 2 escoltar, 5 vagar, 6 viajar, 12 sandbox...
        int32_t locType = -1;        // PLDT: 0 cerca de una referencia, 1 de su sitio de siempre, 2 donde está, 3 del editor
        uint32_t locRef = 0;
        float radius = 0;
        int32_t targetType = -1;     // PTDT: 0 referencia concreta, 1 objeto base, 2 tipo
        uint32_t target = 0;         // PTDT: a quién seguir, escoltar, qué mueble usar
        int duration = 0;            // PSDT: horas que dura desde startHour
        int startHour = -1, weekDay = -1, month = -1, date = 0;  // -1 (0 en date): cualquiera
        float targetDist = 0;        // PTDT: distancia (seguir, diálogo)
        int32_t talkType = -1;       // PLD2 de un paquete de diálogo: dónde tiene que estar el otro para que empiece
        uint32_t talkRef = 0;        // (tipos, los de PLDT); mientras, espera en su sitio
        float talkRadius = 0;
        uint32_t target2 = 0;        // PTD2: a qué se dispara (usar un arma)
        uint32_t topic = 0;          // PKDD: tema del paquete de diálogo (0: GREETING al jugador, HELLO a otro)
        uint32_t flags = 0;          // PKDT
        uint16_t cannot = 0;         // PKDT, lo propio del tipo. Sandbox: lo que no hace (kNoEat, kNoSleep...)
        uint16_t behavior = 0;       // PKDT: qué comportamientos de fondo deja (solo cuenta con el 0x1000 de flags)
        std::vector<Condition> conditions;
        ScriptCode begin, end, change;  // POBA / POEA / POCA
        std::string idleBegin, idleEnd, idleChange;  // INAM detrás de POBA, POEA y POCA: al empezar, acabar y cambiar
        uint32_t topicBegin = 0, topicEnd = 0, topicChange = 0;  // TNAM: la frase que dice en cada uno
        std::vector<std::string> idles;  // IDLA: mientras dura
        float idleEvery = 0;             // IDLT: s entre una y otra
        uint8_t idleFlags = 0;           // IDLF: 1 en orden (si no, al azar), 4 una sola vez
        bool repeats = true;             // PKPT: la patrulla vuelve a empezar; si no, acaba en el último marcador
    };
    // Animaciones de un paquete en marcha (IDLA). No se guarda: al cargar vuelven a empezar.
    struct IdleRun { uint32_t pack = 0; size_t next = 0; float left = 0; bool done = false; };
    std::map<uint32_t, IdleRun> idleRuns_;
    // Dos sitios de un personaje que miran sus paquetes, como en el original: el suyo (PLDT 3: donde lo pone el ESM, o donde
    // lo ha dejado el último MoveTo) y donde estaba al tomar el paquete (PLDT 2, o sin sitio). Sección SPOT de la partida.
    struct OwnSpot { uint32_t cell = 0; float pos[3] = {0, 0, 0}; float yaw = 0; };
    std::map<uint32_t, OwnSpot> ownSpot_, startSpot_;
    static OwnSpot spotNow(const RefState& a);
    bool packageSpot(const RefState& a, const Package& p, OwnSpot& out);  // false: su paquete no es de ninguno de los dos
    std::map<uint32_t, uint32_t> looking_;  // Look: personaje -> a quién mira (sección LOOK de la partida)
    // Registro de los diálogos: por qué se dice lo que se dice mientras vive un Because (sin ninguno, un guion)
    std::string lineCause_;
    uint32_t loggedTalk_ = 0;  // conversación cuyo principio ya está apuntado
    struct Because {
        GameWorld& w;
        std::string before;
        Because(GameWorld& world, std::string why) : w(world), before(std::move(world.lineCause_)) { w.lineCause_ = std::move(why); }
        ~Because() { w.lineCause_ = std::move(before); }
        Because(const Because&) = delete;
        Because& operator=(const Because&) = delete;
    };
    void noteConversation();
    void endConversation(const char* why);
    void cutTalks(uint32_t speaker, const char* why);  // calla lo que esté diciendo
    std::map<uint32_t, double> chatRest_;  // hasta cuándo no empieza otra charla con alguien (no se guarda)
    std::set<uint32_t> speechIdles_;  // los que están con el gesto de una frase
    bool playerInConversation(uint32_t but) const;  // alguien que no es but le habla al jugador, o tiene sus temas abiertos
    bool atSeat_ = false;              // la vista ya lo ha puesto allí
    float playerSeat_[3] = {0, 0, 0};  // dónde se ha sentado el jugador (se levanta al alejarse de ahí)
    // ---- Sentarse y levantarse (world_seat.cpp)
    static constexpr uint8_t kSitting = 2, kSeated = 3, kStanding = 4;  // sitStep, como GetSitting
    enum class SitGo { kGoing, kDone, kNoSeat };
    struct SeatIdle {  // nodo del árbol IDLE de los muebles
        uint32_t id = 0;
        std::string kf;  // vacío: solo agrupa
        bool endless = false;  // se repite hasta que se quite
        bool stops = false;    // (0x80) si se cumple y nada de dentro vale, no se sigue mirando: no hay gesto
        float rest = 0;        // s hasta que el mismo personaje puede repetirlo
        bool basic = false;    // rama de sentarse, hablar o comer: también sin el ajuste Extra Gestures
        bool loose = false;    // (0x40) suelto: solo se usa por su nombre
        bool hit = false;      // pregunta por el golpe recibido (GetHitLocation)
        bool off = false;      // el de quien está apagado o sin sentido (pregunta GetUnconscious)
        std::vector<std::vector<Condition>> groups;  // cada grupo, sus condiciones unidas por OR
        std::vector<size_t> kids;
    };
    struct SeatAsk { uint32_t who = 0, base = 0; int type = 0, state = 0; };
    std::vector<SeatIdle> seatIdles_;
    SeatAsk seatAsk_;  // por quién se pregunta al árbol, como si ya estuviera en ese estado
    std::map<uint32_t, std::vector<SeatSpot>> spots_;  // por base
    std::map<uint32_t, std::string> lateIdle_;  // gesto de paquete para cuando acabe de sentarse o levantarse
    std::map<uint32_t, double> enterUntil_;  // en una marca de hacer algo de pie: hasta cuándo dura su primer gesto
    // La animación del jugador en marcha, para seguirla al cargar
    struct PlayerAnim {
        std::string idle;
        float at = 0, length = 0;  // por dónde va y lo que dura
        float base[3] = {0, 0, 0}, yaw = 0;
        bool based = false;        // base vale: la lleva la cámara
    } playerAnim_;
    std::map<uint32_t, double> gestureAt_;  // sentado: cuándo empezó su último gesto
    std::map<uint32_t, double> settled_;  // ya estaban en la celda al entrar el jugador (y cuándo): aparecen en su asiento
    std::map<std::pair<uint32_t, uint32_t>, double> noWay_;  // (quién, mueble) al que no hay camino, hasta cuándo
    bool seatPlayer_ = false;     // partida cargada con el jugador sentado: falta decírselo a la vista
    const std::vector<SeatSpot>& spotsOf(uint32_t base);
    bool seatSpot(uint32_t furniture, int place, SeatSpot& out);
    int freePlace(uint32_t furniture, uint32_t who, const float* near = nullptr);
    bool isGate(const RefState& s) const;
    bool reachable(const RefState& a, uint32_t furniture, const SeatSpot& s);
    void loadSeatIdles();
    const SeatIdle* seatIdle(uint32_t who, uint32_t furnitureBase, int type, int state);
    int sitState(uint32_t id, bool bed);
    int furnitureMarker(uint32_t id);
    float gesture(uint32_t id, const std::string& idle, bool keep = false);
    bool seatBusy(const RefState& a) const { return a.sittingOn && (a.sitStep == kSitting || a.sitStep == kStanding); }
    bool beginSit(RefState& a, uint32_t furniture, int place, bool now);
    void requestStand(RefState& a);
    void finishStand(RefState& a);
    void releaseSeat(RefState& a);
    SitGo goSit(RefState& a, uint32_t furniture, float speed, float dt, bool anyOther);
    void runSeats(float dt);
    void showSeated(RefState& s);
    bool sitPlayer(uint32_t furniture);
    int playerPlace(uint32_t furniture);  // el sitio que cogería el jugador, o -1: ocupado, o no es para sentarse
    template <class A> void persistSeats(A& a);  // sección SEAT
    void runIdles(uint32_t id, const Package& p, float dt);
    void startPackageIdle(uint32_t actor, const Package* old, const Package* now);
    struct Talk {
        uint32_t speaker = 0, target = 0, topic = 0, info = 0;
        size_t response = 0;
        float left = 0;
        std::string voiceSuffix;  // solo durante la reproducción, se reconstruye al cargar
        // Charla entre personajes: entera desde el principio (converse), con lo que queda por decir
        struct Line {
            uint32_t speaker = 0, target = 0, topic = 0, info = 0;
            template <class A>
            void persist(A& a);
        };
        bool scene = false;
        std::vector<Line> rest;
        template <class A>
        void persist(A& a);
    };
    std::vector<Talk> paused_;  // charlas entre personajes que el jugador ha interrumpido (sección PAUS)
    void pauseScene(uint32_t actor);
    void runPaused(float dt);
    template <class A> void persistPaused(A& a);
    void logLine(const Talk& t, size_t of);
    template <class A>
    void persist(A& a);
    static uint64_t refHash(RefState& s);
    void fillBase(RefState& s);   // lo que sale de la base: guion, nombre, facciones, paquetes...
    const Destruction& destruction(uint32_t base);
    void burnObjects(float dt);                      // lo que arde sigue perdiendo salud
    std::map<uint32_t, Destruction> destructions_;   // por objeto base
    std::map<uint32_t, uint32_t> burning_;           // roto a medias y a la vista -> quién le dio
    float burnTimer_ = 0;
    void syncView(const std::vector<uint32_t>& refs);  // le dice a la vista lo que ya no está como en el ESM
    std::set<uint32_t> hiddenAway_;  // escondidas en la vista solo por estar en otra parte: al volver, se enseñan
    void hideAway(uint32_t id);
    // Dónde está cada cosa (ver game_world.cpp)
    static constexpr int kAreaRadius = 2;  // celdas exteriores alrededor del jugador que están en marcha
    uint32_t worldOfCell(uint32_t cell);
    void setCell(RefState& s, uint32_t cell);
    uint32_t cellAt(uint32_t world, float x, float y);
    uint32_t cellOf(const RefState& s);
    bool here(const RefState& s) const;                         // en la celda (o la zona exterior) del jugador
    bool sameSpace(const RefState& a, const RefState& b) const;  // misma celda interior o mismo mundo
    uint32_t spaceOf(const RefState& s) const { return s.world ? s.world : s.cell; }
    void fixPlayerCell();
    struct DoorLink { uint32_t door = 0, other = 0, space = 0, toSpace = 0; bool avoided = false; };  // avoided: «uso mínimo» en su DOOR
    const std::map<uint32_t, std::vector<DoorLink>>& doorGraph();
    uint32_t doorBetween(uint32_t start, uint32_t goal, const float from[3]);
    uint32_t doorBetween(uint32_t start, uint32_t goal, const float from[3], bool sealed);  // sealed: también las que no se abren
    // Puertas que hay que cruzar para ir andando de un sitio a otro por el camino más corto, como el que señala el original:
    // cuenta lo que se anda entre puerta y puerta, y rodea las cerradas sin llave si puede. Vacío: el mismo sitio o no hay camino
    const std::vector<uint32_t>& doorRoute(uint32_t start, uint32_t goal, const float from[3]);
    struct Routes { uint32_t start = 0; float from[3] = {0, 0, 0}; double at = -1; std::map<uint32_t, std::vector<uint32_t>> to; } routes_;  // las de este fotograma
    std::map<uint32_t, std::vector<DoorLink>> doorGraph_;
    std::unordered_map<uint32_t, uint32_t> cellWorld_;
    std::map<uint32_t, std::shared_ptr<const Worldspace>> worlds_;
    std::vector<uint32_t> reading_;       // ref() en curso
    std::set<uint32_t> notRefs_;
    std::vector<uint32_t> hereRefs_;  // todas las de la celda o zona del jugador
    // Compañeros (companions.cpp): objeto que va a buscar un personaje (paquete de buscar por tipo, Dogmeat)
    std::map<uint32_t, uint32_t> fetching_;
    std::map<uint32_t, uint32_t> waiting_;  // Wait: personaje -> paquete en el que espera
    template <class A> void persistCompanions(A& a);  // sección CMPN de la partida
    uint32_t findItem(const RefState& a, const Package& p);
    void fetchArrived(uint32_t actor);
    uint32_t areaWorld_ = 0;

    RefState* ref(uint32_t id);
    const RefState& player() const { return refs_.at(QuestRuntime::kPlayerRef); }
    RefState& player() { return refs_[QuestRuntime::kPlayerRef]; }
    void enterCell(uint32_t cell);
    bool say(uint32_t speaker, uint32_t target, uint32_t topic, uint32_t info = 0);  // info: la ya elegida con infoFor
    void voicePath(SpeechLine& line, uint32_t voice, int number) const;
    bool converse(uint32_t speaker, uint32_t target, uint32_t topic);
    void runInfoResults(const DialogInfo& in, uint32_t who);
    bool playLine(const Talk& t);
    void startLine(Talk& t);
    void finishTalk(const Talk& t);
    const std::vector<uint32_t>& orderedInfos(uint32_t topic);
    bool infoUsable(const DialogInfo& in, uint32_t speaker, uint32_t target);
    void markSaid(const DialogInfo& in, uint32_t speaker);
    const QuestObjective* objective(uint32_t quest, uint32_t index) const;  // nullptr si la misión no lo tiene
    void showMessage(uint32_t mesg, const std::vector<double>& args = {});
    void openMenu(const MessageBox& m);
    // Terminales (TERM): menú con las opciones visibles; cada una corre su guion, enseña su texto, añade su nota
    // o abre otro terminal. La última opción sale.
    struct TermItem {
        std::string text, result;
        uint8_t flags = 0, index = 0;       // index: cuál es del menú, contando las que no se ven
        uint32_t note = 0, submenu = 0;
        ScriptCode script;
        std::vector<Condition> conditions;
    };
    void runTalks(float dt, uint32_t only);  // only: solo las frases de ese personaje (0: todas)
    uint32_t noteNow_ = 0;                   // holocinta que suena
    std::string noteSuffix_;                 // su frase de ahora
    bool pipBoyOpen_ = false;
    bool openTerminal(uint32_t ref, uint32_t term, const std::string& shown = std::string());
    bool readTerminal(uint32_t term, MessageBox& m, std::vector<TermItem>& all);  // el título, el texto y todas las opciones
    // Lo que se lee en la pantalla al elegir una opción (una nota, un texto largo), con «Back» para volver al menú
    void showTerminalPage(uint32_t note, const std::string& title, const std::string& text);
    std::string noteText(uint32_t note);     // de una nota de texto; vacío si es un sonido o una imagen
    bool termPage_ = false;
    uint32_t termRef_ = 0, termBase_ = 0;
    std::vector<TermItem> termItems_;   // las visibles, en el orden de los botones
    std::vector<uint32_t> termPath_;    // los menús de los que se viene, para volver
    bool termBack_ = false;             // el guion de la opción ha pedido volver (ForceTerminalBack)
    void moveTo(uint32_t who, uint32_t marker, const float offset[3]);
    const Package* package(uint32_t id);
    // "El objetivo" en las condiciones de un paquete: la referencia a la que apunta
    static uint32_t packageTarget(const Package& p) { return p.targetType == 0 ? p.target : 0; }
    void evaluatePackage(uint32_t actor, bool periodic = false);
    bool chatPackage(uint32_t pack);
    void packageLine(uint32_t actor, uint32_t topic);
    bool packageConditions(uint32_t actor, const Package& p);
    struct UseBox { float mid[3], half[3], scale; };  // OBND, en los ejes del modelo; half[0] < 0: no tiene
    const UseBox& useBox(uint32_t id);
    std::map<uint32_t, UseBox> useBox_;
    float bodyRadius(uint32_t base);  // medio ancho de una criatura (OBND)
    std::map<uint32_t, float> bodyRadius_;
    // Hueco de una puerta en planta, en sus ejes (OBND): mínimos y máximos en X e Y. false si no trae medidas.
    bool doorBounds(uint32_t base, std::array<float, 4>& out);
    std::map<uint32_t, std::array<float, 4>> doorBounds_;
    // Daño a algo que se rompe: pasa por sus etapas (explosión, fuego, modelo roto y su guion)
    void damageObject(uint32_t ref, float damage, uint32_t by = 0);
    void repairObject(uint32_t ref);                 // ClearDestruction
    void shotThrough(const float from[3], const float to[3], uint32_t attacker, uint32_t weapon) override;
    void fillModelBox(RefState& s);
    void objectBlast(uint32_t ref, uint32_t base, uint32_t owner, float damage) override;
    void mineGone(uint32_t ref) override;
    uint32_t mineLaid(uint32_t weapon, const float pos[3]) override;
    void useWeaponAt(uint32_t actor, uint32_t weapon, uint32_t target, int shots);
    void objectHit(uint32_t ref, uint32_t attacker, uint32_t weapon) override;
    bool inScene(uint32_t actor);
    void runPackages(float dt);
    // ---- Mundo en marcha (src/world/world_sim.cpp)
    // Lo que las funciones de guion cambian y no es de una referencia cargada. Se guarda entero.
    struct Extras {
        std::set<uint32_t> noAi;  // SetActorsAI 0 (sección NOAI)
        std::set<uint32_t> unconscious, teammates, ghosts, deleted, questItems, destroyed, pickedLocks, alarmed;
        std::map<uint32_t, bool> essential;
        std::map<uint32_t, int> mapMarkers, disposition, itemValue;
        std::map<uint32_t, uint32_t> owner, merchantBox, combatStyle;
        std::map<uint32_t, std::string> names;
        std::map<std::pair<uint32_t, uint32_t>, uint32_t> carried;  // (dueño, objeto) -> referencia
        std::map<uint32_t, std::map<uint32_t, int>> relations;  // facción -> otra -> trato (SetEnemy, SetAlly)
        std::map<uint32_t, float> objectHealth;      // lo que le queda a lo que se puede romper
        std::map<uint32_t, std::set<uint32_t>> inTrigger;  // disparador -> personajes que están dentro
        std::map<uint32_t, double> cellLeft;         // celda -> día en que la dejó el jugador
        std::map<uint32_t, bool> zoneRespawns;
        bool canTravel = true, powerArmor = false, forceSneak = false;
        double sleepHours = 0;
        std::map<uint32_t, uint32_t> cellImageSpace;  // celda -> IMGS (SetCellImageSpace)
        std::set<uint32_t> navOff;                    // mallas de navegación apagadas (DisableNavMesh)
        bool lodApocalypse = false;
        std::map<std::pair<uint32_t, uint32_t>, double> saidToday;  // (personaje, INFO "una vez al día") -> cuándo
        std::set<uint32_t> jammed, hacked, failedSpeech;  // cerraduras y terminales inservibles; pirateados; retos fallados
        std::map<uint32_t, int> broadcast;           // emisora -> emite o no (SetBroadcastState)
        std::map<uint32_t, std::pair<int, float>> dropped;  // lo que ha soltado el jugador: cuántos y en qué estado
        // Mapa local: lo visto de cada sitio (mundo o interior), por celdas de 16 x 16 cuadros (una máscara por fila)
        std::map<uint32_t, std::map<uint32_t, std::vector<uint16_t>>> seen;
        uint32_t markerSpace = 0;                    // marcador del jugador: mundo o interior (0: no hay)
        float markerPos[3] = {0, 0, 0};
        uint32_t guestCell = 0;                      // celda donde una partida de antes dejó encerrado al jugador
        uint32_t station = 0, outsideWorld = 0;      // radio; último sitio del exterior donde ha estado
        float outsidePos[3] = {0, 0, 0};
        // Por dónde va la conversación de cada emisora (por su base: los dos emisores de una emisora son la misma). Al
        // cortarla (apagar, sin señal, cargar) sigue después desde ahí: GNR cuenta las canciones de cada tanda y solo pone
        // música si la anterior acabó, así que empezando otra vez se quedaba en las noticias para siempre
        struct OnAir {
            uint32_t info = 0, response = 0;
            std::vector<uint32_t> next;              // temas con los que sigue
            template <class A>
            void persist(A& a) { io(a, info, response, next); }
        };
        std::map<uint32_t, OnAir> onAir;             // sección RADI de la partida
        template <class A>
        void persist(A& a);
    } x_;
    // Sistemas del jugador (world_player.cpp)
    bool tryTerminal(uint32_t id);
    bool isBed(uint32_t base);
    uint32_t bed_ = 0;  // la última en la que se ha acostado: al despertar corre su guion (passTime)
    void rewardKill(uint32_t id, uint32_t killer);
    void runPlayer(float dt);
    int speechChance(const DialogInfo& in);
    // from: el tema del que se viene en una charla entre personajes; before: lo ya dicho en ella, que no se repite
    uint32_t infoFor(uint32_t topic, uint32_t speaker, uint32_t target, uint32_t from = 0,
                     const std::vector<Talk::Line>* before = nullptr);
    std::string challengeTag(const DialogInfo& in);
    bool speechFails(uint32_t speaker, uint32_t info);
    struct Emitter { uint32_t ref = 0, at = 0; float range = 0; int type = 0; };  // XRDO
    struct Radio {
        float left = 0, check = 10;
        bool lost = false;
        bool playing = false;         // la frase por la que va está sonando (si no, hay que ponerla)
    } radio_;
    Extras::OnAir& onAir();                      // la de la emisora que se oye
    void readStations();
    float signalOf(const Emitter& e);
    void radioTopic(uint32_t ref, uint32_t topic);
    void radioRound();
    bool radioPick(uint32_t topic);
    void radioLine();
    void runRadio(float dt);
    void friendLine(const Friend& f);
    static uint32_t friendStation(const Friend& f) { return 0xFE000000u | (f.id & 0xFFFFFF); }  // ni del ESM ni de PlaceAtMe
    bool hasMap(uint32_t world);                 // tiene dibujo propio para el Pip-Boy (ICON)
    std::map<uint32_t, bool> hasMap_;
    std::vector<Friend> friends_;
    uint32_t friendTuned_ = 0;                   // emisora de un amigo que se oye en vez de x_.station
    std::vector<Emitter> emitters_;
    bool stationsRead_ = false;
    // Radios del mundo: activadores con emisora (RNAM; encendidos = open, que se guarda; activarlos los
    // enciende o apaga) y las que un guion le pone a un personaje (SetNPCRadio). Se oye la del Pip-Boy o, si
    // está apagado, la radio encendida más cercana, desde donde está.
    uint32_t radioStationOf(uint32_t base);              // RNAM del ACTI (0: no es una radio)
    uint32_t stationRef(uint32_t station);               // el emisor que mejor llega de esa emisora (TACT o ref)
    uint32_t worldRadio(uint32_t& from);                 // emisora de la radio encendida más cercana; from: ella
    std::unordered_map<uint32_t, uint32_t> mineItem_;    // PROJ -> WEAP
    std::unordered_map<uint32_t, uint32_t> radioBase_;   // ACTI -> RNAM
    // Lavabos, retretes, fuentes, bocas de riego: ACTI con agua (WNAM) que se bebe al activarlo (sonido: VNAM)
    uint32_t drinkWaterOf(uint32_t base, uint32_t* sound = nullptr);
    bool drinkFrom(uint32_t id);
    std::unordered_map<uint32_t, std::pair<uint32_t, uint32_t>> drinkBase_;  // ACTI -> WNAM, VNAM
    std::unordered_map<uint32_t, uint32_t> npcRadio_;    // personaje -> emisora (SetNPCRadio)
    uint32_t listen_ = 0, radioFrom_ = 0;                // emisora que suena ahora y la radio del mundo (0: Pip-Boy)
    std::unordered_map<uint32_t, std::pair<float, float>> radiation_;  // marca -> rads/s, radio
    // AddFormToFormList (los DLC añaden sus objetos a las listas del juego base): lista -> lo añadido.
    // Aún no va en la partida guardada: los guiones de los DLC lo vuelven a hacer al cargar si su variable lo pide.
    float playerTimer_ = 0, effectSeconds_ = 0;
    double radsNow_ = 0;
    std::mt19937 dice_{4177};
    struct Roam {
        float goal[3] = {0, 0, 0};
        float wait = 0;
        bool going = false;
        uint32_t at = 0;        // patrulla: marcador; si no, mueble en el que va a sentarse
        bool back = false;      // patrulla: de vuelta hacia el primer marcador
        bool there = false;     // ya está en él, y ha hecho lo que se hace allí
        float idle = 0;         // en un marcador de gestos: lo que queda del que está haciendo
        int nth = -1;           // y cuál es (los que van en orden)
        bool posing = false;    // con uno de esos gestos puesto
        uint32_t last = 0;      // sandbox: lo último que ha usado, que no repite enseguida
        // Sandbox: cuántas veces ha elegido otra cosa desde la última de cada clase (mueble, marcador, pasear). Pesa al elegir
        int since[3] = {128, 128, 128};
    };
    std::unordered_map<uint32_t, Roam> roam_;       // pasear y patrullar; se guarda por qué marcador va cada uno
    // Lo que se hace en un marcador de patrulla (REFR: XPRD, INAM, SCHR, TNAM)
    struct PatrolStop { float wait = 0; std::string idle; ScriptCode script; uint32_t topic = 0; };
    std::unordered_map<uint32_t, PatrolStop> patrolStops_;
    const PatrolStop& patrolStop(uint32_t marker);
    // Marcador de gestos (IDLM): un sitio en el que ponerse a hacer algo (apoyarse, barrer, mirar alrededor)
    struct IdleSpot { uint8_t flags = 0; std::vector<uint32_t> idles; };  // flags: 1 en orden (si no, al azar), 4 una sola vez
    std::unordered_map<uint32_t, IdleSpot> idleSpots_;
    const IdleSpot& idleSpot(uint32_t base);
    struct IdleNode { uint32_t parent = 0; bool endless = false; std::vector<std::vector<Condition>> groups; };
    std::unordered_map<uint32_t, IdleNode> idleNodes_;
    bool idleAllowed(uint32_t idle, uint32_t who, bool* endless = nullptr);  // sus condiciones y las de sus padres en el árbol
    bool spotGesture(uint32_t id, const RefState& marker, Roam& r, float dt);  // el siguiente gesto, si toca. false: ninguno le vale
    void dropSpot(uint32_t id);  // deja el gesto del marcador en el que estaba
    bool goSpot(RefState& a, const RefState& marker, float speed, float dt, bool& there);
    bool mayUse(const RefState& a, uint32_t thing);
    uint32_t bedFor(RefState& a, const Package& p);  // 0: no hay
    bool wanderPoint(RefState& a, const float c[3], float radius, Roam& r);
    bool pickSandbox(RefState& a, const Package& p, const float c[3], float radius, Roam& r);
    std::vector<uint32_t> patrolPath(const RefState& a, const Package& p, int& loop);  // loop: a cuál vuelve el último (-1: a ninguno)
    bool patrol(RefState& a, const Package& p, float dt);
    void patrolAway(uint32_t id, const Package& p);  // la acaba lejos del jugador
    std::set<uint32_t> away_;                       // personajes con paquete fuera de la zona del jugador
    float awayTimer_ = 0, slowTimer_ = 0;
    std::unordered_map<uint32_t, float> awayFor_;   // cuánto llevan con el paquete de ahora
    std::map<uint32_t, std::vector<uint32_t>> actorsOf_;  // sitio -> persistentes con algún paquete en él
    bool actorsIndexed_ = false;
    std::unordered_map<uint32_t, double> animUntil_;
    std::unordered_map<uint32_t, int> animPlays_;  // y qué grupo es (2: un gesto, SpecialIdle)
    std::unordered_map<uint32_t, std::string> lastIdle_;    // el último gesto de cada uno (IsLastIdlePlayed)
    // El último PlayGroup de cada objeto y cuándo empezó: se le pide otra vez a la vista al montarlo (syncView), si
    // aún no lo tenía o se ha vuelto a la celda, y se guarda en la partida (sección ANIM). El portón de Megatón,
    // abierto, lo pide su OnLoad nada más volver al Yermo.
    std::map<uint32_t, std::pair<int, double>> animGroups_;
    // ¿Suena algo en un objeto (group < 0) o ese grupo? Desde que se carga hasta su primer PlayGroup, su reposo.
    bool animPlaying(uint32_t id, int group);
    std::unordered_map<uint32_t, int> restGroups_;  // el reposo de cada base (view_.restGroup)
    void showGroup(uint32_t id);  // se lo pide a la vista y apunta hasta cuándo dura
    bool sneaking_ = false;
    // Vídeos pedidos mientras suena otro (el final los encadena todos de golpe), y salir al acabarlos
    std::vector<std::string> videoQueue_;
    std::map<uint32_t, double> imageOn_;  // efectos de imagen en marcha -> hasta cuándo (time_; infinito: sin fin)
    bool videoPlaying_ = false, exitAfterVideos_ = false;
    void nextVideo();
    PlayerEnv env_;
    bool sfxFade_ = false, sfxFadeOut_ = false;
    float sfxFadeSeconds_ = 0;
    float quiet_ = 0;  // segundos con una conversación abierta en la que nadie dice nada
    bool sleeping_ = false;
    bool scheduleOk(const Package& p) { return scheduleOk(p, hour()); }
    bool scheduleOk(const Package& p, double atHour);
    // Cerraduras y quién las maneja (world_doors.cpp)
    uint32_t lockRef(uint32_t id);  // la referencia que lleva la cerradura: ella o la otra hoja de la puerta
    std::vector<uint32_t> loadDoorsOf(uint32_t cell);
    std::vector<uint32_t> doorsKeptBy(uint32_t actor, uint32_t cell);
    void keepDoors(uint32_t actor, uint32_t cell, bool lock, bool force);
    void packageDoors(uint32_t actor, const Package* old, const Package* now);
    uint32_t packageCell(uint32_t actor, const Package& p);
    void keeperDay(uint32_t actor);
    void updateKeepers(bool arriving);
    bool staysForPlayer(uint32_t actor, uint32_t pick);
    void freeTrappedPlayer();
    std::vector<uint32_t> keepers_;  // persistentes con algún paquete que abre o cierra puertas
    int keeperHour_ = -1;
    bool arriving_ = false, oldLocks_ = false;  // el jugador está entrando; partida de antes de compartir cerraduras
    void indexActors();
    void settleArrivals(uint32_t space);
    bool eatSeat(RefState& a, const Package& p, const float c[3], float radius, Roam& r);
    void barTalk();
    // ---- Gestos por su cuenta: hablar, escuchar, comer, estar sentado (world_manners.cpp)
    struct MannerAsk {
        uint32_t who = 0, item = 0;  // item: lo que come, bebe o coge
        bool talk = false, eat = false, cower = false, grab = false;
        int hit = -1, level = 0;     // dónde le acaban de dar; a qué altura está lo que coge (0: en el suelo)
    };
    MannerAsk mannerAsk_;  // por quién se pregunta al árbol, y qué está haciendo
    struct Manner {
        bool mine = false, talk = false;  // el gesto puesto es de aquí, y de una charla
        bool off = false;                 // el de estar apagado
        uint32_t item = 0;                // lo que come
        double bite = 0;                  // cuándo toca el siguiente bocado
    };
    std::map<uint32_t, Manner> manners_;
    std::set<uint32_t> mannerNow_;  // acaba de empezar una frase suya o a él: les toca otro gesto
    std::map<uint32_t, double> gestureUntil_;  // hasta cuándo dura el gesto de cada uno, lo haya puesto quien lo haya puesto
    std::map<std::pair<uint32_t, uint32_t>, double> idleRest_;  // (personaje, IDLE): desde cuándo puede repetirlo
    std::map<std::string, bool> endlessIdles_;
    std::map<uint32_t, std::vector<uint32_t>> formLists_;  // FLST, tal como vienen en los datos
    bool formIs(uint32_t form, uint32_t what);  // es ese, o uno de esa lista
    bool endlessIdle(const std::string& idle);
    uint32_t talkingWith(uint32_t id);  // con quién está en una conversación, o 0
    bool lineIdle(uint32_t idle, uint32_t who, uint32_t other);  // el gesto de la frase, si se cumplen sus condiciones
    std::map<std::string, std::vector<size_t>> idleRoots_;  // carpeta del esqueleto -> las ramas de su árbol, en orden
    const std::vector<size_t>& idleRootsOf(uint32_t id);
    const SeatIdle* pickManner(const MannerAsk& ask, uint32_t other);
    bool grabbed(uint32_t id);
    void fightManner(uint32_t id, const RefState& a);
    std::map<uint32_t, double> grabUntil_;  // cogiendo algo, hasta cuándo
    std::map<uint32_t, double> fightNext_;  // peleando: cuándo vuelve a mirar si amenaza
    uint32_t mealOf(uint32_t id, const Package& p);
    void runManner(uint32_t id, bool now);  // now: empieza una frase, elige otro aunque esté con uno
    void runManners();
    uint32_t barTalk_ = 0, askedBar_ = 0;  // a quién se le habla en la barra, y a quién se le ha mirado ya. No se guarda
    bool flee(RefState& a, const Package& p, float dt);
    std::set<uint32_t> goBack_;  // ha peleado con su viaje ya hecho: vuelve a donde estaba (no se guarda)
    bool comeBack(RefState& a, const Package& p, float dt);
    bool packagePlace(RefState& a, const Package& p, uint32_t& cell, float pos[3], float& radius);
    bool settle(uint32_t id);       // lo pone donde lo tendría su paquete
    bool crossAway(uint32_t id);  // el siguiente paso de un viaje largo, sin que nadie lo vea
    void runAway(float dt);
    bool roam(RefState& a, const Package& p, float dt);  // true: se ocupa él de moverlo
    std::vector<uint32_t> followers();
    void bringFollowers(const std::vector<uint32_t>& who);
    void catchUp(uint32_t id);
    void maybeReset(const std::vector<uint32_t>& refs);
    void respawn(uint32_t id);
    void discoverMarkers();
    void readMarker(uint32_t ref, MapMarker& out);
    std::unordered_map<uint32_t, std::map<uint32_t, int>> factionRelations_;  // FACT XNAM
    std::map<uint32_t, std::vector<uint32_t>> markersOf_;  // mundo -> marcadores
    uint32_t northCell_ = 0;
    float north_ = 0;
    struct MapSpace { uint32_t root = 0; float scale = 1, x = 0, y = 0; };
    std::unordered_map<uint32_t, MapSpace> mapSpaces_;
    const MapSpace& mapSpace(uint32_t world);           // en qué mapa sale un mundo y cómo cae sobre él
    void onMap(uint32_t world, float pos[3]);           // de coordenadas del mundo a las de su mapa
    uint32_t zoneOf(const RefState& s);
    bool take(uint32_t id);
    bool visitActivate(uint32_t id);
    // campaign.cpp. El invitado:
    bool partyUsable(uint32_t id);
    bool partyAct(uint32_t id);
    void closeShared();
    void tickShared();
    bool pressShared(int index);
    f3net::Pieces menuIn_;
    MessageBox shared_;                                 // lo que pregunta la partida del anfitrión
    uint32_t sharedId_ = 0, sharedSeen_ = 0;
    bool sharedOn_ = false;                             // se tiene delante
    double doorAsked_ = -100;
    // El anfitrión:
    bool sharing() const;                               // el menú abierto es de todos
    bool shopForGuest(uint32_t merchant);
    void tellParty(float dt);
    f3net::PartyQuest questNow(uint32_t quest) const;
    std::map<uint32_t, std::vector<uint8_t>> questTold_;
    uint32_t menuId_ = 0, menuTold_ = 0;
    float questLeft_ = 0;
    int talkSeat_ = -1;                                 // quién ha empezado la conversación (-1: el anfitrión)
    // friend_use.cpp. El invitado:
    struct Asked { uint32_t ref = 0; double at = 0; } waits_;  // la puerta o el ordenador del que espera respuesta
    bool termDeeper_ = false;                           // su pantalla tiene «Back»: el camino lo lleva el anfitrión
    bool visitDoor(uint32_t id);
    bool visitTerminal(uint32_t id);
    bool visitUse(uint32_t id);
    void askHost(const f3net::Use& u);
    void visitPress(int index);
    void visitScreen(const f3net::Use& u);
    void visitScreenOff();
    void tickAsked();
    // El anfitrión:
    struct GuestTerm { uint32_t ref = 0, base = 0; std::vector<uint32_t> path; } guestTerms_[f3net::kGuests];  // la pantalla que ve el invitado. base 0: cerrado
    int guestSeat_ = 0;
    GuestTerm& guestTerm() { return guestTerms_[guestSeat_]; }
    bool guestTold_ = false;                            // y le han sacado una caja a él
    uint32_t guestActs_ = 0;                            // lo que está usando el invitado, mientras corren sus guiones: aquí no se abre ningún menú
    void tellLock(uint32_t ref);                        // ha cambiado esa cerradura
    void guestScreen(f3net::Use::View view, uint32_t from = 0, uint8_t line = 0);
    void guestChooses(const f3net::Use& u, bool busy);
    void asBusy(uint32_t ref);
    std::vector<uint32_t> shopLines_;                   // las INFO cuyo guion abre el comercio
    bool shopLinesRead_ = false;
    std::unordered_map<uint32_t, std::pair<double, bool>> sellsSeen_;  // sells(), de visita: hasta cuándo vale lo mirado
    bool tryLock(uint32_t id);
    bool loot(uint32_t id);
    void addHere(uint32_t id);
    // Objetos con guion que lleva alguien: cada uno tiene una referencia de mentira (variables del guion)
    uint32_t carriedRef(uint32_t owner, uint32_t item, bool make);
    void runCarried();  // GameMode de los del jugador
    uint32_t voiceRef_ = 0;  // quien habla por la holocinta
    uint32_t scriptOf(uint32_t base);
    std::unordered_map<uint32_t, uint32_t> scriptOf_;
    // Funciones de guion que no están en call() (src/world/world_funcs.cpp). false: no la conoce.
    bool callMore(const std::string& f, const ScriptCall& c, uint32_t t, RefState* T, double& out);
    friend struct WorldFuncs;
    void setFullName(uint32_t id, uint32_t mesg);   // SetActorFullName, SetCellFullName
    std::unordered_map<uint32_t, uint32_t> killedBy_;  // quién mató a quién (IsKiller); no se guarda
    std::vector<uint32_t> justDied_;  // muertos en mitad de un guion: su OnDeath corre cuando ese acabe
    void runTriggers();
    bool defaultActivate(uint32_t ref);
    void setOpen(uint32_t ref, bool open);
    void unsupported(const std::string& f, const ScriptCall& c);
    void setEnabled(uint32_t ref, bool on);
    void refreshEnabled(uint32_t ref);
    bool computeEnabled(RefState& s);
    void packageArrived(uint32_t actor, const Package& p);
    // ---- Andar por las mallas de navegación. No se guarda: se vuelve a calcular.
    struct Walker {
        std::vector<NavPoint> pts;
        size_t next = 0;
        float goal[3] = {0, 0, 0};
        bool planned = false;   // hay camino calculado para goal
        bool found = false;     // por la malla (si no, en línea recta)
        bool complete = false;  // llega hasta goal
        float retry = 0;        // segundos hasta poder calcular otro
        float speed = 0;        // a la que anda ahora (para la animación)
        float waited = 0;       // parado sin poder llegar
        bool shore = false;     // lo que falta es agua, y no sabe nadar
        bool sunkGoal = false;  // y goal está en lo hondo
        bool ashore = false;    // ya está en la orilla (navStep)
    };
    std::unordered_map<uint32_t, Walker> walkers_;
    float stepDt_ = 0;          // lo que dura este paso
    int plansLeft_ = 0;         // caminos que se pueden calcular todavía en este paso
    std::unique_ptr<NavWorld> nav_;
    NavWorld& nav();
    float cellWater(uint32_t cell, const float p[3]);  // NavMesh::kDry: no tiene
    std::vector<uint32_t> navCells(uint32_t world, uint32_t cell, const float p[3]);
    // Sigue (o calcula) el camino hacia goal. false si no hay malla.
    bool plan(uint32_t id, Walker& w, const float from[3], const float goal[3]);
    // Un paso hacia goal. Devuelve lo que falta por andar (0: no puede acercarse más).
    float walkStep(RefState& a, const float goal[3], float arrive, float speed, float dt);
    void stopWalking(uint32_t id);
    // A cuánto se quedan dos cuerpos para no meterse uno en otro, y si ese está de pie en medio
    float apart(const RefState& a, const RefState& b);
    bool inTheWay(const RefState& a, uint32_t other);
    void stepAside(RefState& a, const Walker& w, float yaw, float speed, float dt);
    bool placeTaken(const RefState& a, const float goal[3]);  // hay otro parado allí, y ya está a su lado
    void openDoorsAhead(const RefState& a);         // las que cruza su camino, no las que solo tiene cerca
    bool pathCrosses(const Walker& w, const RefState& a, const RefState& door);
    void passDoor(uint32_t actor, uint32_t door);   // un personaje cruza una puerta con destino
    std::vector<uint32_t> doors_;                   // puertas sin destino de la zona
    bool packageGoal(RefState& a, const Package& p, float out[3], uint32_t& goalRef);
    static float talkReach(const Package& p) { return std::max(150.0f, std::min(p.targetDist, 400.0f)); }
    bool inTalkPlace(const RefState& a, const Package& p);  // el objetivo está donde pide su PLD2
    uint32_t cellToReach(const RefState& a, const Package& p);  // interior (o mundo) al que manda el paquete, si aún no está
    void openHookMenu(GameMenu menu, int arg, const std::string& title, const std::string& text);
    uint32_t placeAtMe(uint32_t at, uint32_t base, int count);
    uint32_t greetingTopic();
    uint32_t helloTopic();  // el saludo entre personajes
    uint32_t goodbyeTopic();
    bool openTopicMenu(uint32_t speaker);
    bool speakerSpecific(const DialogInfo& in);
    uint32_t speaksThrough(uint32_t speaker);
    std::string name(uint32_t id) const;
    void log(const std::string& s) { view_.log(s); }

    const EsmFile& esm_;
    const QuestDb& db_;
    GameView& view_;
    QuestRuntime rt_;
    std::unordered_map<uint32_t, RefState> refs_;
    std::vector<uint32_t> scripted_;  // referencias con guion de la celda del jugador
    std::vector<Talk> talks_;
    // SayTo / Say de un guion a quien está hablando con el jugador: la dice en cuanto acaba la conversación. Si se
    // perdiera, no correría su guion de resultado, y hay escenas que esperan a eso para seguir (CG02IntroSurprise).
    // No va en la partida: mientras haya alguna, no se guarda (canSave).
    struct WaitingLine {
        uint32_t speaker = 0, target = 0, topic = 0;
        float left = 60;  // segundos hasta darla por perdida
    };
    std::vector<WaitingLine> waitingLines_;
    void scriptSay(uint32_t speaker, uint32_t target, uint32_t topic);
    void runWaitingLines(float dt);
    void rescueZeta();
    std::set<uint32_t> said_;         // INFO "di una vez" ya dichas
    std::unordered_map<uint32_t, std::vector<uint32_t>> ordered_;
    MessageBox menu_;
    std::set<std::string> origamiFound_;  // sección ORIG de la partida
    int kitsGiven_ = 0;                   // sección KITS
    int clueAt_ = 0;                      // la pista por la que va Trastorillo. No se guarda: al cargar, por la primera que falte
    int nextClue() const;
    float wandererWait_ = 0;              // hasta que vuelva a decir algo
    WandererState wandererState() const;
    WhaleFlight whale_;
    WhaleSecret whaleSecret_;             // sección WHAL
    WhaleSecret whaleNumbers_;            // las del vuelo de ahora
    WhaleSecret whaleTaken_;              // de visita: lo que el invitado se lleva a su partida
    int whaleGuess_ = -1;                 // la cifra que ha dicho el jugador, hasta que diga la de su amigo
    float whaleWait_ = 0;
    bool friendDrunk_[f3net::kGuests] = {}, toast_ = false;  // toast_: a los dos les hace efecto y han estado juntos
    int saidDrunk_ = 0;                   // de visita: lo último que se le ha contado al anfitrión
    void whaleComes(const f3net::SceneNews& n, bool host);
    void runWhale(float dt);
    void openMuseum();                    // la trampilla se ve desde que se sabe dónde está
    void placeWanderer();
    bool wandererSays(uint32_t info, uint32_t speaker);
    void answerWanderer(uint32_t who);
    void wandererSaid(uint32_t info);
    void runWanderer(float dt);
    std::function<void(int)> answer_;                 // de ask()
    struct HeldHook { GameMenu menu; int arg; std::string title, text; };
    std::vector<HeldHook> heldHooks_;    // menús del personaje pedidos con otro abierto (Intense Training, al subir de nivel)
    std::vector<MessageBox> heldMenus_;  // avisos llegados en mitad de una conversación: al acabarla
    std::vector<uint32_t> menuTopics_;  // opciones de diálogo (kDialogue): tema de cada botón
    uint32_t menuSpeaker_ = 0;
    int button_ = -1;                   // GetButtonPressed: último botón pulsado, una sola vez
    // De quién es el botón: la referencia que enseñó el mensaje, o su guion si no hay (misiones) o está creada en marcha
    const ScriptCode* asked_ = nullptr;
    uint32_t askedBy_ = 0;
    static uint32_t askerOf(const ScriptCall& c) { return (c.target >> 24) == 0xFF ? 0 : c.target; }
    bool controls_ = true;
    std::string playerName_;  // el que se escribe en CG00 (vacío: aún no tiene)
    std::string expandText(const std::string& s) const;  // &PCName; y compañía
    void itemNotice(const char* verb, uint32_t item, int n);
    bool pipBoyControls_ = true, fightControls_ = true;  // DisablePlayerControls con argumentos
    float playerLook_ = 0;
    bool playerLookSet_ = false;
    bool activateControls_ = true;  // no se guarda: al cargar se puede activar
    bool female_ = false;
    bool cellReady_ = true;
    bool restoring_ = false;    // la próxima entrada en la celda es de una partida cargada
    bool replayTalks_ = false;  // partida cargada a media frase: se vuelve a decir
    bool autosavePending_ = false;
    bool visiting_ = false;
    int making_ = -1;                                 // por qué menú va makeHero; -1: por ninguno
    void runMaking();
    enum { kSkipNo, kSkipStart, kSkipStory, kSkipAsked, kSkipWait, kSkipMake };
    int skip_ = kSkipNo;
    bool untold_ = false;                             // las etapas del Refugio, sin vídeos, menús ni avisos
    bool mutedCall(const std::string& f, uint32_t target) const;
    void runSkip();
    uint32_t loads_ = 0;
    void tickVisit(float dt);
    uint32_t hourGlob_ = 0, dayGlob_ = 0, monthGlob_ = 0, yearGlob_ = 0, daysGlob_ = 0, scaleGlob_ = 0;
    uint32_t enteredCell_ = 0;
    std::map<std::string, int> unsupported_;
    std::set<std::pair<uint32_t, uint32_t>> objectivesShown_, objectivesDone_;
    std::unordered_map<uint32_t, Package> packs_;
    std::vector<uint32_t> actors_;     // personajes de la celda del jugador (para los paquetes)
    std::set<uint32_t> activating_;    // OnActivate en curso (su Activate sin más es lo de siempre)
    bool plainActivate_ = false;       // activar sin las opciones de las ventajas ni robar del bolsillo
    float scale_ = 1;
    bool toddler_ = false;
    bool placeScreensOnly_ = false;  // SetLocationSpecificLoadScreensOnly
    bool child_ = false;      // AgeRace -1
    bool inCharGen_ = false;
    bool hookMenu_ = false;
    bool crossed_ = false;
    int warnLevel_ = -1;         // mientras se elige la frase de un aviso (warned): GetTrespassWarningLevel
    uint32_t conversation_ = 0;  // con quién habla el jugador (menú de temas al acabar cada frase)
    uint32_t greeting_ = 0, hello_ = 0, goodbye_ = 0;
    std::set<uint32_t> knownTopics_;
    double time_ = 0;  // segundos de juego desde la partida nueva
    // Frase que dice cada uno ahora: emoción (GetDialogueEmotion) y hasta cuándo; si habla por un interfono
    struct Speaking { int emotion = 0, value = 0; double until = 0; bool throughActivator = false; };
    std::map<uint32_t, Speaking> speaking_;
    // De visita: lo que dice cada uno en la partida del anfitrión, y quién más está con el gesto de esa frase
    struct FriendLine { std::string suffix; uint32_t listener = 0; double until = 0; };
    std::map<uint32_t, FriendLine> friendLines_;
    void friendSays(const f3net::SceneNews& n);
    void friendHushes(uint32_t speaker, bool voice);  // voice: también la voz, si aún suena
    void friendSilence();                             // todos: se va, o carga otro sitio
    void tellLine(const Talk& t, const SpeechLine& l, uint32_t voice);  // el anfitrión se lo cuenta al invitado
    void tellHush(uint32_t speaker);
    // Con quién se habla por un activador (el interfono, SetTalkingActivatorActor), desde antes de elegir la primera frase
    // (IsActorTalkingThroughActivator) hasta que acaba la charla
    std::set<uint32_t> through_;
    uint32_t behindActivator(uint32_t ref);  // quien habla por él, y lo apunta; o el mismo
    double killUpdatesAt_ = -1;     // KillQuestUpdates: sin avisos de objetivos en este momento
    uint32_t lastExtDoor_ = 0;      // SetLastExtDoorActivated
    std::set<uint32_t> noActivationSound_;
    bool choosingPackage_ = false;  // mirando las condiciones de un paquete
    std::unordered_map<uint32_t, std::pair<int, double>> random_;  // GetRandomPercent: valor y hasta cuándo   // temas que alguna frase ya ha añadido (NAME)  // temas que solo salen como respuesta (TCLT) de otra INFO    // useTeleportDoor: el OnActivate de la puerta la ha cruzado
    std::multimap<uint32_t, uint32_t> enableChildren_;  // padre de activación -> hijas
    // Activación encadenada (XAPR): al activar una referencia (interruptor, cable de trampa...), se activan estas otras
    // al cabo de 'delay' segundos. 'chain': por dónde ha pasado, para no dar vueltas si se enlazan en círculo.
    struct ActivateLink { uint32_t child = 0; float delay = 0; };
    struct PendingActivation { float left = 0; uint32_t child = 0; std::vector<uint32_t> chain; };
    std::multimap<uint32_t, ActivateLink> activateChildren_;
    std::vector<PendingActivation> pendingActivations_;
    std::vector<uint32_t> activationChain_;  // la que está en curso (vacía: activa el jugador o un guion)
    void activateChildren(uint32_t parent);
    void runActivations(float dt);
    uint32_t nextPlaced_ = 0xFF000800;  // formID de las referencias de PlaceAtMe
    ActorHooks defaultActors_;
    CombatHooks defaultCombat_;
    MenuHooks noMenus_;
    GameHooks hooks_;
};

}  // namespace f3
