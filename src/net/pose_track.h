// Movimiento suave del otro jugador: las posturas llegan a saltos (30 por segundo, con retrasos y alguna perdida), así que
// se pinta con un poco de retraso y mezclando las dos de alrededor de ese momento.
#pragma once
#include <algorithm>
#include <deque>

#include "net/protocol.h"

namespace f3net {

class PoseTrack {
public:
    static constexpr double kDelay = 0.1;    // s de retraso con que se pinta
    static constexpr double kAhead = 0.1;    // s que se le deja seguir por inercia si no llega nada
    static constexpr double kLost = 2;       // s sin noticias: se queda quieto y se avisa
    static constexpr double kGone = 5;       // s sin noticias: deja de verse
    static constexpr double kFingers = 0.4;  // s que valen los últimos dedos: después, los tres números de la postura
    static constexpr double kRide = 1;       // s sin decir nada del Vertibird, con posturas que sí llegan: ya no lo hay
    // En un hueco largo, volando se avanza más que eso y no es un salto
    static float jump(double gap) { return std::max(kJump, float(gap) * 2000); }
    static constexpr float kJump = 200;      // unidades de una postura a la siguiente que son un salto y no un paso

    void clear();
    // now: reloj propio (s). false si es vieja o repetida
    bool add(uint32_t seq, const Pose& p, double now);
    // Los dedos, que llegan aparte y más despacio (packHands). time: el reloj del otro, como Pose::time
    void addFingers(uint32_t time, const Fingers f[2]);
    // El Vertibird, que también llega aparte (packRide)
    void addRide(uint32_t time, const Ride& r);
    void addRadio(const Radio& r) { if (r.newer(radio_)) radio_ = r; }
    // Dónde está ahora. false: nunca ha llegado nada, o hace más de kGone
    bool at(double now, Pose& out) const;
    double silence(double now) const { return any_ ? now - last_ : 1e9; }
    // Desde clear(): recibidas y perdidas (huecos en la numeración que no se han llenado después)
    uint32_t received() const { return received_; }
    uint32_t missed() const { return any_ ? uint32_t(int32_t(newest_ - first_)) + 1 - received_ : 0; }

private:
    struct Sample { uint32_t seq; double t; Pose p; };  // t: segundos del reloj del otro
    std::deque<Sample> samples_;
    struct Touch { double t; Fingers f[2]; };
    std::deque<Touch> fingers_;
    Radio radio_;
    struct Trip { double t; Ride r; };
    std::deque<Trip> rides_;
    void rideAt(double t, Pose& out) const;
    bool poseAt(double t, Pose& out) const;
    void fingersAt(double t, Pose& out) const;
    bool any_ = false;
    uint32_t first_ = 0, newest_ = 0, received_ = 0, base_ = 0;
    double offset_ = 0, last_ = 0;   // offset_: reloj propio menos el del otro, con el menor retraso visto
};

// Mezcla de dos posturas (0: a, 1: b)
Pose blend(const Pose& a, const Pose& b, float k, double gap = 0);  // gap: s entre las dos

}  // namespace f3net
