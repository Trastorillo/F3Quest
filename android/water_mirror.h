// Lo que se ve reflejado en el agua, pintado desde una cámara al otro lado de su superficie (modo Quality). Es la idea de los
// espejos de los juegos de GameCube: una imagen pequeña con lo que hay por encima del agua, que el shader del agua mira con las
// medidas de esa misma cámara. Una sola imagen para los dos ojos, con los objetos que abultan y el suelo; lo lejano, el cielo
// y las luces de cerca no salen. Se pinta a trozos: cada fotograma, unos pocos triángulos, y al acabar se cambia por la que había.
#pragma once
#include <GLES3/gl3.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <utility>

#include "log.h"
#include "world/exterior.h"
#include "world/weather.h"

namespace fxgl {

// La cámara: sus ejes ya divididos por la tangente de su medio ángulo. Todo en unidades y ejes del mundo
struct MirrorEye {
    static constexpr float kNear = 8, kFar = 16000;
    float pos[3] = {}, ahead[3] = {}, right[3] = {}, up[3] = {}, level = 0;
    static constexpr float kWide = 1.35f, kTall = 0.72f, kTilt = 0.42f;  // 107 por 72 grados, mirando 24 hacia arriba

    // eye: el ojo de verdad; hx, hy: hacia dónde mira, en el suelo (de largo 1)
    void aim(const float eye[3], float hx, float hy, float water) {
        level = water;
        pos[0] = eye[0], pos[1] = eye[1], pos[2] = 2 * water - eye[2];
        const float c = std::cos(kTilt), s = std::sin(kTilt);
        ahead[0] = hx * c, ahead[1] = hy * c, ahead[2] = s;
        right[0] = hy / kWide, right[1] = -hx / kWide, right[2] = 0;
        up[0] = -hx * s / kTall, up[1] = -hy * s / kTall, up[2] = c / kTall;
    }
    // Mundo a recorte, por columnas
    void matrix(float m[16]) const {
        const float a = (kFar + kNear) / (kFar - kNear), b = -2 * kFar * kNear / (kFar - kNear);
        for (int k = 0; k < 3; ++k) m[k * 4] = right[k], m[k * 4 + 1] = up[k], m[k * 4 + 2] = ahead[k] * a, m[k * 4 + 3] = ahead[k];
        const auto off = [&](const float* v) { return -(v[0] * pos[0] + v[1] * pos[1] + v[2] * pos[2]); };
        m[12] = off(right), m[13] = off(up), m[14] = off(ahead) * a + b, m[15] = off(ahead);
    }
    bool sees(const float center[3], float radius) const {
        float d[3], w = 0, x = 0, y = 0;
        for (int k = 0; k < 3; ++k) d[k] = center[k] - pos[k], w += d[k] * ahead[k], x += d[k] * right[k], y += d[k] * up[k];
        const float room = radius * 1.8f;
        return center[2] + radius > level && w > -radius && w < kFar && std::fabs(x) < std::max(w, 0.0f) + room && std::fabs(y) < std::max(w, 0.0f) + room;
    }
};

class WaterMirror {
public:
    static constexpr int kWidth = 768, kHeight = 408;
    bool ready() const { return shown_ >= 0; }
    bool working() const { return working_; }
    const MirrorEye& now() const { return at_[shown_ < 0 ? 0 : shown_]; }
    const MirrorEye& next() const { return at_[back()]; }
    void abandon() { working_ = false; }
    void forget() { working_ = false, shown_ = -1; }
    void reset() { *this = WaterMirror(); }  // contexto nuevo: lo de antes ya no está

