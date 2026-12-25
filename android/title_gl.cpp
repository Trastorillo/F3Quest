#include "title_gl.h"

#include <GLES3/gl3.h>

#include "log.h"
#include "stereo.h"

namespace {

GLuint shader(GLenum type, const char* src) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024];
        glGetShaderInfoLog(s, sizeof log, nullptr, log);
        F3LOG(ANDROID_LOG_ERROR, "shader del menú de inicio: %s", log);
    }
    return s;
}

GLuint program(const char* vs, const char* fs) {
    const GLuint p = glCreateProgram(), v = shader(GL_VERTEX_SHADER, vs), f = shader(GL_FRAGMENT_SHADER, fs);
    glAttachShader(p, v), glAttachShader(p, f);
    glLinkProgram(p);
    glDeleteShader(v), glDeleteShader(f);
    GLint ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) F3LOG(ANDROID_LOG_ERROR, "el programa del menú de inicio no enlaza");
    return p;
}

// Capa: x, y en píxeles del menú. La fila 0 del menú queda en la fila 0 de la textura
const char* kLayerVs = R"(#version 300 es
layout(location=0) in vec4 aPosUv;
uniform highp vec2 uSize;
out highp vec2 vUv;
void main() {
    vUv = aPosUv.zw;
    gl_Position = vec4(aPosUv.xy / uSize * 2.0 - 1.0, 0.0, 1.0);
})";
const char* kLayerFs = R"(#version 300 es
precision highp float;
in highp vec2 vUv;
uniform highp sampler2D uTex;
out vec4 oColor;
void main() { oColor = texture(uTex, vUv); })";
const char* kMenuFs = R"(#version 300 es
precision highp float;
in highp vec2 vUv;
uniform highp sampler2D uTex;
uniform highp sampler2D uFrom;
uniform highp float uMix;
out vec4 oColor;
void main() { oColor = mix(texture(uFrom, vUv), texture(uTex, vUv), uMix); })";
const char* kPanelVs = R"(#version 300 es
layout(location=0) in vec4 aPosUv;
uniform highp mat4 uMvp;
out highp vec2 vUv;
void main() {
    vUv = aPosUv.zw;
    gl_Position = TO_EYE(uMvp * vec4(aPosUv.xy, 0.0, 1.0));
})";
// Lo compuesto está en sRGB sin decir; la imagen de las gafas espera luz lineal (la pasa ella a sRGB)
const char* kPanelFs = R"(#version 300 es
precision highp float;
in highp vec2 vUv;
uniform highp sampler2D uTex;
out vec4 oColor;
void main() {
    vec3 c = texture(uTex, vUv, -0.5).rgb;
    oColor = vec4(mix(c / 12.92, pow((c + 0.055) / 1.055, vec3(2.4)), step(0.04045, c)), 1.0);
})";

void quadBuffer(GLuint& vao, GLuint& vbo, const float* v, size_t bytes) {
    glGenVertexArrays(1, &vao);
    glBindVertexArray(vao);
    glGenBuffers(1, &vbo);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(bytes), v, v ? GL_STATIC_DRAW : GL_STREAM_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, 16, nullptr);
    glBindVertexArray(0);
}

void filters(GLint min) {
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, min);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
}

}  // namespace

