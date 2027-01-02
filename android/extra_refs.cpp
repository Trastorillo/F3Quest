#include "log.h"
#include "extra_refs.h"

#include "world/actor.h"
#include "world/halo.h"
#include "world/new_year_decor.h"
#include "world/relief.h"


#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>

#define ELOGI(...) F3LOG(ANDROID_LOG_INFO, __VA_ARGS__)

f3::Placement* ExtraRefs::find(uint32_t ref, Batch** batch, int* index) {
    for (auto& b : batches_)
        for (size_t i = 0; i < b->scene.placements.size(); ++i)
            if (b->scene.placements[i].refId == ref) {
                if (batch) *batch = b.get();
                if (index) *index = int(i);
                return &b->scene.placements[i];
            }
    return nullptr;
}

bool ExtraRefs::has(uint32_t ref) const { return const_cast<ExtraRefs*>(this)->find(ref) != nullptr; }

void ExtraRefs::update(std::shared_ptr<const f3::EsmFile> esm, std::shared_ptr<const f3::GameData> data,
                       const f3::CellScene* cell, float dt) {
    for (auto& b : batches_) b->anim.update(b->scene, dt, &b->collision);
    if (job_.valid() && job_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        std::unique_ptr<Batch> b = job_.get();
        if (!stale_) finish(std::move(b));
        stale_ = false;
        building_.clear();
    }
    // De vez en cuando: lo que la partida ya no tiene aquí se esconde, y las tandas vacías se sueltan
    sweep_ += dt;
    if (sweep_ > 2 && describe) {
        sweep_ = 0;
        for (size_t i = 0; i < batches_.size();) {
            bool any = false;
            for (f3::Placement& p : batches_[i]->scene.placements) {
                f3::RefPlace now;
                if (!p.hidden && !describe(p.refId, now)) enableRef(p.refId, false);
                any |= !p.hidden;
            }
            if (any) { ++i; continue; }
            freeBatch(*batches_[i]);
            batches_.erase(batches_.begin() + long(i));
        }
    }
    if (job_.valid() || wanted_.empty() || !esm || !data || !describe) return;
    std::vector<f3::RefPlace> places;
    for (auto it = wanted_.begin(); it != wanted_.end() && places.size() < 16;) {
        f3::RefPlace p;
        // Ya montado de una visita anterior y escondido al irse: vuelve a enseñarse donde está ahora. Se daba por puesto y
        // los que van y vienen (los comerciantes del mercado de Rivet City) no aparecían aunque la partida los tuviera ahí
        if (const f3::Placement* old = find(*it)) {
            if (old->hidden && describe(*it, p) && !(inScene && inScene(*it))) {
                enableRef(*it, true);
                moveRef(*it, p.pos, p.rot);
            }
            it = wanted_.erase(it);
            continue;
        }
        if (noModel_.count(*it) || !describe(*it, p) || (inScene && inScene(*it))) {
            it = wanted_.erase(it);
            continue;
        }
        if (siteReady && !siteReady(p)) { ++it; continue; }
        places.push_back(p);
        building_.push_back(p.ref);
        it = wanted_.erase(it);
    }
    if (places.empty()) return;
    std::vector<f3::PointLight> lights;
    if (cell) lights = cell->lights;
    job_ = std::async(std::launch::async, [esm, data, places, lights]() {
        auto b = std::make_unique<Batch>();
        b->scene.lights = lights;
        f3::addPlaced(*esm, *data, places, b->scene);
        std::vector<uint8_t> buf;
        b->images.resize(b->scene.textures.size());
        for (size_t i = 0; i < b->scene.textures.size(); ++i)
            if (data->read(b->scene.textures[i], buf)) f3::decodeSceneTexture(b->scene.textures[i], buf, b->images[i], 1024);
        b->collision.build(b->scene);
        if (f3::nifRelief && places.front().ghost) f3::sceneHalos(*data, b->scene), f3::festiveHalos(b->scene);  // las bombillas de los adornos de Año Nuevo
        return b;
    });
}

void ExtraRefs::finish(std::unique_ptr<Batch> b) {
    for (uint32_t ref : building_) {
        bool there = false;
        for (const f3::Placement& p : b->scene.placements) there |= p.refId == ref;
        if (!there) noModel_.insert(ref);
    }
    if (b->scene.placements.empty()) return;
    for (const f3::Image& im : b->images) b->textures.push_back(makeTexture(im));
    b->images.clear();
    for (size_t mi = 0; mi < b->scene.models.size(); ++mi) {
        std::vector<GpuShape> shapes;
        for (size_t si = 0; si < b->scene.models[mi].shapes.size(); ++si) shapes.push_back(makeShape(b->scene, mi, si));
        b->models.push_back(std::move(shapes));
    }
    batches_.push_back(std::move(b));
    Batch& now = *batches_.back();
    // Mientras se montaba puede haber andado o desaparecido
    for (f3::Placement& p : now.scene.placements) {
        f3::RefPlace at;
        bool on = describe(p.refId, at) && !(inScene && inScene(p.refId));
        if (on) moveRef(p.refId, at.pos, at.rot);
        else enableRef(p.refId, false);
    }
    now.collision.setActors(now.scene);
    if (onBatch) onBatch(now, true);
    ELOGI("sueltas: %zu referencias más en la escena (%zu modelos, %zu texturas)", now.scene.placements.size(),
          now.models.size(), now.textures.size());
}

