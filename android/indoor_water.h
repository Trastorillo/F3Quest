// El agua de los interiores en las gafas: las superficies de buildIndoorWater con la fórmula de shadeIndoorWater (world/water.h; si se
// cambia una, hay que cambiar la otra). Se pinta entre lo macizo y lo transparente, con las luces, la niebla y la imagen de la celda
#pragma once
#include <GLES3/gl3.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include "burst_gl.h"
#include "fx_gl.h"
#include "log.h"
#include "spot_gl.h"
#include "stereo.h"
#include "world/light_flicker.h"
#include "world/water.h"

namespace fxgl {

class IndoorWater {
public:
    // Lo de cada fotograma que no sale de la celda
    struct Look {
        const float *cine, *tint;  // la imagen de la celda (kFs de main.cpp)
        float exposure = 1;        // world/exposure.h
        double time = 0;
        const f3::SpotLight* lamp = nullptr;  // la del Pip-Boy
        const std::vector<f3::PointLight>* flashes = nullptr;
    };

    bool init() {
        std::string vs = kVs, fs = expand(kFs);
        auto put = [](std::string& s, const char* mark, float v) {
            for (size_t at; (at = s.find(mark)) != std::string::npos;) s.replace(at, std::char_traits<char>::length(mark), "float(" + std::to_string(v) + ")");
        };
        put(fs, "FLAT", f3::kWaterFlatDistance), put(fs, "SWELL_TALL", f3::kWaterSwellTall), put(fs, "WALL", f3::kIndoorWall), put(fs, "LAMP_SHINE", f3::kIndoorLamp);
        program_ = glCreateProgram();
        GLint ok = 1;
        auto add = [&](GLenum type, const std::string& src) {
            const GLuint s = glCreateShader(type);
            const char* p = src.c_str();
            glShaderSource(s, 1, &p, nullptr), glCompileShader(s);
            GLint good = 0;
            glGetShaderiv(s, GL_COMPILE_STATUS, &good);
            if (!good) {
                char log[1024] = "";
                glGetShaderInfoLog(s, sizeof log, nullptr, log);
                F3LOG(ANDROID_LOG_ERROR, "agua de interiores: %s", log);
                ok = 0;
            }
            glAttachShader(program_, s), glDeleteShader(s);
        };
        add(GL_VERTEX_SHADER, f3x::Stereo::get().vs(vs)), add(GL_FRAGMENT_SHADER, fs);
        if (ok) glLinkProgram(program_), glGetProgramiv(program_, GL_LINK_STATUS, &ok);
        waves_ = 0, up_.clear();  // con el contexto nuevo no vale nada de lo de antes
        if (!ok) {
            F3LOG(ANDROID_LOG_ERROR, "agua de interiores: sin programa, se pinta como antes");
            glDeleteProgram(program_);
            program_ = 0;
            return false;
        }
        auto u = [&](const char* n) { return glGetUniformLocation(program_, n); };
        vp_ = u("uVp"), eye_ = u("uEye"), scroll_ = u("uScroll"), uvScale_ = u("uUvScale"), swellUv_ = u("uSwellUv"), swell_ = u("uSwell"), range_ = u("uRange");
        shallow_ = u("uShallow"), deep_ = u("uDeep"), reflection_ = u("uReflection"), optics_ = u("uOptics"), murk_ = u("uMurk"), ambient_ = u("uAmbient");
        dirColor_ = u("uDirColor"), dirVec_ = u("uDirVec"), count_ = u("uLightCount"), pos_ = u("uLightPos"), color_ = u("uLightColor"), radius_ = u("uLightRadius");
        exposure_ = u("uExposure"), fogColor_ = u("uFogColor"), fog_ = u("uFog"), cine_ = u("uCine"), tint_ = u("uCellTint");
        lamp_.find(program_), spots_.find(program_);
        glUseProgram(program_);
        glUniform1i(u("uWaves"), 0);
        glUseProgram(0);
        return true;
    }
    bool works() const { return program_ != 0; }

