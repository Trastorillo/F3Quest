// Cómo es el personaje del otro jugador, para pintarlo con su cara, su ropa y su arma y no con las propias. Se manda como recado
// (Link::post) al encontrarse y cada vez que cambia algo. Una versión que no lo conoce lo tira.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace f3net {

struct Look {
    std::string name;
    uint32_t race = 0, hair = 0, eyes = 0;
    bool female = false, hasHairColor = false, hasFace = false;
    float hairColor[3] = {1, 1, 1};
    std::vector<uint32_t> headParts;
    std::vector<float> face;       // kFaceNumbers, si hasFace: la forma, la forma desigual y la textura
    std::vector<uint32_t> outfit;  // ARMO puestos, en orden
    uint32_t weapon = 0;           // WEAP elegido, lo lleve en la mano o no
};
constexpr uint8_t kLookTag = 0xF6;
constexpr size_t kFaceNumbers = 130, kMaxParts = 12, kMaxOutfit = 24;
std::vector<uint8_t> packLook(const Look& l);
bool unpackLook(const std::vector<uint8_t>& bytes, Look& out);

}  // namespace f3net
