#include "sun_gl.h"

#include <algorithm>

#include "log.h"

namespace fxgl {
namespace {
const char* const kVs = R"(#version 300 es
layout(location=0) in vec3 aPos;
layout(location=2) in vec2 aUv;
uniform highp mat4 uMvp;
out highp vec2 vUv;
void main() {
    vUv = aUv;
    highp vec4 p = uMvp * vec4(aPos, 1.0);
    gl_Position = vec4(p.xy, clamp(p.z, -1.0, 1.0), 1.0);
}
)";
const char* const kFs = R"(#version 300 es
precision mediump float;
in highp vec2 vUv;
uniform sampler2D uTex;
uniform float uRef;   // < 0: macizo
void main() {
    if (uRef >= 0.0 && texture(uTex, vUv).a < uRef) discard;
}
)";
}  // namespace

bool SunMap::init() {
    if (prog_ || bad_) return !bad_;
    bad_ = true;
    prog_ = glCreateProgram();
    for (const auto& [type, src] : {std::pair<GLenum, const char*>{GL_VERTEX_SHADER, kVs}, {GL_FRAGMENT_SHADER, kFs}}) {
        const GLuint s = glCreateShader(type);
        glShaderSource(s, 1, &src, nullptr);
        glCompileShader(s);
        glAttachShader(prog_, s);
        glDeleteShader(s);
    }
    glLinkProgram(prog_);
    GLint ok = 0;
    glGetProgramiv(prog_, GL_LINK_STATUS, &ok);
    if (!ok) {
        F3LOG(ANDROID_LOG_ERROR, "sombras del sol: el programa no se monta");
        return false;
    }
    mvp_ = glGetUniformLocation(prog_, "uMvp"), ref_ = glGetUniformLocation(prog_, "uRef");
    glUseProgram(prog_);
    glUniform1i(glGetUniformLocation(prog_, "uTex"), 0);
    glGenTextures(2, tex_), glGenFramebuffers(2, fbo_);
    const GLenum none = GL_NONE;
    for (int i = 0; i < 2; ++i) {
        glActiveTexture(GLenum(GL_TEXTURE0 + unit_));
        glBindTexture(GL_TEXTURE_2D, tex_[i]);
        glTexStorage2D(GL_TEXTURE_2D, 1, GL_DEPTH_COMPONENT16, f3::SunShadow::kSide, f3::SunShadow::kSide);
        for (GLenum p : {GL_TEXTURE_MIN_FILTER, GL_TEXTURE_MAG_FILTER}) glTexParameteri(GL_TEXTURE_2D, p, GL_LINEAR);
        for (GLenum p : {GL_TEXTURE_WRAP_S, GL_TEXTURE_WRAP_T}) glTexParameteri(GL_TEXTURE_2D, p, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
        glActiveTexture(GL_TEXTURE0);
        glBindFramebuffer(GL_FRAMEBUFFER, fbo_[i]);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, tex_[i], 0);
        glDrawBuffers(1, &none);
        glReadBuffer(GL_NONE);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
            F3LOG(ANDROID_LOG_ERROR, "sombras del sol: no se puede pintar en su mapa");
            return false;
        }
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    F3LOG(ANDROID_LOG_INFO, "sombras del sol: mapa de %d, %.0f m alrededor", f3::SunShadow::kSide, double(reach_ / 70));
    bad_ = false;
    return true;
}

void SunMap::start(const float center[3], const float sun[3]) {
    if (!init()) return;
    at_[1 - (shown_ < 0 ? 0 : shown_)].aim(center, sun, reach_);
    working_ = true, pieces = 0;
}

void SunMap::begin() {
    glBindFramebuffer(GL_FRAMEBUFFER, fbo_[1 - (shown_ < 0 ? 0 : shown_)]);
    glViewport(0, 0, f3::SunShadow::kSide, f3::SunShadow::kSide);
    glEnable(GL_DEPTH_TEST), glDepthMask(GL_TRUE), glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);  // muchas paredes solo tienen una cara
    glEnable(GL_POLYGON_OFFSET_FILL), glPolygonOffset(2, 4);
    if (!pieces) glClear(GL_DEPTH_BUFFER_BIT);
    ++pieces;
    glUseProgram(prog_);
    glActiveTexture(GL_TEXTURE0);
    lastTex_ = lastVao_ = 0, lastRef_ = -2;
}

void SunMap::place(const float model[16]) {
    const float* s = next().m;
    float m[16];
    for (int c = 0; c < 4; ++c) {
        for (int r = 0; r < 3; ++r) {
            float v = c == 3 ? s[12 + r] : 0;
            for (int k = 0; k < 3; ++k) v += s[k * 4 + r] * model[c * 4 + k];
            m[c * 4 + r] = 2 * v - (c == 3 ? 1.0f : 0.0f);
        }
        m[c * 4 + 3] = c == 3 ? 1.0f : 0.0f;
    }
    glUniformMatrix4fv(mvp_, 1, GL_FALSE, m);
}

void SunMap::draw(GLuint vao, GLsizei count, GLuint tex, float alphaRef) {
    const float ref = tex && alphaRef > 0 ? alphaRef : -1.0f;
    if (ref != lastRef_) glUniform1f(ref_, lastRef_ = ref);
    if (ref > 0 && tex != lastTex_) glBindTexture(GL_TEXTURE_2D, lastTex_ = tex);
    if (vao != lastVao_) glBindVertexArray(lastVao_ = vao);
    glDrawElements(GL_TRIANGLES, count, GL_UNSIGNED_SHORT, nullptr);
}

void SunMap::end(bool whole) {
    glBindVertexArray(0);
    glDisable(GL_POLYGON_OFFSET_FILL);
    glEnable(GL_CULL_FACE);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (whole) shown_ = 1 - (shown_ < 0 ? 0 : shown_), working_ = false;
}

void SunMap::bind() const {
    if (!tex_[0]) return;
    glActiveTexture(GLenum(GL_TEXTURE0 + unit_));
    glBindTexture(GL_TEXTURE_2D, tex_[shown_ < 0 ? 0 : shown_]);
    glActiveTexture(GL_TEXTURE0);
}

}  // namespace fxgl
