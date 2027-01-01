// Monta el modelo de un personaje (NPC_) a partir de los datos del usuario: esqueleto, raza (cabeza, cuerpo,
// manos, ojos), pelo y ropa del inventario, todo deformado en la primera pose de la animación de reposo.
// La cara sale de FaceGen (src/world/facegen.h): la geometría de la cabeza, los ojos, el pelo y los sombreros con
// sus .egm, y la textura de la cabeza horneada con el mapa de detalle del NPC.
#pragma once
#include <map>
#include <string>
#include <vector>

#include <memory>

#include "data/dds.h"
#include "data/esm.h"
#include "data/nif.h"
#include "world/cell.h"
#include "world/facegen.h"

namespace f3 {

class GameData;

// ¿Está activada la referencia al empezar? Tiene en cuenta la bandera "desactivada" (0x800) y la cadena de
// padres de activación (XESP, con su opción de "al revés").
bool initiallyEnabled(const EsmFile& esm, const Record& ref);
// ¿Está ya muerto al empezar? Los cadáveres colocados: su ficha dice 0 de salud (o la de su plantilla), o traen guardada la
// postura en la que cayeron (XRGD)
bool placedDead(const EsmFile& esm, const Record& ref);
// Pone una pieza rígida de la cabeza en los ejes del hueso de la cabeza, si su modelo no los trae
void alignHeadPart(NifModel& m);

// Mundo de cada nodo del esqueleto en el instante t (s), con la animación en bucle
void rigWorld(const ActorRig& rig, float t, std::vector<NifXform>& world);
// Matrices de piel de una forma: hueso posado · (malla -> hueso). Es lo que recibe el shader.
void skinPalette(const NifSkin& skin, const std::vector<NifXform>& world, std::vector<NifXform>& out);

// Vuelve a montar en una escena ya hecha los personajes de esas bases (los que cambió FaceState: el jugador tras el
// editor, Papá tras MatchRace...; FaceState::changedSince da la lista). Los modelos nuevos se añaden al final de
// scene.models (los viejos se quedan, los puede usar otro) y sus colocaciones pasan a apuntarlos; las texturas
// nuevas, al final de scene.textures. Devuelve los índices de los modelos nuevos (para subirlos a la GPU; las
// texturas nuevas son las de firstNewTexture en adelante).
std::vector<int> refreshActors(const EsmFile& esm, const GameData& data, CellScene& scene,
                               const std::vector<uint32_t>& bases, size_t* firstNewTexture = nullptr);

class ActorBuilder {
public:
    ActorBuilder(const EsmFile& esm, const GameData& data) : esm_(esm), data_(data) {}

    bool closeHands = false;      // manos con la piel de primera persona ("_1st"), el mismo dibujo a 1024: las del jugador
    bool onlyExtraItems = false;  // build: solo lo de extraItems, sin el inventario del NPC_ (ropa del jugador)

    // Modelo en el primer fotograma de la animación de reposo (espacio del actor: pies en el origen, Z arriba,
    // mirando a +Y). Todas las formas llevan piel (las rígidas, con un solo hueso) y skin.node apunta a los nodos
    // de rig.skeleton, para poder animarlas. key: identifica la combinación de piezas. scale: altura de la raza.
    // extraItems: objetos que se ponen antes que los del inventario (la ropa del jugador, que el juego le da por guion)
    // look: aspecto que manda sobre el del ESM (el editor de cara). Sin él se usa FaceState (el jugador, los NPC
    // que han copiado su cara) y, si no, el ESM. headOnly: solo cabeza, ojos, pelo y lo que va en la cabeza.
    bool build(const Record& npc, NifModel& out, std::string& key, float& scale, ActorRig& rig, std::string* why = nullptr,
               const std::vector<uint32_t>* extraItems = nullptr, const ActorLook* look = nullptr,
               bool headOnly = false);
    // Desactiva FaceGen (para comparar con la cara por defecto de la raza en f3info)
    void setFaceGen(bool on) { faceGen_ = on; }
    // De dónde salió la textura de la última cara montada ("facemods ...", "egt", "" si ninguna)
    const std::string& lastFaceSource() const { return faceSource_; }
    // Ranuras (BMDT) que ocupa la ropa del último personaje montado
    uint32_t lastSlots() const { return slots_; }
    // Criatura (CREA): esqueleto (MODL), piezas del cuerpo (NIFZ) y su animación de reposo, si la tiene.
    // Mismo resultado que build(): espacio de la criatura, formas con piel y skin.node apuntando al esqueleto.
    // scale: escala base de la criatura (BNAM).
    bool buildCreature(const Record& crea, NifModel& out, std::string& key, float& scale, ActorRig& rig,
                       std::string* why = nullptr);

private:
    struct NpcInfo {
        bool female = false;
        uint32_t race = 0, hair = 0, eyes = 0;
        std::vector<uint32_t> headParts;  // PNAM (barba, cejas...)
        bool hasHairColor = false;
        float hairColor[3] = {1, 1, 1};
        std::vector<uint32_t> items;
        std::string skeleton;
        bool hasFace = false;
        FaceGenCoords face;
        bool faceChanged = false;  // la cara no es la del ESM: no vale el mapa de detalle ya hecho del juego
        bool raceChanged = false;  // otra raza que la del ESM: solo vale el mapa hecho para esa raza
    };
    bool resolveNpc(const Record& npc, NpcInfo& info, int depth);
    struct CreatureInfo {
        bool anchored = false;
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
    bool faceGen_ = true;
    std::string faceSource_;
    uint32_t slots_ = 0;
    std::map<std::string, std::unique_ptr<Skeleton>> skeletons_;  // por ruta y animaciones (vacío si no se pudo)
};

// Un personaje montado aparte, en otro hilo, para cambiarlo por el que ya está en la escena (el muerto al que le quitan la ropa)
struct ActorModel {
    NifModel model;
    std::string key;
    ActorRig rig;
    std::map<std::string, Image> images;  // las texturas que le faltaban a la escena, ya leídas
};
// have: las texturas que ya tiene la escena
bool buildClothed(const EsmFile& esm, const GameData& data, uint32_t ref, uint32_t base, const std::vector<std::string>& have, ActorModel& out);
// Lo añade al final de la escena, con sus texturas nuevas también al final, y devuelve su número de modelo
int addActorModel(CellScene& scene, ActorModel& a);

}  // namespace f3
