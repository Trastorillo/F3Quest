// Exteriores en las gafas: carga de celdas alrededor del jugador (src/world/exterior.h), subida a la GPU poco a
// poco, terreno con sus capas de textura, objetos, agua, colisiones y puertas. Va aparte de main.cpp para que
// el resto del motor no dependa de esto: main.cpp solo llama a update(), draw(), move() y a las puertas.
#pragma once
#include <cmath>
#include <GLES3/gl3.h>

#include <atomic>
#include <cstdint>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

#include "data/esm.h"
#include "world/bug_marks.h"
#include "world/whale.h"
#include "world/cell.h"
#include "world/destruction.h"
#include "world/door_anim.h"
#include "world/exterior.h"
#include "world/exterior_walk.h"
#include "world/occlusion.h"
#include "world/weather.h"
#include "decal_gl.h"
#include "frustum.h"
#include "fx_gl.h"
#include "glass_gl.h"
#include "mirror_gl.h"
#include "side_task.h"
#include "stereo.h"
#include "water_mirror.h"

namespace f3 { struct ActorModel; }

namespace f3x {

class ExteriorView {
public:
    // Las luces breves de los disparos y las explosiones (burst_gl.h), para los próximos draw()
    void setFlashes(const std::vector<f3::PointLight>* lights) { flashes_ = lights; }
    // La luz del Pip-Boy (world/spot.h), para los próximos draw(). nullptr: apagada
    void setLamp(const f3::SpotLight* lamp) { lamp_ = lamp; }
    // Radios en celdas (4096 unidades): objetos y colisión cerca, solo terreno más lejos
    static constexpr int kObjectRadius = 2;
    static constexpr int kTerrainRadius = 4;
    // LOD lejano (bloques de terreno y edificios de la carpeta landscape\lod del mundo), en celdas
    static constexpr int kLodCells = 40;        // ~2,3 km
    static constexpr int kLodObjectCells = 12;  // ~700 m (los bloques de edificios pesan mucho: ~6.500 triángulos de media)
    // Plano lejano de la proyección en el exterior (metros): tiene que llegar hasta el LOD
    static constexpr float kFarMeters = 2500.0f;
    // En el vertibird, hasta el borde del mapa (ExteriorStreamer::fly)
    static constexpr float kFlyMeters = 7500.0f;
    float farMeters() const { return flying_ ? kFlyMeters : kFarMeters; }
    void fly(bool on, float yaw, float turning) { flying_ = on, flyYaw_ = yaw, flyTurn_ = turning; }
    // Para el próximo draw: la cabina en la que van los ojos. De lo de fuera se pinta lo que se ve por sus ventanas. nullptr: nada
    void windows(const f3::CellScene* cabin, f3::Occluders* walls) { cabin_ = cabin, walls_ = walls; }

    ExteriorView() = default;
    ~ExteriorView();
    ExteriorView(const ExteriorView&) = delete;
    ExteriorView& operator=(const ExteriorView&) = delete;

    // Compila los shaders (con el contexto GL activo). Una vez.
    bool init();
    // Empieza a cargar un espacio de mundo. El índice del mundo se monta en otro hilo.
    // world: formID del WRLD; si es 0, se busca por worldName (EditorID).
    void start(std::shared_ptr<const f3::EsmFile> esm, std::shared_ptr<const f3::GameData> data, uint32_t world,
               const std::string& worldName);
    // Libera la GPU y para el hilo de carga
    void stop();
    bool active() const { return active_; }
    const std::string& error() const { return error_; }

