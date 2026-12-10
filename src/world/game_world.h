// Mundo de la partida: dónde está cada referencia, si está activada, su guion y sus valores de actor; el diálogo
// (SayTo, Say, SayToDone, opciones TCLT); los mensajes con botones y lo demás que los guiones piden al mundo.
// No pinta ni suena: se lo pide a un GameView (las gafas en android/, la consola en "f3info partida").
// Implementa el WorldHost de QuestRuntime, y lleva el QuestRuntime dentro.
#pragma once
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

#include "data/esm.h"
#include "script/quest_runtime.h"
#include "world/quest.h"

namespace f3 {

// Una frase que empieza a decir alguien
struct SpeechLine {
    uint32_t speaker = 0, target = 0, topic = 0, info = 0;
    int response = 0;              // índice dentro de la INFO
    std::string text;              // subtítulo (UTF-8)
    std::string speakerName;       // FULL del personaje
    std::string voiceFolder;       // "sound\voice\fallout3.esm\maleuniquedad" (vacío si no tiene tipo de voz)
    std::string voiceSuffix;       // "_0001f381_1.ogg": el fichero de esa carpeta que acaba así
    float pos[3] = {0, 0, 0};      // dónde está quien habla (unidades del juego)
};

// Caja de mensaje (MESG), o un menú que todavía no existe (editor de cara, vídeo...) con un botón para seguir
struct MessageBox {
    enum Kind { kMessage, kNotification, kDialogue, kPlaceholder } kind = kMessage;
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
    // Empieza una frase. Devuelve cuánto dura (s), o < 0 si no lo sabe (se calcula por la longitud del texto).
    virtual float speak(const SpeechLine& l) { (void)l; return -1; }
    virtual void speechDone(uint32_t speaker) { (void)speaker; }
    // Con botones: el juego espera a que el jugador elija (GameWorld::pressButton). Sin ellos, aviso breve.
    virtual void showMessage(const MessageBox& m) { (void)m; }
    virtual void playSound(uint32_t soun, const float* pos) { (void)soun; (void)pos; }
    virtual void playerControls(bool enabled) { (void)enabled; }
    // Puerta que se abre o se cierra (SetOpenState, o el jugador la activa y no está cerrada con llave)
    virtual void setOpenState(uint32_t ref, bool open) { (void)ref; (void)open; }
    // El jugador cambia de tamaño (SetScale: 0,4 de bebé) o anda como un bebé (SetPCToddler)
    virtual void playerScale(float scale, bool toddler) { (void)scale; (void)toddler; }
    virtual void log(const std::string& s) { (void)s; }
};

class GameWorld : public WorldHost {
public:
    GameWorld(const EsmFile& esm, const QuestDb& db, GameView& view);

    // Partida nueva: el jugador en la celda cellEdid (Vault101d), StartQuest CG00 y su MenuMode (etapa 0)
    bool newGame(const std::string& cellEdid = "Vault101d", const std::string& quest = "CG00");
    // Cada fotograma (o paso de la simulación). Mientras hay un menú abierto solo corren los MenuMode.
    void tick(float dt);
    // El jugador elige un botón del mensaje o del menú abierto
    void pressButton(int index);
    // El juego dice dónde está de verdad el jugador (se mueve con el mando)
    void setPlayerPos(const float pos[3], float yaw);
    // La vista ya tiene cargada la celda del jugador (hasta entonces no corren los guiones de objeto)
    void cellReady(bool ready) { cellReady_ = ready; }
    // El jugador activa una referencia (gatillo o A). Corre su OnActivate si lo tiene; si no, lo de siempre: una
    // puerta se abre o se cierra (salvo con llave). Devuelve false si el mundo no hace nada con ella (la vista
    // hace lo suyo, p. ej. cruzar una puerta a otra celda).
    bool activate(uint32_t ref);
    // Lo que se puede activar en la celda del jugador sin ser puerta ni personaje (el libro de CG01...)
    std::vector<uint32_t> usables();
    bool refPos(uint32_t ref, float out[3]);
    // Disparadores (cajas XPRM con guion) de la celda del jugador, y si el jugador está dentro
    std::vector<uint32_t> triggers() const;
    bool playerInside(uint32_t trigger) const;
    bool hasActivate(uint32_t ref);
    // Objetivos (misión, índice) mostrados y cumplidos
    const std::set<std::pair<uint32_t, uint32_t>>& objectivesShown() const { return objectivesShown_; }
    const std::set<std::pair<uint32_t, uint32_t>>& objectivesDone() const { return objectivesDone_; }
    float playerScale() const { return scale_; }
    bool playerToddler() const { return toddler_; }

