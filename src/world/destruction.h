// Lo que se rompe: autobuses, coches, barriles, cajas eléctricas, helicópteros... Su objeto base trae la salud (DEST) y las
// etapas por las que pasa al perderla (DSTD): lo que arde solo, la explosión que hace y el modelo roto que enseña (DMDL).
// La cuenta la lleva GameWorld::damageObject; el fuego y las explosiones, CombatWorld::objectStage. El modelo roto se carga
// con la celda y espera escondido detrás del entero (Placement::looks), para que el cambio no dé un tirón.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "data/esm.h"
#include "data/nif.h"
#include "world/cell.h"

namespace f3 {

class CollisionWorld;
class DoorAnimator;

struct DestroyStage {
    enum Flags { kCap = 1, kDisable = 2, kDestroy = 4 };  // el golpe no pasa de esta etapa; desaparece; cuenta como roto
    int percent = 0;         // se llega con esta salud o menos (%)
    int number = 0;          // el que ven los guiones (GetDestructionStage) y el modelo (NifStageSpot)
    int flags = 0;
    float burn = 0;          // salud que pierde solo, por segundo
    uint32_t explosion = 0;  // EXPL
    int look = 0;            // aspecto que enseña desde aquí: 0 el que tenía, 1... looks[look - 1]
};

struct Destruction {
    float health = 0;                  // 0: no se rompe
    std::vector<DestroyStage> stages;  // de más salud a menos, como vienen
    std::vector<std::string> looks;    // modelos rotos, sin repetir (ruta del ESM)
    int stageAt(float health) const;   // índice de la última etapa a la que se ha llegado, o -1
    int lookAt(float health) const;
};
bool readDestruction(const std::vector<SubRecord>& base, Destruction& out);
bool readDestruction(const EsmFile& esm, uint32_t base, Destruction& out);

// Las piezas sueltas de un modelo roto (puertas, capó, maletero) saltan al estallar y caen alrededor. El original las mueve
// con la física; aquí el recorrido se calcula una vez, al cargar, y se reproduce como cualquier otra animación. reach: hasta
// dónde llegan desde el centro del modelo. Sin pistas si no trae piezas.
constexpr const char* kThrowSequence = "F3QuestThrow";
KfAnim wreckThrow(const NifModel& model, float& reach);

// Activa o desactiva una colocación, con el aspecto que tenga
void showObject(CellScene& scene, CollisionWorld& collision, int placement, bool on);
// Cambia de aspecto. since: segundos que hace que estalló (muchos: las piezas ya están en el suelo)
bool setObjectLook(CellScene& scene, CollisionWorld& collision, DoorAnimator& anim, int placement, int look, float since);

}  // namespace f3
