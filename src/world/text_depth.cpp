#include "world/text_depth.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace f3 {

namespace {

void apply(const float m[16], const float p[3], float o[3]) {
    for (int r = 0; r < 3; ++r) o[r] = m[r] * p[0] + m[4 + r] * p[1] + m[8 + r] * p[2] + m[12 + r];
}
float dot(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

constexpr float kInFront = 0.05f;  // más cerca que esto está en la cara o detrás: no cuenta
constexpr float kMargin = 0.08f;   // tangente: los ojos no están en el centro de la cabeza

}  // namespace

TextPanel TextPanel::upright(float yaw, float width, float height, float dist, float dy) {
    TextPanel p;
    const float s = std::sin(yaw), c = std::cos(yaw);
    p.fwd[0] = -s, p.fwd[1] = 0, p.fwd[2] = -c;
    p.right[0] = c, p.right[1] = 0, p.right[2] = -s;
    p.y = dy / dist;
    p.halfW = width / 2 / dist, p.halfH = height / 2 / dist;
    p.dist = dist;
    return p;
}

void TextDepth::begin(const float eye[3]) {
    std::memcpy(eye_, eye, sizeof eye_);
    solids_.clear();
    staged_.clear();
    tops_.clear();
}

void TextDepth::view(const float head[3], const float toStage[16]) {
    std::memcpy(head_, head, sizeof head_);
    std::memcpy(toStage_, toStage, sizeof toStage_);
    staged_ = solids_;
    for (Solid& s : staged_)
        for (float* c : s.c) {
            const float w[3] = {c[0], c[1], c[2]};
            apply(toStage_, w, c);
        }
}

// Cada vértice va a los huesos que de verdad lo mueven. Se mide una vez por modelo.
const std::vector<TextDepth::Box>& TextDepth::boxes(const CellScene& scene, const Placement& p, size_t nodes) {
    const size_t mi = size_t(p.model);
    std::string key = (mi < scene.modelKeys.size() ? scene.modelKeys[mi] : std::string()) + "|" + std::to_string(p.baseId) + "|" + std::to_string(nodes);
    if (auto it = boxes_.find(key); it != boxes_.end()) return it->second;
    if (boxes_.size() > 200) boxes_.clear();
    std::vector<Box> all(nodes);
    for (size_t i = 0; i < nodes; ++i) {
        all[i].node = int(i);
        for (int k = 0; k < 3; ++k) all[i].lo[k] = 1e30f, all[i].hi[k] = -1e30f;
    }
    for (const NifShape& sh : scene.models[mi].shapes) {
        const NifSkin& s = sh.skin;
        for (size_t v = 0; v * 3 + 2 < sh.rawPositions.size() && v * 4 + 3 < s.vBone.size(); ++v)
            for (size_t k = 0; k < 4; ++k) {
                const size_t b = s.vBone[v * 4 + k];
                if (s.vWeight[v * 4 + k] < 0.3f || b >= s.node.size() || b >= s.boneSkin.size()) continue;
                if (s.node[b] < 0 || size_t(s.node[b]) >= nodes) continue;
                float q[3];
                s.boneSkin[b].apply(&sh.rawPositions[v * 3], q);
                Box& x = all[size_t(s.node[b])];
                for (int c = 0; c < 3; ++c) x.lo[c] = std::min(x.lo[c], q[c]), x.hi[c] = std::max(x.hi[c], q[c]);
            }
    }
    all.erase(std::remove_if(all.begin(), all.end(), [](const Box& b) { return b.hi[0] < b.lo[0]; }), all.end());
    return boxes_[key] = std::move(all);
}

void TextDepth::addActor(const CellScene& scene, const Placement& p, const std::vector<NifXform>& world) {
    if (p.model < 0 || size_t(p.model) >= scene.models.size() || world.empty()) return;
    if (std::hypot(p.m[12] - eye_[0], p.m[13] - eye_[1]) > 300) return;  // más de 4 m
    Top top{{0, 0, -1e30f}};
    for (const Box& b : boxes(scene, p, world.size())) {
        Solid s;
        for (int i = 0; i < 8; ++i) {
            const float c[3] = {i & 1 ? b.hi[0] : b.lo[0], i & 2 ? b.hi[1] : b.lo[1], i & 4 ? b.hi[2] : b.lo[2]};
            float a[3], w[3];
            world[size_t(b.node)].apply(c, a);
            apply(p.m, a, w);
            if (w[2] > top.pos[2]) top.pos[2] = w[2];
            std::memcpy(s.c[i], w, sizeof w);
        }
        solids_.push_back(s);
    }
    if (top.pos[2] < -1e29f) return;
    // En planta, encima de la cabeza; las criaturas sin ese hueso, encima de su sitio
    float a[3] = {0, 0, 0}, w[3];
    if (p.model >= 0 && size_t(p.model) < scene.modelRig.size() && scene.modelRig[size_t(p.model)] >= 0) {
        const NifModel& sk = *scene.rigs[size_t(scene.modelRig[size_t(p.model)])].skeleton;
        if (const int h = sk.findNode("Bip01 Head"); h >= 0 && size_t(h) < world.size()) std::memcpy(a, world[size_t(h)].t, sizeof a);
    }
    apply(p.m, a, w);
    top.pos[0] = w[0], top.pos[1] = w[1];
    tops_[p.refId] = top;
}

void TextDepth::addPoint(const float world[3]) {
    Solid s;
    apply(toStage_, world, s.c[0]);
    for (int i = 1; i < 8; ++i) std::memcpy(s.c[i], s.c[0], sizeof s.c[0]);
    staged_.push_back(s);
}

float TextDepth::nearest(const TextPanel& p) const {
    const float* at = origin(p);
    float best = kReach;
    for (const Solid& s : staged_) {
        float x0 = 1e30f, x1 = -1e30f, y0 = 1e30f, y1 = -1e30f, z = 1e30f;
        for (const float* c : s.c) {
            const float d[3] = {c[0] - at[0], c[1] - at[1], c[2] - at[2]};
            const float f = dot(d, p.fwd);
            if (f < kInFront) continue;
            const float x = dot(d, p.right) / f, y = dot(d, p.up) / f;
            x0 = std::min(x0, x), x1 = std::max(x1, x), y0 = std::min(y0, y), y1 = std::max(y1, y), z = std::min(z, f);
        }
        if (z < best && x1 > p.x - p.halfW - kMargin && x0 < p.x + p.halfW + kMargin && y1 > p.y - p.halfH - kMargin &&
            y0 < p.y + p.halfH + kMargin)
            best = z;
    }
    if (!ray) return best;
    // Paredes, puertas y muebles. toStage_ es un giro con escala: su traspuesta lo deshace
    const float k2 = toStage_[0] * toStage_[0] + toStage_[1] * toStage_[1] + toStage_[2] * toStage_[2];
    if (!(k2 > 0)) return best;
    const float k = std::sqrt(k2);
    float from[3];
    const float h[3] = {at[0] - toStage_[12], at[1] - toStage_[13], at[2] - toStage_[14]};
    for (int c = 0; c < 3; ++c) from[c] = dot(&toStage_[c * 4], h) / k2;
    for (int i = 0; i < 5; ++i) {
        const unsigned n = unsigned(i) * 4 + turn_ % 4;  // 20 puntos: cuatro filas de cinco, salteados
        const float x = p.x + p.halfW * (float(n % 5) / 2 - 1), y = p.y + p.halfH * (float(n / 5) * 2 / 3 - 1);
        float d[3], w[3];
        for (int c = 0; c < 3; ++c) d[c] = p.fwd[c] + p.right[c] * x + p.up[c] * y;
        const float l = std::sqrt(dot(d, d));
        for (int c = 0; c < 3; ++c) w[c] = dot(&toStage_[c * 4], d) / (k * l);
        const float t = ray(from, w, best * l / k);
        if (t >= 0) best = std::min(best, std::max(t * k / l, kInFront));
    }
    return best;
}

float TextDepth::update(float dt, const std::vector<TextPanel>& shown) {
    if (shown.empty()) {
        shown_ = still_ = false;
        return cap_;
    }
    float free = kReach, own = 0;
    ++turn_;
    for (const TextPanel& p : shown) free = std::min(free, nearest(p)), own = std::max(own, p.dist);
    // Más allá de la distancia propia de los carteles no hay nada que mover
    const float want = std::clamp(free * kGap, kNearest, own);
    // Un menú quieto empieza a la distancia que toca ahora, y de ahí solo se acerca
    bool still = false;
    for (const TextPanel& p : shown) still = still || p.still;
    if (still && !still_) shown_ = false;
    still_ = still;
    if (!shown_) {
        cap_ = want, farther_ = 0;
    } else if (want <= cap_) {
        cap_ += (want - cap_) * (1 - std::exp(-dt / 0.06f));
        cap_ = std::min(cap_, std::max(kNearest, free * 0.96f));  // ni un fotograma detrás
        farther_ = 0;
    } else if (!still && (want > cap_ * 1.06f || farther_ > 0.6f)) {
        // Se aleja solo si lo que estorbaba lleva un rato sin estar: los gestos al hablar no lo mueven
        if ((farther_ += dt) > 0.6f) cap_ += (want - cap_) * (1 - std::exp(-dt / 0.4f));
        if (want - cap_ < 0.005f) farther_ = 0;
    } else {
        farther_ = 0;
    }
    shown_ = true;
    return cap_;
}

void TextDepth::modelAt(const TextPanel& p, float dist, float o[16]) const {
    for (int c = 0; c < 3; ++c) {
        o[c] = p.right[c] * 2 * p.halfW * dist;
        o[4 + c] = p.up[c] * 2 * p.halfH * dist;
        o[8 + c] = -p.fwd[c];
        o[12 + c] = origin(p)[c] + (p.fwd[c] + p.right[c] * p.x + p.up[c] * p.y) * dist;
    }
    o[3] = o[7] = o[11] = 0, o[15] = 1;
}

bool TextDepth::above(uint32_t ref, float dt, float pitch, float ceiling, TextPanel& p) {
    const auto it = tops_.find(ref);
    if (it == tops_.end()) {
        named_ = 0;
        return false;
    }
    if (named_ != ref) std::memcpy(anchor_, it->second.pos, sizeof anchor_);
    named_ = ref;
    const float k = 1 - std::exp(-dt / 0.15f);  // respira y mueve la cabeza: el nombre no tiembla con ella
    for (int c = 0; c < 3; ++c) anchor_[c] += (it->second.pos[c] - anchor_[c]) * k;
    float a[3];
    apply(toStage_, anchor_, a);
    const float dx = a[0] - head_[0], dz = a[2] - head_[2], d = std::hypot(dx, dz);
    if (d < 0.15f) return false;
    p.fwd[0] = dx / d, p.fwd[1] = 0, p.fwd[2] = dz / d;
    p.right[0] = -p.fwd[2], p.right[1] = 0, p.right[2] = p.fwd[0];
    p.x = 0;
    const float reach = 20 * 3.14159265f / 180;
    p.y = (a[1] - head_[1] + 0.04f) / d + p.halfH;
    p.y = std::clamp(p.y, std::tan(std::clamp(pitch - reach, -1.2f, 1.2f)), std::tan(std::clamp(pitch + reach, -1.2f, 1.2f)));
    p.y = std::min(p.y, ceiling);
    return true;
}

}  // namespace f3
