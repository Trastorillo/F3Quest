// Lo que cambia en el escenario del anfitrión mientras hay un invitado: una animación que lanza un guion (la caseta de la entrada
// de Megatón, un puente, una compuerta), algo que aparece, desaparece o se mueve, un coche que revienta, un sonido. Va como recado
// (Link::post), del anfitrión al invitado. Una versión que no lo conoce lo tira.
#pragma once
#include <cstdint>
#include <vector>

namespace f3net {

struct SceneNews {
    enum class What : uint8_t {
        kAnim = 1,     // value: el grupo (PlayGroup)
        kShow = 2,     // value: 1 se ve, 0 no
        kMove = 3,     // place: la celda; pos y rot
        kBreak = 4,    // pos[0]: la salud que le queda
        kSound = 5,    // value: el SOUN, en el sitio de ref
        kRuin = 6,     // Megatón destruido en el horizonte
        kWhale = 7,    // la ballena de origami (world/whale.h). value: las dos cifras y hacia qué lado cruza; pos y rot: el anfitrión
        kToast = 8     // el único que manda el invitado: value 1, le está haciendo efecto el alcohol; 0, ya no
    } what = What::kAnim;
    uint32_t ref = 0, value = 0, place = 0;
    float pos[3] = {0, 0, 0}, rot[3] = {0, 0, 0};
};
constexpr uint8_t kSceneTag = 0xF5;
std::vector<uint8_t> packScene(const SceneNews& n);
bool unpackScene(const std::vector<uint8_t>& bytes, SceneNews& out);

}  // namespace f3net
