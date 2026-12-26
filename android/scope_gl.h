// La mira telescópica: lo que se ve por ella se pinta aparte, en una imagen pequeña, y se pone en su lente de atrás.
// Las cuentas (dónde está la lente, cuánto aumenta y cuándo hay un ojo puesto) son de world/vr_hands.h.
#pragma once
#include <GLES3/gl3.h>

namespace f3x {

class ScopeView {
public:
    static constexpr int kSize = 640;
    // La imagen. bind() deja puesto donde se pinta (las dos capas a la vez con multivista) y borrado; false si no puede
    bool bind(GLenum format, const float clear[3]);
    void finish();
    // La lente en un ojo, después del mundo. right y up: los de la cámara con la que se ha pintado, para que quede derecha
    void drawLens(const float worldToClip[16], const float at[3], const float right[3], const float up[3], float radius);

private:
    GLuint color_ = 0, depth_ = 0, fbo_ = 0, prog_ = 0, vao_ = 0;
    GLint uMvp_ = -1, uAt_ = -1, uRight_ = -1, uUp_ = -1;
    bool bad_ = false;
};

}  // namespace f3x
