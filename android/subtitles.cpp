#include "subtitles.h"

#include <android/log.h>

#include <algorithm>
#include <cmath>
#include <cstring>

#include "font5x7.h"

namespace {

constexpr int kTexW = 768, kTexH = 192;  // 64 × 12 caracteres (5×7 a escala 2, celda 12×16)
constexpr int kScale = 2, kCellW = 12, kCellH = 16;
constexpr int kCols = kTexW / kCellW, kRows = kTexH / kCellH;
constexpr float kWidth = 1.1f;      // metros
constexpr float kDistance = 1.6f;   // delante de la cabeza
constexpr float kBelow = 0.45f;     // por debajo de los ojos
constexpr float kFollow = 0.52f;    // radianes: si la cabeza se aparta más, el panel la sigue
constexpr float kPi = 3.14159265f;

const uint8_t kInk[4] = {235, 235, 220, 255};
const uint8_t kName[4] = {120, 255, 150, 255};
const uint8_t kPaper[4] = {0, 0, 0, 150};
const uint8_t kClear[4] = {0, 0, 0, 0};
const uint8_t kHighlight[4] = {60, 255, 120, 255};

void fill(std::vector<uint8_t>& px, int x0, int y0, int x1, int y1, const uint8_t col[4]) {
    for (int y = std::max(0, y0); y < std::min(kTexH, y1); ++y)
        for (int x = std::max(0, x0); x < std::min(kTexW, x1); ++x) std::memcpy(&px[size_t(y * kTexW + x) * 4], col, 4);
}

void text(std::vector<uint8_t>& px, int col, int row, const std::string& s, const uint8_t ink[4]) {
    for (size_t i = 0; i < s.size() && col + int(i) < kCols; ++i) {
        const uint8_t* g = font5x7::glyph(s[i]);
        if (!g) continue;
        int cx = (col + int(i)) * kCellW, cy = row * kCellH;
        for (int gy = 0; gy < 7; ++gy)
            for (int gx = 0; gx < 5; ++gx)
                if (g[gy] & (0x10 >> gx))
                    fill(px, cx + 1 + gx * kScale, cy + 1 + gy * kScale, cx + 1 + (gx + 1) * kScale,
                         cy + 1 + (gy + 1) * kScale, ink);
    }
}

// Corta en renglones de como mucho width caracteres, por los espacios
std::vector<std::string> wrap(const std::string& s8, int width) {
    std::string s = font5x7::plain(s8);
    std::vector<std::string> out;
    std::string cur, word;
    auto flushWord = [&]() {
        if (word.empty()) return;
        if (!cur.empty() && int(cur.size() + 1 + word.size()) > width) {
            out.push_back(cur);
            cur.clear();
        }
        while (int(word.size()) > width) {  // palabra más larga que el renglón
            out.push_back(word.substr(0, size_t(width)));
            word.erase(0, size_t(width));
        }
        cur += (cur.empty() ? "" : " ") + word;
        word.clear();
    };
    for (char c : s) {
        if (c == ' ' || c == '\n' || c == '\r' || c == '\t') {
            flushWord();
            if (c == '\n' && !cur.empty()) {
                out.push_back(cur);
                cur.clear();
            }
        } else {
            word += c;
        }
    }
    flushWord();
    if (!cur.empty()) out.push_back(cur);
    return out;
}

GLuint compileShader(GLenum type, const char* src) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024];
        glGetShaderInfoLog(s, sizeof(log), nullptr, log);
        __android_log_print(ANDROID_LOG_ERROR, "F3Quest", "shader de los subtítulos: %s", log);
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
    gl_Position = uMvp * vec4(aPos, 1.0);
})";

const char* kFs = R"(#version 300 es
precision mediump float;
in vec2 vUv;
uniform sampler2D uTex;
out vec4 oColor;
void main() { oColor = texture(uTex, vUv); })";

