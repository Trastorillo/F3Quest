// Cuándo hay que pintar y cuándo enseñar los menús que van delante de la cabeza, que se pintan en otro hilo (android/pipboy.cpp,
// updateFront). Vale cualquier pintado empezado con el menú ya abierto, aunque los datos hayan cambiado mientras tanto: antes el
// primero tenía que estar al día, y con algo cambiando al jugador en cada fotograma el menú se quedaba abierto, invisible y con
// los botones. Lo prueba f3info red internet pausa.
#pragma once
#include <cstdint>

namespace f3 {

class FrontPaint {
public:
    // Se acaba de abrir: lo que hay pintado, o a medio pintar, es de otro menú
    void open() { ++turn_, shown_ = false, asked_ = false; }
    // Se empieza un pintado con los datos de ahora
    void start(uint32_t revision) { revision_ = revision, asked_ = true, painting_ = turn_; }
    // Ha acabado. true: hay que enseñarlo
    bool done() { return painting_ == turn_ ? shown_ = true : false; }
    // Con el otro hilo libre: hace falta pintar
    bool stale(uint32_t revision) const { return !asked_ || revision != revision_; }
    bool shown() const { return shown_; }

private:
    unsigned turn_ = 0, painting_ = 0;
    uint32_t revision_ = 0;
    bool shown_ = false, asked_ = false;
};

}  // namespace f3
