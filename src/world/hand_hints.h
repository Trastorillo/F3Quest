// Ayuda para jugar sin mandos: la lista de gestos (el apartado Hands de los ajustes la enseña entera) y las pistas que salen
// junto a cada mano, con su dibujo, cuando hacen falta. Cada una deja de salir en cuanto se ha hecho su gesto un par de veces.
// Sin GL: en las gafas lo pinta android/hand_hints_vr.cpp y en el PC, f3info gestos.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "world/free_hands.h"
#include "world/menu_tiles.h"

namespace f3 {

enum class HandHint { kWalk, kTurn, kUse, kGrab, kDraw, kFire, kHolster, kReload, kVats, kPunch, kCrouch, kStand, kPip, kLight, kPause, kPick, kBack, kFly, kHold, kJump, kCount };
struct HandHintInfo {
    const char* name;   // en los ajustes y en la pista
    const char* brief;  // en los ajustes: cabe en el sitio de los valores
    const char* hint;   // junto a la mano
    const char* about;  // entero, debajo de la lista de los ajustes
    int hand;           // 0 izquierda, 1 derecha
};
const HandHintInfo& handHint(HandHint h);

struct HandHintsInput {
    float dt = 0;
    bool on = false;       // jugando con las manos y sin nada que lo tape
    bool menu = false, pip = false, armed = false, crouched = false, combat = false;
    bool weapon = false;   // lleva un arma equipada, en la mano o guardada
    bool longGun = false, support = false;  // el arma que lleva es de dos manos; y la sujeta con las dos
    bool canFly = false;   // con el modo de volar puesto
    bool dry = false;      // el cargador vacío y con qué llenarlo
    bool valid[2] = {false, false};
    HandGesturesOutput out;
};

class HandHints {
public:
    static constexpr float kShown = 9, kRest = 25, kFade = 4;  // segundos a la vista y hasta la siguiente; lo que tarda, por segundo
    static constexpr int kTimes = 2, kSeen = 3;                // veces que hay que hacerlo, o verla entera, para que no salga más
    int known = 0;  // un bit por gesto aprendido: se guarda con los ajustes
    // true: known ha cambiado
    bool update(const HandHintsInput& in);
    HandHint hint(int hand) const { return side_[hand].at; }
    float alpha(int hand) const { return side_[hand].alpha; }
    bool knows(HandHint h) const { return known >> int(h) & 1; }

private:
    struct Side { HandHint at = HandHint::kCount; float alpha = 0, time = 0, wait = 1.5f; bool out = false; } side_[2];
    HandHint want(int hand, const HandHintsInput& in) const;
    void did(HandHint h, float amount = 1);
    bool urgent(HandHint h) const;
    float done_[int(HandHint::kCount)] = {}, rest_[int(HandHint::kCount)] = {}, calm_ = 0, low_ = 0;
    int seen_[int(HandHint::kCount)] = {};
    HandGesturesOutput was_;
    bool wasPip_ = false, wasLow_ = false;
};

// El dibujo de la mano: tapa (0 a 1) de cada punto de un cuadrado de size x size
std::vector<float> handIcon(HandHint h, int size);

// La pista: el dibujo, el nombre y el gesto, con la letra y el color del visor
class HandHintLabel {
public:
    static constexpr int kW = 448, kH = 96;
    static constexpr float kWide = 0.183f;  // metros
    explicit HandHintLabel(const GameData& data);
    bool ready() { return doc_.lineHeight(kFont) > 0; }
    void render(HandHint h, const float rgb[3], std::vector<uint8_t>& out);  // RGBA, fila 0 arriba

private:
    static constexpr int kFont = 7;
    MenuDoc doc_;
};

// Dónde va: encima de la mano y de cara a los ojos, siempre derecha. Metros, y arriba
class HandHintPlace {
public:
    // lift: lo que sube desde la mano (negativo, por debajo). out: cuadro de 1 x 1 centrado -> ese espacio, en columnas.
    // false: con la mano pegada a la cara no se pinta
    bool place(const float elbow[3], const float wrist[3], const float eye[3], float lift, float dt, float out[16]);
    void reset() { on_ = false; }

private:
    bool on_ = false;
    float at_[3] = {0, 0, 0};
};

}  // namespace f3
