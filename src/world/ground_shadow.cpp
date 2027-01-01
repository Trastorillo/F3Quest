#include "world/ground_shadow.h"
#include "world/water.h"

#include "world/sun_shadow.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace f3 {

namespace {
constexpr float kDark = 0.46f, kDarkActor = 0.5f, kDarkSun = 0.34f;
constexpr int kGatherEvery = 24, kAsksPerFrame = 2;

bool has(const std::string& s, const char* w) { return s.find(w) != std::string::npos; }
float smooth(float t) { t = std::clamp(t, 0.0f, 1.0f); return t * t * (3 - 2 * t); }
// Lo que es suelo, hierba o efecto no lleva
bool casts(const std::string& key) {
    const bool building = has(key, "architecture\\") || has(key, "dungeons\\");  // trozos de pared y de suelo
    if (building && !has(key, "clutter") && !has(key, "furniture") && !has(key, "props")) return false;
    return !has(key, "effects\\") && !has(key, "grass") && !has(key, "marker") && !has(key, "\\sky") && !has(key, "water") && !has(key, "carpet") && !has(key, "\\rug") &&
           !has(key, "road") && !has(key, "decal") && !has(key, "shadow");
}
}  // namespace

Image GroundShadows::atlas() {
    constexpr int n = 64;
    Image im;
    im.width = n * 2, im.height = n;
    im.rgba.assign(size_t(n) * n * 8, 0);
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n * 2; ++x) {
            const float u = std::fabs((float(x % n) + 0.5f) / n * 2 - 1), v = std::fabs((float(y) + 0.5f) / n * 2 - 1);
            float a;
            if (x < n) {
                a = smooth(1.04f - std::sqrt(u * u + v * v));
            } else {  // 0 en el borde y todo desde el 65 % del centro
                const float dx = std::max(u - 0.3f, 0.0f) / 0.7f, dy = std::max(v - 0.3f, 0.0f) / 0.7f;
                a = smooth((1 - std::sqrt(dx * dx + dy * dy)) * 1.9f);
            }
            if (x % n == 0 || x % n == n - 1 || y == 0 || y == n - 1) a = 0;
            im.rgba[(size_t(y) * n * 2 + size_t(x)) * 4 + 3] = uint8_t(std::lround(a * 255));
        }
    return im;
}

void GroundShadows::begin(const FxView& view, const float* sun, float sunlight) {
    view_ = view;
    ++frame_;
    casters_.clear();
    sunlight_ = sun && sun[2] > 0.05f ? std::clamp(sunlight, 0.0f, 1.0f) * std::min(1.0f, (sun[2] - 0.05f) / 0.12f) : 0;
    outside_ = sun != nullptr;
    if (sun) std::memcpy(sun_, sun, sizeof sun_);
    if (frame_ % 512) return;
    for (auto it = shapes_.begin(); it != shapes_.end();) it = frame_ - it->second.last > 600 ? shapes_.erase(it) : std::next(it);
    for (auto it = poses_.begin(); it != poses_.end();) it = frame_ - it->second.last > 600 ? poses_.erase(it) : std::next(it);
    for (auto it = scenes_.begin(); it != scenes_.end();) it = frame_ - it->second.at > 600 ? scenes_.erase(it) : std::next(it);
}

