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

#include "world/hooks.h"

namespace f3 {
class EsmFile;
class GameWorld;
}

struct GameVrInput {
    bool select = false;  // A o gatillo derecho
    float stickY = 0;     // stick izquierdo o derecho, arriba +1
};

class GameVr {
public:
    GameVr();
    ~GameVr();

    // El jugador va a otro sitio (cellEdid: celda interior; pos y yaw del juego)
    std::function<void(const std::string& cellEdid, const float pos[3], float yaw)> onMovePlayer;
    std::function<void(uint32_t ref, const float pos[3], const float rot[3])> onMoveRef;
    std::function<void(uint32_t ref, bool enabled)> onEnableRef;
    // Una puerta se abre o se cierra (SetOpenState, o el jugador la activa y el mundo lo deja)
    std::function<void(uint32_t ref, bool open)> onSetOpenState;
    // El jugador cambia de tamaño o pasa a andar como un bebé (CG01)
    std::function<void(float scale, bool toddler)> onPlayerScale;
    // AgeRace (child) y SetPCYoung (young); FaceState ha cambiado (hay que volver a montar a esos personajes)
    std::function<void(bool child)> onPlayerAge;
    std::function<void(bool young)> onPlayerYoung;
    std::function<void(bool female)> onPlayerSex;
    std::function<void()> onFacesChanged;
    // Recién creado el mundo, con los enchufes puestos y antes de la partida nueva
    std::function<void(f3::GameWorld&)> onWorldCreated;

    // Enchufes de los otros hilos (personaje, combate, editor de cara): se ponen antes de que empiece la partida
    f3::GameHooks hooks;
    f3::GameWorld* world();

    // Partida nueva: lee las misiones y los diálogos en un hilo; cuando estén y la celda esté lista, empieza CG00
    void request(std::shared_ptr<const f3::EsmFile> esm, const std::string& cellEdid);
    bool requested() const;
    // Cada fotograma. head: pose de la cabeza en el espacio STAGE. player/yaw: el jugador en el juego.
    void update(float dt, bool cellReady, const float player[3], float yaw, const XrPosef& head, const GameVrInput& in);
    void initGl();
    // eyeVp: proyección · vista del ojo en el espacio STAGE
    void draw(const float eyeVp[16]);

    bool menuOpen() const;       // hay que elegir: el gatillo y A no abren puertas
    bool movementLocked() const; // DisablePlayerControls mientras duran CG00 y CG01: el stick no anda
    bool active() const;         // hay partida (el mundo decide qué hacen las puertas)
    // El jugador activa una referencia (puerta, libro...). false: el mundo no hace nada con ella.
    bool activate(uint32_t ref);
    // Objeto activable (no puerta) más centrado en la mirada, a menos de ~1,6 m; 0 si ninguno.
    // eye: ojos del jugador con la altura de los pies; yaw: hacia dónde mira (como aimedDoor de main.cpp).
    uint32_t aimedUsable(const float eye[3], float yaw);

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};
