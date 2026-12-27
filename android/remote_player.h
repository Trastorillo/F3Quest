// El amigo en las gafas (cooperativo, sala de prueba): el enlace con las suyas (net/link.h), su cuerpo puesto en la postura que
// llega (world/friend_body.h) y el cartel que dice cómo va la conexión. Lo pinta main.cpp, con las piezas del cuerpo propio.
#pragma once
#include <functional>
#include <string>
#include <vector>

#include "net/follow.h"
#include "world/menu_place.h"
#include "net/link.h"
#include "vr_text.h"
#include "world/player_body.h"

using GroundAt = std::function<bool(float x, float y, float top, float bottom, float& z)>;

// Su cuerpo en la postura que llega: vale para la sala de prueba y para la partida
class FriendBody {
public:
    // p: nullptr si no está a la vista. body: el cuerpo ya cargado, o nullptr
    void update(float dt, const f3net::Pose* p, const f3::PlayerBody* body, const GroundAt& ground);
    bool shown() const { return shown_; }
    // Huesos en el mundo, dónde tiene los ojos y si lleva el arma en la mano
    const std::vector<f3::NifXform>& bones() const { return bones_; }
    const float* eye() const { return pose_.eye; }
    bool armed() const { return pose_.armed && pose_.hand[1]; }

private:
    bool shown_ = false;
    f3net::Pose pose_;
    f3::BodyPoseState state_;
    std::vector<f3::NifXform> bones_;
    float clock_ = 0;
};

class RemotePlayer {
public:
    void open(f3net::Role role, const std::string& version, uint32_t data, const std::string& address);
    void close();
    bool active() const { return on_; }
    bool guest() const { return on_ && link_.role() == f3net::Role::kGuest; }  // va a donde esté el anfitrión

    // Cada fotograma, en el hilo de GL. mine: la postura propia (nullptr: aún no hay). place: dónde está el jugador, como
    // f3net::Pose::place; loading: se está cargando un sitio
    void update(double now, const f3net::Pose* mine, uint32_t place, bool loading);

    // Su postura, si está a la vista
    const f3net::Pose* seen() const { return seen_ ? &heard_ : nullptr; }
    // Lo que le toca hacer al invitado en este fotograma, y el anfitrión al que va
    f3net::Follow::Do follow() const { return do_; }
    const f3net::Pose& host() const { return heard_; }
    // El invitado ha querido cruzar una puerta: se le dice que eso es cosa del anfitrión
    void doorRefused();

    // Cartel, delante de la vista. eyeHead: proyección · vista del ojo · cabeza (en STAGE), en columnas
    void drawText(const float eyeHead[16]);
    void setMenus(const f3::MenuLook& look) { look_ = look; }  // el tamaño y la distancia del menú Ajustes

private:
    f3net::Link link_;
    bool on_ = false, seen_ = false, met_ = false;
    f3net::Follow follow_;
    f3::MenuLook look_;
    f3net::Follow::Do do_ = f3net::Follow::Do::kNothing;
    f3net::Pose heard_;
    std::string address_, failed_;
    double notedAt_ = 0, metAt_ = -100, now_ = 0, doorAt_ = -100;
    std::string text_, drawn_;
    vrtext::Canvas canvas_;
    vrtext::Panel panel_;
};
