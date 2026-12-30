#include "log.h"
#include "pointer_vr.h"
#include "stereo.h"

#include <algorithm>
#include <cmath>

#define LOGE(...) F3LOG(ANDROID_LOG_ERROR, __VA_ARGS__)

namespace {
constexpr int kStride = 7;  // x, y, z, color y opacidad

const char* kVs = R"(#version 300 es
precision highp float;
layout(location=0) in vec3 aPos;
layout(location=1) in vec4 aColor;
uniform mat4 uMvp;
out mediump vec4 vColor;
void main() {
    vColor = aColor;
    gl_Position = TO_EYE(uMvp * vec4(aPos, 1.0));
})";
const char* kFs = R"(#version 300 es
precision mediump float;
in mediump vec4 vColor;
out vec4 o;
void main() { o = vColor; })";

float linear(float c) {
    c /= 255;
    return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
}
}  // namespace

bool PointerVr::init() {
    tried_ = true;
    program_ = glCreateProgram();
    const std::string vs = f3x::Stereo::get().vs(kVs);
    const char* src[2] = {vs.c_str(), kFs};
    for (int i = 0; i < 2; ++i) {
        const GLuint s = glCreateShader(i ? GL_FRAGMENT_SHADER : GL_VERTEX_SHADER);
        glShaderSource(s, 1, &src[i], nullptr);
        glCompileShader(s);
        glAttachShader(program_, s);
        glDeleteShader(s);
    }
    glLinkProgram(program_);
    GLint ok = 0;
    glGetProgramiv(program_, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[512] = "";
        glGetProgramInfoLog(program_, sizeof log, nullptr, log);
        LOGE("puntero: no enlaza: %s", log);
        glDeleteProgram(program_);
        program_ = 0;
        return false;
    }
    uMvp_ = glGetUniformLocation(program_, "uMvp");
    glGenVertexArrays(1, &vao_);
    glBindVertexArray(vao_);
    glGenBuffers(1, &vbo_);
    glBindBuffer(GL_ARRAY_BUFFER, vbo_);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, kStride * 4, nullptr);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, kStride * 4, reinterpret_cast<void*>(12));
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    return true;
}

void PointerVr::show(const f3::MenuPointer::Out& o, const f3::MenuPointer::Panel& p, const float from[3], const float eye[3], const float rgb[3]) {
    count_ = 0;
    if (!o.on || (!program_ && (tried_ || !init()))) return;
    verts_.clear();
    const float c[3] = {linear(rgb[0]), linear(rgb[1]), linear(rgb[2])};
    const auto put = [&](const float* at, float a, float white = 0) {
        for (int i = 0; i < 3; ++i) verts_.push_back(at[i]);
        for (float x : c) verts_.push_back(x + (1 - x) * white);
        verts_.push_back(a);
    };
    const float* m = p.model;
    // Un punto del panel, de 0 a 1, un pelo por delante de él
    const auto on = [&](float u, float v, float* at) {
        for (int i = 0; i < 3; ++i) at[i] = m[12 + i] + m[i] * (u - 0.5f) * 2 * p.halfW + m[4 + i] * (0.5f - v) * 2 * p.halfH + o.normal[i] * 0.002f;
    };
    const float w = std::sqrt(m[0] * m[0] + m[1] * m[1] + m[2] * m[2]) * 2 * p.halfW, h = std::sqrt(m[4] * m[4] + m[5] * m[5] + m[6] * m[6]) * 2 * p.halfH;
    float d = 0;
    for (int i = 0; i < 3; ++i) d += (o.at[i] - eye[i]) * (o.at[i] - eye[i]);
    d = std::max(std::sqrt(d), 0.1f);
    // Lo señalado, con su borde. Los textos y la regla, sin él: ocupan media página
    if ((o.hover || o.click) && o.hit.kind != f3::MenuHit::kText && o.hit.kind != f3::MenuHit::kSlide) {
        const float t = 0.0022f * d, tu = t / w, tv = t / h;
        const f3::MenuHit& b = o.hit;
        const float box[4][4] = {{b.x0, b.y0, b.x1, b.y0 + tv}, {b.x0, b.y1 - tv, b.x1, b.y1}, {b.x0, b.y0, b.x0 + tu, b.y1}, {b.x1 - tu, b.y0, b.x1, b.y1}};
        for (const auto& q : box) {
            float at[4][3];
            on(q[0], q[1], at[0]), on(q[2], q[1], at[1]), on(q[2], q[3], at[2]), on(q[0], q[3], at[3]);
            for (int i : {0, 1, 2, 0, 2, 3}) put(at[i], o.down ? 0.9f : 0.55f);
        }
    }
    // El rayo, de cara a los ojos: casi transparente al salir, para no tapar la mano
    if (!o.close) {
        float along[3], to[3], side[3], l = 0;
        for (int i = 0; i < 3; ++i) along[i] = o.at[i] - from[i], to[i] = eye[i] - from[i];
        side[0] = along[1] * to[2] - along[2] * to[1], side[1] = along[2] * to[0] - along[0] * to[2], side[2] = along[0] * to[1] - along[1] * to[0];
        for (float x : side) l += x * x;
        l = std::sqrt(l);
        if (l > 1e-5f) {
            float at[4][3];
            for (int i = 0; i < 3; ++i) {
                const float s = side[i] / l, a = from[i] + along[i] * 0.05f;
                at[0][i] = a - s * 0.0015f, at[1][i] = a + s * 0.0015f, at[2][i] = o.at[i] + s * 0.0012f * d, at[3][i] = o.at[i] - s * 0.0012f * d;
            }
            for (int i : {0, 1, 2, 0, 2, 3}) put(at[i], i < 2 ? 0.15f : 0.7f);
        }
    }
    // El punto: siempre igual de grande a la vista, y más pequeño al pellizcar
    const float r = (o.down ? 0.006f : 0.009f) * d;
    float mid[3], a[3], b[3];
    on(o.u, o.v, mid);
    for (int k = 0; k < 20; ++k) {
        const float s = float(k) * 0.314159265f, t = float(k + 1) * 0.314159265f;
        on(o.u + std::cos(s) * r / w, o.v + std::sin(s) * r / h, a), on(o.u + std::cos(t) * r / w, o.v + std::sin(t) * r / h, b);
        put(mid, 1, 0.6f), put(a, 0.75f), put(b, 0.75f);
    }
    count_ = GLsizei(verts_.size() / kStride);
    glBindBuffer(GL_ARRAY_BUFFER, vbo_);
    glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(verts_.size() * sizeof(float)), verts_.data(), GL_STREAM_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
}

void PointerVr::draw(const float viewProj[16]) const {
    if (!count_) return;
    glUseProgram(program_);
    glUniformMatrix4fv(uMvp_, 1, GL_FALSE, viewProj);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glBindVertexArray(vao_);
    glDrawArrays(GL_TRIANGLES, 0, count_);
    glBindVertexArray(0);
    glDisable(GL_BLEND);
    glEnable(GL_DEPTH_TEST);
}
