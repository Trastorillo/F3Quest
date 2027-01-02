// Cuerpo del jugador en VR: el personaje Player del juego (con el mono del Refugio 101 y el Pip-Boy), sin cabeza,
// colocado bajo los ojos y con los brazos llevados a los mandos (IK de dos huesos). Todo sale de los datos del
// usuario; aquí solo está el montaje y la pose.
#pragma once
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "data/esm.h"
#include "data/nif.h"
#include "world/cell.h"
#include "world/weapon.h"

namespace f3 {

class GameData;

// Tamaño del Pip-Boy de la muñeca (modelo y pantalla juntos) respecto al del modelo del juego. Es el único sitio donde se
// decide: en las gafas se cambia sin recompilar con un fichero "tamano_pipboy" (un número, como 1.3) en
// Android/data/io.f3quest/files. Se aplica al montar el cuerpo.
struct PipboySize {
    static constexpr float kDefault = 1.3f, kMin = 0.8f, kMax = 1.6f;
    static float value;
    // Texto del fichero -> tamaño (acepta coma decimal). Lo que no es un número da kDefault; fuera de los límites, el límite.
    static float parse(const char* text);
};

struct ActorLook;

struct PlayerBody {
    NifModel model;                    // formas con piel (skin.node apunta a rig.skeleton)
    ActorRig rig;
    float scale = 1;                   // altura de la raza
    std::vector<std::string> textures; // rutas normalizadas ("textures\...")
    std::vector<int> shapeTexture;     // por forma: índice en textures o -1
    std::vector<bool> glow;            // por forma: brillo de la pantalla del Pip-Boy (se quita con el menú abierto)
    std::vector<bool> visible;         // por forma: false en la cabeza, los ojos y el pelo (se verían por dentro)
    std::vector<bool> headShape;       // por forma: es de la cabeza (al otro jugador del cooperativo sí se le pinta)
    // Huesos (índices en rig.skeleton->nodes) de cada brazo: 0 izquierdo, 1 derecho
    int upper[2] = {-1, -1}, fore[2] = {-1, -1}, hand[2] = {-1, -1};
    int head = -1;
    int fingers[2][4][3];  // falanges de los dedos (índice a meñique; Finger1, Finger11, Finger12...), -1 si falta
    int thumbs[2][3];      // falanges del pulgar (Thumb1, Thumb11, Thumb12), -1 si falta
    // Mano vacía y relajada: giro de cada falange respecto a la anterior (0-3 índice a meñique, 4 pulgar). Es la de la
    // izquierda en el reposo de pie del juego (mtidle.kf), en espejo para la derecha. La pone loadPlayerLocomotion.
    bool hasRelaxed = false;
    float relaxed[2][5][3][9];
    // El pulgar en el puño del juego (h2haim.kf), por encima de los otros dedos; igual que relaxed
    bool hasFistThumb = false;
    float fistThumb[2][3][9];
    // Ejes de la mano en el espacio de su hueso: knuckles, el de los nudillos (los dedos se cierran girando a su alrededor;
    // el signo es el de cada mano) y palmN, hacia dónde mira la palma (el pulgar se cierra hacia ella)
    float knuckles[2][3], palmN[2][3];
    // Estimulante en cada mano: su modelo (Stimpak01.nif) respecto al hueso de la mano, y los dedos que lo sujetan (como
    // relaxed). Los de la izquierda son los del juego al ponérselo (objeto AnimStempax y 3rdp_specialidle_stempak.kf); los
    // de la derecha, en espejo.
    NifXform stimHold[2];
    bool hasStimFingers = false;
    float stimFingers[2][5][3][9];
    // Calibración de cada mano: espacio del mando (agarre) -> espacio del hueso de la mano, y el centro de la palma
    // en el espacio del hueso (va al origen del agarre)
    float gripToHand[2][9];
    // Ejes de cada mano en el espacio de su hueso (columnas: dedos, lado del pulgar y su producto) y hacia dónde se cierra cada
    // falange del pulgar en el del suyo: para ponerle los dedos de una mano de verdad (BodyPoseInput::real)
    float handAxes[2][9];
    float thumbHinge[2][3][3];
    bool hasThumbHinge = false;
    float palm[2][3];
    // Antebrazo izquierdo respecto a su mano con la muñeca como al mirar el Pip-Boy en el original (_1stperson
    // pipboy.kf): dice hacia dónde sigue el brazo desde la mano y, con ello, dónde cae el codo
    float handToFore[9];
    // Pantalla del modelo del Pip-Boy, en el espacio del hueso del antebrazo izquierdo: centro, ejes (derecha del
    // texto, arriba, hacia fuera) y medidas. Sirve de colocación por defecto del panel del menú.
    bool screenValid = false;
    float screenCenter[3], screenRight[3], screenUp[3], screenNormal[3];
    float screenW = 0, screenH = 0;
    float pipboyPivot[3] = {0, 0, 0};  // punto del antebrazo desde el que se agranda (PipboySize)
    // Panel del menú sobre esa pantalla. screenPanel: del espacio del panel (cuadro de 1,5 × 1 centrado, mirando a +Z) al
    // del hueso, en columnas. screenMesh: la malla de la pantalla del modelo (forma pipboyscreen, curva) en el espacio del
    // panel, por triángulos (x, y, z, u, v; v = 0 arriba); vacía si el modelo no la trae.
    float screenPanel[16];
    std::vector<float> screenMesh;
    // Arma en la mano derecha (de momento la pistola de 10 mm): formas rígidas en el espacio del nodo "Weapon"
    // del esqueleto, como en el juego. La mano se gira para que el cañón apunte hacia donde apunta el mando.
    NifModel weapon;
    std::vector<int> weaponTexture;    // por forma: índice en textures o -1
    std::string weaponName;            // editor ID
    int weaponBone = -1;               // nodo "Weapon" del esqueleto
    int weaponHold = -1;               // hueso del que cuelga: la mano derecha, o el antebrazo en las de puño
    float holdToWeapon[12];            // el arma respecto a ese hueso (r en filas 3×3, luego t)
    float gripToHandWeapon[9];         // como gripToHand[1], pero con el arma empuñada (igual en las que no tienen cañón)
    float muzzle[3] = {0, 0, 0};       // boca del cañón (ProjectileNode) en el espacio del arma
    float barrel[3] = {0, 1, 0};       // dirección del cañón en el espacio del arma; sin cañón, hacia donde apunta el mando
    bool gun = false;                  // tiene cañón: va hacia donde apunta el mando (BodyPoseInput::aim)
    // Dedos de la derecha empuñando: giro de cada falange respecto a la anterior (como relaxed) en la animación de tener en
    // la mano esa clase de arma (1hpaim.kf, 2hraim.kf...). La pone loadPlayerWeapon.
    bool hasWeaponFingers = false;
    float weaponFingers[5][3][9];
    float weaponGrip[3] = {};         // centro del agarre en el modelo, para la trayectoria del golpe
    float tip[3] = {0, 20, 0};         // punta del arma (lo más lejano de la empuñadura): golpes cuerpo a cuerpo
    // Para cogerla también con la izquierda (las que tienen cañón): dónde queda esa palma en la animación del juego de apuntar
    // con ella y la caja del modelo de la empuñadura hacia delante, en el espacio del arma
    bool hasForeGrip = false;
    float foreGrip[3] = {}, foreBox[2][3] = {};
    bool hasWeapon() const { return weaponBone >= 0 && !weapon.shapes.empty(); }
    // Andar y agacharse con las animaciones del juego: [0] de pie, [1] agachado (sneak); en cada una reposo,
    // adelante, atrás, izquierda y derecha. Las piernas van con la que toque según hacia dónde se mueve el jugador;
    // el resto del cuerpo, con el reposo de pie o agachado.
    enum { kLocoIdle, kLocoForward, kLocoBackward, kLocoLeft, kLocoRight, kLocoCount };
    std::shared_ptr<const KfAnim> loco[2][kLocoCount];
    float locoSpeed[2] = {100, 60};    // unidades/s a las que la animación de andar adelante va a su ritmo
    // Lo mismo corriendo (mtfast*); sin ellas se aceleran las de andar. fastPhase: lo que hay que adelantar la fase
    // de cada una para que lleve delante el mismo pie que la de andar (se mezclan al echar a correr)
    std::shared_ptr<const KfAnim> locoFast[2][kLocoCount];
    float locoFastSpeed[2] = {300, 170};
    float fastPhase[2][kLocoCount] = {};
    float crouchDrop = 0;              // cuánto bajan los ojos al agacharse (unidades del modelo, sin escalar)
    float eyeHeight = 120;             // altura de los ojos de pie (unidades del modelo, sin escalar)
    int thigh[2] = {-1, -1}, calf[2] = {-1, -1};
    int feet[2] = {-1, -1};            // huesos de los pies: el más bajo se apoya en el suelo
    float footRest = 0;                // altura de los huesos de los pies en el reposo de pie
    // Con qué pisa cada pie: el tobillo, la bola y la punta (punto en el espacio de su hueso, y su altura en ese reposo)
    struct SolePoint { int bone = -1; float at[3] = {0, 0, 0}, rest = 0; };
    SolePoint sole[2][3];
    // Sentado en un mueble: la postura del juego para ese asiento (la pone loadPlayerSeat) y dónde deja los ojos respecto
    // al sitio del asiento, mirando a +Y (unidades del modelo, sin escalar)
    std::shared_ptr<const KfAnim> seat;
    float seatEye[3] = {0, 0, 0};
    bool hasLocomotion() const { return loco[0][kLocoIdle] && loco[0][kLocoForward]; }
    bool valid() const { return !model.shapes.empty() && upper[0] >= 0 && upper[1] >= 0; }
};

// La forma es del Pip-Boy: rígida y sujeta al antebrazo izquierdo
bool pipboyShape(const PlayerBody& b, const NifShape& sh);

// Monta el cuerpo a partir del NPC_ Player (00000007) y el mono VaultSuit101. why: motivo si falla.
bool buildPlayerBody(const EsmFile& esm, const GameData& data, PlayerBody& out, std::string* why = nullptr);
// Igual, con la ropa que lleva puesta el jugador (ARMO, en orden: CharacterSystem::playerOutfit()) en vez del mono.
// Lo que no cubre esa ropa lo pone el NPC_ Player (Pip-Boy y guante) o la raza (cuerpo y manos). Hay que llamarlo
// otra vez cuando CharacterSystem::takeBodyDirty() lo diga (y volver a cargar la locomoción y el arma).
bool buildPlayerBody(const EsmFile& esm, const GameData& data, PlayerBody& out, const std::vector<uint32_t>& outfit,
                     std::string* why = nullptr, bool onlyOutfit = false, const ActorLook* look = nullptr);  // onlyOutfit: sin el Pip-Boy ni lo demás del NPC_ Player

// Animaciones de andar y de agacharse (de pie y sneak). Después de buildPlayerBody. why: las que falten.
bool loadPlayerLocomotion(const GameData& data, PlayerBody& b, std::string* why = nullptr);

// Postura de estar sentado (ruta del .kf, SeatClips::pose; vacía la quita). Después de loadPlayerLocomotion.
bool loadPlayerSeat(const GameData& data, const std::string& kf, PlayerBody& b);

// Armas que son una malla con esqueleto (nudilleras, puños de pinchos, guantelete de sanguinario): traen su propia mano, que
// sobra porque ya está la de quien la lleva, y una pieza para cada mano. Se queda la de la derecha, rígida en el espacio de su
// hueso. Devuelve ese hueso ("" si no hay formas con piel).
std::string rigidFromSkin(NifModel& m);
// El modelo (con "meshes\\") de esas armas y el hueso de la mano derecha del que cuelga: su MODL o, si no trae, el de bipedModels.
// Vacío en las demás
std::string gloveModel(const EsmFile& esm, const GameData& data, const WeaponStats& w, std::string& bone);

// Lo que le falta a un punto para tocar el modelo del arma de la empuñadura hacia delante, en unidades del mundo (weapon: el
// nodo del arma en el mundo). Sin cañón, 1e9
float weaponGap(const PlayerBody& b, const NifXform& weapon, const float p[3]);
// Carga un arma (WEAP por editor ID) para la mano derecha. Después de buildPlayerBody. why: motivo si falla.
bool loadPlayerWeapon(const EsmFile& esm, const GameData& data, const std::string& edid, PlayerBody& b,
                      std::string* why = nullptr);

// Colocación (modelo -> mundo, en columnas) de un estimulante en la mano h, con la pose del hueso de esa mano
void stimpakPlace(const PlayerBody& b, int h, const NifXform& handWorld, float out[16]);

// Puntos del arma en el mundo con la pose del nodo Weapon (weaponWorld): boca del cañón, dirección del cañón
// (unitaria), empuñadura (origen del arma) y punta. Para disparar y golpear (src/world/combat).
void weaponPoints(const PlayerBody& b, const NifXform& weaponWorld, float muzzle[3], float dir[3], float grip[3],
                  float tip[3]);

// Hacia dónde apunta el mando derecho, en el espacio de su agarre (X derecha, Y arriba, -Z adelante). OpenXR da la pose de
// agarre y la de puntería por separado y el ángulo entre las dos depende del mando, así que se mide. No cambia con la mano:
// se queda con lo primero que mide y solo lo suelta si pasa a ser otro de verdad (otro mando), para que no tiemble.
struct HandAim {
    // Sin medir: la de los Touch Plus en el emulador WebXR de Meta, 45° hacia abajo y 7° hacia dentro
    float dir[3] = {-0.122f, -0.702f, -0.702f};
    bool measured = false;
    // forward: adelante de la pose de puntería, en el espacio del agarre. true: la dirección es nueva
    bool update(const float forward[3]);
    float downDeg() const;                // grados por debajo de -Z
    float leftDeg() const;                // grados hacia la izquierda
private:
    int other_ = 0;                       // fotogramas seguidos midiendo otra cosa
};

// Lo que se sabe del jugador en este fotograma, en el mundo del juego (unidades, Z arriba)
struct BodyPoseInput {
    float eye[3];          // punto medio de los ojos
    float headYaw;         // hacia dónde mira la cabeza: adelante = (-sin, cos), como en main.cpp
    float feetZ;           // suelo bajo el jugador
    float stepLag = 0;     // lo que al suelo de verdad le falta o le sobra de feetZ mientras se sube un escalón (StepEase): los pies lo buscan más lejos
    float scale = 0;       // tamaño del personaje; 0: el de su raza (PlayerBody::scale). No sale de la altura de los ojos
    // Suelo en un punto (lo más alto entre top y bottom): cada pie se apoya en el suyo. Sin ella, los dos en feetZ
    std::function<bool(float x, float y, float top, float bottom, float& z)> ground;
    bool air = false;  // volando: las piernas ni andan ni se plantan, cuelgan sueltas
    // Sentado en un mueble (PlayerBody::seat): el cuerpo se queda en el asiento, mirando a seatYaw (como headYaw)
    bool seated = false;
    float seatPos[3] = {0, 0, 0}, seatYaw = 0;
    bool hand[2] = {false, false};
    float handPos[2][3];   // origen del agarre de cada mando
    float handRot[2][9];   // ejes del agarre en el mundo del juego, en filas: R(i, j) = r[i*3+j], columnas X, Y, Z
    // Dedos según el mando (0 abierto, 1 cerrado): índice (gatillo), los otros tres (grip) y pulgar (tocando los
    // botones o el stick). Sin datos, un puño suave sobre el mando.
    float index[2] = {0.6f, 0.6f}, grip[2] = {0.8f, 0.8f}, thumb[2] = {1.0f, 1.0f};
    // Sin mandos: los dedos que ven las cámaras (world/free_hands.h, HandShape::dir y hinge). Con un arma o un estimulante en
    // esa mano mandan los que lo sujetan
    bool real[2] = {false, false};
    float realDir[2][5][3][3], realHinge[2][5][3][3];
    int stim = -1;             // mano que lleva un estimulante (VrHands::stimHand): lo sujeta en vez de seguir al mando
    float aim[3] = {-0.122f, -0.702f, -0.702f};  // HandAim::dir: ahí va el cañón, si el arma tiene
    bool weaponDrawn = false;  // el arma está en la mano derecha (la mano la empuña y el cañón sigue al mando)
    // Gesto del arma en la mano (CombatWorld::playerRecoil y playerReloadProgress): retroceso 0-1 (el cañón sube y
    // la mano va un poco atrás) y recarga 0-1 (el arma baja y gira hacia dentro, y vuelve); -1 sin recarga
    float weaponKick = 0, weaponReload = -1;
    float vel[2] = {0, 0};     // velocidad en horizontal (unidades/s) con la que el jugador se mueve con el stick
    float run = 0;             // 0 andando, 1 corriendo (PlayerMove::runBlend)
    float dt = 0;              // tiempo desde el fotograma anterior (s)
};

// Estado que dura entre fotogramas (el cuerpo no gira con cada vistazo de la cabeza)
struct BodyPoseState {
    bool init = false;
    float yaw = 0;
    float phase = 0;     // fase del paso (0-1), común a todas las animaciones de andar
    float crouch = 0;    // 0 de pie, 1 agachado (sale de la altura de los ojos, suavizado)
    float move = 0;      // 0 quieto, 1 andando (suavizado)
    float airGo = 0, air = 0;      // 0 en el suelo, 1 volando (un cuarto de segundo de uno a otro), y lo mismo suavizado
    float airVel[2] = {0, 0};      // velocidad volando, adelante y a la derecha del cuerpo (suavizada): las piernas se quedan atrás
    // Suelo de cada pie respecto a feetZ y su inclinación (normal en x, y), suavizados
    bool grounded = false;
    float footLift[2] = {0, 0}, footTilt[2][2] = {{0, 0}, {0, 0}};
    // Sale de posePlayerBody: el nodo Weapon en el mundo sin el gesto del retroceso ni el de la recarga. De aquí salen los
    // tiros; el que se pinta (world[weaponBone]) lleva el gesto. Sin cañón, los dos son el mismo
    NifXform weaponStill;
};

// Pose del esqueleto en el mundo del juego (un NifXform por nodo de rig.skeleton). t: reloj de la animación.
void posePlayerBody(const PlayerBody& b, BodyPoseState& st, const BodyPoseInput& in, float t, std::vector<NifXform>& world);

}  // namespace f3
