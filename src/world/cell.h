// Monta una celda interior a partir de los datos del usuario: referencias del ESM, modelos de
// los BSA y texturas. No hay nada del juego dentro del programa: todo sale de sus ficheros.
#pragma once
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "data/bsa.h"
#include "data/dds.h"
#include "data/esm.h"
#include "data/nif.h"
#include "data/own_textures.h"

namespace f3 {

// Acceso a los ficheros del usuario (todos los BSA de la carpeta Data)
class GameData {
public:
    GameData();
    bool addArchive(std::unique_ptr<BsaArchive> a);
    bool exists(const std::string& path) const;  // está en algún BSA
    bool read(const std::string& path, std::vector<uint8_t>& out, int ownSide = OwnTextures::kMost) const;  // el último BSA
    // añadido gana, y a todos las sueltas del jugador, hasta ese lado
    OwnTextures own;  // vacías si no las ha pedido
    size_t archiveCount() const { return archives_.size(); }
    // Rutas (normalizadas, sin repetir) que empiezan por prefix y acaban en suffix, en todos los BSA
    std::vector<std::string> list(const std::string& prefix, const std::string& suffix) const;
    // Ficheros hechos en memoria (las caras horneadas de FaceGen, src/world/facegen.h): exists() y read() los
    // encuentran antes que los de los BSA. Seguro entre hilos. Si pasan de ~48 MB se olvidan los más viejos.
    void putGenerated(const std::string& path, std::vector<uint8_t> bytes) const;
    // Idioma del juego (como sLanguage del original): las texturas con carpeta de idioma (...\\english\\...) se
    // buscan primero en la de este, y las de otra plataforma (xbox, ps3) en la del PC. Por defecto, inglés.
    void setLanguage(const std::string& folder) { language_ = folder; }
    const std::string& language() const { return language_; }

private:
    // La ruta que se lee de verdad: la del idioma y la plataforma elegidos si está en algún BSA; si no, la misma
    std::string localized(const std::string& path) const;
    std::string language_ = "english";
    std::vector<std::unique_ptr<BsaArchive>> archives_;
    struct Generated;
    std::shared_ptr<Generated> generated_;
};

constexpr int kMaxLightsPerObject = 8;

// Esqueleto y animación de un personaje (compartidos entre los que usan el mismo esqueleto)
struct ActorRig {
    std::shared_ptr<const NifModel> skeleton;
    std::shared_ptr<const KfAnim> anim;
    PoseFix fix;
    bool anchored = false;
    bool creature = false;  // sus gestos van encima del reposo, con las convenciones de sus .kf (IdlePlayer::pose)
};

struct Placement {
    int model;       // índice en CellScene::models
    float m[16];     // matriz modelo -> mundo (columnas, espacio de Bethesda: Z arriba, unidades del juego)
    float center[3] = {0, 0, 0};  // esfera envolvente en el mundo
    float radius = 0;
    int lights[kMaxLightsPerObject];  // índices en CellScene::lights que le afectan (las más fuertes)
    int lightCount = 0;
    bool hidden = false;  // puerta abierta o personaje desactivado: no se pinta ni choca
    bool disabled = false;  // personaje desactivado (al empezar o con Disable); Enable lo muestra
    bool anchored = false;  // criatura inmóvil, por ejemplo una torreta suspendida
    bool actor = false;   // personaje (NPC)
    bool ghost = false;   // de adorno: se pinta y no choca
    // Pared invisible del juego (CollisionMarker): cierra los escombros y los bordes del mapa. No se pinta, y solo para a los
    // cuerpos: ni balas ni vista. wallHalf: medias medidas (en la esfera, el radio)
    enum Wall : uint8_t { kNoWall, kWallBox, kWallSphere, kWallPlane };
    uint8_t wall = kNoWall;
    float wallHalf[3] = {0, 0, 0};
    float animPhase = 0;  // desfase de la animación (s), para que no se muevan todos a la vez
    uint32_t refId = 0, baseId = 0;  // referencia (REFR/ACHR) y objeto base, para depurar
    // Lo que se rompe (world/destruction.h): sus modelos rotos son las looks colocaciones que le siguen, con su misma
    // referencia y escondidas. look: cuál se ve (0: esta)
    int looks = 0, look = 0;
    // XEMI: de dónde sale el color de lo que brilla en su modelo (NifShape::externalEmit). Una luz, o una región
    bool emits = false;
    uint32_t emitRegion = 0;
    float emitColor[3] = {1, 1, 1};  // en gamma
};

struct PointLight {
    float pos[3];
    float color[3];  // lineal, ya multiplicado por la intensidad (FNAM)
    float colorG[3];  // el mismo en gamma (byte/255 · FNAM), como lo suma el juego
    float radius;
    uint32_t flags;
    uint32_t baseId;
};

// Un foco (world/spot.h)
struct SpotLight {
    float pos[3] = {0, 0, 0}, dir[3] = {0, 0, -1};  // hacia dónde alumbra
    float colorG[3] = {0, 0, 0};                    // en gamma, como PointLight::colorG
    float radius = 1;
    float cosOut = 0.9f, edge = 10;   // coseno de su borde y lo deprisa que se llena hacia dentro
    float spill = 0;                  // lo que alumbra fuera del haz
    float end = 1e9f;                 // hasta dónde llega siguiendo su eje
    int source = -1;                  // colocación de la que sale: si está escondida, no alumbra
    int pulse = -1;                   // luz de la escena con la que parpadea
    // Fuera se encienden de noche (exteriorSpots): colorG es tint por lo que da su región a esa hora
    bool outside = false, ground = false;  // ground: llega al terreno
    uint32_t region = 0;                   // 0: solo según la hora
    float tint[3] = {0, 0, 0}, noon = 0, peak = 1;   // lo que da la región a mediodía (apagado) y a medianoche
};

// De adorno: detrás no hay nada. Las marca el indicador 0x100 de su REFR, menos la del pasillo del cuarto del bebé
// (Vault101d): en los datos ni lleva la marca ni cerradura, y daba al vacío
inline bool doorToNowhere(const Record& ref) { return (ref.flags & 0x100) != 0 || ref.formId == 0x000BB7B4; }

// Puerta. Con destino (XTEL) lleva a otra celda; sin destino se abre y se cierra en el sitio.
struct Door {
    bool teleport = false;
    bool inaccessible = false;   // de adorno (doorToNowhere): no se abre
    bool open = false;
    int placement = -1;          // índice en CellScene::placements (-1 si no se pinta)
    float pos[3] = {0, 0, 0};
    std::shared_ptr<const std::vector<std::array<float, 3>>> shape;  // si es muy grande, puntos de su superficie (espacio del modelo)
    uint32_t refId = 0, baseId = 0;
    uint32_t destRef = 0;        // puerta del otro lado
    float destPos[3] = {0, 0, 0};  // donde aparece el jugador (unidades del juego)
    float destRot[3] = {0, 0, 0};
    std::string destCell;        // EditorID de la celda de destino (las exteriores no suelen tenerlo)
    bool destInterior = false;   // true: celda interior; false: exterior (destWorld) o desconocido
    uint32_t destWorld = 0;      // espacio de mundo (WRLD) del destino si es exterior
    std::string name;            // FULL de la base ("Puerta de la Sala de...")
};

// Algo que da luz y lleva un resplandor alrededor (world/halo.h), en el espacio de su modelo
struct Halo {
    int placement = 0, shape = 0;
    float at[3] = {0, 0, 0}, normal[3] = {0, 0, 0}, radius = 0;
    float color[3] = {1, 1, 1}, strength = 0;     // color en gamma, con el máximo en 1
    float emissive[3] = {0, 0, 0};                // la luz de su material, que lo multiplica si lit
    bool lit = false, flat = false;               // flat: solo da por delante
};

struct CellScene;
// Por dónde se la señala desde ahí: el centro de su modelo, o lo más cercano si es muy grande
void doorAimPoint(const CellScene& scene, const Door& d, const float player[3], float out[3]);
int aimedInteriorDoor(const CellScene& scene, const float player[3], float yaw);
// La de una escena de fuera más centrada en la mirada que bestCos (que se actualiza), o -1
int aimedExteriorDoor(const CellScene& scene, const float player[3], float yaw, float& bestCos);
void adjustDoorExit(const EsmFile& esm, uint32_t base, uint32_t destination, float pos[3], float yaw);

struct CellScene {
    std::string cellEditorId;
    std::vector<NifModel> models;
    std::vector<std::string> modelKeys;                // por modelo: ruta normalizada (o clave del personaje)
    std::vector<std::string> textures;                 // rutas normalizadas
    std::vector<std::vector<int>> shapeTexture;        // por modelo y forma: índice en textures o -1
    std::vector<std::vector<int>> fxTexture;           // por modelo y sistema de partículas (NifFx): índice en textures o -1
    std::vector<int> modelRig;                         // por modelo: índice en rigs o -1 (modelo fijo)
    // Por modelo: animaciones que trae dentro ("Open", "Close"...). Solo se cargan para las puertas; puede ser más
    // corto que models (los que faltan no tienen).
    std::vector<std::shared_ptr<const NifSequences>> modelAnims;
    std::vector<ActorRig> rigs;
    std::vector<Placement> placements;
    std::vector<PointLight> lights;
    std::vector<SpotLight> spots;  // solo en el modo Quality (sceneSpots)
    std::vector<Halo> halos;       // lo mismo (sceneHalos)
    std::vector<Door> doors;
    // Iluminación de la celda (XCLL), en color lineal
    float ambient[3] = {0.25f, 0.25f, 0.25f};
    float directional[3] = {0, 0, 0};
    float directionalDir[3] = {0, 0, 1};  // hacia la luz
    float fogColor[3] = {0, 0, 0};
    float fogNear = 0, fogFar = 0;
    float fogPower = 1;  // niebla = 1 - ((lejos - d) / (lejos - cerca)) ^ potencia, como el exterior
    // Ambiente y direccional en gamma (byte/255): el juego suma las luces así y no en lineal (ver lighting.h)
    float ambientG[3] = {0.53f, 0.53f, 0.53f};
    float directionalG[3] = {0, 0, 0};
    bool hasCellLighting = false;
    // Agua de toda la celda (DATA 0x02 y XCLW; en el exterior, la de la celda o la del mundo), dentro de
    // waterArea (x0, y0, x1, y1; el interior entero si no se dice). waterType: el WATR (XCWT o el del mundo).
    bool hasWater = false;
    float waterHeight = 0;
    uint32_t waterType = 0;
    float waterArea[4] = {-1e30f, -1e30f, 1e30f, 1e30f};
    uint32_t imageSpace = 0;  // IMGS de la celda interior (XCIM; 0: ninguna)
    std::vector<std::string> lightDebug;  // diagnóstico: DATA en hex de las primeras luces
    float spawn[3] = {0, 0, 0};                        // posición inicial (unidades del juego)
    float spawnYaw = 0;                                // radianes, giro sobre Z
    bool hasSpawn = false;
    size_t actors = 0;
    size_t refsTotal = 0, refsWithoutModel = 0, modelsFailed = 0;
    std::map<std::string, size_t> diagnostics;         // motivo -> veces (para la herramienta de PC)
};

class CollisionWorld;

// Color, radio e intensidad de una luz (LIGH); la posición la pone quien la usa. false si no lo es
bool lightOf(const EsmFile& esm, uint32_t ligh, PointLight& out);

// Un tipo de agua (WATR): lo que pasa al beberla (XNAM, un hechizo: el del Potomac, WaterHeal4Bad, da 20 de
// salud y 10 rads) y si hace daño (FNAM 0x01). Se lee una vez por tipo.
struct WaterKind {
    uint32_t form = 0;
    uint32_t drinkSpell = 0;
    float drinkRads = 0, drinkHealth = 0;
    bool damages = false;
    bool dangerous() const { return damages || drinkRads > 0; }
};
const WaterKind& waterKind(const EsmFile& esm, uint32_t watr);

// Llegada por una puerta a un punto sin suelo debajo. Pasa en 8 estaciones de metro (FriendshipMetro02,
// MetroCenter08...): el pasillo de después de la verja está unas 250 unidades más allá y 128 más abajo, sin nada
// en medio, en el ESM, en las mallas y en la colisión de Havok. Busca el suelo más cercano (antes hacia
// adelante, `forward` en XY) a menos de 768 unidades y entre 256 por debajo y 64 por encima, y mueve pos allí.
// Devuelve false (y no toca pos) si ya hay suelo debajo o no encuentra ninguno.
bool findLanding(const CollisionWorld& cw, float pos[3], const float forward[2]);

// Vallas y tubos de Anchorage que el original cierra y se pintan con huecos: los muros de energía del borde de la simulación, los puentes,
// las alambradas y los oleoductos. key: la ruta del modelo
bool barrierModel(const std::string& key);

bool buildCell(const EsmFile& esm, const GameData& data, const std::string& cellEditorId, CellScene& out,
               std::string* error = nullptr);

// Añade a la escena los objetos, luces, puertas y personajes de una lista de referencias (REFR/ACHR), y calcula
// sus esferas envolventes y luces. Lo usan las celdas interiores y las exteriores (src/world/exterior.h).
// Se llama una sola vez por escena: recalcula las luces de todas las colocaciones.
void addReferences(const EsmFile& esm, const GameData& data, const std::vector<const Record*>& refs, CellScene& out);

// Una referencia donde la tiene la partida, no donde dice el ESM: lo que crea PlaceAtMe (no está en el ESM), los que
// llegan de otra celda y lo que estaba desactivado al empezar y un guion activa.
struct RefPlace {
    uint32_t ref = 0, base = 0;
    float pos[3] = {0, 0, 0}, rot[3] = {0, 0, 0};
    bool enabled = true;
    int look = 0;  // lo roto que está (Placement::look)
    float scale = 0;     // 0: la de su registro
    bool ghost = false;  // Placement::ghost
};
void addPlaced(const EsmFile& esm, const GameData& data, const std::vector<RefPlace>& refs, CellScene& out);
// Lleva una colocación a otro sitio (los personajes solo giran sobre Z), con su escala
// Giro de una referencia: se aplica X, luego Y, luego Z, con los ángulos en sentido horario
void refMatrix(const float pos[3], const float rot[3], float scale, float m[16]);
void movePlacement(Placement& p, const float pos[3], const float rot[3]);
// Vuelve a elegir las luces de una colocación (un personaje que ha andado)
void relight(const CellScene& scene, Placement& p);
// Pone ambientG y directionalG a partir de ambient y directional (escenas con la luz en lineal: el exterior)
void syncLightingGamma(CellScene& scene);

}  // namespace f3
