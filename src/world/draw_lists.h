#pragma once
#include <cstddef>
#include <vector>

namespace f3 {

// Se reutiliza entre escenas. Solo se clasifican los modelos que han pasado el descarte de visibilidad.
// El pelo se dibuja dos veces, en el mismo orden y con la misma lista.
struct DrawLists {
    enum { Opaque = 1, Hair = 2, Blend = 4, Cut = 8, Ready = 16 };
    std::vector<std::size_t> opaque, hair, blend, cut;
    std::vector<unsigned char> masks;

    void begin(std::size_t models) {
        opaque.clear();
        hair.clear();
        blend.clear();
        cut.clear();
        masks.assign(models, 0);
    }

    template<class Shapes>
    void add(std::size_t index, std::size_t model, const Shapes& shapes) {
        auto& mask = masks[model];
        if (!mask) {
            mask = Ready;
            for (const auto& g : shapes) {
                mask |= g.hair ? Hair : g.cut ? Cut : g.blend ? Blend : Opaque;
                if (mask == (Ready | Opaque | Hair | Blend | Cut)) break;
            }
        }
        if (mask & Opaque) opaque.push_back(index);
        if (mask & Hair) hair.push_back(index);
        if (mask & Blend) blend.push_back(index);
        if (mask & Cut) cut.push_back(index);
    }
};

}  // namespace f3
