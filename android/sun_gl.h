// Las sombras del sol en las gafas (modo Quality): el mapa de profundidad de world/sun_shadow.h y los trozos de shader que lo
// leen. La misma cuenta que SunDepth::seen: si se cambia una, hay que cambiar la otra.
#pragma once
#include <GLES3/gl3.h>

#include <cstddef>
#include <string>

#include "world/sun_shadow.h"

namespace fxgl {

constexpr GLint kSunUnit = 10;  // la 9 es la del grano (mirror_gl.h)
constexpr GLint kSunWideUnit = 13;  // y las 11 y 12, las de magic_gl.h

// Lo de lejos (SUNFAR, los programas de más allá de ExteriorView::kPlain) solo lee el ancho; lo de cerca (RELIEF), los dos
inline const char* sunVertexCode() {
    return R"(
#if defined(RELIEF) || defined(SUNFAR)
uniform highp mat4 uSunWideMat;
out highp vec3 vWideAt;
#ifdef RELIEF
uniform highp mat4 uSunMat;
out highp vec3 vSunAt;
#endif
void sunAt(highp vec3 world, highp vec3 n) {
    vWideAt = (uSunWideMat * vec4(world + n * SUN_WIDE_LIFT, 1.0)).xyz;
#ifdef RELIEF
    vSunAt = (uSunMat * vec4(world + n * SUN_LIFT, 1.0)).xyz;
#endif
}
#endif
)";
}
inline const char* sunFragmentCode() {
    return R"(
#if defined(RELIEF) || defined(SUNFAR)
in highp vec3 vWideAt;
uniform highp sampler2DShadow uSunWide;
uniform float uSunWideOn;   // 0: sin mapa todavía
uniform vec3 uSunShade;     // la luz de lo que está en sombra: solo la del cielo (lineal)
float sunFarSeen() {
    highp vec2 far = abs(vWideAt.xy - 0.5);
    float edge = clamp(float((1.0 - 2.0 * max(far.x, far.y)) / SUN_FADE), 0.0, 1.0) * uSunWideOn;
    return edge <= 0.0 ? 1.0 : 1.0 - edge * (1.0 - textureLod(uSunWide, vec3(vWideAt.xy, min(vWideAt.z, 1.0)), 0.0));
}
#ifdef RELIEF
in highp vec3 vSunAt;
uniform highp sampler2DShadow uSunMap;
uniform float uSunOn;
uniform highp float uSunSoft;  // hasta dónde se suavizan los bordes; 0 si la gráfica va justa
// Cuánto sol llega: 0 en sombra, 1 al sol
float sunSeen() {
    highp vec2 far = abs(vSunAt.xy - 0.5);
    float edge = clamp(float(min(1.0 - 2.0 * max(far.x, far.y), 1.0 - vDist / SUN_REACH) / SUN_FADE), 0.0, 1.0) * uSunOn;
    float past = edge < 1.0 ? sunFarSeen() : 1.0;
    if (edge <= 0.0) return past;
    highp float z = min(vSunAt.z, 1.0), s = clamp((uSunSoft - vDist) / SUN_BLEND, 0.0, 1.0);
    if (s <= 0.0) return mix(past, textureLod(uSunMap, vec3(vSunAt.xy, z), 0.0), edge);  // casi gratis; cuatro, 0,4 ms por ojo
    s *= SUN_SOFT;
    float sum = textureLod(uSunMap, vec3(vSunAt.xy + vec2(-s, -s), z), 0.0) + textureLod(uSunMap, vec3(vSunAt.xy + vec2(s, -s), z), 0.0) +
                textureLod(uSunMap, vec3(vSunAt.xy + vec2(-s, s), z), 0.0) + textureLod(uSunMap, vec3(vSunAt.xy + vec2(s, s), z), 0.0);
    return mix(past, sum * 0.25, edge);
}
#else
float sunSeen() { return sunFarSeen(); }
#endif
// lit: con todo el sol. other: la parte de otras luces, que no se pierde. Donde el sol no da de frente no hay nada que mirar
vec3 sunlit(vec3 lit, vec3 other) {
    vec3 shade = uSunShade + other, sun = lit - shade;
    return sun.r + sun.g + sun.b < 0.004 ? lit : shade + sun * sunSeen();
}
#else
vec3 sunlit(vec3 lit, vec3 other) { return lit; }
#endif
)";
}
inline std::string sunDefines() {
    return "#define SUN_WIDE_LIFT " + std::to_string(f3::SunShadow::kWideLift) + "\n#define SUN_LIFT " + std::to_string(f3::SunShadow::kLift) + "\n#define SUN_FADE " + std::to_string(f3::SunShadow::kFade) + "\n#define SUN_SOFT " +
           std::to_string(f3::SunShadow::kSoft / float(f3::SunShadow::kSide)) + "\n#define SUN_REACH " + std::to_string(f3::SunShadow::kReach) + "\n#define SUN_BLEND " + std::to_string(f3::SunShadow::kBlend) + "\n";
}

