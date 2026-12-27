#include "world/halo.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <string>

#include "data/game_files.h"

namespace f3 {

namespace {
constexpr float kStrength = 0.62f, kSpread = 3.0f;
constexpr int kRayEvery = 30;
constexpr float kShare = 1.35f, kLeast = 0.65f;  // Halos::share

float top3(const float* c) { return std::max({c[0], c[1], c[2]}); }

// Las texturas en pequeño: basta para saber dónde brilla y de qué color. Las comparten todas las celdas
std::shared_ptr<const Image> small(const GameData& data, const std::string& path) {
    static std::mutex mu;
    static std::map<std::string, std::shared_ptr<const Image>> known;
    std::string key = BsaArchive::normalize(path);
    if (key.rfind("textures\\", 0) != 0) key = "textures\\" + key;
    std::lock_guard<std::mutex> lock(mu);
    if (const auto it = known.find(key); it != known.end()) return it->second;
    std::shared_ptr<Image> im;
    std::vector<uint8_t> bytes;
    if (data.read(key, bytes)) {
        im = std::make_shared<Image>();
        if (!decodeDds(bytes.data(), bytes.size(), *im, 64) || im->rgba.empty()) im.reset();
    }
    return known[key] = im;
}

struct Sum { float light = 0, at[3] = {}, square = 0, normal[3] = {}, color[3] = {}; };

void shapeHalos(const GameData& data, const NifShape& s, int index, bool own, std::vector<Halo>& out) {
    // Lo que da luz: con mapa de brillo, lo que diga; sin luz del mundo y opaco (tubos, pantallas), su propia textura; y la bombilla que es toda luz
    const float glow = top3(s.emissive);
    const bool map = !s.glow.empty() && (glow > 0.05f || s.externalEmit), bare = s.unlit && !s.alphaBlend, bulb = !s.unlit && !s.alphaBlend && s.glow.empty() && (glow > 0.6f || s.externalEmit);
    if ((!map && !bare && !bulb) || s.skinned || s.startsHidden || s.uvs.size() / 2 != s.positions.size() / 3) return;
    float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f};
    for (size_t i = 0; i < s.positions.size(); ++i) lo[i % 3] = std::min(lo[i % 3], s.positions[i]), hi[i % 3] = std::max(hi[i % 3], s.positions[i]);
    const float size = std::max({hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2]});
    if (bare && size > 320) return;
    if (bulb && size > 90) {  // ristras de bombillas y letras de un letrero, todo en una forma. Una pared con luz propia, no
        float area = 0;
        for (size_t t = 0; t + 2 < s.indices.size(); t += 3) {
            const float *a = &s.positions[size_t(s.indices[t]) * 3], *b = &s.positions[size_t(s.indices[t + 1]) * 3], *c = &s.positions[size_t(s.indices[t + 2]) * 3];
            const float x[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, y[3] = {c[0] - a[0], c[1] - a[1], c[2] - a[2]};
            area += 0.5f * std::sqrt((x[1] * y[2] - x[2] * y[1]) * (x[1] * y[2] - x[2] * y[1]) + (x[2] * y[0] - x[0] * y[2]) * (x[2] * y[0] - x[0] * y[2]) + (x[0] * y[1] - x[1] * y[0]) * (x[0] * y[1] - x[1] * y[0]));
        }
        if (glow < 0.95f || area > 45000) return;
    }
    const std::shared_ptr<const Image> im = small(data, map ? s.glow : s.diffuse);
    if (!im) return;
    std::map<std::array<int, 3>, Sum> cells;
    const float step = std::clamp(size / 40, 8.0f, 14.0f), cell = bulb ? 32.0f : std::clamp(size / 3, 45.0f, 90.0f);
    for (size_t t = 0; t + 2 < s.indices.size(); t += 3) {
        const float *p[3], *uv[3];
        for (int k = 0; k < 3; ++k) p[k] = &s.positions[size_t(s.indices[t + size_t(k)]) * 3], uv[k] = &s.uvs[size_t(s.indices[t + size_t(k)]) * 2];
        float e1[3], e2[3];
        for (int k = 0; k < 3; ++k) e1[k] = p[1][k] - p[0][k], e2[k] = p[2][k] - p[0][k];
        const float n[3] = {e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0]}, twice = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        if (twice < 1e-4f) continue;
        const float edge = std::sqrt(std::max(e1[0] * e1[0] + e1[1] * e1[1] + e1[2] * e1[2], e2[0] * e2[0] + e2[1] * e2[1] + e2[2] * e2[2]));
        const int cuts = std::clamp(int(std::ceil(edge / step)), 1, 40);
        const float area = twice / 2 / float(cuts * cuts);
        for (int i = 0; i < cuts; ++i)
            for (int j = 0; j < 2 * (cuts - i) - 1; ++j) {
                // Centro de cada trocito
                const float a = (float(i) + (j & 1 ? 2.0f : 1.0f) / 3) / float(cuts), b = (float(j / 2) + (j & 1 ? 2.0f : 1.0f) / 3) / float(cuts);
                float u = uv[0][0] + (uv[1][0] - uv[0][0]) * a + (uv[2][0] - uv[0][0]) * b, v = uv[0][1] + (uv[1][1] - uv[0][1]) * a + (uv[2][1] - uv[0][1]) * b;
                if (!std::isfinite(u) || !std::isfinite(v)) continue;
                u -= std::floor(u), v -= std::floor(v);
                const uint8_t* c = &im->rgba[(size_t(std::min(int(v * float(im->height)), im->height - 1)) * size_t(im->width) + size_t(std::min(int(u * float(im->width)), im->width - 1))) * 4];
                if (s.alphaTest && !map && c[3] < s.alphaRef) continue;
                float rgb[3] = {c[0] / 255.0f, c[1] / 255.0f, c[2] / 255.0f};
                float light = top3(rgb);
                if (light < (bulb ? 0.08f : bare ? 0.55f : 0.25f)) continue;
                light = (bulb ? 0.8f : light * light) * area;
                float at[3];
                for (int k = 0; k < 3; ++k) at[k] = p[0][k] + e1[k] * a + e2[k] * b;
                Sum& m = cells[{int(std::floor((at[0] - lo[0]) / cell)), int(std::floor((at[1] - lo[1]) / cell)), int(std::floor((at[2] - lo[2]) / cell))}];
                m.light += light;
                for (int k = 0; k < 3; ++k) m.at[k] += at[k] * light, m.square += at[k] * at[k] * light, m.normal[k] += n[k] / twice * light, m.color[k] += rgb[k] * light;
            }
    }
    // Los trozos de al lado, juntos: un halo por letra o por bombilla, no uno por casilla
    std::vector<Sum> sums;
    for (auto& [k, m] : cells) sums.push_back(m);
    std::sort(sums.begin(), sums.end(), [](const Sum& a, const Sum& b) { return a.light > b.light; });
    std::vector<Sum> joined;
    for (const Sum& m : sums) {
        Sum* to = nullptr;
        for (Sum& o : joined) {
            float d = 0;
            for (int k = 0; k < 3; ++k) d += (o.at[k] / o.light - m.at[k] / m.light) * (o.at[k] / o.light - m.at[k] / m.light);
            if (d < cell * cell * 0.5f) { to = &o; break; }
        }
        if (!to) { joined.push_back(m); continue; }
        to->light += m.light, to->square += m.square;
        for (int k = 0; k < 3; ++k) to->at[k] += m.at[k], to->normal[k] += m.normal[k], to->color[k] += m.color[k];
    }
    if (joined.size() > size_t(bulb ? 40 : 8)) joined.resize(bulb ? 40 : 8);
    for (const Sum& m : joined) {
        Halo h;
        h.shape = index;
        float spread = m.square / m.light, turned = 0;
        for (int k = 0; k < 3; ++k) h.at[k] = m.at[k] / m.light, spread -= h.at[k] * h.at[k], h.normal[k] = m.normal[k] / m.light, turned += h.normal[k] * h.normal[k], h.color[k] = m.color[k] / m.light;
        h.radius = std::clamp(1.5f * std::sqrt(std::max(spread, 0.0f)) + 3, 5.0f, 130.0f);
        const float full = m.light / (3.1416f * h.radius * h.radius);
        h.strength = std::clamp(1.1f * std::sqrt(full), 0.0f, 1.0f) * (own ? 0.45f : 1.0f);
        if (m.light < 5 || h.strength < 0.1f) continue;
        h.flat = turned > 0.5f && !s.doubleSided;
        if (h.flat) for (float& k : h.normal) k /= std::sqrt(turned);
        const float top = top3(h.color);
        for (float& k : h.color) k /= top;
        h.lit = !bare;
        h.radius += 5;  // las pequeñas, que también se noten
        std::memcpy(h.emissive, s.emissive, sizeof h.emissive);
        out.push_back(h);
    }
}
}  // namespace

