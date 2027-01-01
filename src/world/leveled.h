// Listas por nivel (LVLN personajes, LVLC criaturas) y las plantillas que salen de ellas.
//
// Una referencia de "enemigo cualquiera" es un NPC_ o CREA cuya plantilla (TPLT) es una lista: a cada referencia le
// toca una entrada según el nivel del jugador cuando aparece, y ya no cambia (hasta que la celda se restablece).
// Quien lee la plantilla (el modelo, las estadísticas, el inventario, el combate, el mundo) lo hace con una
// LeveledScope de esa referencia, y así todos ven al mismo. Seguro entre hilos (la vista monta celdas en otro).
#pragma once
#include <cstdint>
#include <map>
#include <vector>
#include <memory>

#include "data/esm.h"

namespace f3 {

struct LeveledSpawn {
    int level = 1;        // nivel del jugador cuando apareció
    uint32_t seed = 0;    // cuántas veces se ha restablecido
};

// Mientras existe, las listas de este hilo se resuelven para esa referencia. ref 0: la primera entrada que valga.
class LeveledScope {
public:
    explicit LeveledScope(uint32_t ref);
    ~LeveledScope();
    LeveledScope(const LeveledScope&) = delete;
    LeveledScope& operator=(const LeveledScope&) = delete;
    static uint32_t current();

private:
    uint32_t prev_;
};

// Nivel del jugador: el que tienen las referencias que aparecen desde ahora
void setLeveledPlayerLevel(int level);
// Nivel y semilla de la referencia de la LeveledScope de este hilo (los apunta la primera vez)
LeveledSpawn currentSpawn();
// Semilla para repartir al azar lo de esa referencia; distinta para cada 'salt'
uint32_t spawnSeed(uint32_t salt);
void forgetSpawn(uint32_t ref);  // la próxima vez le toca otra cosa
// La ropa (ARMO) que le queda puesta a un muerto al que le han quitado algo, para montarlo así. Va con la partida: no se guarda
// aparte, sale de su inventario (CharacterSystem::dressDead). wornBy: false si no ha cambiado
void setWorn(uint32_t ref, const std::vector<uint32_t>& armor);
bool wornBy(uint32_t ref, std::vector<uint32_t>& armor);
void dropWorn(uint32_t ref);  // 0: la de todos
std::map<uint32_t, std::pair<int, uint32_t>> dumpSpawns();
void restoreSpawns(const std::map<uint32_t, std::pair<int, uint32_t>>& m);

// Las listas de objetos con LVLG miran una global del juego (Scrounger, las inversiones en las caravanas). Las apunta aquí
// quien lleva las globales; la que no ha apuntado nadie vale lo que dice su registro.
void setListGlobal(uint32_t glob, double value);
double listGlobal(const EsmFile& esm, uint32_t glob);

// id es una lista o un registro: el registro del tipo pedido que le toca (0 si no hay)
uint32_t pickLeveled(const EsmFile& esm, uint32_t id, uint32_t wantType, int depth = 0);
std::shared_ptr<void> leveledApart();  // mientras viva, este hilo tiene lo suyo (como FaceState::apart)
// ¿La plantilla de este personaje sale de una lista?
bool usesLeveledTemplate(const EsmFile& esm, uint32_t base);

}  // namespace f3
