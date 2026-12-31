// Seguir aquí una partida del Fallout 3 de PC (src/data/fos.h).
//
// Se hace en dos pasos. Al elegir el fichero se comprueba entero y se guarda como una partida más de la lista, con su nombre,
// su nivel y su foto, y con el .fos dentro (sección FOS3). Al cargarla, el mundo empieza como en una partida nueva y se le pone
// encima lo que dice el .fos (GameWorld::importPc); desde ahí es una partida normal, y al guardarla ya no lleva el .fos.
//
// Pasa: el jugador (nombre, sexo, cara, S.P.E.C.I.A.L., habilidades, nivel, karma, salud, ventajas, inventario con su estado,
// notas, estadísticas), dónde está, la hora, las globales, las misiones con sus etapas, objetivos y variables, lo dicho una
// sola vez, las referencias (dónde están, si están desactivadas o cogidas, puertas, cerraduras, contenedores, variables), los
// muertos, los compañeros y los sitios del mapa. No pasa lo que el juego vuelve a decidir solo: qué estaba haciendo cada uno,
// los efectos de drogas a medias ni lo que añadan mods que no están.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace f3 {

class EsmFile;
class SaveStore;

// when: cuándo se trajo, para el orden de la lista (0: ahora)
std::vector<uint8_t> packPcSave(const EsmFile& esm, const std::vector<uint8_t>& fos, std::string* error = nullptr, uint64_t when = 0);

// Los .fos (o partidas de aquí, de otras gafas o de una copia) que ha dejado la pantalla 2D en folder (copias suyas, por orden: el último, el más nuevo): cada uno, a la lista de
// partidas, y se borra la copia, haya valido o no
struct PcImport {
    int done = 0, failed = 0;
    std::string errors;  // para el registro
};
bool pcSavesWaiting(const std::string& folder);
PcImport importPcSaves(const EsmFile& esm, const std::string& folder, const SaveStore& store);

}  // namespace f3
