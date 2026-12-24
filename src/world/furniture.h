// Muebles que se usan (FURN): sus sitios, dónde queda quien los ocupa y con qué animaciones.
// Las medidas salen del ESM (GMST fFurnitureMarkerNN...), una por tipo de marca: una banqueta no es una silla.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "data/nif.h"

namespace f3 {

class EsmFile;
class GameData;

enum class SitPhase { kNone, kEnter, kSeated, kExit };

// Ficheros .kf de una postura: estar en el asiento, sentarse y levantarse. Vacíos: no la hay.
struct SeatClips {
    std::string pose, enter, exit;
};

// Un sitio de un mueble. La marca es donde se pone de pie, mirando a markYaw, antes de sentarse; pos y yaw, donde queda.
struct SeatSpot {
    int type = 0;  // 1 a 6 camas, 11 a 14 silla (izquierda, derecha, detrás, delante), 15 banqueta, 16 cápsula, 17 suelo,
                   // 18 atado, 19 pared, 20 barra (niño); más de 20: de pie haciendo algo
    float mark[3] = {0, 0, 0}, markYaw = 0;
    float pos[3] = {0, 0, 0}, yaw = 0;
    bool bed() const { return type > 0 && type < 10; }
    bool seat() const { return type >= 10 && type <= 20; }
};

// Marcas del modelo de un mueble, en su orden. false: no tiene, y no se puede usar.
bool furnitureMarks(const EsmFile& esm, const GameData& data, uint32_t base, std::vector<FurnitureMarker>& out);

// Lo que dura un PlayGroup en el modelo de una base (en bucle, sin fin), o < 0 si no lo trae. Para las herramientas,
// que no montan las celdas; en las gafas lo dice DoorAnimator.
float modelGroupTime(const EsmFile& esm, const GameData& data, uint32_t base, int group);

// El grupo en bucle que el modelo lleva puesto al cargarlo sin que nadie se lo pida (SpecialIdle o Idle), o < 0
int modelRestGroup(const EsmFile& esm, const GameData& data, uint32_t base);

// Los sitios que el mueble tiene puestos (MNAM), en sus ejes
std::vector<SeatSpot> seatSpots(const EsmFile& esm, uint32_t base, const std::vector<FurnitureMarker>& marks);

// Un sitio en el mundo, con el mueble en pos y girado yaw
SeatSpot placeSeat(const SeatSpot& local, const float pos[3], float yaw);

}  // namespace f3
