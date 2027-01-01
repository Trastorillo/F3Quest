// Exteriores: espacios de mundo (WRLD), terreno (LAND) y carga de celdas exteriores alrededor del jugador.
// Todo sale de los ficheros del usuario. No depende de OpenGL: lo usan las gafas y la herramienta de PC.
//
// Una celda exterior mide 4096 unidades (~58,5 m) de lado. Su terreno es una rejilla de 33x33 alturas (cada
// 128 unidades) dividida en 4 cuadrantes de 17x17, cada uno con una textura base y capas encima con su opacidad
// por vértice.
#pragma once
#include <algorithm>
#include <utility>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "data/dds.h"
#include "data/esm.h"
#include "world/cell.h"
#include "world/collision.h"
#include "world/map_border.h"
#include "world/occlusion.h"
#include "world/skyline.h"
#include "world/water.h"

namespace f3 {

constexpr float kExteriorCellSize = 4096.0f;
constexpr int kLandSide = 33;           // vértices por lado de una celda
constexpr int kQuadSide = 17;           // vértices por lado de un cuadrante
constexpr float kLandSpacing = 128.0f;  // unidades entre vértices
constexpr int kMaxLandLayers = 6;       // capas por cuadrante que se pintan (además de la base)
// La textura del suelo se repite cada kLandTextureTile unidades. Valor por comprobar en las gafas.
constexpr float kLandTextureTile = 512.0f;

// Por dónde se parte en dos triángulos el cuadro (fila r, columna c) del terreno. Como en el original, alterna en damero:
// los pares por la diagonal 00-11 y los impares por la 10-01. Las mallas de navegación, hechas sobre el terreno, lo dicen
// (`f3info papeles <Data> --diagonal Wasteland`). Vale lo mismo contando dentro de un cuadrante, que tiene 16 de lado.
inline bool landSplitsOther(int r, int c) { return ((r + c) & 1) != 0; }
// Sus dos triángulos, por esquinas: 0 = 00, 1 = 10, 2 = 01, 3 = 11 (primero la columna)
inline const int* landCorners(int r, int c) {
    static constexpr int kCorners[2][6] = {{0, 1, 3, 0, 3, 2}, {0, 1, 2, 1, 3, 2}};
    return kCorners[landSplitsOther(r, c)];
}

inline int cellCoord(float v) { return int(std::floor(v / kExteriorCellSize)); }

// Índice de un espacio de mundo: qué celda hay en cada (x, y), su terreno y sus referencias.
class Worldspace {
public:
    struct CellInfo {
        const Record* cell = nullptr;
        const Record* land = nullptr;
        std::vector<const Record*> refs;  // temporales de la celda + persistentes del mundo que caen dentro
        float waterHeight = 0;
        bool hasWater = false;
        uint32_t waterType = 0;  // WATR: el de la celda (XCWT) o el del mundo (NAM2)
        bool walked = false;      // tiene malla de navegación: el juego cuenta con que se ande por ella
        bool parentLand = false;  // land es del mundo padre (PNAM, ver open())
    };

    // name: EditorID del WRLD ("Wasteland") o su formID en hexadecimal
    bool open(const EsmFile& esm, const std::string& name, std::string* error = nullptr);
    bool open(const EsmFile& esm, uint32_t worldId, std::string* error = nullptr);

    uint32_t formId() const { return formId_; }
    const std::string& editorId() const { return editorId_; }
    const CellInfo* cell(int x, int y) const;
    // Hasta dónde se llega: a pie, la región de borde (vacía en los mundos que no la tienen); en el Vertibird, esa o el
    // rectángulo de las celdas por las que se anda
    const MapBorder& border() const { return border_; }
    const MapBorder& airBorder() const { return border_.any() ? border_ : air_; }
    bool landing(float x, float y) const;  // suelo del juego: dentro del borde y en una celda por la que se anda
    size_t cellCount() const { return cells_.size(); }
    size_t persistentRefs() const { return persistent_; }
    void bounds(int& x0, int& y0, int& x1, int& y1) const { x0 = minX_; y0 = minY_; x1 = maxX_; y1 = maxY_; }
    float defaultLandHeight() const { return defaultLand_; }
    float defaultWaterHeight() const { return defaultWater_; }
    uint32_t defaultWaterType() const { return defaultWaterType_; }
    uint32_t farWaterType() const { return farWaterType_ ? farWaterType_ : defaultWaterType_; }  // NAM3: el de los bloques lejanos
    // Mundo del que sale el terreno (PNAM con el bit 0x01); 0 si usa el suyo
    uint32_t landParent() const { return landParent_; }

