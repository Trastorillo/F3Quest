// Las balas que quedan, junto al arma del jugador: arriba a la derecha de ella, de cara a los ojos, con la letra y el
// color del visor del juego. Como en el original, cargador/reserva; lo que se lanza o se pone, solo cuántas hay.
// Sin GL: lo pinta android/combat_vr.cpp y en el PC, f3info punteria balas.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "world/menu_tiles.h"

namespace f3 {

class CombatWorld;
struct NifXform;
struct PlayerBody;

// Vacío: el arma no gasta munición (o no hay arma)
std::string ammoText(const CombatWorld& w);

class AmmoLabel {
public:
    static constexpr int kW = 288, kH = 80;  // lienzo; el texto empieza en el borde izquierdo
    explicit AmmoLabel(const GameData& data);
    bool ready() { return doc_.lineHeight(kFont) > 0; }  // false: a la copia del jugador le falta la letra
    // Lienzo RGBA con transparencia, fila 0 arriba. rgb: color del visor
    void render(const std::string& text, const float rgb[3], std::vector<uint8_t>& out);
    // Cuadro de 1 x 1 -> mundo, en columnas. weapon: la pose del arma sin el gesto del retroceso (no baila al disparar);
    // head, yaw: los ojos y hacia dónde miran (como el giro del jugador, + a la izquierda)
    void place(const PlayerBody& b, const NifXform& weapon, const float head[3], float yaw, float out[16]);

private:
    static constexpr int kFont = 8;  // la de los números del visor (hud_main_menu.xml)
    MenuDoc doc_;
    std::string measured_;           // arma de la que es la caja
    float lo_[3] = {0, 0, 0}, hi_[3] = {0, 0, 0};
};

}  // namespace f3
