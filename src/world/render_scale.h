// Resolución que se adapta sola: qué parte del ancho y del alto de la imagen se pinta, según lo que tarda la gráfica.
// Baja en cuanto va justa y sube despacio, solo si después va a seguir sobrando. Sin GL: lo comprueba f3info resolucion.
#pragma once
#include <algorithm>
#include <cmath>

namespace f3 {

// Lo que tiene la gráfica para cada fotograma, en ms. Con SpaceWarp se pinta uno de cada dos, y entonces las gafas ya dan el
// periodo doblado: doblarlo otra vez era creer que sobraba la mitad. Se parte del de la pantalla, el más corto que se ha visto
class FrameBudget {
public:
    float update(double periodMs, bool half) {
        if (periodMs > 1 && (!(screen_ > 0) || periodMs < screen_)) screen_ = periodMs;
        return float(half ? screen_ * 2 : screen_);
    }

private:
    double screen_ = 0;
};

class RenderScale {
public:
    static constexpr float kMin = 0.7f, kStep = 0.05f;
    static constexpr float kFull = 0.93f;   // parte del tiempo que hay a partir de la cual va justa. Por debajo, el sistema
                                            // aún le puede subir la velocidad a la gráfica, y es lo que se quiere
    static constexpr float kAim = 0.88f;    // a lo que se baja
    static constexpr float kRoom = 0.85f;   // lo que no se pasa al subir
    static constexpr double kEvery = 0.25;  // cada cuánto se mira
    static constexpr float kAbsurd = 4;     // tantas veces lo que hay no es una medida: pasa al cargar
    static constexpr double kSettle = 1.25; // tras un cambio, lo que tarda la medida en ser la de ahora
    static constexpr double kCalm = 2.0;    // lo que tiene que sobrar seguido para subir

    float value() const { return float(step_) * kStep; }
    bool due(double now) const { return now >= next_ || now < next_ - 10; }
    void reset() { step_ = kTop, tight_ = 0, calmSince_ = -1, next_ = 0; }

    // gpuMs: lo que ha tardado la gráfica; periodMs: lo que tiene. true: ha cambiado
    bool update(double now, float gpuMs, float periodMs) {
        next_ = now + kEvery;
        if (!(gpuMs > 0) || !(periodMs > 0)) return false;
        const float load = gpuMs / periodMs;
        if (load > kAbsurd) return false;
        const int was = step_;
        if (load > kFull) {
            calmSince_ = -1;
            if (++tight_ < 2) return false;  // un pico suelto no cuenta
            const int want = int(std::floor(value() * std::sqrt(kAim / load) / kStep + 1e-3f));
            step_ = std::clamp(std::clamp(want, step_ - kMost, step_ - 1), kBottom, kTop);
        } else {
            tight_ = 0;
            const float up = float(step_ + 1) / float(step_);
            if (step_ == kTop || load * up * up > kRoom) calmSince_ = -1;
            else if (calmSince_ < 0) calmSince_ = now;
            else if (now - calmSince_ >= kCalm) ++step_;
        }
        if (step_ == was) return false;
        tight_ = 0, calmSince_ = -1;
        next_ = now + kSettle;
        return true;
    }

    // El trozo de la imagen que se pinta, en el centro: ahí es donde la foveación deja más detalle
    struct Rect { int x, y, w, h; };
    static Rect rect(int width, int height, float scale) {
        if (scale >= 0.999f) return {0, 0, width, height};
        const int w = std::min(width, int(std::lround(float(width) * scale / 8)) * 8);
        const int h = std::min(height, int(std::lround(float(height) * scale / 8)) * 8);
        return {(width - w) / 2, (height - h) / 2, w, h};
    }

private:
    static constexpr int kTop = 20, kBottom = 14, kMost = 3;  // en pasos: 1, kMin y lo que baja de una vez
    int step_ = kTop, tight_ = 0;
    double next_ = 0, calmSince_ = -1;
};

}  // namespace f3