    // Cada fotograma, antes de pintar: pide celdas según la posición y sube un poco a la GPU
    void update(const float player[3]);
    // La celda del jugador está en la GPU y tiene colisiones
    bool ready(const float player[3]) const;
    // Y además las de al lado, el suelo de alrededor y el horizonte
    bool sceneryReady(const float player[3]) const;
    // Con la pantalla de carga puesta: eso va primero y se sube más por fotograma (no hay mundo que pintar)
    void hurry(bool on);
    // Pinta el mundo. vp: vista-proyección (mundo del juego -> recorte, columnas). eye: ojo en el mundo.
    void setWhale(const f3::WhaleFlight* w) { whale_ = w; }  // en cada fotograma; nullptr: no hay partida
    // cover: sin lo que tapan los edificios y el terreno (modo Quality). Solo para los ojos, no para la mira
    void draw(const float vp[16], const float eye[3], bool cover = false);
    // Las sombras del sol (modo Quality): una vez por fotograma, antes de ponerse a pintar los ojos
    // load: qué parte de su tiempo gasta la gráfica (RenderScale::load)
    void castSun(const float player[3], float load);
    void castMirror();  // lo mismo con el reflejo del agua
    bool sunReady() const { return sunMap_.ready(); }
    float sunAt(const float at[3]) const;  // 1 al sol, 0 si un objeto lo tapa
    // Color del cielo (lineal) para borrar la pantalla
    const float* skyColor() const { return light_.fogColor; }
    // Hora del juego (0-24) y tiempo atmosférico. El reloj avanza en animate() (TimeScale del ESM: 30 = un día
    // en 48 minutos reales). Empieza en GameHour del ESM y se conserva al entrar y salir de interiores.
    float hour() const { return sky_.hour(); }
    void setHour(float h) { sky_.setClock(h); }  // más el desfase de skipHours
    void setDays(double d) { sky_.setDays(d); }  // días pasados: la fase de la luna
    // Variables globales de la partida, para los tiempos cuya probabilidad depende de una
    void setGlobals(std::function<float(uint32_t)> f) { sky_.globalOf = std::move(f); }
    void winterLight(bool on) { sky_.winterLight = on; }
    const f3::SkySystem& sky() const { return sky_; }
    // Cada celda con objetos ya subida
    template <class F> void eachScene(const F& f) const {
        for (const auto& [k, c] : cells_)
            if (c.uploaded && c.data && c.data->kind == f3::ExteriorKind::Objects) f(c.data->scene, c.fx);
    }
    std::function<void(const f3::CellScene&, int placement, const f3::NifModel& skeleton, const std::vector<f3::NifXform>& world)> onPose;  // la postura de un personaje, cuando cambia
    std::function<void(const f3::CellScene&)> onDrop;  // antes de soltar una celda
    // Luz y niebla del exterior (para pintar con ellas lo que no es del mundo: el cuerpo del jugador)
    const f3::CellScene& lighting() const { return light_; }  // con el sol que le da al jugador
    // Con el que le da a otra cosa. key: cuál es; at: dónde se mira, y se hace la media. Vale hasta la siguiente llamada
    const f3::CellScene& lighting(uint32_t key, const float (*at)[3], int count);

    // Colisiones (las de la celda donde está el punto: terreno + objetos)
    bool groundHeight(float x, float y, float zTop, float zBottom, float& z, bool seats = true) const;
    bool terrainHeight(float x, float y, float& h) const;  // solo el terreno; false donde no hay
    // Terreno y objetos de una caja, para el mapa local del Pip-Boy
    // Rayo (dir unitario) contra los objetos de las celdas de alrededor: distancia, o < 0. Sin el terreno
    float raycast(const float from[3], const float dir[3], float maxDist) const;
    void trianglesIn(const float lo[3], const float hi[3], std::vector<f3::CollisionTri>& out) const;
    bool move(float pos[3], float dx, float dy, float& velZ, float dt) const;
    // Agua en (x, y): la superficie más alta por debajo de zTop (la de la celda y la de los modelos de agua de
    // la celda y sus vecinas) y su tipo (WATR)
    bool waterAt(float x, float y, float zTop, float& z, uint32_t* type = nullptr, bool deep = false) const;
    // Material de lo que se pisa en (x, y) con los pies a la altura z (para los pasos)
    f3::Surface groundSurface(float x, float y, float z) const;

    // Puertas de las celdas cercanas
    struct DoorRef {
        uint64_t cell = 0;
        int index = -1;
        bool valid() const { return index >= 0; }
        bool operator!=(const DoorRef& o) const { return cell != o.cell || index != o.index; }
    };
    DoorRef aimedDoor(const float player[3], float yaw) const;
    const f3::Door* door(const DoorRef& d) const;
    // Abre o cierra una puerta sin destino: con la animación de su modelo si la trae (deja de chocar al acabar de
    // abrirse); si no, se oculta y deja de chocar
    void toggleDoor(const DoorRef& d, bool instant = false);
    bool doorMoving(uint32_t ref);

