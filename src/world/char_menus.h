// Menús del personaje, sin pintar nada: el libro S.P.E.C.I.A.L., las habilidades destacadas, el Pip-Boy (ESTADO,
// OBJETOS, DATOS) y los contenedores. Cada menú da una pantalla de texto (MenuScreen) que pintan las gafas
// (android/pipboy.cpp) o la consola (f3info), y recibe pulsaciones (MenuInput).
#pragma once
#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "world/inventory.h"

namespace f3 {

class CharacterSystem;
class WorldServices;
struct PipState;
struct PipLocal;
struct LoadPlayer;

// Alt: qué más se puede hacer con lo que está elegido (reparar o soltar un objeto)
enum class MenuInput { Up, Down, Left, Right, Accept, Back, NextTab, PrevTab, Alt,
                       Map };  // al mapa del mundo; ya en él, al local

struct MenuLine {
    std::string text;    // izquierda
    std::string value;   // derecha (número, peso...)
    bool selectable = true;
    bool mark = false;   // marcado (habilidad destacada, objeto puesto, objetivo cumplido)
    bool dim = false;    // apagado (objetivo cumplido, opción que aún no se puede elegir)
    int indent = 0;
    enum Icon { kNoIcon, kOnline, kRuler };
    int icon = kNoIcon;  // kOnline: la señal de wifi, en lo que va por internet (world/pause_view.h). kRuler: la regla de la ganzúa
};

// Punto del mapa, en unidades del juego
struct MapDot {
    float x = 0, y = 0;
    int kind = 0;       // 0 señalado, 1 descubierto, 2 el elegido, 3 el jugador, 4 objetivo de la misión activa, 5 puerta,
                        // 6 el marcador del jugador, 7 la baliza de un amigo
    float yaw = 0;
    int type = 0;       // dibujo del marcador (TNAM)
    int row = -1;       // línea de la lista que lo representa
    std::string name;
    bool known = true;  // ya se ha estado allí
    float light = 1;    // cuánto se ha visto a su alrededor (mapa local)
};

struct Image;
// Lo que se enseña de una partida en la pausa
struct SaveCard {
    std::string player, level, when, played;
    std::shared_ptr<const Image> picture;
};
struct MenuScreen {
    std::string title;
    std::vector<std::string> tabs;     // pestañas de arriba (Pip-Boy) o vacío
    int tab = -1;
    std::vector<std::string> subtabs;  // pestañas de abajo
    int subtab = -1;
    std::string filter;                // entre flechas: qué tipo de objetos se enseña (contenedores y comercio)
    std::string load;                  // a su derecha: lo que pesa lo que lleva el jugador, y lo que puede
    std::vector<MenuLine> lines;
    int selected = -1;                 // índice en lines
    std::vector<std::string> info;     // texto de la derecha o de debajo: descripción, peso, valor...
    std::shared_ptr<const Image> picture;  // una foto a la izquierda de info
    std::vector<MapDot> map;           // si no está vacío, se pinta un mapa con ellos junto a la lista
    std::string status;                // encima de la ayuda, en su propio renglón: las chapas de un trato
    std::string footer;                // ayuda de los botones / puntos que quedan
    bool pointing = false;             // se señala con un puntero (menu_pointer.h): la lista no se mueve sola
    int scroll = 0;                    // y renglones que se ha arrastrado
};

class CharacterMenus {
public:
    enum Kind { kNone, kPipBoy, kSpecial, kTags, kContainer,
                // src/world/player_menus.cpp
                kLevelUp, kLockpick, kHack, kBarter, kRepair, kWait,
                // Al morir (cargar una partida) y de pausa (seguir, guardar, cargar)
                kDeath, kPause,
                kChoice };  // qué hacer al activar, si una ventaja da otra opción
    explicit CharacterMenus(CharacterSystem& cs) : cs_(cs) {}

    Kind kind() const { return kind_; }
    bool open() const { return kind_ != kNone; }
    uint32_t container() const { return kind_ == kContainer ? container_ : 0; }
    // Modales: el libro, las habilidades y los contenedores no se cierran hasta terminar (el contenedor sí, con Back)
    bool modal() const { return kind_ != kNone && kind_ != kPipBoy; }
    uint32_t target() const { return container_; }  // de quién o de qué es el menú

