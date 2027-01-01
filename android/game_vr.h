// Partida en las gafas: el mundo del juego (src/world/game_world: misiones, guiones, diálogo) y lo que se ve de él
// delante de la cabeza: subtítulos de las frases (con su voz), cajas de mensaje con botones (se eligen con el
// stick y se aceptan con A o el gatillo) y avisos. main.cpp la llama cada fotograma y le da tres ganchos para
// tocar la escena (mover al jugador, mover o esconder a un personaje).
#pragma once
#include <openxr/openxr.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "world/furniture.h"
#include "world/hooks.h"
#include "world/menu_pointer.h"
#include "world/savegame.h"

namespace f3 {
class EsmFile;
class GameWorld;
class Worldspace;
class TextDepth;
struct MenuLook;
struct TextPanel;
}

struct GameVrInput {
    float lookYaw = 0;            // hacia dónde mira la cabeza, en el giro del juego (como yaw de update)
    bool sneaking = false;        // agachado: el ataque por sorpresa y los guiones lo tienen en cuenta
    bool select = false;  // A o gatillo derecho
    float stickY = 0;     // stick izquierdo o derecho, arriba +1
    float stickX = 0;     // derecha +1 (teclado del nombre)
};

class GameVr {
public:
    GameVr();
    ~GameVr();

    // El jugador va a otro sitio (cellEdid: celda interior; pos y yaw del juego)
    // cell: formID de la CELL (interior o exterior). reload: montarla otra vez aunque ya esté (partida cargada)
    std::function<void(uint32_t cell, const std::string& cellEdid, const float pos[3], float yaw, bool reload)> onMovePlayer;
    std::function<void(uint32_t ref, const float pos[3], const float rot[3])> onMoveRef;
    std::function<void(uint32_t ref, bool enabled)> onEnableRef;
    std::function<void(uint32_t ref, int look, float since)> onSetLook;  // lo que se rompe cambia de aspecto
    // Una puerta se abre o se cierra (SetOpenState, o el jugador la activa y el mundo lo deja)
    std::function<void(uint32_t ref, bool open, bool instant)> onSetOpenState;
    std::function<bool(uint32_t ref)> onDoorMoving;
    // El jugador cambia de tamaño o pasa a andar como un bebé (CG01)
    std::function<void(float scale, bool toddler)> onPlayerScale;
    // AgeRace (child) y SetPCYoung (young); FaceState ha cambiado (hay que volver a montar a esos personajes)
    std::function<void(bool child)> onPlayerAge;
    std::function<void(bool young)> onPlayerYoung;
    std::function<void(bool female)> onPlayerSex;
    std::function<void()> onFacesChanged;
    std::function<void(uint32_t cell, uint32_t imgs)> onCellImageSpace;
    std::function<void()> onLodApocalypse;
    // Índice de un mundo exterior si la vista lo tiene abierto
    std::function<std::shared_ptr<const f3::Worldspace>(uint32_t world)> worldspace;
    // PlayGroup sobre un objeto: lo que dura, < 0 si su modelo no trae esa animación
    std::function<float(uint32_t ref, int group, float since)> onPlayGroup;
    // Animación suelta de un personaje, o del jugador (0x14: la cámara de CG00); vacía, la quita. Lo que dura, o < 0
    std::function<float(uint32_t ref, const std::string& idle)> onPlayAnim;
    std::function<void(uint32_t ref, float seconds)> onAnimSince;  // la que acaba de ponerse iba ya por ahí
    std::function<float(uint32_t ref, f3::SitPhase phase, const f3::SeatClips& clips)> onSit;  // cuánto dura
    std::function<bool(const float pos[3])> onRoomToWalk;
    std::function<bool(uint32_t base, std::vector<f3::FurnitureMarker>& out)> onFurnitureMarks;
    std::function<int(uint32_t base)> onRestGroup;  // el grupo que su modelo lleva puesto (f3::modelRestGroup)
    std::function<void(uint32_t ref, uint32_t efsh, bool on, float seconds)> onMagicShader;
    std::function<void(uint32_t imad, bool on)> onImageEffect;
    // Vídeo de Data\\Video: true si empieza (done al acabar)
    std::function<bool(const std::string& file, std::function<void()> done)> onPlayVideo;    // fundidos (ApplyImageSpaceModifier)
    std::function<void(uint32_t ref)> onPlaced;  // referencia que no está en la celda (PlaceAtMe, llega de otra)
    std::function<void(uint32_t musc)> onMusic;
    std::function<void()> onPortsPage;           // y su GitHub
    std::function<void()> onCoffeePage;          // abrir en el navegador la página del autor
    std::function<void()> onExit;                // ExitGame: se acabó la historia
    // Recién creado el mundo, con los enchufes puestos y antes de la partida nueva
    std::function<void(f3::GameWorld&)> onWorldCreated;
    std::function<void()> onLoaded;  // se ha cargado una guardada sobre la partida en marcha

    // Enchufes de los otros hilos (personaje, combate, editor de cara): se ponen antes de que empiece la partida
    f3::GameHooks hooks;
    f3::GameWorld* world();

