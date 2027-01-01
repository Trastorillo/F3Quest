// Objetos que no son del juego, sino de F3Quest. Se leen como los del ESM (EsmFile::byFormId, subRecords), pero no están en
// records(): cuántos registros hay es parte de las partidas y del cooperativo, y tiene que seguir siendo lo que traen los datos.
#pragma once
#include <cstdint>

namespace f3 {

class EsmFile;

// El byte alto no lo usa ningún plugin (van desde 00 en orden de carga) ni lo que se crea jugando (FF)
constexpr uint32_t kRepairKit = 0xF3000800;  // Power Armor Repair Kit (CharacterSystem::useRepairKit)

constexpr uint32_t kWandererBase = 0xF3000810;  // Trastorillo (world/wanderer.h)
constexpr uint32_t kWandererWalk = 0xF3000811;  // y su paseo
constexpr uint32_t kMegatonBomb = 0x00014BC8;   // la bomba, en medio de Megaton: su paseo es alrededor

// El armario del Vertibird: uno para todos, de esta partida. Está en una celda a la que no se va; se abre desde los asientos
constexpr uint32_t kLockerCell = 0xF3000F00, kLockerBase = 0xF3000F01, kLockerRef = 0xF3000F02;

// El museo de origami (world/whale.h): una trampilla entre las rocas, bajo el tren parado al oeste de Shalebridge, escondida hasta
// que Trastorillo dice dónde está, y una galería hecha con las piezas de los refugios. Las figuras, en world/origami.cpp
constexpr uint32_t kMuseumCell = 0xF3001000;
constexpr uint32_t kMuseumHatch = 0xF3001001;   // en el Yermo
constexpr uint32_t kMuseumDoor = 0xF3001002;    // la de dentro
constexpr uint32_t kMuseumRefs = 0xF3001010;    // y lo demás, en orden
inline constexpr char kMuseumName[] = "F3QOrigamiMuseum";
constexpr float kMuseumAt[3] = {-115700, 61640, 14207};  // la trampilla; z: la del suelo
// La galería: casillas de 256 unidades; el foso, en medio, de la 1 a kMuseumRows - 2, y la entrada por -Y
constexpr float kMuseumTile = 256;
constexpr int kMuseumRows = 9, kMuseumSide = 2;
constexpr float kMuseumStand = 61;  // lo que levantan las peanas

struct MuseumStand {
    float x, y, yaw;  // yaw: hacia dónde mira la figura
};
constexpr int kMuseumStands = 23;
MuseumStand museumStand(int i);

void addOwnRecords(EsmFile& esm);

}  // namespace f3
