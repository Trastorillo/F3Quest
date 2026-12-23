// Texto en VR: tipografía propia de 5×7 (solo mayúsculas, números y signos), un lienzo RGBA donde escribir y un
// panel plano texturizado para pintarlo en el espacio de la escena. Lo usan el Pip-Boy y la partida
// (subtítulos, mensajes con botones).
#pragma once
#include <GLES3/gl3.h>

#include "world/text_canvas.h"

namespace vrtext {

// Cuadro de 1 × 1 centrado en el origen, mirando a +Z, con la textura del lienzo (fila 0 arriba)
struct Panel {
    GLuint program = 0, vao = 0, vbo = 0, tex = 0;
    GLint uMvp = -1, uTex = -1, uAlpha = -1;
    float alpha = 1;  // opacidad de todo el panel
    int w = 0, h = 0;
    void init(int width, int height);
    void upload(const Canvas& c);
    // mvp: proyección · vista · modelo (el modelo da el tamaño y la colocación). Sin profundidad y con mezcla.
    void draw(const float mvp[16]) const;
};

}  // namespace vrtext
