#include "log.h"
#include "fx_gl.h"
#include "stereo.h"


#include <cstddef>
#include <vector>

namespace fxgl {
namespace {

// Las posiciones vienen respecto a la cabeza: distancias de hasta 7000, siempre en highp
const char* kVs = R"(#version 300 es
layout(location=0) in highp vec3 aPos;
layout(location=1) in highp vec2 aUv;
layout(location=2) in vec4 aCol;
uniform highp mat4 uMvp;
uniform highp vec3 uEye;     // el ojo respecto a la cabeza
out highp vec2 vUv;
out highp float vDist;
out vec4 vCol;
void main() {
    vUv = aUv;
    vCol = vec4(pow(aCol.rgb, vec3(2.2)), aCol.a);
    vDist = length(aPos - EYE_OF(uEye));
    gl_Position = TO_EYE(uMvp * vec4(aPos, 1.0));
})";
const char* kFs = R"(#version 300 es
precision mediump float;
in highp vec2 vUv;
in highp float vDist;
in vec4 vCol;
uniform sampler2D uTex;
uniform vec3 uFogColor;
uniform highp vec3 uFog;     // cerca, lejos, potencia
uniform vec4 uCine;
uniform vec4 uCellTint;
uniform int uOutdoors;       // 1: el ajuste de la imagen es el del tiempo, y va después de la niebla
uniform int uAdditive;
//GRADE
out vec4 oColor;
//FXALPHA
void main() {
    vec4 c = texture(uTex, vUv) * vCol;
    if (c.a < 0.004) discard;
    c.a = fxAlpha(c.a, c.rgb, uAdditive == 1);
    vec3 rgb = c.rgb;
    if (uOutdoors == 0) {
        rgb *= uCine.w;
        float l = dot(rgb, vec3(0.2126, 0.7152, 0.0722));
        rgb = mix(vec3(l), rgb, uCine.x);
        if (uAdditive == 0) rgb = max(mix(vec3(uCine.y), rgb, uCine.z), 0.0);
        rgb = mix(rgb, l * uCellTint.rgb, uCellTint.a);
    }
    highp float f = 0.0;
    if (uFog.y > uFog.x) f = 1.0 - pow(clamp((uFog.y - vDist) / (uFog.y - uFog.x), 0.0, 1.0), uFog.z);
    if (uAdditive == 1) rgb *= 1.0 - f;
    else if (uAdditive == 2) rgb = mix(c.rgb, vec3(1.0), f);
    else rgb = mix(rgb, uFogColor, f);
    if (uOutdoors == 1 && uAdditive != 2) rgb = grade(rgb, uAdditive == 1 ? 0.0 : 1.0);
    oColor = vec4(rgb, c.a);
})";

GLenum factor(uint8_t f) {
    static const GLenum t[] = {GL_ONE, GL_ZERO, GL_SRC_COLOR, GL_ONE_MINUS_SRC_COLOR, GL_DST_COLOR, GL_ONE_MINUS_DST_COLOR,
                               GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_DST_ALPHA, GL_ONE_MINUS_DST_ALPHA, GL_SRC_ALPHA_SATURATE};
    return f < 11 ? t[f] : GL_ONE;
}
GLuint compile(GLenum type, const std::string& src) {
    const GLuint s = glCreateShader(type);
    const char* p = src.c_str();
    glShaderSource(s, 1, &p, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024];
        glGetShaderInfoLog(s, sizeof(log), nullptr, log);
        F3LOG(ANDROID_LOG_ERROR, "efectos: shader: %s", log);
    }
    return s;
}

}  // namespace

