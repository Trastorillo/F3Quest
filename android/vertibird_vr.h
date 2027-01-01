// El Vertibird en las gafas: lo carga en otro hilo, lo sube poco a poco y lo pinta. Cómo vuela, en world/vertibird.h; los mandos
// y subirse a él, en main.cpp.
#pragma once
#include <algorithm>
#include <cstring>
#include <functional>
#include <future>
#include <memory>
#include <vector>

#include "data/dds.h"
#include "gpu_shape.h"
#include "log.h"
#include "world/cabin_radio.h"
#include "world/vertibird.h"

struct VertibirdView {
    f3::Vertibird craft;
    uint32_t world = 0;                   // en qué mundo está
    int which = 0;                        // cuál es, de los de la partida (f3::VertibirdFleet)
    std::vector<f3::ParkedVertibird> others;  // los demás que se ven desde aquí, parados
    float ask = 0;                        // s hasta volver a buscarle sitio
    uint32_t loads = 0;                   // la partida que se está jugando (GameWorld::loads)
    bool refused = false;                 // ya se ha dicho que aquí no cabe
    // El piloto: dónde tenía la cabeza en la sala al sentarse, y cuánto gira la sala respecto al aparato
    bool anchored = false;
    float anchor[3] = {0, 0, 0}, turned = 0;
    int seat = 0;                         // en cuál va el jugador (kVertibirdSeats): 0, pilota
    bool pressed = false, xPressed = false;  // el botón del menú de a bordo ya estaba apretado
    bool getOut = false, locker = false;  // lo elegido en ese menú: se hace al cerrarse
    bool useFree = false;                 // el botón se ha soltado desde que se posó: ya vale para bajar
    int voice = 0;                        // el ruido de las palas
    float voiceGain = 0;

    bool ready() const { return model_ && textures_.size() == model_->model.scene.textures.size(); }

