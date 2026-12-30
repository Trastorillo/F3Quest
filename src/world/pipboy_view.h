// Pantallas del Pip-Boy (STATS, ITEMS y DATA) pintadas con los menús de la copia del jugador (menu_tiles.h). Sin GL:
// CharacterMenus::pipState() saca una foto de lo que hay que enseñar y PipboyView la pinta, si hace falta en otro hilo.
#pragma once
#include <atomic>
#include <memory>
#include <string>
#include <vector>

#include "world/menu_tiles.h"

namespace f3 {

struct CollisionTri;

struct PipRow {
    std::string text, value, extra;  // extra: (+) o (-) si algo lo sube o lo baja
    bool mark = false, dim = false;
    bool action = false;             // fila de las acciones de un objeto
};

// Punto de un mapa: u, v de 0 a 1 sobre su dibujo
struct PipDot {
    enum Kind { kPlace, kHidden, kDoor, kQuest, kMarker, kFriend };
    float u = 0, v = 0;
    int kind = kPlace, type = 0;     // type: dibujo del marcador (TNAM)
    std::string name;
    bool selected = false;
    float light = 1;
    int row = -1;                    // el renglón que la elige
};

// Geometría de alrededor del jugador para el mapa local
struct PipLocal {
    float x0 = 0, y0 = 0, size = 1;  // esquina de abajo a la izquierda y lado, en unidades del juego
    float feet = 0;                  // altura del jugador
    std::vector<CollisionTri> tris;
    // Niebla: lo visto (0-1) en las esquinas de una cuadrícula alineada con el mundo; fogW por fila. Vacío: sin niebla
    float fogX = 0, fogY = 0, fogStep = 256;
    int fogW = 0;
    std::vector<float> fog;
};

struct PipState {
    enum Tab { kStats, kItems, kData };
    enum { kStatus, kSpecial, kSkills, kPerks, kGeneral };
    enum { kLocalMap, kWorldMap, kQuests, kNotes, kRadio };
    int tab = 0, sub = 0;
    std::vector<PipRow> rows;
    int selected = 0;
    int scroll = 0;                  // renglones del texto que se han pasado
    bool reading = false;
    bool pointing = false;           // con un puntero (menu_pointer.h): la lista se queda quieta
    int dragged = 0;
    // Cabecera
    std::string level, hp, ap, xp, weight, dr, caps, place, date;
    // Estado: 0 CND, 1 RAD, 2 EFF
    int status = 0, face = 0;
    float limbs[6] = {1, 1, 1, 1, 1, 1};  // cabeza, torso, brazos (izq., der.), piernas (izq., der.)
    int limb = -1;                   // la que se está eligiendo para curarla (-1: ninguna)
    std::string player, stimpaks, radaways, radx, radResist;
    float rads = 0;
    std::vector<std::pair<std::string, std::string>> radEffects;  // (cuánto, qué)
    int karma = 0;                   // 0 muy malo ... 2 neutral ... 4 muy bueno
    std::string karmaTitle, karmaValue;
    // Lo elegido
    std::string icon, text, image;
    std::string buttonA, buttonY;    // vacío: no se enseña
    // Objeto
    struct Item {
        bool shown = false;
        std::string damage, dr, weight, value, ammo, ammoCount, effects;
        float condition = -1;
    } item;
    // Mapas
    std::string mapTexture, highlight;
    std::vector<PipDot> dots;
    float meU = 0.5f, meV = 0.5f, yaw = 0, atU = 0.5f, atV = 0.5f, zoom = 1;
    std::shared_ptr<const PipLocal> local;
    // Misiones: objetivos de la elegida
    std::vector<PipRow> objectives;
    bool tuned = false;
    float wave = 0;                  // cuánto se ha corrido la onda (en anchos de su dibujo) y cuál de los tres es
    int waveImage = 0;
    bool keyring = false;            // con el llavero abierto
};

class PipboyView {
public:
    static constexpr int kW = 1008, kH = 720;  // la proporción de la pantalla del modelo (7,7 × 5,5 cm)
    explicit PipboyView(const GameData& data);
    bool load(std::string* error = nullptr);   // false: a la copia del jugador le faltan los menús
    void setColor(const float rgb[3]) { for (MenuDoc& d : doc_) d.setColor(rgb); }  // sRGB, 0-255
    void render(const PipState& s, std::vector<uint8_t>& out);  // RGBA, kW × kH
    // Cuántos pasos se puede bajar el texto de lo último pintado
    int textEnd() const { return textEnd_; }
    const MenuHits& hits() const { return hits_; }  // las zonas de lo último pintado
    bool cardFits() const { return cardFits_; }  // DAM y DR de lo último pintado caben en su casilla con el signo

private:
    using Rows = std::vector<PipRow>;
    void list(MenuDoc& d, MenuTile* box, const char* templ, const char* item, const Rows& rows, int selected, float width,
              const std::function<void(MenuTile*, const PipRow&)>& each, int steps = 0);  // steps: bajada, sin ninguna elegida
    void scrollText(MenuDoc& d, MenuTile* bar, MenuTile* text, float visible, int scroll);
    void stats(const PipState& s);
    void items(const PipState& s);
    void data(const PipState& s);
    void map(const PipState& s, bool world);
    void tabs(MenuDoc& d, const char* line, const std::vector<std::string>& names, int current);
    void button(MenuDoc& d, const char* name, const std::string& text, int icon);
    void collect(const PipState& s);

    const GameData& data_;
    MenuDoc doc_[3];
    std::shared_ptr<const PipLocal> drawn_;  // mapa local que ya está en la textura
    std::vector<uint8_t> canvas_;
    MenuHits hits_;
    bool pointing_ = false;
    int dragged_ = 0, draggedSeen_ = 0;
    std::string keptOf_;
    float kept_ = 0;
    std::atomic<int> textEnd_{0};
    std::atomic<bool> cardFits_{true};
};

// El mapa local visto desde arriba (gris, RGBA de n × n)
std::vector<uint8_t> drawLocalMap(const PipLocal& l, int n);

}  // namespace f3
