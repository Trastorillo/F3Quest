// Lo que aparece de golpe (world/fx_burst.h) en las gafas: sube sus modelos y sus texturas poco a poco, pinta las marcas
// de las paredes y añade las luces breves a las de cada objeto. main.cpp pone cómo se sube una textura y una forma.
#pragma once
#include <GLES3/gl3.h>

#include <chrono>
#include <future>
#include <map>
#include <string>
#include <vector>

#include "data/bsa.h"
#include "data/dds.h"
#include "data/game_files.h"
#include "gpu_shape.h"
#include "world/fx_burst.h"

class BurstGl {
public:
    static constexpr int kTexturesPerFrame = 2;
    using MakeTexture = GLuint (*)(const f3::Image&);
    using MakeShape = GpuShape (*)(const f3::NifShape&, int index, bool animated, int texture, const std::vector<std::string>& textures);

    std::vector<std::vector<GpuShape>> models;  // como los de cualquier escena (drawScene)
    std::vector<GLuint> textures;

    void connect(f3::BurstFx& bursts, const f3::GameData& data, MakeTexture tex, MakeShape shape) {
        bursts_ = &bursts, data_ = &data, makeTexture_ = tex, makeShape_ = shape;
        bursts.background = bursts.wantImages = true;
        bursts.upload = [this](int model) { return upload(model); };
    }
    ~BurstGl() { if (job_.valid()) job_.wait(); }

    // Las marcas de este fotograma. La textura de una nueva se lee en otro hilo: la marca sale en cuanto llega
    void updateMarks(f3::BurstMarks& marks, const f3::FxView& v, const f3::CellScene* light) {
        if (!tried_) tried_ = true, ready_ = quads_.init();  // si falla, se sigue sin marcas
        if (job_.valid() && job_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) markTextures_[reading_] = makeTexture_(job_.get());
        marks.build(v.eye, v.fwd, light, frame_, [this](const std::string& path) { return markTexture(path); });
        quads_.upload(frame_);
    }
    // Antes que lo demás que se transparenta: pegadas a la pared, un poco por delante en profundidad
    void drawMarks(const float vp[16], const float eye[3], const fxgl::Particles::Look& look) {
        if (!ready_) return;
        glEnable(GL_POLYGON_OFFSET_FILL);
        glPolygonOffset(-1.0f, -4.0f);
        quads_.draw(vp, eye, look);
        glDisable(GL_POLYGON_OFFSET_FILL);
    }

    const f3::BurstFx* bursts() const { return bursts_; }

private:
    bool upload(int model) {
        for (int n = 0; textures.size() < bursts_->scene.textures.size();) {
            if (n++ == kTexturesPerFrame) return false;
            f3::Image& im = bursts_->images[textures.size()];
            textures.push_back(makeTexture_(im));
            im = {};
        }
        if (size_t(model) >= models.size()) models.resize(size_t(model) + 1);
        const auto& shapes = bursts_->scene.models[size_t(model)].shapes;
        for (size_t i = 0; i < shapes.size(); ++i)
            if (!shapes[i].indices.empty())
                models[size_t(model)].push_back(makeShape_(shapes[i], int(i), false, bursts_->scene.shapeTexture[size_t(model)][i],
                                                           bursts_->scene.textures));
        return true;
    }
    GLuint markTexture(const std::string& path) {
        const auto it = markTextures_.find(path);
        if (it != markTextures_.end()) return it->second;
        if (job_.valid()) return 0;
        reading_ = path;
        job_ = std::async(std::launch::async, [data = data_, path] {
            std::string key = f3::BsaArchive::normalize(path);
            if (key.rfind("textures\\", 0) != 0) key = "textures\\" + key;
            f3::Image im;
            std::vector<uint8_t> bytes;
            if (data->read(key, bytes)) f3::decodeDds(bytes.data(), bytes.size(), im, 256);
            return im;
        });
        return 0;
    }

    f3::BurstFx* bursts_ = nullptr;
    const f3::GameData* data_ = nullptr;
    MakeTexture makeTexture_ = nullptr;
    MakeShape makeShape_ = nullptr;
    fxgl::Particles quads_;
    bool ready_ = false, tried_ = false;
    f3::FxFrame frame_;
    std::map<std::string, GLuint> markTextures_;
    std::future<f3::Image> job_;
    std::string reading_;
};

// Añade las luces breves que llegan a algo (center, radius) detrás de las suyas; si ya tiene las ocho, en el sitio de las
// últimas, que son las más flojas. linear: el programa las quiere en lineal.
// Devuelve cuántas quedan
inline int addFlashes(const std::vector<f3::PointLight>& flashes, const float center[3], float radius, int n, float* pos, float* color, float* reach,
                      bool linear = false) {
    int from = n;
    for (const f3::PointLight& L : flashes) {
        const float d[3] = {L.pos[0] - center[0], L.pos[1] - center[1], L.pos[2] - center[2]}, r = L.radius + radius;
        if (d[0] * d[0] + d[1] * d[1] + d[2] * d[2] > r * r) continue;
        const int at = n < f3::kMaxLightsPerObject ? n++ : --from;
        if (at < 0) break;
        std::memcpy(&pos[at * 3], L.pos, 12);
        std::memcpy(&color[at * 3], linear ? L.color : L.colorG, 12);
        reach[at] = L.radius;
    }
    return n;
}