void ExtraRefs::freeBatch(Batch& b) {
    if (onBatch) onBatch(b, false);
    for (auto& shapes : b.models)
        for (GpuShape& g : shapes) {
            glDeleteVertexArrays(1, &g.vao);
            glDeleteBuffers(1, &g.vbo);
            glDeleteBuffers(1, &g.ibo);
        }
    for (GLuint t : b.textures)
        if (t) glDeleteTextures(1, &t);
}

void ExtraRefs::clear() {
    for (auto& b : batches_) freeBatch(*b);
    batches_.clear();
    wanted_.clear();
    stale_ = job_.valid();
}

bool ExtraRefs::moveRef(uint32_t ref, const float pos[3], const float rot[3]) {
    Batch* b = nullptr;
    f3::Placement* p = find(ref, &b);
    if (!p) return false;
    float to[3] = {pos[0], pos[1], pos[2]};
    if (p->actor && !p->anchored && ground) to[2] = f3::actorFloor(pos, inFurniture && inFurniture(ref), 60, 400, ground);
    if (p->actor && !p->anchored && waterLine) to[2] = waterLine(ref, to);
    f3::movePlacement(*p, to, rot);
    f3::relight(b->scene, *p);
    if (p->actor) b->collision.setActors(b->scene);
    return true;
}

const f3::CellScene* ExtraRefs::sceneOf(uint32_t ref) {
    Batch* b = nullptr;
    return find(ref, &b) ? &b->scene : nullptr;
}

bool ExtraRefs::swapActor(uint32_t ref, f3::ActorModel& a) {
    Batch* b = nullptr;
    int pi = 0;
    if (!find(ref, &b, &pi) || !b->scene.placements[size_t(pi)].actor) return false;
    f3::CellScene& sc = b->scene;
    const size_t had = sc.textures.size();
    const int mi = f3::addActorModel(sc, a);
    for (size_t i = had; i < sc.textures.size(); ++i) b->textures.push_back(makeTexture(a.images[sc.textures[i]]));
    std::vector<GpuShape> shapes;
    for (size_t si = 0; si < sc.models[size_t(mi)].shapes.size(); ++si) shapes.push_back(makeShape(sc, size_t(mi), si));
    b->models.push_back(std::move(shapes));
    sc.placements[size_t(pi)].model = mi;
    if (size_t(pi) < b->palettes.size()) b->palettes[size_t(pi)].clear();
    return true;
}

bool ExtraRefs::setSolid(uint32_t ref, bool on) {
    Batch* b = nullptr;
    int i = 0;
    if (!find(ref, &b, &i)) return false;
    b->collision.setEnabled(i, on);
    return true;
}

void ExtraRefs::looseNear(const float pos[3], float reach, std::vector<uint32_t>& out) const {
    std::vector<int> at;
    for (const auto& b : batches_) {
        b->collision.looseNear(pos, reach, at);
        for (int i : at) out.push_back(b->scene.placements[size_t(i)].refId);
    }
}

bool ExtraRefs::settle(uint32_t ref, const float player[3], float room, bool& done) {
    Batch* b = nullptr;
    int i = 0;
    if (!find(ref, &b, &i)) return false;
    done = b->collision.settle(b->scene, i, player, room);
    return true;
}

bool ExtraRefs::place(uint32_t ref, const f3::NifModel*& model, const float*& m) {
    Batch* b = nullptr;
    const f3::Placement* p = find(ref, &b);
    if (!p || p->hidden || p->actor) return false;
    model = &b->scene.models[size_t(p->model)];
    m = p->m;
    return true;
}

bool ExtraRefs::enableRef(uint32_t ref, bool on) {
    Batch* b = nullptr;
    int i = 0;
    f3::Placement* p = find(ref, &b, &i);
    if (!p) return false;
    f3::showObject(b->scene, b->collision, i, on);
    return true;
}

bool ExtraRefs::setLook(uint32_t ref, int look, float since) {
    Batch* b = nullptr;
    int i = 0;
    if (!find(ref, &b, &i)) return false;
    f3::setObjectLook(b->scene, b->collision, b->anim, i, look, since);
    return true;
}

const std::vector<f3::NifXform>* ExtraRefs::deltas(const f3::CellScene* scene, int placement) const {
    for (const auto& b : batches_)
        if (&b->scene == scene) return b->anim.shapeDeltas(placement);
    return nullptr;
}

bool ExtraRefs::openRef(uint32_t ref, bool open, bool instant) {
    Batch* b = nullptr;
    int i = 0;
    if (!find(ref, &b, &i)) return false;
    b->anim.setOpen(b->scene, b->collision, i, open, instant);
    return true;
}

bool ExtraRefs::doorMoving(uint32_t ref) {
    Batch* b = nullptr;
    int i = 0;
    return find(ref, &b, &i) && b->anim.swinging(i);
}

float ExtraRefs::playGroup(uint32_t ref, int group, float since) {
    Batch* b = nullptr;
    int i = 0;
    return find(ref, &b, &i) ? b->anim.playGroup(b->scene, i, group, since, &b->collision) : -1.0f;
}

void ExtraRefs::remove(uint32_t ref) {
    wanted_.erase(ref);
    enableRef(ref, false);  // la tanda se suelta cuando no le quede nada a la vista
}

void ExtraRefs::collide(float pos[3], float& velZ, bool& onGround) const {
    for (const auto& b : batches_) {
        b->collision.pushOut(pos);
        b->collision.pushOutActors(pos);
        float z;
        if (velZ <= 0 && b->collision.groundHeight(pos[0], pos[1], pos[2] + f3::CollisionWorld::kStepHeight, pos[2] - 4, z) &&
            z >= pos[2] - 4) {
            pos[2] = z;
            velZ = 0;
            onGround = true;
        }
    }
}