class SunUniforms {
public:
    void find(GLuint program) {
        mat_ = glGetUniformLocation(program, "uSunMat"), on_ = glGetUniformLocation(program, "uSunOn"), shade_ = glGetUniformLocation(program, "uSunShade"), soft_ = glGetUniformLocation(program, "uSunSoft");
        // Siempre en su unidad: dos texturas de distinto tipo en la misma no dejan pintar
        glUseProgram(program);
        glUniform1i(glGetUniformLocation(program, "uSunMap"), kSunUnit);
        glUniform1i(glGetUniformLocation(program, "uSunWide"), kSunWideUnit);
        wideMat_ = glGetUniformLocation(program, "uSunWideMat"), wideOn_ = glGetUniformLocation(program, "uSunWideOn");
    }
    void set(const float m[16], float on, float soft, const float shade[3]) const {
        if (on_ < 0) return;
        glUniformMatrix4fv(mat_, 1, GL_FALSE, m);
        glUniform1f(on_, on);
        glUniform1f(soft_, soft);
        glUniform3fv(shade_, 1, shade);
    }
    void setWide(const float m[16], float on, const float shade[3]) const {
        if (wideOn_ < 0) return;
        glUniformMatrix4fv(wideMat_, 1, GL_FALSE, m);
        glUniform1f(wideOn_, on);
        glUniform3fv(shade_, 1, shade);
    }

private:
    GLint mat_ = -1, on_ = -1, shade_ = -1, soft_ = -1, wideMat_ = -1, wideOn_ = -1;
};

// Dos mapas: el que se lee y el que se está haciendo
class SunMap {
public:
    explicit SunMap(float reach = f3::SunShadow::kReach, GLint unit = kSunUnit) : reach_(reach), unit_(unit), side_(reach > f3::SunShadow::kReach ? f3::SunShadow::kWideSide : f3::SunShadow::kSide) {}
    bool ok() const { return !bad_; }
    bool ready() const { return shown_ >= 0; }
    bool working() const { return working_; }
    const f3::SunShadow& now() const { return at_[shown_ < 0 ? 0 : shown_]; }
    const f3::SunShadow& next() const { return at_[1 - (shown_ < 0 ? 0 : shown_)]; }
    void start(const float center[3], const float sun[3]);
    // Un trozo: entre begin y end, draw por cada forma
    void begin();
    void place(const float model[16]);
    void draw(GLuint vao, GLsizei count, GLuint tex, float alphaRef);
    void end(bool whole);  // whole: ya está entero, y pasa a ser el que se lee
    void abandon() { working_ = false; }        // se ha soltado algo que faltaba por pintar
    void forget() { working_ = false, shown_ = -1; }
    void bind() const;     // en su unidad
    int pieces = 0;        // trozos del que se está haciendo

private:
    float reach_;
    GLint unit_;
    GLsizei side_;
    bool init();
    f3::SunShadow at_[2];
    GLuint tex_[2] = {}, fbo_[2] = {}, prog_ = 0;
    GLint mvp_ = -1, ref_ = -1;
    float lastRef_ = -1;
    GLuint lastTex_ = 0, lastVao_ = 0;
    int shown_ = -1;
    bool working_ = false, bad_ = false;
};

}  // namespace fxgl