    void start(const float eye[3], float hx, float hy, float level) {
        if (!init()) return;
        at_[back()].aim(eye, hx, hy, level);
        working_ = true, fresh_ = true;
    }
    void begin(const f3::SkyState& sky) {
        glBindFramebuffer(GL_FRAMEBUFFER, fbo_[back()]);
        glViewport(0, 0, kWidth, kHeight);
        glEnable(GL_DEPTH_TEST), glDepthMask(GL_TRUE), glDepthFunc(GL_LEQUAL), glDisable(GL_BLEND), glDisable(GL_CULL_FACE);
        if (fresh_) {
            float c[4];
            glGetFloatv(GL_COLOR_CLEAR_VALUE, c);
            glClearColor(0, 0, 0, 0);
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
            glClearColor(c[0], c[1], c[2], c[3]);
        }
        fresh_ = false;
        glUseProgram(prog_);
        glActiveTexture(GL_TEXTURE0);
        const MirrorEye& e = next();
        float m[16];
        e.matrix(m);
        glUniformMatrix4fv(vp_, 1, GL_FALSE, m);
        glUniform4f(eye_, e.pos[0], e.pos[1], e.pos[2], e.level - 3);
        glUniform3fv(ambient_, 1, sky.ambientG);
        glUniform3fv(sun_, 1, sky.sunlightG);
        glUniform3fv(sunDir_, 1, sky.sunDir);
        glUniform3fv(fogColor_, 1, sky.fogColor);
        glUniform3f(fog_, sky.fogNear, sky.fogFar, sky.fogPower);
        lastTex_ = lastVao_ = 0, lastRef_ = -2, lastLand_ = -1;
    }
    void place(const float model[16]) { glUniformMatrix4fv(model_, 1, GL_FALSE, model); }
    void draw(GLuint vao, GLsizei count, size_t first, GLuint tex, float alphaRef, bool land, const float* shine) {
        if (int(land) != lastLand_) glUniform1f(land_, land ? 1.0f : 0.0f), lastLand_ = land;
        if (alphaRef != lastRef_) glUniform1f(ref_, lastRef_ = alphaRef);
        glUniform4f(shine_, shine ? shine[0] : 0, shine ? shine[1] : 0, shine ? shine[2] : 0, shine ? 1.0f : 0.0f);
        if (tex != lastTex_) glBindTexture(GL_TEXTURE_2D, lastTex_ = tex);
        if (vao != lastVao_) glBindVertexArray(lastVao_ = vao);
        glDrawElements(GL_TRIANGLES, count, GL_UNSIGNED_SHORT, (void*)(first * 2));
    }
    void end(bool whole) {
        glBindVertexArray(0);
        glEnable(GL_CULL_FACE);
        if (whole) {  // la profundidad ya no hace falta
            const GLenum depth = GL_DEPTH_ATTACHMENT;
            glInvalidateFramebuffer(GL_FRAMEBUFFER, 1, &depth);
            shown_ = back(), working_ = false;
        }
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
    }
    void bind(GLint unit) const {
        if (!tex_[0]) return;
        glActiveTexture(GLenum(GL_TEXTURE0 + unit));
        glBindTexture(GL_TEXTURE_2D, tex_[shown_ < 0 ? 0 : shown_]);
        glActiveTexture(GL_TEXTURE0);
    }

private:
    int back() const { return shown_ == 0 ? 1 : 0; }
    static const char* vs() {
        return R"(#version 300 es
layout(location=0) in vec3 aPos;
layout(location=1) in vec3 aNrm;
layout(location=2) in vec4 aTwo;    // objetos: textura; suelo: color del vértice
uniform highp mat4 uVp, uModel;
uniform highp vec4 uEye;
uniform vec3 uAmbient, uSun, uSunDir;
uniform float uLand;
out highp vec2 vUv;
out vec3 vLit;
out highp vec2 vAt;                 // altura sobre el agua y distancia
void main() {
    highp vec4 w = uModel * vec4(aPos, 1.0);
    vec3 n = normalize(mat3(uModel) * aNrm + vec3(0.0, 0.0, 1e-4));
    vLit = pow(min(uAmbient + uSun * max(dot(n, uSunDir), 0.0), vec3(1.0)), vec3(2.2));
    if (uLand > 0.5) vLit *= aTwo.rgb;
    vUv = uLand > 0.5 ? aPos.xy / LAND_TILE : aTwo.xy;
    vAt = vec2(w.z - uEye.w, distance(w.xyz, uEye.xyz));
    gl_Position = uVp * w;
})";
    }
    static const char* fs() {
        return R"(#version 300 es
precision mediump float;
in highp vec2 vUv;
in vec3 vLit;
in highp vec2 vAt;
uniform sampler2D uTex;
uniform float uRef;                 // recorte; < 0: macizo
uniform vec4 uShine;                // luz propia, y si se pinta solo con ella
uniform vec3 uFogColor;
uniform highp vec3 uFog;
out vec4 oColor;
void main() {
    if (vAt.x < 0.0) discard;       // lo que está bajo el agua no se refleja
    vec4 t = texture(uTex, vUv);
    if (uRef >= 0.0 && t.a < uRef) discard;
    vec3 c = t.rgb * mix(vLit, uShine.rgb, uShine.a);
    float fog = uFog.y > uFog.x ? 1.0 - pow(clamp((uFog.y - vAt.y) / (uFog.y - uFog.x), 0.0, 1.0), uFog.z) : 0.0;
    oColor = vec4(mix(c, uFogColor, fog), 1.0);
})";
    }
    bool init() {
        if (prog_ || bad_) return !bad_;
        bad_ = true;
        std::string v = vs();
        v.replace(v.find("LAND_TILE"), 9, std::to_string(f3::kLandTextureTile));
        const std::string f = fs();
        prog_ = glCreateProgram();
        for (const auto& [type, text] : {std::pair<GLenum, const char*>{GL_VERTEX_SHADER, v.c_str()}, {GL_FRAGMENT_SHADER, f.c_str()}}) {
            const GLuint s = glCreateShader(type);
            const char* src = text;
            glShaderSource(s, 1, &src, nullptr);
            glCompileShader(s);
            glAttachShader(prog_, s);
            glDeleteShader(s);
        }
        glLinkProgram(prog_);
        GLint ok = 0;
        glGetProgramiv(prog_, GL_LINK_STATUS, &ok);
        if (!ok) {
            F3LOG(ANDROID_LOG_ERROR, "reflejo del agua: el programa no se monta");
            return false;
        }
        const auto at = [&](const char* n) { return glGetUniformLocation(prog_, n); };
        vp_ = at("uVp"), model_ = at("uModel"), eye_ = at("uEye"), ambient_ = at("uAmbient"), sun_ = at("uSun"), sunDir_ = at("uSunDir");
        fogColor_ = at("uFogColor"), fog_ = at("uFog"), land_ = at("uLand"), ref_ = at("uRef"), shine_ = at("uShine");
        glUseProgram(prog_);
        glUniform1i(at("uTex"), 0);
        glGenTextures(2, tex_), glGenFramebuffers(2, fbo_), glGenRenderbuffers(1, &depth_);
        glBindRenderbuffer(GL_RENDERBUFFER, depth_);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, kWidth, kHeight);
        for (int i = 0; i < 2; ++i) {
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, tex_[i]);
            glTexStorage2D(GL_TEXTURE_2D, 1, GL_SRGB8_ALPHA8, kWidth, kHeight);
            for (GLenum p : {GL_TEXTURE_MIN_FILTER, GL_TEXTURE_MAG_FILTER}) glTexParameteri(GL_TEXTURE_2D, p, GL_LINEAR);
            for (GLenum p : {GL_TEXTURE_WRAP_S, GL_TEXTURE_WRAP_T}) glTexParameteri(GL_TEXTURE_2D, p, GL_CLAMP_TO_EDGE);
            glBindFramebuffer(GL_FRAMEBUFFER, fbo_[i]);
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex_[i], 0);
            glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, depth_);
            if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
                glBindFramebuffer(GL_FRAMEBUFFER, 0);
                F3LOG(ANDROID_LOG_ERROR, "reflejo del agua: no se puede pintar en su imagen");
                return false;
            }
        }
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        bad_ = false;
        return true;
    }
    MirrorEye at_[2];
    GLuint tex_[2] = {}, fbo_[2] = {}, depth_ = 0, prog_ = 0, lastTex_ = 0, lastVao_ = 0;
    GLint vp_ = -1, model_ = -1, eye_ = -1, ambient_ = -1, sun_ = -1, sunDir_ = -1, fogColor_ = -1, fog_ = -1, land_ = -1, ref_ = -1, shine_ = -1;
    float lastRef_ = -2;
    int shown_ = -1, lastLand_ = -1;
    bool working_ = false, fresh_ = false, bad_ = false;
};

}  // namespace fxgl