    static uint64_t key(int x, int y) { return (uint64_t(uint32_t(x)) << 32) | uint32_t(y); }

private:
    bool open(const EsmFile& esm, uint32_t worldId, std::string* error, int depth);

    uint32_t formId_ = 0, landParent_ = 0;
    std::string editorId_;
    float defaultLand_ = 0, defaultWater_ = 0;
    uint32_t defaultWaterType_ = 0x18;  // DefaultWater
    uint32_t farWaterType_ = 0;
    std::unordered_map<uint64_t, CellInfo> cells_;
    std::unordered_map<uint64_t, CellInfo> parentLand_;  // terreno del padre donde este mundo no define celda
    size_t persistent_ = 0;
    MapBorder border_, air_;
    int minX_ = 0, minY_ = 0, maxX_ = 0, maxY_ = 0;
};

// Terreno de una celda, ya decodificado
struct TerrainQuadrant {
    int baseTexture = -1;                 // índice en TerrainChunk::textures (-1: textura por defecto)
    int layerTexture[kMaxLandLayers];     // en orden de pintado (de abajo arriba)
    int layerCount = 0;
    // Opacidad de cada capa en los 17x17 vértices del cuadrante (0-255), kQuadSide² por capa
    std::vector<uint8_t> alpha[kMaxLandLayers];
    int droppedLayers = 0;                // capas que no caben (las más flojas)
};

struct TerrainChunk {
    int x = 0, y = 0;
    bool valid = false;
    float heights[kLandSide * kLandSide];   // unidades del juego, fila 0 = sur, columna 0 = oeste
    float normals[kLandSide * kLandSide * 3];
    uint8_t colors[kLandSide * kLandSide * 3];  // color de vértice (VCLR), blanco si no hay
    TerrainQuadrant quad[4];                // 0 = SO, 1 = SE, 2 = NO, 3 = NE
    std::vector<std::string> textures;      // rutas normalizadas ("textures\landscape\...dds")
    float minZ = 0, maxZ = 0;

