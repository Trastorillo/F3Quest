// El otro jugador del cooperativo: de la postura que llega de sus gafas (net/protocol.h) al cuerpo que se pinta aquí. Es el
// mismo montaje que el cuerpo propio (player_body), más la cabeza, que en el propio no se ve.
#pragma once
#include <functional>
#include <vector>

#include "net/protocol.h"
#include "world/player_body.h"
#include "world/vertibird.h"

namespace f3 {

// headRot: ejes de las gafas en el mundo, en filas, como BodyPoseInput::handRot
f3net::Pose friendPoseOf(const BodyPoseInput& in, const float headRot[9], uint32_t place, bool onGround);
// ground y dt los pone quien lo pinta
BodyPoseInput bodyInputOf(const f3net::Pose& p);

// Después de posePlayerBody: lleva la cabeza (y parte del cuello) a donde mira el otro
void poseFriendHead(const PlayerBody& b, const BodyPoseState& st, const f3net::Pose& p, std::vector<NifXform>& world);

// Con el otro sentado en un Vertibird (p.ride, el de sus gafas): lo pasa al asiento seat de este, el de aquí
void seatFriend(f3net::Pose& p, const Vertibird& here, int seat);
// La postura propia, sentado en from, como si fuera en to: el mensaje solo conoce el sitio del piloto y el de al lado
void moveSeat(f3net::Pose& p, const Vertibird& craft, int from, int to);

// Los dos empiezan en el mismo punto de la celda y uno se aparta: hacia donde más sitio haya, como mucho a 90 unidades, con
// la misma cuenta de andar (move: CollisionWorld::move). false: no cabe en ningún lado
bool stepAside(const std::function<bool(float pos[3], float dx, float dy, float& velZ, float dt)>& move, const float from[3], float to[3]);

}  // namespace f3
