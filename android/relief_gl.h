// Modo Quality en los shaders del mundo: relieve y brillo de las superficies. La misma cuenta que src/world/relief.h, que se
// puede mirar en el PC (f3info render con F3_RELIEVE=1): si se cambia una, hay que cambiar la otra.
//
// Va detrás de #ifdef RELIEF: sin el modo, los shaders son los de siempre y no cuestan nada más.
#pragma once
#include <GLES3/gl3.h>

#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

#include "world/relief.h"

namespace fxgl {

inline bool relief = false;           // se pone al arrancar, antes de montar los shaders
constexpr GLint kReliefUnit = 2;      // la unidad 1 es la del mapa de brillo
constexpr GLuint kTangentSlot = 6;

inline const char* reliefVertexCode() {
    return R"(
#ifdef RELIEF
layout(location=6) in vec4 aTan;
out vec4 vTan;
out highp vec3 vToEye;
#endif
)";
}

inline const char* reliefFragmentCode() {
    return R"(
#ifdef RELIEF
in vec4 vTan;
in highp vec3 vToEye;
uniform mediump sampler2D uRelief;
uniform int uHasRelief;
uniform float uGloss;      // exponente del brillo; 0: no brilla
uniform float uSteel;      // metal pelado: lo que brilla como poco (steelBare)
uniform float uSatin;      // 1: satinado (steelSky)
uniform mediump samplerCube uMirror;     // el entorno que reflejan los metales y los cristales (mirror_gl.h)
uniform mediump sampler2D uMirrorMask;
uniform int uMirrorMasked;  // 0: refleja según el alfa del relieve
uniform float uMirrorScale; // 0: no refleja
uniform mediump sampler2D uDetail;       // el grano de lo que se mira de cerca (detailImage)
uniform int uHasDetail;
vec3 rSmooth, rBump, rDir, rColor;
float rShine, rWeight, rAmount, rDetail, rSteel;
void reliefAt(vec3 n, highp float dist) {
    vec4 map = texture(uRelief, vUv);
    float amount = clamp(float((RELIEF_FAR - dist) / RELIEF_FADE), 0.0, 1.0);
    vec3 t = vTan.xyz - n * dot(n, vTan.xyz);
    t *= inversesqrt(max(dot(t, t), 1e-4));
    vec3 b = cross(n, t) * (vTan.w < 0.0 ? -1.0 : 1.0);
    vec2 slope = (map.xy * 2.0 - 1.0) * amount;
    rDetail = 1.0;
    if (uHasDetail == 1) {
        highp vec2 at = vUv * vec2(textureSize(uRelief, 0)) / DETAIL_TEXELS;
        vec3 fine = (texture(uDetail, at).rgb * 2.0 - 1.0) * clamp(float((DETAIL_FAR - dist) / DETAIL_FAR) * 2.0, 0.0, 1.0);
        rDetail = 1.0 + fine.r * DETAIL_COLOR;
        slope += fine.gb * DETAIL_SLOPE;
    }
    rSmooth = n;
    rBump = normalize(t * slope.x + b * slope.y + n * max(map.z * 2.0 - 1.0, 0.1));
    rShine = map.a * amount;
    rAmount = amount;
    rDir = rColor = vec3(0.0);
    rWeight = rSteel = 0.0;
}
// c: el color de la superficie (lineal), sin luz; devuelve el que le queda. Antes de shineSum y mirrored
vec3 steelAt(vec3 c) {
    if (uSteel <= 0.0) return c;
    vec3 g = sqrt(max(c, 0.0));
    float hi = max(max(g.r, g.g), max(g.b, 0.02)), lo = min(min(g.r, g.g), g.b);
    rSteel = uSteel * abs(vTan.w) * rAmount * clamp(1.3 - (hi - lo) / hi * STEEL_RUST, 0.1, 1.0) * min(hi * STEEL_LIGHT, 1.6);
    rShine = max(rShine, rSteel);
    return c * (1.0 - rSteel * mix(STEEL_DIM, SATIN_DIM, uSatin));
}
void shineFrom(vec3 l, vec3 color, float att) {
    float facing = clamp(dot(rSmooth, l) * 4.0, 0.0, 1.0) * att;
    float w = (color.r + color.g + color.b) * facing;
    rDir += l * w;
    rColor += color * facing;
    rWeight += w;
}
vec3 shineSum() {
    float len = length(rDir);
    if (len < 1e-3 || uGloss <= 0.0) return vec3(0.0);
    highp vec3 h = normalize(rDir / len + normalize(vToEye));
    highp float nh = max(dot(vec3(rBump), h), 0.0);
    return min(rColor * (float(pow(nh, uGloss)) * rShine * RELIEF_SHINE * len / rWeight), vec3(1.0));
}
// lit: la luz que le llega (lineal), con todo
vec3 mirrored(vec3 lit) {
    if (uMirrorScale <= 0.0) return vec3(0.0);
    float mask = uMirrorMasked == 1 ? texture(uMirrorMask, vUv).r * rAmount : rShine;
    mask = max(mask * abs(vTan.w), rSteel);  // vTan.w: 1, o lo que le toca a cada chapa vieja (weatherPlates)
    vec3 to = reflect(-normalize(vToEye), rBump), seen;
    if (uSatin > 0.5) seen = vec3(0.26 + 0.85 * smoothstep(-0.15, 0.5, to.z) * (1.0 - 0.45 * smoothstep(0.6, 0.95, to.z)));
    else if (uSteel > 0.0) seen = vec3(0.02 + 1.6 * smoothstep(0.2, 0.45, to.z) * (1.0 - 0.88 * smoothstep(0.48, 0.75, to.z)) +
                                     0.18 * smoothstep(0.1, 0.4, -to.z) * (1.0 - 0.8 * smoothstep(0.4, 0.8, -to.z)));  // steelSky
    else seen = texture(uMirror, to).rgb;
    seen *= (mask * RELIEF_MIRROR) * min(RELIEF_MIRROR_LIGHT * sqrt(max(lit, 0.0)), vec3(1.0));
    return min(seen * uMirrorScale / (1.0 + seen * RELIEF_MIRROR_SOFT), vec3(1.0));
}
vec3 addShine(vec3 c, vec3 s) { return c + s * (s + 2.0 * sqrt(max(c, 0.0))); }
#endif
)";
}