    // ---- Partida (GameWorld): cambios en las referencias de las celdas cargadas. Devuelven false si no está montada.
    bool moveRef(uint32_t ref, const float pos[3], const float rot[3]);
    // Lo suelto que frena, y que vuelva a chocar donde está ahora (CollisionWorld::looseNear y settle)
    void looseNear(const float pos[3], float reach, std::vector<uint32_t>& out) const;
    bool settle(uint32_t ref, const float player[3], float room);
    bool enableRef(uint32_t ref, bool on);
    // Cambia el modelo de un personaje por otro ya montado (f3::buildClothed)
    const f3::CellScene* sceneOf(uint32_t ref);
    bool swapActor(uint32_t ref, f3::ActorModel& a);
    bool setLook(uint32_t ref, int look, float since);  // lo que se rompe (world/destruction.h)
    const std::vector<f3::NifXform>* deltas(const f3::CellScene* scene, int placement) const;
    bool openRef(uint32_t ref, bool open, bool instant = false);
    // TriggerLODApocalypse: desde ahora el LOD de Megatón, destruido (y los bloques ya puestos, otra vez)
    void lodApocalypse();
    bool hasRef(uint32_t ref) { int pi; return cellOfRef(ref, pi) != nullptr; }
    bool setSolid(uint32_t ref, bool on);  // que choque o no, sin dejar de pintarse
    // Su modelo y dónde está (LooseObjects). false: no está cargada o no se ve
    bool place(uint32_t ref, const f3::NifModel*& model, const float*& m);
    float playGroup(uint32_t ref, int group, float since);  // PlayGroup: lo que dura, < 0 si no la trae
    // Celda con objetos que entra (ya subida) o que se va a soltar: el combate lleva a sus personajes
    std::function<void(f3::CellScene& scene, f3::CollisionWorld& cw, bool up)> onArea;
    // ¿Está en un mueble? A ese no se le pega al suelo (f3::actorFloor)
    std::function<bool(uint32_t ref)> inFurniture;
    std::function<float(uint32_t ref, const float pos[3])> waterLine;  // CombatWorld::waterLine
    // Pose de un personaje que lleva otro (combate, andar). false: la de reposo.
    std::function<bool(const f3::CellScene& scene, int placement, std::vector<f3::NifXform>& world)> actorPose;
    // Celdas con objetos que han terminado de subir desde la última llamada: el mundo les pone lo que ha cambiado
    std::vector<std::pair<int, int>> takeShown();
    // Vuelve a llamar a onArea con las celdas que ya estaban subidas (se acaba de poner)
    void reannounce() {
        for (auto& [k, c] : cells_)
            if (onArea && c.uploaded && c.data && c.data->kind == f3::ExteriorKind::Objects) onArea(c.data->scene, c.data->collision, true);
    }
    uint32_t worldId() const { return world_ ? world_->formId() : wanted_; }
    const f3::Worldspace* world() const { return world_.get(); }
    // Índice de un mundo que ya ha abierto otro (GameWorld): start() no lo vuelve a leer
    void offerWorld(std::shared_ptr<const f3::EsmFile> esm, std::shared_ptr<const f3::Worldspace> ws) {
        if (ws) lastWorld_ = std::move(ws), lastEsm_ = esm;
    }
    std::shared_ptr<const f3::Worldspace> worldspace(uint32_t world) const {
        if (world_ && world_->formId() == world) return world_;
        return lastWorld_ && lastWorld_->formId() == world ? lastWorld_ : nullptr;
    }
    // Cada fotograma: avanza las puertas que se están moviendo
    void animate(float dt);
    // Pose de los personajes para este fotograma, con lo que ven los ojos. fighting: si está en combate
    void poseActors(const EyesView& eyes, const std::function<bool(uint32_t)>& fighting);
    // Parpadeo, mirada y labios de los personajes cercanos. eye: donde está el jugador
    void animateFaces(const float eye[3], float dt);
    // Partículas y demás efectos de las celdas cargadas, vistos desde view. Después de animate() y antes de draw()
    void updateFx(const f3::FxView& view, f3::FxFrame& frame, const f3::SceneFx::RegionColor& region);

