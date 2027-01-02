// Puertas que se abren con su animación ("Open" / "Close" del propio modelo). Lleva el reloj de cada puerta que se
// mueve y calcula cuánto se desplaza cada forma. Lo usan el interior (main.cpp) y el exterior (exterior_gl.cpp).
#pragma once
#include <memory>
#include <unordered_map>
#include <vector>

#include "data/nif.h"
#include "world/cell.h"

namespace f3 {

class CollisionWorld;

class DoorAnimator {
public:
    // La animación de abrir o cerrar del modelo de esta colocación, o nullptr si no tiene
    static const KfAnim* animFor(const CellScene& sc, int placement, bool open, bool* reverse = nullptr);

    // Empieza a abrir (open = true) o cerrar. Devuelve false si el modelo no trae animación. Si ya se estaba moviendo,
    // sigue desde donde iba.
    bool start(const CellScene& sc, int placement, bool open);
    // Abre o cierra una colocación, con su colisión. Mientras se mueve choca cerrada; al acabar de abrirse deja pasar,
    // pero sigue sosteniendo donde se pinta (CollisionWorld::setOpened). Sin animación, una puerta abierta se quita
    // de en medio, y lo que no es una puerta se queda donde está.
    // instant: ya está así (al cargar una partida o volver a la celda), no se la ve moverse. Devuelve si se mueve.
    bool setOpen(CellScene& sc, CollisionWorld& collision, int placement, bool open, bool instant = false);
    // Lo que "dura" una animación en bucle: no se acaba hasta que le ponen otra
    static constexpr float kEndless = 1e9f;
    static float lasts(const KfAnim& a) { return a.cycle == 2 ? a.duration : kEndless; }
    // PlayGroup de un guion sobre un activador: número del grupo (3 Forward, 4 Backward, 5 Left...). Devuelve lo que
    // dura (kEndless si se repite), o < 0 si el modelo no la trae. Al acabar se queda como esté. since: segundos que
    // hace que empezó. collision: la de la celda, para que choque ya donde se pinta: al volver a la celda o cargar una
    // partida la animación llega acabada, y update() no toca lo que ya no se mueve.
    float playGroup(const CellScene& sc, int placement, int group, float since = 0, CollisionWorld* collision = nullptr);
    // Lo mismo con una secuencia por su nombre
    float playSequence(const CellScene& sc, int placement, const char* name, float since = 0, CollisionWorld* collision = nullptr);
    static const char* groupName(int group);  // nullptr si no es de objeto
    // Avanza el reloj. La primera vez esconde lo que empieza escondido (la colisión ya lo sabe: CollisionWorld::build).
    // collision: la de la celda; lo que mueve un PlayGroup choca donde se pinta, y las puertas al acabar.
    void update(const CellScene& sc, float dt, CollisionWorld* collision = nullptr);
    // Desplazamiento de cada forma de la colocación (nullptr: está en su pose guardada)
    const std::vector<NifXform>* shapeDeltas(int placement) const;
    bool moving(int placement) const;
    bool swinging(int placement) const;  // abriéndose o cerrándose (un PlayGroup no cuenta)
    void clear() { states_.clear(), rested_ = false; }

private:
    // Las piezas que un modelo lleva escondidas mientras nadie lo anima (hideShapes)
    void rest(const CellScene& sc, int placement);
    bool rested_ = false;
    struct State {
        const KfAnim* anim = nullptr;
        bool reverse = false;  // sin "Close": "Open" hacia atrás
        bool open = false;     // hacia dónde va
        float t = 0;           // segundos desde el principio de la animación
        bool running = false;
        bool group = false;    // PlayGroup: no es una puerta
        float wait = 0;        // PlayGroup: segundos hasta volver a mover su colisión
        std::vector<NifXform> delta;
    };
    void pose(const CellScene& sc, int placement, State& s);
    std::unordered_map<int, State> states_;
};

}  // namespace f3
