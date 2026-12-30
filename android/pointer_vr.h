// El láser de los menús cuando se juega sin mandos: el rayo que sale de los dedos, el punto donde toca y el borde de lo que
// señala. Las cuentas son de world/menu_pointer.h; aquí solo se pinta, encima del menú y en el espacio STAGE.
#pragma once
#include <GLES3/gl3.h>

#include <vector>

#include "world/menu_pointer.h"

class PointerVr {
public:
    f3::MenuPointer pointer;
    // Lo que se ve en este fotograma. from: de dónde sale el rayo; eye: la cabeza; rgb: color del visor (sRGB, 0 a 255)
    void show(const f3::MenuPointer::Out& o, const f3::MenuPointer::Panel& p, const float from[3], const float eye[3], const float rgb[3]);
    void hide() { count_ = 0; }
    // viewProj: proyección · vista del ojo
    void draw(const float viewProj[16]) const;

private:
    bool init();
    std::vector<float> verts_;
    GLuint program_ = 0, vao_ = 0, vbo_ = 0;
    GLint uMvp_ = -1;
    GLsizei count_ = 0;
    bool tried_ = false;
};