    // Puntero láser de depuración (main.cpp pinta el rayo): busca a qué apunta (dir normalizada) y lo resalta al pintar.
    // Con dist, solo lo que esté más cerca. false: nada
    bool point(const float origin[3], const float dir[3], float dist, f3::RayPick& pick);
    void stopPointing() { ptrPlacement_ = -1; }
    const f3::CellScene* pointed(bool& terrain) const;  // la escena de lo señalado; nullptr: nada
    void highlight(bool on) { ptrShown_ = on; }
    // El cielo a otra hora, para ver la luz: se suma a la de la partida hasta quitarlo (el reloj, las misiones y los horarios no cambian)
    void skipHours(float hours);
    void farShadows(bool on) { farShade_ = on; }  // las del mapa ancho (far_test.h)
    void holdStill(bool on) { steady_ = on; }  // que no cambie hasta dónde se ve lo menudo (far_test.h)
    float skipped() const { return sky_.shift(); }
    static constexpr float kPointerRange = 6000.0f;  // ~85 m

    std::string stats() const;  // para el registro
    // Lo más que miden las texturas de los objetos (GameOptions::objectTextureSize). Antes de start()
    void setObjectTextureSize(int size) { objectTexSize_ = size; }

    // formID del registro CELL de la celda (x, y) del mundo cargado (0 si aún no está o no existe). Para el sonido.
    uint32_t cellFormId(int x, int y) const;

private:
    int objectTexSize_ = 512;
    struct Shape {
        GLuint vao = 0, vbo = 0, ibo = 0;
        GLsizei count = 0;
        GLuint tex = 0;
        GLuint glow = 0;  // mapa de brillo (0: su luz propia sale de toda la forma)
        GLuint relief = 0;  // mapa de relieve (0: liso) y lo cerrado que es su brillo
        float gloss = 0;
        fxgl::ShapeMirror mirror;
        bool blend = false;
        bool shadow = false;  // sale en el mapa de las sombras del sol
        bool alone = false;  // se ordena por su sitio (NifShape::alone)
        float center[3] = {0, 0, 0};
        std::vector<f3::NifShape::Part> parts;  // cristal de varios trozos (glass_gl.h)
        bool glass = false;  // cristal: primero sus caras de detrás
        bool hair = false;  // pelo, cejas, barba: el núcleo escribe profundidad y los bordes se mezclan (kHairCore)
        GLenum src = GL_SRC_ALPHA, dst = GL_ONE_MINUS_SRC_ALPHA;
        float alphaRef = -1;
        bool solid() const { return !blend && !hair && alphaRef <= 0; }  // sin recorte: tapa entera
        bool unlit = false, doubleSided = false;
        bool decal = false;  // pegada a otra superficie (NifShape::decal)
        float emissive[3] = {0, 0, 0};
        float matAlpha = 1;
        fxgl::ShapeFx fx;  // haz, brillo o sombra pintada
        int shape = -1;  // índice en NifModel::shapes (para las piezas animadas)
        bool skinned = false;  // personaje: piel en la GPU (posiciones en espacio de la malla, huesos y pesos)
    };
    struct Model {
        std::vector<Shape> shapes;
        int alone = 0;  // cuántas van por su sitio
        int refs = 0;
        bool hasBlend = false, hasSolid = false, hasCut = false, hasHair = false, hasShadow = false;
    };
    struct Tex {
        GLuint id = 0;
        size_t bytes = 0;  // en la GPU (aprox.)
    };
    std::atomic<size_t> texBytes_{0};  // la miran también los hilos que leen texturas
    bool s3tc_ = false;  // la GPU acepta DXT (sRGB): se suben comprimidas
    // Olas de un tipo de agua, en la GPU
    struct Waves {
        GLuint tex = 0;
        float range = 1;
    };
    struct Water {
        GLuint vao = 0, vbo = 0, ibo = 0;
        GLsizei count = 0;
        Waves waves;
        const f3::WaterSurface* surface = nullptr;  // en Cell::data
    };
    struct Cell {
        std::vector<Water> water;
        std::unique_ptr<f3::ExteriorCell> data;
        std::vector<std::string> texPaths;  // las que ha contado (para soltarlas)
        size_t texUp = 0, modelUp = 0;
        std::vector<Model*> models;         // por scene.models (nullptr: terreno o sin formas)
        GLuint tVao = 0, tVbo = 0, tIbo = 0;
        GLuint quadTex[4][1 + f3::kMaxLandLayers] = {};
        int quadLayers[4] = {0, 0, 0, 0};
        int quadFirst[4] = {0, 0, 0, 0}, quadCount[4] = {0, 0, 0, 0};  // índices de cada cuadrante (con faldón)
        bool terrainUp = false;
        bool uploaded = false;
        double shownAt = 0;                 // volando, desde cuándo se ve (nowMs); 0: desde siempre
        bool close = true;                  // ya con sus edificios de verdad (FlightView::close), y desde cuándo
        double closeAt = 0;
        f3::SceneFx fx;                     // partículas, haces y piezas que se mueven solas
        f3::DoorAnimator doors;             // puertas de la celda que se mueven o están abiertas
        // Personajes: paleta de huesos de cada forma con piel, por colocación (filas de 4 floats, 3 por hueso)
        std::vector<std::vector<std::vector<float>>> palettes;
        // Luces puntuales que tocan al terreno de la celda (las más fuertes de la celda)
        int terrainLights[f3::kMaxLightsPerObject];
        int terrainLightCount = 0;
        // Lo que tapan los edificios (hideCovered): la caja de cada cuadrante del terreno y cuándo se vio
        float quadLo[4][3] = {}, quadHi[4][3] = {};
        bool quadBoxed = false;
        uint32_t quadSeen[4] = {0, 0, 0, 0};
        bool quadGone[4] = {false, false, false, false};
    };
    std::vector<std::pair<float, Cell*>> fxOrder_;
    fxgl::MagicUniforms magicC_, magicS_;  // de objectProg_ y solidProg_
    fxgl::Uniforms fxu_, fxs_, fxf_[2];  // de objectProg_, solidProg_ y farProg_
    fxgl::LampUniforms lampT_, lampC_, lampS_;  // del terreno y de esos dos
    fxgl::MirrorUniforms mirrorC_, mirrorS_;
    const f3::SpotLight* lamp_ = nullptr;
    fxgl::SpotUniforms spotT_, spotC_, spotS_;  // los de las lámparas, en los mismos
    std::vector<const f3::SpotLight*> spots_, groundSpots_;  // los que se ven en este ojo
    fxgl::SunMap sunMap_;
    fxgl::SunUniforms sunT_, sunC_, sunS_;
    struct SunCaster { const Model* model; const Cell* cell; size_t placement; };
    std::vector<SunCaster> sunList_;  // lo que falta por pintar del mapa que se está haciendo
    size_t sunNext_ = 0;
    fxgl::SunMap wideMap_{f3::SunShadow::kWide, fxgl::kSunWideUnit};  // el ancho, para lo de lejos
    fxgl::SunUniforms sunTF_, sunF_[2];  // de farTerrain_ y farProg_
    std::vector<SunCaster> wideList_;
    size_t wideNext_ = 0;
    long wideTris_ = 0;
    int wideMade_ = 0;
    float wideOn_ = 0;
    bool wideTurn_ = false, farShade_ = true;
    // En pocos trozos: cada uno cuesta traer y guardar el mapa entero, lleve lo que lleve
    static constexpr long kWideTriangles = 60000, kWideTight = 40000;
    static constexpr size_t kWideObjects = 200;
    void wideShadows(const float player[3], const float sun[3]);
    void drawWide();
    struct Lit { float seen = 1, goal = 1; unsigned asked = 0, frame = 0; };
    std::unordered_map<uint32_t, Lit> spotsLit_;
    f3::CellScene litAt_;
    float fullSun_[6] = {};  // la luz del sol sin lo que le tape al jugador: lineal y en gamma
    // Lo que se pinta del mapa por fotograma: poco y siempre igual, sin golpes. Con la gráfica justa (kTight de su tiempo), aún
    // menos, y sin suavizar los bordes; se le pasa cuando baja de kEase
    static constexpr long kSunTriangles = 20000, kSunTight = 8000, kSunFirst = 60000;  // first: aún no hay ninguno que enseñar
    static constexpr size_t kSunObjects = 80;
    static constexpr float kTight = 0.84f, kEase = 0.72f;
    bool sunTight_ = false;
    float sunSoft_ = f3::SunShadow::kNear;
    int sunFrames_ = 0, sunLight_ = 0;  // para el registro: fotogramas, y en cuántos iba justa
    float sunOn_ = 0, sunSeen_ = 1, sunGoal_ = 1;  // sunSeen_: cuánto sol le da al jugador
    unsigned sunFrame_ = 0;
    static constexpr float kSpotFar = 7000.0f;  // unos 100 m
    double waterTime_ = 0;  // reloj de las olas (s)
    float animTime_ = 0;  // reloj de las animaciones de los personajes (s)
    // Pose de los personajes: a menos de ~43 m cada fotograma; hasta ~100 m, uno de cada 2; más lejos, uno de cada 8
    static constexpr float kActorNear = 3000.0f;
    static constexpr float kActorMid = 7000.0f;
    static constexpr float kWarpNear = 2500.0f;  // SpaceWarp: hasta dónde se mira si un objeto se ha movido
    float lastEye_[3] = {0, 0, 0};  // ojo del último draw()
    bool lastEyeValid_ = false;
    unsigned animFrame_ = 0;
    // Las luces de una colocación (o del terreno) a los uniformes del programa
    void setLights(GLint count, GLint pos, GLint color, GLint radius, const f3::CellScene& sc, const int* lights, int n,
                   const float center[3], float reach);
    const std::vector<f3::PointLight>* flashes_ = nullptr;
    bool flashReaches(const float center[3], float reach) const;
    static std::vector<std::string> texturePaths(const f3::ExteriorCell& c);

