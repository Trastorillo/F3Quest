// Una forma de un modelo en la GPU (interiores, cuerpo del jugador y referencias sueltas)
#pragma once
#include <GLES3/gl3.h>

#include "decal_gl.h"
#include "fx_gl.h"
#include "mirror_gl.h"

struct GpuShape {
    GLuint vao = 0, vbo = 0, ibo = 0;
    GLsizei count = 0;
    int texture = -1;
    int glow = -1;           // mapa de brillo: qué parte emite su luz propia (-1: toda la forma)
    int relief = -1;         // mapa de relieve (-1: lisa) y lo cerrado que es su brillo
    float gloss = 0;
    fxgl::ShapeMirror mirror;
    bool hasColors = false;
    bool blend = false;
    bool cut = false;        // con mezcla, pero maciza: escribe profundidad (NifShape::cutSolid)
    bool painted = false;    // sombra pintada (NifShape::paintedShadow)
    bool glass = false;      // cristal con luz (NifShape::glass): primero sus caras de detrás y luego las de delante
    bool hair = false;       // pelo, cejas, barba: con mezcla, pero su núcleo escribe profundidad (kHairCore, src/data/nif.h)
    GLenum src = GL_SRC_ALPHA, dst = GL_ONE_MINUS_SRC_ALPHA;
    float alphaRef = -1;     // < 0: sin recorte
    bool decal = false;      // pegada a otra superficie (NifShape::decal)
    bool unlit = false;
    bool doubleSided = false;
    float emissive[3] = {0, 0, 0};
    float matAlpha = 1;
    bool skinned = false;    // se deforma en el shader con la paleta de huesos de su forma
    fxgl::ShapeFx fx;        // haz, brillo o sombra pintada
    int shape = -1;          // índice de la forma dentro de su modelo
};