    // Partida nueva: lee las misiones y los diálogos en un hilo; cuando estén y la celda esté lista, empieza CG00
    // startSave: si no está vacía, en vez de partida nueva se carga esta (la celda ya es la suya)
    void request(std::shared_ptr<const f3::EsmFile> esm, const std::string& cellEdid, std::vector<uint8_t> startSave = {}, bool outside = false);
    bool requested() const;
    // Cada fotograma. head: pose de la cabeza en el espacio STAGE. player/yaw: el jugador en el juego.
    void update(float dt, bool cellReady, const float player[3], float yaw, const XrPosef& head, const GameVrInput& in);
    void initGl();
    // Antes de pintar, con los personajes ya posados: a qué distancia va cada cartel (delante de lo que tenga detrás)
    // y el nombre encima de quien se mira. pitch: inclinación de la cabeza. more: carteles de otros que van con ellos
    void placeText(f3::TextDepth& depth, float dt, float pitch, std::vector<f3::TextPanel> more = {});
    // eyeVp: proyección · vista del ojo en el espacio STAGE
    void draw(const float eyeVp[16]);

    // Menú Ajustes: color (sRGB, 0-255) y opacidad de los avisos, y qué subtítulos se ven
    void setMenus(const f3::MenuLook& look);  // si siguen a la cabeza, su tamaño y su distancia (menú Ajustes)
    void recentered();  // el jugador ha centrado la vista: lo que haya delante, otra vez delante
    bool textPose(XrPosef& pose) const;  // con los menús quietos, desde dónde se ponen los demás textos. false: desde la cabeza
    void setHud(const float rgb[3], float opacity, bool dialogueSubs, bool generalSubs, float subtitleY);

    // Con un puntero (world/menu_pointer.h): el menú o el teclado que hay delante, y lo que ha hecho en él
    bool pointPanel(f3::MenuPointer::Panel& p) const;
    void point(const f3::MenuPointer::Out& o);
    bool menuOpen() const;       // hay que elegir: el gatillo y A no abren puertas
    void standUp();              // el jugador se levanta del mueble (el stick, empujado un rato)
    bool movementLocked() const; // DisablePlayerControls mientras duran CG00 y CG01: el stick no anda
    bool failed() const;         // no se ha podido empezar
    bool active() const;         // hay partida (el mundo decide qué hacen las puertas)
    // El jugador activa una referencia (puerta, libro...). false: el mundo no hace nada con ella.
    bool activate(uint32_t ref);
    // El jugador cruza una puerta con destino: decide el mundo (guion, llave) y llama a onMovePlayer
    bool crossDoor(uint32_t ref);

    // ---- Partidas guardadas (src/world/savegame.h), en la carpeta privada de la aplicación
    void setSaveDir(const std::string& dir);
    std::vector<std::pair<std::string, std::string>> saveList();  // (nombre, texto para el menú), la última primero
    const std::vector<f3::SaveStore::Entry>& saveEntries();       // las mismas, con su cabecera
    std::shared_ptr<const f3::Image> savePicture(const std::string& name);  // su foto, si la tiene
    bool removeSave(const std::string& name);
    void savesChanged();  // se han escrito otras por fuera (las traídas de un PC)
    // La partida que se está guardando espera un momento a su foto: si hace falta, y ponérsela
    bool wantsPicture() const;
    void setPicture(const f3::Image& picture);
    void flushSave();                       // sin esperar más (la aplicación se va)
    void askSave(const std::string& name);  // "": una nueva. Se hace en cuanto el mundo deja
    void askLoad(const std::string& name);
    void playerDied();                      // a los pocos segundos, la última partida guardada
    void saveAlone(std::vector<uint8_t> bytes);  // esa partida, en la que se guarda sola (visitas a un amigo)
    void worldChanged();                    // el mundo ha pasado a ser otro sin askLoad (al ir o volver de ella)
    // Objeto activable (no puerta) más centrado en la mirada, a menos de ~1,6 m; 0 si ninguno.
    // eye: ojos del jugador con la altura de los pies; yaw: hacia dónde mira (como aimedDoor de main.cpp).
    // eyes y dir: los ojos de verdad y hacia dónde miran (eye va a la altura de los pies)
    uint32_t aimedUsable(const float eye[3], float yaw, const float eyes[3], const float dir[3]);
    uint32_t usableAhead(const float eye[3], const float dir[3]);  // si no hay de los de antes: uno grande, por su cuerpo
    // El teclado del nombre, para el código de un amigo (cooperativo). done: lo escrito, o vacío si se cancela
    bool typing() const;                   // con ese teclado delante
    void askCode(std::function<void(const std::string&)> done);
    void askMeta(const std::string& now, std::function<void(const std::string&)> done);  // igual, para el nombre de Meta
    void notify(const std::string& text);  // un aviso del motor, como los de la partida
    bool tellBox(const std::string& title, const std::string& text);  // lo mismo en una caja con OK. false si ahora no puede ser
    // Lo que se puede coger con la mano, igual. can: si su modelo tiene masa (LooseObjects::grabbable)
    uint32_t aimedGrab(const float eye[3], float yaw, const std::function<bool(uint32_t)>& can);
    // Lo que se mira de cerca: se enseña su nombre (0: nada). grab: se coge con el agarre, no se activa
    // own: lo que no es de la partida (una figura de origami), con su propio texto
    void setAim(uint32_t ref, bool grab = false, const std::string& own = {});
    // La nota de una figura, en la caja de mensajes; al cerrarla, la figura cuenta como encontrada. false: ahora no puede ser
    bool readNote(const std::string& figure, const std::string& title, const std::string& text);

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};
