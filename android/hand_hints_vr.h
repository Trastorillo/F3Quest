// Las pistas de los gestos en las gafas: un cartelito junto a cada mano (world/hand_hints.h), en el espacio STAGE.
#pragma once
#include <memory>

#include "vr_text.h"
#include "world/hand_hints.h"

class HandHintsVr {
public:
    f3::HandHints logic;
    // Cada fotograma, en el hilo de GL. elbow y wrist: los antebrazos que se pintan, 0 izquierda y 1 derecha. false: nada que guardar
    bool update(const f3::HandHintsInput& in, const f3::GameData* data, const float elbow[2][3], const float wrist[2][3], const float eye[3],
                const float rgb[3], float opacity);
    // viewProj: proyección · vista del ojo
    void draw(const float viewProj[16]) const;

private:
    struct Side {
        vrtext::Panel panel;
        f3::HandHintPlace place;
        f3::HandHint drawn = f3::HandHint::kCount;
        float rgb[3] = {0, 0, 0}, model[16] = {};
        bool on = false;
    } side_[2];
    std::unique_ptr<f3::HandHintLabel> label_;
    vrtext::Canvas canvas_;
    bool tried_ = false, ready_ = false;
};
