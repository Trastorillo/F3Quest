// Figuras de origami de adorno sobre algunas mesas (y un reloj en una pared). No son del juego: las ha plegado y escaneado el autor de F3Quest y van
// en android/assets/origami.pak (lo hace tools/origami/empaqueta.py). Son objetos fijos sin referencia: ni se cogen ni
// salen en las partidas guardadas. Sin el fichero cargado, no hay ninguna.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "world/cell.h"

namespace f3 {

class CollisionWorld;

struct OrigamiSpot {
    const char* cell;    // EditorID de la celda interior
    const char* figure;  // nombre en el fichero
    float x, y, z;       // donde se apoya (unidades del juego)
    float yaw;           // hacia dónde mira, en grados (0: +Y, como las referencias)
    float cm;            // su lado mayor
    bool wall = false;   // colgada: (x, y) en la pared y z abajo del todo; yaw, hacia dónde da la pared
};
const std::vector<OrigamiSpot>& origamiSpots();
const std::vector<OrigamiSpot>& againSpots();   // las mismas en otra celda, por si la suya ya no se pisa: cuentan como la misma
const std::vector<OrigamiSpot>& museumSpots();  // las del museo (data/own_records.h): están todas, y no cuentan como encontradas

// La nota que se lee al acercarse y pulsar A
struct OrigamiNote {
    const char* figure;
    const char* title;
    const char* designer;  // "" si no se sabe
};
const OrigamiNote* origamiNote(const std::string& figure);
std::string origamiNoteText(const OrigamiNote& note);

// La figura de esa celda que se tiene delante, a la distancia de las demás cosas (GameVr::aimedUsable); null si ninguna.
// eye: los ojos; feet: la altura del suelo; dir: hacia dónde se mira (unitario). direct: se la mira a ella, y entonces manda
// sobre lo que haya alrededor (una taza, quien esté detrás de la barra)
const OrigamiSpot* aimedOrigami(const std::string& cell, const float eye[3], float feet, const float dir[3], bool* direct,
                                const CollisionWorld* walls = nullptr);

// Una vez, al arrancar. false si no es un fichero de figuras
bool loadOrigami(const std::vector<uint8_t>& bytes);
size_t origamiCount();
bool origamiHas(const std::string& figure);
const NifModel* origamiModel(const std::string& figure);  // su lado mayor mide 1; nullptr si no está
// La textura de una figura ("textures\\origami\\<figura>.dds"). La usa GameData
bool origamiFile(const std::string& path, std::vector<uint8_t>* out);
// Pone en la escena las figuras de su celda. Al final de buildCell: no cambia los índices de lo demás
void addOrigami(CellScene& scene);
void placeOrigami(CellScene& scene, const OrigamiSpot& spot);

}  // namespace f3
