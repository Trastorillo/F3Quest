// Fondo del menú de inicio: el lector de microfichas del juego (Interface\Loading\LoadingAnim01.NIF de la copia del
// jugador). Las ilustraciones se multiplican sobre una placa iluminada y entran y salen con las secuencias del propio
// NIF, con sus tiras, sus barridos de luz y sus marcas de sonido. Aquí solo se lee y se coloca; lo pinta
// android/title_screen_gl.h en las gafas y paint() en el PC, con las mismas capas.
#pragma once
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "data/nif.h"

namespace f3 {
class GameData;

class MenuSlides {
public:
    // «Left»: entra la primera; «Forward»: sale una y entra la siguiente; «Backward»: vuelve a la otra tira
    enum Move { kEnter, kNext, kBack, kMoves };
    enum Blend : uint8_t { kOver, kMultiply, kAdd };
    static constexpr int kCurrent = -1, kIncoming = -2;  // en Layer::texture: la ilustración puesta y la que entra
    struct Layer {
        int texture = 0;           // índice en textures(), o una de las dos ilustraciones
        Blend blend = kOver;
        std::vector<float> verts;  // triángulos: x, y (píxeles del menú), u, v
    };
    bool load(const GameData& data, std::string* error = nullptr);
    bool ready() const { return !model_.shapes.empty(); }
    const std::vector<std::string>& textures() const { return textures_; }
    float length(Move m) const { return anim_[m].duration; }
    // Marcas de sonido de la secuencia: segundo y EditorID del SOUN
    const std::vector<std::pair<float, std::string>>& sounds(Move m) const { return sounds_[m]; }
    // Las capas en ese instante, de atrás adelante y recortadas a la pantalla de w x h
    void at(Move m, float t, float w, float h, std::vector<Layer>& out) const;

private:
    NifModel model_;
    std::vector<int> shapeTex_;  // por forma
    std::vector<Blend> shapeBlend_;
    std::vector<std::string> textures_;
    KfAnim anim_[kMoves];
    std::vector<std::pair<float, std::string>> sounds_[kMoves];
    float plateZ_ = 1, plateH_ = 1;
};

// La rueda de las cargas (Interface\Circular Loading\loading01.nif): su dibujo y la aguja, que da vueltas
class MenuWheel {
public:
    bool load(const GameData& data, std::string* error = nullptr);
    bool ready() const { return !model_.shapes.empty(); }
    const std::vector<std::string>& textures() const { return textures_; }
    // x, y: el origen del modelo en la pantalla; scale: píxeles del menú por unidad. texture: índice en textures()
    void at(float t, float x, float y, float scale, std::vector<MenuSlides::Layer>& out) const;

private:
    NifModel model_;
    std::vector<int> shapeTex_;
    std::vector<MenuSlides::Blend> shapeBlend_;
    std::vector<std::string> textures_;
    KfAnim idle_;
};

struct Image;
// Las capas en un lienzo RGBA opaco, con las mezclas de la GPU en 8 bits. images: una por textura. clear: desde negro
void paintSlides(const std::vector<MenuSlides::Layer>& layers, const std::vector<Image>& images, const Image* current,
                 const Image* incoming, int w, int h, std::vector<uint8_t>& out, bool clear = true);

}  // namespace f3
