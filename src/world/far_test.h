// Prueba de PORT DEV: cuánto se ahorraría pintando lo lejano una sola vez para los dos ojos. Da vueltas a tres maneras de pintarlo
// y compara lo que tarda la gráfica en cada una. Mientras dura, la resolución y la distancia a la que se ve todo no cambian.
#pragma once
#include <algorithm>
#include <cstdlib>
#include <string>

namespace f3 {

class FarTest {
public:
    enum Look { kBoth, kFlat, kLeft };  // como siempre; igual en los dos ojos (cómo se vería); solo en el izquierdo (cuánto cuesta)
    static constexpr int kLooks = 3, kRounds = 6;
    static constexpr double kTurn = 3, kSettle = 1;  // segundos de cada una, y los primeros que no cuentan: el contador va con retraso

    void start() { *this = FarTest(), on_ = true; }
    bool on() const { return on_; }
    bool done() const { return done_; }
    // dt: lo que se ha jugado; con un menú delante, 0
    void advance(double dt) {
        if (!on_) return;
        at_ += std::clamp(dt, 0.0, 0.25);
        if (at_ >= kTurn * kLooks * kRounds) on_ = false, done_ = n_[0] && n_[1] && n_[2];
    }
    // Cada vuelta empieza por una distinta, para que no cuente que se vaya volando a un sitio más cargado
    Look look() const {
        if (!on_) return kBoth;
        const int turn = int(at_ / kTurn), round = turn / kLooks;
        return Look((turn + round) % kLooks);
    }
    void sample(float gpuMs) {
        if (!on_ || gpuMs <= 0 || at_ - int(at_ / kTurn) * kTurn < kSettle) return;
        sum_[look()] += gpuMs, ++n_[look()];
    }
    double mean(Look l) const { return n_[l] ? sum_[l] / n_[l] : 0; }
    int samples(Look l) const { return n_[l]; }
    double saves() const { return (mean(kBoth) + mean(kFlat)) / 2 - mean(kLeft); }  // las dos primeras cuestan lo mismo
    std::string label() const {
        if (on_) return std::to_string(int(kTurn * kLooks * kRounds - at_ + 0.99)) + " S";
        if (!done_) return "START";
        const int tenths = int(saves() * 10 + (saves() < 0 ? -0.5 : 0.5));
        return std::string(tenths < 0 ? "-" : "") + std::to_string(std::abs(tenths) / 10) + "." + std::to_string(std::abs(tenths) % 10) + " MS";
    }

private:
    bool on_ = false, done_ = false;
    double at_ = 0, sum_[kLooks] = {};
    int n_[kLooks] = {};
};

}  // namespace f3
