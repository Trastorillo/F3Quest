// La pantalla de radio del Vertibird: emisoras de internet de todo el mundo, las del directorio que usa la página Radio Mundial de
// Trastorillo. Se maneja señalando (menu_pointer.h) desde los dos asientos de delante, y suena la misma para todos los que van a
// bordo: entre las gafas solo viaja el número de la emisora (net::Radio), y cada una la busca y la pone por su cuenta. Aquí, qué se
// ve y qué se elige, sin red ni Android; en las gafas la pone android/world_radio.h, y en el PC lo comprueba f3info vertibird <Data> radio.
#pragma once
#include <functional>
#include <string>
#include <vector>

#include "net/protocol.h"
#include "world/menu_pointer.h"
#include "world/text_canvas.h"

namespace f3 {

class CabinRadio {
public:
    static constexpr int kWide = 416, kHigh = 252, kRows = 5;
    enum State { kOff, kTuning, kOn, kFailed };
    std::function<void(const std::string& code)> look;  // pedir una lista: "?" los países, "" las más oídas, o las de ese país
    std::function<void(const std::string& id)> play;    // vacío: apagarla

    // A bordo o fuera de él: al subir pide la primera lista y suena lo que haya puesto; al bajar se calla
    void aboard(bool yes);
    void give(const std::string& list);                 // la lista que ha llegado (WorldRadio.list)
    void hear(int state, const std::string& name);      // cómo va la que suena
    void update(float dt);
    // Lo que han puesto los demás. La última elección gana; tomarla no la cambia
    bool adopt(const f3net::Radio& theirs);
    void forget() { tuned_ = {}, name_.clear(), apply(); }  // al entrar en otra partida o salir de ella
    const f3net::Radio& tuned() const { return tuned_; }
    bool press(const MenuHit& hit);
    void scroll(int rows);
    float volume() const { return float(volume_) / 10; }

    // Si ha cambiado algo desde la última vez, lo pinta. over: lo que se señala, o nullptr
    bool draw(vrtext::Canvas& c, MenuHits& hits, const MenuHit* over);

private:
    enum Button { kPlace, kSwitch, kPrev, kNext, kQuieter, kLouder };
    struct Item { std::string id, name, info; };
    void open(const std::string& code, const std::string& title);
    void tune(const std::string& id, const std::string& name);
    void apply();
    std::vector<Item> items_;
    std::string code_ = "", title_ = "WORLD TOP", playing_;  // playing_: la que se le ha dicho a play
    bool aboard_ = false, waiting_ = false, broken_ = false, asked_ = false, dirty_ = true;
    int first_ = 0, volume_ = 6, state_ = kOff, over_ = -1;
    float retry_ = 0;
    f3net::Radio tuned_;
    std::string name_;
};

}  // namespace f3
