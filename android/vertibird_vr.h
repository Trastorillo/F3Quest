// El Vertibird en las gafas: lo carga en otro hilo, lo sube poco a poco y lo pinta. Cómo vuela, en world/vertibird.h; los mandos
// y subirse a él, en main.cpp.
#pragma once
#include <cstring>
#include <functional>
#include <future>
#include <memory>
#include <vector>

#include "data/dds.h"
#include "gpu_shape.h"
#include "log.h"
#include "world/vertibird.h"

struct VertibirdView {
    f3::Vertibird craft;
    uint32_t world = 0;                   // en qué mundo está
    float ask = 0;                        // s hasta volver a buscarle sitio
    bool refused = false;                 // ya se ha dicho que aquí no cabe
    // El piloto: dónde tenía la cabeza en la sala al sentarse, y cuánto gira la sala respecto al aparato
    bool anchored = false;
    float anchor[3] = {0, 0, 0}, turned = 0;
    int seat = 0;                         // en cuál va el jugador (kVertibirdSeats): 0, pilota; 1, de invitado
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
                    if (data->read(l->model.scene.textures[i], buf)) f3::decodeSceneTexture(l->model.scene.textures[i], buf, l->images[i], 1024);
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
    bool cabin() const { return model_ && model_->model.cabin(); }
    // Una vez por fotograma. eye: entre los dos ojos
    void pose(const float eye[3], const f3::CellScene& outside) {
        if (!ready() || !craft.here) return;
        f3::poseVertibird(model_->model, craft, eye);
        for (size_t i = 0; i < model_->model.scene.placements.size(); ++i) shown_[i] = !model_->model.scene.placements[i].hidden;
        // Dentro no da el sol: la luz que entra por las ventanas y la de los paneles
        for (int k = 0; k < 3; ++k) {
            shade_.ambientG[k] = std::min(1.0f, 0.16f + 0.75f * outside.ambientG[k] + 0.18f * outside.directionalG[k]);
            shade_.directionalG[k] = 0, shade_.directionalDir[k] = outside.directionalDir[k], shade_.fogColor[k] = outside.fogColor[k];
        }
        shade_.fogNear = 1e6f, shade_.fogFar = 2e6f, shade_.fogPower = 1;
    }
    template <class Draw> void draw(const f3::CellScene& outside, const Draw& drawIt) {
        if (!ready() || !craft.here) return;
        using M = f3::VertibirdModel;
        auto& ps = model_->model.scene.placements;
        const auto inner = [&](size_t i) { return int(i) == model_->model.part[M::kCabin] || int(i) == model_->model.part[M::kSeats]; };
        for (int turn = 0; turn < 2; ++turn) {
            bool any = false;
            for (size_t i = 0; i < ps.size(); ++i) ps[i].hidden = !shown_[i] || inner(i) != (turn == 0), any = any || !ps[i].hidden;
            if (any) drawIt(model_->model.scene, turn == 0 ? shade_ : outside, models_, textures_);
        }
    }

private:
    struct Loaded {
        f3::VertibirdModel model;
        std::vector<f3::Image> images;
    };
    std::future<std::unique_ptr<Loaded>> job_;
    std::unique_ptr<Loaded> model_;
    bool failed_ = false;
    bool shown_[f3::VertibirdModel::kParts] = {};
    std::vector<std::vector<GpuShape>> models_;
    std::vector<GLuint> textures_;
    f3::CellScene shade_;
};