    void openPipBoy();
    void openSpecial(int totalPoints);              // SetSPECIALPoints / Ssbmp
    void addSpecial(int points);                    // AddSpecialPoints (Intense Training): solo subir
    void addTags(int count);                        // AddTagSkills (Tag!): las que ya hay se quedan
    void openTags(int count, bool keepCurrent);     // SetTagSkills
    void openContainer(uint32_t ref);
    void close();
    void openLevelUp();
    bool openLock(uint32_t ref);     // false: no se puede ni intentar (ya lo ha dicho)
    bool openHack(uint32_t ref);
    void openBarter(uint32_t merchant);
    void openRepair(uint32_t who);
    void openWait(bool sleeping);
    void openMap();
    void openDeath();
    void openPause();
    void openChoice();
    // Va delante de la cabeza y no en el antebrazo: los que se abren solos. En la muñeca no se veían, y como paran la partida
    // y no se cierran hasta acabar, parecía que el juego se había colgado (las habilidades, al dar el trabajo del G.O.A.T.)
    bool floats() const { return kind_ == kDeath || kind_ == kPause || kind_ == kChoice || kind_ == kSpecial || kind_ == kTags || kind_ == kLevelUp; }

    void input(MenuInput in);
    // Hay un mapa a la vista, y se arrastra con el stick (x, y de -1 a 1; dt en segundos)
    bool mapShown() const { return kind_ == kPipBoy && !item_ && tab_ == 2 && (subtab_[2] == kSubLocal || subtab_[2] == kSubMap); }
    // En las misiones, ese stick baja y sube sus objetivos: con muchos, no caben a la derecha
    bool questsShown() const { return kind_ == kPipBoy && !item_ && tab_ == 2 && subtab_[2] == kSubQuests; }
    void pan(float x, float y, float dt);
    // Con un puntero (menu_pointer.h). line: renglón de screen(); row: renglón elegible (los de pipState)
    void setPointing(bool on) { if (on != pointing_) pointing_ = on, touch(); }
    void pointLine(int line);
    void pointRow(int row);
    void pointLimb(int limb);              // la enciende; ya encendida, la cura
    void pointScroll(int rows, bool text); // arrastrar la lista, o el texto de lo elegido
    void pointPin(float at);               // la ganzúa, a ese punto de su regla (0 a 1)
    void pointTab(int top, int sub);       // pestañas que hay que pasar, con signo
    void pointMap(float du, float dv);     // arrastrar el mapa, en partes de su dibujo
    void tick(float dt);  // lo que se mueve solo: la onda de la radio, y la holocinta que acaba
    MenuScreen screen() const;
    // El Pip-Boy como lo pintan los menús del juego (pipboy_view.h); src/world/pipboy_state.cpp
    PipState pipState() const;
    // Lo que se puede bajar el texto a la vista: lo sabe quien lo pinta
    void setTextEnd(int steps) { textEnd_ = steps; }
    // Cambia cada vez que lo que se ve puede haber cambiado (para no repintar el panel sin hacer falta)
    uint32_t revision() const { return revision_; }
    void touch() { ++revision_; }
    bool mapHeading(float& yaw) const;  // hacia dónde mira la flecha del mapa. false: no hay ninguno a la vista
    // Han cambiado las balizas de los amigos: repinta los mapas o la radio, si están a la vista
    void friendsChanged();
    void airChanged();              // lo mismo, con la radio mundial
    bool airOpen() const { return kind_ == kPipBoy && tab_ == 2 && subtab_[2] == kSubRadio && air_; }
    void pauseChanged();            // algo de la pausa que llega de fuera
    void publicChanged();           // ha llegado la lista de balizas públicas
    void boxChanged(uint32_t ref);  // ha cambiado lo que hay en un contenedor, o lo que lleva el jugador

private:
    enum RowKind { kRowNone, kRowSpecial, kRowSkill, kRowItem, kRowQuest, kRowNote, kRowDone, kRowTakeAll, kRowSave,
                   kRowLoad, kRowInfo, kRowPerk, kRowPlace, kRowStation, kRowWorldRadio, kRowAir, kRowWait, kRowResume, kRowRevive, kRowPosture, kRowSettings,
                   kRowCondition, kRowTarget, kRowMarker,
                   kRowKeyring, kRowFriend, kRowBeacon, kRowDetect, kRowCode, kRowBack,
                   kRowSendPublic, kRowPublic, kRowAnswer, kRowUnblock, kRowMayTake, kRowBlock, kRowSaveFriend, kRowMeta, kRowVoice, kRowMic, kRowContacts, kRowForget,
                   kRowDev, kRowLaser, kRowKind, kRowUndo, kRowHours, kRowFar, kRowServing, kRowGoReport, kRowDismiss, kRowBar, kRowUnbar, kRowDevMode, kRowLive, kRowJetpack, kRowAvatar, kRowSnow,
                   kRowKeep, kRowDelete, kRowAmount, kRowLeave };
public:
    // Misión activa (la que se sigue: sus objetivos salen en el mapa). 0: la última con algo por hacer.
    uint32_t activeQuest() const;
    std::vector<MapDot> questDots(bool world) const;  // objetivos pendientes de la misión activa en ese mapa
    void setActiveQuest(uint32_t q) { activeQuest_ = q; touch(); }
    // Para la partida guardada: la activa y, detrás, las conocidas por orden de llegada. Vacío: una partida anterior, sin apuntar
    std::vector<uint32_t> followed() const {
        std::vector<uint32_t> all = questOrder();
        all.insert(all.begin(), activeQuest());
        return all;
    }
    void follow(const std::vector<uint32_t>& all) {
        activeQuest_ = all.empty() ? 0 : all.front();
        questSeen_.assign(all.begin() + (all.empty() ? 0 : 1), all.end());
        touch();
    }
    LoadPlayer loadPlayer() const;  // lo que enseñan las pantallas de carga (load_screens.h)
    // Cada rato (CharacterSystem::tick): apunta las misiones nuevas para saber cuál llegó la última
    void noteQuests() const { questOrder(); }
    // Dónde están los objetivos pendientes de la misión activa (unidades del juego; los que se sabe dónde están)
    std::vector<std::pair<std::string, std::array<float, 3>>> questMarkers() const;
private:
    struct Row { int kind = 0; uint32_t id = 0; int index = 0; };  // qué hay en cada línea seleccionable
    mutable uint32_t activeQuest_ = 0;
    mutable std::vector<uint32_t> questSeen_;    // en el orden en que se han visto (la nueva pasa a ser la activa)
    std::vector<uint32_t> questOrder() const;    // misiones con objetivos a la vista, en el orden en que salieron
    std::vector<std::pair<std::string, double>> counters() const;  // STATS > GENERAL
    bool questFinished(uint32_t q) const;        // todos sus objetivos a la vista cumplidos
    void questInfo(uint32_t q, std::vector<std::string>& out) const;
    void buildGeneral(MenuScreen& s, std::vector<Row>* rows) const;
    void buildMap(MenuScreen& s, std::vector<Row>* rows) const;
    void buildLocal(MenuScreen& s, std::vector<Row>* rows) const;
    bool inputPipBoy(MenuInput in, const Row* row);
    bool inputCursor(MenuInput in);                   // moviendo el mapa para poner el marcador
    bool inputLimb(MenuInput in);
    bool inputAir(MenuInput in, const Row* row);
    void buildAir(MenuScreen& s, std::vector<Row>* rows) const;
    bool airOn() const;
    void pickAir();
    void moveMap(float dx, float dy, const MenuScreen& s, const std::vector<Row>& rows);
    void selectRow(int kind);                         // elige la primera línea de ese tipo (si no hay, la primera)
    uint32_t aid(const char* edid) const;             // una medicina que lleva encima (0: no le queda)
    // Páginas del Pip-Boy: ESTADO y DATOS
    enum { kSubStatus, kSubSpecial, kSubSkills, kSubPerks, kSubGeneral };
    enum { kSubLocal, kSubMap, kSubQuests, kSubNotes, kSubRadio };
    void build(MenuScreen& s, std::vector<Row>* rows) const;
    void buildPipBoy(MenuScreen& s, std::vector<Row>* rows) const;
    void buildSpecial(MenuScreen& s, std::vector<Row>* rows) const;
    void buildTags(MenuScreen& s, std::vector<Row>* rows) const;
    // Contenedores y comercio (src/world/goods_menus.cpp)
    struct Goods {
        const ItemInfo* in = nullptr;
        InvEntry e;
        bool pending = false;  // del otro, en el trato sin cerrar
    };
    using Deal = std::map<uint32_t, int>;  // objeto -> cuántos
    bool goodsMenu() const { return kind_ == kContainer || kind_ == kBarter; }
    void startGoods();
    std::vector<Goods> goods(int side, int filter) const;  // por orden alfabético, como se enseñan
    void nextFilter(int dir);
    void moveGoods(uint32_t form, bool pending, int n);
    bool inputGoods(MenuInput in, const Row* row);
    void inputAmount(MenuInput in, const Row* row);
    void endAmount();
    bool buildGoods(MenuScreen& s, std::vector<Row>* rows) const;
    void buildContainer(MenuScreen& s, std::vector<Row>* rows) const;
    void buildBarter(MenuScreen& s, std::vector<Row>* rows) const;
    void trimDeal();                                  // lo que ya no está no se puede comprar ni vender
    void selectGoods(uint32_t form, bool pending);    // si sigue en la lista
    std::vector<std::pair<uint32_t, int>> dealt(const Deal& d) const { return {d.begin(), d.end()}; }
    void itemInfo(const ItemInfo& in, const InvEntry* e, std::vector<std::string>& out) const;
    // Los de player_menus.cpp. true: es cosa suya
    WorldServices* world() const;
    void start(Kind k, uint32_t ref);
    bool inputPlayer(MenuInput in, const Row* row);
    void inputLock(MenuInput in, const Row* row);
    bool buildPlayer(MenuScreen& s, std::vector<Row>* rows) const;
    void buildLevel(MenuScreen& s, std::vector<Row>* rows) const;
    void buildSaves(MenuScreen& s, std::vector<Row>* rows) const;  // muerte y pausa
    void inputSaves(MenuInput in, const Row* row);
    void stopDeleting();
    void buildPublic(MenuScreen& s, std::vector<Row>* rows) const;  // página de la pausa: las balizas públicas
    bool buildPages(MenuScreen& s, std::vector<Row>* rows) const;
    int pointsLeft() const;
    void finishLevel(uint32_t perk);
    void clampSelection();
    int selectableCount() const;

