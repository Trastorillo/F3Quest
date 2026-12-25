#pragma once
#include <GLES3/gl31.h>

namespace f3x {

// MSAA por ojo. EXT_multisampled_render_to_texture2 descarta la profundidad.
// Leer las dos muestras y escribir en la capa actual evita el blit entre capas.
class EyeResolve {
public:
    bool init(int width, int height, GLenum format) {
        GLint major=0, minor=0;
        glGetIntegerv(GL_MAJOR_VERSION, &major);
        glGetIntegerv(GL_MINOR_VERSION, &minor);
        if (major < 3 || (major == 3 && !minor)) return false;
        glGenFramebuffers(1, &source_);
        glBindFramebuffer(GL_FRAMEBUFFER, source_);
        glGenTextures(2, tex_);
        for (int i = 0; i < 2; ++i) {
            glBindTexture(GL_TEXTURE_2D_MULTISAMPLE, tex_[i]);
            glTexStorage2DMultisample(GL_TEXTURE_2D_MULTISAMPLE, 2, i ? GL_DEPTH_COMPONENT24 : format, width, height, GL_TRUE);
            glFramebufferTexture2D(GL_FRAMEBUFFER, i ? GL_DEPTH_ATTACHMENT : GL_COLOR_ATTACHMENT0,
                                   GL_TEXTURE_2D_MULTISAMPLE, tex_[i], 0);
        }
        glBindTexture(GL_TEXTURE_2D_MULTISAMPLE, 0);
        GLint samples=0;
        glGetIntegerv(GL_SAMPLES, &samples);
        bool ok = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE && samples == 2;
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        program_ = glCreateProgram();
        auto attach = [&](GLenum type, const char* text) {
            GLuint s = glCreateShader(type);
            glShaderSource(s, 1, &text, nullptr);
            glCompileShader(s);
            glAttachShader(program_, s);
            glDeleteShader(s);
        };
        attach(GL_VERTEX_SHADER, R"(#version 310 es
void main() {
    gl_Position = vec4(gl_VertexID == 1 ? 3.0 : -1.0, gl_VertexID == 2 ? 3.0 : -1.0, 0.0, 1.0);
})");
        attach(GL_FRAGMENT_SHADER, R"(#version 310 es
precision highp float;
layout(binding=0) uniform highp sampler2DMS srcColor;
layout(binding=1) uniform highp sampler2DMS srcDepth;
out vec4 result;
void main() {
    ivec2 at = ivec2(gl_FragCoord.xy);
    result = (texelFetch(srcColor,at,0) + texelFetch(srcColor,at,1)) * 0.5;
    gl_FragDepth = min(texelFetch(srcDepth,at,0).r, texelFetch(srcDepth,at,1).r);
})");
        glLinkProgram(program_);
        GLint linked=0;
        glGetProgramiv(program_, GL_LINK_STATUS, &linked);
        if (!ok || !linked || glGetError() != GL_NO_ERROR) {
            glDeleteFramebuffers(1, &source_);
            glDeleteTextures(2, tex_);
            glDeleteProgram(program_);
            return false;
        }
        samples_ = samples;
        return true;
    }

    int samples() const { return samples_; }
    void begin() const { glBindFramebuffer(GL_FRAMEBUFFER, source_); }
    GLenum finish(GLuint target, bool keepDepth) const {
        glBindFramebuffer(GL_FRAMEBUFFER, target);
        glDisable(GL_BLEND);
        glDisable(GL_CULL_FACE);
        glEnable(GL_DEPTH_TEST);
        glDepthMask(GL_TRUE);
        glDepthFunc(GL_ALWAYS);
        glUseProgram(program_);
        glBindVertexArray(0);
        for (int i = 0; i < 2; ++i) {
            glActiveTexture(GL_TEXTURE0 + i);
            glBindTexture(GL_TEXTURE_2D_MULTISAMPLE, tex_[i]);
        }
        glDrawArrays(GL_TRIANGLES, 0, 3);
        if (!keepDepth) {
            const GLenum d = GL_DEPTH_ATTACHMENT;
            glInvalidateFramebuffer(GL_FRAMEBUFFER, 1, &d);
        }
        glBindTexture(GL_TEXTURE_2D_MULTISAMPLE, 0);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D_MULTISAMPLE, 0);
        glDepthFunc(GL_LESS);
        glDisable(GL_DEPTH_TEST);
        glUseProgram(0);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        return glGetError();
    }
private:
    GLuint source_ = 0, tex_[2] = {}, program_ = 0;
    int samples_ = 1;
};

}  // namespace f3x
