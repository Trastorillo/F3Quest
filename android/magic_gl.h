// En la gráfica, los efectos de world/magic_shader.h: el trozo que se mete en los dos shaders de objetos y sus texturas. Va en un
// #define aparte: si el controlador no lo traga, se pinta todo igual, sin ellos.
#pragma once
#include <GLES3/gl3.h>

#include <cmath>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "world/magic_shader.h"

namespace f3 { class GameData; }

namespace fxgl {
inline bool magic = true;                              // false: no ha cabido en el shader
constexpr GLint kMagicUnit = 11, kMagicHoleUnit = 12;  // la 10 es la de las sombras del sol

inline const char* magicVertexCode() {
    return R"(
#ifdef MAGIC
uniform highp int uMagicOn;
out float vRim;
#endif
)";
}
inline const char* magicFragmentCode() {
    return R"(
#ifdef MAGIC
uniform highp int uMagicOn;   // 1: suma luz; 2: tapa
uniform vec4 uMagicFill;      // color lineal y opacidad
uniform vec4 uMagicEdge;
uniform highp vec4 uMagicAt;  // desplazamiento de la textura, lo cerrado que es el borde y hasta qué alfa se ve
uniform mediump sampler2D uMagicTex, uMagicHole;
in float vRim;
bool magicHole() { return uMagicOn != 0 && uMagicAt.w < 1.0 && float(uMagicAt.w) <= texture(uMagicHole, vUv).a; }
vec3 magicOver(vec3 c) {
    if (uMagicOn == 0) return c;
    vec4 t = texture(uMagicTex, vUv + uMagicAt.xy);
    float a = t.a * uMagicFill.a, e = pow(clamp(vRim, 0.001, 1.0), float(uMagicAt.z)) * uMagicEdge.a;
    if (uMagicOn == 1) return c + t.rgb * uMagicFill.rgb * a + uMagicEdge.rgb * e;
    return mix(mix(c, t.rgb * uMagicFill.rgb, a), uMagicEdge.rgb, e);
}
#else
bool magicHole() { return false; }
vec3 magicOver(vec3 c) { return c; }
#endif
)";
}

// Los que están en marcha, y sus texturas
class Magic {
public:
    static Magic& get() { static Magic m; return m; }
    f3::MagicShaders playing;
    std::shared_ptr<const f3::GameData> data;
    // Lo que lleva encima esa referencia. false: nada
    bool look(uint32_t ref, f3::MagicLook& out) const { return magic && ref && playing.any() && playing.look(ref, out); }
    GLuint texture(const std::string& path);  // vacía o ilegible: blanca
private:
    std::unordered_map<std::string, GLuint> textures_;
    GLuint white_ = 0;
};

class MagicUniforms {
public:
    void find(GLuint program) {
        const auto u = [&](const char* n) { return glGetUniformLocation(program, n); };
        on_ = u("uMagicOn"), fill_ = u("uMagicFill"), edge_ = u("uMagicEdge"), at_ = u("uMagicAt");
        glUseProgram(program);
        glUniform1i(u("uMagicTex"), kMagicUnit);
        glUniform1i(u("uMagicHole"), kMagicHoleUnit);
        glUniform1i(on_, 0);
        set_ = false;
    }
    bool on() const { return set_; }
    // Con el programa puesto. Deja activa la unidad 0. Devuelve si tiene agujeros
    bool set(uint32_t ref) {
        f3::MagicLook l;
        if (on_ < 0 || !Magic::get().look(ref, l)) return none(), false;
        const f3::MagicShader& s = *l.shader;
        const auto color = [](GLint at, const float c[3], float a) {
            glUniform4f(at, std::pow(c[0], 2.2f), std::pow(c[1], 2.2f), std::pow(c[2], 2.2f), a);
        };
        glUniform1i(on_, s.additive ? 1 : 2);
        color(fill_, s.fill.color, l.fill), color(edge_, s.edge.color, l.edge);
        glUniform4f(at_, l.shift[0], l.shift[1], std::max(0.01f, s.falloff), l.hole);
        const GLuint tex = Magic::get().texture(s.fillMap), hole = Magic::get().texture(s.holeMap);
        glActiveTexture(GLenum(GL_TEXTURE0 + kMagicUnit)), glBindTexture(GL_TEXTURE_2D, tex);
        glActiveTexture(GLenum(GL_TEXTURE0 + kMagicHoleUnit)), glBindTexture(GL_TEXTURE_2D, hole);
        glActiveTexture(GL_TEXTURE0);
        set_ = true;
        return l.hole < 1;
    }
    void none() {
        if (set_) glUniform1i(on_, 0), set_ = false;
    }
private:
    GLint on_ = -1, fill_ = -1, edge_ = -1, at_ = -1;
    bool set_ = false;
};
}  // namespace fxgl