    float originX() const { return float(x) * kExteriorCellSize; }
    float originY() const { return float(y) * kExteriorCellSize; }
    // Altura en un punto del mundo dentro de la celda (interpolada en el triángulo que toca)
    float heightAt(float wx, float wy) const;
};

// Texturas del suelo: LTEX -> TXST -> difusa. Se cachea por formID.
class LandTextures {
public:
    LandTextures(const EsmFile& esm, const GameData& data);
    // Ruta de la textura difusa de una LTEX ("" si no se encuentra)
    const std::string& path(uint32_t ltexId);
    // Textura para los cuadrantes sin BTXT
    const std::string& defaultPath();

private:
    const EsmFile& esm_;
    const GameData& data_;
    std::unordered_map<uint32_t, std::string> cache_;
    std::string default_;
    bool defaultResolved_ = false;
};

bool buildTerrain(const EsmFile& esm, const Worldspace& ws, int x, int y, LandTextures& tex, TerrainChunk& out,
                  std::string* error = nullptr);

// Modelo del terreno (4 formas, una por cuadrante con su textura base) en coordenadas locales de la celda.
// Sirve para las colisiones y para la vista previa del PC; en las gafas el terreno se pinta con su propio shader.
NifModel terrainModel(const TerrainChunk& t);

// Qué lleva una entrega del hilo de carga
enum class ExteriorKind : uint8_t {
    Objects,     // celda cercana: terreno + objetos + colisión
    Terrain,     // celda del anillo medio: solo terreno
    LodTerrain,  // bloque de terreno lejano (LOD), de lodLevel x lodLevel celdas
    LodObjects,  // bloque de edificios lejanos (LOD), de 4x4 celdas
};

// Una celda exterior (o un bloque de LOD) lista para subir a la GPU
struct ExteriorCell {
    int x = 0, y = 0;              // celda; en el LOD, la celda de la esquina suroeste del bloque
    ExteriorKind kind = ExteriorKind::Objects;
    int lodLevel = 0;              // solo LOD: lado del bloque en celdas (4, 8, 16, 32)
    bool objects = false;          // kind == Objects
    bool hasLand = false;
    TerrainChunk terrain;
    CellScene scene;               // objetos (solo si objects); incluye el terreno como modelo para chocar
    // Por colocación: la trae también el bloque de edificios lejanos (marcada en el juego para verse de lejos). Solo con objects
    std::vector<uint8_t> alsoFar;
    int terrainPlacement = -1;     // colocación del terreno en scene (no se pinta como objeto)
    float waterHeight = 0;
    bool hasWater = false;
    std::vector<WaterSurface> water;  // lo que se pinta: el plano de la celda y los charcos
    CellTops tops;                 // para el reflejo en el agua (world/skyline.h)
    CollisionWorld collision;      // solo si objects
    Occluders cover;               // lo que tapa a lo de detrás (buildCover)
    std::vector<Image> images;     // por scene.textures (objects) o terrain.textures (solo terreno); vacías si
                                   // ya estaban en la GPU
};

// LOD lejano (los bloques de edificios llevan también los árboles lejanos, de trees\*.dtl). Los ficheros son meshes\landscape\lod\<mundo>\<mundo>.level<L>.x<X>.y<Y>.nif (terreno, L = 4, 8,
// 16, 32; X e Y múltiplos de L) y ...\blocks\<mundo>.level4.x<X>.y<Y>[.high].nif (edificios, BSSegmentedTriShape con
// un atlas compartido). Los vértices ya vienen en coordenadas del mundo.
struct LodBlockId {
    ExteriorKind kind;
    int level, x, y;
};
// Bloques que tocan desde la celda (cx, cy): de terreno, un árbol cuádruple que afina cerca del jugador, hasta
// maxCells celdas; de edificios, los de nivel 4 hasta maxObjectCells. Se quitan los que caen enteros dentro de
// las celdas que ya se cargan con detalle (skipTerrain / skipObjects celdas alrededor). Solo los que existen.
std::vector<LodBlockId> selectLod(const GameData& data, const std::string& world, int cx, int cy, int maxCells,
                                  int maxObjectCells, int skipTerrain, int skipObjects);
// water: cómo es el agua lejana (Worldspace::farWaterType); sin ella, el bloque sale sin agua
bool buildLodBlock(const GameData& data, const std::string& world, const LodBlockId& id, ExteriorCell& out,
                   std::string* error = nullptr, const struct WaterLook* water = nullptr);
// Los bloques de edificios lejanos con versión ".postapocalypse" (Megaton destruida) la usan si se activa. Empieza
// apagado (Megaton sigue en pie al empezar); afecta a los bloques que se carguen desde entonces.
void setLodPostApocalypse(bool on);

// Luz de día fija para los exteriores (hasta que se lean el clima y la hora)
void buildCover(ExteriorCell& c);
void exteriorDaylight(CellScene& scene);

// Monta una celda exterior. objects = false: solo el terreno.
bool buildExteriorCell(const EsmFile& esm, const GameData& data, const Worldspace& ws, LandTextures& tex, int x, int y,
                       bool objects, ExteriorCell& out, std::string* error = nullptr);

bool showsFar(const EsmFile& esm, const Placement& p);  // también está entre los edificios lejanos (LOD)
void markFar(const EsmFile& esm, ExteriorCell& c);  // rellena alsoFar

// Volando en el vertibird. Alto, lo que queda debajo y detrás no se ve desde la cabina: las celdas enteras se piden en abanico
// hacia delante, hasta el doble de lejos, y las de detrás no se piden; las que ya están cerca se guardan para la vuelta. Bajo, las
// mismas que a pie, pero primero lo cercano de delante, luego el horizonte y al final lo demás
struct FlightView {
    bool on = false, high = false;
    float at[2] = {0, 0};   // dónde va, en celdas (con decimales)
    float dir[2] = {0, 1};  // hacia dónde apunta, o apuntará enseguida si está girando
    static constexpr float kHigh = 2000, kLow = 1500;  // sobre el suelo: desde kHigh va alto, y deja de ir por debajo de kLow
    static constexpr int kSectors = 24;
    // pos, en el mundo; yaw y turning, los del vertibird: se pide para donde estará mirando dentro de un segundo
    void aim(const float pos[2], float yaw, float turning);
    int sector() const;  // los rumbos que se distinguen al pedir
    enum class Want : uint8_t { kNone, kKeep, kWhole };
    // La celda (x, y), con la carga centrada en (cx, cy). kKeep: si ya está, se queda
    Want want(int x, int y, int cx, int cy) const;
    bool front(int x, int y) const;  // la tiene debajo o delante
    // Desde qué tamaño se pinta algo de las celdas enteras (radio entre distancia): de lejos, solo lo que abulta
    // far: lo que se pide a lo más lejano. La gráfica holgada lo baja hasta kFine; apurada, hasta kCoarse, que cuesta un tercio
    // menos que el cuadrado de antes; kStart, algo menos (medido con f3info vertibird horizonte). Sobre la ciudad, la gráfica de
    // unas Quest 3 no da para más: con 1,2 millones de triángulos en total ya se pasa de su tiempo
    static constexpr float kFine = 0.02f, kStart = 0.03f, kCoarse = 0.06f;
    static float tiny(float away, float far = kStart) { return 0.008f + (far - 0.008f) * std::min(1.0f, std::max(0.0f, (away - 9000) / 7000)); }
    // Lo acerca a lo que aguanta: load, la parte de su tiempo que gasta la gráfica (0: no se sabe); calls, las llamadas de pintado
    static float afford(float far, float load, size_t calls, float dt) {
        if (load > 0.86f || calls > 1800) return std::min(kCoarse, far + (load > 0.92f ? 0.015f : 0.005f) * dt);
        if (load > 0 && load < 0.76f && calls < 1400) return std::max(kFine, far - 0.002f * dt);
        return far;
    }
    // Cuánto se ve, de 0 a 1: nada sale de golpe, ni por acercarse ni al llegar su celda (age, los segundos que lleva puesta)
    static constexpr float kFade = 1.0f;
    static float shows(float radius, float away, float age, float far = kStart) {
        const float size = (radius / (away * tiny(away, far)) - 1) / 0.35f;
        return std::min({1.0f, std::max(0.0f, size), age / kFade});
    }
    // De las celdas enteras más lejanas basta con lo que no traen los edificios lejanos; los de verdad entran a menos de kSwap
    // celdas. was: ya habían entrado (con un margen, para no ir y volver)
    static constexpr float kSwap = 2.0f;
    bool close(int x, int y, bool was) const { return gap(x, y, 1) < kSwap + (was ? 0.3f : 0.0f); }
    float gap(int x, int y, int n) const;  // de ahí al borde de la celda, en celdas
    // Lo que urge: la distancia, más cuanto más de lado o detrás queda. n: celdas de lado
    float cost(int x, int y, int n) const;
};

// Carga de celdas en un hilo aparte. Las cercanas (radio de objetos) se cargan enteras; las del anillo lejano
// (hasta el radio de terreno), solo con el terreno.
// Lo que sobra y aún no se puede quitar (el suelo de una celda espera a que esté puesta la entera). Si mientras espera se vuelve a
// pedir y llega otra vez, la nota vieja ya no vale: quitaría lo recién llegado, y el cargador, que lo da por entregado, no lo pediría más
class LateUnloads {
public:
    void add(uint64_t key) { keys_.push_back(key); }
    void arrived(uint64_t key) { keys_.erase(std::remove(keys_.begin(), keys_.end(), key), keys_.end()); }
    // wait(key): todavía no; drop(key): fuera
    template <class Wait, class Drop> void run(const Wait& wait, const Drop& drop) {
        for (size_t i = 0; i < keys_.size();) {
            const uint64_t k = keys_[i];
            if (wait(k)) { ++i; continue; }
            drop(k);
            keys_[i] = keys_.back();
            keys_.pop_back();
        }
    }
    void clear() { keys_.clear(); }

private:
    std::vector<uint64_t> keys_;
};

// Las texturas que comparten las celdas: solo las lee la primera que las pide. Una celda ya leída que aún no está puesta también
// cuenta: si la que la trajo se iba antes, se quedaba sin ella (una torre entera en blanco). Se usa desde dos hilos
class SharedTextures {
public:
    // Al leer una celda. true: nadie la tiene, hay que leerla
    bool claim(const std::string& path) {
        std::lock_guard<std::mutex> lk(mu_);
        ++all_[path].waiting;
        return std::exchange(all_[path].read, true) == false;
    }
    // Al ponerla
    void take(const std::string& path) {
        std::lock_guard<std::mutex> lk(mu_);
        Use& u = all_[path];
        u.waiting = std::max(0, u.waiting - 1), ++u.held, u.read = true;
    }
    // Al quitarla (put: ya la había tomado). true: no la quiere nadie más
    bool leave(const std::string& path, bool put) {
        std::lock_guard<std::mutex> lk(mu_);
        const auto it = all_.find(path);
        if (it == all_.end()) return false;
        int& n = put ? it->second.held : it->second.waiting;
        n = std::max(0, n - 1);
        if (it->second.held || it->second.waiting) return false;
        all_.erase(it);
        return true;
    }
    void clear() { std::lock_guard<std::mutex> lk(mu_); all_.clear(); }

private:
    struct Use { int waiting = 0, held = 0; bool read = false; };
    std::mutex mu_;
    std::unordered_map<std::string, Use> all_;
};

class ExteriorStreamer {
public:
    // prepare: se llama en el hilo de carga con cada celda montada (decodificar texturas, colisiones...)
    // lodCells: hasta dónde llega el LOD de terreno (0: sin LOD); lodObjectCells, el de edificios.
    ExteriorStreamer(std::shared_ptr<const EsmFile> esm, std::shared_ptr<const GameData> data,
                     std::shared_ptr<const Worldspace> ws, int objectRadius, int terrainRadius,
                     std::function<void(ExteriorCell&)> prepare, int lodCells = 0, int lodObjectCells = 0);
    ~ExteriorStreamer();

