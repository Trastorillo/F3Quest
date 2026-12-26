// Efectos que aparecen de golpe: fogonazos, trazadoras, rayos, estelas, impactos, explosiones y chorros de sangre. Cada
// uno es un modelo del juego que se pone en marcha en un sitio y se va solo. Lo mueve el mismo motor que el resto de los
// efectos (world/fx.h, en modo «una vez»), con topes y reciclando el más antiguo. Los modelos se piden por adelantado y
// se leen en otro hilo, para que el primer disparo no dé un tirón. También lleva las luces breves (fogonazo, explosión)
// y las marcas que dejan los impactos.
// Sin OpenGL: scene se pinta como una escena más (android/burst_gl.h, tools/preview.cpp).
#pragma once
#include <functional>
#include <future>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "data/dds.h"
#include "world/fx.h"

namespace f3 {

struct BurstSpec {
    float hold = 0;             // s que está encendido; 0: lo que dure el modelo
    float fade = 0;             // y s que tarda en apagarse después
    bool whole = false;         // con hold: que no acabe antes de lo que dura el modelo
    bool loop = false;          // hasta que se pare con stop() (lo que vuela)
    float speed = 0, travel = 0;  // avanza por su eje Y a esa velocidad hasta esa distancia
    bool stretch = false;       // con speed: trazadora, no asoma por detrás de donde salió ni pasa de donde da
    float length = 0;           // rayo: se estira hasta esa longitud
    float soften = 0;           // más cerca que esto se aclara: una explosión encima no puede tapar toda la vista (VR)
    uint32_t owner = 0;         // de quién es (para llevarlo pegado a la boca de su arma)
};

class BurstFx {
public:
    static constexpr int kMaxModels = 160;   // la lista no puede moverse de sitio: se reserva entera
    static constexpr int kMaxSlots = 240;    // puestos (cada uno, de un modelo)
    static constexpr int kMaxPerModel = 10;
    static constexpr int kMaxActive = 48;    // a la vez
    static constexpr int kMaxLights = 3;
    static constexpr const char* kNearBullet = "|bala";  // detrás de la ruta: el mismo modelo, con la trazadora corta y fina
    using Handle = uint32_t;                 // 0: ninguno

    using AddOns = std::map<int, std::string>;  // índice de ADDN -> modelo
    static AddOns addOnsOf(const EsmFile& esm);
    std::string addOn(int index) const { auto it = addOns_.find(index); return it == addOns_.end() ? std::string() : it->second; }
    BurstFx(const GameData& data, AddOns addOns);
    ~BurstFx();

    // Pide un modelo (ruta del ESM). Devuelve su número, que vale para launch; -1 si no cabe o la ruta está vacía
    int want(const std::string& model);
    // Lo pone en marcha. Si aún se está leyendo, sale en cuanto esté (o se olvida si tarda demasiado)
    Handle launch(int model, const float m[16], const BurstSpec& spec);
    bool alive(Handle h) const;
    bool hasArt(int model) const;            // el modelo trae algo que pintar (o aún no se sabe)
    void move(Handle h, const float m[16]);
    void stop(Handle h);                     // deja de echar; lo que hay en el aire acaba
    // El último de ese modelo y ese dueño que sigue encendido (para alargarlo en vez de poner otro)
    Handle running(int model, uint32_t owner) const;
    void extend(Handle h, float hold);
    // Ha salido uno de ese modelo a menos de radius hace menos de seconds
    bool recent(int model, const float pos[3], float radius, float seconds) const;
    void light(const PointLight& L, float hold, float fade, Handle follow = 0);
    const std::vector<PointLight>& lights() const { return lit_; }  // las encendidas ahora, ya con su fuerza
    // La luz del Pip-Boy del jugador, para saber cuánto se le ve (lightAt). nullptr: apagada. La que alumbra es un foco (world/spot.h)
    void setLamp(const PointLight* lamp);
    const PointLight* lamp() const { return lampOn_ ? &lamp_ : nullptr; }

    void tick(float dt);                     // con el reloj del mundo (en V.A.T.S. va despacio)
    // Cada fotograma, antes que los demás efectos: mueve las partículas y las añade a frame
    void update(const FxView& view, FxFrame& frame, const SceneFx::TextureOf& texture);
    void clear();                            // se cambia de sitio
    // Para llevar los pegados a un arma: f(dueño, matriz). false: su dueño ya no está
    void follow(const std::function<bool(uint32_t owner, float m[16])>& f);

