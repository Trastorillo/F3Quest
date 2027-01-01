// Sombras del sol (y de la luna), fuera y en modo Quality: lo que hay alrededor del jugador, visto desde el sol, en un mapa de
// profundidad. Lo que queda más lejos del sol que lo apuntado está en sombra: pierde la luz del sol y le queda la del cielo.
// El sol tarda en moverse y los edificios no se mueven: el mapa se hace a trozos, unos cuantos objetos por fotograma, y se
// cambia por el anterior cuando está entero. Los personajes no salen en él; llevan su mancha (ground_shadow.h).
// Hay dos: el de cerca, fino, y otro ancho y basto para lo de lejos, que hace de relevo donde acaba el primero. En el ancho, los
// edificios lejanos (LOD) dan la sombra también donde ya está el de verdad: así no cambia al llegar.
// Sin OpenGL: la gráfica lo pinta en android/sun_gl.h, y tools/preview.cpp, con SunDepth. La fórmula del final, igual en los dos.
#pragma once
#include <functional>
#include <string>
#include <vector>

#include "data/dds.h"
#include "data/nif.h"
#include "world/cell.h"

namespace f3 {

struct SunShadow {
    static constexpr int kSide = 2048;             // puntos de lado
    static constexpr float kReach = 4500;          // del centro al borde, y del ojo a donde se acaban: 64 m, unos 6 cm por punto
    static constexpr float kDepth = 14000;         // hacia el sol y hacia el otro lado
    static constexpr float kMoved = 700;           // lo que se aparta el jugador antes de rehacerlo
    static constexpr float kFlyMoved = 1500;       // y volando: a donde no llega, llega el ancho
    static constexpr float kTurned = 0.9999976f;   // y lo que gira el sol (coseno de 0,125 grados: un segundo de juego normal)
    static constexpr float kLift = 8;              // se mira un poco por encima de la superficie, que si no se da sombra a sí misma
    static constexpr float kFade = 0.12f;          // se apaga en el último trozo antes del borde
    static constexpr float kLeast = 24;            // radio de lo más pequeño que sale; lo menor lleva su mancha
    static constexpr float kSmall = 0.015f;        // y de lejos, según lo que se aleja: a 50 m, lo que no llega a 1,5 m de ancho
    static constexpr float kSoft = 0.8f;           // separación de las cuatro lecturas, en puntos
    static constexpr float kNear = 900, kBlend = 500;  // las cuatro, hasta 13 m del ojo; se van juntando, y más allá basta una

    // El ancho: 514 m, un metro por punto, y solo lo grande. Se aguanta más antes de rehacerlo, que de lejos no se nota
    static constexpr float kWide = 36000, kWideLift = 90, kWideLeast = 350, kWideMoved = 5400;
    static constexpr float kWideTurned = 0.9998477f;  // un grado: ocho segundos

    float reach = kReach;
    static constexpr int kWideSide = 1024;
    bool wide() const { return reach > kReach; }
    int side() const { return wide() ? kWideSide : kSide; }
    float depth() const { return wide() ? reach * 1.5f : kDepth; }  // con el sol bajo, lo del borde queda casi a esa distancia

    float m[16] = {};      // mundo -> 0..1 en los tres ejes, por columnas; z crece alejándose del sol
    float center[3] = {}, sun[3] = {0, 0, 1};

    void aim(const float at[3], const float toSun[3], float reach = kReach);
    // ¿Hay que hacer otro para este sitio y este sol?
    bool stale(const float at[3], const float toSun[3], bool flying = false) const;
    // ¿Cae dentro, él o su sombra?
    bool covers(const float at[3], float radius) const;
    void project(const float world[3], float out[3]) const;
    // Lo que se pinta en este mapa
    bool takes(const Placement& p) const;

    // Lo que da sombra: lo macizo. key: la clave del modelo (modelKeys)
    static bool casts(const std::string& key);
    // Muchos triángulos y poca sombra de lejos: los escombros, y los árboles, que en el ancho ya van los lejanos (dos láminas)
    static bool fussy(const std::string& key) { return key.find("landscape\\trees") != std::string::npos || key.find("\\rubble") != std::string::npos; }
    static bool casts(const NifShape& s) { return (!s.alphaBlend || s.alphaTest) && !s.unlit && !s.hair && !s.startsHidden && !s.indices.empty(); }
    static bool casts(const Placement& p) { return !p.actor && !p.hidden && p.model >= 0 && p.radius >= kLeast; }
};

// El mapa, hecho en el procesador (solo para el PC)
class SunDepth {
public:
    // pick: qué sale, en vez de SunShadow::takes
    void build(const SunShadow& s, const CellScene& scene, const std::vector<Image>& images, const std::function<bool(size_t placement)>& pick = {});
    // Cuánto sol llega: 0 en sombra, 1 al sol. far: lo que hay hasta el ojo
    float seen(const float world[3], const float normal[3], float far = 0) const;
    int drawn = 0;
    long triangles = 0;
    const SunDepth* beyond = nullptr;  // el ancho, para donde este se acaba

private:
    SunShadow at_;
    std::vector<float> depth_;
};

}  // namespace f3
