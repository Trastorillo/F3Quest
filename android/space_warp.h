// SpaceWarp (XR_FB_space_warp): el juego pinta la mitad de los fotogramas y las gafas calculan los de en medio. Para eso
// hay que darles, en pequeño, la profundidad y lo que se ha movido cada punto desde el fotograma anterior.
//
// Lo quieto no se vuelve a dibujar: su movimiento es el de la cámara y sale de la profundidad ya pintada. Solo se dibuja
// otra vez, encima, lo que se mueve por su cuenta: personajes, manos, armas, puertas y los rótulos fijos a la vista. Cada
// uno se apunta (add...) donde se pinta, con una clave que lo reconoce de un fotograma a otro.
//
// Las matrices, en columnas. Todo en el hilo de GL.
#pragma once
#include <GLES3/gl3.h>
#include <jni.h>
#define XR_USE_PLATFORM_ANDROID
#define XR_USE_GRAPHICS_API_OPENGL_ES
#include <EGL/egl.h>
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>

#include <cstdint>
#include <unordered_map>
#include <vector>

namespace f3x {

inline uint64_t warpKey(const void* owner, size_t item, int shape) {
    return (uint64_t(reinterpret_cast<uintptr_t>(owner)) * 0x9E3779B97F4A7C15ull) ^ (uint64_t(item) << 12) ^ uint64_t(uint32_t(shape));
}

class SpaceWarp {
public:
    static SpaceWarp& get();

    // Con la sesión creada. width, height: los de la imagen de cada ojo. false: estas gafas no lo tienen
    bool init(XrInstance instance, XrSystemId system, XrSession session, const std::vector<int64_t>& formats, int width, int height);
    bool ready() const { return ready_; }

    // Al empezar a pintar un fotograma. on: si este va con SpaceWarp. worldToStage: del mundo del juego al espacio de la capa
    void frame(bool on, const float worldToStage[16]);
    bool on() const { return on_; }  // este fotograma va con SpaceWarp
    // Va subido a algo que se mueve (el Vertibird): lo que esté dentro de esa caja se mueve con él, y no con el mundo. A decir en cada
    // fotograma, después de frame. craft: del aparato al mundo del juego; lo, hi: la caja, en el aparato
    void ride(const float craft[16], const float lo[3], const float hi[3]);

    // Dónde está cada ojo en este fotograma. view: del espacio de la capa al ojo
    void place(int eye, const float projection[16], const float view[16], float nearZ, float farZ);
    // Entre begin y end se pinta la escena y se apunta lo que se mueve. both: los dos ojos de una vez (stereo.h), con las
    // matrices del izquierdo
    void begin(int eye, bool both);
    // Con la escena ya pintada. depth: su profundidad, de dos capas; x, y, w, h: el trozo que se ha pintado
    void end(GLuint depth, int x, int y, int w, int h);
    bool recording() const { return eye_ >= 0; }

    // Un objeto rígido que normalmente está quieto: si se ha movido, dónde estaba en el fotograma anterior (y hay que
    // apuntarlo); si no, nullptr
    const float* moved(uint64_t key, const float model[16]);
    // Una forma en el mundo del juego. bones: su paleta (3 filas de 4 por hueso), o nullptr. was: lo que ha dicho moved.
    // alphaRef >= 0: recorta con tex. wide: con el borde ensanchado (las manos), porque al andar van muy distintas del fondo y el
    // trozo de borde que no llega al centro de un punto de esta imagen, cuatro veces más pequeña, se iría con él
    void addWorld(uint64_t key, GLuint vao, GLsizei count, const float model[16], const std::vector<float>* bones, bool doubleSided,
                  const float* was = nullptr, GLuint tex = 0, float alphaRef = -1, bool wide = false);
    // Un rótulo pintado encima de todo, con su matriz hasta el recorte. También ensanchado
    enum class Uv { kAttribute1 = 1, kAttribute2 = 2, kPosZw = 3 };
    void addLabel(uint64_t key, GLuint vao, GLsizei count, const float mvp[16], GLuint tex, Uv uv);

    // Lo que acompaña a la capa de cada ojo en xrEndFrame
    void attach(XrCompositionLayerProjectionView views[2]);

private:
    struct Chain {
        XrSwapchain handle = XR_NULL_HANDLE;
        std::vector<GLuint> images;
    };
    struct Eye {
        Chain motion, depth;
        double clip[16], prevClip[16];    // capa -> recorte, este fotograma y el anterior
        double world[16], prevWorld[16];  // mundo del juego -> recorte
        bool drawn = false;
        float nearZ = 0.05f, farZ = 400;
    };
    struct Item {
        unsigned frame = 0;
        bool known = false;  // estaba también en el fotograma anterior
        float now[16], before[16];
        std::vector<float> bones, bonesBefore;
    };
    struct Label {
        unsigned frame[2] = {0, 0};
        bool known[2] = {false, false};
        float now[2][16], before[2][16];
    };
    struct Draw {
        const Item* item = nullptr;  // o un rótulo
        const Label* label = nullptr;
        GLuint vao = 0, tex = 0;
        GLsizei count = 0;
        bool doubleSided = false, wide = false;
        float alphaRef = -1;
        int uv = 2;
    };
    bool chain(Chain& c, int64_t format, XrSwapchainUsageFlags usage);
    GLuint program(const char* vs, const char* fs);
    int acquire(Chain& c);
    void write(int eye);
    void still(const Eye& e, int eye);
    void moving(const Eye& e, int eye);
    void forget();

    XrSession session_ = XR_NULL_HANDLE;
    bool ready_ = false, on_ = false, before_ = false;
    int width_ = 0, height_ = 0, eye_ = -1;
    bool both_ = false;
    GLuint sceneDepth_ = 0;
    int rect_[4] = {0, 0, 0, 0};
    unsigned frame_ = 1;
    Eye eyes_[2];
    double craft_[16], prevCraft_[16];
    float box_[2][3];
    unsigned rode_ = 0;   // el último fotograma subido
    bool riding_ = false, inside_ = false;  // subido en este, y también en el anterior
    int mode_ = 0;        // debug.f3q.warp: 1, con el avance del aparato en la capa, como antes; 2, sin la caja; 3, las dos
    double stage_[16], prevStage_[16], delta_[16];  // delta: de la capa de este fotograma a la del anterior
    std::unordered_map<uint64_t, Item> items_, rigid_;
    std::unordered_map<uint64_t, Label> labels_;
    std::vector<Draw> draws_;
    std::vector<float> bones_;
    GLuint fbo_ = 0, empty_ = 0, ubo_ = 0, stillProg_ = 0, moveProg_ = 0;
    GLint uBack_ = -1, uSize_ = -1, uFrom_ = -1, uNow_ = -1, uBefore_ = -1, uSkinned_ = -1, uUv_ = -1, uAlpha_ = -1, uFlat_ = -1, uPair_ = -1, uShift_ = -1, uSpread_ = -1, uInside_ = -1, uCraft_ = -1, uCraftBack_ = -1, uLow_ = -1, uTop_ = -1;
    GLint align_ = 256;
    XrCompositionLayerSpaceWarpInfoFB info_[2];
};

}  // namespace f3x
