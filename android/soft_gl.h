// Modo Quality, en las gafas: las sombras suaves del suelo (world/ground_shadow.h) y los resplandores (world/halo.h). Los dos
// salen como cuadrados y se pintan con el programa de las partículas.
#pragma once
#include <chrono>

#include "fx_gl.h"
#include "texture_gl.h"
#include "world/ground_shadow.h"
#include "world/halo.h"

class SoftGl {
public:
    f3::GroundShadows shadows;
    f3::Halos halos;

    // Cada fotograma: begin, add por escena y finish
    void begin(const f3::FxView& v, const f3::SkyState* sky) {
        from_ = std::chrono::steady_clock::now();
        if (!tried_) {  // si falla, se sigue sin ellos
            tried_ = true;
            ready_ = shadowQuads_.init() && haloQuads_.init();
            if (ready_) shadowTexture_ = fxgl::uploadTexture(f3::GroundShadows::atlas()), haloTexture_ = fxgl::uploadTexture(f3::Halos::texture());
        }
        shadows.begin(v, sky ? sky->sunDir : nullptr, sky ? f3::shadowSun(*sky) : 0);
        halos.begin(v);
    }
    void add(const f3::CellScene& scene, const f3::SceneFx& fx, float gain) { shadows.add(scene), halos.add(scene, fx, gain); }
    void finish(const f3::GroundShadows::Ground& ground, const f3::Halos::Ray& ray) {
        shadows.build(shadowFrame_, shadowTexture_, ground);
        halos.build(haloFrame_, haloTexture_, ray);
        if (ready_) shadowQuads_.upload(shadowFrame_), haloQuads_.upload(haloFrame_);
        const float ms = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - from_).count();
        sum_ += ms, top_ = std::max(top_, ms), ++count_;
    }
    // Pegadas al suelo, un poco por delante en profundidad. Antes que todo lo que se transparenta
    void drawShadows(const float vp[16], const float eye[3], const fxgl::Particles::Look& look) {
        if (!ready_) return;
        glEnable(GL_POLYGON_OFFSET_FILL);
        glPolygonOffset(-1.0f, -4.0f);
        shadowQuads_.draw(vp, eye, look);
        glDisable(GL_POLYGON_OFFSET_FILL);
    }
    void drawHalos(const float vp[16], const float eye[3], const fxgl::Particles::Look& look) {
        if (ready_) haloQuads_.draw(vp, eye, look);
    }
    void forget(const f3::CellScene& s) { shadows.forget(s), halos.forget(s); }  // antes de soltarla
    void clear() { shadows.clear(), halos.clear(); }
    // Lo que cuesta, para el registro; empieza a contar de nuevo
    float mean() const { return count_ ? sum_ / float(count_) : 0; }
    float top() const { return top_; }
    void restart() { sum_ = top_ = 0, count_ = 0; }

private:
    fxgl::Particles shadowQuads_, haloQuads_;
    f3::FxFrame shadowFrame_, haloFrame_;
    GLuint shadowTexture_ = 0, haloTexture_ = 0;
    bool ready_ = false, tried_ = false;
    std::chrono::steady_clock::time_point from_;
    float sum_ = 0, top_ = 0;
    int count_ = 0;
};
