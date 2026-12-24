// Lector de los efectos de un NIF de Fallout 3: sistemas de partículas (NiParticleSystem, BSStripParticleSystem),
// nodos que miran a la cámara (NiBillboardNode), texturas que se desplazan, y alfa, color y visibilidad que cambian con
// el tiempo. Solo lee: lo mueve src/world/fx.h.
#pragma once
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

#include "data/nif.h"

namespace f3 {

// Reloj de un controlador (NiTimeController): de los segundos del mundo a la hora de sus claves
struct FxClock {
    uint16_t flags = 0;          // bits 1-2: 0 en bucle, 1 ida y vuelta, 2 se queda al final; bit 3: activo
    float freq = 1, phase = 0, start = 0, stop = 0;
    float at(double t) const;
    bool ended(double t) const { return (flags & 6) == 4 && stop > start && t * freq + phase >= stop; }
};
// Valor que cambia con el tiempo, de 1 a 3 componentes. Sin claves, vale base.
struct FxCurve {
    bool present = false;
    int dim = 1;
    int interp = 1;              // 1 recta, 2 con tangentes, 3 TCB, 5 a saltos
    float base[3] = {0, 0, 0};
    std::vector<float> times, values, in, out;  // in / out: tangentes (solo interp 2 y 3)
    FxClock clock;
    void sample(double t, float* v) const;
    float value(double t) const { float v[3]; sample(t, v); return v[0]; }
    float valueOr(double t, float other) const { return present ? value(t) : other; }
};

// Nodo que se mueve o que gira hacia la cámara
struct FxNode {
    int node = -1;               // índice en NifModel::nodes
    int billboard = -1;          // modo de NiBillboardNode (-1: no lo es)
    bool moves = false;
    FxClock clock;
    KfTrack track;               // movimiento propio (NiTransformController)
    FxCurve visible;             // NiVisController
};

// Lo que cambia en una forma (NifModel::shapes)
struct FxShape {
    int shape = -1;
    FxCurve uv[5];               // desplazar U y V, girar, escalar U y V
    // Lo que trae NiTexturingProperty para su textura base: el valor de lo que no cambia y cómo se combina todo (fxUvMatrix)
    float uvStill[5] = {0, 0, 0, 1, 1}, uvCenter[2] = {0.5f, 0.5f};
    int uvMethod = 2;            // sin transformación en el fichero, el juego crea una del método 2
    bool hasUv = false;          // la trae el fichero o la mueve algún controlador
    FxCurve alpha, emissive, emissiveMult, visible;
    float emissiveBase[3] = {0, 0, 0}, multBase = 1;
};

enum class FxVolume : uint8_t { Box, Cylinder, Sphere, Mesh };
struct FxEmitter {
    std::string name;
    FxVolume volume = FxVolume::Box;
    int node = -1;               // desde dónde salen (índice en NifModel::nodes; -1: el propio sistema)
    float size[3] = {0, 0, 0};   // caja: ancho, alto, fondo; cilindro: radio, altura; esfera: radio
    float speed = 0, speedVar = 0, decl = 0, declVar = 0, planar = 0, planarVar = 0;
    float color[4] = {1, 1, 1, 1};
    float radius = 1, radiusVar = 0, life = 1, lifeVar = 0;
    FxCurve rate, on;            // partículas por segundo y si está encendido
    FxCurve speedC, lifeC, radiusC, declVarC, planarVarC;
    // Malla: puntos en el espacio de su forma (posición y normal) y el nodo que la lleva
    std::vector<float> points, normals;
    std::vector<uint16_t> tris;
    int velocityType = 0, emitFrom = 0;
    float axis[3] = {1, 0, 0};
};
struct FxForce {
    enum Kind : uint8_t { Gravity, Drag, Bomb, Wind } kind = Gravity;
    std::string name;
    int node = -1;
    float axis[3] = {0, 0, 1};
    float strength = 0, decay = 0;
    int type = 0;                // gravedad: 0 en una dirección, 1 hacia un punto; bomba: forma de la caída
    int symmetry = 0;
    float turbulence = 0, turbulenceScale = 1;
    float range = 0, rangeFalloff = 0;  // rozamiento
    bool worldAligned = false;
    FxCurve strengthC, on;
};
struct FxPlane {
    bool sphere = false;
    int node = -1;
    float bounce = 0;
    bool spawnOn = false, dieOn = false;
    float width = 0, height = 0, x[3] = {1, 0, 0}, y[3] = {0, 1, 0};
};
struct FxSystem {
    std::string name;
    int node = -1;               // nodo del que cuelga
    NifXform local;              // su transformación respecto a ese nodo
    bool worldSpace = true;
    int maxParticles = 0;
    std::vector<float> frames;   // trozos de la textura: u, ancho, v, alto
    std::string texture;
    bool blend = false, alphaTest = false;
    uint8_t alphaRef = 0, src = 6, dst = 7;
    float materialAlpha = 1, emissive[3] = {1, 1, 1}, emissiveMult = 1;
    FxCurve alphaC, emissiveC, visible;
    // Tira: cada partícula arrastra una cinta de hasta stripPoints puntos, uno cada stripStep segundos
    bool strip = false;
    int stripPoints = 0;
    float stripStep = 0;

