#include "log.h"
#include "compass_vr.h"
#include "space_warp.h"
#include "stereo.h"


#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>

#define LOGE(...) F3LOG(ANDROID_LOG_ERROR, __VA_ARGS__)

namespace {

constexpr int kStride = 8;  // x, y, u, v, color y opacidad

const char* kVs = R"(#version 300 es
precision highp float;
layout(location=0) in vec4 aPosUv;
layout(location=1) in vec4 aColor;
uniform mat4 uMvp;
out highp vec2 vUv;
out mediump vec4 vColor;
void main() {
    vUv = aPosUv.zw;
    vColor = aColor;
    gl_Position = TO_EYE(uMvp * vec4(aPosUv.xy, 0.0, 1.0));
})";
const char* kFs = R"(#version 300 es
precision mediump float;
in highp vec2 vUv;
in mediump vec4 vColor;
uniform sampler2D uTex;
out vec4 o;
void main() { o = texture(uTex, vUv) * vColor; })";

GLuint compile(GLenum type, const char* src) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[512];
        glGetShaderInfoLog(s, sizeof log, nullptr, log);
        LOGE("brújula: %s", log);
    }
    return s;
}

void mul(const float a[16], const float b[16], float out[16]) {
    for (int c = 0; c < 4; ++c)
        for (int r = 0; r < 4; ++r) {
            float v = 0;
            for (int k = 0; k < 4; ++k) v += a[k * 4 + r] * b[c * 4 + k];
            out[c * 4 + r] = v;
        }
}

// El lienzo de los ojos es lineal (sRGB por hardware)
float linear(float c) {
    c /= 255;
    return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
}

}  // namespace

bool CompassVr::init(const f3::GameData& data) {
    tried_ = true;
    auto v = std::make_unique<f3::CompassView>(data);
    std::string why;
    if (!v->load(&why)) {
        LOGE("brújula: %s", why.c_str());
        return false;
    }
    program_ = glCreateProgram();
    const GLuint vs = compile(GL_VERTEX_SHADER, f3x::Stereo::get().vs(kVs).c_str()), fs = compile(GL_FRAGMENT_SHADER, kFs);
    glAttachShader(program_, vs);
    glAttachShader(program_, fs);
    glLinkProgram(program_);
    glDeleteShader(vs);
    glDeleteShader(fs);
    GLint ok = 0;
    glGetProgramiv(program_, GL_LINK_STATUS, &ok);
    if (!ok) {
        LOGE("brújula: no enlaza");
        return false;
    }
    uMvp_ = glGetUniformLocation(program_, "uMvp");
    uTex_ = glGetUniformLocation(program_, "uTex");
    glGenVertexArrays(2, vao_);
    glGenBuffers(2, vbo_);
    for (int i = 0; i < 2; ++i) {
        glBindVertexArray(vao_[i]);
        glBindBuffer(GL_ARRAY_BUFFER, vbo_[i]);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, kStride * 4, (void*)0);
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, kStride * 4, (void*)16);
    }
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    const f3::Image& a = v->atlas();
    glGenTextures(1, &tex_);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex_);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_SRGB8_ALPHA8, a.width, a.height, 0, GL_RGBA, GL_UNSIGNED_BYTE, a.rgba.data());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    view_ = std::move(v);
    return true;
}