    // Con la celda recién cargada. Lo que ya está en la GPU se suelta de la memoria
    void upload(std::vector<f3::WaterSurface>& surfaces) {
        clear();
        if (!works() || surfaces.empty()) return;
        if (!waves_) {
            const f3::WaterWaves& w = f3::waterPattern();
            glGenTextures(1, &waves_);
            glBindTexture(GL_TEXTURE_2D, waves_);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w.size[0], w.size[1], 0, GL_RGBA, GL_UNSIGNED_BYTE, w.rgba.data());
            glGenerateMipmap(GL_TEXTURE_2D);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        }
        for (f3::WaterSurface& s : surfaces) {
            Up g;
            g.count = GLsizei(s.indices.size());
            glGenVertexArrays(1, &g.vao);
            glBindVertexArray(g.vao);
            glGenBuffers(1, &g.vbo);
            glBindBuffer(GL_ARRAY_BUFFER, g.vbo);
            glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(s.vertices.size() * 4), s.vertices.data(), GL_STATIC_DRAW);
            glGenBuffers(1, &g.ibo);
            glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, g.ibo);
            glBufferData(GL_ELEMENT_ARRAY_BUFFER, GLsizeiptr(s.indices.size() * 4), s.indices.data(), GL_STATIC_DRAW);
            glEnableVertexAttribArray(0);
            glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, 16, (void*)0);
            glBindVertexArray(0);
            s.vertices = {}, s.indices = {};
            g.surface = std::move(s);
            up_.push_back(std::move(g));
        }
        surfaces.clear();
    }
    void clear() {
        for (Up& g : up_) glDeleteVertexArrays(1, &g.vao), glDeleteBuffers(1, &g.vbo), glDeleteBuffers(1, &g.ibo);
        up_.clear();
    }

    // covered(colocación): lo tapa una pared. Al volver hay que poner otra vez el programa de los objetos; la mezcla queda encendida y
    // la profundidad, sin escribir
    template <class Frustum, class Covered>
    void draw(const f3::CellScene& scene, const float vp[16], const float eye[3], const Frustum& view, const Look& look, const Covered& covered) {
        bool ready = false;
        for (const Up& g : up_) {
            const f3::WaterSurface& s = g.surface;
            if (s.placement >= 0 && scene.placements[size_t(s.placement)].hidden) continue;
            if (!view.sphere(s.center, s.radius) || (s.placement >= 0 && covered(s.placement))) continue;
            if (!ready) {
                ready = true;
                glUseProgram(program_);
                glUniformMatrix4fv(vp_, 1, GL_FALSE, vp);
                glUniform3fv(eye_, 1, eye);
                glUniform3fv(ambient_, 1, scene.ambientG), glUniform3fv(dirColor_, 1, scene.directionalG), glUniform3fv(dirVec_, 1, scene.directionalDir);
                glUniform3fv(fogColor_, 1, scene.fogColor), glUniform3f(fog_, scene.fogNear, scene.fogFar, scene.fogPower);
                glUniform4fv(cine_, 1, look.cine), glUniform4fv(tint_, 1, look.tint);
                glUniform2f(exposure_, look.exposure, std::pow(look.exposure, 1 / 2.2f));
                lamp_.set(look.lamp, std::pow(std::max(look.exposure, 1.0f), -1 / 2.2f));  // siempre igual de fuerte
                spots_.begin(scene, view, look.time);
                const f3::WaterWaves& w = f3::waterPattern();
                wavesRange_ = w.range;
                glActiveTexture(GL_TEXTURE0);
                glBindTexture(GL_TEXTURE_2D, waves_);
                glEnable(GL_BLEND);
                glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
                glDisable(GL_CULL_FACE);
            }
            const f3::WaterLook& l = *s.look;
            float scroll[4], swell[2], ux[2], uy[2];
            f3::waterScroll(l, 0, look.time, scroll), f3::waterScroll(l, 1, look.time, scroll + 2);
            f3::waterSwell(l, look.time, swell), f3::waterSwellUv(l, 1, 0, ux), f3::waterSwellUv(l, 0, 1, uy);
            glUniform4fv(scroll_, 1, scroll), glUniform1f(uvScale_, l.uvScale), glUniform2fv(swell_, 1, swell), glUniform4f(swellUv_, ux[0], uy[0], ux[1], uy[1]);
            glUniform1f(range_, wavesRange_ * f3::waterSteepness(l));
            glUniform3fv(shallow_, 1, l.shallow), glUniform3fv(deep_, 1, l.deep);
            glUniform3f(reflection_, std::pow(l.reflection[0], 2.2f), std::pow(l.reflection[1], 2.2f), std::pow(l.reflection[2], 2.2f));
            glUniform4f(optics_, 0, l.reflectivity, l.fresnel, l.edgeStart), glUniform3f(murk_, l.fogNear, l.fogFar, l.edgeEnd);
            float pos[f3::kMaxLightsPerObject * 3], color[f3::kMaxLightsPerObject * 3], reach[f3::kMaxLightsPerObject];
            for (int i = 0; i < s.lightCount; ++i) {
                const f3::PointLight& L = scene.lights[size_t(s.lights[i])];
                const float level = f3::lightLevel(L, look.time);
                for (int k = 0; k < 3; ++k) pos[i * 3 + k] = L.pos[k], color[i * 3 + k] = L.colorG[k] * level;
                reach[i] = L.radius;
            }
            const int n = look.flashes ? addFlashes(*look.flashes, s.center, s.radius, s.lightCount, pos, color, reach) : s.lightCount;
            glUniform1i(count_, n);
            if (n) glUniform3fv(pos_, n, pos), glUniform3fv(color_, n, color), glUniform1fv(radius_, n, reach);
            lamp_.at(s.center, s.radius), spots_.at(s.center, s.radius);
            glDepthMask(s.murky ? GL_TRUE : GL_FALSE);
            glBindVertexArray(g.vao);
            glDrawElements(GL_TRIANGLES, g.count, GL_UNSIGNED_INT, nullptr);
        }
        if (!ready) return;
        glDepthMask(GL_FALSE);
        glEnable(GL_CULL_FACE);
        glBindVertexArray(0);
    }

