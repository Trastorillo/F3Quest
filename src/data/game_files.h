// Los ficheros del juego completo: Fallout3.esm y los 5 DLC, en el orden de carga del juego, con sus BSA.
// Si falta un DLC en la carpeta Data del usuario, se juega sin él.
#pragma once
#include <string>
#include <vector>

namespace f3 {

class EsmFile;

// Orden de carga del juego (Game of the Year): Fallout3.esm, Anchorage, The Pitt, Broken Steel, Point Lookout,
// Mothership Zeta
const std::vector<std::string>& gamePlugins();

// BSA de un plugin con mallas y texturas (las que van al sistema de ficheros de GameData)
std::vector<std::string> pluginArchives(const std::string& plugin);
// BSA de un plugin con sonido y voces (para el mezclador). Los DLC traen las voces en "<DLC> - Main.bsa" y los
// efectos en "<DLC> - Sounds.bsa".
std::vector<std::string> pluginSoundArchives(const std::string& plugin);

// Carga Fallout3.esm y los DLC que estén en la misma carpeta. path puede ser la carpeta Data o la ruta de
// Fallout3.esm. Si path es otro plugin (un DLC suelto) se carga solo ese. Con la variable de entorno
// F3_SIN_DLC=1 solo se carga Fallout3.esm. missing (opcional) recibe los DLC que no están.
bool loadGame(EsmFile& esm, const std::string& path, std::string* error = nullptr,
              std::vector<std::string>* missing = nullptr);
// Carpeta de un path de loadGame (la propia carpeta, o la del fichero)
std::string gameDataDir(const std::string& path);

}  // namespace f3