void sceneHalos(const GameData& data, CellScene& scene) {
    scene.halos.clear();
    std::vector<std::vector<Halo>> of(scene.models.size());
    std::vector<char> done(scene.models.size(), 0);
    for (size_t i = 0; i < scene.placements.size(); ++i) {
        const Placement& p = scene.placements[i];
        if (p.actor || p.model < 0 || size_t(p.model) >= scene.models.size()) continue;
        const size_t m = size_t(p.model);
        if (!done[m]) {
            done[m] = 1;
            const NifModel& model = scene.models[m];
            const std::string key = m < scene.modelKeys.size() ? scene.modelKeys[m] : std::string();
            if (key.find("effects\\") != std::string::npos || key.find("sky") != std::string::npos || key.find("fire") != std::string::npos) continue;
            bool own = false;  // el juego ya le pinta un resplandor
            for (const NifShape& s : model.shapes) own = own || (s.unlit && s.alphaBlend && s.blendDst == 0);
            for (size_t k = 0; k < model.shapes.size(); ++k) shapeHalos(data, model.shapes[k], int(k), own, of[m]);
        }
        for (Halo h : of[m]) h.placement = int(i), scene.halos.push_back(h);
    }
}

Image Halos::texture() {
    constexpr int n = 64;
    Image im;
    im.width = im.height = n;
    im.rgba.assign(size_t(n) * n * 4, 255);
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
            const float u = (float(x) + 0.5f) / n * 2 - 1, v = (float(y) + 0.5f) / n * 2 - 1, d = std::sqrt(u * u + v * v), t = std::max(1 - d, 0.0f);
            im.rgba[(size_t(y) * n + size_t(x)) * 4 + 3] = uint8_t(std::lround(255 * std::pow(t, 1.6f) * std::min(1.0f, t * 6)));
        }
    return im;
}

