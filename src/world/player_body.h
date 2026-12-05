// Cuerpo del jugador en VR: el personaje Player del juego (con el mono del Refugio 101 y el Pip-Boy), sin cabeza,
// colocado bajo los ojos y con los brazos llevados a los mandos (IK de dos huesos). Todo sale de los datos del
// usuario; aquí solo está el montaje y la pose.
#pragma once
#include <string>
#include <vector>

#include "data/esm.h"
#include "data/nif.h"
#include "world/cell.h"

namespace f3 {

class GameData;

struct PlayerBody {
    NifModel model;                    // formas con piel (skin.node apunta a rig.skeleton)
    ActorRig rig;
    float scale = 1;                   // altura de la raza
    std::vector<std::string> textures; // rutas normalizadas ("textures\...")
    std::vector<int> shapeTexture;     // por forma: índice en textures o -1
    std::vector<bool> visible;         // por forma: false en la cabeza, los ojos y el pelo (se verían por dentro)
    // Huesos (índices en rig.skeleton->nodes) de cada brazo: 0 izquierdo, 1 derecho
    int upper[2] = {-1, -1}, fore[2] = {-1, -1}, hand[2] = {-1, -1};
    int head = -1;
    int fingers[2][4][3];  // falanges de los dedos (índice a meñique; Finger1, Finger11, Finger12...), -1 si falta
    // Calibración de cada mano: espacio del mando (agarre) -> espacio del hueso de la mano, y el centro de la palma
    // en el espacio del hueso (va al origen del agarre)
    float gripToHand[2][9];
    float palm[2][3];
    bool valid() const { return !model.shapes.empty() && upper[0] >= 0 && upper[1] >= 0; }
};

// Monta el cuerpo a partir del NPC_ Player (00000007) y el mono VaultSuit101. why: motivo si falla.
bool buildPlayerBody(const EsmFile& esm, const GameData& data, PlayerBody& out, std::string* why = nullptr);

// Lo que se sabe del jugador en este fotograma, en el mundo del juego (unidades, Z arriba)
struct BodyPoseInput {
    float eye[3];          // punto medio de los ojos
    float headYaw;         // hacia dónde mira la cabeza: adelante = (-sin, cos), como en main.cpp
    float feetZ;           // suelo bajo el jugador
    bool hand[2] = {false, false};
    float handPos[2][3];   // origen del agarre de cada mando
    float handRot[2][9];   // ejes del agarre en el mundo del juego, en filas: R(i, j) = r[i*3+j], columnas X, Y, Z
};

// Estado que dura entre fotogramas (el cuerpo no gira con cada vistazo de la cabeza)
struct BodyPoseState {
    bool init = false;
    float yaw = 0;
};

// Pose del esqueleto en el mundo del juego (un NifXform por nodo de rig.skeleton). t: reloj de la animación.
void posePlayerBody(const PlayerBody& b, BodyPoseState& st, const BodyPoseInput& in, float t, std::vector<NifXform>& world);

}  // namespace f3
