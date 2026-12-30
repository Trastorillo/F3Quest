#include "world/menu_pointer.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace f3 {
namespace {
float dot(const float* a, const float* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
bool same(const MenuHit& a, const MenuHit& b) { return a.kind == b.kind && a.index == b.index; }
}  // namespace

void MenuHits::add(float x0, float y0, float x1, float y1, int kind, int index) {
    if (!(x1 > x0) || !(y1 > y0)) return;
    MenuHit h;
    h.x0 = x0, h.y0 = y0, h.x1 = x1, h.y1 = y1, h.kind = kind, h.index = index;
    all.push_back(h);
}

const MenuHit* MenuHits::at(float x, float y) const {
    const MenuHit* best = nullptr;
    float size = 1e9f;
    for (const MenuHit& h : all) {
        if (x < h.x0 || y < h.y0 || x > h.x1 || y > h.y1) continue;
        // Las marcas de un mapa se pisan: gana la que está más cerca. A lo demás, por tamaño
        const float s = h.kind == MenuHit::kDot ? std::hypot(x - (h.x0 + h.x1) / 2, y - (h.y0 + h.y1) / 2) * 1e-3f : (h.x1 - h.x0) * (h.y1 - h.y0);
        if (s < size) size = s, best = &h;
    }
    return best;
}

int KeptScroll::place(const std::string& list, int selected, int rows, int count, int asked, int usual) {
    if (list != of) of = list, first = usual;
    else first += asked - seen;
    seen = asked;
    if (selected >= 0) first = std::clamp(first, selected - rows + 1, selected);
    return first = std::clamp(first, 0, std::max(0, count - rows));
}

MenuPointer::Out MenuPointer::update(float dt, const Ray& ray, const Panel& p) {
    Out o;
    if (p.id != id_) {
        reset();
        id_ = p.id;
    }
    if (!p.id || !p.model || !p.hits || !ray.valid) {
        const void* id = id_;
        reset();
        id_ = id;
        was_ = ray.press;
        return o;
    }
    const float *m = p.model, *c = m + 12;
    float n[3] = {m[8], m[9], m[10]};
    const float nl = std::sqrt(dot(n, n));
    if (!(nl > 1e-9f)) return o;
    for (float& x : n) x /= nl;
    float from[3], dir[3], d[3];
    std::memcpy(from, ray.from, sizeof from), std::memcpy(dir, ray.dir, sizeof dir);
    // Al alcance de la mano: el dedo
    float high = 1;
    if (ray.finger) {
        for (int k = 0; k < 3; ++k) d[k] = ray.tip[k] - c[k];
        high = dot(d, n);
        const float away = std::sqrt(dot(d, d));
        o.close = p.near ? away < kNear : away < 0.75f * std::sqrt(dot(m, m)) * p.halfW && high < 0.06f;
        if (o.close) {
            std::memcpy(from, ray.tip, sizeof from);
            // Cuanto más cerca, más recto: al tocar, el punto es el de debajo de la yema
            const float k = std::clamp(high / 0.10f, 0.0f, 1.0f);
            for (int i = 0; i < 3; ++i) dir[i] = ray.point[i] * k - n[i] * (1 - k);
        }
    }
    for (int k = 0; k < 3; ++k) d[k] = c[k] - from[k];
    const float toward = dot(dir, n);
    float t = toward < -1e-4f ? dot(d, n) / toward : -1;
    if (o.close && high < kUntouch) t = std::max(t, 0.0f);
    float u = 0, v = 0;
    if (t >= 0) {
        for (int k = 0; k < 3; ++k) o.at[k] = from[k] + dir[k] * t - c[k];
        u = 0.5f + dot(o.at, m) / dot(m, m) / (2 * p.halfW), v = 0.5f - dot(o.at, m + 4) / dot(m + 4, m + 4) / (2 * p.halfH);
    }
    const float edge = down_ ? 0.3f : seen_ ? 0.03f : 0;  // arrastrando no se pierde por salirse un poco
    o.on = t >= 0 && u > -edge && u < 1 + edge && v > -edge && v < 1 + edge;
    // Tocar
    touching_ = o.close && o.on && high < (touching_ ? kUntouch : kTouch) && high > -0.05f;
    const bool press = ray.press || touching_;
    const bool edgeDown = press && !was_;
    was_ = press;
    if (!o.on) {
        seen_ = hasHover_ = hasSteady_ = down_ = dragging_ = hasPressed_ = false;
        return o;
    }
    // El temblor de la mano no; moverla, sí
    if (!seen_) u_ = u, v_ = v;
    const float jump = std::hypot(u - u_, (v - v_) * p.halfH / p.halfW), speed = jump / std::max(dt, 1e-3f);
    const float k = 1 - std::exp(-dt * (8 + std::min(speed, 4.0f) * 60));
    u_ += (u - u_) * k, v_ += (v - v_) * k;
    seen_ = true;
    u = std::clamp(u_, 0.0f, 1.0f), v = std::clamp(v_, 0.0f, 1.0f);
    o.u = u, o.v = v, o.away = t;
    for (int i = 0; i < 3; ++i) o.at[i] = c[i] + m[i] * (u - 0.5f) * 2 * p.halfW + m[4 + i] * (0.5f - v) * 2 * p.halfH, o.normal[i] = n[i];

    const MenuHit* h = p.hits->at(u, v);
    steadyAge_ += dt;
    if (h && hasHover_ && same(*h, hover_)) hoverTime_ += dt;
    else hoverTime_ = 0;
    hasHover_ = h != nullptr;
    if (h) hover_ = *h;
    if (h && hoverTime_ >= 0.06f) steady_ = *h, hasSteady_ = true, steadyAge_ = 0;
    if (edgeDown && !p.busy) {
        // Juntar los dedos mueve un poco la mano: vale lo que se señalaba justo antes
        const bool back = hasSteady_ && steadyAge_ < 0.12f;
        down_ = true, dragging_ = false, stepped_ = 0;
        fromU_ = lastU_ = u, fromV_ = lastV_ = v;
        hasPressed_ = back || h;
        if (hasPressed_) pressed_ = back ? steady_ : *h;
        // Lo que se puede arrastrar espera a que se suelte; lo demás, al momento
        const bool drags = hasPressed_ && (((pressed_.kind == MenuHit::kRow || pressed_.kind == MenuHit::kText) && p.hits->step > 0) || pressed_.kind == MenuHit::kText || pressed_.kind == MenuHit::kDot);
        late_ = drags, again_ = 0.45f;
        if (hasPressed_ && !drags && pressed_.kind != MenuHit::kSlide) o.click = true, o.hit = pressed_;
    }
    if (down_ && press) {
        const float du = u - fromU_, dv = v - fromV_;
        const bool arrow = hasPressed_ && (pressed_.kind == MenuHit::kLess || pressed_.kind == MenuHit::kMore);
        if (arrow && h && same(*h, pressed_) && (again_ -= dt) <= 0) o.click = true, o.hit = pressed_, again_ = 0.1f;  // mantenida, sigue
        if (hasPressed_ && pressed_.kind == MenuHit::kSlide) o.slide = std::clamp((u - pressed_.x0) / (pressed_.x1 - pressed_.x0), 0.0f, 1.0f);
        const bool map = p.hits->map[0] > 0 && (!hasPressed_ || pressed_.kind == MenuHit::kDot);
        const bool list = p.hits->step > 0 && hasPressed_ && (pressed_.kind == MenuHit::kRow || pressed_.kind == MenuHit::kText);
        if (!dragging_ && (map || list) && std::hypot(du, dv * p.halfH / p.halfW) > kDrag) dragging_ = true, lastU_ = u, lastV_ = v;
        if (dragging_ && map) {
            o.pan[0] = (u - lastU_) / p.hits->map[0], o.pan[1] = (v - lastV_) / p.hits->map[1];
        } else if (dragging_) {
            const int now = int(std::lround(-dv / p.hits->step));
            o.scroll = now - stepped_, stepped_ = now;
            o.text = pressed_.kind == MenuHit::kText;
        }
        lastU_ = u, lastV_ = v;
    } else if (down_) {
        if (late_ && !dragging_ && hasPressed_) o.click = true, o.hit = pressed_;
        down_ = dragging_ = hasPressed_ = false;
    }
    o.down = down_;
    if (!o.click && h && !dragging_) o.hover = true, o.hit = *h;
    if (h && !down_ && !o.click && !p.busy && h->kind != MenuHit::kButton && hoverTime_ >= 0.05f && (h->kind == MenuHit::kRow || h->kind == MenuHit::kLess || h->kind == MenuHit::kMore)) o.settled = h->index;
    return o;
}

}  // namespace f3