    CellScene scene;                         // una colocación por puesto
    std::vector<Image> images;               // por textura de scene; se vacían al subirlas
    const SceneFx& fx() const { return fx_; }
    int active() const;
    int modelsReady() const;
    int modelsWaiting() const;
    std::string modelName(int model) const { return models_[size_t(model)].key; }
    float modelLength(int model) const { return models_[size_t(model)].length; }

    bool background = false;                 // leer en otro hilo (las gafas); si no, al pedirlo
    bool wantImages = false;                 // leer también las texturas
    int maxTexture = 256;
    // Las gafas: sube el modelo a la GPU, un poco cada vez; true cuando está. Sin función, está en cuanto se lee
    std::function<bool(int sceneModel)> upload;

private:
    struct Model {
        std::string key;
        enum State { kQueued, kReading, kRead, kReady, kNone } state = kQueued;
        int index = -1;                      // en scene.models
        float center[3] = {0, 0, 0}, radius = 0;
        float length = 0;
        float beam = 0;                      // hasta dónde llega el rayo en el fichero (nodo BeamEnd)
        float tail = 0;                      // lo que mide hacia atrás
        std::vector<int> slots;
    };
    struct Read {
        int model = -1;
        bool ok = false;
        NifModel nif;
        std::vector<std::string> textures;   // las suyas
        std::vector<Image> images;
        std::vector<int> shapeTexture, fxTexture;
    };
    struct Slot {
        int model = -1;
        bool on = false, off = false;        // off: ya no echa nada nuevo
        uint8_t generation = 1;
        BurstSpec spec;
        float m[16];
        float age = 0, emit = 0;
        uint64_t order = 0;
    };
    struct Pending { int model = -1; float m[16]; BurstSpec spec; float age = 0; };
    struct Flash { PointLight light; float hold = 0, fade = 0, age = 0; Handle follow = 0; bool on = false; };

    static Read read(const GameData& data, const AddOns& addOns, int model, std::string key, bool images, int maxTexture, std::vector<std::string> have);
    void adopt(Read r);
    void pump();
    void ready(Model& m);
    int addSlot(int model);
    void place(int slot);
    const Slot* slot(Handle h) const;
    void end(int slot);

    const GameData& data_;
    const AddOns addOns_;
    std::vector<Model> models_;
    std::unordered_map<std::string, int> byPath_;  // tal como viene en el ESM
    std::unordered_map<std::string, int> byKey_;
    std::vector<Slot> slots_;
    std::vector<Pending> pending_;
    Flash flashes_[kMaxLights];
    std::vector<PointLight> lit_;
    PointLight lamp_{};
    bool lampOn_ = false;
    std::future<Read> job_;
    SceneFx fx_;
    double clock_ = 0;
    float owed_ = 0;                         // tiempo del mundo aún sin mover en fx_
    uint64_t order_ = 0;
};

// Marcas en paredes y suelos: balazos, quemaduras, salpicaduras de sangre. Se pegan a la superficie y se borran al rato.
class BurstMarks {
public:
    static constexpr int kMax = 60;
    static constexpr float kLife = 40, kFade = 3;  // s
    // Altura del suelo en un punto, para las grandes; false si ahí no hay
    using Ground = std::function<bool(float x, float y, float near, float& z)>;
    // texture: la ruta tiene que seguir viva (la de un ImpactInfo guardado). tile: cuarto de la textura (-1: entera)
    void add(const std::string* texture, const float pos[3], const float normal[3], float width, float height, float turn,
             const float color[3], int tile, const Ground& ground);
    void tick(float dt);
    void clear() { count_ = next_ = 0; }
    int count() const { return count_; }
    // Los monta en frame (cuadrados sobre lo que tocan). light: de dónde sale la luz de la zona
    void build(const float eye[3], const float fwd[3], const CellScene* light, FxFrame& frame, const std::function<uint32_t(const std::string&)>& texture) const;
private:
    static constexpr int kGrid = 5;          // tramos por lado de las grandes
    struct Mark {
        const std::string* texture = nullptr;
        float pos[3], normal[3], x[3], y[3];
        float color[3];
        float age = 0, reach = 0;
        int tile = -1;
        bool big = false;
        float lift[(kGrid + 1) * (kGrid + 1)];  // de las grandes: cuánto se levanta cada punto
    };
    Mark marks_[kMax];
    int count_ = 0, next_ = 0;
};

// Matriz con el eje Y (o Z) del modelo hacia dir, girado turn radianes sobre él
void aimMatrix(const float pos[3], const float dir[3], bool alongZ, float turn, float m[16]);

}  // namespace f3
