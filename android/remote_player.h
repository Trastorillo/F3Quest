// El amigo en las gafas (cooperativo, fase 1): el enlace con las suyas (net/link.h), su cuerpo puesto en la postura que
// llega (world/friend_body.h) y el cartel que dice cómo va la conexión. Lo pinta main.cpp, con las piezas del cuerpo propio.
#pragma once
#include <functional>
#include <string>
#include <vector>

#include "net/link.h"
#include "vr_text.h"
#include "world/player_body.h"

class RemotePlayer {
public:
    void open(const std::string& version, uint32_t data, const std::string& address);
    void close();
    bool active() const { return on_; }

    // Cada fotograma, en el hilo de GL. mine: la postura propia (nullptr: aún no hay). place: dónde está el jugador, como
    // f3net::Pose::place. body: el cuerpo ya cargado, o nullptr
    void update(double now, float dt, const f3net::Pose* mine, uint32_t place, const f3::PlayerBody* body,
                const std::function<bool(float x, float y, float top, float bottom, float& z)>& ground);

    // Está a la vista: huesos en el mundo, dónde tiene los ojos y si lleva el arma en la mano
    bool shown() const { return shown_; }
    const std::vector<f3::NifXform>& bones() const { return bones_; }
    const float* eye() const { return pose_.eye; }
    bool armed() const { return pose_.armed && pose_.hand[1]; }
    // Una vez por encuentro: los dos están en el mismo punto y le toca a este apartarse
    bool takeApart();

    // Cartel, delante de la vista. eyeHead: proyección · vista del ojo · cabeza (en STAGE), en columnas
    void drawText(const float eyeHead[16]);

private:
    f3net::Link link_;
    bool on_ = false, shown_ = false, apart_ = false, met_ = false;
    std::string address_, failed_;
    f3net::Pose pose_;
    f3::BodyPoseState state_;
    std::vector<f3::NifXform> bones_;
    float clock_ = 0;
    double notedAt_ = 0, metAt_ = -100;
    std::string text_, drawn_;
    vrtext::Canvas canvas_;
    vrtext::Panel panel_;
};
