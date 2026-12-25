#include "world/exposure.h"

#include <algorithm>
#include <cmath>

#include "world/lighting.h"

namespace f3 {

// Luminosidad (con la medida de sceneLuminance) que se da por bien iluminada, por unidad de la objetivo de la IMGS:
// con la del Refugio (1,3), unos 0,2, la de los pasillos que ya se veían bien en las gafas
constexpr float kRefPerTarget = 0.16f;

float sceneLuminance(const CellScene& scene, const CollisionWorld& cw, const float eye[3], float yaw, const PointLight* lamp) {
    // 5 x 3 rayos en un abanico de ±50° a los lados y de -35° a +15° en vertical (más suelo y paredes que techo)
    constexpr float kAlbedo = 0.35f;  // media de las texturas del Refugio, en lineal
    float sum = 0;
    int n = 0;
    for (int iy = 0; iy < 3; ++iy)
        for (int ix = 0; ix < 5; ++ix) {
            const float a = yaw + (float(ix) - 2) * 0.436f, p = -0.61f + float(iy) * 0.436f;
            const float dir[3] = {std::sin(a) * std::cos(p), std::cos(a) * std::cos(p), std::sin(p)};
            CollisionWorld::RayHit h;
            if (!cw.raycast(eye, dir, 2000, h)) continue;
            const float at[3] = {eye[0] + dir[0] * h.t, eye[1] + dir[1] * h.t, eye[2] + dir[2] * h.t};
            Placement probe;
            std::copy(at, at + 3, probe.center);
            probe.radius = 1;
            relight(scene, probe);
            float l[3];
            float extra[3] = {0, 0, 0};
            if (lamp) {
                const float d[3] = {lamp->pos[0] - at[0], lamp->pos[1] - at[1], lamp->pos[2] - at[2]};
                const float d2 = d[0] * d[0] + d[1] * d[1] + d[2] * d[2], att = 1 - d2 / (lamp->radius * lamp->radius);
                const float nl = (h.n[0] * d[0] + h.n[1] * d[1] + h.n[2] * d[2]) / (std::sqrt(d2) + 1e-4f);
                if (att > 0 && nl > 0) for (int k = 0; k < 3; ++k) extra[k] = lamp->colorG[k] * att * nl;
            }
            pixelLight(scene, probe, at, h.n, extra, l);
            sum += 0.2126f * l[0] + 0.7152f * l[1] + 0.0722f * l[2];
            ++n;
        }
    return n ? kAlbedo * sum / float(n) : -1.0f;
}

float AutoExposure::update(float lum, float dt, float target, float speed, float maxGain) {
    if (lum < 0) return gain;
    if (adapted < 0) adapted = lum;
    // speed es lo que falta por adaptar al cabo de un segundo (0,3 en el Refugio: el 70 % en un segundo)
    const float keep = std::pow(std::clamp(speed, 0.01f, 0.99f), std::max(0.0f, dt));
    adapted = adapted * keep + lum * (1 - keep);
    // El juego divide la imagen por la luminosidad adaptada (todo acaba con el mismo brillo medio). Aquí no hay
    // imagen HDR ni su tope: dividir del todo quemaba los pasillos bien iluminados. Se adapta a medias (raíz
    // cuadrada) hacia una luminosidad de referencia proporcional a la objetivo de la imagen, y solo para aclarar.
    const float ref = kRefPerTarget * target;
    const float want = std::sqrt(ref / std::max(adapted, 0.005f));
    gain = std::clamp(want, 1.0f, std::max(1.0f, maxGain));
    return gain;
}

}  // namespace f3
