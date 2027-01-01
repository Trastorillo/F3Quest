// Resolución que se adapta sola: qué parte del ancho y del alto de la imagen se pinta, según lo que tarda la gráfica.
// Baja en cuanto va justa y sube despacio, solo si después va a seguir sobrando. Sin GL: lo comprueba f3info resolucion.
#pragma once
#include <algorithm>
#include <cmath>

namespace f3 {

// Lo que tiene la gráfica para cada fotograma, en ms. Con SpaceWarp se pinta uno de cada dos, y entonces las gafas ya dan el
// periodo doblado: doblarlo otra vez era creer que sobraba la mitad. Al poner y quitar SpaceWarp tarda en cambiar, así que se mira
// el número y no el modo: ninguna pantalla va a menos de 50 Hz. Y siempre el de ahora: al abrir el juego las gafas van un momento a
// 90 Hz, y quedarse con ese era creer que faltaba tiempo y bajar la resolución sin motivo
inline float frameBudget(double periodMs, bool half) {
    const double screen = periodMs > 20 ? periodMs / 2 : periodMs;
    return float(half ? screen * 2 : screen);
}

// El calor pone un tope a la resolución: con menos que pintar, las gafas bajan el reloj y se enfrían. Un tamaño menos cada vez que
// pasa del límite y no está bajando, hasta el menor; y cuando se ha enfriado, un tamaño más
class HeatGuard {
public:
    // Partes de lo que aguantan antes de frenarse solas (1). En unas 680 lecturas jugando, lo más alto ha sido 0,53
    static constexpr float kHot = 0.65f, kCool = 0.58f;
    static constexpr float kDown = 0.1f, kLeast = 0.8f;
    static constexpr double kWait = 60;  // segundos entre un cambio y otro: el calor va despacio

    float most() const { return most_; }
    // Con cada lectura. used: NAN si no se sabe; warning: el aviso del sistema (0 o menos, ninguno). true: ha cambiado el tope
    bool update(double now, float used, int warning) {
        const bool known = std::isfinite(used) && used >= 0;
        if (!known && warning <= 0 && most_ >= 1) return false;
        const bool falling = known && last_ >= 0 && used < last_ - 0.004f;
        if (known) last_ = used;
        if (now >= changed_ && now - changed_ < kWait) return false;
        float want = most_;
        if (warning > 0 || (known && used >= kHot)) want = falling && most_ < 1 ? most_ : std::max(kLeast, most_ - kDown);
        else if (known ? used <= kCool : true) want = std::min(1.0f, most_ + kDown);
        if (std::fabs(want - most_) < 0.01f) return false;
        most_ = want, changed_ = now;
        return true;
    }

private:
    float most_ = 1, last_ = -1;
    double changed_ = -1e9;
};

class RenderScale {
public:
    static constexpr float kMin = 0.7f, kStep = 0.05f;
    // Con SpaceWarp, entera. Al 70 % se veía doble, y más hacia las esquinas (la brújula): es lo que saldría si las gafas aplican
    // el movimiento a la imagen completa y no al trozo pintado. No está documentado
    static constexpr float kMinWarp = 1.0f;
    // Con una imagen de cada tamaño, pintada entera, no hay trozo: se puede bajar. Pocos tamaños, que cada uno gasta memoria
    static constexpr float kWhole[] = {0.9f, 0.8f}, kMinWhole = 0.8f;
    static constexpr int kWholeSteps = 2;
    static constexpr float kFull = 0.93f;   // parte del tiempo que hay a partir de la cual va justa. Por debajo, el sistema
                                            // aún le puede subir la velocidad a la gráfica, y es lo que se quiere
    static constexpr float kAim = 0.88f;    // a lo que se baja
    static constexpr float kRoom = 0.85f;   // lo que no se pasa al subir
    static constexpr double kEvery = 0.25;  // cada cuánto se mira
    static constexpr float kAbsurd = 4;     // tantas veces lo que hay no es una medida: pasa al cargar
    static constexpr double kSettle = 1.25; // tras un cambio, lo que tarda la medida en ser la de ahora
    static constexpr double kCalm = 2.0;    // lo que tiene que sobrar seguido para subir
    static constexpr double kRegret = 20, kCalmMost = 60;  // si al subir hay que volver a bajar en ese rato, la próxima se espera más
    // Esa espera es para lo que va y viene alrededor de lo que cabe. Si aun pintando más quedaría por debajo de kPlenty, sobra de
    // verdad: se sube tras kPlentyCalm, y cada vez que haya que volver a bajar en ese rato, tras el doble
    static constexpr float kPlenty = 0.6f;
    static constexpr double kPlentyCalm = 4, kPlentyMost = 32;
    // Hasta dónde le llega el reloj a la gráfica en las Quest 3, en MHz, con el nivel alto y con el moderado (display_rate.h)
    static constexpr float kClockHigh = 640, kClockLow = 545;

