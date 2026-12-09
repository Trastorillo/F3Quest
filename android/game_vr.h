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

namespace f3 {
class EsmFile;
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

    // Partida nueva: lee las misiones y los diálogos en un hilo; cuando estén y la celda esté lista, empieza CG00
    void request(std::shared_ptr<const f3::EsmFile> esm, const std::string& cellEdid);
    bool requested() const;
    // Cada fotograma. head: pose de la cabeza en el espacio STAGE. player/yaw: el jugador en el juego.
    void update(float dt, bool cellReady, const float player[3], float yaw, const XrPosef& head, const GameVrInput& in);
    void initGl();
    // eyeVp: proyección · vista del ojo en el espacio STAGE
    void draw(const float eyeVp[16]);

    bool menuOpen() const;       // hay que elegir: el gatillo y A no abren puertas
    bool movementLocked() const; // DisablePlayerControls mientras dura CG00: el stick no anda

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};