    std::vector<FxEmitter> emitters;
    std::vector<FxForce> forces;
    std::vector<FxPlane> planes;
    bool hasGrow = false;
    float grow = 0, fade = 0, growBase = 1;
    int growGeneration = 0, fadeGeneration = 0;
    bool hasColor = false;
    float fadeIn = 0, fadeOut = 1, c1End = 0, c1Start = 0, c2End = 0, c2Start = 0, colors[3][4] = {};
    bool hasSpin = false;
    float spin = 0, spinVar = 0, angle = 0, angleVar = 0;
    bool spinRandomSign = false;
    // Al morir una partícula nacen otras
    bool spawnOnDeath = false;
    int spawnGenerations = 0, spawnMin = 0, spawnMax = 0;
    float spawnChance = 0, spawnSpeedVar = 0, spawnDirVar = 0, spawnLife = 0, spawnLifeVar = 0;
};

// Hueso que lleva un nodo de una pieza de criatura
struct FxBone {
    int bone = -1;               // nodo del esqueleto (-1: ninguno)
    NifXform toBone;             // espacio de la pieza -> espacio del hueso
};

struct NifFx {
    std::vector<FxNode> nodes;
    std::vector<FxBone> bones;   // criaturas: uno por nodo de NifModel::nodes. Vacío en lo demás
    std::vector<FxShape> shapes;
    std::vector<FxSystem> systems;
    std::vector<std::string> skipped;  // diagnóstico: bloques de efectos que no se entienden
    bool empty() const { return nodes.empty() && shapes.empty() && systems.empty(); }
    float length = 0;                  // lo que dura (s), si se ha leído para lanzarlo una vez; 0: no tiene fin
    bool needsEye() const { for (const FxNode& n : nodes) if (n.billboard >= 0) return true; return false; }
};

// model: el mismo fichero ya leído con loadNif. false si no trae ningún efecto.
// once: el efecto aparece de golpe y se va (fogonazo, impacto, explosión). Valen también los controladores que el juego
// arranca al ponerlo (los de una sola pasada) y la secuencia de las explosiones, «SpecialIdle_AreaEffect».
// Matriz de la textura: u' = U[0] u + U[1] v + U[2], v' = V[0] u + V[1] v + V[2]. t: desplazar U y V, girar, escalar U y V.
// Método 0: Maya antiguo. 1: 3ds Max, que RESTA el desplazamiento de U y suma el de V. 2: Maya, con la V del revés.
void fxUvMatrix(int method, const float t[5], const float center[2], float U[3], float V[3]);

bool loadNifFx(const uint8_t* data, size_t size, const NifModel& model, NifFx& out, bool once = false);

// Suma a una criatura los nodos y los efectos de una de sus piezas: lo que mira a la cámara, lo que se mueve en bucle y las
// texturas que se desplazan (la llama de los propulsores). Lo de una sola pasada (la cúpula que salta, los apagones al
// morir) lo arranca el juego con una animación: se queda como viene. Las partículas de las piezas no se leen todavía.
// boneOf: hueso de cada nodo de la pieza. shapeAt: índice que tendrá en model cada forma de part (-1: no se pone).
// Devuelve el índice del primer nodo de la pieza en model.nodes, o -1 si no trae nada.
int addCreatureFx(NifModel& model, NifFx& fx, const NifModel& part, NifFx partFx, const std::vector<FxBone>& boneOf,
                  const std::vector<int>& shapeAt);

// Añadidos (BSValueNode): un nodo que solo lleva un número pide que ahí salgan las partículas del registro ADDN que lo tiene
// de índice. Es lo que ponen los trozos de hormigón, el polvo, las gotas de sangre o el humo del cañón.
struct NifAddOn {
    int node = -1;   // índice en NifModel::nodes
    int index = 0;   // el de ADDN
};
std::vector<NifAddOn> nifAddOns(const uint8_t* data, size_t size, const NifModel& model);
// Fuegos, humos y puntos de explosión de las etapas de rotura (loadNif no entra en esos nodos)
std::vector<NifStageSpot> nifStageSpots(const uint8_t* data, size_t size);
// Pega en el nodo node de model los sistemas de partículas de otro fichero (src y sus efectos), con sus nodos
void addFxAt(NifModel& model, NifFx& fx, int node, const NifModel& src, const NifFx& srcFx);

}  // namespace f3