private:
    static constexpr const char* kVs = R"(#version 300 es
layout(location=0) in highp vec4 aPos;  // mundo del juego y profundidad del agua
uniform highp mat4 uVp;
uniform highp vec3 uEye;
uniform highp vec4 uScroll;
uniform highp float uUvScale;
uniform highp vec4 uSwellUv;
uniform highp vec2 uSwell;
out highp vec4 vUv;
out highp vec2 vSwell;
out highp vec4 vEye;                    // del agua al ojo, y profundidad
out highp vec3 vWorld;
void main() {
    vec2 uv = aPos.xy / uUvScale;
    vUv = vec4(uv, vec2(dot(uv, vec2(0.88, 0.475)), dot(uv, vec2(-0.475, 0.88))) * 1.37) + uScroll;  // waterLayerUv
    vSwell = vec2(dot(aPos.xy, uSwellUv.xy), dot(aPos.xy, uSwellUv.zw)) + uSwell;
    vWorld = aPos.xyz;
    vEye = vec4(EYE_OF(uEye) - aPos.xyz, aPos.w);
    gl_Position = TO_EYE(uVp * vec4(aPos.xyz, 1.0));
})";
    static constexpr const char* kFs = R"(#version 300 es
precision highp float;
in highp vec4 vUv;
in highp vec2 vSwell;
in highp vec4 vEye;
in highp vec3 vWorld;
uniform highp sampler2D uWaves;
uniform float uRange;
uniform vec3 uShallow, uDeep, uReflection;
uniform vec4 uOptics;                   // -, reflectividad, fresnel, orilla (principio)
uniform vec3 uMurk;                     // niebla del agua cerca y lejos, orilla (final)
uniform vec3 uAmbient, uDirColor, uDirVec;
uniform int uLightCount;
uniform highp vec3 uLightPos[8];
uniform vec3 uLightColor[8];
uniform highp float uLightRadius[8];
uniform vec2 uExposure;                 // lineal y en gamma
uniform vec3 uFogColor;
uniform vec3 uFog;
uniform vec4 uCine;
uniform vec4 uCellTint;
#ifdef RELIEF
const int uHasRelief = 0;               // los focos dan luz, sin el brillo de los relieves
void shineFrom(vec3 l, vec3 color, float level) {}
#endif
//SPOTIN
out vec4 oColor;                        // color por su opacidad, y 1 - lo que se ve de detrás
float sat(float v) { return clamp(v, 0.0, 1.0); }
void main() {
    vec4 w = (texture(uWaves, vUv.xy) * vec4(1.0, 1.0, 0.0, 0.0) + texture(uWaves, vUv.zw) * vec4(0.0, 0.0, 1.0, 1.0)) * 255.0;
    w = (w - 128.0) / 127.0 * uRange;
    vec2 wide = (texture(uWaves, vSwell).xy * 255.0 - 128.0) / 127.0 * uRange;
    float dist = length(vEye.xyz) + 1e-4;
    vec3 v = vEye.xyz / dist;
    v.z = abs(v.z);
    float path = vEye.w / max(v.z, 0.25);
    float murk = sat((path - uMurk.x) / max(uMurk.y - uMurk.x, 1e-3));
    float edge = sat((path / max(uMurk.y, 1e-3) - uOptics.w) / max(uMurk.z - uOptics.w, 1e-3));
    vec2 slope = (w.xy + w.zw) * (1.0 - sat(dist / FLAT)) + wide * SWELL_TALL;
    float sl = edge / sqrt(dot(slope, slope) + 1.0);
    vec3 n = normalize(vec3(-slope * sl, sl + 1.0));
    float nv = dot(n, v), g = 1.0 - sat(nv), g2 = g * g;
    float f = (uOptics.z + (1.0 - uOptics.z) * g2 * g2 * g) * edge;
    vec3 r = 2.0 * nv * n - v;
    // La luz de la celda, como cellLight, y el reflejo de cada lámpara
    vec3 lit = uAmbient + uDirColor * max(dot(n, uDirVec), 0.0), up = WALL * pow(min(uAmbient, vec3(1.0)), vec3(2.2));
    for (int i = 0; i < 8; ++i) {
        if (i >= uLightCount) break;
        highp vec3 d = uLightPos[i] - vWorld;
        highp float d2 = dot(d, d);
        float att = 1.0 - d2 / (uLightRadius[i] * uLightRadius[i]);
        if (att <= 0.0) continue;
        vec3 l = d / (sqrt(d2) + 1e-4);
        lit += uLightColor[i] * (att * max(dot(n, l), 0.0));
        float hit = sat(dot(r, l));
        hit *= hit, hit *= hit, hit *= hit, hit *= hit, hit *= hit, hit *= hit;  // a la 64
        if (hit > 0.0005) up += pow(uLightColor[i], vec3(2.2)) * (att * hit * LAMP_SHINE);
    }
    lit = max((lit + spotLight(n)) * uExposure.y, 0.0);
    lit = pow(min(lit, vec3(1.0)) + 0.6 * (1.0 - exp(-max(lit - 1.0, 0.0) / 0.6)), vec3(2.2));
    up = min(up * uExposure.x, vec3(1.0));
    vec3 body = pow(mix(uShallow, uDeep, murk), vec3(2.2)) * lit;
    vec3 c = body * murk * (1.0 - f) + mix(uReflection * lit, up, uOptics.y) * f;
    float through = (1.0 - murk) * (1.0 - f), a = 1.0 - through;
    // La imagen de la celda (graded, en main.cpp). El color va multiplicado por su opacidad, y el centro del contraste también
    c *= uCine.w;
    c = mix(vec3(dot(c, vec3(0.2126, 0.7152, 0.0722))), c, uCine.x);
    c = max(mix(vec3(uCine.y * a), c, uCine.z), 0.0);
    c = mix(c, dot(c, vec3(0.2126, 0.7152, 0.0722)) * uCellTint.rgb, uCellTint.a);
    float fog = uFog.y > uFog.x ? 1.0 - pow(sat((uFog.y - dist) / (uFog.y - uFog.x)), uFog.z) : 0.0;
    oColor = vec4(c * (1.0 - fog) + uFogColor * (fog * a), a);
})";
    struct Up {
        GLuint vao = 0, vbo = 0, ibo = 0;
        GLsizei count = 0;
        f3::WaterSurface surface;
    };
    std::vector<Up> up_;
    GLuint program_ = 0, waves_ = 0;
    float wavesRange_ = 1;
    LampUniforms lamp_;
    SpotUniforms spots_;
    GLint vp_ = -1, eye_ = -1, scroll_ = -1, uvScale_ = -1, swellUv_ = -1, swell_ = -1, range_ = -1, shallow_ = -1, deep_ = -1, reflection_ = -1, optics_ = -1, murk_ = -1,
          ambient_ = -1, dirColor_ = -1, dirVec_ = -1, count_ = -1, pos_ = -1, color_ = -1, radius_ = -1, exposure_ = -1, fogColor_ = -1, fog_ = -1, cine_ = -1, tint_ = -1;
};

}  // namespace fxgl
