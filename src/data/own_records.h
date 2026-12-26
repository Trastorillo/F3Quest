// Objetos que no son del juego, sino de F3Quest. Se leen como los del ESM (EsmFile::byFormId, subRecords), pero no están en
// records(): cuántos registros hay es parte de las partidas y del cooperativo, y tiene que seguir siendo lo que traen los datos.
#pragma once
#include <cstdint>

namespace f3 {

class EsmFile;

// El byte alto no lo usa ningún plugin (van desde 00 en orden de carga) ni lo que se crea jugando (FF)
constexpr uint32_t kRepairKit = 0xF3000800;  // Power Armor Repair Kit (CharacterSystem::useRepairKit)

void addOwnRecords(EsmFile& esm);

}  // namespace f3