void Halos::begin(const FxView& view) {
    view_ = view;
    ++frame_;
    all_.clear();
    if (frame_ % 512) return;
    for (auto it = seen_.begin(); it != seen_.end();) it = frame_ - it->second.last > 600 ? seen_.erase(it) : std::next(it);
}

void Halos::add(const CellScene& scene, const SceneFx& fx, float gain) {
    for (size_t i = 0; i < scene.halos.size(); ++i) {
        const Halo& h = scene.halos[i];
        const Placement& p = scene.placements[size_t(h.placement)];
        if (p.hidden) continue;
        const float dx = p.center[0] - view_.eye[0], dy = p.center[1] - view_.eye[1], dz = p.center[2] - view_.eye[2], out = kReach + p.radius;
        if (dx * dx + dy * dy + dz * dz > out * out) continue;
        const auto* states = fx.shapes(h.placement);
        const FxShapeState* st = states && size_t(h.shape) < states->size() ? &(*states)[size_t(h.shape)] : nullptr;
        if (st && st->hidden) continue;
        One o;
        float level[3] = {1, 1, 1};
        if (h.lit) for (int k = 0; k < 3; ++k) level[k] = (st && st->colored ? st->color[k] : h.emissive[k]) * gain;
        else if (st && st->colored) std::memcpy(level, st->color, sizeof level);
        float at[3], n[3], scale = 0;
        std::memcpy(at, h.at, sizeof at), std::memcpy(n, h.normal, sizeof n);
        if (st && st->moved) st->delta.apply(h.at, at), st->delta.applyDir(h.normal, n);
        for (int k = 0; k < 3; ++k) {
            o.at[k] = p.m[k] * at[0] + p.m[4 + k] * at[1] + p.m[8 + k] * at[2] + p.m[12 + k];
            scale += p.m[k] * p.m[k];
        }
        scale = std::sqrt(scale);
        float to[3], d = 0;
        for (int k = 0; k < 3; ++k) to[k] = view_.eye[k] - o.at[k], d += to[k] * to[k];
        d = std::sqrt(d);
        o.radius = h.radius * scale, o.dist = d;
        if (d < 1 || d > kReach || -(to[0] * view_.fwd[0] + to[1] * view_.fwd[1] + to[2] * view_.fwd[2]) < -o.radius * kSpread) continue;
        float k = h.strength * kStrength * std::clamp((kReach - d) / 900, 0.0f, 1.0f);
        if (h.flat) {
            float facing = 0;
            for (int c = 0; c < 3; ++c) facing += to[c] / d * (p.m[c] * n[0] + p.m[4 + c] * n[1] + p.m[8 + c] * n[2]) / scale;
            k *= std::clamp(facing * 1.6f + 0.1f, 0.0f, 1.0f);
        }
        k *= std::clamp((d - 25) / (60 + o.radius * 1.5f), 0.12f, 1.0f);  // de cerca, que se pueda leer la pantalla
        float top = 0;
        for (int c = 0; c < 3; ++c) o.color[c] = h.color[c] * std::clamp(level[c], 0.0f, 1.3f) * k, top = std::max(top, o.color[c]);
        if (top < 0.012f) continue;
        o.weight = top * o.radius * o.radius / (d * d);
        o.key = key(scene, i);
        all_.push_back(o);
    }
}

