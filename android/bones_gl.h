#pragma once
#include <GLES3/gl3.h>

#include <algorithm>
#include <vector>

namespace f3x {

// Los huesos de los personajes, en un búfer aparte y no entre los uniformes del programa.
//
// Medido en las Quest 3 (Adreno 740): al cambiar un uniforme cualquiera, el controlador copia todos los del programa para esa
// pieza. Con los 192 vectores de los huesos dentro, a partir de unas 3500 piezas se llenaba su memoria de órdenes y partía el
// dibujo en dos por su cuenta. Con el MSAA implícito eso mezcla en los bordes el objeto con el color de borrado, y lo que va
// detrás ya no entra: puntos claros en los contornos. Con los huesos aparte no se parte ni con 16000.
class BoneBuffer {
public:
    static constexpr int kRows = 192;        // 3 filas por hueso, hasta 64 huesos
    static constexpr GLuint kBinding = 2;    // 0: stereo.h; 1: space_warp.cpp
    static constexpr const char* kCode = "layout(std140) uniform Bones { highp vec4 uBones[192]; };";

    static BoneBuffer& get() {
        static BoneBuffer b;
        return b;
    }
    // Con el contexto nuevo: Android puede abrir otra vez el juego en el mismo proceso
    void init() {
        ring_.clear();
        at_ = 0;
        next();  // lo que no es un personaje no los lee, pero el bloque tiene que tener algo puesto
    }
    static void link(GLuint program) {
        const GLuint block = glGetUniformBlockIndex(program, "Bones");
        if (block != GL_INVALID_INDEX) glUniformBlockBinding(program, block, kBinding);
    }
    void set(const std::vector<float>& rows) {
        next();
        glBufferSubData(GL_UNIFORM_BUFFER, 0, GLsizeiptr(std::min(rows.size(), size_t(kRows) * 4) * sizeof(float)), rows.data());
        glBindBuffer(GL_UNIFORM_BUFFER, 0);
    }

private:
    static constexpr size_t kMost = 1024;  // más de un fotograma: no se pisa lo que la gráfica aún lee
    void next() {
        if (ring_.size() < kMost) {
            GLuint b = 0;
            glGenBuffers(1, &b);
            glBindBuffer(GL_UNIFORM_BUFFER, b);
            glBufferData(GL_UNIFORM_BUFFER, kRows * 16, nullptr, GL_DYNAMIC_DRAW);
            ring_.push_back(b);
            at_ = ring_.size() - 1;
        } else {
            at_ = (at_ + 1) % kMost;
        }
        glBindBufferBase(GL_UNIFORM_BUFFER, kBinding, ring_[at_]);  // también lo deja en GL_UNIFORM_BUFFER
    }
    std::vector<GLuint> ring_;
    size_t at_ = 0;
};

}  // namespace f3x