void GroundShadows::pose(const CellScene& scene, int placement, const NifModel& skeleton, const std::vector<NifXform>& world) {
    const size_t n = std::min(skeleton.nodes.size(), world.size());
    float sum[2] = {0, 0}, sq[3] = {0, 0, 0}, low = 1e9f, high = -1e9f;
    int count = 0;
    for (size_t i = 0; i < n; ++i) {
        const std::string& name = skeleton.nodes[i].name;
        if (name.size() < 7 || (name[0] != 'B' && name[0] != 'b') || name.compare(1, 5, "ip01 ")) continue;  // los que no son huesos quedan lejos
        const float* t = world[i].t;
        sum[0] += t[0], sum[1] += t[1], sq[0] += t[0] * t[0], sq[1] += t[1] * t[1], sq[2] += t[0] * t[1];
        low = std::min(low, t[2]), high = std::max(high, t[2]);
        ++count;
    }
    if (count < 4) return;
    Pose& p = poses_[key(scene, placement)];
    const float k = 1.0f / float(count), mx = sum[0] * k, my = sum[1] * k;
    const float xx = sq[0] * k - mx * mx, yy = sq[1] * k - my * my, xy = sq[2] * k - mx * my;
    const float mid = (xx + yy) / 2, off = std::sqrt((xx - yy) * (xx - yy) / 4 + xy * xy), turn = 0.5f * std::atan2(2 * xy, xx - yy);
    const float la = 1.75f * std::sqrt(std::max(mid + off, 0.0f)) + 11, lb = 1.75f * std::sqrt(std::max(mid - off, 0.0f)) + 11;
    p.at[0] = mx, p.at[1] = my, p.at[2] = low, p.high = high - low;
    p.a[0] = std::cos(turn) * la, p.a[1] = std::sin(turn) * la, p.b[0] = -std::sin(turn) * lb, p.b[1] = std::cos(turn) * lb;
    p.last = frame_;
}

// Lo que ocupa abajo: la caja, girada con el modelo, de lo que tiene a menos de un metro de su punto más bajo
void GroundShadows::measure(const CellScene& s, const Placement& p, Shape& out) {
    out.use = false;
    out.under.ok = out.away.ok = false;
    out.under.asked = out.away.asked = -1000;
    std::memcpy(out.was, p.m, sizeof out.was);
    const NifModel& model = s.models[size_t(p.model)];
    size_t total = 0;
    auto solid = [](const NifShape& f) { return !f.unlit && !f.alphaBlend && !f.startsHidden && !f.indices.empty() && !isWaterShape(f); };
    for (const NifShape& f : model.shapes) if (solid(f)) total += f.positions.size() / 3;
    if (!total) return;
    const size_t step = total / 500 + 1;
    float ax[2] = {p.m[0], p.m[1]};
    if (std::hypot(ax[0], ax[1]) < 0.4f * std::sqrt(p.m[0] * p.m[0] + p.m[1] * p.m[1] + p.m[2] * p.m[2])) ax[0] = p.m[4], ax[1] = p.m[5];
    const float l = std::hypot(ax[0], ax[1]);
    if (l <= 0) return;
    ax[0] /= l, ax[1] /= l;
    std::vector<float> at;
    float low = 1e9f, high = -1e9f;
    for (const NifShape& f : model.shapes) {
        if (!solid(f)) continue;
        for (size_t i = 0; i + 2 < f.positions.size(); i += 3 * step) {
            const float* v = &f.positions[i];
            for (int k = 0; k < 3; ++k) at.push_back(p.m[k] * v[0] + p.m[4 + k] * v[1] + p.m[8 + k] * v[2] + p.m[12 + k]);
            low = std::min(low, at.back()), high = std::max(high, at.back());
        }
    }
    float lo[2] = {1e9f, 1e9f}, hi[2] = {-1e9f, -1e9f};
    for (size_t i = 0; i < at.size(); i += 3) {
        if (at[i + 2] > low + 70) continue;
        const float x = at[i] - p.m[12], y = at[i + 1] - p.m[13], c[2] = {x * ax[0] + y * ax[1], -x * ax[1] + y * ax[0]};
        for (int k = 0; k < 2; ++k) lo[k] = std::min(lo[k], c[k]), hi[k] = std::max(hi[k], c[k]);
    }
    const float ha = (hi[0] - lo[0]) / 2, hb = (hi[1] - lo[1]) / 2, ca = (hi[0] + lo[0]) / 2, cb = (hi[1] + lo[1]) / 2;
    out.high = high - low;
    if (out.high < 3 || ha > 115 || hb > 115 || std::max(ha, hb) < 1.5f) return;
    out.margin = std::clamp(0.3f * std::min({ha, hb, out.high}) + 1.5f, 2.0f, 13.0f);
    out.at[0] = p.m[12] + ca * ax[0] - cb * ax[1], out.at[1] = p.m[13] + ca * ax[1] + cb * ax[0], out.at[2] = low;
    out.a[0] = ax[0] * (ha + out.margin), out.a[1] = ax[1] * (ha + out.margin), out.b[0] = -ax[1] * (hb + out.margin), out.b[1] = ax[0] * (hb + out.margin);
    out.use = true;
}

