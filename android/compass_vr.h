// La brújula del visor en las gafas: pinta los cuadros de world/compass.h fija delante de la vista, de una sola vez.
#pragma once
#include <GLES3/gl3.h>

#include <memory>
#include <vector>

#include "world/compass.h"
#include "world/text_depth.h"

struct CompassVr {
    float opacity = 1;                               // y color del visor: menú Ajustes
    const float* color = f3::CompassView::kMain;
    bool onHand = false;  // la salud, junto a la mano izquierda y no con la brújula
    bool off = false;  // fichero "sin_brujula" en Android/data/io.f3quest/files

    // Cada fotograma, en el hilo de GL. clear: no hay ningún menú delante. head: vista -> STAGE, en columnas.
    // me, yaw: dónde está y hacia dónde mira en el mundo del juego; look: lo mismo, como dirección unitaria
    void update(float dt, f3::GameWorld* world, f3::CharacterSystem* cs, f3::CombatWorld* combat, const f3::GameData* data,
                bool clear, const float head[16], const float me[3], float yaw, const float look[3]);
    // Lo que ocupa, para buscarle distancia, y la distancia que toca (nunca más lejos que la suya)
    bool shown() const { return count_ > 0; }
    f3::TextPanel panel() const;
    bool foeShown() const { return count_ > 0 && foe_; }  // la salud del enemigo, que va aparte
    f3::TextPanel foePanel() const;
    void setDistance(float metres);
    // La salud va junto a la mano izquierda (metros, en STAGE). elbow null: no se ve la mano, y ella tampoco
    void setHand(const float* elbow, const float wrist[3], const float eye[3], float dt);
    // viewProj: proyección · vista del ojo, en el espacio STAGE
    void draw(const float viewProj[16]) const;

private:
    bool init(const f3::GameData& data);
    f3::Compass compass_;
    std::unique_ptr<f3::CompassView> view_;
    std::vector<f3::CompassQuad> quads_;
    std::vector<float> verts_;
    float model_[16] = {}, head_[16] = {};
    bool tried_ = false, foe_ = false;
    f3::HandHealth health_;
    float handModel_[16] = {};
    bool handOn_ = false;
    GLsizei handCount_ = 0;
    GLuint program_ = 0, vao_[2] = {0, 0}, vbo_[2] = {0, 0}, tex_ = 0;  // [1]: la salud
    GLint uMvp_ = -1, uTex_ = -1;
    GLsizei count_ = 0;
};