    struct Unload {
        ExteriorKind kind;
        int level, x, y;
    };
    // Centra la carga en la celda (cx, cy). Devuelve lo que ya se entregó y ahora sobra (con un margen de
    // una celda para no cargar y descargar al andar por el borde).
    std::vector<Unload> center(int cx, int cy);
    // Volando en el vertibird: se ve mucho más lejos, y por las ventanas lo primero es el horizonte. Los bloques lejanos pesan
    // poco (unos 2 ms; una celda entera, 80, en el PC): van antes que las celdas enteras, menos las de al lado, y llegan al borde
    // del mapa. Vale desde la siguiente center
    void fly(const FlightView& v) { view_ = v; }
    static constexpr int kFlyLodCells = 128, kFlyLodObjectCells = 20;
    // Detrás de una pantalla de carga: las celdas de al lado, el suelo de las demás y el horizonte van antes que lo que queda
    // cerca. Andando no: el horizonte viejo sigue puesto hasta que llega el nuevo. Se apaga solo al llegar el horizonte
    void sceneryFirst();
    size_t pendingScenery() const;  // lo que falta de eso (sin contar lo que ya se ha dado con takeReady)
    // Celdas terminadas desde la última llamada
    std::vector<std::unique_ptr<ExteriorCell>> takeReady();
    size_t pending() const;
    double wholeMs();           // lo que tarda de media una celda entera, desde la última llamada (0: ninguna)
    size_t pendingLod() const;  // bloques de LOD en cola o cargándose
    // Megatón ha volado (setLodPostApocalypse): los bloques de edificios ya entregados que tienen la versión
    // destruida se vuelven a cargar (llegan otra vez por takeReady y sustituyen a los de antes). Cuántos.
    size_t reloadLodObjects();
    // Clave única de una entrega (tipo, nivel, x, y)
    static uint64_t jobKey(ExteriorKind kind, int level, int x, int y) {
        return (uint64_t(kind) << 60) ^ (uint64_t(uint32_t(level) & 0x3F) << 54) ^
               (uint64_t(uint32_t(x) & 0x7FFFFFF) << 27) ^ uint64_t(uint32_t(y) & 0x7FFFFFF);
    }
    static uint64_t jobKey(const ExteriorCell& c) { return jobKey(c.kind, c.lodLevel, c.x, c.y); }
    const Worldspace& world() const { return *ws_; }

private:
    struct Job {
        ExteriorKind kind;
        int level, x, y;
        uint64_t key() const { return jobKey(kind, level, x, y); }
        bool lod() const { return kind == ExteriorKind::LodTerrain || kind == ExteriorKind::LodObjects; }
    };
    void run();

