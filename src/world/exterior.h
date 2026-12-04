// Exteriores: espacios de mundo (WRLD), terreno (LAND) y carga de celdas exteriores alrededor del jugador.
// Todo sale de los ficheros del usuario. No depende de OpenGL: lo usan las gafas y la herramienta de PC.
//
// Una celda exterior mide 4096 unidades (~58,5 m) de lado. Su terreno es una rejilla de 33x33 alturas (cada
// 128 unidades) dividida en 4 cuadrantes de 17x17, cada uno con una textura base y capas encima con su opacidad
// por vértice.
#pragma once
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

namespace f3 {

constexpr float kExteriorCellSize = 4096.0f;
constexpr int kLandSide = 33;           // vértices por lado de una celda
constexpr int kQuadSide = 17;           // vértices por lado de un cuadrante
constexpr float kLandSpacing = 128.0f;  // unidades entre vértices
constexpr int kMaxLandLayers = 6;       // capas por cuadrante que se pintan (además de la base)
// La textura del suelo se repite cada kLandTextureTile unidades. Valor por comprobar en las gafas.
constexpr float kLandTextureTile = 512.0f;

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
    };

    // name: EditorID del WRLD ("Wasteland") o su formID en hexadecimal
    bool open(const EsmFile& esm, const std::string& name, std::string* error = nullptr);
    bool open(const EsmFile& esm, uint32_t worldId, std::string* error = nullptr);

    uint32_t formId() const { return formId_; }
    const std::string& editorId() const { return editorId_; }
    const CellInfo* cell(int x, int y) const;
    size_t cellCount() const { return cells_.size(); }
    size_t persistentRefs() const { return persistent_; }
    void bounds(int& x0, int& y0, int& x1, int& y1) const { x0 = minX_; y0 = minY_; x1 = maxX_; y1 = maxY_; }
    float defaultLandHeight() const { return defaultLand_; }
    float defaultWaterHeight() const { return defaultWater_; }

    static uint64_t key(int x, int y) { return (uint64_t(uint32_t(x)) << 32) | uint32_t(y); }

private:
    uint32_t formId_ = 0;
    std::string editorId_;
    float defaultLand_ = 0, defaultWater_ = 0;
    std::unordered_map<uint64_t, CellInfo> cells_;
    size_t persistent_ = 0;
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

// Una celda exterior lista para subir a la GPU
struct ExteriorCell {
    int x = 0, y = 0;
    bool objects = false;          // false: solo terreno (anillo lejano); true: terreno + objetos + colisión
    bool hasLand = false;
    TerrainChunk terrain;
    CellScene scene;               // objetos (solo si objects); incluye el terreno como modelo para chocar
    int terrainPlacement = -1;     // colocación del terreno en scene (no se pinta como objeto)
    float waterHeight = 0;
    bool hasWater = false;
    CollisionWorld collision;      // solo si objects
    std::vector<Image> images;     // por scene.textures (objects) o terrain.textures (solo terreno); vacías si
                                   // ya estaban en la GPU
};

// Luz de día fija para los exteriores (hasta que se lean el clima y la hora)
void exteriorDaylight(CellScene& scene);

// Monta una celda exterior. objects = false: solo el terreno.
bool buildExteriorCell(const EsmFile& esm, const GameData& data, const Worldspace& ws, LandTextures& tex, int x, int y,
                       bool objects, ExteriorCell& out, std::string* error = nullptr);

// Carga de celdas en un hilo aparte. Las cercanas (radio de objetos) se cargan enteras; las del anillo lejano
// (hasta el radio de terreno), solo con el terreno.
class ExteriorStreamer {
public:
    // prepare: se llama en el hilo de carga con cada celda montada (decodificar texturas, colisiones...)
    ExteriorStreamer(std::shared_ptr<const EsmFile> esm, std::shared_ptr<const GameData> data,
                     std::shared_ptr<const Worldspace> ws, int objectRadius, int terrainRadius,
                     std::function<void(ExteriorCell&)> prepare);
    ~ExteriorStreamer();

    struct Unload {
        int x, y;
        bool objects;
    };
    // Centra la carga en la celda (cx, cy). Devuelve lo que ya se entregó y ahora sobra (con un margen de
    // una celda para no cargar y descargar al andar por el borde).
    std::vector<Unload> center(int cx, int cy);
    // Celdas terminadas desde la última llamada
    std::vector<std::unique_ptr<ExteriorCell>> takeReady();
    size_t pending() const;
    const Worldspace& world() const { return *ws_; }

private:
    struct Job {
        int x, y;
        bool objects;
    };
    void run();
    static uint64_t jobKey(int x, int y, bool objects) { return (Worldspace::key(x, y) << 1) ^ (objects ? 1u : 0u); }

    std::shared_ptr<const EsmFile> esm_;
    std::shared_ptr<const GameData> data_;
    std::shared_ptr<const Worldspace> ws_;
    int objectRadius_, terrainRadius_;
    std::function<void(ExteriorCell&)> prepare_;

    mutable std::mutex mu_;
    std::condition_variable cv_;
    std::deque<Job> queue_;
    std::set<uint64_t> wanted_;  // en cola, cargándose o entregadas
    std::vector<std::unique_ptr<ExteriorCell>> ready_;
    std::vector<Job> delivered_;
    int busy_ = 0;
    bool stop_ = false;
    std::thread thread_;
};

}  // namespace f3
