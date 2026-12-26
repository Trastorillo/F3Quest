// Focos en los shaders del mundo: la luz del Pip-Boy, en todos y por píxel, y los de las lámparas (solo en el modo
// Quality). La misma cuenta que src/world/spot.h: si se cambia una, hay que cambiar la otra. Apagados no cuestan más que
// mirar si lo están.
#pragma once
#include <GLES3/gl3.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include "world/spot.h"

namespace fxgl {

// l: del punto al foco, normalizada. shape: coseno del borde, lo deprisa que se llena, lo que alumbra fuera del haz y 1/radio²
inline const char* spotCode() {
    return R"(
uniform int uLamp;             // 1: la del Pip-Boy llega a lo que se pinta
uniform highp vec3 uLampDir;
uniform vec3 uLampColor;
uniform highp vec4 uLampShape;
float spotLevel(highp vec3 l, highp float dist, highp vec3 dir, highp vec4 shape, highp float end) {
    float att = max(1.0 - float(dist * dist * shape.w), 0.0);
    highp float c = -dot(l, dir);
    float cone = float(clamp((c - shape.x) * shape.y, 0.0, 1.0));
    cone = cone * cone * (3.0 - 2.0 * cone) * float(clamp((end - c * dist) / SPOT_FADE, 0.0, 1.0));
    return max(cone, float(shape.z) * att) * att;
}
#ifdef RELIEF
uniform int uSpotCount;         // los de las lámparas
uniform highp vec3 uSpotPos[SPOTS];
uniform highp vec3 uSpotDir[SPOTS];
uniform vec3 uSpotColor[SPOTS];
uniform highp vec4 uSpotShape[SPOTS];
uniform highp float uSpotEnd[SPOTS];
#endif
)";
}
// Dentro: detrás de cellLight, que ya tiene el sitio del píxel
inline const char* insideSpotCode() {
    return R"(
uniform highp vec3 uLampPos;
vec3 oneSpot(vec3 n, highp vec3 at, highp vec3 dir, vec3 color, highp vec4 shape, highp float end) {
    highp vec3 d = at - vWorld;
    highp float dist = length(d) + 1e-4;
    highp vec3 l = d / dist;
    float k = spotLevel(l, dist, dir, shape, end);
    if (k <= 0.0) return vec3(0.0);
#ifdef RELIEF
    if (uHasRelief == 1) shineFrom(vec3(l), color, k);
#endif
    return color * (k * max(dot(n, vec3(l)), 0.0));
}
vec3 spotLight(vec3 n) {
    vec3 sum = uLamp == 1 ? oneSpot(n, uLampPos, uLampDir, uLampColor, uLampShape, 1e6) : vec3(0.0);
#ifdef RELIEF
    for (int i = 0; i < SPOTS; ++i) {
        if (i >= uSpotCount) break;
        highp vec3 d = uSpotPos[i] - vWorld;
        if (dot(d, d) * uSpotShape[i].w >= 1.0) continue;
        sum += oneSpot(n, uSpotPos[i], uSpotDir[i], uSpotColor[i], uSpotShape[i], uSpotEnd[i]);
    }
#endif
    return sum;
}
)";
}
// Fuera: las demás luces van por vértice, pero un haz por vértice saldría a trozos. El vértice solo dice por dónde le llega
// (vLamp: hacia la luz, y cuánto le da de frente, sin dividir por la distancia), y el haz se dibuja en el píxel
inline const char* outsideLampVertexCode() {
    return R"(
uniform highp vec3 uLampPos;
out highp vec4 vLamp;
#ifdef RELIEF
out highp vec3 vAt;    // para los focos de las lámparas
out vec3 vNrm;
#endif
void lampAt(highp vec3 world, highp vec3 n) {
    highp vec3 d = uLampPos - world;
    vLamp = vec4(d, dot(n, d));
#ifdef RELIEF
    vAt = world, vNrm = n;
#endif
}
)";
}
inline const char* outsideLampCode() {
    return R"(
#ifdef RELIEF
in highp vec3 vAt;
in vec3 vNrm;
#endif
in highp vec4 vLamp;
// Los de las lámparas, sin brillo: con normales del relieve o de la superficie
vec3 lampSpots(vec3 n) {
    vec3 sum = vec3(0.0);
#ifdef RELIEF
    for (int i = 0; i < SPOTS; ++i) {
        if (i >= uSpotCount) break;
        highp vec3 d = uSpotPos[i] - vAt;
        highp float d2 = dot(d, d);
        if (d2 * uSpotShape[i].w >= 1.0) continue;  // casi todos: lo que se pinta es grande y la lámpara, no
        highp float dist = sqrt(d2) + 1e-4;
        highp vec3 l = d / dist;
        sum += uSpotColor[i] * (spotLevel(l, dist, uSpotDir[i], uSpotShape[i], uSpotEnd[i]) * max(dot(n, vec3(l)), 0.0));
    }
#endif
    return sum;
}
// lit: la luz que ya tiene (lineal). front: por si el relieve dice otra cosa; negativo, la del vértice. more: la de otros
// focos. Se suma en gamma, como dentro
vec3 withLamp(vec3 lit, float front, vec3 more) {
    if (uLamp == 1) {
        highp float dist = length(vLamp.xyz) + 1e-4;
        more += uLampColor * (spotLevel(vLamp.xyz / dist, dist, uLampDir, uLampShape, 1e6) * (front >= 0.0 ? front : max(float(vLamp.w / dist), 0.0)));
    }
    if (more.r + more.g + more.b <= 0.0) return lit;
    return max(lit, pow(min(pow(max(lit, 0.0), vec3(1.0 / 2.2)) + more, vec3(1.6)), vec3(2.2)));
}
)";
}
inline std::string spotDefines() {
    return "#define SPOTS " + std::to_string(f3::kSpotsPerObject) + "\n#define SPOT_FADE " + std::to_string(f3::kSpotEndFade) + "\n";
}