    void prepare(f3::ExteriorCell& c);  // hilo de carga: decodifica las texturas que aún no están
    void uploadSome();
    bool uploadCell(Cell& c);
    bool uploadModels(Cell& c);
    // Subidas a la GPU por tiempo, no por número: cada fotograma hasta kUploadMs (siempre al menos una cosa, para
    // que no se atasque con una textura grande). Antes eran 2 texturas y 8 modelos, fuesen como fuesen.
    static constexpr double kUploadMs = 2.0, kHurryMs = 7.0;
    bool hurry_ = false;
    double uploadDeadline_ = 0;  // en ms del reloj monotónico
    bool uploadedAny_ = false;
    bool uploadTimeLeft() const;
    void uploadTerrain(Cell& c);
    void uploadWater(Cell& c);
    Waves waves(const f3::WaterLook& look);
    std::unordered_map<const f3::WaterLook*, Waves> waves_;
    void drawWater(const float vp[16], const float eye[3], const EyesFrustum& fr);
    GLuint acquireTex(const f3::ExteriorCell& c, const std::string& path, const f3::Image* img);
    void releaseTex(const std::string& path, bool put);
    bool readTexture(const f3::ExteriorCell& c, const std::string& path, f3::Image& out);
    void freeCell(Cell& c);
    const Cell* objectsCellAt(float x, float y) const;
    bool objectGround(float x, float y, float zTop, float zBottom, float& z, bool seats = true) const;  // objetos de esta celda y vecinas
    struct Blended {
        float dist2;
        const Cell* cell;
        size_t placement;
        const Model* model;
        float show = 1;  // lo que va apareciendo (FlightView::shows)
    };
    // Lo que tapan los edificios y el terreno, un mapa por ojo (world/occlusion.h). Solo si hay tanto que pintar que sale a cuenta
    static constexpr size_t kCoverFrom = 700;  // llamadas de pintado
    static constexpr int kCoverTriangles = 20000;  // en las peores vistas de la plaza de la radio entran 18756
    f3::Occlusion cover_[2];
    SideTask coverTask_;
    bool coverOn_ = false;
    const f3::CellScene* cabin_ = nullptr;  // windows()
    f3::Occluders* walls_ = nullptr;
    bool flying_ = false, flew_ = false, high_ = false;  // fly()
    float flyYaw_ = 0, flyTurn_ = 0;
    bool steady_ = false;
    float farTiny_ = f3::FlightView::kStart, load_ = 0;  // FlightView::afford
    size_t nearCalls_ = 0;
    int sector_ = -1;  // hacia dónde mira (FlightView::sector) y si va alto
    static float since(double at);  // segundos desde at; mucho, si es 0: no tiene que ir apareciendo
    static float age(const Cell& c) { return since(c.shownAt); }
    float speed_[2] = {0, 0}, was_[2] = {0, 0};  // del aparato, para pedir antes las celdas hacia las que va
    double wasAt_ = 0;
    size_t covered_ = 0;  // para el registro: llamadas que se han quitado
    void hideCovered(const float vp[16], const float eye[3]);
    std::vector<std::pair<float, const Cell*>> ground_;  // terreno, de cerca a lejos
    std::vector<Blended> blended_, hairy_, near_, lod_;  // near_ y lod_: lo opaco, de cerca a lejos
    void drawPointed();
    bool ptrShown_ = true;
    uint64_t ptrCell_ = 0;
    int ptrPlacement_ = -1;
    mutable f3::ExteriorWalk walk_;  // move() es const para main.cpp
    void updateHoles();
    void checkGround();  // al registro, si alguna celda de alrededor se queda sin suelo
    int bare_ = 0;
    float holeTerrain_[4] = {1, 1, 0, 0};
    static constexpr int kHoleSide = 2 * kTerrainRadius + 1;  // celdas con objetos alrededor del jugador: una fila en cada entero
    int holeBits_[kHoleSide] = {};

