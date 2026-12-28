// Pantallas de carga del juego: qué fichas del ESM (LSCR) tocan según a dónde se va, cuándo pasa cada una y el lienzo
// de menus\loading_menu.xml con sus textos. La ilustración la pasa el lector de microfichas (menu_slides.h). Aquí no
// hay GL: lo pone en las gafas android/load_screen_vr.h, y lo prueba "f3info carga".
//
// Reglas, las del original:
//   - a un interior, cruzando una puerta o por un guion: solo la rueda, sobre negro
//   - a un exterior (nunca andando dentro de él) o al cargar una partida: fichas y datos del personaje
//   - en la partida nueva, las fichas del menú principal y sin datos del personaje
#pragma once
#include <cstdint>
#include <random>
#include <string>
#include <utility>
#include <vector>

#include "world/menu_slides.h"
#include "world/menu_tiles.h"

namespace f3 {
class EsmFile;
class GameData;

struct LoadCard {
    uint32_t id = 0;
    bool mainMenu = false;         // marca 0x400: sale en el menú principal
    std::string icon, text;        // ruta como viene en el ESM (dentro de textures\); texto como viene en el ESM (data/charset.h)
    std::vector<uint32_t> places;  // LNAM: celdas y mundos donde sale. Sin ninguno: en cualquier sitio
};

class LoadCards {
public:
    // De fábrica en el .ini del juego (sección Loading): iMaxScreens, iMaxScreens_MainMenu, iNumLocationSpecificScreens
    static constexpr int kMax = 4, kMaxMainMenu = 20, kOfPlace = 1;
    void load(const EsmFile& esm, const GameData& data);
    const std::vector<LoadCard>& all() const { return all_; }
    // Las de una carga, por orden. place: la celda interior, o el mundo si es un exterior (0: ninguno).
    // onlyPlace: SetLocationSpecificLoadScreensOnly. Nunca vacía: sin ninguna, la ilustración de bienvenida sin texto
    std::vector<LoadCard> pick(uint32_t place, bool mainMenu, bool onlyPlace, std::mt19937& rng) const;
    // Número de la placa: sale de la ruta de la ilustración
    static int plate(const std::string& icon);

private:
    std::vector<LoadCard> all_;
};

// El personaje, como sale a la derecha. objective, como viene en el ESM
struct LoadPlayer {
    std::string objective;
    int level = 1;
    float progress = 0;  // del nivel, 0 a 1
    std::vector<std::pair<std::string, double>> counters;  // los de STATS > GENERAL
};

// El pase de fichas: la primera entra con «Left»; cada 10 s, «Forward» y «Backward» por turnos entre las dos tiras del
// lector. El texto sale cuando la ilustración ya está en su sitio.
class LoadShow {
public:
    static constexpr double kCardSeconds = 10, kStatSeconds = 10;  // fLoadingBkgdUpdateInterval, fLoadingTextUpdateInterval
    static constexpr int kStats = 3;                               // contadores a la vez
    void start(int cards, double now);
    // nextReady: ya está leída la ilustración de next(). true: cambia el texto (hay que repintar el lienzo)
    bool update(double now, const MenuSlides& slides, bool nextReady);
    MenuSlides::Move move() const { return move_; }
    float time(double now) const { return float(now - moveStart_); }
    int card(int slot) const { return slot_[slot]; }   // ficha de cada tira (0: Slide01, 1: Slide02)
    int text() const { return text_; }                 // ficha cuyo texto se ve, -1 ninguna
    int next() const { return next_; }                 // la que hay que tener leída, -1 ninguna
    int nextSlot() const { return 1 - at_; }
    int stats() const { return stats_; }               // primer contador de los que se ven

private:
    int cards_ = 0, at_ = 0, text_ = -1, next_ = -1, stats_ = 0;
    int slot_[2] = {0, -1};
    bool settled_ = false;
    MenuSlides::Move move_ = MenuSlides::kEnter;
    double moveStart_ = 0, settledAt_ = 0, statsAt_ = 0;
};

// loading_menu.xml: los textos, la barra del nivel y el sitio de la rueda
class LoadView {
public:
    struct State {
        const LoadCard* card = nullptr;      // la del texto y la placa, si ya se ven
        const LoadPlayer* player = nullptr;  // sin él no se ven sus datos
        int stats = 0;                       // primer contador
        std::vector<int> order;              // orden de los contadores
    };
    explicit LoadView(const GameData& data) : doc_(data) {}
    bool load(std::string* error = nullptr);
    void render(const State& s, std::vector<uint8_t>& out);  // transparente, color ya multiplicado por el alfa
    float fadeSeconds() const { return fade_; }
    // Origen y escala de la rueda en el lienzo (MenuWheel::at)
    const float* wheel() const { return wheel_; }
    const float* color() const { return doc_.color(); }  // el de interfaz (0 a 255), que también tiñe la rueda

private:
    MenuDoc doc_;
    float fade_ = 0.75f, wheel_[3] = {640, 800, 1};
};

}  // namespace f3
