// Efectos en las gafas: el programa de las partículas (world/fx.h) y lo que hace falta en los dos shaders de objetos
// (interior y exterior) para los haces y los brillos: textura que se desplaza, desvanecido por ángulo y mezcla en gamma.
#pragma once
#include <GLES3/gl3.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>

#include "bones_gl.h"
#include "magic_gl.h"
#include "relief_gl.h"
#include "spot_gl.h"
#include "sun_gl.h"
#include "world/fx.h"
#include "world/weather.h"

namespace fxgl {

// Lo que una forma tiene de especial, fijo desde que se sube
struct ShapeFx {
    bool surface = false;               // sin luz y con mezcla: haz, brillo o sombra pintada
    bool clear = false;                 // luna de color claro (NifShape::clearPane)
    bool falls = false;
    float falloff[4] = {0, 1, 1, 1};
    ShapeFx() = default;
    explicit ShapeFx(const f3::NifShape& s) : surface(s.unlit && s.alphaBlend), clear(s.clearPane()), falls(s.hasFalloff) {
        if (!falls) return;
        std::memcpy(falloff, s.falloff, sizeof(falloff));
        if (std::fabs(falloff[1] - falloff[0]) < 1e-4f) falloff[0] = 2, falloff[1] = 3;  // siempre la primera opacidad
    }
};

// Trozos que se meten en los shaders de objetos. Todo lo que depende del mundo, en highp: las distancias llegan a
// 250000 y en mediump (tope 65504) solo se nota en las gafas. El desplazamiento de la textura llega ya entre 0 y 1.
inline const char* vertexCode() {
    return R"(
uniform highp vec3 uUvU;
uniform highp vec3 uUvV;
uniform highp vec4 uFalloff;
uniform int uFalls;
out highp vec2 vUv;
out float vFall;
highp vec2 fxUv(highp vec2 uv) {
    return vec2(uv.x * uUvU.x + uv.y * uUvU.y + uUvU.z, uv.x * uUvV.x + uv.y * uUvV.y + uUvV.z);
}
float fxFall(highp vec3 n, highp vec3 toEye) {
#ifdef MAGIC
    vRim = uMagicOn == 0 ? 0.0 : 1.0 - abs(dot(n, toEye)) / max(length(n) * length(toEye), 1e-6);
#endif
    if (uFalls == 0) return 1.0;
    highp float c = abs(dot(n, toEye)) / max(length(n) * length(toEye), 1e-6);
    highp float t = clamp((c - uFalloff.x) / (uFalloff.y - uFalloff.x), 0.0, 1.0);
    t = t * t * (3.0 - 2.0 * t);
    return mix(uFalloff.z, uFalloff.w, t);
}
)";
}
inline const char* alphaCode() {  // fxAlpha() de world/fx.h
    return R"(
float fxAlpha(float a, vec3 c, bool additive) {
    a = clamp(a, 0.0, 1.0);
    float light = pow(a, 1.45);
    if (additive) return light;
    float lum = sqrt(min(1.0, dot(c, vec3(0.2126, 0.7152, 0.0722))));
    return mix(1.0 - pow(1.0 - a, 2.2), light, lum);
}
)";
}
inline const char* fragmentCode() {
    return R"(
in highp vec2 vUv;
in float vFall;
uniform int uSurface;      // 1: haz, brillo o sombra pintada; 2: luna de color claro
uniform vec3 uFxColor;     // lineal: color que cambia o que pone la referencia
)";
}
// Lo mismo sin efectos: por si el controlador de las gafas no traga los trozos de arriba. Haces y brillos se pintan
// entonces como cualquier otra forma, y lo demás del mundo, igual que siempre.
inline const char* plainVertexCode() {
    return R"(
out highp vec2 vUv;
out float vFall;
highp vec2 fxUv(highp vec2 uv) { return uv; }
float fxFall(highp vec3 n, highp vec3 toEye) { return 1.0; }
)";
}
inline const char* plainFragmentCode() {
    return R"(
in highp vec2 vUv;
in float vFall;
const int uSurface = 0;
const vec3 uFxColor = vec3(1.0);
float fxAlpha(float a, vec3 c, bool additive) { return a; }
)";
}
// Ajuste final de la imagen al aire libre: skyGrade (src/world/weather.h). part: qué parte de lo que se ve pone este
// píxel (menos de 1 en lo que ya va multiplicado por su opacidad, 0 en lo que suma luz)
inline const char* gradeCode() {
    return R"(
uniform vec4 uGrade;       // por la luminancia (rgb) y por el color (a)
uniform float uGradeOff;   // lo que se suma
vec3 grade(vec3 c, float part) {
    c = sqrt(max(c, 0.0));
    c = max(c * uGrade.a + dot(c, vec3(0.299, 0.587, 0.114)) * uGrade.rgb + uGradeOff * part, 0.0);
    return c * c;
}
)";
}
// Sustituye las marcas //FX, //RELIEF, //SPOTIN, //LAMP, //SUN, //GRADE y //BONES de un shader
// close = false: sin nada de lo que solo se nota de cerca (relieve, focos de lámpara y sombras del sol), también en modo Quality
inline std::string expand(const char* src, bool effects = true, bool close = true) {
    std::string s = src;
    auto put = [&](const char* mark, const std::string& code) {
        const size_t at = s.find(mark);
        if (at != std::string::npos) s.replace(at, std::strlen(mark), code);
    };
    s.insert(s.find('\n') + 1, spotDefines() + sunDefines());
    if (relief && effects && close) s.insert(s.find('\n') + 1, reliefDefines());
    if (relief && effects && !close) s.insert(s.find('\n') + 1, "#define SUNFAR\n");
    put("//EYE", close ? "TO_EYE" : "FAR_EYE");
    put("//RELIEFVS", reliefVertexCode());
    put("//RELIEFFS", reliefFragmentCode());
    put("//SPOTIN", std::string(spotCode()) + insideSpotCode());
    put("//LAMPVS", outsideLampVertexCode());
    put("//LAMPFS", std::string(spotCode()) + outsideLampCode());
    put("//SUNVS", sunVertexCode());
    put("//SUNFS", sunFragmentCode());
    if (magic && effects && close) s.insert(s.find('\n') + 1, "#define MAGIC\n");
    put("//FXVS", effects ? std::string(magicVertexCode()) + vertexCode() : std::string(plainVertexCode()));
    put("//GRADE", gradeCode());
    put("//BONES", std::string(f3x::BoneBuffer::kCode) + "  //");
    put("//FXFS", effects ? std::string(fragmentCode()) + alphaCode() + magicFragmentCode() : std::string(plainFragmentCode()) + magicFragmentCode());
    return s;
}