// Lo que se ve en muchos halos, uno encima de otro (la lámpara de las dos figuras de Dukov, las teclas del Proyecto Pureza, una
// ristra vista de punta), se suma y lo dejaba todo blanco. Cada uno baja según lo que le echan encima los demás, para que juntos
// den lo que uno solo y algo menos, que ya llenan más sitio. Los que no se tocan, igual
void Halos::share(size_t n) {
    for (size_t i = 0; i < n; ++i) all_[i].share = 1;
    if (!haloShare) return;
    std::array<float, kMax> light, reach;
    for (size_t i = 0; i < n; ++i) light[i] = std::min(top3(all_[i].color), 1.0f) * seen_[all_[i].key].level, reach[i] = all_[i].radius * kSpread;
    for (size_t i = 0; i < n; ++i) {
        if (light[i] <= 0) continue;
        One& o = all_[i];
        float sum = 0;
        for (size_t j = 0; j < n; ++j) {
            if (light[j] <= 0) continue;
            float d[3], along = 0, far = 0;  // de la línea del ojo a este halo, a cuánto pasa el centro del otro
            for (int k = 0; k < 3; ++k) d[k] = all_[j].at[k] - view_.eye[k], along += d[k] * (o.at[k] - view_.eye[k]) / o.dist;
            if (along <= 0) continue;
            for (int k = 0; k < 3; ++k) { const float e = d[k] - (o.at[k] - view_.eye[k]) / o.dist * along; far += e * e; }
            if (far >= reach[j] * reach[j]) continue;
            const float t = 1 - std::sqrt(far) / reach[j];
            sum += light[j] * t * std::sqrt(t);  // casi lo que pinta texture()
        }
        sum /= std::max(light[i], kStrength);
        if (sum > 1) o.share = std::max(std::pow(sum, -kShare), kLeast / sum);
    }
}