void mul(const float* a, const float* b, float* r) {  // r = a · b, en columnas
    for (int c = 0; c < 4; ++c)
        for (int rr = 0; rr < 4; ++rr) {
            float s = 0;
            for (int k = 0; k < 4; ++k) s += a[k * 4 + rr] * b[c * 4 + k];
            r[c * 4 + rr] = s;
        }
}

void redraw(Subtitles& s) {
    std::vector<uint8_t>& px = s.pixels;
    px.resize(size_t(kTexW) * kTexH * 4);
    fill(px, 0, 0, kTexW, kTexH, kClear);
    // Renglones a pintar, de abajo arriba no: se montan y luego se pegan al borde de abajo
    struct Row {
        std::string text;
        const uint8_t* ink;
        bool selected;
    };
    std::vector<Row> rows;
    if (s.message) {
        for (const std::string& l : wrap(s.messageText, kCols - 2)) rows.push_back({l, kInk, false});
        for (size_t i = 0; i < s.buttons.size(); ++i)
            rows.push_back({(int(i) == s.selected ? "> " : "  ") + font5x7::plain(s.buttons[i]),
                            int(i) == s.selected ? kHighlight : kInk, int(i) == s.selected});
    } else {
        for (const Subtitles::Line& l : s.lines) {
            std::vector<std::string> w = wrap(l.text, kCols - 2);
            if (!l.who.empty()) rows.push_back({font5x7::plain(l.who) + ":", kName, false});
            for (const std::string& r : w) rows.push_back({r, kInk, false});
        }
    }
    if (rows.empty()) return;
    if (int(rows.size()) > kRows) rows.erase(rows.begin(), rows.begin() + long(rows.size() - kRows));
    int first = kRows - int(rows.size());
    size_t widest = 0;
    for (const Row& r : rows) widest = std::max(widest, r.text.size());
    int col0 = (kCols - int(widest)) / 2;
    // Fondo semitransparente solo detrás del texto
    fill(px, (col0 - 1) * kCellW, first * kCellH - 4, (col0 + int(widest) + 1) * kCellW, kTexH, kPaper);
    for (size_t i = 0; i < rows.size(); ++i) text(px, col0, first + int(i), rows[i].text, rows[i].ink);
}

}  // namespace

