#include "scope_gl.h"

#include <EGL/egl.h>

#include "log.h"
#include "stereo.h"

namespace f3x {
namespace {

const char* const kVs = R"(#version 300 es
uniform mat4 uMvp;
uniform vec3 uAt, uRight, uUp;
out vec2 vUv;
void main() {
    vec2 p = vec2(float(gl_VertexID & 1) * 2.0 - 1.0, float(gl_VertexID >> 1) * 2.0 - 1.0);
    vUv = p;
    vec4 c = TO_EYE(uMvp * vec4(uAt + uRight * p.x + uUp * p.y, 1.0));
    c.z = max(c.z, -0.999 * c.w);  // pegada al ojo no se corta
    gl_Position = c;
}
)";
// La imagen, con el borde a oscuras, el aro y la cruz fina con el hueco en medio
const char* const kFs = R"(#version 300 es
precision highp float;
uniform highp sampler2DArray uTex;
in vec2 vUv;
out vec4 o;
void main() {
    float r = length(vUv);
    if (r > 1.0) discard;
    vec3 c = texture(uTex, vec3(vUv * 0.5 + 0.5, 0.0)).rgb * (1.0 - smoothstep(0.72, 0.92, r));
    vec2 a = abs(vUv), w = fwidth(vUv);
    float line = 0.0;
    if (max(a.x, a.y) > 0.035) line = max(1.0 - smoothstep(0.004, 0.004 + 1.5 * w.x, a.x), 1.0 - smoothstep(0.004, 0.004 + 1.5 * w.y, a.y));
    if (max(a.x, a.y) > 0.45 && min(a.x, a.y) < 0.014) line = 1.0;
    float dotAt = 1.0 - smoothstep(0.006, 0.006 + 1.5 * w.x, r);
    o = vec4(mix(c, vec3(0.0), max(line, dotAt) * 0.9), 1.0);
}
)";

using TextureMultiview = void (*)(GLenum, GLenum, GLuint, GLint, GLint, GLsizei);

GLuint shader(GLenum type, const char* src) {
    const GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[512];
        glGetShaderInfoLog(s, sizeof(log), nullptr, log);
        F3LOG(ANDROID_LOG_ERROR, "mira: shader: %s", log);
    }
    return s;
}

}  // namespace

bool ScopeView::bind(GLenum format, const float clear[3]) {
    if (bad_) return false;
    if (!fbo_) {
        const bool both = Stereo::get().on();
        const auto texture = [&](GLenum f, GLenum filter) {
            GLuint t = 0;
            glGenTextures(1, &t);
            glBindTexture(GL_TEXTURE_2D_ARRAY, t);
            glTexStorage3D(GL_TEXTURE_2D_ARRAY, 1, f, kSize, kSize, both ? 2 : 1);
            for (GLenum p : {GL_TEXTURE_MIN_FILTER, GL_TEXTURE_MAG_FILTER}) glTexParameteri(GL_TEXTURE_2D_ARRAY, p, GLint(filter));
            for (GLenum p : {GL_TEXTURE_WRAP_S, GL_TEXTURE_WRAP_T}) glTexParameteri(GL_TEXTURE_2D_ARRAY, p, GL_CLAMP_TO_EDGE);
            return t;
        };
        color_ = texture(format, GL_LINEAR), depth_ = texture(GL_DEPTH_COMPONENT24, GL_NEAREST);
        glBindTexture(GL_TEXTURE_2D_ARRAY, 0);
        glGenFramebuffers(1, &fbo_);
        glBindFramebuffer(GL_FRAMEBUFFER, fbo_);
        const auto multiview = both ? reinterpret_cast<TextureMultiview>(eglGetProcAddress("glFramebufferTextureMultiviewOVR")) : nullptr;
        if (multiview) {
            multiview(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, color_, 0, 0, 2);
            multiview(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, depth_, 0, 0, 2);
        } else {
            glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, color_, 0, 0);
            glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, depth_, 0, 0);
        }
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
            F3LOG(ANDROID_LOG_ERROR, "mira: no se puede pintar en su imagen (formato 0x%x)", unsigned(format));
            bad_ = true;
            return false;
        }
        F3LOG(ANDROID_LOG_INFO, "mira: imagen de %dx%d%s", kSize, kSize, both ? ", las dos capas a la vez" : "");
    }
    glBindFramebuffer(GL_FRAMEBUFFER, fbo_);
    glViewport(0, 0, kSize, kSize);
    glDepthMask(GL_TRUE);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glClearColor(clear[0], clear[1], clear[2], 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    return true;
}

void ScopeView::finish() {
    const GLenum depth = GL_DEPTH_ATTACHMENT;
    glInvalidateFramebuffer(GL_FRAMEBUFFER, 1, &depth);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void ScopeView::drawLens(const float worldToClip[16], const float at[3], const float right[3], const float up[3], float radius) {
    if (!color_ || bad_) return;
    if (!prog_) {
        const GLuint v = shader(GL_VERTEX_SHADER, Stereo::get().vs(kVs).c_str()), f = shader(GL_FRAGMENT_SHADER, kFs);
        prog_ = glCreateProgram();
        glAttachShader(prog_, v), glAttachShader(prog_, f);
        glLinkProgram(prog_);
        glDeleteShader(v), glDeleteShader(f);
        uMvp_ = glGetUniformLocation(prog_, "uMvp"), uAt_ = glGetUniformLocation(prog_, "uAt");
        uRight_ = glGetUniformLocation(prog_, "uRight"), uUp_ = glGetUniformLocation(prog_, "uUp");
        glUseProgram(prog_);
        glUniform1i(glGetUniformLocation(prog_, "uTex"), 0);
        glGenVertexArrays(1, &vao_);
    }
    glUseProgram(prog_);
    glUniformMatrix4fv(uMvp_, 1, GL_FALSE, worldToClip);
    glUniform3fv(uAt_, 1, at);
    glUniform3f(uRight_, right[0] * radius, right[1] * radius, right[2] * radius);
    glUniform3f(uUp_, up[0] * radius, up[1] * radius, up[2] * radius);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D_ARRAY, color_);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    glBindVertexArray(vao_);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glBindVertexArray(0);
    glBindTexture(GL_TEXTURE_2D_ARRAY, 0);
    glEnable(GL_CULL_FACE);
}

}  // namespace f3x
