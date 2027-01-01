#include "world/sun_shadow.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace f3 {

void SunShadow::aim(const float at[3], const float toSun[3], float far) {
    reach = far;
    std::memcpy(center, at, sizeof center), std::memcpy(sun, toSun, sizeof sun);
    // El sol va de este a oeste: nunca se acerca al norte, así que sirve para saber qué es "arriba" en el mapa
    float r[3] = {toSun[2], 0, -toSun[0]};  // norte x sol
    const float l = std::sqrt(r[0] * r[0] + r[2] * r[2]) + 1e-9f;
    r[0] /= l, r[2] /= l;
    const float u[3] = {toSun[1] * r[2] - toSun[2] * r[1], toSun[2] * r[0] - toSun[0] * r[2], toSun[0] * r[1] - toSun[1] * r[0]};
    const float half = 0.5f / reach, deep = -0.5f / depth(), texel = 1.0f / float(side());
    for (int k = 0; k < 3; ++k) m[k * 4] = r[k] * half, m[k * 4 + 1] = u[k] * half, m[k * 4 + 2] = toSun[k] * deep, m[k * 4 + 3] = 0;
    for (int row = 0; row < 3; ++row) {
        const float c = m[row] * at[0] + m[4 + row] * at[1] + m[8 + row] * at[2];
        // A puntos enteros: al andar, los bordes de las sombras no bailan
        m[12 + row] = 0.5f - (row < 2 ? std::floor(c / texel) * texel : c);
    }
    m[15] = 1;
}

bool SunShadow::stale(const float at[3], const float toSun[3], bool flying) const {
    if (m[15] == 0) return true;
    const float d[3] = {at[0] - center[0], at[1] - center[1], at[2] - center[2]};
    const float moved = wide() ? kWideMoved : flying ? kFlyMoved : kMoved;
    return d[0] * d[0] + d[1] * d[1] + d[2] * d[2] > moved * moved || toSun[0] * sun[0] + toSun[1] * sun[1] + toSun[2] * sun[2] < (wide() ? kWideTurned : kTurned);
}

void SunShadow::project(const float w[3], float out[3]) const {
    for (int row = 0; row < 3; ++row) out[row] = m[row] * w[0] + m[4 + row] * w[1] + m[8 + row] * w[2] + m[12 + row];
}

bool SunShadow::covers(const float at[3], float radius) const {
    float p[3];
    project(at, p);
    const float more = radius * 0.5f / reach;
    return p[0] > -more && p[0] < 1 + more && p[1] > -more && p[1] < 1 + more;
}

bool SunShadow::takes(const Placement& p) const {
    if (wide()) return casts(p) && p.radius >= kWideLeast && covers(p.center, p.radius);
    return casts(p) && p.radius >= kSmall * std::hypot(p.center[0] - center[0], p.center[1] - center[1]) && covers(p.center, p.radius);
}

bool SunShadow::casts(const std::string& key) {
    if (key.rfind("terreno ", 0) == 0) return false;  // las cuestas ya se oscurecen solas según miran al sol
    if (key.rfind("techos ", 0) == 0) return false;
    for (const char* no : {"effects\\", "grass", "marker", "\\sky", "water", "decal", "shadow", "fxlight", "fxglow"})
        if (key.find(no) != std::string::npos) return false;
    return true;
}

