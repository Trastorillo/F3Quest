// Lector mínimo de modelos NIF de Fallout 3 (20.2.0.7, user version 11, BS version 34).
// Solo saca geometría rígida (NiTriShape / NiTriStrips) con su transformación y textura difusa.
// Los bloques desconocidos se saltan gracias a la tabla de tamaños de la cabecera.
#pragma once
#include <cmath>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace f3 {

// Modo Quality: los modelos traen también su mapa de relieve y las tangentes que hacen falta para usarlo. Se pone al arrancar,
// antes de leer ninguno; apagado, ni se leen ni ocupan memoria.
inline bool nifRelief = false;

// Transformación de NiAVObject: x' = R * (s * x) + t (R en filas, como lo guarda el NIF)
struct NifXform {
    float r[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    float t[3] = {0, 0, 0};
    float s = 1;

    NifXform operator*(const NifXform& c) const;  // this = padre, c = hijo
    NifXform inverse() const;
    void apply(const float* in, float* out) const;
    void applyDir(const float* in, float* out) const;
};

// Lo que un modelo que se rompe trae para sus etapas de rotura: dónde arde o echa humo (BSDamageStage) y desde dónde estalla
// (BSBlastNode). nif_fx.h: nifStageSpots
struct NifStageSpot {
    int first = 0, last = 0;  // etapas en las que vale
    bool blast = false;
    int addOn = -1;           // fuego y humo: índice de ADDN
    NifXform at;              // en el espacio del modelo
};

// Piel de una malla con esqueleto (NiSkinInstance + NiSkinData)
struct NifSkin {
    std::vector<std::string> bones;   // nombres de los huesos
    std::vector<int> boneBlock;       // sus bloques en el fichero: hay modelos con dos nodos del mismo nombre
    std::vector<NifXform> boneSkin;   // por hueso: espacio de la malla -> espacio del hueso (pose de unión)
    NifXform overall;                 // transformación global de NiSkinData
    std::vector<uint16_t> vBone;      // 4 por vértice
    std::vector<float> vWeight;       // 4 por vértice (suman ~1)
    std::vector<uint16_t> parts;      // BSDismemberSkinInstance: miembro del cuerpo de cada partición (0 torso, 1 cabeza...)
    std::vector<int> node;            // por hueso: nodo del esqueleto que lo mueve (-1: ninguno, se queda fijo)
};

// Nodo del árbol (para esqueletos)
struct NifNode {
    std::string name;
    int parent = -1;     // índice en NifModel::nodes
    NifXform local;
    NifXform world;      // respecto a la raíz del fichero
    int block = -1;      // bloque del fichero (para los efectos, nif_fx.h)
    std::string prn;     // hueso del que el juego cuelga este nodo (dato de texto "Prn" o "UPB"; la mochila de las armas pesadas)
};

// Alfa desde el que un pelo tapa lo de detrás (escribe profundidad). Lo de menos son los bordes, que solo se mezclan.
constexpr float kHairCore = 0.5f;

// Flags de BSShaderPPLightingProperty: refracción (0x8000) y refracción de fuego (0x10000). El juego no pinta esas formas:
// solo deforman la imagen que tienen detrás (el aire caliente de los propulsores, las ondas de las explosiones). Su textura
// es blanca o un relieve, nunca su color.
constexpr int64_t kShaderRefraction = 0x18000;

struct NifShape {
    std::vector<float> positions;  // xyz, ya en el espacio del modelo (transformaciones de nodos aplicadas)
    std::vector<float> normals;    // xyz (puede estar vacío)
    std::vector<float> uvs;        // uv (puede estar vacío)
    // Hacia dónde crece la u de la textura, xyz por 127, y de qué lado cae la v (el signo; el tamaño, 127 salvo en las chapas
    // viejas, es cuánto acero les toca: weatherPlates). 4 por vértice; vacío sin relieve
    std::vector<int8_t> tangents, rawTangents;  // raw: como rawNormals
    std::vector<uint8_t> colors;   // rgba por vértice (puede estar vacío)
    std::vector<uint16_t> indices; // triángulos
    std::string diffuse;           // ruta de textura tal como la guarda el NIF ("textures\..."), puede estar vacía
    // Mapa de brillo (ranura 3 del conjunto de texturas, "_g.dds"), normalizada y con "textures\\" delante. Dice qué parte
    // de la forma emite luz: la luz propia (emissive) se multiplica por él. Vacía: emite toda la forma.
    std::string glow;
    // Mapa de relieve (ranura 2, "_n.dds"), con la ruta como la de glow. Su alfa dice cuánto brilla cada punto. Solo con
    // nifRelief, y solo si la forma tiene tangentes.
    std::string relief;
    float gloss = 0;               // lo cerrado que es el brillo (exponente); 0: no brilla
    // Reflejo del entorno (ranuras 4 y 5 del conjunto de texturas): el cubo, dónde refleja (vacía: el alfa del relieve) y cuánto.
    // Solo con nifRelief y si la forma lo pide (bit 0x80 de sus flags)
    std::string mirror, mirrorMask;
    float mirrorScale = 0;
    bool satin = false;  // ese metal, satinado: conserva su color y refleja sin negros (robots y vertibirds; kSatinDim en world/relief.h)
    float steel = 0;  // metal pelado: cuánto brilla y refleja aunque su mapa diga menos (steelBare en world/relief.h). 0: lo que diga
    bool alphaTest = false;
    bool alphaBlend = false;
    uint8_t alphaRef = 128;        // umbral del recorte por alfa (0-255)
    uint8_t blendSrc = 6, blendDst = 7;  // factores de NiAlphaProperty (6 = SRC_ALPHA, 7 = ONE_MINUS_SRC_ALPHA)
    bool unlit = false;            // BSShaderNoLightingProperty: sin iluminación
    bool doubleSided = false;      // NiStencilProperty: se pintan las dos caras
    float emissive[3] = {0, 0, 0};
    float materialAlpha = 1;
    // Con mezcla y recorte a la vez (armarios, rejillas, bordes rotos): es un objeto macizo, así que escribe profundidad y
    // solo enseña las caras que mandan. Si no, sus tablas de dentro tapan las de fuera
    bool cutSolid() const { return alphaBlend && alphaTest && !unlit && !hair && materialAlpha > 0.99f && blendSrc == 6 && blendDst == 7; }
    // Cristal (botellas, vasos): se le ven las dos caras, pero la de detrás tiene que ir antes que la de delante
    bool glass() const { return alphaBlend && !unlit && !hair && !doubleSided && !cutSolid(); }
    // Luna de color (ventanas de Proyecto Pureza, del diner, de Zeta): tampoco lleva luz ni textura, pero no es una sombra. Trae hechas
    // las caras que se ven (dos por luna) y se ordena por su sitio, no por el del modelo, que a veces es una sala entera
    bool pane = false;
    // De color claro: con lo oscuro que suele haber detrás, la regla general de fxAlpha la dejaba el doble de opaca, como un velo gris
    bool clearPane() const { return pane && !tinted; }
    bool ordered = false;          // cuelga de un BSOrderedNode: las formas de ese modelo van en el orden del fichero
    // Se ordena por su centro y no por el de su modelo: las lunas, y los vidrios de un aparato que lleva varios (el de química)
    bool alone = false;
    float center[3] = {0, 0, 0};   // solo si alone
    // Trozos sueltos de un cristal (los tubos de una gradilla, los globos de un ramo), para pintarlos de lejos a cerca. Los índices
    // van seguidos por trozos. Vacío: es de una pieza
    struct Part { uint32_t first = 0, count = 0; float center[3] = {0, 0, 0}; };
    std::vector<Part> parts;
    // Una sombra pintada en el suelo o en la pared: sin luz, sin textura y sin sumar. Va debajo de todo lo demás
    bool paintedShadow() const { return alphaBlend && unlit && diffuse.empty() && blendDst != 0 && !pane; }
    int parentNode = -1;           // nodo que la contiene (índice en NifModel::nodes), para colgar piezas rígidas
    int block = -1;                // bloque del fichero (para los efectos, nif_fx.h)
    // Superficies sin luz: se desvanecen según el ángulo con que se miran. Coseno donde empieza y donde acaba, y
    // opacidad en cada extremo (BSShaderNoLightingProperty). Solo si hasFalloff.
    bool hasFalloff = false;
    float falloff[4] = {1, 0, 1, 1};
    bool tinted = false;           // sin luz, con el color de su material ya puesto en los de sus vértices
    bool externalEmit = false;     // su color lo pone la referencia (XEMI): una lámpara o la luz de fuera
    bool hair = false;             // pelo, cejas o barba de un personaje (actor.cpp): se pinta en dos pasos, núcleo y bordes
    bool startsHidden = false;     // la esconde un NiVisController al empezar (el cartón de balines, que solo sale al recargar)
    std::string name;              // nombre del bloque (las animaciones pueden mover la forma directamente)
    NifXform local;                // su transformación respecto al nodo padre
    // Flags de BSShaderPPLightingProperty (-1 si no tiene). Bit 3 (0x8): usa el alfa de los colores de vértice.
    int64_t shaderFlags = -1;
    // Calca (Decal_Single_Pass y Dynamic_Decal_Single_Pass): mugre, bordes de carretera, papeles... pegados a otra superficie, muchas
    // veces justo a su misma altura. Se pinta un poco por delante en profundidad (android/decal_gl.h); si no, las dos se pelean
    bool decal() const { return shaderFlags >= 0 && (shaderFlags & 0x0C000000); }
    int shaderType = -1;           // tipo de BSShaderPPLightingProperty (1 normal, 14 piel...)
    bool mirrored = false;         // la transformación de sus nodos es un espejo: se dio la vuelta a los triángulos
    std::string propertyTypes;     // diagnóstico: tipos de las propiedades, separados por comas
    // Solo en mallas con esqueleto: posiciones y normales sin transformar (espacio de la malla) y la piel.
    // positions/normals llevan la pose en la que vienen guardadas, que sirve si no se anima.
    bool skinned = false;
    std::vector<float> rawPositions, rawNormals;
    NifSkin skin;
};

// Un cristal de más trozos se pinta de una vez: serían demasiadas llamadas
constexpr int kMostGlassParts = 24;
// Distancia al cuadrado del ojo al centro de un trozo. m: matriz de la forma, por columnas
inline float glassFar2(const NifShape::Part& p, const float m[16], const float eye[3]) {
    float d2 = 0;
    for (int r = 0; r < 3; ++r) {
        const float d = m[r] * p.center[0] + m[4 + r] * p.center[1] + m[8 + r] * p.center[2] + m[12 + r] - eye[r];
        d2 += d * d;
    }
    return d2;
}
inline float glassFar2(const float center[3], const float m[16], const float eye[3]) {
    NifShape::Part p;
    for (int k = 0; k < 3; ++k) p.center[k] = center[k];
    return glassFar2(p, m, eye);
}
// Al cargar una forma con mezcla: si es una luna de color, y sus trozos sueltos (NifShape::pane, parts)
void finishGlass(NifShape& s);

// Cuerpos rígidos y articulaciones que trae un esqueleto para la física de la caída (bloques bhk*). Ya en unidades
// del juego y en los ejes de su hueso.
struct NifCapsule {
    float a[3] = {0, 0, 0}, b[3] = {0, 0, 0};  // extremos (iguales: una esfera)
    float r = 1;
};
struct NifRigidBody {
    int node = -1;       // índice en NifModel::nodes
    float mass = 1;
    std::vector<NifCapsule> shapes;
};
struct NifJoint {
    int child = -1, parent = -1;  // índices en NifRagdoll::bodies
    bool hinge = false;           // bisagra (codo, rodilla); si no, rótula con giro limitado
    // Ejes en cada cuerpo (0: hijo, 1: padre). Bisagra: main = eje de giro, side = de donde se mide el ángulo.
    // Rótula: main = eje del hueso (torsión), side = normal del plano.
    float main[2][3] = {}, side[2][3] = {}, pivot[2][3] = {};
    float minAngle = 0, maxAngle = 0;   // bisagra: ángulo; rótula: torsión (radianes)
    float cone = 0, planeMin = 0, planeMax = 0;  // solo rótula
};
struct NifRagdoll {
    std::vector<NifRigidBody> bodies;
    std::vector<NifJoint> joints;
};

// Índice del mapa de brillo de una forma en una lista de texturas (-1: no tiene o no está)
// La luz propia de una forma, para sumarla en lineal: el juego la suma en gamma, y la que pasa de 1 (los neones) da más de lo que dice
inline float brightEmissive(float e) { return e > 1 ? std::pow(e, 2.2f) : e; }
inline int glowTexture(const std::vector<std::string>& textures, const NifShape& s) {
    if (s.glow.empty()) return -1;
    for (size_t i = 0; i < textures.size(); ++i)
        if (textures[i] == s.glow) return int(i);
    return -1;
}
// Lo mismo con el de relieve
inline int reliefTexture(const std::vector<std::string>& textures, const NifShape& s) {
    if (s.relief.empty()) return -1;
    for (size_t i = 0; i < textures.size(); ++i)
        if (textures[i] == s.relief) return int(i);
    return -1;
}
// Los añade a la lista si hace falta. Lo llama quien monta la lista de texturas de unos modelos.
inline void addMapTextures(std::vector<std::string>& textures, const NifShape& s) {
    if (!s.glow.empty() && glowTexture(textures, s) < 0) textures.push_back(s.glow);
    if (!s.relief.empty() && reliefTexture(textures, s) < 0) textures.push_back(s.relief);
}
// Una textura de relieve: no lleva color, así que se sube sin corregir la gamma
inline bool isReliefPath(const std::string& path) {
    return path.size() > 6 && path.compare(path.size() - 6, 6, "_n.dds") == 0;
}
// Gira unas tangentes con una transformación (la misma que lleve a las normales). in y out pueden ser el mismo.
void turnTangents(const NifXform& x, const std::vector<int8_t>& in, std::vector<int8_t>& out);

struct NifModel;
// Mallas de colisión de Havok de un modelo fijo (paredes, suelos), en el espacio del modelo y en unidades del juego: 9
// números por triángulo. El juego todavía choca con lo que se pinta (world/collision.h); con esto las herramientas de PC lo
// comparan con el nivel original, y el juego saca de aquí nifFooting. Solo lo que frena al jugador; skipped cuenta las formas que no se saben leer.
bool loadNifCollision(const uint8_t* data, size_t size, const NifModel& model, std::vector<float>& tris,
                      std::map<std::string, int>* skipped = nullptr);

// Las formas sin ninguna propiedad de sombreado (BSShader...) no se cargan: el original no tiene con qué pintarlas. Son restos
// de quien hizo el modelo (el volumen que dispara un cepo o un hilo, huesos, emisores, guías) y salían como cajas lisas. Las
// que no traen ninguna propiedad son del LOD del terreno, que toma su textura del fichero (buildLodBlock): esas sí.
// Las herramientas de PC lo ponen para contarlas (f3info cajas)
extern bool nifKeepUnshaded;

struct NifFx;  // efectos del modelo (src/data/nif_fx.h)

struct NifModel {
    std::shared_ptr<const NifFx> fx;            // solo en los objetos de las celdas que los traen (cell.cpp)
    std::shared_ptr<const NifRagdoll> ragdoll;  // solo en los esqueletos cargados con ActorBuilder (loadNifRagdoll)
    float looseMass = 0;  // masa de su cuerpo si se mueve con la física (se puede agarrar); solo en las celdas (cell.cpp)
    float heaviest = 0;   // la de su pieza más pesada: un esqueleto son muchas ligeras; un coche, una de 800
    // Lo que frena en el original y lo que no (nifFooting), solo en los objetos de las celdas. soft: no choca con nada, como las piedras
    // pequeñas, los cables y las plantas; se atraviesa andando. floor: dónde se pisa, 9 números por triángulo; hay suelos que no se
    // pintan (las plataformas de los puentes de Anchorage, entre los barrotes de una reja)
    bool soft = false;
    // walls: dónde frena, solo en los modelos de barrier(), que se pintan con huecos por los que cabía el jugador
    std::vector<float> floor, walls;
    std::vector<NifStageSpot> stages;  // solo en los objetos de las celdas que se rompen (cell.cpp)
    std::vector<NifShape> shapes;
    size_t skippedEditorMarkers = 0;  // nodos EditorMarker descartados
    size_t skippedRefraction = 0;  // formas que solo deforman lo de detrás (kShaderRefraction), descartadas
    size_t skippedUnshaded = 0;  // formas sin sombreador, descartadas (nifKeepUnshaded)
    size_t skippedSkinned = 0;  // formas con esqueleto (se pintan quietas, en pose de reposo)
    std::vector<NifNode> nodes;  // todos los nodos recorridos, en orden (el padre antes que el hijo)
    int findNode(const std::string& name) const;  // sin distinguir mayúsculas, -1 si no está
};

// Primer fotograma de una animación .kf: transformación local de cada nodo animado (por nombre en minúsculas).
// Los componentes que la animación no toca quedan marcados como ausentes.
struct KfKey {
    bool hasT = false, hasR = false, hasS = false;
    float t[3] = {0, 0, 0};
    float q[4] = {1, 0, 0, 0};  // w, x, y, z
    float s = 1;
    int prio = 0;  // prioridad de la pista de la que sale (KfAnim::sample)
};
// Animación .kf completa (primera secuencia): pistas por nodo, con B-splines comprimidas o claves.
struct KfTrack {
    std::string node;  // en minúsculas
    int priority = 0;  // prioridad del bloque controlado (0-255): por hueso gana la más alta (animación por capas)
    KfKey base;        // valores fijos del interpolador
    int nCp = 0;
    float start = 0, stop = 0;
    std::vector<float> cT, cR, cS;  // puntos de control (3, 4 y 1 componentes)
    std::vector<float> rTime, rVal, tTime, tVal, sTime, sVal;  // claves con tiempo
    std::vector<float> eTime[3], eVal[3];  // rotación por ejes X, Y, Z (radianes), si viene así
};
// Cuándo se ve un nodo, con todo lo que cuelga de él, mientras corre una secuencia (NiVisController). Va a saltos: no se funde
struct KfVis {
    std::string node;  // en minúsculas
    std::vector<float> times;
    std::vector<uint8_t> values;  // 0: escondido
    bool seen(float t) const;
};
// Valor de una pista en el instante t de sus claves
void sampleKfTrack(const KfTrack& track, float t, KfKey& out);
struct KfAnim {
    float duration = 0;
    float start = 0;   // tiempo de inicio de la secuencia (las claves van en ese tiempo)
    float loopStart = -1, loopStop = -1;  // tramo que se repite (marcas StartLoop y EndLoop), -1 si no las trae
    int cycle = 2;     // al llegar al final: 0 vuelve a empezar (no se acaba sola), 1 va y viene, 2 se queda ahí
    std::vector<KfTrack> tracks;
    std::vector<KfVis> vis;  // solo la miran los objetos (hideShapes)
    // Marcas de texto (NiTextKeyExtraData) tal como vienen, con su tiempo desde el principio: "Sound: ...", "Hit"...
    std::vector<std::pair<float, std::string>> textKeys;
    void sample(float t, std::map<std::string, KfKey>& out) const;  // t en segundos desde el principio
};
bool loadKf(const uint8_t* data, size_t size, KfAnim& anim, std::string* error = nullptr);
// Secuencias de animación que trae un modelo dentro (NiControllerManager): puertas, trampas, activadores...
struct NifSequence {
    std::string name;  // "Open", "Close"... tal como viene
    KfAnim anim;
};
struct NifSequences {
    std::vector<NifSequence> sequences;
    std::vector<NifSequence> still;  // sin nodos que se muevan ni se escondan (solo luces y materiales): cuentan lo que duran
    const NifSequence* find(const std::string& name) const;  // sin distinguir mayúsculas
    const NifSequence* mover(const std::string& name) const;  // la que mueve algo; las que solo esconden piezas no abren nada
    bool hides = false;              // alguna esconde o enseña piezas (KfAnim::vis)
    const NifSequence* findAny(const std::string& name) const;  // también entre las de still
};
// Marcas de un mueble (BSFurnitureMarker): por dónde se entra y hacia dónde se mira, en el espacio del modelo
struct FurnitureMarker { float offset[3]; float heading; int id; };
bool loadFurnitureMarkers(const uint8_t* data, size_t size, std::vector<FurnitureMarker>& out);
bool loadNifSequences(const uint8_t* data, size_t size, NifSequences& out, std::string* error = nullptr);
bool loadKfFirstFrame(const uint8_t* data, size_t size, std::map<std::string, KfKey>& out, std::string* error = nullptr);

// Ajuste que se calcula con el primer fotograma y se aplica igual a todos: apoya los pies en el suelo y orienta
// el cuerpo como en el reposo.
struct PoseFix {
    bool valid = false;
    float dz = 0, yaw = 0;
    float pivot[2] = {0, 0}, target[2] = {0, 0};
};

// Mundo de cada nodo del esqueleto con la pose aplicada (mismo orden que skel.nodes)
void poseSkeleton(const NifModel& skel, const std::map<std::string, KfKey>& pose, std::vector<NifXform>& world,
                  PoseFix* fix = nullptr);

// Deforma las mallas con esqueleto de un modelo según la pose de los huesos (mundo de cada hueso por nombre,
// en el espacio de la raíz del esqueleto). Las formas sin piel no cambian. Huesos que falten: se usan los
// del propio fichero.
using BonePoseFn = bool (*)(const void* ctx, const std::string& bone, NifXform& world);
void poseSkinnedShapes(NifModel& model, BonePoseFn pose, const void* ctx);

// ignoreRoot: sin la transformación del nodo raíz, como hace el juego con los objetos que coloca en una celda (su
// referencia manda). Las piezas de la cabeza (ojos, boca, pelo) sí la necesitan: se cuelgan del hueso de la cabeza.
bool loadNif(const uint8_t* data, size_t size, NifModel& out, std::string* error = nullptr, bool ignoreRoot = false,
             int stage = 0);  // stage: etapa de rotura en la que se ve (los restos de un autobús solo salen de la 3 a la 6)

// Piezas rígidas animadas (puertas, engranajes...): con una pose de los nodos (por nombre en minúsculas), lo que se
// mueve cada forma respecto a como viene guardada (delta * posición guardada = posición animada). Una por forma.
void poseRigidShapes(const NifModel& model, const std::map<std::string, KfKey>& pose, std::vector<NifXform>& delta);

// Física de la caída de un esqueleto. skel: el mismo fichero ya leído con loadNif (los huesos se buscan por nombre).
// false si no trae cuerpos con articulaciones. skipped: tipos de forma o de articulación que no se saben leer.
bool loadNifRagdoll(const uint8_t* data, size_t size, const NifModel& skel, NifRagdoll& out,
                    std::map<std::string, int>* skipped = nullptr);

// Postura guardada de un objeto con varios cuerpos (XRGD de su referencia): los esqueletos tirados, el asa de un cubo, los
// osos de peluche... Un hueso por cuerpo, en el orden en que salen en el árbol.
struct PlacedBone {
    int depth = 0;                 // cuántos cuerpos tiene por encima (0: suelto)
    float t[3] = {0, 0, 0}, rot[3] = {0, 0, 0};  // respecto a su nodo padre; ángulos como los de una referencia
};
// Nodos del modelo que llevan un cuerpo de la física, en el orden del árbol (índices en NifModel::nodes)
std::vector<int> nifBodyNodes(const uint8_t* data, size_t size, const NifModel& model);
// Deja las formas y los nodos del modelo en esa postura. false (y no toca nada) si no es de este modelo.
bool applyPlacedPose(NifModel& model, const std::vector<int>& bodyNodes, const std::vector<PlacedBone>& pose);

// Lo mismo para el esqueleto de un personaje que la trae ya muerto: world, cada nodo respecto a la referencia. biped es el giro
// de lo que cuelga el primer cuerpo (XRGB). false (y no toca nada) si no es de este esqueleto.
bool placedSkeleton(const NifModel& skeleton, const std::vector<PlacedBone>& pose, const float biped[3], std::vector<NifXform>& world);

// Masa de los cuerpos de un objeto que se mueve con la física. 0: está fijo, lo mueve una animación o no trae cuerpo
float nifLooseMass(const uint8_t* data, size_t size, float* heaviest = nullptr);
void nifFooting(const uint8_t* data, size_t size, NifModel& model, bool walls = false);  // rellena soft, floor y, si se pide, walls

// Las piezas que no se ven en el instante t (el de las claves) de una secuencia del modelo, con escala 0 en delta: así no las pinta nadie
// y CollisionWorld::poseShapes las quita de en medio. anim nullptr: en reposo, antes de que nadie ponga una. Devuelve si esconde alguna
bool hideShapes(const NifModel& model, const NifSequences& seqs, const KfAnim* anim, float t, std::vector<NifXform>& delta);

// Tabla de bloques de un NIF, para los lectores que van aparte (efectos: src/data/nif_fx.h)
struct NifBlocks {
    std::vector<std::string> typeNames, strings;
    std::vector<uint16_t> blockType;
    std::vector<uint32_t> blockSize;
    std::vector<size_t> blockStart;
};
bool readNifBlocks(const uint8_t* data, size_t size, NifBlocks& out, std::string* error = nullptr);

// Movimiento propio de un nodo (bloque NiTransformInterpolator), y su valor en un instante de sus claves
bool loadNifTransformTrack(const uint8_t* data, const NifBlocks& h, uint32_t block, KfTrack& out);

// Diagnóstico: volcado hexadecimal de los bloques de un tipo (o de todos si type está vacío)
bool dumpNifBlocks(const uint8_t* data, size_t size, const std::string& type, std::string& out);

}  // namespace f3
