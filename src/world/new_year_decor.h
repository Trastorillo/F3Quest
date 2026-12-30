// Los adornos de Año Nuevo de Megaton y del bar de Moriarty. Menos el cartel y la corona del bar, que son imágenes propias
// (android/assets/new_year.pak, lo hace tools/new_year/empaqueta.py), son objetos del propio juego (el árbol de Navidad de Dukov, las
// guirnaldas de Little Lamplight, letras de los rótulos, tuberías), que se leen de la copia del jugador. Solo se ven: ni chocan, ni se
// tocan, ni salen en las partidas guardadas. En las gafas los pone y los quita ExtraRefs, según newYearSeason (new_year.h).
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "world/cell.h"

namespace f3 {

// Referencias inventadas, lejos de las del juego (hasta 0x04...) y de las que crea la partida (0xFF...)
constexpr uint32_t kFestiveRef = 0xFD000000u;
inline bool isFestive(uint32_t ref) { return ref >> 8 == kFestiveRef >> 8; }
// Los de un sitio: el formID del mundo o de la celda interior. Vacío si no lleva ninguno
const std::vector<RefPlace>& festivePlaces(uint32_t place);
// Tras sceneHalos: las ristras de la estrella, que van muy encogidas, llevan menos resplandores y más grandes, o no se notarían
void festiveHalos(CellScene& scene);
// Los dos propios: su modelo (de lado 1, con el frente hacia -X) y sus texturas. Sin el fichero cargado, no salen
constexpr uint32_t kFestiveSign = 0xFD0000F0u, kFestiveWreath = 0xFD0000F1u;
bool loadFestive(const std::vector<uint8_t>& bytes);
bool festiveModel(uint32_t base, NifModel& out);
bool festiveFile(const std::string& path, std::vector<uint8_t>* out);
const RefPlace* festiveRef(uint32_t place, uint32_t ref);  // uno de los de ese sitio, o null

}  // namespace f3