void CompassVr::update(float dt, f3::GameWorld* world, f3::CharacterSystem* cs, f3::CombatWorld* combat, const f3::GameData* data,
                       bool clear, const float head[16], const float me[3], float yaw, const float look[3]) {
    count_ = handCount_ = 0;
    if (off || !f3::kCompass.enabled || !clear || !world || !data) {
        compass_.refresh();  // al volver, lo de ese momento
        return;
    }
    const f3::CompassInfo& info = compass_.update(dt, *world, cs, combat, me, look);
    if (!info.shown || (!view_ && (tried_ || !init(*data)))) return;
    foe_ = info.foe;
    if (info.foe && view_->setFoeName(info.foeName)) {
        const f3::Image& a = view_->atlas();
        const int row = view_->foeRow();
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, tex_);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, row, a.width, a.height - row, GL_RGBA, GL_UNSIGNED_BYTE, &a.rgba[size_t(row) * size_t(a.width) * 4]);
    }
    view_->build(info, me, yaw, quads_);
    float main[3], alt[3];
    for (int i = 0; i < 3; ++i) main[i] = linear(color[i]), alt[i] = linear(f3::CompassView::kAlt[i]);
    for (int part = 1; part >= 0; --part) {
    verts_.clear();
    for (const f3::CompassQuad& q : quads_) {
        if ((q.hand && onHand) != (part == 1)) continue;
        const float* c = q.alt ? alt : main;
        const float a = q.alpha * f3::kCompass.alpha * opacity;
        for (int i : {0, 1, 2, 0, 2, 3}) {
            const bool r = i == 1 || i == 2, b = i >= 2;
            const float v[kStride] = {q.x + (r ? q.w : 0), q.y + (b ? q.h : 0), r ? q.u1 : q.u0, b ? q.v1 : q.v0, c[0], c[1], c[2], a};
            verts_.insert(verts_.end(), v, v + kStride);
        }
    }
    (part ? handCount_ : count_) = GLsizei(verts_.size() / kStride);
    glBindBuffer(GL_ARRAY_BUFFER, vbo_[part]);
    glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(verts_.size() * sizeof(float)), verts_.data(), GL_STREAM_DRAW);
    }
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    std::memcpy(head_, head, sizeof head_);
    setDistance(f3::kCompass.distance);
}

f3::TextPanel CompassVr::panel() const {
    const f3::CompassStyle& s = f3::kCompass;
    constexpr float rad = 3.14159265f / 180;
    f3::TextPanel p;
    for (int i = 0; i < 3; ++i) p.right[i] = head_[i], p.up[i] = head_[4 + i], p.fwd[i] = -head_[8 + i];
    p.x = std::tan(s.right * rad), p.y = std::tan(s.up * rad);
    p.halfW = std::tan(s.width / 2 * rad), p.halfH = p.halfW * f3::CompassView::kH / f3::CompassView::kW;
    p.dist = s.distance;
    return p;
}

f3::TextPanel CompassVr::foePanel() const {
    f3::TextPanel p = panel();
    float b[4];
    f3::CompassView::foeBox(b);
    const float unit = 2 * p.halfW / f3::CompassView::kW;
    p.x += (b[0] + b[2] / 2 - f3::CompassView::kW / 2.0f) * unit, p.y -= (b[1] + b[3] / 2 - f3::CompassView::kH / 2.0f) * unit;
    p.halfW = b[2] / 2 * unit, p.halfH = b[3] / 2 * unit;
    return p;
}

void CompassVr::setDistance(float metres) {
    f3::CompassStyle s = f3::kCompass;
    s.distance = std::min(s.distance, metres);  // todo lo demás va en grados: se ve igual
    float place[16];
    f3::compassToHead(place, s);
    mul(head_, place, model_);
}

void CompassVr::setHand(const float* elbow, const float wrist[3], const float eye[3], float dt) {
    handOn_ = elbow && handCount_ && health_.place(elbow, wrist, eye, dt, handModel_);
    if (!elbow) health_.reset();
}

void CompassVr::draw(const float viewProj[16]) const {
    if (!count_) return;
    float mvp[16];
    glUseProgram(program_);
    glUniform1i(uTex_, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex_);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    for (int i = 0; i < (handOn_ ? 2 : 1); ++i) {
        const GLsizei n = i ? handCount_ : count_;
        mul(viewProj, i ? handModel_ : model_, mvp);
        glUniformMatrix4fv(uMvp_, 1, GL_FALSE, mvp);
        glBindVertexArray(vao_[i]);
        glDrawArrays(GL_TRIANGLES, 0, n);
        f3x::SpaceWarp::get().addLabel(f3x::warpKey(this, size_t(i), 0), vao_[i], n, mvp, tex_, f3x::SpaceWarp::Uv::kPosZw);
    }
    glBindVertexArray(0);
    glDisable(GL_BLEND);
    glEnable(GL_DEPTH_TEST);
}