// Uniformes de esos trozos
class Uniforms {
public:
    void find(GLuint program) {
        auto u = [&](const char* n) { return glGetUniformLocation(program, n); };
        uvU_ = u("uUvU"), uvV_ = u("uUvV"), falloff_ = u("uFalloff"), falls_ = u("uFalls"), surface_ = u("uSurface"), color_ = u("uFxColor");
        glUseProgram(program);
        changed_ = true;
        reset();
    }
    // Con el programa puesto. state: cómo está ahora (nullptr: como viene)
    void set(const ShapeFx& s, const f3::FxShapeState* state) {
        if (!s.surface && !s.falls && !state) { reset(); return; }
        static const f3::FxShapeState still;
        const f3::FxShapeState& f = state ? *state : still;
        glUniform3fv(uvU_, 1, f.uvU);
        glUniform3fv(uvV_, 1, f.uvV);
        glUniform4fv(falloff_, 1, s.falloff);
        glUniform1i(falls_, s.falls ? 1 : 0);
        glUniform1i(surface_, s.clear ? 2 : s.surface ? 1 : 0);
        float c[3] = {1, 1, 1};
        if (f.colored) for (int k = 0; k < 3; ++k) c[k] = std::pow(std::max(0.0f, f.color[k]), 2.2f);
        glUniform3fv(color_, 1, c);
        changed_ = true;
    }
    void reset() {
        if (!changed_) return;
        glUniform3f(uvU_, 1, 0, 0);
        glUniform3f(uvV_, 0, 1, 0);
        glUniform4f(falloff_, 0, 1, 1, 1);
        glUniform1i(falls_, 0);
        glUniform1i(surface_, 0);
        glUniform3f(color_, 1, 1, 1);
        changed_ = false;
    }
private:
    GLint uvU_ = -1, uvV_ = -1, falloff_ = -1, falls_ = -1, surface_ = -1, color_ = -1;
    bool changed_ = true;
};
// Filtrado anisótropo de la textura puesta en GL_TEXTURE_2D: el suelo y las paredes vistos de lado no se emborronan a
// pocos metros. El tope, el de los ajustes (GameOptions::anisotropy), puesto antes de la primera textura. Devuelve el nivel (1: sin él)
inline float topSharpness = 4;
inline float sharpen() {
    constexpr GLenum kMaxAnisotropy = 0x84FE, kTopAnisotropy = 0x84FF;  // GL_EXT_texture_filter_anisotropic
    static const float level = [] {
        GLint n = 0;
        glGetIntegerv(GL_NUM_EXTENSIONS, &n);
        for (GLint i = 0; i < n; ++i) {
            const char* e = reinterpret_cast<const char*>(glGetStringi(GL_EXTENSIONS, GLuint(i)));
            if (!e || std::strcmp(e, "GL_EXT_texture_filter_anisotropic")) continue;
            GLfloat top = 1;
            glGetFloatv(kTopAnisotropy, &top);
            return std::min(topSharpness, top);
        }
        return 1.0f;
    }();
    if (level > 1) glTexParameterf(GL_TEXTURE_2D, kMaxAnisotropy, level);
    return level;
}
// uAdditive: 1 suma luz, 2 multiplica lo de detrás (sombras pintadas)
inline int blendKind(bool blend, GLenum dst) { return !blend ? 0 : dst == GL_ONE ? 1 : dst == GL_SRC_COLOR ? 2 : 0; }

class Particles {
public:
    bool init();
    void upload(const f3::FxFrame& frame);  // una vez por fotograma: vale para los dos ojos
    struct Look {
        const float* fogColor;
        float fogNear, fogFar, fogPower;
        float cine[4] = {1, 0.5f, 1, 1};    // saturación, centro del contraste, contraste, brillo
        float grade[4] = {1, 1, 1, 0};
        const f3::SkyState* sky = nullptr;  // al aire libre: la imagen es la del tiempo que hace, y no las dos de arriba
    };
    void draw(const float vp[16], const float eye[3], const Look& look);

private:
    GLuint program_ = 0, vao_ = 0, vbo_ = 0, ibo_ = 0;
    GLint mvp_ = -1, eye_ = -1, fogColor_ = -1, fog_ = -1, cine_ = -1, tint_ = -1, outdoors_ = -1, grade_ = -1, gradeOff_ = -1, additive_ = -1;
    float origin_[3] = {0, 0, 0};
    std::vector<f3::FxBatch> batches_;
};

}  // namespace fxgl
