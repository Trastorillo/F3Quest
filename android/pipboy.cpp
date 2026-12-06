#include "pipboy.h"

#include <android/log.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>

namespace {

constexpr int kTexW = 384, kTexH = 256;  // panel de 32×16 caracteres (5×7 a escala 2, celda 12×16)
constexpr int kScale = 2, kCellW = 12, kCellH = 16;
constexpr int kCols = kTexW / kCellW;
// El cuadro mide 1,5 × 1 (como la textura); su tamaño real lo da la colocación (PipBoy::offset)
constexpr float kAspect = float(kTexW) / float(kTexH);
constexpr float kGrabReach = 0.15f;  // metros: la mano derecha tiene que estar así de cerca del centro para agarrarlo

const char* kTabs[] = {"ESTADO", "DATOS", "RADIO"};
constexpr int kTabCount = 3;

// Tipografía propia de 5×7: una fila por byte, el bit 4 es la columna de la izquierda
struct Glyph {
    char c;
    uint8_t rows[7];
};
const Glyph kFont[] = {
    {'0', {0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E}}, {'1', {0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E}},
    {'2', {0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F}}, {'3', {0x1F, 0x02, 0x04, 0x02, 0x01, 0x11, 0x0E}},
    {'4', {0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02}}, {'5', {0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E}},
    {'6', {0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E}}, {'7', {0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08}},
    {'8', {0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E}}, {'9', {0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C}},
    {'A', {0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11}}, {'B', {0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E}},
    {'C', {0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E}}, {'D', {0x1C, 0x12, 0x11, 0x11, 0x11, 0x12, 0x1C}},
    {'E', {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F}}, {'F', {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10}},
    {'G', {0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0F}}, {'H', {0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11}},
    {'I', {0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E}}, {'J', {0x07, 0x02, 0x02, 0x02, 0x02, 0x12, 0x0C}},
    {'K', {0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11}}, {'L', {0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F}},
    {'M', {0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11}}, {'N', {0x11, 0x11, 0x19, 0x15, 0x13, 0x11, 0x11}},
    {'O', {0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E}}, {'P', {0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10}},
    {'Q', {0x0E, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0D}}, {'R', {0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11}},
    {'S', {0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E}}, {'T', {0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04}},
    {'U', {0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E}}, {'V', {0x11, 0x11, 0x11, 0x11, 0x11, 0x0A, 0x04}},
    {'W', {0x11, 0x11, 0x11, 0x15, 0x15, 0x15, 0x0A}}, {'X', {0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11}},
    {'Y', {0x11, 0x11, 0x0A, 0x04, 0x04, 0x04, 0x04}}, {'Z', {0x1F, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1F}},
    {'.', {0x00, 0x00, 0x00, 0x00, 0x00, 0x0C, 0x0C}}, {',', {0x00, 0x00, 0x00, 0x00, 0x0C, 0x04, 0x08}},
    {':', {0x00, 0x0C, 0x0C, 0x00, 0x0C, 0x0C, 0x00}}, {'-', {0x00, 0x00, 0x00, 0x1F, 0x00, 0x00, 0x00}},
    {'/', {0x01, 0x01, 0x02, 0x04, 0x08, 0x10, 0x10}}, {'(', {0x02, 0x04, 0x08, 0x08, 0x08, 0x04, 0x02}},
    {')', {0x08, 0x04, 0x02, 0x02, 0x02, 0x04, 0x08}}, {'>', {0x08, 0x04, 0x02, 0x01, 0x02, 0x04, 0x08}},
    {'<', {0x02, 0x04, 0x08, 0x10, 0x08, 0x04, 0x02}}, {'%', {0x18, 0x19, 0x02, 0x04, 0x08, 0x13, 0x03}},
    {'?', {0x0E, 0x11, 0x01, 0x02, 0x04, 0x00, 0x04}}, {'!', {0x04, 0x04, 0x04, 0x04, 0x04, 0x00, 0x04}},
    {'+', {0x00, 0x04, 0x04, 0x1F, 0x04, 0x04, 0x00}}, {'_', {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x1F}},
};

const uint8_t* glyphFor(char c) {
    if (c >= 'a' && c <= 'z') c = char(c - 'a' + 'A');
    for (const Glyph& g : kFont)
        if (g.c == c) return g.rows;
    return nullptr;  // espacio o desconocido: en blanco
}

// UTF-8 de las letras con tilde y la eñe -> su letra base en mayúscula (la tipografía solo tiene ASCII)
std::string plain(const std::string& s) {
    std::string o;
    for (size_t i = 0; i < s.size(); ++i) {
        unsigned char c = (unsigned char)s[i];
        if (c == 0xC3 && i + 1 < s.size()) {
            unsigned char d = (unsigned char)s[++i] | 0x20;  // minúscula
            char base = d == 0xA1 ? 'A' : d == 0xA9 ? 'E' : d == 0xAD ? 'I' : d == 0xB3 ? 'O' :
                        d == 0xBA || d == 0xBC ? 'U' : d == 0xB1 ? 'N' : '?';
            o += base;
        } else if (c < 0x80) {
            o += char(c);
        } else {
            o += '?';
        }
    }
    return o;
}

const uint8_t kInk[4] = {60, 255, 120, 255};
const uint8_t kPaper[4] = {6, 28, 12, 225};

void fill(std::vector<uint8_t>& px, int x0, int y0, int x1, int y1, const uint8_t col[4]) {
    for (int y = std::max(0, y0); y < std::min(kTexH, y1); ++y)
        for (int x = std::max(0, x0); x < std::min(kTexW, x1); ++x) std::memcpy(&px[size_t(y * kTexW + x) * 4], col, 4);
}

// Escribe en la fila de caracteres row a partir de la columna col; invert: tinta sobre fondo y al revés
void text(std::vector<uint8_t>& px, int col, int row, const std::string& s8, bool invert = false) {
    std::string s = plain(s8);
    for (size_t i = 0; i < s.size() && col + int(i) < kCols; ++i) {
        int cx = (col + int(i)) * kCellW, cy = row * kCellH;
        if (invert) fill(px, cx, cy, cx + kCellW, cy + kCellH, kInk);
        const uint8_t* g = glyphFor(s[i]);
        if (!g) continue;
        for (int gy = 0; gy < 7; ++gy)
            for (int gx = 0; gx < 5; ++gx)
                if (g[gy] & (0x10 >> gx))
                    fill(px, cx + 1 + gx * kScale, cy + 1 + gy * kScale, cx + 1 + (gx + 1) * kScale,
                         cy + 1 + (gy + 1) * kScale, invert ? kPaper : kInk);
    }
}

void redraw(PipBoy& pb, const PipInfo& info, float fps) {
    std::vector<uint8_t>& px = pb.pixels;
    px.resize(size_t(kTexW) * kTexH * 4);
    fill(px, 0, 0, kTexW, kTexH, kPaper);
    // Pestañas
    int col = 1;
    for (int t = 0; t < kTabCount; ++t) {
        std::string name = std::string(" ") + kTabs[t] + " ";
        text(px, col, 0, name, t == pb.tab);
        col += int(name.size()) + 1;
    }
    fill(px, 0, kCellH + 2, kTexW, kCellH + 4, kInk);
    char buf[64];
    if (pb.tab == 0) {
        text(px, 1, 2, "UBICACION");
        text(px, 2, 3, info.cell);
        text(px, 1, 5, "POSICION (M)");
        std::snprintf(buf, sizeof(buf), "%.1f  %.1f  %.1f", info.pos[0] / 70.0f, info.pos[1] / 70.0f, info.pos[2] / 70.0f);
        text(px, 2, 6, buf);
        std::time_t now = std::time(nullptr);
        std::tm lt{};
        localtime_r(&now, &lt);
        std::snprintf(buf, sizeof(buf), "HORA       %02d:%02d", lt.tm_hour, lt.tm_min);
        text(px, 1, 8, buf);
        std::snprintf(buf, sizeof(buf), "FOTOGRAMAS %.0f/S", fps);
        text(px, 1, 9, buf);
    } else if (pb.tab == 1) {
        std::snprintf(buf, sizeof(buf), "PERSONAJES  %d", info.npcs);
        text(px, 1, 2, buf);
        std::snprintf(buf, sizeof(buf), "PUERTAS     %d", info.doors);
        text(px, 1, 3, buf);
        text(px, 1, 5, "INVENTARIO, MAPA Y MISIONES:");
        text(px, 1, 6, "PROXIMAMENTE");
    } else {
        text(px, 1, 2, "SIN SENAL");
        text(px, 1, 4, "LA RADIO LLEGARA CON EL SONIDO");
    }
    fill(px, 0, kTexH - kCellH - 4, kTexW, kTexH - kCellH - 2, kInk);
    text(px, 1, kTexH / kCellH - 1, "B: CERRAR   X: PESTANA");
    // Líneas de barrido: una de cada tres filas algo más oscura
    for (int y = 0; y < kTexH; y += 3)
        for (int x = 0; x < kTexW; ++x) {
            uint8_t* p = &px[size_t(y * kTexW + x) * 4];
            p[0] = uint8_t(p[0] * 3 / 4);
            p[1] = uint8_t(p[1] * 3 / 4);
            p[2] = uint8_t(p[2] * 3 / 4);
        }
    glBindTexture(GL_TEXTURE_2D, pb.tex);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, kTexW, kTexH, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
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
        __android_log_print(ANDROID_LOG_ERROR, "F3Quest", "shader del menú: %s", log);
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

}  // namespace

void pipboyCreateActions(PipBoy& pb, XrInstance instance, XrSession session, XrActionSet set,
                         std::vector<XrActionSuggestedBinding>& bindings) {
    XrPath left;
    xrStringToPath(instance, "/user/hand/left", &left);
    XrActionCreateInfo ac{XR_TYPE_ACTION_CREATE_INFO};
    ac.actionType = XR_ACTION_TYPE_POSE_INPUT;
    ac.countSubactionPaths = 1;
    ac.subactionPaths = &left;
    std::strcpy(ac.actionName, "mano_izquierda");
    std::strcpy(ac.localizedActionName, "Mano izquierda");
    xrCreateAction(set, &ac, &pb.poseAction);
    ac.actionType = XR_ACTION_TYPE_BOOLEAN_INPUT;
    ac.countSubactionPaths = 0;
    ac.subactionPaths = nullptr;
    std::strcpy(ac.actionName, "menu");
    std::strcpy(ac.localizedActionName, "Abrir el menú de muñeca");
    xrCreateAction(set, &ac, &pb.toggleAction);
    std::strcpy(ac.actionName, "menu_pestana");
    std::strcpy(ac.localizedActionName, "Cambiar de pestaña");
    xrCreateAction(set, &ac, &pb.tabAction);

    // Como en la consola: B abre y cierra el Pip-Boy. X cambia de pestaña (solo con el Pip-Boy abierto).
    XrPath grip, b, x;
    xrStringToPath(instance, "/user/hand/left/input/grip/pose", &grip);
    xrStringToPath(instance, "/user/hand/right/input/b/click", &b);
    xrStringToPath(instance, "/user/hand/left/input/x/click", &x);
    bindings.push_back({pb.poseAction, grip});
    bindings.push_back({pb.toggleAction, b});
    bindings.push_back({pb.tabAction, x});

    XrActionSpaceCreateInfo si{XR_TYPE_ACTION_SPACE_CREATE_INFO};
    si.action = pb.poseAction;
    si.subactionPath = left;
    si.poseInActionSpace.orientation.w = 1;
    xrCreateActionSpace(session, &si, &pb.handSpace);
}

void pipboyInitGl(PipBoy& pb) {
    pb.program = glCreateProgram();
    glAttachShader(pb.program, compileShader(GL_VERTEX_SHADER, kVs));
    glAttachShader(pb.program, compileShader(GL_FRAGMENT_SHADER, kFs));
    glLinkProgram(pb.program);
    pb.uMvp = glGetUniformLocation(pb.program, "uMvp");
    pb.uTex = glGetUniformLocation(pb.program, "uTex");

    // Cuadro centrado en el origen: derecha del texto = +X, arriba = +Y, mirando a +Z
    const float hw = kAspect / 2, hh = 0.5f;
    // posición (x, y, z) + uv; v = 0 arriba
    const float v[] = {
        -hw, -hh, 0, 0, 1,  hw, -hh, 0, 1, 1,  hw, hh, 0, 1, 0,
        -hw, -hh, 0, 0, 1,  hw, hh,  0, 1, 0,  -hw, hh, 0, 0, 0,
    };
    glGenVertexArrays(1, &pb.vao);
    glBindVertexArray(pb.vao);
    glGenBuffers(1, &pb.vbo);
    glBindBuffer(GL_ARRAY_BUFFER, pb.vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof(v), v, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 20, (void*)0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 20, (void*)12);
    glBindVertexArray(0);

    glGenTextures(1, &pb.tex);
    glBindTexture(GL_TEXTURE_2D, pb.tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_SRGB8_ALPHA8, kTexW, kTexH, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
}

void pipboyUpdate(PipBoy& pb, XrSession session, XrSpace space, XrTime displayTime, double now, const PipInfo& info) {
    static double lastNow = 0, fps = 0;
    if (lastNow > 0 && now > lastNow) fps = fps * 0.95 + (1.0 / (now - lastNow)) * 0.05;
    lastNow = now;

    XrActionStateGetInfo gi{XR_TYPE_ACTION_STATE_GET_INFO};
    XrActionStateBoolean b{XR_TYPE_ACTION_STATE_BOOLEAN};
    bool changed = false;
    gi.action = pb.toggleAction;
    xrGetActionStateBoolean(session, &gi, &b);
    bool down = b.isActive && b.currentState;
    if (down && !pb.toggleLatched) {
        pb.open = !pb.open;
        changed = true;
    }
    pb.toggleLatched = down;
    gi.action = pb.tabAction;
    b = {XR_TYPE_ACTION_STATE_BOOLEAN};
    xrGetActionStateBoolean(session, &gi, &b);
    down = b.isActive && b.currentState;
    if (down && !pb.tabLatched && pb.open) {
        pb.tab = (pb.tab + 1) % kTabCount;
        changed = true;
    }
    pb.tabLatched = down;

    XrSpaceLocation loc{XR_TYPE_SPACE_LOCATION};
    pb.handValid = false;
    if (XR_SUCCEEDED(xrLocateSpace(pb.handSpace, space, displayTime, &loc)) &&
        (loc.locationFlags & XR_SPACE_LOCATION_POSITION_VALID_BIT) &&
        (loc.locationFlags & XR_SPACE_LOCATION_ORIENTATION_VALID_BIT)) {
        const XrQuaternionf& q = loc.pose.orientation;
        float x = q.x, y = q.y, z = q.z, w = q.w;
        float* m = pb.hand;
        m[0] = 1 - 2 * (y * y + z * z); m[1] = 2 * (x * y + w * z);     m[2] = 2 * (x * z - w * y);     m[3] = 0;
        m[4] = 2 * (x * y - w * z);     m[5] = 1 - 2 * (x * x + z * z); m[6] = 2 * (y * z + w * x);     m[7] = 0;
        m[8] = 2 * (x * z + w * y);     m[9] = 2 * (y * z - w * x);     m[10] = 1 - 2 * (x * x + y * y); m[11] = 0;
        m[12] = loc.pose.position.x;    m[13] = loc.pose.position.y;    m[14] = loc.pose.position.z;    m[15] = 1;
        pb.handValid = true;
    }

    if (pb.open && (changed || now >= pb.nextRedraw)) {
        redraw(pb, info, float(fps));
        pb.nextRedraw = now + 0.5;
    }
}

// Inversa de una matriz afín (rotación · escala + traslación), en columnas
void inverseAffine(const float* m, float* o) {
    float a = m[0], b = m[4], c = m[8], d = m[1], e = m[5], f = m[9], g = m[2], h = m[6], i = m[10];
    float A = e * i - f * h, B = -(d * i - f * g), C = d * h - e * g;
    float det = a * A + b * B + c * C;
    float k = std::fabs(det) > 1e-12f ? 1.0f / det : 0.0f;
    float r[9] = {A * k, -(b * i - c * h) * k, (b * f - c * e) * k,
                  B * k, (a * i - c * g) * k,  -(a * f - c * d) * k,
                  C * k, -(a * h - b * g) * k, (a * e - b * d) * k};  // en filas
    std::memset(o, 0, 16 * sizeof(float));
    for (int row = 0; row < 3; ++row)
        for (int col = 0; col < 3; ++col) o[col * 4 + row] = r[row * 3 + col];
    for (int row = 0; row < 3; ++row)
        o[12 + row] = -(o[row] * m[12] + o[4 + row] * m[13] + o[8 + row] * m[14]);
    o[15] = 1;
}

void pipboySetDefault(PipBoy& pb, const float offset[16]) {
    if (pb.hasOffset) return;
    std::memcpy(pb.offset, offset, sizeof(pb.offset));
    pb.hasOffset = true;
}

void pipboyLoad(PipBoy& pb, const std::string& path) {
    pb.savePath = path;
    FILE* f = std::fopen(path.c_str(), "r");
    if (!f) return;
    float m[16];
    int n = 0;
    while (n < 16 && std::fscanf(f, "%f", &m[n]) == 1) ++n;
    std::fclose(f);
    if (n == 16) {
        std::memcpy(pb.offset, m, sizeof(m));
        pb.hasOffset = true;
        __android_log_print(ANDROID_LOG_INFO, "F3Quest", "Pip-Boy: colocación guardada leída de %s", path.c_str());
    }
}

static void saveOffset(const PipBoy& pb) {
    if (pb.savePath.empty()) return;
    FILE* f = std::fopen(pb.savePath.c_str(), "w");
    if (!f) return;
    for (int i = 0; i < 16; ++i) std::fprintf(f, "%.6f%c", pb.offset[i], i % 4 == 3 ? '\n' : ' ');
    std::fclose(f);
    __android_log_print(ANDROID_LOG_INFO, "F3Quest", "Pip-Boy: colocación guardada en %s", pb.savePath.c_str());
}

bool pipboyFollow(PipBoy& pb, bool forearmValid, const float forearm[16], bool handValid, const float rightHand[16],
                  bool grip, float stickY, float dt) {
    bool started = false;
    bool edge = grip && !pb.grabLatched;
    pb.grabLatched = grip;
    if (forearmValid && pb.hasOffset) mul(forearm, pb.offset, pb.anchor);
    pb.anchorValid = forearmValid && pb.hasOffset;
    if (!pb.grabbing && edge && pb.open && pb.anchorValid && handValid) {
        float dx = rightHand[12] - pb.anchor[12], dy = rightHand[13] - pb.anchor[13], dz = rightHand[14] - pb.anchor[14];
        if (dx * dx + dy * dy + dz * dz < kGrabReach * kGrabReach) {
            float inv[16];
            inverseAffine(rightHand, inv);
            mul(inv, pb.anchor, pb.grabRel);
            pb.grabbing = true;
            started = true;
        }
    }
    if (pb.grabbing) {
        if (handValid) {
            // Stick derecho arriba o abajo: más grande o más pequeño (alrededor de su centro)
            if (std::fabs(stickY) > 0.2f) {
                float f = 1.0f + stickY * 0.8f * dt;
                for (int c = 0; c < 3; ++c)
                    for (int r = 0; r < 3; ++r) pb.grabRel[c * 4 + r] *= f;
            }
            mul(rightHand, pb.grabRel, pb.anchor);
            pb.anchorValid = true;
        }
        if (!grip) {
            pb.grabbing = false;
            if (forearmValid) {
                float inv[16];
                inverseAffine(forearm, inv);
                mul(inv, pb.anchor, pb.offset);
                saveOffset(pb);
            }
        }
    }
    return started;
}

void pipboyDraw(const PipBoy& pb, const float viewProj[16]) {
    if (!(pb.open || pb.grabbing) || !pb.anchorValid || pb.pixels.empty()) return;
    float mvp[16];
    mul(viewProj, pb.anchor, mvp);
    glUseProgram(pb.program);
    glUniformMatrix4fv(pb.uMvp, 1, GL_FALSE, mvp);
    glUniform1i(pb.uTex, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, pb.tex);
    // Con profundidad: queda encajado en el modelo del Pip-Boy (va un poco por encima de su pantalla)
    glEnable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glBindVertexArray(pb.vao);
    glDrawArrays(GL_TRIANGLES, 0, 6);
    glBindVertexArray(0);
    glDisable(GL_BLEND);
    glEnable(GL_DEPTH_TEST);
}