void GroundShadows::add(const CellScene& s) {
    Near& near = scenes_[&s];
    if (near.of != s.placements.size() || frame_ - near.at >= kGatherEvery) {
        near.at = frame_, near.of = s.placements.size();
        near.objects.clear(), near.actors.clear();
        std::vector<std::pair<float, int>> order;
        for (size_t i = 0; i < s.placements.size(); ++i) {
            const Placement& p = s.placements[i];
            if (p.model < 0 || size_t(p.model) >= s.models.size() || (!p.actor && (p.radius < 3 || p.radius > 260))) continue;
            const float dx = p.center[0] - view_.eye[0], dy = p.center[1] - view_.eye[1], dz = p.center[2] - view_.eye[2], d = std::sqrt(dx * dx + dy * dy + dz * dz);
            if (d - p.radius > (p.actor ? kActorReach : std::min(kObjectReach, 150 + p.radius * 25))) continue;  // una lata de lejos no se nota
            if (p.actor) near.actors.push_back(int(i));
            else if (size_t(p.model) >= s.modelKeys.size() || casts(s.modelKeys[size_t(p.model)])) order.push_back({d, int(i)});
        }
        const size_t n = std::min(order.size(), size_t(kMaxObjects * 2));
        std::partial_sort(order.begin(), order.begin() + ptrdiff_t(n), order.end());
        for (size_t i = 0; i < n; ++i) near.objects.push_back(order[i].second);
    }
    auto far = [&](const float* at) { return std::sqrt((at[0] - view_.eye[0]) * (at[0] - view_.eye[0]) + (at[1] - view_.eye[1]) * (at[1] - view_.eye[1]) + (at[2] - view_.eye[2]) * (at[2] - view_.eye[2])); };
    for (int i : near.objects) {
        const Placement& p = s.placements[size_t(i)];
        if (p.hidden) continue;
        Shape& c = shapes_[key(s, i)];
        if (!c.last || std::memcmp(c.was, p.m, sizeof c.was)) {
            measure(s, p, c);
            if (trace && c.use) trace(s, i, c.at, std::hypot(c.a[0], c.a[1]), std::hypot(c.b[0], c.b[1]), c.high);
        }
        c.last = frame_;
        if (!c.use) continue;
        const float d = far(c.at), reach = std::min(kObjectReach, 150 + p.radius * 25);
        casters_.push_back({&c, d, kDark * std::min(1.0f, 0.55f + c.high / 60) * std::clamp((reach - d) / (reach * 0.25f), 0.0f, 1.0f), false, p.radius >= SunShadow::kLeast});
    }
    for (int i : near.actors) {
        const Placement& p = s.placements[size_t(i)];
        if (p.hidden) continue;
        const auto it = poses_.find(key(s, i));
        Pose still{{0, 0, 0}, {24, 0}, {0, 20}, 115};
        const Pose& o = it != poses_.end() ? it->second : still;
        if (it != poses_.end()) it->second.last = frame_;
        Shape& c = shapes_[key(s, i)];
        c.last = frame_, c.use = true, c.margin = 0;
        const float* m = p.m;
        for (int k = 0; k < 3; ++k) c.at[k] = m[k] * o.at[0] + m[4 + k] * o.at[1] + m[8 + k] * o.at[2] + m[12 + k];
        for (int k = 0; k < 2; ++k) c.a[k] = m[k] * o.a[0] + m[4 + k] * o.a[1], c.b[k] = m[k] * o.b[0] + m[4 + k] * o.b[1];
        c.high = o.high * std::fabs(m[10]);
        const float d = far(c.at);
        casters_.push_back({&c, d, kDarkActor * std::clamp((kActorReach - d) / (kActorReach * 0.25f), 0.0f, 1.0f), true});
    }
}

