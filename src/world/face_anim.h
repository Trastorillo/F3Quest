// Gestos de la cara: labios al hablar, parpadeo y pequeños movimientos en reposo.
//
// Las piezas de la cabeza (cabeza, boca, dientes, lengua, cejas, barba, ojos) traen al lado un .tri con sus
// "morphs" de expresión. Formato según las notas públicas de FaceGen (FRTRI003):
//
//   cabecera de 64 bytes: "FRTRI003", nº de vértices, de triángulos, de cuadriláteros, dos reservados, nº de UV,
//   opciones (bit 0: trae UV), nº de morphs diferenciales, nº de morphs "de modificador", nº de vértices de
//   modificador, y relleno.
//   Vértices ((nº + nº de modificador) × 3 float), triángulos (× 3 int32), cuadriláteros (× 4 int32); si trae UV:
//   UV (× 2 float) y sus triángulos y cuadriláteros. Morphs diferenciales: nombre (uint32 longitud + texto),
//   escala (float) y, por vértice, x y z en int16 (desplazamiento = escala · delta). Morphs de modificador:
//   nombre, nº de índices e índices de vértice; cada índice va a parar, en orden, al siguiente vértice de
//   modificador (posición absoluta). Así van el parpadeo de la cabeza y la mirada de los ojos.
//
// Los labios: los .lip del juego (al lado de cada frase) son un formato comprimido sin documentación pública, así
// que la boca se mueve con la envolvente de la propia voz (volumen y lo "siseante" de cada trozo).
#pragma once
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace f3 {

class GameData;
struct Egm;
struct FaceGenCoords;
namespace audio { struct Pcm; }

// Los morphs que se usan (por nombre en el .tri)
enum FaceMorph {
    kFmAah, kFmBigAah, kFmOh, kFmOohQ, kFmEe, kFmEh, kFmBMP, kFmFV, kFmI, kFmW,
    kFmBlinkLeft, kFmBlinkRight, kFmBrowUpLeft, kFmBrowUpRight, kFmBrowInLeft, kFmBrowInRight,
    kFmHappy, kFmSquintLeft, kFmSquintRight, kFmLookLeft, kFmLookRight, kFmLookUp, kFmLookDown,
    kFaceMorphs
};
const char* faceMorphName(int m);

struct Tri {
    uint32_t nv = 0, nmv = 0;
    std::vector<float> verts;  // (nv + nmv) × 3
    struct Morph {
        std::string name;
        float scale = 0;
        std::vector<int16_t> d;  // nv × 3
    };
    std::vector<Morph> morphs;
    struct Modifier {
        std::string name;
        std::vector<uint32_t> idx;  // vértice i -> vértice de modificador (first + i)
        uint32_t first = 0;
    };
    std::vector<Modifier> mods;
    bool load(const uint8_t* data, size_t size);
};

// Deltas de una forma de un modelo montado, en el mismo espacio que lo que se sube a la GPU
struct FaceShapeRig {
    int shape = -1;            // índice de la forma en el modelo
    std::vector<float> base;   // posiciones sin gesto (nv × 3)
    std::vector<uint32_t> idx[kFaceMorphs];  // vértices que mueve cada morph
    std::vector<float> d[kFaceMorphs];       // y cuánto (× 3)
    bool empty() const;
};
struct FaceRig {
    std::vector<FaceShapeRig> shapes;
};

// Morphs de una pieza (el .tri al lado de model, si lo hay) para una forma de nv vértices, en el espacio de los
// datos de la forma. egm/c (opcionales): la cara ya aplicada, para que los destinos absolutos de los
// modificadores (parpadeo) caigan sobre la cara deformada.
bool faceMorphsFor(const GameData& gd, const std::string& model, uint32_t nv, const Egm* egm, const FaceGenCoords* c,
                   FaceShapeRig& out);

// Rigs por clave de modelo (la de ActorBuilder). Seguro entre hilos: se llenan en el hilo de carga.
class FaceRigs {
public:
    static FaceRigs& get();
    void put(const std::string& key, std::shared_ptr<const FaceRig> rig);
    std::shared_ptr<const FaceRig> find(const std::string& key) const;
    void clear();

private:
    mutable std::mutex mu_;
    struct Entry { std::shared_ptr<const FaceRig> rig; uint64_t used = 0; };
    mutable std::map<std::string, Entry> rigs_;
    mutable uint64_t clock_ = 0;
};

// Pesos de los gestos de cada personaje a lo largo del tiempo
class FaceAnimator {
public:
    static FaceAnimator& get();
    // Una frase: la envolvente de la voz mueve los labios de ref mientras suena
    void speak(uint32_t ref, const audio::Pcm& pcm);
    void stopSpeaking(uint32_t ref);
    void update(float dt);
    // Pesos (0..1) de ref ahora mismo (parpadeo y reposo aunque no hable). true si habla.
    bool weights(uint32_t ref, float out[kFaceMorphs]);
    bool speaking(uint32_t ref) const;

    // Envolvente de una voz (por trozos de 1/30 s): apertura (0..1) y "siseo" (0..1)
    static void envelope(const audio::Pcm& pcm, std::vector<float>& open, std::vector<float>& hiss);
    static constexpr float kFrame = 1.0f / 30.0f;

private:
    struct Speech {
        std::vector<float> open, hiss;
        float t = 0;
    };
    struct Idle {
        float blinkIn = 1, blinkT = -1;  // segundos hasta el siguiente parpadeo; tiempo dentro del actual
        float phase = 0;
        float lookX = 0, lookY = 0, lookToX = 0, lookToY = 0, lookIn = 1;
    };
    mutable std::mutex mu_;
    std::map<uint32_t, Speech> speech_;
    std::map<uint32_t, Idle> idle_;
    float time_ = 0;
    uint32_t seed_ = 12345;
    float rnd();
};

}  // namespace f3
