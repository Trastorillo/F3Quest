// Referencias sueltas: lo que la partida pone en escena y la celda no trae montado. Lo que crea PlaceAtMe, los
// personajes que llegan de otra celda y los objetos desactivados al empezar que un guion activa. Se piden con want();
// se montan por tandas en otro hilo (una escena pequeña por tanda) y se pintan con el mismo programa que los interiores.
// Va igual dentro que fuera. main.cpp pone las funciones y la pinta.
#pragma once
#include <functional>
#include <future>
#include <memory>
#include <set>
#include <vector>

#include "data/dds.h"
#include "data/esm.h"
#include "gpu_shape.h"
#include "world/cell.h"
#include "world/collision.h"
#include "world/destruction.h"
#include "world/door_anim.h"

namespace f3 { struct ActorModel; }

class ExtraRefs {
public:
    struct Batch {
        f3::CellScene scene;
        std::vector<f3::Image> images;
        f3::CollisionWorld collision;
        std::vector<std::vector<GpuShape>> models;
        std::vector<GLuint> textures;
        std::vector<std::vector<std::vector<float>>> palettes;
        f3::DoorAnimator anim;
        f3::SceneFx fx;
    };

    ~ExtraRefs() { clear(); }

    // ---- Los pone main.cpp
    // Cómo está ahora la referencia en la partida. false: ya no está aquí o está desactivada
    std::function<bool(uint32_t ref, f3::RefPlace& out)> describe;
    // ¿Está ya cargado el sitio donde va? (en el exterior, su celda). Si no, espera
    std::function<bool(const f3::RefPlace& p)> siteReady;
    // La escena de verdad ya la tiene: no hace falta aquí
    std::function<bool(uint32_t ref)> inScene;
    std::function<bool(float x, float y, float zTop, float zBottom, float& z)> ground;
    std::function<bool(uint32_t ref)> inFurniture;  // a ese no se le pega al suelo (f3::actorFloor)
    std::function<float(uint32_t ref, const float pos[3])> waterLine;  // CombatWorld::waterLine
    std::function<GLuint(const f3::Image&)> makeTexture;
    std::function<GpuShape(const f3::CellScene& scene, size_t model, size_t shape)> makeShape;
    // Tanda que entra o se va: el combate lleva a sus personajes
    std::function<void(Batch& b, bool up)> onBatch;

    void want(uint32_t ref) { wanted_.insert(ref); }
    bool has(uint32_t ref) const;
    // Cada fotograma. lights: luces de la celda interior (nullptr fuera)
    void update(std::shared_ptr<const f3::EsmFile> esm, std::shared_ptr<const f3::GameData> data,
                const f3::CellScene* cell, float dt);
    void clear();  // se cambia de sitio: se suelta todo

    // Devuelven false si no la lleva
    bool moveRef(uint32_t ref, const float pos[3], const float rot[3]);
    // Como los de ExteriorView. settle: done, si ya choca donde está; false si no la lleva
    void looseNear(const float pos[3], float reach, std::vector<uint32_t>& out) const;
    bool settle(uint32_t ref, const float player[3], float room, bool& done);
    bool enableRef(uint32_t ref, bool on);
    const f3::CellScene* sceneOf(uint32_t ref);
    bool swapActor(uint32_t ref, f3::ActorModel& a);  // por otro ya montado (f3::buildClothed)
    bool setLook(uint32_t ref, int look, float since);  // lo que se rompe (world/destruction.h)
    const std::vector<f3::NifXform>* deltas(const f3::CellScene* scene, int placement) const;
    bool setSolid(uint32_t ref, bool on);      // que choque o no, sin dejar de pintarse
    // Su modelo y dónde está (LooseObjects). false: no la lleva o no se ve
    bool place(uint32_t ref, const f3::NifModel*& model, const float*& m);
    bool openRef(uint32_t ref, bool open, bool instant = false);
    bool doorMoving(uint32_t ref);
    float playGroup(uint32_t ref, int group, float since);  // duración, < 0 si no la lleva o no tiene esa animación
    void remove(uint32_t ref);                 // la escena de verdad se hace cargo

    // El jugador contra lo que hay aquí: empuja fuera de las paredes y lo sube a lo que pise
    void collide(float pos[3], float& velZ, bool& onGround) const;

    std::vector<std::unique_ptr<Batch>>& batches() { return batches_; }

private:
    f3::Placement* find(uint32_t ref, Batch** batch = nullptr, int* index = nullptr);
    void finish(std::unique_ptr<Batch> b);
    void freeBatch(Batch& b);
    std::vector<std::unique_ptr<Batch>> batches_;
    std::set<uint32_t> wanted_;
    std::set<uint32_t> noModel_;  // no tienen nada que pintar (marcadores, efectos): no se vuelven a pedir
    std::vector<uint32_t> building_;
    std::future<std::unique_ptr<Batch>> job_;
    bool stale_ = false;          // se cambió de sitio mientras se montaba: se tira
    float sweep_ = 0;
};