    CharacterSystem& cs_;
    Kind kind_ = kNone;
    int tab_ = 0, subtab_[3] = {0, 0, 0};
    int sel_ = 0;
    uint32_t revision_ = 1;
    // Libro S.P.E.C.I.A.L.
    int special_[7] = {5, 5, 5, 5, 5, 5, 5};
    int specialTotal_ = 40;
    int specialLow_[7] = {1, 1, 1, 1, 1, 1, 1};  // de ahí no baja
    int specialMore_[7] = {};                    // lo que ya suman los guiones (los cabezones): cuenta para el tope de 10
    // Habilidades destacadas
    int tagCount_ = 3;
    std::vector<int> tagPick_;
    size_t tagKept_ = 0;  // las primeras de tagPick_, que no se pueden quitar
    // Contenedor
    uint32_t container_ = 0;
    int side_ = 0;  // 0 el contenedor (o comprar), 1 el jugador (o vender)
    int filter_[2] = {0, 0};        // de cada lado: 0, todo
    Deal buy_, sell_;               // el trato, hasta que se acepta
    uint32_t amountOf_ = 0;         // de qué se está eligiendo la cantidad
    bool amountPending_ = false;
    int amount_ = 0, amountMax_ = 0;
    bool leaving_ = false;          // ¿salir sin cerrar el trato?
    mutable uint32_t shownForm_ = 0;  // lo elegido la última vez que se pintó: si la lista cambia, sigue elegido
    mutable bool shownPending_ = false;
    // Subir de nivel
    int step_ = 0;
    std::map<int, int> points_;
    // Cerradura (ángulos de la ganzúa, 0-180) y terminal (palabras)
    int level_ = 0, target_ = 0, pin_ = 90, turned_ = -1, tries_ = 4;
    double pinLife_ = 1;
    std::vector<std::string> words_;
    std::set<int> tried_;
    // Esperar
    int hours_ = 1;
    bool sleeping_ = false;
    // Objeto del Pip-Boy con sus acciones abiertas
    uint32_t item_ = 0;
    int itemSel_ = 0;
    int dropCount_ = 1;
    // Leyendo un texto largo (arriba y abajo lo mueven), viaje por confirmar y ampliación de los mapas
    bool reading_ = false;
    int scroll_ = 0, textEnd_ = 1000;
    // Objetivos bajados, y de qué misión: al elegir otra se empieza por arriba
    float goals_ = 0;
    uint32_t goalsOf_ = 0;
    uint32_t travel_ = 0;
    int zoom_ = 1;
    // Poniendo el marcador: el punto del mapa que está en el centro, y hasta dónde llega el mapa que se enseña
    bool cursor_ = false;
    // Con el mapa arrastrado: lo de siempre sigue a mano, y lo que cae en el centro queda elegido (snap_)
    bool free_ = false, snap_ = false;
    float panWait_ = 0;
    bool pointing_ = false;
    int dragged_ = 0;
    // Curando una parte del cuerpo (0 cabeza, 1 torso, 2 y 3 brazos, 4 y 5 piernas); -1: no
    int limb_ = -1;
    bool contacts_ = false;
    std::string deleting_;      // la partida que se está a punto de borrar, por confirmar
    int deletingAt_ = 0;        // su sitio en la lista
    bool public_ = false;       // en la pausa, mirando las balizas públicas
    bool dev_ = false;          // en la pausa, en la página PORT DEV
    bool keyring_ = false;      // mirando las llaves
    bool air_ = false;          // en la radio, mirando las emisoras de internet
    bool airPick_ = false;      // la lista es otra: falta elegir en cuál se empieza
    bool notesActive_ = false;  // solo las notas de la misión activa
    uint32_t playing_ = 0;      // holocinta que sonaba la última vez que se miró
    float waveTimer_ = 0, waveSwap_ = 0;
    int waveStep_ = 0, waveImage_ = 0;
    float curX_ = 0, curY_ = 0;
    mutable float mapLo_[2] = {-1e9f, -1e9f}, mapHi_[2] = {1e9f, 1e9f};
    mutable std::shared_ptr<const PipLocal> local_;   // geometría del mapa local (se pide al entrar en su página)
};

}  // namespace f3