    void load(std::shared_ptr<const f3::GameData> data) {
        if (model_ || failed_) return;
        if (!job_.valid()) {
            job_ = std::async(std::launch::async, [data]() {
                auto l = std::make_unique<Loaded>();
                std::string err;
                if (!f3::buildVertibird(*data, l->model, &err)) {
                    F3LOG(ANDROID_LOG_ERROR, "vertibird: %s", err.c_str());
                    return std::unique_ptr<Loaded>();
                }
                std::vector<uint8_t> buf;
                l->images.resize(l->model.scene.textures.size());
                for (size_t i = 0; i < l->images.size(); ++i)
                    if (l->model.scene.textures[i] == f3::kRadioTexture) {  // lo que se ve en ella lo pone paint
                        f3::Image& im = l->images[i];
                        im.width = f3::CabinRadio::kWide, im.height = f3::CabinRadio::kHigh;
                        im.rgba.assign(size_t(im.width) * size_t(im.height) * 4, 255);
                        for (size_t k = 0; k < im.rgba.size(); ++k) if (k % 4 != 3) im.rgba[k] = 8;
                    } else if (data->read(l->model.scene.textures[i], buf)) f3::decodeSceneTexture(l->model.scene.textures[i], buf, l->images[i], 1024);
                return l;
            });
            return;
        }
        if (job_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
        model_ = job_.get();
        failed_ = !model_;
    }
    // Una textura por fotograma, y con la última, las mallas
    void upload(const std::function<GLuint(const f3::Image&)>& texture, const std::function<GpuShape(const f3::CellScene&, size_t, size_t)>& shape) {
        if (!model_ || ready()) return;
        const f3::CellScene& sc = model_->model.scene;
        if (models_.empty()) {
            for (size_t m = 0; m < sc.models.size(); ++m) {
                models_.emplace_back();
                for (size_t s = 0; s < sc.models[m].shapes.size(); ++s) models_.back().push_back(shape(sc, m, s));
            }
            return;
        }
        textures_.push_back(texture(model_->images[textures_.size()]));
        if (ready()) {
            model_->images.clear();
            F3LOG(ANDROID_LOG_INFO, "vertibird: %zu piezas, %zu texturas, cabina %d", sc.placements.size(), textures_.size(), model_->model.cabin());
        }
    }
    // La pantalla de la radio. Solo cuando cambia
    void paint(const vrtext::Canvas& c) {
        const auto& all = model_->model.scene.textures;
        const size_t i = size_t(std::find(all.begin(), all.end(), f3::kRadioTexture) - all.begin());
        if (i >= textures_.size() || !textures_[i]) return;
        glBindTexture(GL_TEXTURE_2D, textures_[i]);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, c.w, c.h, GL_RGBA, GL_UNSIGNED_BYTE, c.px.data());
        glGenerateMipmap(GL_TEXTURE_2D);
        glBindTexture(GL_TEXTURE_2D, 0);
    }
    // Dónde está la cabina, y entre qué dos esquinas cabe, en sus propias medidas
    const float* room(float lo[3], float hi[3]) const {
        f3::vertibirdRoom(model_->model, lo, hi);
        return model_->model.scene.placements[size_t(model_->model.part[f3::VertibirdModel::kCabin])].m;
    }
    bool cabin() const { return model_ && model_->model.cabin(); }
    // Una vez por fotograma. eye: entre los dos ojos
    void pose(const float eye[3], const f3::CellScene& outside) {
        if (!ready() || (!craft.here && others.empty())) return;
        std::memcpy(eye_, eye, sizeof eye_);
        place(craft);
        // Dentro el sol da flojo: es sobre todo la luz que entra por el cristal. Las lámparas las pone el modelo (kGlows)
        for (int k = 0; k < 3; ++k) {
            shade_.ambientG[k] = std::min(1.0f, 0.12f + 0.7f * outside.ambientG[k] + 0.1f * outside.directionalG[k]);
            shade_.directionalG[k] = 0.3f * outside.directionalG[k], shade_.directionalDir[k] = outside.directionalDir[k], shade_.fogColor[k] = outside.fogColor[k];
        }
        shade_.fogNear = 1e6f, shade_.fogFar = 2e6f, shade_.fogPower = 1;
    }
    // Con los ojos dentro: el casco no se pinta, y de lo de fuera solo se ve lo que dejan las ventanas
    bool inside() const { return ready() && craft.here && cabin() && shown_[model_->model.part[f3::VertibirdModel::kCabin]] && !shown_[model_->model.part[f3::VertibirdModel::kHull]]; }
    const f3::CellScene& scene() const { return model_->model.scene; }
    f3::Occluders& walls() { return model_->model.walls; }
    // first, second: la cabina con lo de dentro, y lo demás. Desde dentro la cabina va antes que el mundo, que así no se
    // sombrea donde no se ve
    // light: la de fuera, según el sol que le dé a cada uno (lightOn)
    template <class Light, class Draw> void draw(const Light& light, bool first, bool second, const Draw& drawIt) {
        if (!ready()) return;
        if (second && !others.empty()) {
            for (const f3::ParkedVertibird& p : others) {
                f3::Vertibird still;
                still.park(p);
                place(still);
                part(light(still), false, true, drawIt);
            }
            place(craft);
        }
        if (craft.here) part(light(craft), first, second, drawIt);
    }

private:
    void place(const f3::Vertibird& c) {
        f3::poseVertibird(model_->model, c, eye_);
        for (size_t i = 0; i < model_->model.scene.placements.size(); ++i) shown_[i] = !model_->model.scene.placements[i].hidden;
    }
    template <class Draw> void part(const f3::CellScene& outside, bool first, bool second, const Draw& drawIt) {
        using M = f3::VertibirdModel;
        auto& ps = model_->model.scene.placements;
        const auto inner = [&](size_t i) { return int(i) == model_->model.part[M::kCabin] || int(i) == model_->model.part[M::kSeats] || int(i) == model_->model.part[M::kThings] || int(i) == model_->model.part[M::kScreen]; };
        for (int turn = first ? 0 : 1; turn < (second ? 2 : 1); ++turn) {
            bool any = false;
            for (size_t i = 0; i < ps.size(); ++i) ps[i].hidden = !shown_[i] || inner(i) != (turn == 0), any = any || !ps[i].hidden;
            if (any) drawIt(model_->model.scene, turn == 0 ? shade_ : outside, models_, textures_);
        }
        for (size_t i = 0; i < ps.size(); ++i) ps[i].hidden = !shown_[i];
    }

    struct Loaded {
        f3::VertibirdModel model;
        std::vector<f3::Image> images;
    };
    std::future<std::unique_ptr<Loaded>> job_;
    std::unique_ptr<Loaded> model_;
    bool failed_ = false;
    float eye_[3] = {0, 0, 0};
    bool shown_[f3::VertibirdModel::kParts] = {};
    std::vector<std::vector<GpuShape>> models_;
    std::vector<GLuint> textures_;
    f3::CellScene shade_;
};