    bool menuOpen() const { return menu_.kind != MessageBox::kNotification && !menu_.buttons.empty(); }
    const MessageBox& menu() const { return menu_; }
    bool controlsEnabled() const { return controls_; }
    uint32_t playerCell() const { return player().cell; }
    std::string cellName(uint32_t cell) const;
    QuestRuntime& quests() { return rt_; }
    const QuestRuntime& quests() const { return rt_; }
    // Funciones del mundo que se han pedido y aún no se hacen (nombre -> veces)
    const std::map<std::string, int>& unsupported() const { return unsupported_; }
    bool playerFemale() const { return female_; }

    // WorldHost
    double call(const ScriptCall& c) override;

private:
    struct RefState {
        uint32_t ref = 0, base = 0, cell = 0;
        float pos[3] = {0, 0, 0}, rot[3] = {0, 0, 0};
        bool enabled = true;
        bool actor = false;
        bool female = false;
        uint32_t script = 0;     // SCRI de la base
        uint32_t voiceType = 0;  // VTCK
        uint32_t package = 0;    // AddScriptPackage
        std::string name;        // FULL de la base
        std::map<int, double> av;  // valores de actor puestos con SetAV/ModAV
        uint32_t baseType = 0;   // tipo de registro de la base (DOOR, ACTI, NPC_...)
        // Paquetes de IA: los de la base (PKID, en orden) y el que se está siguiendo
        std::vector<uint32_t> packages;
        uint32_t current = 0;
        bool packageDone = false;
        float evalTimer = 0;
        // Puertas
        bool open = false, locked = false;
        // Disparador: caja (medias medidas, XPRM) y si el jugador está dentro
        bool trigger = false, inside = false;
        float box[3] = {0, 0, 0};
    };
    // Paquete de IA (PACK), lo poco que hace falta: ir a una referencia, con sus condiciones y sus guiones
    struct Package {
        uint32_t id = 0;
        uint8_t type = 0;            // 0 buscar, 1 seguir, 2 escoltar, 5 vagar, 6 viajar, 12 sandbox...
        int32_t locType = -1;        // PLDT: 0 cerca de una referencia; otros aún no
        uint32_t locRef = 0;
        float radius = 0;
        std::vector<Condition> conditions;
        ScriptCode begin, end;       // POBA / POEA
    };
    struct Talk {
        uint32_t speaker = 0, target = 0, topic = 0, info = 0;
        size_t response = 0;
        float left = 0;
    };

    RefState* ref(uint32_t id);
    const RefState& player() const { return refs_.at(QuestRuntime::kPlayerRef); }
    RefState& player() { return refs_[QuestRuntime::kPlayerRef]; }
    void enterCell(uint32_t cell);
    bool say(uint32_t speaker, uint32_t target, uint32_t topic);
    void startLine(Talk& t);
    void finishTalk(const Talk& t);
    const std::vector<uint32_t>& orderedInfos(uint32_t topic);
    bool infoUsable(const DialogInfo& in, uint32_t speaker, uint32_t target);
    void showMessage(uint32_t mesg);
    void openMenu(const MessageBox& m);
    void moveTo(uint32_t who, uint32_t marker, const float offset[3]);
    const Package* package(uint32_t id);
    void evaluatePackage(uint32_t actor);
    void runPackages(float dt);
    void runTriggers();
    bool defaultActivate(uint32_t ref);
    void setOpen(uint32_t ref, bool open);
    void unsupported(const std::string& f, const ScriptCall& c);
    std::string name(uint32_t id) const;
    void log(const std::string& s) { view_.log(s); }

    const EsmFile& esm_;
    const QuestDb& db_;
    GameView& view_;
    QuestRuntime rt_;
    std::unordered_map<uint32_t, RefState> refs_;
    std::vector<uint32_t> scripted_;  // referencias con guion de la celda del jugador
    std::vector<Talk> talks_;
    std::set<uint32_t> said_;         // INFO "di una vez" ya dichas
    std::unordered_map<uint32_t, std::vector<uint32_t>> ordered_;
    MessageBox menu_;
    std::vector<uint32_t> menuTopics_;  // opciones de diálogo (kDialogue): tema de cada botón
    uint32_t menuSpeaker_ = 0;
    int button_ = -1;                   // GetButtonPressed: último botón pulsado, una sola vez
    bool controls_ = true;
    bool female_ = false;
    bool cellReady_ = true;
    uint32_t enteredCell_ = 0;
    std::map<std::string, int> unsupported_;
    std::set<std::pair<uint32_t, uint32_t>> objectivesShown_, objectivesDone_;
    std::unordered_map<uint32_t, Package> packs_;
    std::vector<uint32_t> actors_;     // personajes de la celda del jugador (para los paquetes)
    std::set<uint32_t> activating_;    // OnActivate en curso (su Activate sin más es lo de siempre)
    float scale_ = 1;
    bool toddler_ = false;
};

}  // namespace f3