void subtitlesInitGl(Subtitles& s) {
    s.program = glCreateProgram();
    glAttachShader(s.program, compileShader(GL_VERTEX_SHADER, kVs));
    glAttachShader(s.program, compileShader(GL_FRAGMENT_SHADER, kFs));
    glLinkProgram(s.program);
    s.uMvp = glGetUniformLocation(s.program, "uMvp");
    s.uTex = glGetUniformLocation(s.program, "uTex");
    // Cuadro de kWidth de ancho con el borde de arriba en y = 0 (el texto se pega abajo), mirando a +Z
    const float hw = kWidth / 2, h = kWidth * float(kTexH) / float(kTexW);
    const float v[] = {
        -hw, -h, 0, 0, 1,  hw, -h, 0, 1, 1,  hw, 0, 0, 1, 0,
        -hw, -h, 0, 0, 1,  hw, 0,  0, 1, 0,  -hw, 0, 0, 0, 0,
    };
    glGenVertexArrays(1, &s.vao);
    glBindVertexArray(s.vao);
    glGenBuffers(1, &s.vbo);
    glBindBuffer(GL_ARRAY_BUFFER, s.vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof(v), v, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 20, (void*)0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 20, (void*)12);
    glBindVertexArray(0);
    glGenTextures(1, &s.tex);
    glBindTexture(GL_TEXTURE_2D, s.tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_SRGB8_ALPHA8, kTexW, kTexH, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    s.dirty = true;
}

void subtitlesSay(Subtitles& s, uint32_t speaker, const std::string& who, const std::string& text) {
    for (Subtitles::Line& l : s.lines)
        if (l.speaker == speaker) {
            l.who = who;
            l.text = text;
            s.dirty = true;
            return;
        }
    s.lines.push_back({speaker, who, text});
    if (s.lines.size() > 2) s.lines.erase(s.lines.begin());
    s.dirty = true;
}

void subtitlesEnd(Subtitles& s, uint32_t speaker) {
    size_t n = s.lines.size();
    s.lines.erase(std::remove_if(s.lines.begin(), s.lines.end(),
                                 [&](const Subtitles::Line& l) { return l.speaker == speaker; }),
                  s.lines.end());
    if (s.lines.size() != n) s.dirty = true;
}

void subtitlesClear(Subtitles& s) {
    s.lines.clear();
    s.message = false;
    s.dirty = true;
}

void subtitlesMessage(Subtitles& s, const std::string& text, const std::vector<std::string>& buttons) {
    s.message = true;
    s.messageText = text;
    s.buttons = buttons;
    if (s.buttons.empty()) s.buttons.push_back("OK");
    s.selected = 0;
    s.acceptLatched = true;  // la A que estuviera apretada no cuenta
    s.dirty = true;
}

int subtitlesInput(Subtitles& s, float stickY, bool accept) {
    if (!s.message) return -1;
    bool stick = std::fabs(stickY) > 0.6f;
    if (stick && !s.stickLatched) {
        int n = int(s.buttons.size());
        s.selected = (s.selected + (stickY > 0 ? n - 1 : 1)) % n;  // arriba: anterior
        s.dirty = true;
    }
    s.stickLatched = std::fabs(stickY) > 0.3f;
    int chosen = -1;
    if (accept && !s.acceptLatched) {
        chosen = s.selected;
        s.message = false;
        s.dirty = true;
    }
    s.acceptLatched = accept;
    return chosen;
}

void subtitlesUpdate(Subtitles& s, const float headPos[3], float headYaw, float dt) {
    if (s.dirty && s.tex) {
        redraw(s);
        if (!s.pixels.empty()) {
            glBindTexture(GL_TEXTURE_2D, s.tex);
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, kTexW, kTexH, GL_RGBA, GL_UNSIGNED_BYTE, s.pixels.data());
        }
        s.dirty = false;
    }
    // El giro sigue a la cabeza cuando se aparta demasiado (o de golpe la primera vez)
    float d = headYaw - s.yaw;
    while (d > kPi) d -= 2 * kPi;
    while (d < -kPi) d += 2 * kPi;
    if (!s.placed) {
        s.yaw = headYaw;
        s.placed = true;
    } else if (std::fabs(d) > kFollow) {
        s.yaw += d * std::min(1.0f, dt * 3.0f);
    }
    // Delante = (-sin, 0, -cos); el panel mira hacia la cabeza (+Z del panel = hacia atrás)
    float sn = std::sin(s.yaw), cs = std::cos(s.yaw);
    float fwd[3] = {-sn, 0, -cs}, right[3] = {cs, 0, -sn};
    float* m = s.anchor;
    std::memset(m, 0, sizeof(s.anchor));
    m[0] = right[0];
    m[1] = right[1];
    m[2] = right[2];
    m[5] = 1;
    m[8] = -fwd[0];
    m[9] = -fwd[1];
    m[10] = -fwd[2];
    m[12] = headPos[0] + fwd[0] * kDistance;
    m[13] = headPos[1] - kBelow + kWidth * float(kTexH) / float(kTexW);
    m[14] = headPos[2] + fwd[2] * kDistance;
    m[15] = 1;
}

void subtitlesDraw(const Subtitles& s, const float viewProj[16]) {
    if ((s.lines.empty() && !s.message) || !s.placed || s.pixels.empty()) return;
    float mvp[16];
    mul(viewProj, s.anchor, mvp);
    glUseProgram(s.program);
    glUniformMatrix4fv(s.uMvp, 1, GL_FALSE, mvp);
    glUniform1i(s.uTex, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, s.tex);
    // Encima de todo: sin profundidad
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glBindVertexArray(s.vao);
    glDrawArrays(GL_TRIANGLES, 0, 6);
    glBindVertexArray(0);
    glDisable(GL_BLEND);
    glEnable(GL_DEPTH_TEST);
}
