#pragma once
#include <EGL/egl.h>
#include <GLES3/gl31.h>

namespace f3x {

// Antes de resolver el MSAA, guarda gl_LastFragDepthARM en una segunda salida de
// color. Cada capa conserva su profundidad aunque se descarte el adjunto original.
//
// Medido en las Quest 3 (Adreno 740): el programa pasa una vez por píxel y lee una sola muestra, así que en los bordes salía
// el color mezclado con la distancia del fondo. gl_SampleID no sirve: en multivista trae basura. Por eso se pinta dos veces,
// con la máscara de muestras: cada una deja su cercanía (1 - profundidad) en su canal, a la mitad por la media con el cero de
// la otra. Al leer se coge la mayor, como en eye_resolve.h (f3::nearestDepth en world/stereo_math.h y space_warp.cpp).
//
// En RG16F: cuesta la mitad que en RG32F (medido, de 2,0 a 1,1 ms por fotograma) y se va un 0,1 % como mucho. Por 1024, para
// que lo lejano no caiga donde estos números pierden precisión.
//
// La segunda salida está puesta todo el rato, tapada con la máscara: cambiar de salidas a medias parte el dibujo en dos,
// y entre una parte y otra la profundidad con MSAA se puede perder.
class MultiviewDepth {
public:
    using Attach = void (*)(GLenum, GLenum, GLuint, GLint, GLsizei, GLint, GLsizei);

    bool init(int width, int height, Attach attach) {
        mask_ = reinterpret_cast<Mask>(eglGetProcAddress("glColorMaski"));
        if (!attach || !mask_) return false;
        program_ = glCreateProgram();
        auto add = [&](GLenum type, const char* text) {
            GLuint s = glCreateShader(type);
            glShaderSource(s, 1, &text, nullptr);
            glCompileShader(s);
            glAttachShader(program_, s);
            glDeleteShader(s);
        };
        add(GL_VERTEX_SHADER, R"(#version 300 es
#extension GL_OVR_multiview2 : require
layout(num_views=2) in;
void main() {
    gl_Position=vec4(gl_VertexID==1 ? 3.0 : -1.0, gl_VertexID==2 ? 3.0 : -1.0, 0.0, 1.0);
})");
        add(GL_FRAGMENT_SHADER, R"(#version 300 es
#extension GL_ARM_shader_framebuffer_fetch_depth_stencil : require
precision highp float;
layout(location=1) out highp vec2 o;
void main(){ highp float e=1.0-gl_LastFragDepthARM; o=vec2(e*1024.0); })");
        glLinkProgram(program_);
        GLint linked = 0;
        glGetProgramiv(program_, GL_LINK_STATUS, &linked);
        if (!linked) {
            glDeleteProgram(program_);
            return false;
        }
        glGenTextures(1, &depth_);
        glBindTexture(GL_TEXTURE_2D_ARRAY, depth_);
        glTexStorage3D(GL_TEXTURE_2D_ARRAY, 1, GL_RG16F, width, height, 2);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glBindTexture(GL_TEXTURE_2D_ARRAY, 0);
        attach(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, depth_, 0, 2, 0, 2);
        GLint samples = 0;
        glGetIntegerv(GL_SAMPLES, &samples);
        if (glGetError() != GL_NO_ERROR || samples != 2 ||
            glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
            glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, 0, 0, 0);
            glDeleteTextures(1, &depth_);
            glDeleteProgram(program_);
            depth_ = 0;
            return false;
        }
        return true;
    }

    // Al empezar, antes de borrar: se borran las dos salidas, y así no hay que leer la imagen anterior
    void begin() const {
        const GLenum out[] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1};
        glDrawBuffers(2, out);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    }
    // Ya borradas: el mundo solo pinta en la primera. La segunda, a cero y no al color del cielo: cada muestra deja sin tocar
    // el canal de la otra, y lo que hubiera ahí se sumaría a la distancia
    void cleared() const {
        const float zero[4] = {0, 0, 0, 0};
        glClearBufferfv(GL_COLOR, 1, zero);
        mask_(1, GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    }
    void done() const {
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    }

    GLuint texture() const { return depth_; }
    GLenum capture() const {
        // El viewport ya tiene el recorte de resolución dinámica. No tocar el color del visor.
        mask_(0, GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
        glDisable(GL_BLEND);
        glDisable(GL_CULL_FACE);
        glDisable(GL_DEPTH_TEST);
        glDepthMask(GL_FALSE);
        glBindVertexArray(0);
        glUseProgram(program_);
        glEnable(GL_SAMPLE_MASK);
        for (int i = 0; i < 2; ++i) {
            glSampleMaski(0, 1u << i);
            mask_(1, i == 0, i == 1, GL_FALSE, GL_FALSE);
            glDrawArrays(GL_TRIANGLES, 0, 3);
        }
        glSampleMaski(0, ~0u);
        glDisable(GL_SAMPLE_MASK);
        glUseProgram(0);
        glDepthMask(GL_TRUE);
        return glGetError();
    }
private:
    using Mask = void (*)(GLuint, GLboolean, GLboolean, GLboolean, GLboolean);  // ES 3.2
    GLuint program_ = 0, depth_ = 0;
    Mask mask_ = nullptr;
};

}  // namespace f3x