    Cell* cellOfRef(uint32_t ref, int& placement);
    std::vector<std::pair<int, int>> shown_;
    uint32_t wanted_ = 0;  // mundo pedido, mientras se abre

    bool active_ = false;
    std::string error_;
    std::shared_ptr<const f3::EsmFile> esm_;
    std::shared_ptr<const f3::GameData> data_;
    std::future<std::shared_ptr<const f3::Worldspace>> opening_;
    std::shared_ptr<const f3::Worldspace> world_;
    // Índice del último mundo abierto: se guarda al parar para no recorrer otra vez el ESM al volver a salir
    std::shared_ptr<const f3::Worldspace> lastWorld_;
    std::weak_ptr<const f3::EsmFile> lastEsm_;  // el ESM de lastWorld_ (otra carpeta Data: no vale)
    std::unique_ptr<f3::ExteriorStreamer> streamer_;
    int centerX_ = 1 << 30, centerY_ = 1 << 30;
    bool arrived_ = false;

    std::map<uint64_t, Cell> cells_;
    std::vector<uint64_t> uploadOrder_;     // celdas por subir, en el orden en que llegaron
    f3::LateUnloads deferredUnload_;        // terreno lejano que espera a que su celda entera esté subida
    std::unordered_map<std::string, Tex> textures_;
    std::unordered_map<std::string, Model> models_;
    f3::SharedTextures shared_;  // quién lee cada textura y quién la está usando