    float value() const { return float(step_) * kStep; }
    bool due(double now) const { return now >= next_ || now < next_ - 10; }
    // Hasta dónde puede bajar desde ahora, y de cuántos en cuántos pasos se mueve. Si estaba más abajo o entre dos, sube ya
    void setLeast(float least, int stride = 1) {
        least_ = int(std::lround(least / kStep)), stride_ = stride;
        step_ = std::max(step_, least_);
        step_ = std::min(kTop, kTop - (kTop - step_) / stride_ * stride_);
    }
    // De ahí no pasa aunque sobre tiempo (HeatGuard). Si estaba más arriba, baja ya
    void setMost(float most) {
        most_ = std::clamp(int(std::lround(most / kStep)), kBottom, kTop);
        if (step_ > most_) step_ = std::max(least_, kTop - (kTop - most_ + stride_ - 1) / stride_ * stride_), calmSince_ = -1;
    }
    // La última medida: qué parte de su tiempo gasta la gráfica. 0 si no se sabe
    float load() const { return load_; }
    void reset() { load_ = 0, step_ = std::min(kTop, most_), tight_ = 0, calmSince_ = -1, next_ = 0, eased_ = 0, arrive(); }
    // En otro sitio, lo que costaba el anterior no dice nada. Sin esto, la espera de una ciudad se arrastraba más de un minuto a un
    // interior casi vacío
    void arrive() { rose_ = -1e9, calm_ = kCalm, plenty_ = kPlentyCalm; }

    // gpuMs: lo que ha tardado la gráfica; periodMs: lo que tiene. true: ha cambiado
    // mhz y most: a qué reloj va y hasta cuál puede subir (0, no se sabe). Las gafas se lo bajan cuando le sobra tiempo, así que
    // los ms solos parecen siempre los de una gráfica ocupada: para subir se cuenta lo que tardaría con el reloj arriba
    bool update(double now, float gpuMs, float periodMs, float mhz = 0, float most = 0) {
        next_ = now + kEvery;
        if (!(gpuMs > 0) || !(periodMs > 0)) return false;
        const float load = gpuMs / periodMs;
        if (load > kAbsurd) return false;
        load_ = load;
        float easy = load;
        if (mhz > 0 && most > 0) {  // las dos medidas no son del mismo instante: la media de un segundo
            easy *= std::min(1.0f, mhz / most);
            easy = eased_ = eased_ > 0 ? eased_ + 0.3f * (easy - eased_) : easy;
        }
        const int was = step_;
        if (load > kFull) {
            calmSince_ = -1;
            if (++tight_ < 2) return false;  // un pico suelto no cuenta
            const int want = int(std::floor(value() * std::sqrt(kAim / load) / kStep + 1e-3f));
            const int fits = kTop - (kTop - want + stride_ - 1) / stride_ * stride_;  // el tamaño que hay, por debajo
            const bool regret = now - rose_ < kRegret;
            calm_ = regret ? std::min(calm_ * 4, kCalmMost) : kCalm, plenty_ = regret ? std::min(plenty_ * 2, kPlentyMost) : kPlentyCalm;
            step_ = std::clamp(std::clamp(fits, step_ - std::max(kMost, 2 * stride_), step_ - stride_), least_, kTop);
        } else {
            tight_ = 0;
            const float up = float(step_ + stride_) / float(step_);
            if (step_ + stride_ > most_ || easy * up * up > kRoom) calmSince_ = -1;
            else if (calmSince_ < 0) calmSince_ = now;
            else if (now - calmSince_ >= (easy * up * up < kPlenty ? std::min(calm_, plenty_) : calm_)) step_ += stride_, rose_ = now;
        }
        if (step_ == was) return false;
        tight_ = 0, calmSince_ = -1, eased_ = 0;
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
    int most_ = kTop, step_ = kTop, tight_ = 0, least_ = kBottom, stride_ = 1;
    double next_ = 0, calmSince_ = -1, rose_ = -1e9, calm_ = kCalm, plenty_ = kPlentyCalm;
    float load_ = 0, eased_ = 0;
};

}  // namespace f3