// Los uniformes de la del Pip-Boy, en el programa que sea
class LampUniforms {
public:
    void find(GLuint program) {
        on_ = glGetUniformLocation(program, "uLamp"), pos_ = glGetUniformLocation(program, "uLampPos"), dir_ = glGetUniformLocation(program, "uLampDir");
        color_ = glGetUniformLocation(program, "uLampColor"), shape_ = glGetUniformLocation(program, "uLampShape");
    }
    // Con el programa puesto, una vez por ojo. nullptr: apagada. level: por cuánto va, para quitarle la exposición de la sala
    void set(const f3::SpotLight* s, float level = 1) {
        lamp_ = s, sent_ = 0;
        glUniform1i(on_, 0);
        if (!s) return;
        glUniform3fv(pos_, 1, s->pos);
        glUniform3fv(dir_, 1, s->dir);
        glUniform3f(color_, s->colorG[0] * level, s->colorG[1] * level, s->colorG[2] * level);
        glUniform4f(shape_, s->cosOut, s->edge, s->spill, 1 / (s->radius * s->radius));
    }
    // Por cada cosa que se pinta: ¿le llega?
    void at(const float center[3], float radius) {
        if (!lamp_) return;
        const int on = f3::spotReaches(*lamp_, center, radius) ? 1 : 0;
        if (on != sent_) glUniform1i(on_, sent_ = on);
    }

private:
    GLint on_ = -1, pos_ = -1, dir_ = -1, color_ = -1, shape_ = -1;
    const f3::SpotLight* lamp_ = nullptr;
    int sent_ = 0;
};

// Los de las lámparas (programa de interiores, modo Quality)
class SpotUniforms {
public:
    void find(GLuint program) {
        auto u = [&](const char* n) { return glGetUniformLocation(program, n); };
        count_ = u("uSpotCount"), pos_ = u("uSpotPos"), dir_ = u("uSpotDir"), color_ = u("uSpotColor"), shape_ = u("uSpotShape"), end_ = u("uSpotEnd");
        sent_ = -1;
    }
    // Por cada escena, con el programa puesto: los que se van a ver. seconds: para los que parpadean con su lámpara
    template <class Frustum>
    void begin(const f3::CellScene& scene, const Frustum& view, double seconds) {
        if (count_ < 0) return;
        scene_ = &scene, seconds_ = seconds, last_ = -1;
        on_ = f3::spotsOn(scene);
        on_.erase(std::remove_if(on_.begin(), on_.end(), [&](const f3::SpotLight* s) { return !view.sphere(s->pos, s->radius); }), on_.end());
    }
    // Fuera, con los de varias celdas ya elegidos. Se van apagando en el último cuarto de far, para que no salgan de golpe
    void begin(const std::vector<const f3::SpotLight*>& on, const float eye[3], float far) {
        if (count_ < 0) return;
        scene_ = nullptr, last_ = -1, on_ = on, far_ = far;
        std::copy(eye, eye + 3, eye_);
    }
    // Los que llegan a algo
    void none() { if (count_ >= 0 && sent_ != 0) glUniform1i(count_, sent_ = 0); }
    void at(const float center[3], float radius) {
        if (count_ < 0) return;
        const f3::SpotLight* near[f3::kSpotsPerObject];
        const int n = on_.empty() ? 0 : f3::spotsNear(on_, center, radius, near);
        if (n != sent_) glUniform1i(count_, sent_ = n);
        if (!n || (n == last_ && std::equal(near, near + n, was_))) return;
        last_ = n, std::copy(near, near + n, was_);
        float pos[3 * f3::kSpotsPerObject], dir[3 * f3::kSpotsPerObject], color[3 * f3::kSpotsPerObject], shape[4 * f3::kSpotsPerObject], end[f3::kSpotsPerObject];
        for (int i = 0; i < n; ++i) {
            const f3::SpotLight& s = *near[i];
            const float level = scene_ ? f3::spotPulse(*scene_, s, seconds_) : closeness(s);
            for (int k = 0; k < 3; ++k) pos[i * 3 + k] = s.pos[k], dir[i * 3 + k] = s.dir[k], color[i * 3 + k] = s.colorG[k] * level;
            shape[i * 4] = s.cosOut, shape[i * 4 + 1] = s.edge, shape[i * 4 + 2] = s.spill, shape[i * 4 + 3] = 1 / (s.radius * s.radius);
            end[i] = s.end;
        }
        glUniform3fv(pos_, n, pos), glUniform3fv(dir_, n, dir), glUniform3fv(color_, n, color);
        glUniform4fv(shape_, n, shape), glUniform1fv(end_, n, end);
    }

private:
    float closeness(const f3::SpotLight& s) const {
        const float d[3] = {s.pos[0] - eye_[0], s.pos[1] - eye_[1], s.pos[2] - eye_[2]};
        return std::clamp((far_ - std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2])) / (far_ * 0.25f), 0.0f, 1.0f);
    }
    float eye_[3] = {0, 0, 0}, far_ = 1;
    GLint count_ = -1, pos_ = -1, dir_ = -1, color_ = -1, shape_ = -1, end_ = -1;
    int sent_ = -1, last_ = -1;
    const f3::SpotLight* was_[f3::kSpotsPerObject] = {};  // los últimos enviados
    const f3::CellScene* scene_ = nullptr;
    std::vector<const f3::SpotLight*> on_;
    double seconds_ = 0;
};

}  // namespace fxgl