bool Particles::init() {
    std::string fs = expand(kFs);
    const std::string mark = "//FXALPHA";
    fs.replace(fs.find(mark), mark.size(), alphaCode());
    program_ = glCreateProgram();
    const GLuint v = compile(GL_VERTEX_SHADER, f3x::Stereo::get().vs(kVs)), f = compile(GL_FRAGMENT_SHADER, fs);
    glAttachShader(program_, v);
    glAttachShader(program_, f);
    glLinkProgram(program_);
    glDeleteShader(v);
    glDeleteShader(f);
    GLint ok = 0;
    glGetProgramiv(program_, GL_LINK_STATUS, &ok);
    if (!ok) {
        F3LOG(ANDROID_LOG_ERROR, "efectos: no enlaza el programa de las partículas");
        glDeleteProgram(program_);
        program_ = 0;
        return false;
    }
    auto u = [&](const char* n) { return glGetUniformLocation(program_, n); };
    mvp_ = u("uMvp"), eye_ = u("uEye"), fogColor_ = u("uFogColor"), fog_ = u("uFog"), cine_ = u("uCine"), tint_ = u("uCellTint"), outdoors_ = u("uOutdoors"), grade_ = u("uGrade"), gradeOff_ = u("uGradeOff"), additive_ = u("uAdditive");
    glUseProgram(program_);
    glUniform1i(u("uTex"), 0);
    std::vector<uint16_t> idx;
    idx.reserve(size_t(f3::kFxMaxQuads) * 6);
    for (int q = 0; q < f3::kFxMaxQuads; ++q)
        for (int k : {0, 1, 2, 0, 2, 3}) idx.push_back(uint16_t(q * 4 + k));
    glGenVertexArrays(1, &vao_);
    glBindVertexArray(vao_);
    glGenBuffers(1, &vbo_);
    glBindBuffer(GL_ARRAY_BUFFER, vbo_);
    glGenBuffers(1, &ibo_);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ibo_);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, GLsizeiptr(idx.size() * 2), idx.data(), GL_STATIC_DRAW);
    const GLsizei stride = sizeof(f3::FxVertex);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(offsetof(f3::FxVertex, pos)));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(offsetof(f3::FxVertex, uv)));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_TRUE, stride, reinterpret_cast<void*>(offsetof(f3::FxVertex, color)));
    glBindVertexArray(0);
    return true;
}

void Particles::upload(const f3::FxFrame& frame) {
    static_assert(f3::kFxMaxQuads * 4 <= 65536, "los índices son de 16 bits");
    batches_ = frame.batches;
    std::memcpy(origin_, frame.origin, sizeof(origin_));
    if (batches_.empty() || !vbo_) return;
    glBindBuffer(GL_ARRAY_BUFFER, vbo_);
    glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(frame.vertices.size() * sizeof(f3::FxVertex)), frame.vertices.data(), GL_STREAM_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
}

void Particles::draw(const float vp[16], const float eye[3], const Look& look) {
    if (batches_.empty() || !program_) return;
    glUseProgram(program_);
    float m[16];
    std::memcpy(m, vp, sizeof(m));
    for (int r = 0; r < 4; ++r) m[12 + r] = vp[r] * origin_[0] + vp[4 + r] * origin_[1] + vp[8 + r] * origin_[2] + vp[12 + r];
    glUniformMatrix4fv(mvp_, 1, GL_FALSE, m);
    glUniform3f(eye_, eye[0] - origin_[0], eye[1] - origin_[1], eye[2] - origin_[2]);
    glUniform3fv(fogColor_, 1, look.fogColor);
    glUniform3f(fog_, look.fogNear, look.fogFar, look.fogPower);
    glUniform4fv(cine_, 1, look.cine);
    glUniform4fv(tint_, 1, look.grade);
    glUniform1i(outdoors_, look.sky ? 1 : 0);
    if (look.sky) glUniform4fv(grade_, 1, look.sky->grade), glUniform1f(gradeOff_, look.sky->gradeOff);
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_BLEND);
    glDepthMask(GL_FALSE);
    glDisable(GL_CULL_FACE);
    glActiveTexture(GL_TEXTURE0);
    glBindVertexArray(vao_);
    for (const f3::FxBatch& b : batches_) {
        glBlendFunc(factor(b.src), factor(b.dst));
        glUniform1i(additive_, blendKind(true, factor(b.dst)));
        glBindTexture(GL_TEXTURE_2D, b.texture);
        glDrawElements(GL_TRIANGLES, GLsizei(b.quads * 6), GL_UNSIGNED_SHORT, reinterpret_cast<void*>(size_t(b.firstQuad) * 12));
    }
    glBindVertexArray(0);
    glEnable(GL_CULL_FACE);
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
}

}  // namespace fxgl
