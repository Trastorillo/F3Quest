#include "world/destruction.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>

#include "world/collision.h"
#include "world/door_anim.h"

namespace f3 {
namespace {

uint32_t rd32(const uint8_t* p) { return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }

constexpr float kSlack = 0.001f;  // %: el tope de una etapa la deja justo en su salud

std::string lower(std::string s) {
    for (char& c : s) if (c >= 'A' && c <= 'Z') c = char(c + 32);
    return s;
}

// Cuaternión (w, x, y, z) de girar a radianes alrededor de un eje unitario
void turn(const float axis[3], float a, float q[4]) {
    const float s = std::sin(a * 0.5f);
    q[0] = std::cos(a * 0.5f), q[1] = axis[0] * s, q[2] = axis[1] * s, q[3] = axis[2] * s;
}
void mul(const float a[4], const float b[4], float o[4]) {
    const float r[4] = {a[0] * b[0] - a[1] * b[1] - a[2] * b[2] - a[3] * b[3], a[0] * b[1] + a[1] * b[0] + a[2] * b[3] - a[3] * b[2],
                        a[0] * b[2] - a[1] * b[3] + a[2] * b[0] + a[3] * b[1], a[0] * b[3] + a[1] * b[2] - a[2] * b[1] + a[3] * b[0]};
    std::memcpy(o, r, sizeof(r));
}
void rows(const float q[4], float r[9]) {
    const float w = q[0], x = q[1], y = q[2], z = q[3];
    const float m[9] = {1 - 2 * (y * y + z * z), 2 * (x * y - w * z), 2 * (x * z + w * y),
                        2 * (x * y + w * z), 1 - 2 * (x * x + z * z), 2 * (y * z - w * x),
                        2 * (x * z - w * y), 2 * (y * z + w * x), 1 - 2 * (x * x + y * y)};
    std::memcpy(r, m, sizeof(m));
}
void quatOf(const float r[9], float q[4]) {
    const float tr = r[0] + r[4] + r[8];
    if (tr > 0) {
        const float s = std::sqrt(tr + 1) * 2;
        q[0] = s / 4, q[1] = (r[7] - r[5]) / s, q[2] = (r[2] - r[6]) / s, q[3] = (r[3] - r[1]) / s;
        return;
    }
    const int i = r[0] > r[4] ? (r[0] > r[8] ? 0 : 2) : (r[4] > r[8] ? 1 : 2), j = (i + 1) % 3, k = (i + 2) % 3;
    const float s = std::sqrt(std::max(1e-8f, 1 + r[i * 4] - r[j * 4] - r[k * 4])) * 2;
    q[0] = (r[k * 3 + j] - r[j * 3 + k]) / s;
    q[1 + i] = s / 4;
    q[1 + j] = (r[j * 3 + i] + r[i * 3 + j]) / s;
    q[1 + k] = (r[k * 3 + i] + r[i * 3 + k]) / s;
}

}  // namespace

int Destruction::stageAt(float left) const {
    int at = -1;
    const float percent = health > 0 ? left / health * 100 : 0;
    for (size_t i = 0; i < stages.size(); ++i)
        if (percent <= float(stages[i].percent) + kSlack) at = int(i);
    return at;
}

int Destruction::lookAt(float left) const {
    int look = 0;
    for (int i = 0, n = stageAt(left); i <= n; ++i)
        if (stages[size_t(i)].look) look = stages[size_t(i)].look;
    return look;
}

bool readDestruction(const std::vector<SubRecord>& base, Destruction& out) {
    out = {};
    for (const SubRecord& s : base) {
        if (s.type == fourcc("DEST") && s.size >= 4) out.health = float(int32_t(rd32(s.data)));
        else if (s.type == fourcc("DSTD") && s.size >= 12) {
            DestroyStage d;
            d.percent = s.data[0], d.number = s.data[2], d.flags = s.data[3];
            d.burn = float(int32_t(rd32(s.data + 4)));
            d.explosion = rd32(s.data + 8);
            out.stages.push_back(d);
        } else if (s.type == fourcc("DMDL") && s.size > 1 && !out.stages.empty()) {
            const std::string path(reinterpret_cast<const char*>(s.data), strnlen(reinterpret_cast<const char*>(s.data), s.size));
            size_t i = 0;
            while (i < out.looks.size() && lower(out.looks[i]) != lower(path)) ++i;
            if (i == out.looks.size()) out.looks.push_back(path);
            out.stages.back().look = int(i) + 1;
        }
    }
    return out.health > 0;
}

bool readDestruction(const EsmFile& esm, uint32_t base, Destruction& out) {
    out = {};
    const Record* r = esm.byFormId(base);
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    return r && esm.subRecords(*r, subs, scratch) && readDestruction(subs, out);
}

KfAnim wreckThrow(const NifModel& model, float& reach) {
    KfAnim out;
    reach = 0;
    struct Box {
        float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
        void add(const float* p) { for (int k = 0; k < 3; ++k) lo[k] = std::min(lo[k], p[k]), hi[k] = std::max(hi[k], p[k]); }
        float size() const { float d = 0; for (int k = 0; k < 3; ++k) d += (hi[k] - lo[k]) * (hi[k] - lo[k]); return std::sqrt(d); }
        bool empty() const { return lo[0] > hi[0]; }
    };
    Box all;
    std::vector<Box> whole(model.nodes.size());  // cada nodo con todo lo que cuelga de él
    for (const NifShape& s : model.shapes)
        for (size_t i = 0; i + 2 < s.positions.size(); i += 3) {
            all.add(&s.positions[i]);
            for (int n = s.parentNode; n > 0 && size_t(n) < whole.size(); n = model.nodes[size_t(n)].parent) whole[size_t(n)].add(&s.positions[i]);
        }
    if (all.empty()) return out;
    // Una pieza es un nodo pequeño que cuelga de uno que no lo es (la raíz, o el que agrupa los restos). La carrocería se
    // queda; un tornillo no se nota; y con el nombre repetido no se puede mover una sin la otra
    auto small = [&](size_t n) { return whole[n].size() <= all.size() * 0.5f; };
    std::map<std::string, int> named;
    for (const NifNode& n : model.nodes) ++named[lower(n.name)];
    std::vector<size_t> pieces;
    for (size_t n = 1; n < model.nodes.size(); ++n) {
        const int up = model.nodes[n].parent;
        if (whole[n].empty() || !small(n) || whole[n].size() < 15 || (up > 0 && small(size_t(up)))) continue;
        if (!model.nodes[n].name.empty() && named[lower(model.nodes[n].name)] == 1) pieces.push_back(n);
    }
    std::sort(pieces.begin(), pieces.end(), [&](size_t a, size_t b) { return whole[a].size() < whole[b].size(); });
    // Hecho todo de trozos (un autobús): vuelan los menores y el resto aguanta en pie
    pieces.resize(std::min<size_t>(pieces.size(), pieces.size() > 10 ? 7 : 6));
    constexpr int kSteps = 24;
    constexpr float kGravity = 1000;  // unidades/s²: algo más que la de verdad (686), para que el vuelo sea corto
    const float mid[2] = {(all.lo[0] + all.hi[0]) / 2, (all.lo[1] + all.hi[1]) / 2};
    for (size_t n : pieces) {
        const Box& b = whole[n];
        uint32_t seed = 2166136261u;  // siempre igual para la misma pieza
        for (char c : model.nodes[n].name) seed = (seed ^ uint8_t(c)) * 16777619u;
        auto rnd = [&] { seed ^= seed << 13, seed ^= seed >> 17, seed ^= seed << 5; return float(seed >> 8) / 16777216.0f; };
        float c[3], ext[3];
        for (int k = 0; k < 3; ++k) c[k] = (b.lo[k] + b.hi[k]) / 2, ext[k] = b.hi[k] - b.lo[k];
        // Hacia fuera, con algo de desvío, y tumbada: el lado más fino queda en vertical
        const float way = std::atan2(c[1] - mid[1], c[0] - mid[0]) + (rnd() - 0.5f) * 1.2f, far = 90 + 150 * rnd();
        const int thin = ext[0] < ext[1] ? (ext[0] < ext[2] ? 0 : 2) : (ext[1] < ext[2] ? 1 : 2);
        const float to[3] = {c[0] + std::cos(way) * far, c[1] + std::sin(way) * far, all.lo[2] + ext[thin] / 2 + 1};
        const float axis[3] = {std::sin(way), -std::cos(way), 0};
        float lay[4] = {1, 0, 0, 0};
        if (thin != 2) {
            const float a[3] = {thin == 1 ? 1.0f : 0.0f, thin == 0 ? 1.0f : 0.0f, 0};
            turn(a, 1.5707963f, lay);
        }
        const float up = 380 + 220 * rnd();
        const float fly = (up + std::sqrt(std::max(0.0f, up * up + 2 * kGravity * (c[2] - to[2])))) / kGravity;
        const float hop = 0.28f, total = fly + hop, spins = 6.2831853f * float(1 + int(rnd() * 2));
        const NifXform& rest = model.nodes[n].world;
        const int up0 = model.nodes[n].parent;
        const NifXform back = up0 >= 0 ? model.nodes[size_t(up0)].world.inverse() : NifXform{};
        KfTrack t;
        t.node = lower(model.nodes[n].name);
        t.stop = total;
        for (int i = 0; i <= kSteps; ++i) {
            const float s = total * float(i) / kSteps, air = std::min(1.0f, s / fly);
            float at[3], q[4], spin[4], r[9];
            const float slide = air * 0.9f + 0.1f * std::min(1.0f, s / total);
            for (int k = 0; k < 2; ++k) at[k] = c[k] + (to[k] - c[k]) * slide;
            const float bounce = std::max(0.0f, s - fly) / hop;  // un bote pequeño al caer
            at[2] = s < fly ? c[2] + up * s - kGravity * s * s / 2 : to[2] + 16 * 4 * bounce * (1 - bounce);
            at[2] = std::max(at[2], to[2]);
            // Gira en el aire y acaba tumbada: la vuelta entera se completa justo al tocar el suelo
            turn(axis, spins * air, spin);
            float half[4] = {1 + (lay[0] - 1) * air, lay[1] * air, lay[2] * air, lay[3] * air};
            const float len = std::sqrt(half[0] * half[0] + half[1] * half[1] + half[2] * half[2] + half[3] * half[3]);
            for (float& v : half) v /= len;
            mul(spin, half, q);
            rows(q, r);
            NifXform move, now;  // girar alrededor del centro de la pieza
            std::memcpy(move.r, r, sizeof(r));
            for (int k = 0; k < 3; ++k) move.t[k] = at[k] - (r[k * 3] * c[0] + r[k * 3 + 1] * c[1] + r[k * 3 + 2] * c[2]);
            now = back * (move * rest);
            float kq[4];
            quatOf(now.r, kq);
            if (i) {  // por el camino corto
                const float* p = &t.rVal[t.rVal.size() - 4];
                if (p[0] * kq[0] + p[1] * kq[1] + p[2] * kq[2] + p[3] * kq[3] < 0) for (float& v : kq) v = -v;
            }
            t.tTime.push_back(s), t.rTime.push_back(s);
            t.tVal.insert(t.tVal.end(), now.t, now.t + 3);
            t.rVal.insert(t.rVal.end(), kq, kq + 4);
        }
        out.duration = std::max(out.duration, total);
        reach = std::max(reach, std::hypot(to[0] - mid[0], to[1] - mid[1]) + b.size() / 2);
        out.tracks.push_back(std::move(t));
    }
    return out;
}

void showObject(CellScene& scene, CollisionWorld& collision, int placement, bool on) {
    if (placement < 0 || size_t(placement) >= scene.placements.size()) return;
    Placement& p = scene.placements[size_t(placement)];
    p.disabled = !on;
    if (p.actor) {
        p.hidden = !on;
        collision.setActors(scene);
        return;
    }
    scene.placements[size_t(placement + p.look)].hidden = !on;
    collision.setEnabled(placement + p.look, on);
}

bool setObjectLook(CellScene& scene, CollisionWorld& collision, DoorAnimator& anim, int placement, int look, float since) {
    if (placement < 0 || size_t(placement) >= scene.placements.size()) return false;
    Placement& p = scene.placements[size_t(placement)];
    if (look < 0 || look > p.looks) return false;
    if (look == p.look) return true;
    const bool on = !scene.placements[size_t(placement + p.look)].hidden;
    showObject(scene, collision, placement, false);
    p.look = look;
    p.disabled = !on;
    if (!on) return true;
    showObject(scene, collision, placement, true);
    if (look && anim.playSequence(scene, placement + look, kThrowSequence, since) > 0 && !anim.moving(placement + look))
        if (const auto* d = anim.shapeDeltas(placement + look)) collision.poseShapes(scene, placement + look, *d);
    return true;
}

}  // namespace f3
