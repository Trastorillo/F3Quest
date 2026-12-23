// Pantalla del menú de inicio: pasa las ilustraciones por el lector de microfichas del juego (src/world/menu_slides.h),
// con sus sonidos, y funde un lienzo del menú con el siguiente. Las órdenes de GPU van en title_gl.h.
#pragma once
#include <functional>
#include <future>
#include <memory>
#include <string>
#include <vector>

#include "title_gl.h"

namespace f3 {
class GameData;
}

class TitleScreen {
public:
    static constexpr double kSlideSeconds = 10;  // entre ilustración e ilustración: nuestro, no está en los datos
    // Empieza a leer, en otro hilo, el lector y la primera ilustración. Sin slides no hay fondo (en plena partida)
    void open(std::shared_ptr<const f3::GameData> data, std::vector<std::string> slides);
    void close();
    bool loaded() const { return loaded_; }            // ya se sabe si hay fondo animado
    bool hasSlides() const { return slides_ != nullptr; }
    float menuFade() const { return menuFade_; }       // el de loading_menu.xml, para los rótulos de las compañías
    // Entra la primera ilustración (al acabar los rótulos)
    void startSlides() { wanted_ = true; }
    // Lienzo nuevo del menú (RGBA, color ya multiplicado por el alfa), fundido con el que había en fade segundos
    void show(const std::vector<uint8_t>& px, float fade, double now);
    bool shown() const { return to_ != 0; }
    // Cada fotograma, fuera del dibujo de los ojos. sound: EditorID de las marcas de sonido del lector
    void frame(double now, const std::function<void(const std::string&)>& sound);
    void draw(const float mvp[16]) const { gl_.draw(mvp); }
    const TitleGl& gl() const { return gl_; }

private:
    struct Loaded {
        std::shared_ptr<f3::MenuSlides> slides;
        std::vector<f3::Image> images;
        f3::Image first;
        float menuFade = 0.75f;
    };
    void poll();
    void loadNext();
    std::shared_ptr<const f3::GameData> data_;
    std::vector<std::string> files_;
    size_t file_ = 0;
    std::future<Loaded> loading_;
    std::future<f3::Image> nextLoading_;
    std::shared_ptr<f3::MenuSlides> slides_;
    bool loaded_ = false, wanted_ = false, running_ = false, dirty_ = false;
    float menuFade_ = 0.75f;
    f3::MenuSlides::Move move_ = f3::MenuSlides::kEnter;
    double moveStart_ = 0;
    float heard_ = -1;                   // hasta qué segundo de la secuencia se han soltado los sonidos
    std::vector<unsigned> fixed_;        // texturas del lector
    unsigned current_ = 0, incoming_ = 0;  // la ilustración puesta y la que entra (o espera)
    bool incomingReady_ = false;
    unsigned from_ = 0, to_ = 0;         // lienzos del menú
    double fadeStart_ = 0;
    float fade_ = 0;
    std::vector<f3::MenuSlides::Layer> layers_;
    TitleGl gl_;
};