// Los nombres de src/world/relief.h, puestos en el shader
inline std::string reliefDefines() {
    return "#define DETAIL_FAR " + std::to_string(f3::kDetailFar) + "\n#define DETAIL_TEXELS " + std::to_string(f3::kDetailTexels) + "\n#define DETAIL_COLOR " +
           std::to_string(f3::kDetailColor) + "\n#define DETAIL_SLOPE " + std::to_string(f3::kDetailSlope) + "\n#define RELIEF 1\n#define RELIEF_FAR " + std::to_string(f3::kReliefFar) + "\n#define RELIEF_FADE " + std::to_string(f3::kReliefFade) +
           "\n#define RELIEF_SHINE " + std::to_string(f3::kShine) + "\n#define RELIEF_MIRROR " + std::to_string(f3::kMirror) + "\n#define RELIEF_MIRROR_LIGHT " + std::to_string(f3::kMirrorLight) + "\n#define RELIEF_MIRROR_SOFT " + std::to_string(f3::kMirrorSoft) +
           "\n#define STEEL_RUST " + std::to_string(f3::kSteelRust) + "\n#define STEEL_LIGHT " + std::to_string(f3::kSteelLight) + "\n#define STEEL_DIM " + std::to_string(f3::kSteelDim) + "\n#define SATIN_DIM " + std::to_string(f3::kSatinDim) + "\n";
}

// Las tangentes de una forma, a continuación de sus vértices en el mismo búfer (que ya está puesto, con su VAO). count: los
// vértices; si no hay una para cada uno, se sube sin ellas. Los vértices no cambian de tamaño, así que lo que los reescribe (face_anim_vr) no se entera.
inline void verticesWithTangents(const std::vector<uint8_t>& vertices, size_t count, const std::vector<int8_t>& tangents) {
    const GLsizeiptr bytes = GLsizeiptr(vertices.size()), more = GLsizeiptr(tangents.size());
    if (!more || tangents.size() != count * 4) { glBufferData(GL_ARRAY_BUFFER, bytes, vertices.data(), GL_STATIC_DRAW); return; }
    glBufferData(GL_ARRAY_BUFFER, bytes + more, nullptr, GL_STATIC_DRAW);
    glBufferSubData(GL_ARRAY_BUFFER, 0, bytes, vertices.data());
    glBufferSubData(GL_ARRAY_BUFFER, bytes, more, tangents.data());
    glEnableVertexAttribArray(kTangentSlot);
    glVertexAttribPointer(kTangentSlot, 4, GL_BYTE, GL_TRUE, 4, reinterpret_cast<const void*>(size_t(bytes)));
}

}  // namespace fxgl
