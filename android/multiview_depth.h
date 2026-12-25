#pragma once
#include <EGL/egl.h>
#include <GLES3/gl3.h>

namespace f3x {

// Antes de resolver el MSAA, guarda gl_LastFragDepthARM en una segunda salida de
// color. Cada capa conserva su profundidad aunque se descarte el adjunto original.
//
// La gráfica lee cada muestra por separado y luego deja la media: en los bordes, una distancia que no es de nada, y
// SpaceWarp movía esos puntos a otro sitio. Por eso se guarda la cercanía (1 - profundidad) y su cuadrado: con las dos
// medias sale la muestra más cercana, como en eye_resolve.h (f3::nearestDepth en world/stereo_math.h y space_warp.cpp).
//
// La segunda salida está puesta todo el rato, tapada con la máscara: cambiar de salidas a medias parte el dibujo en dos,
// y entre una parte y otra la profundidad con MSAA se puede perder.
class MultiviewDepth {
public:
    using Attach = void (*)(GLenum, GLenum, GLuint, GLint, GLsizei, GLint, GLsizei);

    bool init(int width, int height, Attach attach) {
        if (!attach) return false;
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
void main(){ highp float e=1.0-gl_LastFragDepthARM; o=vec2(e,e*e); })");
        glLinkProgram(program_);
        GLint linked = 0;
        glGetProgramiv(program_, GL_LINK_STATUS, &linked);
        if (!linked) {
            glDeleteProgram(program_);
            return false;
        }
        glGenTextures(1, &depth_);
        glBindTexture(GL_TEXTURE_2D_ARRAY, depth_);
        glTexStorage3D(GL_TEXTURE_2D_ARRAY, 1, GL_RG32F, width, height, 2);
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
        mask_ = reinterpret_cast<Mask>(eglGetProcAddress("glColorMaski"));
        return true;
    }

    bool onePass() const { return mask_ != nullptr; }
    // Al empezar, antes de borrar: se borran las dos salidas, y así no hay que leer la imagen anterior
    void begin() const {
        const GLenum out[] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1};
        glDrawBuffers(mask_ ? 2 : 1, out);
        if (mask_) glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    }
    // Ya borradas: el mundo solo pinta en la primera
    void cleared() const {
        if (mask_) mask_(1, GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    }
    void done() const {
        if (mask_) glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    }

    GLuint texture() const { return depth_; }
    GLenum capture() const {
        // El viewport ya tiene el recorte de resolución dinámica. No tocar el color del visor.
        if (mask_) {
            mask_(0, GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
            mask_(1, GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        } else {
            const GLenum out[] = {GL_NONE, GL_COLOR_ATTACHMENT1};
            glDrawBuffers(2, out);
        }
        glDisable(GL_BLEND);
        glDisable(GL_CULL_FACE);
        glDisable(GL_DEPTH_TEST);
        glDepthMask(GL_FALSE);
        glBindVertexArray(0);
        glUseProgram(program_);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        glUseProgram(0);
        glDepthMask(GL_TRUE);
        if (!mask_) {
            const GLenum color = GL_COLOR_ATTACHMENT0;
            glDrawBuffers(1, &color);
        }
        return glGetError();
    }
private:
    using Mask = void (*)(GLuint, GLboolean, GLboolean, GLboolean, GLboolean);  // ES 3.2
    GLuint program_ = 0, depth_ = 0;
    Mask mask_ = nullptr;
};

}  // namespace f3x
