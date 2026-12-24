// Los mandos en los menús del mundo (conversaciones, mensajes y terminales) y el botón del Pip-Boy: lo comparten las gafas
// (android/game_vr.cpp, android/main.cpp) y el jugador de prueba (tools/f3jugador.cpp).
#pragma once
#include "world/game_world.h"

namespace f3 {

struct MenuButtons {
    bool select = true, stickY = false, stickX = false;  // pulsados desde antes: no cuentan hasta soltarlos
    struct Press {
        int move = 0, page = 0;  // -1, 0, 1
        bool accept = false;
    };
    Press read(const GameWorld& w, float x, float y, bool pressed) {
        Press p;
        // Con otro menú delante (la pausa, el Pip-Boy...) los botones son suyos. Y los que lo cierran, hasta soltarlos,
        // no eligen en el de detrás: seguir desde la pausa contestaba la pregunta del examen
        if (w.hookMenuOpen()) {
            select = stickY = stickX = true;
            return p;
        }
        if (w.menuOpen()) {
            const bool up = y > 0.6f, down = y < -0.6f, left = x < -0.6f && !up && !down, right = x > 0.6f && !up && !down;
            if ((up || down) && !stickY) p.move = down ? 1 : -1;
            if ((left || right) && !stickX) p.page = right ? 1 : -1;
            stickY = up || down;
            stickX = left || right;
            p.accept = pressed && !select;
        }
        select = pressed;
        return p;
    }
};

// Se ha pulsado el botón del Pip-Boy. Con partida decide el mundo: si no deja (DisablePlayerControls, otro menú), no se abre.
// false: sin partida, que lo abra el personaje
inline bool askPipBoy(GameWorld* w) {
    if (w) w->openPipBoy();
    return w != nullptr;
}

}  // namespace f3
