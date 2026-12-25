#include "log.h"
#include "vr_text.h"
#include "space_warp.h"
#include "stereo.h"


namespace vrtext {
namespace {

GLuint compileShader(GLenum type, const char* src) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024];
        glGetShaderInfoLog(s, sizeof(log), nullptr, log);
        F3LOG(ANDROID_LOG_ERROR, "shader del panel de texto: %s", log);
    }
    return s;
}

const char* kVs = R"(#version 300 es
layout(location=0) in vec3 aPos;
layout(location=1) in vec2 aUv;
uniform mat4 uMvp;
out vec2 vUv;
void main() {
    vUv = aUv;
    gl_Position = TO_EYE(uMvp * vec4(aPos, 1.0));
})";
const char* kFs = R"(#version 300 es
precision mediump float;
in vec2 vUv;
uniform sampler2D uTex;
uniform float uAlpha;
out vec4 oColor;
void main() { oColor = texture(uTex, vUv); oColor.a *= uAlpha; })";

}  // namespace

void Panel::init(int width, int height) {
    w = width;
    h = height;
    program = glCreateProgram();
    glAttachShader(program, compileShader(GL_VERTEX_SHADER, f3x::Stereo::get().vs(kVs).c_str()));
    glAttachShader(program, compileShader(GL_FRAGMENT_SHADER, kFs));
    glLinkProgram(program);
    uMvp = glGetUniformLocation(program, "uMvp");
    uTex = glGetUniformLocation(program, "uTex");
    uAlpha = glGetUniformLocation(program, "uAlpha");
    const float v[] = {
        -0.5f, -0.5f, 0, 0, 1,  0.5f, -0.5f, 0, 1, 1,  0.5f, 0.5f, 0, 1, 0,
        -0.5f, -0.5f, 0, 0, 1,  0.5f, 0.5f,  0, 1, 0,  -0.5f, 0.5f, 0, 0, 0,
    };
    glGenVertexArrays(1, &vao);
    glBindVertexArray(vao);
    glGenBuffers(1, &vbo);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof(v), v, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 20, (void*)0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 20, (void*)12);
    glBindVertexArray(0);
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_SRGB8_ALPHA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
}

void Panel::upload(const Canvas& c) {
    if (!tex || c.w != w || c.h != h) return;
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, c.px.data());
}

void Panel::draw(const float mvp[16]) const {
    if (!program) return;
    glUseProgram(program);
    glUniformMatrix4fv(uMvp, 1, GL_FALSE, mvp);
    glUniform1i(uTex, 0);
    glUniform1f(uAlpha, alpha);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glBindVertexArray(vao);
    glDrawArrays(GL_TRIANGLES, 0, 6);
    f3x::SpaceWarp::get().addLabel(f3x::warpKey(this, 0, 0), vao, 6, mvp, tex, f3x::SpaceWarp::Uv::kAttribute1);
    glBindVertexArray(0);
    glDisable(GL_BLEND);
    glEnable(GL_DEPTH_TEST);
}

}  // namespace vrtext