void GroundShadows::blob(const float feet[3], float radius) {
    Shape& c = shapes_[1];
    c.last = frame_, c.use = true, c.high = 115;
    std::memcpy(c.at, feet, sizeof c.at);
    c.a[0] = radius, c.a[1] = 0, c.b[0] = 0, c.b[1] = radius;
    casters_.push_back({&c, 0, kDarkActor * 0.8f, true});
}

// El suelo en cada punto. Los que quedan en otra altura (el borde de la mesa, un escalón) no llevan sombra
void GroundShadows::settle(Patch& patch, const float at[3], const float a[2], const float b[2], float up, float down, float edgeA, float edgeB, bool actor, const Ground& ground, const Patch* like) {
    ++asked;
    patch.asked = frame_;
    std::memcpy(patch.at, at, sizeof patch.at);
    patch.ok = false;
    float base;
    if (!ground(at[0], at[1], at[2] + up, at[2] - down, base)) {
        // Lo que tiene un hueco debajo del centro, o el centro fuera
        bool any = false;
        for (int c = 0; c < 4 && !any; ++c) {
            const float s = c & 1 ? 0.5f : -0.5f, t = c & 2 ? 0.5f : -0.5f;
            any = ground(at[0] + a[0] * s + b[0] * t, at[1] + a[1] * s + b[1] * t, at[2] + up, at[2] - down, base);
        }
        if (!any) return;
    }
    const float ga[kSide] = {-1, -edgeA, edgeA, 1}, gb[kSide] = {-1, -edgeB, edgeB, 1};  // los de quad: si no, en cuesta queda torcida
    // En el terreno: un personaje, si no pisa otra cosa; lo demás, si llega hasta él y no hay un suelo puesto encima alrededor
    constexpr float kSame = 2;
    float flat;
    bool bare = outside_ && land && land(at[0], at[1], flat) && flat <= at[2] + up && (like ? like->bare : actor ? flat >= at[2] - down && base <= flat + kSame : at[2] < flat + 4);
    if (bare && !like) {
        int round = 0, clear = 0;
        for (int j = 0; j < kSide; ++j)
            for (int i = 0; i < kSide; ++i) {
                if (i % 3 && j % 3) continue;
                const float x = at[0] + a[0] * ga[i] + b[0] * gb[j], y = at[1] + a[1] * ga[i] + b[1] * gb[j];
                float z, over;
                if (!land(x, y, z)) continue;
                ++round, clear += !ground(x, y, z + 60, z - 1, over) || over <= z + kSame;
            }
        bare = clear * (actor ? 2 : 6) >= round && round;
    }
    patch.bare = bare;
    if (bare) base = flat;
    // Si no, a medias entre el terreno y lo que tiene encima no: ahí la mancha haría puente por el aire
    const bool split = outside_ && land && !bare;
    auto onLand = [&](float x, float y, float z) { float l; return land(x, y, l) && z <= l + kSame; };
    const bool low = split && onLand(at[0], at[1], base);
    int apart = 0;
    for (int j = 0; j < kSide; ++j)
        for (int i = 0; i < kSide; ++i) {
            const float s = ga[i], t = gb[j], x = a[0] * s + b[0] * t, y = a[1] * s + b[1] * t, slack = 4 + (outside_ ? 0.6f : 0.25f) * std::hypot(x, y);
            float z;
            bool found = bare ? land(at[0] + x, at[1] + y, z) : ground(at[0] + x, at[1] + y, base + slack, base - slack, z);
            if (split && found && std::fabs(z - base) > 4 && onLand(at[0] + x, at[1] + y, z) != low) found = false, ++apart;
            const bool on = found && std::fabs(z - base) <= slack;
            const int n = j * kSide + i;
            patch.z[n] = found ? z : base, patch.on[n] = on ? 1.0f : 0.0f;
        }
    patch.ok = actor || apart <= kSide;
}

