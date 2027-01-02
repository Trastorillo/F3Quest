// Combate en las gafas: une el combate del mundo (src/world/combat) con el mando derecho, el sonido y la imagen.
//   - Cada fotograma toma la pose del arma de la mano derecha (PlayerBody + nodo Weapon), el gatillo y X (recargar)
//     y se los da al combate; hace sonar sus sonidos (f3a::sound) y vibrar el mando (función haptic).
//   - Pinta las armas de los personajes (en la mano o en la funda), y tiñe la vista de rojo al recibir daño. Lo que
//     aparece de golpe (fogonazos, impactos, sangre, explosiones) lo pinta main.cpp con burst_gl.h.
//   - Da la pose de los personajes que el combate anima (correr, atacar, caer muertos).
//   - V.A.T.S.: marca las partes del cuerpo de los blancos y pone un cartel con su probabilidad y los puntos de acción.
//   - Granadas y misiles en vuelo, minas, casquillos, muñones, montones de ceniza.
// main.cpp la llama; ver la lista de llamadas en combat_vr.cpp (arriba del todo).
#pragma once
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "data/nif.h"
#include "gpu_shape.h"
#include "world/text_depth.h"

namespace f3 {
class EsmFile;
class GameData;
struct CellScene;
class CollisionWorld;
class CombatWorld;
struct IdleObject;
struct PlayerBody;
}  // namespace f3

struct CombatVrInput {
    float dt = 0;
    float frameDt = 0;            // el tiempo de verdad, aunque el mundo esté parado (cámara de la bala)
    float animTime = 0;           // app.animTime (reloj de las animaciones de la escena)
    float feet[3] = {0, 0, 0};    // pies del jugador (mundo del juego)
    float eye[3] = {0, 0, 0};     // ojos (mundo del juego)
    bool weaponShown = false;     // app.weaponShown: el arma está en la mano derecha y se pinta
    const f3::PlayerBody* body = nullptr;
    f3::NifXform weaponWorld;     // app.weaponWorld
    f3::NifXform weaponStill;     // BodyPoseState::weaponStill: de ahí salen los tiros
    bool ammo = false;            // las balas que quedan, junto al arma (sin nada delante)
    bool aimDot = false;          // punto rojo (GameOptions::laserDot, y sin nada delante)
    bool running = false;         // corre (PlayerMove::running)
    float trigger = 0;            // gatillo derecho (0-1)
    bool triggerBlocked = false;  // el gatillo apunta a una puerta o a un objeto que se usa
    bool reload = false;          // X (con el Pip-Boy cerrado)
    bool vats = false;            // gatillo izquierdo: entra en V.A.T.S. y, con disparos en la cola, los dispara
    float stick[2] = {0, 0};      // stick derecho (en V.A.T.S. cambia de blanco y de parte)
    // V.A.T.S. como el original: stick izquierdo, A y B; la cabeza en el mundo y hacia dónde mira, en el mundo y en la
    // sala; y si hay un menú delante
    float leftStick[2] = {0, 0};
    bool accept = false, back = false, menus = false;
    float head[3] = {0, 0, 0}, headYaw = 0, stageYaw = 0;
    bool grab = false;            // grip derecho: agarra a un muerto
    bool handPose = false;        // hay mano derecha
    float hand[3] = {0, 0, 0};    // su sitio (mundo del juego)
    bool fight = true;            // puede pelear (ver PlayerCombatInput::fight)
    bool fistPose[2] = {false, false};  // manos vacías (izquierda, derecha) y dónde están
    float fist[2][3] = {};
    bool fistShut[2] = {false, false};  // cerradas de verdad (sin mandos): pegan sin gatillo
};

class CombatVr {
public:
    CombatVr();
    ~CombatVr();