    f3::CellScene light_;  // luz y niebla del exterior
    GLuint terrainProg_ = 0, objectProg_ = 0, solidProg_ = 0;
    // Modo Quality: los tres, sin relieve, focos ni sombras del sol, para lo que está más allá de kPlain. Ahí no se ve ninguno de
    // esos, y sus datos por vértice cuestan el doble (medido en Quest 3: 800 mil triángulos, 9 ms contra 4)
    GLuint farTerrain_ = 0, farProg_[2] = {0, 0};  // lo recortado y lo macizo
    static constexpr float kPlain = std::max(f3::kReliefFar, f3::SunShadow::kReach);
    GLuint fallbackTex_ = 0;
    GLuint waterProg_ = 0;
    struct {
        GLint vp, eye, scroll, uvScale, range, shallow, deep, reflection, optics, murk, sky, ambient, sun, sunDir, sunPos,
            sunColor, fogColor, fog, grade, gradeOff, swell, swellUv, bankColor, mirPos, mirAhead, mirRight, mirUp, mirOn, glint, heave, tall, hole, air, high;
    } wu_{};
    // Orillas y edificios en el reflejo del agua (world/skyline.h): una textura de una fila, un texel por rumbo
    f3::Skyline bank_;
    GLuint bankTex_ = 0;
    bool bankStale_ = true;   // ha entrado o salido una celda
    double bankTime_ = -1;    // una vez por fotograma, aunque se pinte ojo a ojo
    int bankX_ = 1 << 30, bankY_ = 1 << 30;
    void updateBank(const float eye[3]);
    // Reflejo con cámara (water_mirror.h, modo Quality)
    fxgl::WaterMirror mirror_;
    struct Mirrored { float far; const Model* model; const Cell* cell; size_t placement; };  // model nullptr: el suelo de la celda
    std::vector<Mirrored> mirrorList_;
    size_t mirrorNext_ = 0;
    static constexpr long kMirrorTriangles = 30000, kMirrorMost = 150000;  // por fotograma y en total. A OJO: sin medir en las gafas
    static constexpr size_t kMirrorObjects = 80;
    long mirrorTris_ = 0;
    int mirrorPieces_ = 0, mirrorCount_ = 0;
    float mirrorEye_[3] = {}, mirrorWay_[2] = {1, 0}, mirrorLevel_ = 0, mirrorNear_ = 1e30f, mirrorOn_ = 0;
    bool mirrorSeen_ = false;  // se ha pintado agua en el último fotograma
    GLuint skyProg_ = 0, skyVao_ = 0, skyVbo_ = 0, skyIbo_ = 0;
    // Cielo: clima, hora, nubes, sol y estrellas
    f3::SkySystem sky_;
    bool skyOpened_ = false;
    int skyCellX_ = 1 << 30, skyCellY_ = 1 << 30;
    float skyAudioWait_ = 0;
    void openSky();
    void updateSky(float dt);
    void drawSky(const float vp[16], const float eye[3]);
    GLuint skyTexture(const std::string& path);  // carga una textura del cielo (se queda para siempre; 0 si falta)
    std::unordered_map<std::string, GLuint> skyTex_;
    struct CloudMesh {
        GLuint vao = 0, vbo = 0, ibo = 0;
        GLsizei count = 0;
    };
    CloudMesh clouds_[4];  // capas de meshes\sky\clouds.nif: CloudDome, HorizonLayerClear, HorizonLayerOvercast, LowerLayer
    bool cloudsLoaded_ = false;
    void loadClouds();
    // La ballena de origami (world/whale.h), entre el cielo y lo demás
    const f3::WhaleFlight* whale_ = nullptr;
    struct {
        GLuint prog = 0, vao = 0, vbo = 0, ibo = 0, tex = 0, number = 0;
        GLsizei count = 0;
        int digit = -1;
        bool tried = false;
        GLint vp, model, eye, time, ambient, sun, sunDir, fogColor, fog, alpha, grade, gradeOff;
    } wh_{};
    bool loadWhale();
    void drawWhale(const float vp[16], const float eye[3]);
    GLuint cloudProg_ = 0;
    struct {
        GLint vp, eye, upper, lower, horizon, fogColor, sunPos, sunColor, sunVis, stars, grade, gradeOff, hasSun, hasGlare, hasStars, domeN, domeS, domeW,
            moon, moonDir, moonRight, moonUp;
    } su_{};
    struct {
        GLint vp, eye, scroll, color, alpha, grade, gradeOff;
    } cu_{};
    unsigned frames_ = 0;
    // Rendimiento (para el registro, cada ~11 s): ms de CPU de update, animate y draw (por ojo), medias y máximos,
    // y llamadas de pintado por ojo
    struct Perf {
        double sum = 0, max = 0;
        unsigned n = 0;
        void add(double ms) { sum += ms; max = ms > max ? ms : max; ++n; }
        double avg() const { return n ? sum / n : 0; }
    };
    Perf perfUpdate_, perfAnimate_, perfDraw_, perfUpload_, perfSun_, perfCover_;
    size_t drawCalls_ = 0, drawPasses_ = 0, mostCalls_ = 0;
    size_t triangles_ = 0, plainTriangles_ = 0;  // los pintados, y cuántos con los programas de lejos
    struct TerrainU {
        GLint vp, eye, ambient, sun, sunDir, fogColor, fog, origin, layers, base, layer[f3::kMaxLandLayers], grade, gradeOff,
            lightCount, lightPos, lightColor, lightRadius;
    } tu_{}, tf_{};  // de terrainProg_ y farTerrain_
    struct ObjectU {
        GLint vp, model, eye, ambient, sun, sunDir, fogColor, fog, tex, hasTex, unlit, alphaRef, alphaTop, matAlpha, emissive, glow, hasGlow, relief, hasRelief, gloss,
            additive, tint, hole, holeBits, holeOn, show, holeCell0, grade, gradeOff, skinned, lightCount, lightPos, lightColor,
            lightRadius;
    } ou_{}, os_{}, uf_[2]{};  // de objectProg_, solidProg_ y farProg_
    // Lo último que se le ha mandado a cada programa en este ojo, para no repetirlo. -2 y NAN: no se sabe
    struct Sent {
        int skinned = -2, hasTex = -2, unlit = -2, hasGlow = -2, hasRelief = -2, additive = -2, lights = -2, hole = -2;
        float alphaRef = NAN, matAlpha = NAN, gloss = NAN, show = NAN, emissive[3] = {NAN, NAN, NAN};
    };
};

}  // namespace f3x
