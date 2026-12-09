// Monta el modelo de un personaje (NPC_) a partir de los datos del usuario: esqueleto, raza (cabeza, cuerpo,
// manos, ojos), pelo y ropa del inventario, todo deformado en la primera pose de la animación de reposo.
// Sin FaceGen todavía: las caras son la de la raza sin retocar.
#pragma once
#include <map>
#include <string>
#include <vector>

#include <memory>

#include "data/esm.h"
#include "data/nif.h"
#include "world/cell.h"

namespace f3 {

class GameData;

// ¿Está activada la referencia al empezar? Tiene en cuenta la bandera "desactivada" (0x800) y la cadena de
// padres de activación (XESP, con su opción de "al revés").
bool initiallyEnabled(const EsmFile& esm, const Record& ref);

// Mundo de cada nodo del esqueleto en el instante t (s), con la animación en bucle
void rigWorld(const ActorRig& rig, float t, std::vector<NifXform>& world);
// Matrices de piel de una forma: hueso posado · (malla -> hueso). Es lo que recibe el shader.
void skinPalette(const NifSkin& skin, const std::vector<NifXform>& world, std::vector<NifXform>& out);

class ActorBuilder {
public:
    ActorBuilder(const EsmFile& esm, const GameData& data) : esm_(esm), data_(data) {}

    // Modelo en el primer fotograma de la animación de reposo (espacio del actor: pies en el origen, Z arriba,
    // mirando a +Y). Todas las formas llevan piel (las rígidas, con un solo hueso) y skin.node apunta a los nodos
    // de rig.skeleton, para poder animarlas. key: identifica la combinación de piezas. scale: altura de la raza.
    // extraItems: objetos que se ponen antes que los del inventario (la ropa del jugador, que el juego le da por guion)
    bool build(const Record& npc, NifModel& out, std::string& key, float& scale, ActorRig& rig, std::string* why = nullptr,
               const std::vector<uint32_t>* extraItems = nullptr);
    // Criatura (CREA): esqueleto (MODL), piezas del cuerpo (NIFZ) y su animación de reposo, si la tiene.
    // Mismo resultado que build(): espacio de la criatura, formas con piel y skin.node apuntando al esqueleto.
    // scale: escala base de la criatura (BNAM).
    bool buildCreature(const Record& crea, NifModel& out, std::string& key, float& scale, ActorRig& rig,
                       std::string* why = nullptr);

private:
    struct NpcInfo {
        bool female = false;
        uint32_t race = 0, hair = 0, eyes = 0;
        bool hasHairColor = false;
        float hairColor[3] = {1, 1, 1};
        std::vector<uint32_t> items;
        std::string skeleton;
    };
    bool resolveNpc(const Record& npc, NpcInfo& info, int depth);
    struct CreatureInfo {
        std::string skeleton;            // MODL, p. ej. "Creatures\\Radroach\\Skeleton.nif"
        std::vector<std::string> parts;  // NIFZ: piezas, relativas a la carpeta del esqueleto
        std::vector<std::string> anims;  // KFFZ: animaciones especiales, relativas a la misma carpeta
        float scale = 1;                 // BNAM
    };
    bool resolveCreature(const Record& crea, CreatureInfo& info, int depth);
    uint32_t firstOfLeveled(uint32_t id, uint32_t wantType, int depth);
    struct Skeleton {
        ActorRig rig;
        std::map<std::string, int> index;           // hueso (minúsculas) -> nodo
        std::map<std::string, NifXform> frame0;     // hueso (minúsculas) -> mundo en el primer fotograma
    };
    // Esqueleto con la primera animación de la lista que exista (sin ninguna, queda en la pose del fichero)
    const Skeleton* skeleton(const std::string& path, const std::vector<std::string>& idleAnims);
    bool loadModel(const std::string& path, NifModel& out);

    const EsmFile& esm_;
    const GameData& data_;
    std::map<std::string, std::unique_ptr<Skeleton>> skeletons_;  // por ruta y animaciones (vacío si no se pudo)
};

}  // namespace f3
