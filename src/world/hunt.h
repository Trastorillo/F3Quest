// Las cacerías de fin de semana: de viernes a domingo hay un behemoth señalado en el mapa, en uno de los sitios donde los pone el juego.
// Si el de allí sigue vivo, es ese; si ya lo han matado, ha llegado otro. Valen solo o con amigos: la partida que manda es la del
// anfitrión, y con cada invitado le acompaña un supermutante más. No son del juego, son de F3Quest.
// El día lo dice el reloj de las gafas. Lo que pasa en la partida, en hunt.cpp (GameWorld::runHunt).
#pragma once
#include <cstdint>
#include <ctime>
#include <string>
#include <vector>

namespace f3 {

struct HuntSite {
    uint32_t ref;            // el behemoth que pone ahí el juego (Fallout3.esm)
    const char* name;        // cómo se dice en el aviso
    bool quest;              // vivo es cosa de una misión: no se señala hasta que muera
    bool company;            // los supermutantes no pintan nada con él si aún es el de siempre (Evergreen Mills: es de los raiders)
    float mates[3][3];       // dónde espera cada acompañante: sobre la malla de andar (f3info caceria <Data> sitios)
};
constexpr int kHuntSites = 5;
const HuntSite& huntSite(int i);

struct HuntClock {
    enum Mode { Auto, On, Off } mode = Auto;  // Port Dev
    int turn = 0;                             // cada vez que se enciende a mano es otra
    // Qué fin de semana es, desde 1970; 0: entre semana
    static int weekendOf(const std::tm& day);
    int weekend(std::time_t now) const;
    void cycle() { mode = Mode((int(mode) + 1) % 3), turn += mode == On; }
    const char* label() const { return mode == Auto ? "AUTO" : mode == On ? "ON" : "OFF"; }
};

// La de una partida (sección HUNT)
struct Hunt {
    static constexpr int kCaps = 250;         // por cada uno que la juega
    int weekend = 0;                          // la última que ha habido aquí
    int site = -1;                            // en marcha: dónde; -1, no la hay
    uint32_t ref = 0;
    bool fresh = false;                       // no es el que puso el juego
    bool told = false;
    std::vector<uint32_t> mates;
    bool on() const { return site >= 0; }
};

namespace hunt_text {
constexpr const char* kTitle = "BEHEMOTH HUNT";
constexpr const char* kDone = "Behemoth hunt complete. The caps are on the body.";
constexpr const char* kOver = "The behemoth has moved on. The hunt is over.";
std::string sighted(const std::string& where);
}  // namespace hunt_text

}  // namespace f3