    // Con el ESM y los BSA ya abiertos (una vez)
    void init(std::shared_ptr<const f3::EsmFile> esm, const f3::GameData& data);
    // El combate (para GameWorld: hooks.combat = combat(); y para equipar armas)
    f3::CombatWorld* combat();
    // Celda nueva del jugador (o nullptr, nullptr al salir o en el exterior)
    void setScene(f3::CellScene* scene, f3::CollisionWorld* cw);
    // Exterior: las celdas que llegan y se van
    void addArea(f3::CellScene* scene, f3::CollisionWorld* cw);
    void removeArea(const f3::CellScene* scene);
    // Cada fotograma, después de updateBody (necesita app.weaponWorld). Llama a CombatWorld::playerInput; el tick del
    // combate lo hace GameWorld (CombatHooks::tick) o, si no hay partida, tickWithoutGame.
    void update(const CombatVrInput& in);
    void tickWithoutGame(float dt);
    // updatePalettes: si devuelve true, world ya trae la pose (si no, rigWorld como siempre)
    bool actorPose(const f3::CellScene* scene, int placement, std::vector<f3::NifXform>& world);
    // Después de posar a cada personaje (con actorPose o con su reposo): su arma va con esa pose
    void notePose(const f3::CellScene* scene, int placement, const std::vector<f3::NifXform>& world, const std::vector<f3::IdleObject>* objects = nullptr);
    // Gesto del arma del jugador para BodyPoseInput: weaponKick = recoil(), weaponReload = reloadProgress()
    float recoil() const;
    float reloadProgress() const;
    // ¿El arma dispara con el gatillo? (true: el gatillo no debe abrir puertas mientras se apunta a un enemigo)
    bool weaponReady() const;
    // V.A.T.S.: el mundo va a esta velocidad (main.cpp multiplica el dt del reloj de las animaciones) y, mientras está
    // activo, los sticks no mueven ni giran al jugador
    float timeScale() const;
    bool vatsActive() const;

    // El blanco de V.A.T.S. que flota delante (el modo Classic): color del visor, tamaño y a qué distancia va
    void setVatsLook(const float rgb[3], float size, float metres);
    void setAmmoAlpha(float a);                 // opacidad del visor, para las balas junto al arma
    bool vatsScreenShown() const;
    f3::TextPanel vatsPanel() const;            // lo que ocupa, para que quede delante de lo que haya
    std::function<float(const float from[3], const float dir[3], float maxDist)> wallRay;  // como TextDepth::ray
    void setVatsDistance(float metres);         // lo más lejos que puede ir (TextDepth::distance)

    void initGl();
    // Lo que lleva encima el jugador (world/vr_hands.h): las armas guardadas y lo que tiene en la mano
    struct Worn {
        std::string model;                      // MODL
        uint32_t weapon = 0;                    // de qué arma, para verla con sus texturas de cerca
        int slot = -1;                          // VrHands::Slot, o -1: en la mano
        float m[16];                            // en la mano: modelo -> mundo, en columnas (stimpakPlace)
    };
    void setWorn(std::vector<Worn> worn, const f3::CellScene* light, const float head[3], float yaw, float scale);
    // Los modelos del combate que no son de la escena, para que main.cpp los pinte con la luz de su sitio. Vale hasta la siguiente
    struct HeldThing {
        const f3::CellScene* scene;             // de dónde salen sus luces; puede no haberla
        const float* m;                         // modelo -> mundo
        const std::vector<GpuShape>* shapes;
        const std::vector<GLuint>* textures;
        const void* model;                      // con place, para reconocerlo de un fotograma a otro
        size_t place;
        float center[3], radius;
        uint32_t owner = 0;                     // de quién es (0: suelto)
    };
    const std::vector<HeldThing>& heldThings();
    using MakeTexture = GLuint (*)(const f3::Image&);
    using MakeShape = GpuShape (*)(const f3::NifShape&, int index, bool animated, int texture, const std::vector<std::string>& textures);
    void setMakers(MakeTexture texture, MakeShape shape);
    // Por ojo, después de pintar la escena: efectos en el mundo (worldToClip = proyección · vista · mundo->STAGE)
    // y el tinte rojo a toda la vista
    void draw(const float worldToClip[16], const float eyeWorld[3]);

    // Vibración del mando derecho (main.cpp: haptic(app, amplitud, ms))
    std::function<void(float amplitude, float seconds)> haptic, leftHaptic;
    // Golpes y explosiones: los dos mandos, y el efecto de imagen de la explosión (IMAD y fuerza)
    std::function<void(float amplitude, float seconds)> shake;
    std::function<void(uint32_t imad, float strength)> imageEffect;
    // El jugador ha muerto (main.cpp o GameWorld deciden: cargar, volver al lanzador...)
    std::function<void()> onPlayerDeath;

private:
    void updateVatsScreen(const CombatVrInput& in);
    void updateAmmo(const CombatVrInput& in);
    void placeAmmo(const CombatVrInput& in);
    void drawAmmo(const float worldToClip[16]);
    void drawVatsScreen(const float worldToClip[16]);
    void drawVatsPanel(const float worldToClip[16], const float eyeWorld[3]);
    struct Impl;
    std::unique_ptr<Impl> d;
};
