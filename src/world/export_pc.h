// Devolver al Fallout 3 de PC una partida que se trajo de él (import_pc.h).
//
// Hace falta el .fos del que salió (se guarda al importarlo): se compara lo que había al traerla con lo que hay ahora, y en ese
// fichero se cambia solo eso (data/fos_write.h). Así lo que aquí no se entiende sigue como lo dejó el juego.
//
// Pasa: dónde está el jugador, su nivel, valores, objetos, notas y ventajas; la hora y las globales; misiones con sus etapas,
// objetivos y variables; lo dicho una sola vez; lo cogido, quitado o puesto por los guiones; cerraduras, contenedores, sitios
// del mapa, los muertos y los compañeros, y lo que se ha dejado en el suelo. Lo que no, se cuenta en el resumen.
#pragma once
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace f3 {

class EsmFile;
class QuestDb;
class SaveStore;

// Lo que se compara, sacado de una partida cargada
using PcItems = std::map<uint32_t, std::pair<int, float>>;  // objeto -> cuántos y su estado (0-1)
struct PcRef {
    bool actor = false, off = false, deleted = false, locked = false, dead = false, mate = false, placed = false, hasItems = false, bornDead = false;
    uint32_t base = 0, baseType = 0, cell = 0, world = 0, homeCell = 0, homeWorld = 0, lockKey = 0, script = 0;
    int lockLevel = 0, marker = -1, count = 1;
    float condition = 1;
    float pos[3] = {0, 0, 0}, rot[3] = {0, 0, 0}, homePos[3] = {0, 0, 0};
    PcItems items;
    std::map<uint32_t, double> vars;
};
struct PcQuest {
    bool running = false, completed = false;
    std::set<uint16_t> done;
    std::map<uint32_t, double> vars;
};
struct PcPlayer {
    int level = 1;
    std::map<int, double> base;    // valores puestos; en HealthLost y las heridas, lo que falta
    std::map<int, double> lost;
    PcItems items;
    std::map<uint32_t, int> perks;
    std::vector<uint32_t> notes;
    std::set<uint32_t> read;
    std::map<int, double> misc;
};

struct PcExport {
    std::vector<uint8_t> fos;  // vacío: no se ha podido
    std::string error, summary;
    int noMold = 0;  // personajes que no se han podido poner: esa partida no tiene ninguno sencillo del que copiar
};
// base: el .fos que se importó. save: la partida de aquí, tal como se guarda
PcExport exportPcSave(const EsmFile& esm, const QuestDb& db, const std::vector<uint8_t>& base, const std::vector<uint8_t>& save);

// Una partida (.f3q) y el .fos del que salió, que guarda importPcSaves en la carpeta de las partidas. 0: no vino del PC
uint64_t pcBaseOf(const std::vector<uint8_t>& save);
uint64_t pcHash(const std::vector<uint8_t>& fos);
std::string pcBasePath(const std::string& saves, uint64_t hash);
bool keepPcBase(const std::string& saves, const std::vector<uint8_t>& fos);  // lo guarda, si no estaba
void keepPcBaseOf(const std::string& saves, const std::vector<uint8_t>& save);  // el que lleva dentro una recién traída, sin jugar

// Export: de cada partida que vino del PC y se ha jugado aquí, su .fos en <saves>/pc/salida, con su nombre y su fecha. Las que
// ya estaban hechas no se repiten, y las de partidas borradas se quitan
struct PcExports {
    int done = 0, failed = 0, noBase = 0;  // noBase: vino del PC, pero su .fos ya no está
    std::string log;
};
PcExports exportPcSaves(const EsmFile& esm, const SaveStore& store);

}  // namespace f3
