// Lo que va pegado a otra superficie se pinta un poco por delante en profundidad. No se mueve de sitio ni se ve a través de nada: a
// 100 m son unos centímetros. Es estado de OpenGL, así que vale para cualquier programa (de cerca, de lejos, reflejo) y para los dos ojos
#pragma once
#include <GLES3/gl3.h>

namespace fxgl {

class DepthNudge {
public:
    // Las calcas de los modelos (NifShape::decal). Solo se cambia el estado al pasar de una forma normal a una calca o al revés
    void decal(bool on) {
        if (on == on_) return;
        on_ = on;
        if (on) glEnable(GL_POLYGON_OFFSET_FILL), glPolygonOffset(-1.0f, -4.0f);
        else glDisable(GL_POLYGON_OFFSET_FILL);
    }
    ~DepthNudge() { decal(false); }

    // Las marcas de disparo, la sangre y las sombras blandas, que caen también encima de las calcas
    static void marks(bool on) {
        if (on) glEnable(GL_POLYGON_OFFSET_FILL), glPolygonOffset(-2.0f, -8.0f);
        else glDisable(GL_POLYGON_OFFSET_FILL);
    }

private:
    bool on_ = false;
};

}  // namespace fxgl