void SunDepth::build(const SunShadow& s, const CellScene& scene, const std::vector<Image>& images, const std::function<bool(size_t)>& pick) {
    const int n = s.side();
    at_ = s, drawn = 0, triangles = 0;
    depth_.assign(size_t(n) * n, 1.0f);
    std::vector<float> at;
    for (const Placement& p : scene.placements) {
        if (pick ? !pick(size_t(&p - scene.placements.data())) : !s.takes(p)) continue;
        if (size_t(p.model) < scene.modelKeys.size() && (scene.modelKeys[size_t(p.model)].empty() || !SunShadow::casts(scene.modelKeys[size_t(p.model)]))) continue;
        ++drawn;
        const NifModel& model = scene.models[size_t(p.model)];
        for (size_t si = 0; si < model.shapes.size(); ++si) {
            const NifShape& f = model.shapes[si];
            if (!SunShadow::casts(f)) continue;
            const int ti = scene.shapeTexture[size_t(p.model)][si];
            const Image* cut = f.alphaTest && ti >= 0 && images[size_t(ti)].width > 0 && !f.uvs.empty() ? &images[size_t(ti)] : nullptr;
            triangles += long(f.indices.size() / 3);
            at.resize(f.positions.size());
            for (size_t i = 0; i + 2 < f.positions.size(); i += 3) {
                const float* v = &f.positions[i];
                float w[3];
                for (int k = 0; k < 3; ++k) w[k] = p.m[k] * v[0] + p.m[4 + k] * v[1] + p.m[8 + k] * v[2] + p.m[12 + k];
                s.project(w, &at[i]);
                at[i] *= n, at[i + 1] *= n;
            }
            for (size_t t = 0; t + 2 < f.indices.size(); t += 3) {
                const float* a = &at[f.indices[t] * 3u], *b = &at[f.indices[t + 1] * 3u], *c = &at[f.indices[t + 2] * 3u];
                const float area = (b[0] - a[0]) * (c[1] - a[1]) - (c[0] - a[0]) * (b[1] - a[1]);
                if (std::fabs(area) < 1e-9f) continue;
                const float zx = ((b[2] - a[2]) * (c[1] - a[1]) - (c[2] - a[2]) * (b[1] - a[1])) / area, zy = ((c[2] - a[2]) * (b[0] - a[0]) - (b[2] - a[2]) * (c[0] - a[0])) / area;
                const float push = std::min(2 * std::max(std::fabs(zx), std::fabs(zy)), 60 / s.depth()) + 4.0f / 65535;  // glPolygonOffset(2, 4)
                const int x0 = std::max(0, int(std::min({a[0], b[0], c[0]}) - 0.5f)), x1 = std::min(n - 1, int(std::max({a[0], b[0], c[0]}) + 0.5f));
                const int y0 = std::max(0, int(std::min({a[1], b[1], c[1]}) - 0.5f)), y1 = std::min(n - 1, int(std::max({a[1], b[1], c[1]}) + 0.5f));
                for (int y = y0; y <= y1; ++y)
                    for (int x = x0; x <= x1; ++x) {
                        const float px = float(x) + 0.5f, py = float(y) + 0.5f;
                        const float w0 = ((b[0] - px) * (c[1] - py) - (c[0] - px) * (b[1] - py)) / area, w1 = ((c[0] - px) * (a[1] - py) - (a[0] - px) * (c[1] - py)) / area, w2 = 1 - w0 - w1;
                        if (w0 < 0 || w1 < 0 || w2 < 0) continue;
                        if (cut) {
                            const float* ua = &f.uvs[f.indices[t] * 2u], *ub = &f.uvs[f.indices[t + 1] * 2u], *uc = &f.uvs[f.indices[t + 2] * 2u];
                            const float u = w0 * ua[0] + w1 * ub[0] + w2 * uc[0], v = w0 * ua[1] + w1 * ub[1] + w2 * uc[1];
                            const int tx = std::min(cut->width - 1, int((u - std::floor(u)) * float(cut->width))), ty = std::min(cut->height - 1, int((v - std::floor(v)) * float(cut->height)));
                            if (cut->rgba[(size_t(ty) * size_t(cut->width) + size_t(tx)) * 4 + 3] < f.alphaRef) continue;
                        }
                        float& d = depth_[size_t(y) * n + size_t(x)];
                        d = std::min(d, std::clamp(w0 * a[2] + w1 * b[2] + w2 * c[2] + push, 0.0f, 1.0f));
                    }
            }
        }
    }
}

float SunDepth::seen(const float world[3], const float normal[3], float far) const {
    const int n = at_.side();
    float w[3], p[3];
    for (int k = 0; k < 3; ++k) w[k] = world[k] + normal[k] * (at_.wide() ? SunShadow::kWideLift : SunShadow::kLift);
    at_.project(w, p);
    const float edge = std::clamp(std::min(1 - 2 * std::max(std::fabs(p[0] - 0.5f), std::fabs(p[1] - 0.5f)), at_.wide() ? 1.0f : 1 - far / SunShadow::kReach) / SunShadow::kFade, 0.0f, 1.0f);
    const float past = beyond && edge < 1 ? beyond->seen(world, normal, far) : 1.0f;
    if (edge <= 0) return past;
    const float z = std::min(p[2], 1.0f), soft = at_.wide() ? 0 : SunShadow::kSoft * std::clamp((SunShadow::kNear - far) / SunShadow::kBlend, 0.0f, 1.0f);
    float sum = 0;
    for (int i = 0; i < 4; ++i) {
        const float x = p[0] * n - 0.5f + (i & 1 ? 1 : -1) * soft, y = p[1] * n - 0.5f + (i & 2 ? 1 : -1) * soft;
        const int xi = int(std::floor(x)), yi = int(std::floor(y));
        for (int j = 0; j < 4; ++j) {  // como la gráfica: compara y luego mezcla
            const int tx = std::clamp(xi + (j & 1), 0, n - 1), ty = std::clamp(yi + (j >> 1), 0, n - 1);
            const float ax = x - std::floor(x), ay = y - std::floor(y);
            sum += (j & 1 ? ax : 1 - ax) * (j >> 1 ? ay : 1 - ay) * (z <= depth_[size_t(ty) * n + size_t(tx)] ? 0.25f : 0.0f);
        }
    }
    return past + (sum - past) * edge;
}

}  // namespace f3
