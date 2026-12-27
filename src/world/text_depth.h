// A qué distancia van los carteles que se ven delante del jugador (nombres, subtítulos, avisos, menús, brújula).
// Se pintan sin búfer de profundidad: si su plano queda detrás de un personaje o de una pared, tapan lo que cada ojo
// ve más cerca y leerlos marea (Meta: "Displaying information in fully immersive experiences"). Aquí se busca lo más
// cercano detrás de cada cartel y se acercan todos hasta quedar delante. Al acercarlos encogen en la misma proporción
// alrededor de la cabeza: se ven igual de grandes y en el mismo sitio, solo cambia la profundidad.
// Todo en el espacio STAGE (metros, Y arriba, -Z adelante) salvo lo que diga "mundo". Sin GL: lo usa también f3info.
#pragma once
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "world/cell.h"

namespace f3 {

// Un cartel: su base (derecha, arriba y adelante) y dónde cae, en tangentes desde la cabeza (metros a 1 m)
struct TextPanel {
    float right[3] = {1, 0, 0}, up[3] = {0, 1, 0}, fwd[3] = {0, 0, -1};
    float x = 0, y = 0, halfW = 0, halfH = 0;
    float dist = 1.5f;  // la suya, si no hay nada cerca
    // Con sitio propio (menu_place.h): from hace de cabeza, y el cartel no se mueve con ella. still: tampoco se aleja
    bool own = false, still = false;
    float from[3] = {0, 0, 0};
    // De pie, girado yaw alrededor de Y (adelante = (-sin, 0, -cos)), de width x height metros a dist, dy por encima
    static TextPanel upright(float yaw, float width, float height, float dist, float dy);
};

class TextDepth {
public:
    static constexpr float kNearest = 0.24f;  // de aquí no pasa. Meta aconseja 0,5 m: más cerca solo si el personaje lo está
    static constexpr float kGap = 0.92f;      // parte de la distancia al obstáculo a la que se queda
    static constexpr float kReach = 4.0f;     // lo que esté más lejos no estorba a ningún cartel

    // Empieza un fotograma: se vacía. eye: por dónde anda el jugador en el mundo (los de lejos no se miran)
    void begin(const float eye[3]);
    // Un personaje ya posado (world: sus huesos en el espacio del actor)
    void addActor(const CellScene& scene, const Placement& p, const std::vector<NifXform>& world);
    // Un punto suelto del mundo que un cartel no puede dejar delante (después de view)
    void addPoint(const float world[3]);
    // Con el jugador ya en su sitio, y antes de lo de abajo. toStage: mundo -> STAGE, en columnas
    void view(const float head[3], const float toStage[16]);
    // Rayo contra las paredes, en el mundo (dir unitario): distancia, o < 0. Cinco por cartel y fotograma, que en
    // cuatro fotogramas lo recorren entero; como alejarse espera más que eso, basta con que uno de ellos lo encuentre
    std::function<float(const float from[3], const float dir[3], float maxDist)> ray;

    // Lo más cercano en lo que ocupa el cartel, medido hacia su frente; kReach si nada
    float nearest(const TextPanel& p) const;
    // La distancia máxima de los carteles de este fotograma, sin saltos: se acercan enseguida y se alejan con calma
    float update(float dt, const std::vector<TextPanel>& shown);
    float distance() const { return cap_; }

    // Matriz del cartel (cuadro de 1 x 1) a la distancia que toca, en columnas
    void model(const TextPanel& p, float out[16]) const { modelAt(p, p.dist < cap_ ? p.dist : cap_, out); }
    void modelAt(const TextPanel& p, float dist, float out[16]) const;

    // El cartel con el nombre de un personaje: encima de su cabeza, de cara al jugador. pitch: inclinación de la
    // mirada; no sale de ±20° de ella, para que se lea sin buscarlo. ceiling: tangente de la que no sube (avisos).
    // false si no está cerca: se queda donde los demás.
    bool above(uint32_t ref, float dt, float pitch, float ceiling, TextPanel& p);

private:
    struct Box { int node; float lo[3], hi[3]; };  // lo que cubre cada hueso, en su espacio
    struct Solid { float c[8][3]; };               // en el mundo; view lo pasa a STAGE
    struct Top { float pos[3]; };                  // lo más alto de un personaje, en el mundo
    const std::vector<Box>& boxes(const CellScene& scene, const Placement& p, size_t nodes);
    std::map<std::string, std::vector<Box>> boxes_;
    std::vector<Solid> solids_, staged_;
    std::map<uint32_t, Top> tops_;
    float eye_[3] = {0, 0, 0}, head_[3] = {0, 0, 0}, toStage_[16] = {};
    float cap_ = kReach, farther_ = 0;
    bool shown_ = false, still_ = false;
    const float* origin(const TextPanel& p) const { return p.own ? p.from : head_; }
    unsigned turn_ = 0;  // qué rayos tocan en este fotograma
    uint32_t named_ = 0;
    float anchor_[3] = {0, 0, 0};  // en el mundo: así no se arrastra cuando el jugador gira o anda
};

}  // namespace f3
