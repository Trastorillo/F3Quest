// Los dos ojos de una vez (GL_OVR_multiview2): el mundo se manda a la gráfica una sola vez, visto desde el ojo izquierdo, y
// ella pinta cada triángulo en las dos imágenes. También el suavizado de bordes (MSAA) y el búfer de profundidad.
//
// El programa que pinta en los ojos pasa su vértice por TO_EYE: del recorte del ojo izquierdo al del que toca. Lo que le
// falta (la distancia entre ojos) va en la columna que se multiplica por 1, así que no se pierde precisión. EYE_OF y FOV_OF:
// la posición y el ángulo del ojo que toca, a partir de los del izquierdo.
//
// El fichero sin_multivista fuerza el modo de compatibilidad por ojo.
// Todo en el hilo de GL. El bloque Stereo va siempre en el punto 0; los demás bloques, en otro.
#pragma once
#include <GLES3/gl3.h>

#include <string>

#include "frustum.h"
#include "eye_resolve.h"
#include "multiview_depth.h"

namespace f3x {

// Lo que ve cualquiera de los dos ojos
struct EyesFrustum {
    Frustum left, right;
    bool two;
    bool sphere(const float* c, float r) const { return left.sphere(c, r) || (two && right.sphere(c, r)); }
};

class Stereo {
public:
    static Stereo& get();

    // Con el contexto puesto y antes de compilar nada. color: una imagen de dos capas de width x height, para probar
    void init(bool wanted, GLuint color, int width, int height);
    bool enableEyeResolve(int width, int height, GLenum format);
    bool enableMultiviewDepth(GLuint color, int width, int height);
    bool fits(GLuint color);  // si se puede pintar en una imagen más pequeña, con la profundidad de la grande
    bool multiviewDepth() const { return mvFbo_ != 0 && !resolveFailed_; }
    bool explicitResolve() const { return resolve_.samples() > 1 && !resolveFailed_; }
    bool on() const { return on_; }
    int passes() const { return on_ ? 1 : 2; }  // cuántas veces se pinta el mundo por fotograma
    int maxSamples() const { return maxSamples_; }
    // Lo que pasa por FAR_EYE (prueba de PORT DEV, far_test.h): flat, sin diferencia entre ojos; oneEye, solo en el izquierdo
    void distant(bool flat, bool oneEye) { flat_ = flat, oneEye_ = oneEye; }


    // Cada fotograma, antes de pintar. Matrices en columnas; at: los ojos en el mundo del juego
    void frame(const float projection[2][16], const float view[2][16], const float at[2][3]);
    // De una matriz hasta el recorte del ojo izquierdo, la del derecho
    void right(const float left[16], float out[16]) const;
    EyesFrustum frustum(const float left[16]) const;

    // Programa de vértices para pintar en los ojos: añade TO_EYE, EYE_OF, FOV_OF y, para lo lejano y el cielo, FAR_EYE y SKY_EYE
    std::string vs(const std::string& src) const;

    // Donde se pinta. eye: solo cuenta sin la extensión. samples: 0 o 1, sin suavizado
    void bind(GLuint color, int eye, int samples);
    void cleared();  // justo después de borrarlo
    // Al acabar: la profundidad no hace falta guardarla en memoria, salvo que se vaya a leer
    void finish(bool keepDepth);
    bool depthPair() const { return multiviewDepth(); }  // depth() trae las dos muestras (multiview_depth.h)
    GLuint depth() const { return multiviewDepth() ? mvDepth_.texture() : depth_; }  // de dos capas

private:
    bool attach(GLuint color, int samples);

    MultiviewDepth mvDepth_;
    GLuint mvFbo_ = 0;
    EyeResolve resolve_;
    bool resolveFailed_ = false, resolving_ = false;
    bool on_ = false, flat_ = false, oneEye_ = false;
    int maxSamples_ = 1, bad_ = 0;
    GLuint fbo_ = 0, depth_ = 0, ubo_ = 0;
    double fix_[2][16];
};

}  // namespace f3x