    FlightView view_;
    std::vector<LodBlockId> lod_;  // los elegidos desde lodAt_
    int lodAt_[3] = {1 << 30, 0, 0};
    std::shared_ptr<const EsmFile> esm_;
    std::shared_ptr<const GameData> data_;
    std::shared_ptr<const Worldspace> ws_;
    int objectRadius_, terrainRadius_, lodCells_, lodObjectCells_;
    std::string lodWorld_;  // nombre del mundo en minúsculas (como en las rutas del LOD)
    std::function<void(ExteriorCell&)> prepare_;

    mutable std::mutex mu_;
    std::condition_variable cv_;
    std::deque<Job> queue_;
    std::set<uint64_t> wanted_;  // en cola, cargándose o entregadas
    std::vector<std::unique_ptr<ExteriorCell>> ready_;
    std::vector<Job> delivered_;
    int busy_ = 0, busyLod_ = 0, whole_ = 0;
    double wholeSpent_ = 0;
    static constexpr int kNear = 1;  // celdas de al lado, para sceneryFirst
    bool scenery_ = false;
    int cx_ = 0, cy_ = 0;
    Job doing_{};  // la que se está cargando, si busy_
    bool near(const Job& j) const { return std::max(std::abs(j.x - cx_), std::abs(j.y - cy_)) <= kNear; }
    size_t sceneryLeft() const;  // con el cerrojo puesto
    bool stop_ = false;
    std::thread thread_;
};

}  // namespace f3