void GroundShadows::quad(FxFrame& frame, const Patch& patch, const float at[2], const float a[2], const float b[2], bool box, float edgeA, float edgeB, float alpha) {
    const float ga[kSide] = {-1, -edgeA, edgeA, 1}, gb[kSide] = {-1, -edgeB, edgeB, 1};
    // La de esquinas estira solo el centro de la textura; la redonda va entera
    const float ta[kSide] = {0, box ? 0.35f : 0.5f - edgeA / 2, box ? 0.65f : 0.5f + edgeA / 2, 1}, tb[kSide] = {0, box ? 0.35f : 0.5f - edgeB / 2, box ? 0.65f : 0.5f + edgeB / 2, 1};
    for (int j = 0; j + 1 < kSide; ++j)
        for (int i = 0; i + 1 < kSide; ++i) {
            const int corner[4][2] = {{i, j}, {i + 1, j}, {i + 1, j + 1}, {i, j + 1}};
            if (!(patch.on[j * kSide + i] + patch.on[j * kSide + i + 1] + patch.on[(j + 1) * kSide + i] + patch.on[(j + 1) * kSide + i + 1] > 0)) continue;
            for (const auto& c : corner) {
                const int n = c[1] * kSide + c[0];
                FxVertex v;
                v.pos[0] = at[0] + a[0] * ga[c[0]] + b[0] * gb[c[1]] - frame.origin[0];
                v.pos[1] = at[1] + a[1] * ga[c[0]] + b[1] * gb[c[1]] - frame.origin[1];
                v.pos[2] = patch.z[n] + 0.6f - frame.origin[2];
                v.uv[0] = ta[c[0]] * 0.5f + (box ? 0.5f : 0.0f), v.uv[1] = tb[c[1]];
                v.color[0] = v.color[1] = v.color[2] = 255;  // la textura ya es negra
                v.color[3] = uint8_t(std::lround(std::clamp(alpha * patch.on[n], 0.0f, 1.0f) * 255));
                frame.vertices.push_back(v);
            }
            ++frame.batches.back().quads;
        }
}

