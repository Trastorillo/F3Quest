#include "world/fx.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "world/weather.h"

namespace f3 {
namespace {

constexpr float kMaxStep = 1.0f / 15;   // un tirón no hace saltar las partículas
constexpr float kWarmStep = 0.1f, kWarmMax = 12;
constexpr float kNearFade = 45;         // lo que está pegado a la cara (~60 cm) se desvanece: en VR taparía un ojo

float dot3(const float* a, const float* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
void cross3(const float* a, const float* b, float* o) {
    const float r[3] = {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
    std::memcpy(o, r, sizeof(r));
}
bool unit(float* v) {
    const float l = std::sqrt(dot3(v, v));
    if (l < 1e-6f) return false;
    for (int k = 0; k < 3; ++k) v[k] /= l;
    return true;
}
float clamp01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
uint8_t byte(float v) { return uint8_t(clamp01(v) * 255 + 0.5f); }
// Giro de una matriz a un vector, sin escala
void turn(const NifXform& x, const float* v, float* o) {
    float r[3];
    for (int i = 0; i < 3; ++i) r[i] = x.r[i * 3] * v[0] + x.r[i * 3 + 1] * v[1] + x.r[i * 3 + 2] * v[2];
    std::memcpy(o, r, sizeof(r));
}
void turnBack(const NifXform& x, const float* v, float* o) {
    float r[3];
    for (int i = 0; i < 3; ++i) r[i] = x.r[i] * v[0] + x.r[3 + i] * v[1] + x.r[6 + i] * v[2];
    std::memcpy(o, r, sizeof(r));
}
// Matriz de una colocación (columnas) como transformación rígida con escala
NifXform placeXform(const float m[16]) {
    NifXform x;
    x.s = std::sqrt(m[0] * m[0] + m[1] * m[1] + m[2] * m[2]);
    const float inv = x.s > 1e-9f ? 1 / x.s : 0;
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) x.r[r * 3 + c] = m[c * 4 + r] * inv;
        x.t[r] = m[12 + r];
    }
    return x;
}
void quatRows(const float q[4], float r[9]) {
    float w = q[0], x = q[1], y = q[2], z = q[3];
    const float n = std::sqrt(w * w + x * x + y * y + z * z);
    if (n > 0) w /= n, x /= n, y /= n, z /= n;
    r[0] = 1 - 2 * (y * y + z * z); r[1] = 2 * (x * y - w * z);     r[2] = 2 * (x * z + w * y);
    r[3] = 2 * (x * y + w * z);     r[4] = 1 - 2 * (x * x + z * z); r[5] = 2 * (y * z - w * x);
    r[6] = 2 * (x * z - w * y);     r[7] = 2 * (y * z + w * x);     r[8] = 1 - 2 * (x * x + y * y);
}
NifXform animated(const FxNode& n, NifXform local, double time) {
    KfKey k;
    sampleKfTrack(n.track, n.clock.at(time), k);
    if (k.hasT) std::memcpy(local.t, k.t, sizeof(local.t));
    if (k.hasR) quatRows(k.q, local.r);
    if (k.hasS) local.s = k.s;
    return local;
}
// Ejes de lo que va paralelo a la pantalla: z hacia quien mira. Como en el juego, dependen de hacia dónde se mira y no de
// dónde se está: así no dan la vuelta al pasar a su lado. Lo único que no siguen es la cabeza ladeada, que en un monitor no existe.
void screenAxes(const FxView& v, float x[3], float y[3], float z[3]) {
    for (int k = 0; k < 3; ++k) z[k] = -v.fwd[k];
    if (!unit(z)) z[0] = 0, z[1] = -1, z[2] = 0;
    const float up[3] = {0, 0, 1};
    cross3(up, z, x);
    for (int k = 0; k < 3; ++k) x[k] += 0.1f * v.side[k];  // mirando recto arriba o abajo manda la cabeza, sin saltos
    const float d = dot3(x, z);
    for (int k = 0; k < 3; ++k) x[k] -= d * z[k];
    if (!unit(x)) {
        const float ahead[3] = {0, 1, 0};
        cross3(ahead, z, x);
        unit(x);
    }
    cross3(z, x, y);
}
// Distancia del ojo a un disco de radio r que mira a la pantalla: depth, de frente; side2, lo apartado, al cuadrado
float discDistance(float depth, float side2, float r) {
    const float out = std::max(0.0f, std::sqrt(std::max(0.0f, side2)) - r);
    return std::sqrt(depth * depth + out * out);
}
float nearFade(float dist) { return clamp01(dist / kNearFade - 0.35f); }
bool facesScreen(int billboard) { return billboard >= 0 && (billboard & 7) == 2; }  // RIGID_FACE_CAMERA

// Giro que pone el nodo (eje Z de frente, Y arriba) hacia el ojo. eye y up, en su propio espacio.
NifXform towards(int mode, const float eye[3], const float up[3]) {
    NifXform x;
    if (mode == 5) {  // siempre de pie: el Z del mundo arriba y su eje Y hacia el ojo, sin contar el giro del nodo
        const float h = dot3(eye, up);
        float y[3] = {eye[0] - h * up[0], eye[1] - h * up[1], eye[2] - h * up[2]}, r[3];
        if (!unit(y)) return x;
        cross3(up, y, r);  // en espejo, como el juego: las llamas de una sola cara miran a -Y y así se ven
        for (int k = 0; k < 3; ++k) x.r[k * 3] = r[k], x.r[k * 3 + 1] = y[k], x.r[k * 3 + 2] = up[k];
        return x;
    }
    if (mode == 1 || mode == 9) {  // solo gira sobre su eje de arriba
        const float a = std::atan2(eye[0], eye[2]), c = std::cos(a), s = std::sin(a);
        const float r[9] = {c, 0, s, 0, 1, 0, -s, 0, c};
        std::memcpy(x.r, r, sizeof(r));
        return x;
    }
    float z[3] = {eye[0], eye[1], eye[2]}, r[3], y[3];
    if (!unit(z)) return x;
    cross3(up, z, r);
    if (!unit(r)) return x;
    cross3(z, r, y);
    for (int k = 0; k < 3; ++k) x.r[k * 3] = r[k], x.r[k * 3 + 1] = y[k], x.r[k * 3 + 2] = z[k];
    return x;
}
bool additive(uint8_t dst) { return dst == 0; }

// Color de una partícula en el tramo t (0..1) de su vida
void lifeColor(const FxSystem& d, float t, float c[4]) {
    const auto& C = d.colors;
    auto mix = [](float a, float b, float k) { return a + (b - a) * clamp01(k); };
    if (t < d.fadeIn) c[3] = mix(C[0][3], C[1][3], t / d.fadeIn);
    else if (t > d.fadeOut && d.fadeOut < 1) c[3] = mix(C[1][3], C[2][3], (t - d.fadeOut) / (1 - d.fadeOut));
    else c[3] = C[1][3];
    const bool plain = d.c1End == 0 && d.c1Start == 0 && d.c2End == 0 && d.c2Start == 0;
    for (int k = 0; k < 3; ++k) {
        if (plain) c[k] = C[1][k];
        else if (t < d.c1Start) c[k] = mix(C[0][k], C[1][k], (t - d.c1End) / std::max(1e-4f, d.c1Start - d.c1End));
        else if (t < d.c2End) c[k] = C[1][k];
        else c[k] = mix(C[1][k], C[2][k], (t - d.c2End) / std::max(1e-4f, d.c2Start - d.c2End));
    }
}
float lifeSize(const FxSystem& d, float age, float life, int generation) {
    if (!d.hasGrow) return 1;
    float k = 1;
    if (d.grow > 0 && generation == d.growGeneration) k = std::min(k, age / d.grow);
    if (d.fade > 0 && generation == d.fadeGeneration) k = std::min(k, (life - age) / d.fade);
    return d.growBase + (1 - d.growBase) * clamp01(k);
}

// Parte del tiempo entre a y b en que está encendido (0..1)
float onPart(const FxCurve& c, double a, double b) {
    if (!c.present) return 1;
    if (c.times.empty() || c.interp != 5 || (c.clock.flags & 6) != 4 || b <= a) return c.value(b) >= 0.5f ? 1.0f : 0.0f;
    a = a * double(c.clock.freq) + double(c.clock.phase), b = b * double(c.clock.freq) + double(c.clock.phase);
    double on = 0;
    const size_t n = c.times.size();
    for (size_t i = 0; i < n; ++i) {
        if (c.values[i] < 0.5f) continue;
        const double from = i ? std::max(a, double(c.times[i])) : a, to = i + 1 < n ? std::min(b, double(c.times[i + 1])) : b;
        if (to > from) on += to - from;
    }
    return float(on / (b - a));
}

}  // namespace

// ---------------------------------------------------------------- escena

int SceneFx::alive() const {
    size_t n = 0;
    for (const Item& it : items_) for (const System& s : it.systems) n += s.live.size();
    return int(n);
}

void SceneFx::build(const CellScene& scene) {
    // Solo crece por el final (referencias que entran después): lo que ya había sigue como estaba
    if (scene.placements.size() < itemOf_.size()) clear();
    for (size_t pi = itemOf_.size(); pi < scene.placements.size(); ++pi) {
        itemOf_.push_back(-1);
        const Placement& p = scene.placements[pi];
        if (p.model < 0 || size_t(p.model) >= scene.models.size()) continue;
        const NifModel& m = scene.models[size_t(p.model)];
        if (p.actor && (!m.fx || m.fx->bones.empty())) continue;
        bool lit = false;
        if (p.emits) for (const NifShape& s : m.shapes) lit |= s.externalEmit && s.unlit;
        if (!m.fx && !lit && !once_) continue;
        Item it;
        it.placement = int(pi);
        it.model = &m;
        it.fx = m.fx;
        if (lit || once_ || (m.fx && (!m.fx->nodes.empty() || !m.fx->shapes.empty()))) it.shapes.resize(m.shapes.size());
        for (size_t i = 0; i < it.shapes.size(); ++i) it.shapes[i].alpha = m.shapes[i].materialAlpha;
        if (m.fx) {
            if (!m.fx->nodes.empty()) it.world.resize(m.nodes.size()), it.hidden.resize(m.nodes.size());
            it.systems.resize(m.fx->systems.size());
            for (size_t s = 0; s < it.systems.size(); ++s) {
                const FxSystem& d = m.fx->systems[s];
                it.systems[s].live.reserve(size_t(d.maxParticles));
                if (d.strip && d.stripPoints > 1) {
                    it.systems[s].trails.resize(size_t(d.maxParticles) * size_t(d.stripPoints) * 3);
                    for (int k = d.maxParticles; k-- > 0;) it.systems[s].freeSlots.push_back(uint16_t(k));
                }
            }
        }
        itemOf_.back() = int(items_.size());
        items_.push_back(std::move(it));
    }
    seen_ = scene.placements.size();
}

void SceneFx::setBones(const CellScene& scene, int placement, const std::vector<NifXform>& world) {
    if (placement < 0 || size_t(placement) >= scene.placements.size()) return;
    const Placement& p = scene.placements[size_t(placement)];
    if (p.model < 0 || !scene.models[size_t(p.model)].fx) return;
    if (seen_ != scene.placements.size() || itemOf_.size() != scene.placements.size()) build(scene);
    if (itemOf_[size_t(placement)] < 0) return;
    Item& it = items_[size_t(itemOf_[size_t(placement)])];
    if (!it.fx) return;
    it.carried.resize(it.fx->bones.size());
    for (size_t i = 0; i < it.carried.size(); ++i) {
        const FxBone& b = it.fx->bones[i];
        it.carried[i] = b.bone >= 0 && size_t(b.bone) < world.size() ? world[size_t(b.bone)] * b.toBone : NifXform();
    }
}

void SceneFx::launch(const CellScene& scene, int placement, double time) {
    if (seen_ != scene.placements.size() || itemOf_.size() != scene.placements.size()) build(scene);
    if (placement < 0 || size_t(placement) >= itemOf_.size() || itemOf_[size_t(placement)] < 0) return;
    Item& it = items_[size_t(itemOf_[size_t(placement)])];
    it.start = time;
    it.alpha = 1;
    it.hasWas = it.stopped = false;
    for (System& s : it.systems) {
        for (const Particle& q : s.live) if (!s.trails.empty()) s.freeSlots.push_back(q.slot);
        s.live.clear();
        s.carry = 0;
        s.clock = 0;
        s.warm = true;
    }
}
void SceneFx::setAlpha(int placement, float alpha) {
    if (placement >= 0 && size_t(placement) < itemOf_.size() && itemOf_[size_t(placement)] >= 0) items_[size_t(itemOf_[size_t(placement)])].alpha = alpha;
}
void SceneFx::stop(int placement) {
    if (placement >= 0 && size_t(placement) < itemOf_.size() && itemOf_[size_t(placement)] >= 0) items_[size_t(itemOf_[size_t(placement)])].stopped = true;
}
int SceneFx::alive(int placement) const {
    if (placement < 0 || size_t(placement) >= itemOf_.size() || itemOf_[size_t(placement)] < 0) return 0;
    size_t n = 0;
    for (const System& s : items_[size_t(itemOf_[size_t(placement)])].systems) n += s.live.size();
    return int(n);
}

// La colocación se ha movido: lo que ya está suelto sigue donde estaba en el mundo
void SceneFx::keepInWorld(const Placement& p, Item& it) {
    if (it.hasWas && std::memcmp(it.was, p.m, sizeof(it.was)) != 0) {
        const NifXform a = placeXform(it.was), b = placeXform(p.m);
        NifXform rel, inv = b;
        const float d[3] = {a.t[0] - b.t[0], a.t[1] - b.t[1], a.t[2] - b.t[2]};  // la resta primero: el mundo es grande
        inv.t[0] = inv.t[1] = inv.t[2] = 0;
        inv = inv.inverse();
        NifXform from = a;
        from.t[0] = from.t[1] = from.t[2] = 0;
        rel = inv * from;
        inv.apply(d, rel.t);
        for (size_t s = 0; s < it.systems.size(); ++s) {
            const FxSystem& def = it.fx->systems[s];
            if (!def.worldSpace) continue;
            System& S = it.systems[s];
            for (Particle& q : S.live) {
                rel.apply(q.p, q.p);
                turn(rel, q.v, q.v);
                for (int k = 0; k < q.trail && !S.trails.empty(); ++k) {
                    float* t = &S.trails[(size_t(q.slot) * size_t(def.stripPoints) + size_t(k)) * 3];
                    rel.apply(t, t);
                }
            }
        }
    }
    std::memcpy(it.was, p.m, sizeof(it.was));
    it.hasWas = true;
}

void SceneFx::pose(const Placement& p, Item& it, const FxView& view, const RegionColor& region) {
    const NifModel& m = *it.model;
    // Criaturas: los nodos van en el espacio de su pieza, y cada pieza cuelga de un hueso
    const bool bones = !it.carried.empty() && it.carried.size() == m.nodes.size();
    if (it.fx && !it.fx->nodes.empty() && (bones || it.fx->bones.empty())) {  // una criatura sin postura, como viene
        const NifXform place = placeXform(p.m);
        float eye[3], up[3];
        place.inverse().apply(view.eye, eye);
        if (once_)  // un rayo láser va estirado a lo largo: cada eje con su escala
            for (int c = 0; c < 3; ++c) {
                const float* col = &p.m[c * 4];
                const float d[3] = {view.eye[0] - p.m[12], view.eye[1] - p.m[13], view.eye[2] - p.m[14]};
                eye[c] = dot3(col, d) / std::max(1e-9f, dot3(col, col));
            }
        const float z[3] = {0, 0, 1};
        turnBack(place, z, up);
        float sx[3], sy[3], sz[3], front[3], top[3];  // los de la pantalla, en el espacio de la colocación
        screenAxes(view, sx, sy, sz);
        turnBack(place, sz, front), turnBack(place, sy, top);
        if (once_)
            for (int c = 0; c < 3; ++c) {
                const float* col = &p.m[c * 4];
                const float l2 = std::max(1e-9f, dot3(col, col));
                front[c] = dot3(col, sz) / l2, top[c] = dot3(col, sy) / l2;
            }
        size_t next = 0;  // FxNode va en el orden de los nodos
        for (size_t i = 0; i < m.nodes.size(); ++i) {
            const NifNode& n = m.nodes[i];
            const FxNode* f = next < it.fx->nodes.size() && it.fx->nodes[next].node == int(i) ? &it.fx->nodes[next++] : nullptr;
            const NifXform local = f && f->moves ? animated(*f, n.local, it.now) : n.local;
            it.world[i] = n.parent >= 0 ? it.world[size_t(n.parent)] * local : local;
            it.hidden[i] = char((n.parent >= 0 && it.hidden[size_t(n.parent)]) ||
                                (f && f->visible.present && f->visible.value(it.now) < 0.5f));
            if (f && f->billboard >= 0) {
                float e[3], u[3];
                const NifXform at = bones ? it.carried[i] * it.world[i] : it.world[i];
                if (facesScreen(f->billboard)) {
                    turnBack(at, front, e), turnBack(at, top, u);
                } else {
                    at.inverse().apply(eye, e);
                    turnBack(at, up, u);
                }
                it.world[i] = it.world[i] * towards(f->billboard, e, u);
            }
        }
        for (size_t i = 0; i < it.shapes.size(); ++i) {
            const int n = m.shapes[i].parentNode;
            // Con una forma que se mueva, todas llevan matriz: quien pinta no la repone entre las de un mismo objeto
            if (n < 0) {
                it.shapes[i].moved = !it.fx->bones.empty();
                continue;
            }
            it.shapes[i].delta = it.world[size_t(n)] * m.nodes[size_t(n)].world.inverse();
            if (bones) it.shapes[i].delta = it.carried[size_t(n)] * it.shapes[i].delta * it.carried[size_t(n)].inverse();
            it.shapes[i].moved = true;
            it.shapes[i].hidden = it.hidden[size_t(n)] != 0;
        }
    }
    if (once_)  // como viene; lo que cambia lo ponen las curvas de abajo
        for (size_t i = 0; i < it.shapes.size(); ++i) {
            const int n = m.shapes[i].parentNode;
            it.shapes[i].alpha = m.shapes[i].materialAlpha;
            it.shapes[i].hidden = n >= 0 && !it.hidden.empty() && it.hidden[size_t(n)];
        }
    if (it.fx)
        for (const FxShape& f : it.fx->shapes) {
            FxShapeState& s = it.shapes[size_t(f.shape)];
            const NifShape& sh = m.shapes[size_t(f.shape)];
            if (f.visible.present) s.hidden = f.visible.value(it.now) < 0.5f ||
                                              (sh.parentNode >= 0 && !it.hidden.empty() && it.hidden[size_t(sh.parentNode)]);
            s.alpha = clamp01(f.alpha.valueOr(it.now, sh.materialAlpha));
            if (f.hasUv) {
                float t[5];
                for (int k = 0; k < 5; ++k) t[k] = f.uv[k].valueOr(it.now, f.uvStill[k]);
                fxUvMatrix(f.uvMethod, t, f.uvCenter, s.uvU, s.uvV);
                s.uvU[2] -= std::floor(s.uvU[2]), s.uvV[2] -= std::floor(s.uvV[2]);
            }
            if (f.emissive.present || f.emissiveMult.present) {
                s.colored = true;
                if (f.emissive.present) f.emissive.sample(it.now, s.color);
                else std::memcpy(s.color, f.emissiveBase, sizeof(s.color));
                const float k = f.emissiveMult.valueOr(it.now, f.multBase);
                for (float& x : s.color) x *= k;
            }
        }
    if (once_)
        for (FxShapeState& s : it.shapes) {
            s.alpha *= it.alpha;
            if (it.stopped || s.alpha < 0.004f) s.hidden = true;
        }
    // Atravesar una lámina de humo no puede tapar un ojo: se desvanece justo al llegar, como las partículas
    if (!once_ && !bones && it.fx && it.fx->bones.empty())
        for (const FxNode& f : it.fx->nodes) {
            if (!facesScreen(f.billboard)) continue;
            const NifXform w = placeXform(p.m) * it.world[size_t(f.node)];
            float e[3];
            w.inverse().apply(view.eye, e);
            const float depth = std::fabs(e[2]) * w.s;
            const NifXform rest = m.nodes[size_t(f.node)].world.inverse();
            for (size_t i = 0; i < it.shapes.size(); ++i) {
                if (m.shapes[i].parentNode != f.node) continue;
                FxShapeState& s = it.shapes[i];
                if (std::none_of(it.fx->shapes.begin(), it.fx->shapes.end(), [&](const FxShape& x) { return size_t(x.shape) == i; })) s.alpha = m.shapes[i].materialAlpha;
                if (nearFade(depth) >= 1) continue;
                float r2 = 0;
                for (size_t v = 0; v + 2 < m.shapes[i].positions.size(); v += 3) {
                    float q[3];
                    rest.apply(&m.shapes[i].positions[v], q);
                    r2 = std::max(r2, q[0] * q[0] + q[1] * q[1]);
                }
                s.alpha *= nearFade(discDistance(depth, (e[0] * e[0] + e[1] * e[1]) * w.s * w.s, std::sqrt(r2) * w.s));
            }
        }
    if (p.emits) {
        float c[3] = {p.emitColor[0], p.emitColor[1], p.emitColor[2]};
        if (p.emitRegion && region) region(p.emitRegion, c);
        for (size_t i = 0; i < it.shapes.size(); ++i)
            if (m.shapes[i].externalEmit && m.shapes[i].unlit) it.shapes[i].colored = true, std::memcpy(it.shapes[i].color, c, sizeof(c));
    }
}

void SceneFx::update(const CellScene& scene, const FxView& view, FxFrame& frame, const TextureOf& texture,
                     const RegionColor& region) {
    if (seen_ != scene.placements.size() || itemOf_.size() != scene.placements.size()) build(scene);
    if (items_.empty()) return;
    std::memcpy(wind_, view.wind, sizeof(wind_));
    order_.clear();
    placeM_.resize(items_.size() * 16);
    for (size_t i = 0; i < items_.size(); ++i) {
        Item& it = items_[i];
        const Placement& p = scene.placements[size_t(it.placement)];
        it.visible = false;
        if (p.hidden) continue;
        // La lista de modelos puede haber crecido y cambiado de sitio
        if (size_t(p.model) < scene.models.size() && scene.models[size_t(p.model)].fx == it.fx) it.model = &scene.models[size_t(p.model)];
        else continue;
        it.now = once_ ? std::max(0.0, view.time - it.start) : view.time;
        const float d[3] = {p.center[0] - view.eye[0], p.center[1] - view.eye[1], p.center[2] - view.eye[2]};
        it.dist2 = dot3(d, d);
        // Fuera de la vista (más de 75 grados a un lado): se queda parado. Los dos ojos caben dentro de sobra.
        if (it.dist2 > p.radius * p.radius && dot3(d, view.fwd) < std::sqrt(it.dist2) * 0.26f - p.radius - 60) {
            if (!once_) continue;
        } else it.visible = true;
        std::memcpy(&placeM_[i * 16], p.m, sizeof(p.m));
        pose(p, it, view, region);
        if (!it.systems.empty() && it.dist2 < (kFxRange + p.radius) * (kFxRange + p.radius)) order_.push_back(int(i));
    }
    std::sort(order_.begin(), order_.end(), [&](int a, int b) { return items_[size_t(a)].dist2 < items_[size_t(b)].dist2; });
    for (int i : order_) {
        Item& it = items_[size_t(i)];
        const Placement& p = scene.placements[size_t(it.placement)];
        for (size_t s = 0; s < it.systems.size(); ++s) {
            const FxSystem& d = it.fx->systems[s];
            System& S = it.systems[s];
            if (frame.budget <= 0) return;
            if (once_) {
                if (s == 0) keepInWorld(p, it);
                step(p, it, s, std::min(view.dt, kMaxStep));
            } else if (!S.warm) {
                // La primera vez que se ve ya tiene que estar en marcha: se adelanta una vida entera
                if (frame.warmups <= 0) continue;
                --frame.warmups;
                float life = 0;
                for (const FxEmitter& e : d.emitters) life = std::max(life, e.life + e.lifeVar);
                life = std::min(life, kWarmMax);
                const float dt = std::max(1.0f / 30, std::min(kWarmStep, life / 20));
                for (float t = 0; t < life; t += dt) step(p, it, s, dt);
                S.warm = true;
            } else {
                step(p, it, s, std::min(view.dt, kMaxStep));
            }
            frame.budget -= int(S.live.size());
            if (!it.visible || S.live.empty() || (d.visible.present && d.visible.value(it.now) < 0.5f)) continue;
            if (d.node >= 0 && !it.hidden.empty() && it.hidden[size_t(d.node)]) continue;
            const auto& tex = scene.fxTexture[size_t(p.model)];
            const uint32_t id = s < tex.size() && tex[s] >= 0 ? texture(tex[s]) : 0;
            if (!id) continue;
            frame.draws_.push_back({this, uint32_t(i), uint32_t(s), id, it.dist2, d.blend ? d.src : uint8_t(6), d.blend ? d.dst : uint8_t(7)});
        }
    }
}

// ---------------------------------------------------------------- partículas

bool SceneFx::add(const FxSystem& d, System& s, const Particle& p) {
    if (int(s.live.size()) >= d.maxParticles) return false;
    Particle q = p;
    if (!s.trails.empty()) {
        if (s.freeSlots.empty()) return false;
        q.slot = s.freeSlots.back();
        s.freeSlots.pop_back();
        std::memcpy(&s.trails[size_t(q.slot) * size_t(d.stripPoints) * 3], q.p, sizeof(q.p));
        q.trail = 1;
        q.trailWait = d.stripStep;
    }
    s.live.push_back(q);
    return true;
}

void SceneFx::emit(const Item& it, const FxSystem& d, System& s, const FxEmitter& e, float back) {
    const NifModel& m = *it.model;
    // Las del espacio local siguen a su nodo al pintarlas: aquí, la pose del fichero
    auto node = [&](int n) { return n < 0 ? NifXform{} : d.worldSpace && !it.world.empty() ? it.world[size_t(n)] : m.nodes[size_t(n)].world; };
    const NifXform w = node(e.node >= 0 ? e.node : d.node);
    Particle p{};
    float at[3] = {0, 0, 0}, n[3] = {0, 0, 1};
    if (e.volume == FxVolume::Box) {
        for (int k = 0; k < 3; ++k) at[k] = sym() * e.size[k] * 0.5f;
    } else if (e.volume == FxVolume::Cylinder) {
        const float a = rnd() * 6.2831853f, r = std::sqrt(rnd()) * e.size[0];
        at[0] = std::cos(a) * r, at[1] = std::sin(a) * r, at[2] = sym() * e.size[1] * 0.5f;
    } else if (e.volume == FxVolume::Sphere) {
        do for (float& x : at) x = sym(); while (dot3(at, at) > 1);
        for (float& x : at) x *= e.size[0];
    } else if (e.tris.empty()) {
        const size_t i = std::min(e.points.size() / 3 - 1, size_t(rnd() * float(e.points.size() / 3)));
        std::memcpy(at, &e.points[i * 3], 12), std::memcpy(n, &e.normals[i * 3], 12);
    } else {  // un punto cualquiera de la superficie
        const size_t t = std::min(e.tris.size() / 3 - 1, size_t(rnd() * float(e.tris.size() / 3))) * 3;
        float u = rnd(), v = rnd();
        if (u + v > 1) u = 1 - u, v = 1 - v;
        const float b[3] = {1 - u - v, u, v};
        n[2] = 0;
        for (int k = 0; k < 3; ++k)
            for (int c = 0; c < 3; ++c) {
                at[k] += b[c] * e.points[size_t(e.tris[t + size_t(c)]) * 3 + size_t(k)];
                n[k] += b[c] * e.normals[size_t(e.tris[t + size_t(c)]) * 3 + size_t(k)];
            }
        if (!unit(n)) n[2] = 1;
    }
    const double now = s.clock;
    const float speed = std::max(0.0f, e.speedC.valueOr(now, e.speed) + sym() * e.speedVar);
    const float decl = e.decl + sym() * e.declVarC.valueOr(now, e.declVar);
    const float plan = e.planar + sym() * e.planarVarC.valueOr(now, e.planarVar);
    float dir[3] = {std::sin(decl) * std::cos(plan), std::sin(decl) * std::sin(plan), std::cos(decl)};
    if (e.volume == FxVolume::Mesh) {
        if (e.velocityType == 1) {
            do for (float& x : dir) x = sym(); while (dot3(dir, dir) > 1 || !unit(dir));
        } else {
            // La declinación se cuenta desde la normal (o desde el eje dado)
            float z[3], x[3], y[3];
            std::memcpy(z, e.velocityType == 2 ? e.axis : n, 12);
            if (!unit(z)) z[0] = z[1] = 0, z[2] = 1;
            const float a[3] = {std::fabs(z[0]) < 0.8f ? 1.0f : 0.0f, std::fabs(z[0]) < 0.8f ? 0.0f : 1.0f, 0};
            cross3(a, z, x), unit(x), cross3(z, x, y);
            const float l[3] = {dir[0], dir[1], dir[2]};
            for (int k = 0; k < 3; ++k) dir[k] = x[k] * l[0] + y[k] * l[1] + z[k] * l[2];
        }
    }
    w.apply(at, p.p);
    turn(w, dir, p.v);
    for (float& x : p.v) x *= speed;
    p.life = std::max(0.02f, e.lifeC.valueOr(now, e.life) + sym() * e.lifeVar);
    p.age = std::min(back, p.life);
    for (int k = 0; k < 3; ++k) p.p[k] += p.v[k] * p.age;  // nació entre dos fotogramas
    p.radius = std::max(0.0f, e.radiusC.valueOr(now, e.radius) + sym() * e.radiusVar);
    if (d.hasSpin) {
        p.angle = d.angle + sym() * d.angleVar;
        p.spin = d.spin + sym() * d.spinVar;
        if (d.spinRandomSign && rnd() < 0.5f) p.spin = -p.spin;
    }
    const int frames = int(d.frames.size() / 4);
    p.frame = uint8_t(frames > 1 ? std::min(frames - 1, int(rnd() * float(frames))) : 0);
    for (int k = 0; k < 4; ++k) p.color[k] = byte(e.color[k]);
    add(d, s, p);
}

void SceneFx::step(const Placement& place, Item& it, size_t index, float dt) {
    if (dt <= 0) return;
    const FxSystem& d = it.fx->systems[index];
    System& s = it.systems[index];
    const NifModel& m = *it.model;
    s.clock += dt;
    const double now = s.clock;
    auto node = [&](int n) { return n < 0 ? NifXform{} : d.worldSpace && !it.world.empty() ? it.world[size_t(n)] : m.nodes[size_t(n)].world; };

    // Fuerzas y choques, con sus nodos en este instante
    struct Force { const FxForce* f; float axis[3], at[3], strength; };
    struct Plane { const FxPlane* p; NifXform w; float n[3]; };
    Force forces[8];
    Plane planes[4];
    int nf = 0, np = 0;
    NifXform placed;
    for (const FxForce& f : d.forces) {
        if (nf == 8 || f.on.valueOr(now, 1) < 0.5f) continue;
        Force& F = forces[nf++];
        const NifXform w = node(f.node);
        F.f = &f;
        std::memcpy(F.at, w.t, sizeof(F.at));
        turn(w, f.axis, F.axis);
        if (f.worldAligned) {  // no gira con el objeto: un caño tumbado sigue echando el agua hacia abajo
            placed = placeXform(place.m);
            turnBack(placed, F.axis, F.axis);
        }
        F.strength = f.strengthC.valueOr(now, f.strength);
        if (f.kind == FxForce::Wind) {  // axis: lo que las arrastra, en su espacio
            turnBack(placed = placeXform(place.m), wind_, F.axis);
            F.strength /= std::max(placed.s, 1e-3f);
        }
    }
    for (const FxPlane& p : d.planes) {
        if (np == 4) break;
        Plane& P = planes[np++];
        P.p = &p;
        P.w = node(p.node);
        cross3(p.x, p.y, P.n);
        if (!unit(P.n)) P.n[2] = 1;
    }

    for (size_t i = 0; i < s.live.size();) {
        Particle& q = s.live[i];
        q.age += dt;
        bool dead = q.age >= q.life;
        if (!dead) {
            for (int k = 0; k < nf; ++k) {
                const Force& F = forces[k];
                const FxForce& f = *F.f;
                if (f.kind == FxForce::Gravity) {
                    float a[3] = {F.axis[0], F.axis[1], F.axis[2]}, g = F.strength;
                    const float to[3] = {F.at[0] - q.p[0], F.at[1] - q.p[1], F.at[2] - q.p[2]};
                    if (f.decay > 0) g *= std::exp(-f.decay * std::fabs(f.type ? std::sqrt(dot3(to, to)) : dot3(to, a)));
                    if (f.type) std::memcpy(a, to, sizeof(a)), unit(a);
                    for (int c = 0; c < 3; ++c) {
                        q.v[c] += a[c] * g * dt;
                        if (f.turbulence != 0) q.v[c] += sym() * f.turbulence * f.turbulenceScale * dt;
                    }
                } else if (f.kind == FxForce::Drag) {
                    float near = 1;
                    if (f.rangeFalloff > f.range && f.rangeFalloff < 1e6f) {
                        const float to[3] = {F.at[0] - q.p[0], F.at[1] - q.p[1], F.at[2] - q.p[2]};
                        near = clamp01((f.rangeFalloff - std::sqrt(dot3(to, to))) / (f.rangeFalloff - f.range));
                    }
                    const float k2 = std::min(1.0f, F.strength * near * dt) * dot3(q.v, F.axis);
                    for (int c = 0; c < 3; ++c) q.v[c] -= F.axis[c] * k2;
                } else if (f.kind == FxForce::Wind) {  // las lleva consigo, sin cambiarles la velocidad
                    for (int c = 0; c < 3; ++c) q.p[c] += F.axis[c] * F.strength * dt;
                } else {
                    float a[3] = {q.p[0] - F.at[0], q.p[1] - F.at[1], q.p[2] - F.at[2]};
                    const float l = std::sqrt(dot3(a, a));
                    if (!unit(a)) continue;
                    const float g = F.strength * (f.type == 1 && f.decay > 0 ? clamp01(1 - l / f.decay) : f.type == 2 && f.decay > 0 ? std::exp(-l / f.decay) : 1);
                    for (int c = 0; c < 3; ++c) q.v[c] += a[c] * g * dt;
                }
            }
            float to[3];
            for (int c = 0; c < 3; ++c) to[c] = q.p[c] + q.v[c] * dt;
            for (int k = 0; k < np && !dead; ++k) {
                const Plane& P = planes[k];
                const FxPlane& pl = *P.p;
                float a[3], b[3], n[3];
                const NifXform inv = P.w.inverse();
                inv.apply(q.p, a), inv.apply(to, b);
                if (pl.sphere) {
                    if (dot3(b, b) > pl.width * pl.width) continue;
                    std::memcpy(n, b, sizeof(n));
                    if (!unit(n)) continue;
                } else {
                    std::memcpy(n, P.n, sizeof(n));
                    const float da = dot3(a, n), db = dot3(b, n);
                    if ((da > 0) == (db > 0) || std::fabs(dot3(b, pl.x)) > pl.width * 0.5f || std::fabs(dot3(b, pl.y)) > pl.height * 0.5f) continue;
                }
                if (pl.dieOn) dead = true;
                float w[3];
                turn(P.w, n, w);
                const float vn = dot3(q.v, w);
                for (int c = 0; c < 3; ++c) q.v[c] -= w[c] * vn * (1 + pl.bounce), to[c] = q.p[c];
            }
            std::memcpy(q.p, to, sizeof(to));
            q.angle += q.spin * dt;
            if (!s.trails.empty()) {
                q.trailWait -= dt;
                float* t = &s.trails[size_t(q.slot) * size_t(d.stripPoints) * 3];
                if (q.trailWait <= 0) {  // un punto nuevo delante; los demás, uno atrás
                    q.trailWait = d.stripStep;
                    const int keep = std::min(int(q.trail), d.stripPoints - 1);
                    std::memmove(t + 3, t, size_t(keep) * 12);
                    q.trail = uint8_t(keep + 1);
                }
                std::memcpy(t, q.p, sizeof(q.p));
            }
        }
        if (!dead) { ++i; continue; }
        const Particle gone = q;
        if (!s.trails.empty()) s.freeSlots.push_back(gone.slot);
        q = s.live.back();
        s.live.pop_back();
        // Al morir nacen otras (salpicaduras). Van al final: se mueven en este mismo paso
        if (d.spawnOnDeath && gone.generation < d.spawnGenerations && rnd() <= d.spawnChance) {
            const int n = d.spawnMin + int(rnd() * float(std::max(0, d.spawnMax - d.spawnMin) + 1));
            for (int k = 0; k < std::min(n, 8); ++k) {
                Particle c = gone;
                const float speed = std::sqrt(dot3(gone.v, gone.v));
                for (int j = 0; j < 3; ++j) c.v[j] += sym() * speed * d.spawnDirVar;
                const float ks = 1 + sym() * d.spawnSpeedVar;
                for (float& x : c.v) x *= ks;
                c.age = 0;
                c.generation = uint8_t(gone.generation + 1);
                if (d.spawnLife > 0) c.life = std::max(0.02f, d.spawnLife + sym() * d.spawnLifeVar);
                if (!add(d, s, c)) break;
            }
        }
    }
    if (it.stopped) return;
    // Un golpe de partículas está encendido una milésima, menos que un fotograma: cuenta la parte del paso
    auto rateOf = [&](const FxEmitter& e) {
        const float on = once_ ? onPart(e.on, now - double(dt), now) : e.on.valueOr(now, 1) < 0.5f ? 0.0f : 1.0f;
        return on > 0 ? on * std::max(0.0f, e.rate.valueOr(now, 0)) : 0.0f;
    };
    float rate = 0;
    for (const FxEmitter& e : d.emitters) rate += rateOf(e);
    if (rate <= 0) { s.carry = 0; return; }
    s.carry = std::min(s.carry + rate * dt, float(d.maxParticles));
    const int births = int(s.carry);
    s.carry -= float(births);
    for (int b = 0; b < births && int(s.live.size()) < d.maxParticles; ++b) {
        float pick = rnd() * rate;
        const FxEmitter* from = &d.emitters.back();
        for (const FxEmitter& e : d.emitters) {
            const float r = rateOf(e);
            if ((pick -= r) <= 0 && r > 0) { from = &e; break; }
        }
        emit(it, d, s, *from, dt * (float(b) + s.carry) / std::max(1.0f, rate * dt));
    }
}

// ---------------------------------------------------------------- cuadrados

void FxFrame::begin(const FxView& view) {
    view_ = view;
    std::memcpy(origin, view.eye, sizeof(origin));
    vertices.clear();
    batches.clear();
    draws_.clear();
    particles = systems = 0;
    budget = kFxMaxParticles;
    warmups = 2;
}

void FxFrame::finish() {
    // Primero lo que tapa, de lejos a cerca; luego lo que solo suma luz, junto por textura (su orden no importa)
    std::sort(draws_.begin(), draws_.end(), [](const Draw& a, const Draw& b) {
        const bool x = additive(a.dst), y = additive(b.dst);
        if (x != y) return y;
        if (x && a.texture != b.texture) return a.texture < b.texture;
        if (x && a.src != b.src) return a.src < b.src;
        return a.dist2 > b.dist2;
    });
    vertices.reserve(size_t(kFxMaxQuads) * 4);
    for (const Draw& d : draws_) {
        const uint32_t first = uint32_t(vertices.size() / 4);
        d.scene->quads(d.item, d.system, view_, *this);
        const uint32_t n = uint32_t(vertices.size() / 4) - first;
        if (!n) continue;
        ++systems;
        if (!batches.empty()) {
            FxBatch& b = batches.back();
            if (b.texture == d.texture && b.src == d.src && b.dst == d.dst) { b.quads += n; continue; }
        }
        batches.push_back({d.texture, d.src, d.dst, first, n});
    }
}

void SceneFx::quads(uint32_t item, uint32_t system, const FxView& view, FxFrame& frame) const {
    const Item& it = items_[item];
    const FxSystem& d = it.fx->systems[system];
    const System& s = it.systems[system];
    NifXform w = placeXform(&placeM_[size_t(item) * 16]);
    for (int k = 0; k < 3; ++k) w.t[k] -= view.eye[k];
    if (!d.worldSpace && d.node >= 0 && !it.world.empty())
        w = w * (it.world[size_t(d.node)] * it.model->nodes[size_t(d.node)].world.inverse());
    const float alpha = d.alphaC.valueOr(it.now, d.materialAlpha) * it.alpha;
    float x[3], y[3], z[3];  // los mismos para todas, como en el juego
    screenAxes(view, x, y, z);
    auto put = [&](const float* c, const float* x, const float* y, float u, float v, const uint8_t* col) {
        FxVertex q;
        for (int k = 0; k < 3; ++k) q.pos[k] = c[k] + x[k] + y[k];
        q.uv[0] = u, q.uv[1] = v;
        std::memcpy(q.color, col, 4);
        frame.vertices.push_back(q);
    };
    for (const Particle& p : s.live) {
        if (frame.vertices.size() / 4 >= size_t(kFxMaxQuads)) return;
        float c[4];
        if (d.hasColor) lifeColor(d, p.age / p.life, c);
        else for (int k = 0; k < 4; ++k) c[k] = p.color[k] / 255.0f;
        const float r = p.radius * lifeSize(d, p.age, p.life, p.generation) * w.s;
        c[3] *= alpha;
        if (r <= 0 || c[3] < 0.004f) continue;
        float at[3];
        w.apply(p.p, at);
        const float depth = dot3(at, z), far2 = dot3(at, at);
        c[3] *= nearFade(s.trails.empty() ? discDistance(depth, far2 - depth * depth, r) : std::sqrt(far2));
        if (c[3] < 0.004f || dot3(at, view.fwd) < -r) continue;
        const uint8_t col[4] = {byte(c[0]), byte(c[1]), byte(c[2]), byte(c[3])};
        float u0 = 0, du = 1, v0 = 0, dv = 1;
        if (d.frames.size() >= size_t(p.frame + 1) * 4) {
            const float* f = &d.frames[size_t(p.frame) * 4];
            u0 = f[0], du = f[1], v0 = f[2], dv = f[3];
        }
        ++frame.particles;
        if (!s.trails.empty()) {
            // Cinta: los puntos por los que ha pasado, tan ancha como la partícula y siempre de cara
            const float* t = &s.trails[size_t(p.slot) * size_t(d.stripPoints) * 3];
            float a[3], sideA[3] = {0, 0, 0};
            w.apply(t, a);
            const float len = float(std::max(1, d.stripPoints - 1));
            for (int i = 1; i < p.trail && frame.vertices.size() / 4 < size_t(kFxMaxQuads); ++i) {
                float b[3], dir[3], side[3];
                w.apply(t + i * 3, b);
                for (int k = 0; k < 3; ++k) dir[k] = b[k] - a[k];
                cross3(dir, b, side);
                if (!unit(side)) { std::memcpy(a, b, sizeof(a)); continue; }
                for (float& x : side) x *= r;
                if (i == 1) std::memcpy(sideA, side, sizeof(side));
                const float n0[3] = {-sideA[0], -sideA[1], -sideA[2]}, n1[3] = {-side[0], -side[1], -side[2]}, no[3] = {0, 0, 0};
                const float va = v0 + dv * float(i - 1) / len, vb = v0 + dv * float(i) / len;
                put(a, n0, no, u0, va, col), put(a, sideA, no, u0 + du, va, col);
                put(b, side, no, u0 + du, vb, col), put(b, n1, no, u0, vb, col);
                std::memcpy(a, b, sizeof(a)), std::memcpy(sideA, side, sizeof(side));
            }
            continue;
        }
        const float cs = std::cos(p.angle) * r, sn = std::sin(p.angle) * r;
        float X[3], Y[3], mX[3], mY[3];
        for (int k = 0; k < 3; ++k) X[k] = x[k] * cs + y[k] * sn, Y[k] = y[k] * cs - x[k] * sn, mX[k] = -X[k], mY[k] = -Y[k];
        put(at, mX, mY, u0, v0 + dv, col), put(at, X, mY, u0 + du, v0 + dv, col);
        put(at, X, Y, u0 + du, v0, col), put(at, mX, Y, u0, v0, col);
    }
}

// ----------------------------------------------------------------

void fxBounds(const NifModel& m, const NifFx& fx, float lo[3], float hi[3]) {
    auto grow = [&](const float* c, float r) {
        for (int k = 0; k < 3; ++k) lo[k] = std::min(lo[k], c[k] - r), hi[k] = std::max(hi[k], c[k] + r);
    };
    if (!fx.nodes.empty()) {
        std::vector<NifXform> w(m.nodes.size());
        std::vector<char> turns(m.nodes.size());
        double len = 0;
        for (const FxNode& n : fx.nodes) if (n.moves) len = std::max(len, double(n.clock.stop - n.clock.start) / std::max(0.01, double(n.clock.freq)));
        for (int i = 0; i < 24; ++i) {
            size_t next = 0;
            for (size_t k = 0; k < m.nodes.size(); ++k) {
                const FxNode* f = next < fx.nodes.size() && fx.nodes[next].node == int(k) ? &fx.nodes[next++] : nullptr;
                const NifXform l = f && f->moves ? animated(*f, m.nodes[k].local, len * i / 24) : m.nodes[k].local;
                const int p = m.nodes[k].parent;
                w[k] = p >= 0 ? w[size_t(p)] * l : l;
                turns[k] = char((p >= 0 && turns[size_t(p)]) || (f && f->billboard >= 0));
            }
            for (const NifShape& s : m.shapes) {
                if (s.parentNode < 0) continue;
                const size_t n = size_t(s.parentNode);
                const NifXform d = w[n] * m.nodes[n].world.inverse();
                for (size_t v = 0; v + 2 < s.positions.size(); v += 3) {
                    float q[3];
                    d.apply(&s.positions[v], q);
                    if (turns[n]) {  // gira alrededor de su nodo
                        const float o[3] = {q[0] - w[n].t[0], q[1] - w[n].t[1], q[2] - w[n].t[2]};
                        grow(w[n].t, std::sqrt(dot3(o, o)));
                    } else grow(q, 0);
                }
            }
            if (len <= 0) break;
        }
    }
    for (const FxSystem& s : fx.systems)
        for (const FxEmitter& e : s.emitters) {
            const int n = e.node >= 0 ? e.node : s.node;
            float at[3] = {0, 0, 0};
            if (n >= 0) std::memcpy(at, m.nodes[size_t(n)].world.t, sizeof(at));
            float r = std::min(2500.0f, (e.speed + std::fabs(e.speedVar)) * (e.life + std::fabs(e.lifeVar))) + e.radius + std::fabs(e.radiusVar);
            if (e.volume == FxVolume::Mesh) {
                for (size_t v = 0; v + 2 < e.points.size(); v += 3) {
                    float q[3];
                    (n >= 0 ? m.nodes[size_t(n)].world : NifXform{}).apply(&e.points[v], q);
                    grow(q, r);
                }
                continue;
            }
            grow(at, r + 0.5f * std::sqrt(4 * e.size[0] * e.size[0] + e.size[1] * e.size[1] + e.size[2] * e.size[2]));
        }
}

void RegionLight::color(const EsmFile& esm, uint32_t region, float hour, float out[3]) {
    auto [it, fresh] = cache_.try_emplace(region);
    Entry& e = it->second;
    if (fresh) {
        // El tiempo más probable de la región
        uint32_t best = 0;
        int chance = -1;
        for (const ClimateDef::Entry& w : regionWeathers(esm, region))
            if (w.chance > chance) chance = w.chance, best = w.weather;
        WeatherDef w;
        if (best && readWeather(esm, best, w)) {
            e.ok = true;
            for (int t = 0; t < kSkyTimes; ++t)
                for (int k = 0; k < 3; ++k) e.sun[t][k] = skyToGamma(w.color[kSunlightColor][t][k]);
        }
    }
    if (!e.ok) return;  // se queda el que trae
    static const SkySystem plain;       // horas de amanecer y atardecer de un clima normal
    float w[kSkyTimes];
    plain.timeWeights(hour, w);
    for (int k = 0; k < 3; ++k) {
        out[k] = 0;
        for (int t = 0; t < kSkyTimes; ++t) out[k] += e.sun[t][k] * w[t];
    }
}

}  // namespace f3
