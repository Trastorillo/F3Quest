// Los menús que van delante de la cabeza (pausa, balizas, amigos, muerte) con la letra del juego, leída de la copia del jugador.
// Mismas líneas y mismos botones que el panel de texto (android/pipboy.cpp), con más del doble de puntos. Sin GL: lo pinta en otro
// hilo android/pipboy.cpp, y en el PC, f3info red internet pausa.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "world/char_menus.h"
#include "world/menu_tiles.h"

namespace f3 {

class PauseView {
public:
    static constexpr int kW = 960, kH = 760;
    // Metros: un poco más lejos y más grande que el panel de texto (0,5 m de ancho a 0,6 m)
    static constexpr float kAway = 1.0f, kWide = 0.97f;
    explicit PauseView(const GameData& data);
    bool ready() { return doc_.lineHeight(kFont) > 0 && doc_.lineHeight(kSmall) > 0; }  // false: le faltan las letras
    // Lienzo RGBA, fila 0 arriba. rgb: color de los menús. Devuelve las filas a la vista, para las pruebas
    int render(const MenuScreen& m, const float rgb[3], std::vector<uint8_t>& out);
    const MenuHits& hits() const { return hits_; }  // las zonas de lo último pintado

private:
    static constexpr int kFont = 4, kSmall = 2;  // la grande y la normal, las dos sin brillo alrededor: se leen mejor
    void text(std::vector<uint8_t>& out, int font, float x, float y, const std::string& s, const float rgb[3]);
    std::string fit(int font, std::string s, float width);  // cortado con puntos si no cabe
    std::vector<std::string> wrap(int font, const std::string& s, float width);
    MenuDoc doc_;
    MenuHits hits_;
    KeptScroll kept_;
};

}  // namespace f3