void Halos::build(FxFrame& frame, uint32_t texture, const Ray& ray) {
    frame.begin(view_);
    shown = 0, found = int(all_.size());
    if (!texture || all_.empty()) return;
    const size_t n = std::min(all_.size(), size_t(kMax));
    std::partial_sort(all_.begin(), all_.begin() + ptrdiff_t(n), all_.end(), [](const One& a, const One& b) { return a.weight > b.weight; });
    frame.batches.push_back({texture, 6, 0, 0, 0});
    int rays = 0;
    // Los que llevan más tiempo sin mirarse, antes
    std::vector<std::pair<int, size_t>> wait;
    for (size_t i = 0; i < n; ++i) if (const Seen& s = seen_[all_[i].key]; frame_ - s.asked >= kRayEvery) wait.push_back({s.asked, i});
    std::sort(wait.begin(), wait.end());
    for (const auto& [asked, i] : wait) {
        if (rays++ >= (asked < 0 ? 2 : 1)) break;  // los nuevos, antes
        const One& o = all_[i];
        Seen& s = seen_[o.key];
        float dir[3];
        for (int k = 0; k < 3; ++k) dir[k] = (o.at[k] - view_.eye[k]) / o.dist;
        const float hit = ray(view_.eye, dir, o.dist);
        s.clear = hit < 0 || hit > o.dist - o.radius - 14;  // su propia pantalla o su propio cartel no lo tapan
        s.asked = frame_;
    }
    for (size_t i = 0; i < n; ++i) {
        const One& o = all_[i];
        Seen& s = seen_[o.key];
        s.last = frame_;
        s.level = std::clamp(s.level + (s.clear ? 1 : -1) * std::max(view_.dt, 0.001f) / 0.18f, 0.0f, 1.0f);
    }
    share(n);
    for (size_t i = 0; i < n; ++i) {
        const One& o = all_[i];
        const Seen& s = seen_[o.key];
        if (s.level <= 0) continue;
        float at[3], to[3], right[3], up[3];
        for (int k = 0; k < 3; ++k) to[k] = (view_.eye[k] - o.at[k]) / o.dist;
        const float flat = std::max(std::hypot(to[0], to[1]), 1e-3f);
        right[0] = -to[1] / flat, right[1] = to[0] / flat, right[2] = 0;
        up[0] = to[1] * right[2] - to[2] * right[1], up[1] = to[2] * right[0] - to[0] * right[2], up[2] = to[0] * right[1] - to[1] * right[0];
        const float near = std::min(o.radius * 0.8f + 3, o.dist * 0.3f), size = o.radius * kSpread * (1 - near / o.dist);
        for (int k = 0; k < 3; ++k) at[k] = o.at[k] + to[k] * near - frame.origin[k];
        const float top = top3(o.color);
        for (int c = 0; c < 4; ++c) {
            const float x = c == 1 || c == 2 ? 1.0f : -1.0f, y = c >= 2 ? 1.0f : -1.0f;
            FxVertex v;
            for (int k = 0; k < 3; ++k) v.pos[k] = at[k] + (right[k] * x + up[k] * y) * size;
            v.uv[0] = (x + 1) / 2, v.uv[1] = (y + 1) / 2;
            for (int k = 0; k < 3; ++k) v.color[k] = uint8_t(std::lround(o.color[k] / top * 255));
            v.color[3] = uint8_t(std::lround(std::min(top * s.level, 1.0f) * o.share * 255));
            frame.vertices.push_back(v);
        }
        ++frame.batches.back().quads, ++shown;
    }
}

}  // namespace f3
