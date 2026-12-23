// Texto en VR: tipografía propia de 5×7 (solo mayúsculas, números y signos), un lienzo RGBA donde escribir y un
// panel plano texturizado para pintarlo en el espacio de la escena. Lo usan el Pip-Boy y la partida
// (subtítulos, mensajes con botones).
#pragma once
#include <GLES3/gl3.h>

#include <cstdint>
#include <string>
#include <vector>

namespace vrtext {

// Filas del carácter (bit 4 = columna izquierda), o nullptr si va en blanco. Las minúsculas salen en mayúscula.
const uint8_t* glyph(char c);
// UTF-8 -> lo que sabe pintar la tipografía (las letras con tilde y la eñe pasan a su letra base)
std::string plain(const std::string& s);
// Parte un texto en líneas de como mucho cols caracteres, por los espacios
std::vector<std::string> wrap(const std::string& s, int cols);

struct Canvas {
    int w = 0, h = 0;
    std::vector<uint8_t> px;  // RGBA, fila 0 arriba
    void resize(int width, int height);
    void fill(int x0, int y0, int x1, int y1, const uint8_t col[4]);
    // Texto con la esquina superior izquierda en (x, y) píxeles; cada punto de la letra mide scale píxeles
    void text(int x, int y, const std::string& s, const uint8_t ink[4], int scale = 2);
};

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