void TitleGl::init(int w, int h) {
    if (ready()) return;
    w_ = w, h_ = h;
    layerProg_ = program(kLayerVs, kLayerFs);
    menuProg_ = program(kLayerVs, kMenuFs);
    panelProg_ = program(f3x::Stereo::get().vs(kPanelVs).c_str(), kPanelFs);  // el único que pinta en los ojos
    for (unsigned p : {layerProg_, menuProg_, panelProg_}) {
        glUseProgram(p);
        glUniform1i(glGetUniformLocation(p, "uTex"), 0);
        glUniform2f(glGetUniformLocation(p, "uSize"), float(w), float(h));  // -1 (no la tiene) no hace nada
    }
    glUseProgram(menuProg_);
    uMix_ = glGetUniformLocation(menuProg_, "uMix");
    glUniform1i(glGetUniformLocation(menuProg_, "uFrom"), 1);
    uMvp_ = glGetUniformLocation(panelProg_, "uMvp");
    glUseProgram(0);
    quadBuffer(vao_, vbo_, nullptr, 0);
    // Panel de 1 x 1 centrado: la fila 0 de la textura, arriba
    const float q[] = {-0.5f, -0.5f, 0, 1, 0.5f, -0.5f, 1, 1, 0.5f, 0.5f, 1, 0, -0.5f, -0.5f, 0, 1, 0.5f, 0.5f, 1, 0, -0.5f, 0.5f, 0, 0};
    quadBuffer(quadVao_, quadVbo_, q, sizeof q);
    int levels = 1;
    while ((w | h) >> levels) ++levels;
    glActiveTexture(GL_TEXTURE0);
    glGenTextures(1, &tex_);
    glBindTexture(GL_TEXTURE_2D, tex_);
    glTexStorage2D(GL_TEXTURE_2D, levels, GL_RGBA8, w, h);
    filters(GL_LINEAR_MIPMAP_LINEAR);
    glGenFramebuffers(1, &fbo_);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo_);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex_, 0);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) F3LOG(ANDROID_LOG_ERROR, "menú de inicio: no se puede pintar en su textura");
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void TitleGl::release() {
    if (!ready()) return;
    for (unsigned p : {layerProg_, menuProg_, panelProg_}) glDeleteProgram(p);
    glDeleteVertexArrays(1, &vao_), glDeleteVertexArrays(1, &quadVao_);
    glDeleteBuffers(1, &vbo_), glDeleteBuffers(1, &quadVbo_);
    glDeleteFramebuffers(1, &fbo_);
    glDeleteTextures(1, &tex_);
    *this = TitleGl{};
}

unsigned TitleGl::texture(unsigned id, int w, int h, const uint8_t* rgba) {
    glActiveTexture(GL_TEXTURE0);
    if (!id) glGenTextures(1, &id);
    glBindTexture(GL_TEXTURE_2D, id);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    filters(GL_LINEAR);
    return id;
}

void TitleGl::drop(unsigned& id) {
    if (id) glDeleteTextures(1, &id);
    id = 0;
}

void TitleGl::begin() {
    glBindFramebuffer(GL_FRAMEBUFFER, fbo_);
    glViewport(0, 0, w_, h_);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
}

void TitleGl::layer(const f3::MenuSlides::Layer& l, unsigned tex) {
    if (!tex || l.verts.empty()) return;
    glUseProgram(layerProg_);
    if (l.blend == f3::MenuSlides::kMultiply) glBlendFunc(GL_ZERO, GL_SRC_COLOR);
    else if (l.blend == f3::MenuSlides::kAdd) glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    else glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex);
    glBindVertexArray(vao_);
    glBindBuffer(GL_ARRAY_BUFFER, vbo_);
    glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(l.verts.size() * sizeof(float)), l.verts.data(), GL_STREAM_DRAW);
    glDrawArrays(GL_TRIANGLES, 0, GLsizei(l.verts.size() / 4));
}

void TitleGl::menu(unsigned from, unsigned to, float mix) {
    if (!to) return;
    const float w = float(w_), h = float(h_);
    const float q[] = {0, 0, 0, 0, w, 0, 1, 0, w, h, 1, 1, 0, 0, 0, 0, w, h, 1, 1, 0, h, 0, 1};
    glUseProgram(menuProg_);
    glUniform1f(uMix_, mix);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, from ? from : to);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, to);
    glBindVertexArray(vao_);
    glBindBuffer(GL_ARRAY_BUFFER, vbo_);
    glBufferData(GL_ARRAY_BUFFER, sizeof q, q, GL_STREAM_DRAW);
    glDrawArrays(GL_TRIANGLES, 0, 6);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE0);
}

void TitleGl::end() {
    glBindVertexArray(0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glDisable(GL_BLEND);
    glEnable(GL_DEPTH_TEST);
    glBindTexture(GL_TEXTURE_2D, tex_);
    glGenerateMipmap(GL_TEXTURE_2D);
}

void TitleGl::draw(const float mvp[16]) const {
    if (!ready()) return;
    glUseProgram(panelProg_);
    glUniformMatrix4fv(uMvp_, 1, GL_FALSE, mvp);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex_);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);
    glBindVertexArray(quadVao_);
    glDrawArrays(GL_TRIANGLES, 0, 6);
    glBindVertexArray(0);
    glEnable(GL_DEPTH_TEST);
}
