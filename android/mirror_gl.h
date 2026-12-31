// Modo Quality: los cubos con los que el juego hace brillar metales y cristales, y sus máscaras (qué parte refleja). Son pocos
// y pequeños y los comparten muchos modelos: se leen en otro hilo la primera vez que algo los pide, y hasta que llegan no hay
// reflejo. La cuenta, en relief_gl.h.
#pragma once
#include <GLES3/gl3.h>

#include <chrono>
#include <future>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "data/game_files.h"
#include "texture_gl.h"
#include "world/relief.h"

namespace fxgl {

constexpr GLint kMirrorUnit = 7, kMirrorMaskUnit = 8, kDetailUnit = 9;  // el terreno llega a la 6

struct MirrorMap { GLuint id = 0; bool ready = false; };  // id 0 y ready: no se pudo leer

// Lo que refleja una forma. Los punteros valen hasta Mirrors::reset
struct ShapeMirror {
    const MirrorMap *cube = nullptr, *mask = nullptr;
    float scale = 0, steel = 0;
    bool satin = false;
    bool on() const { return cube && cube->id && (!mask || mask->ready); }
};

class Mirrors {
public:
    static Mirrors& get() { static Mirrors m; return m; }
    void reset() { if (job_.valid()) job_.wait(), job_ = {}; maps_.clear(), queue_.clear(), detail_ = 0; }  // contexto nuevo: lo de antes ya no está
    ShapeMirror want(const f3::NifShape& s) {
        ShapeMirror m;
        if (!relief || s.unlit || s.mirror.empty()) return m;
        m.cube = map(s.mirror, true), m.scale = s.mirrorScale, m.steel = s.steel, m.satin = s.satin;
        if (!s.mirrorMask.empty()) m.mask = map(s.mirrorMask, false);
        return m;
    }
    // El grano de lo que se mira de cerca (world/relief.h). Deja puesta la unidad 0
    void bindDetail() {
        glActiveTexture(GL_TEXTURE0 + kDetailUnit);
        if (!detail_) detail_ = uploadTexture(f3::detailImage());
        glBindTexture(GL_TEXTURE_2D, detail_);
        glActiveTexture(GL_TEXTURE0);
    }
    // Una vez por fotograma: sube uno, si ha llegado, y pide el siguiente
    void pump(const std::shared_ptr<f3::GameData>& data) {
        if (job_.valid()) {
            if (job_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
            const std::vector<f3::Image> im = job_.get();
            MirrorMap& m = *maps_[queue_.back().path];
            m.id = im.size() == 6 ? cube(im) : im.size() == 1 ? uploadTexture(im[0]) : 0;
            m.ready = true, queue_.pop_back();
        }
        if (queue_.empty() || !data) return;
        job_ = std::async(std::launch::async, [data, w = queue_.back()] {
            std::vector<uint8_t> b;
            std::vector<f3::Image> im(w.cube ? 6 : 1);
            bool ok = data->read(w.path, b);
            if (ok && w.cube) ok = f3::decodeCube(b.data(), b.size(), im.data());
            else if (ok) ok = (f3::reliefBlocks && f3::ddsBlocks(b.data(), b.size(), im[0], 256)) || f3::decodeDds(b.data(), b.size(), im[0], 256), im[0].linear = true;
            return ok ? im : std::vector<f3::Image>();
        });
    }

private:
    struct Wanted { std::string path; bool cube; };
    const MirrorMap* map(const std::string& path, bool cube) {
        std::unique_ptr<MirrorMap>& m = maps_[path];
        if (!m) m = std::make_unique<MirrorMap>(), queue_.insert(queue_.begin() + (job_.valid() && !queue_.empty() ? ptrdiff_t(queue_.size()) - 1 : ptrdiff_t(queue_.size())), {path, cube});
        return m.get();
    }
    static GLuint cube(const std::vector<f3::Image>& f) {
        GLuint t = 0;
        glGenTextures(1, &t);
        glActiveTexture(GL_TEXTURE0 + kMirrorUnit);
        glBindTexture(GL_TEXTURE_CUBE_MAP, t);
        for (size_t i = 0; i < 6; ++i)
            glTexImage2D(GLenum(GL_TEXTURE_CUBE_MAP_POSITIVE_X + i), 0, GL_RGBA8, f[i].width, f[i].height, 0, GL_RGBA, GL_UNSIGNED_BYTE, f[i].rgba.data());
        glGenerateMipmap(GL_TEXTURE_CUBE_MAP);
        glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
        glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glActiveTexture(GL_TEXTURE0);
        return t;
    }
    std::map<std::string, std::unique_ptr<MirrorMap>> maps_;
    GLuint detail_ = 0;
    std::vector<Wanted> queue_;  // el último es el que se está leyendo
    std::future<std::vector<f3::Image>> job_;
};

// Los uniformes del reflejo, en el programa que sea
class MirrorUniforms {
public:
    void find(GLuint program) {
        scale_ = glGetUniformLocation(program, "uMirrorScale"), masked_ = glGetUniformLocation(program, "uMirrorMasked");
        detail_ = glGetUniformLocation(program, "uDetail"), hasDetail_ = glGetUniformLocation(program, "uHasDetail"), steel_ = glGetUniformLocation(program, "uSteel"), satin_ = glGetUniformLocation(program, "uSatin");
        cube_ = glGetUniformLocation(program, "uMirror"), mask_ = glGetUniformLocation(program, "uMirrorMask");
        forget();
    }
    // Con el programa puesto, antes de pintar: un cubo no puede quedarse en la unidad de una textura normal
    void begin() {
        if (cube_ >= 0) glUniform1i(cube_, kMirrorUnit), glUniform1i(mask_, kMirrorMaskUnit);
        if (detail_ >= 0) glUniform1i(detail_, kDetailUnit), Mirrors::get().bindDetail();
        forget();
    }
    void forget() { sent_ = sentSteel_ = -1, sentMasked_ = -1, sentDetail_ = sentSatin_ = -1, boundCube_ = boundMask_ = 0; }
    // Por cada forma con relieve. fine: con el grano de cerca. Deja puesta la unidad 0
    void set(const ShapeMirror& m, bool fine) {
        if (hasDetail_ >= 0 && int(fine) != sentDetail_) glUniform1i(hasDetail_, sentDetail_ = int(fine));
        if (steel_ >= 0 && m.steel != sentSteel_) glUniform1f(steel_, sentSteel_ = m.steel);
        if (satin_ >= 0 && int(m.satin) != sentSatin_) glUniform1f(satin_, float(sentSatin_ = int(m.satin)));
        if (scale_ < 0) return;
        const float scale = m.on() ? m.scale : 0;
        if (scale != sent_) glUniform1f(scale_, sent_ = scale);
        if (scale <= 0) return;
        const GLuint mask = m.mask ? m.mask->id : 0;
        if (const int masked = mask ? 1 : 0; masked != sentMasked_) glUniform1i(masked_, sentMasked_ = masked);
        if (m.cube->id != boundCube_) glActiveTexture(GL_TEXTURE0 + kMirrorUnit), glBindTexture(GL_TEXTURE_CUBE_MAP, boundCube_ = m.cube->id);
        if (mask && mask != boundMask_) glActiveTexture(GL_TEXTURE0 + kMirrorMaskUnit), glBindTexture(GL_TEXTURE_2D, boundMask_ = mask);
        glActiveTexture(GL_TEXTURE0);
    }

private:
    GLint scale_ = -1, masked_ = -1, cube_ = -1, mask_ = -1, detail_ = -1, hasDetail_ = -1, steel_ = -1, satin_ = -1;
    float sent_ = -1, sentSteel_ = -1;
    int sentMasked_ = -1, sentDetail_ = -1, sentSatin_ = -1;
    GLuint boundCube_ = 0, boundMask_ = 0;
};

}  // namespace fxgl
