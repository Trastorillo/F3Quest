// Brújula del visor (HUDMainMenu del juego): el rumbo de la mirada y lo que hay alrededor. Sin GL:
//   - Compass (hilo del juego) junta lo que se marca: sitios, objetivos, tu marcador y personajes, y el amigo con el que se juega.
//   - CompassView la monta con el menú y las texturas de la copia del jugador (menus\main\hud_main_menu.xml) y da los
//     cuadros que hay que pintar; en las gafas los pinta android/compass_vr.cpp y en el PC, f3info brujula.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "data/dds.h"

namespace f3 {

class CharacterSystem;
class CombatWorld;
class GameData;
class GameWorld;

// Todo lo que se puede querer cambiar de ella está aquí. El sitio es provisional: abajo a la izquierda, como en el
// original, pero dentro de los ±29° × ±27° en que Meta recomienda dejar lo importante.
// Se apaga sin recompilar con un fichero "sin_brujula" en Android/data/io.f3quest/files (como sin_exposicion).
struct CompassStyle {
    bool enabled = true;
    float right = -17;       // centro, en grados desde el de la vista: a la derecha (negativo: izquierda) y hacia arriba
    float up = -21.5f;
    float width = 22;        // ancho en grados
    float distance = 1.5f;   // metros: la de los demás carteles
    float alpha = 0.85f;
    bool needPipBoy = true;  // sin el Pip-Boy no hay brújula (elección nuestra: no se sabe si el original la esconde)
};
inline constexpr CompassStyle kCompass{};

// Del lienzo de la brújula (unidades del menú) al espacio de la cabeza (metros, -Z delante), en columnas
void compassToHead(float m[16], const CompassStyle& s = kCompass);

struct CompassMark {
    enum Kind { kActor, kPlace, kKnown, kMine, kQuest, kFriend, kKinds };  // en el orden en que se pintan; kKnown: sitio ya descubierto; kFriend: con quien se juega
    Kind kind = kPlace;
    float pos[3] = {0, 0, 0};
    bool hostile = false;
};

struct CompassInfo {
    bool shown = false;      // el juego la deja ver ahora (los menús de las gafas los mira quien la pinta)
    float north = 0;         // hacia dónde cae el norte de la celda (radianes, como el giro del jugador)
    std::vector<CompassMark> marks;
};

class Compass {
public:
    // Cada fotograma. Los sitios y los objetivos se miran cada medio segundo; los personajes se mueven siempre
    const CompassInfo& update(float dt, GameWorld& w, CharacterSystem* cs, const CombatWorld* combat);
    void refresh() { wait_ = 0; }

private:
    CompassInfo info_;
    size_t still_ = 0;       // cuántas de las marcas no son personajes
    float wait_ = 0;
};

// Trozo de la textura (0-1) en un sitio del lienzo de la brújula (unidades del menú, y hacia abajo)
struct CompassQuad {
    float x, y, w, h, u0, v0, u1, v1;
    float alpha = 1;
    bool alt = false;        // con el color de aviso (enemigos)
};

class CompassView {
public:
    static constexpr int kW = 369, kH = 150;           // la parte de la esquina que ocupa (HitPoints en el menú)
    static constexpr float kMain[3] = {26, 255, 128};  // colores de fábrica del visor (ajustes del juego, sRGB)
    static constexpr float kAlt[3] = {255, 67, 42};
    static constexpr float kDegrees = 360.0f / 1024;   // la tira da la vuelta entera en 1024
    explicit CompassView(const GameData& data) : data_(data) {}
    bool load(std::string* error = nullptr);  // false: a la copia del jugador le faltan el menú o los dibujos
    const Image& atlas() const { return atlas_; }  // todos los dibujos juntos: se pinta de una vez
    // me, yaw: dónde está y hacia dónde mira (0 al +Y, a derechas)
    void build(const CompassInfo& c, const float me[3], float yaw, std::vector<CompassQuad>& out) const;
    float centre() const { return left_ + kNorthAt * 1024; }  // x del rumbo al que se mira
    // Rumbo de un punto respecto a la mirada, en grados (-180 a 180, + a la derecha)
    static float bearing(const float me[3], const float at[3], float yaw);
    static float heading(float yaw, float north);  // 0-360, 90 al este

private:
    static constexpr float kNorthAt = 0.15f;  // la tira se corre esta parte de su ancho: el rumbo queda bajo la flecha
    struct Piece { int x = 0, y = 0, w = 0, h = 0; };
    struct Icon { Piece tex; float x = 0, y = 0, w = 0, h = 0; bool scaled = false; };
    void add(std::vector<CompassQuad>& out, const Icon& i, float x, float alpha, bool alt) const;
    const GameData& data_;
    Image atlas_;
    Icon bracket_, strip_, icon_[CompassMark::kKinds];
    float left_ = 0;
};

}  // namespace f3