void GroundShadows::build(FxFrame& frame, uint32_t texture, const Ground& ground) {
    frame.begin(view_);
    objects = actors = asked = 0;
    if (!texture || casters_.empty()) return;
    std::sort(casters_.begin(), casters_.end(), [](const Caster& a, const Caster& b) { return a.dist < b.dist; });
    frame.batches.push_back({texture, 6, 7, 0, 0});
    for (const Caster& c : casters_) {
        if (c.actor ? actors >= kMaxActors : objects >= kMaxObjects) continue;
        Shape& s = *c.shape;
        const float d[3] = {s.at[0] - view_.eye[0], s.at[1] - view_.eye[1], s.at[2] - view_.eye[2]}, size = std::hypot(s.a[0], s.a[1]) + std::hypot(s.b[0], s.b[1]);
        if (c.alpha <= 0.01f || d[0] * view_.fwd[0] + d[1] * view_.fwd[1] + d[2] * view_.fwd[2] < -size - 160) continue;
        ++(c.actor ? actors : objects);
        // Fuera, muchas cosas están medio enterradas
        const float up = c.actor ? 14.0f : outside_ ? std::clamp(s.high * 0.6f, 6.0f, 60.0f) : 5.0f, down = c.actor ? 130.0f : 9.0f;
        // Quien anda estrena suelo cada poco; lo que está quieto, casi nunca (algo de debajo puede haberse movido)
        auto stale = [&](const Patch& p) {
            const float moved = std::hypot(p.at[0] - s.at[0], p.at[1] - s.at[1]) + std::fabs(p.at[2] - s.at[2]);
            return !p.ok ? frame_ - p.asked > 90 : (moved > 3 && frame_ - p.asked >= 3) || frame_ - p.asked > 900;
        };
        const float la = std::hypot(s.a[0], s.a[1]), lb = std::hypot(s.b[0], s.b[1]);
        const float edgeA = c.actor ? 0.34f : 1 - std::min(0.95f, 2.3f * s.margin / la), edgeB = c.actor ? 0.34f : 1 - std::min(0.95f, 2.3f * s.margin / lb);
        if (stale(s.under) && asked < kAsksPerFrame) settle(s.under, s.at, s.a, s.b, up, down, edgeA, edgeB, c.actor, ground);
        if (!s.under.ok) continue;
        // En el aire se va aclarando
        float level = 0;
        for (int i : {5, 6, 9, 10}) level = std::max(level, s.under.on[i] > 0 ? s.under.z[i] : -1e9f);
        const float above = c.actor ? std::clamp(1 - (s.at[2] - 12 - level) / 90, 0.0f, 1.0f) : 1.0f;
        quad(frame, s.under, s.at, s.a, s.b, !c.actor, edgeA, edgeB, c.alpha * above);
        if (sunlight_ <= 0 || s.high < 22 || (sunAt && c.mapped)) continue;
        if (!sunAt) {
            s.sunny = 1;
        } else {
            // De vez en cuando, y cada uno en su fotograma; quieto, casi nunca
            if (s.sunny < 0 || frame_ - s.sunAsked >= (c.actor ? 12 : 90)) s.sunGoal = sunAt(s.at), s.sunAsked = frame_;
            s.sunny = s.sunny < 0 ? s.sunGoal : s.sunny + std::clamp(s.sunGoal - s.sunny, -0.08f, 0.08f);
        }
        if (s.sunny <= 0.02f) continue;
        // La del sol, tumbada hacia el otro lado
        const float flat = std::hypot(sun_[0], sun_[1]);
        if (flat < 0.05f) continue;
        const float dir[2] = {-sun_[0] / flat, -sun_[1] / flat}, len = std::min(s.high * flat / sun_[2], std::min(s.high * 1.8f, 260.0f));
        const float across = std::max(std::fabs(s.a[0] * dir[1] - s.a[1] * dir[0]), std::fabs(s.b[0] * dir[1] - s.b[1] * dir[0])) * (c.actor ? 0.9f : 1.0f);
        const float at[3] = {s.at[0] + dir[0] * len * 0.45f, s.at[1] + dir[1] * len * 0.45f, s.at[2]};
        const float a[2] = {dir[0] * (len * 0.55f + across * 0.6f), dir[1] * (len * 0.55f + across * 0.6f)}, b[2] = {-dir[1] * across, dir[0] * across};
        const float moved = std::hypot(s.away.at[0] - at[0], s.away.at[1] - at[1]) + std::fabs(s.away.at[2] - at[2]);
        if ((!s.away.ok ? frame_ - s.away.asked > 90 : (moved > 6 && frame_ - s.away.asked >= 4) || frame_ - s.away.asked > 900) && asked < kAsksPerFrame * 2) settle(s.away, at, a, b, up + 0.5f * len, down + 0.5f * len, 0.34f, 0.34f, c.actor, ground, &s.under);
        if (s.away.ok) quad(frame, s.away, at, a, b, false, 0.34f, 0.34f, c.alpha / kDark * kDarkSun * sunlight_ * above * s.sunny);
    }
}

}  // namespace f3
