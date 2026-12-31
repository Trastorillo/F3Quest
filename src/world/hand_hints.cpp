#include "world/hand_hints.h"

#include <algorithm>
#include <cmath>

#include "world/game_options.h"

namespace f3 {

const HandHintInfo& handHint(HandHint h) {
    static const HandHintInfo k[int(HandHint::kCount)] = {
        {"Walk", "Tilt left fist", "Close fist and tilt it", "Close your left fist upright, thumb on top, and tilt it where you want to go. Tilt it further to go faster. Upright again stops.", 0},
        {"Turn", "Tilt right palm", "Palm down, tilt it", "Open your right hand with the palm down, level with the floor, and tilt it to the left or right. Level again stops.", 1},
        {"Use, Talk, Open", "Right pinch", "Pinch once", "Pinch once with your right hand, or tap your closed right fist with the thumb.", 1},
        {"Grab", "Close hand", "Close your hand on it", "Close your hand on small objects to pick them up, or on the weapons you carry on your body.", 1},
        {"Draw Weapon", "Right thumb up", "Index out, thumb up", "Right hand like a pistol: index finger straight and the other three closed. Raise your thumb.", 1},
        {"Fire", "Bend index", "Bend your index finger", "With your weapon out, bend your right index finger like on a trigger.", 1},
        {"Holster", "Right thumb down", "Index out, thumb down", "With your weapon out and your index finger straight, lower your thumb.", 1},
        {"Reload", "Left thumb tap", "Tap fist with your thumb", "Close your left fist and tap your index finger with the thumb.", 0},
        {"V.A.T.S.", "Bend left index", "Index out, then bend it", "Close your left hand with the index finger straight, then bend that finger.", 0},
        {"Punch", "Closed fists", "Close your fist and hit", "With no weapon out, close your fists and hit.", 1},
        {"Crouch", "Right palm down", "Palm down, lower hand", "Right hand open, palm down: lower it as far as you want to crouch. Close it to stay at that height.", 1},
        {"Stand Up", "Right palm up", "Palm down, raise hand", "Right hand open, palm down: raise it to stand up.", 1},
        {"Pip-Boy", "See left wrist", "Look at your wrist", "Look at your left wrist like a watch, or touch it with your right index finger. Lower your arm to close it.", 0},
        {"Pip-Boy Light", "Hold left wrist", "Hold a finger on it", "Hold your right index finger on the Pip-Boy.", 0},
        {"Pause", "Left palm pinch", "Palm to face and pinch", "Turn your left palm towards your face and pinch.", 0},
        {"Menus", "Right laser", "Point and pinch", "Point with your right hand and pinch to choose. Pinch and drag to scroll. Up close, just touch it.", 1},
        {"Back", "Left pinch", "Pinch to go back", "In a menu, pinch once with your left hand to go back.", 0},
        {"Fly", "Right hand flat", "Palm down, raise hand", "With Fly on, close your left fist and raise your open right hand, palm down, to take off. In the air, raise or lower it.", 1},
        {"Two Hands", "Hold the barrel", "Close hand on barrel", "Close your left hand on the barrel of a long weapon to aim better. You do not walk until you let go.", 0},
        {"Jump", "Left fist up", "Pull closed fist up", "Close your left fist, as if to walk, and pull it up quickly.", 0},
    };
    return k[std::clamp(int(h), 0, int(HandHint::kCount) - 1)];
}

// ------------------------------------------------------------------ cuándo sale cada una

void HandHints::did(HandHint h, float amount) {
    float& d = done_[int(h)];
    d += amount;
    if (d >= kTimes) known |= 1 << int(h);
    for (Side& s : side_)
        if (s.at == h) s.out = true;  // ya lo ha hecho: se quita
}

// Las que son de lo que está pasando no esperan turno
bool HandHints::urgent(HandHint h) const {
    return h == HandHint::kPick || h == HandHint::kBack || h == HandHint::kDraw || h == HandHint::kFire || h == HandHint::kPunch || h == HandHint::kReload ||
           h == HandHint::kVats;
}

HandHint HandHints::want(int hand, const HandHintsInput& in) const {
    const auto pick = [&](std::initializer_list<HandHint> list) {
        for (HandHint h : list)
            if (h != HandHint::kCount && !knows(h) && rest_[int(h)] <= 0) return h;
        return HandHint::kCount;
    };
    const HandHint no = HandHint::kCount;
    if (hand ? std::fabs(in.out.turn[0]) > 0.3f : std::hypot(in.out.move[0], in.out.move[1]) > 0.3f) return no;  // está en ello
    if (in.menu) return pick({hand ? HandHint::kPick : HandHint::kBack});
    const bool calm = calm_ > 6;
    if (hand) {
        if (in.combat) return pick({in.armed ? HandHint::kFire : in.weapon ? HandHint::kDraw : HandHint::kPunch});
        if (in.canFly && !knows(HandHint::kFly) && rest_[int(HandHint::kFly)] <= 0) return HandHint::kFly;
        if (in.crouched) return low_ > 3 ? pick({HandHint::kStand}) : no;
        return calm ? pick({HandHint::kTurn, HandHint::kCrouch, in.armed ? HandHint::kHolster : in.weapon ? HandHint::kDraw : no}) : no;
    }
    if (in.dry && in.armed && !knows(HandHint::kReload)) return pick({HandHint::kReload});
    if (in.combat) return pick({in.armed ? HandHint::kVats : no});
    if (in.support) return no;
    return calm || !knows(HandHint::kWalk) ? pick({HandHint::kWalk, in.canFly ? no : HandHint::kJump, in.longGun ? HandHint::kHold : no, HandHint::kPip, HandHint::kPause}) : no;
}

bool HandHints::update(const HandHintsInput& in) {
    const int before = known;
    const float dt = std::clamp(in.dt, 0.0f, 0.1f);
    for (float& r : rest_) r -= dt;
    calm_ = in.combat || in.menu || !in.on ? 0 : calm_ + dt;
    low_ = in.crouched ? low_ + dt : 0;
    const HandGesturesOutput& o = in.out;
    if (in.on) {
        if (!in.menu) {
            if (std::hypot(o.move[0], o.move[1]) > 0.3f) did(HandHint::kWalk, dt);  // dos segundos andando
            if (std::fabs(o.turn[0]) > 0.3f) did(HandHint::kTurn, dt);
            if (o.draw) did(HandHint::kDraw);
            if (o.stow) did(HandHint::kHolster);
            if (o.fire && !was_.fire && in.armed) did(HandHint::kFire, 0.5f);
            if (o.reload && !was_.reload && in.armed) did(HandHint::kReload);
            if (o.vats && !was_.vats) did(HandHint::kVats);
            if (o.squat >= 0 && in.crouched && !wasLow_) did(HandHint::kCrouch);
            if (o.jump && !was_.jump) did(HandHint::kJump);
            if (o.squat >= 0 && !in.crouched && wasLow_) did(HandHint::kStand);
            if (in.support) did(HandHint::kHold, dt);
            if (o.lift != 0) did(HandHint::kFly, dt);
            if (o.pause && !was_.pause) did(HandHint::kPause);
            if (o.grab[1] && !in.armed && in.combat) did(HandHint::kPunch, dt / 2);
        } else {
            if (o.press && !was_.press) did(HandHint::kPick, 0.5f);
            if (o.back && !was_.back) did(HandHint::kBack);
        }
        if (in.pip && !wasPip_) did(HandHint::kPip);
        was_ = o;
    }
    wasPip_ = in.pip, wasLow_ = in.crouched;
    for (int h = 0; h < 2; ++h) {
        Side& s = side_[h];
        const HandHint next = in.on && in.valid[h] ? want(h, in) : HandHint::kCount;
        s.wait -= dt;
        if (s.at != HandHint::kCount) {
            s.time += dt;
            // Otra que puede esperar no quita la que ya se está leyendo
            if (next != s.at && (next == HandHint::kCount || urgent(next) || (urgent(s.at) && (s.at != HandHint::kDraw || in.armed)) || knows(s.at) || (s.at == HandHint::kHold && !in.longGun))) s.out = true;
            if (s.time > kShown && !s.out) {
                s.out = true, rest_[int(s.at)] = kRest;
                if (++seen_[int(s.at)] >= kSeen) known |= 1 << int(s.at);
            }
            s.alpha = std::clamp(s.alpha + (s.out ? -1 : 1) * kFade * dt, 0.0f, 1.0f);
            if (s.out && s.alpha <= 0) s.wait = 1.5f, s.at = HandHint::kCount;
        } else if (next != HandHint::kCount && (s.wait <= 0 || (urgent(next) && s.wait <= 1))) {
            s.at = next, s.time = 0, s.out = false;
        }
    }
    // De una en una: con dos a la vez no se sabe a cuál mirar. En un menú sí, que no hay nada más
    if (!in.menu && side_[0].at != HandHint::kCount && side_[1].at != HandHint::kCount) {
        Side& late = side_[side_[0].time < side_[1].time ? 0 : 1];
        if (late.time <= dt) late.at = HandHint::kCount, late.alpha = 0, late.wait = 1;
        else late.out = true;
    }
    return known != before;
}

// ------------------------------------------------------------------ los dibujos

namespace {

// Trazos gordos con las puntas redondas, en un cuadro de 100 x 100. Cada uno recorta un hueco en los de antes, así se cuentan los dedos
struct Stroke { float x0, y0, x1, y1, r; };
using Drawing = std::vector<Stroke>;

// La punta de una flecha en (x, y), hacia (dx, dy)
void arrow(Drawing& d, float x, float y, float dx, float dy, float k = 9) {
    for (float s : {-1.0f, 1.0f}) d.push_back({x, y, x - dx * k - s * dy * k, y - dy * k + s * dx * k, 3.4f});
}

// El puño de frente, en medio
void fist(Drawing& d, float x, float y, float k) {
    const auto add = [&](float a, float b, float c, float e, float r) { d.push_back({x + a * k, y + b * k, x + c * k, y + e * k, r * k}); };
    add(-8, 40, 8, 40, 15);
    add(-14, 14, 14, 14, 17);
    for (int i = 0; i < 4; ++i) add(-24 + 16.0f * float(i), -22, -24 + 16.0f * float(i), 2, 7.4f);
    add(-26, 14, 8, 17, 7.6f);
}

enum class Finger { kStraight, kBent, kClosed };
// La mano de lado, por donde el pulgar, señalando a la derecha
void side(Drawing& d, Finger index, int thumb /* 1 arriba, 0 en medio, -1 apoyado */) {
    d.push_back({14, 88, 24, 72, 12});
    d.push_back({32, 52, 34, 68, 16});
    d.push_back({40, 80, 52, 80, 6.4f});
    d.push_back({40, 67, 58, 67, 6.4f});
    d.push_back({40, 54, 60, 54, 6.4f});
    if (index == Finger::kStraight) d.push_back({40, 40, 88, 40, 6.4f});
    else if (index == Finger::kBent) d.push_back({40, 40, 66, 40, 6.4f}), d.push_back({66, 40, 68, 54, 6.4f});
    else d.push_back({40, 40, 58, 40, 6.4f});
    if (thumb > 0) d.push_back({30, 42, 34, 12, 7});
    else if (thumb == 0) d.push_back({28, 42, 48, 20, 7});
    else d.push_back({30, 34, 58, 27, 7});
}

void pinch(Drawing& d) {
    d.push_back({22, 90, 28, 74, 12});
    d.push_back({34, 56, 36, 66, 17});
    d.push_back({42, 44, 56, 14, 6});
    d.push_back({46, 46, 68, 20, 6});
    d.push_back({48, 48, 78, 30, 6});
    d.push_back({40, 40, 56, 34, 6.4f}), d.push_back({56, 34, 76, 50, 6.4f});
    d.push_back({40, 64, 60, 66, 6.8f}), d.push_back({60, 66, 77, 54, 6.8f});
}

Drawing drawing(HandHint h) {
    Drawing d;
    switch (h) {
    case HandHint::kWalk: fist(d, 50, 50, 0.62f), arrow(d, 50, 8, 0, -1), arrow(d, 50, 94, 0, 1), arrow(d, 8, 50, -1, 0), arrow(d, 92, 50, 1, 0); break;
    case HandHint::kTurn:  // la mano plana, vista de frente, y hacia dónde se ladea
        d.push_back({40, 60, 50, 76, 5.6f}), d.push_back({36, 50, 64, 50, 10});
        arrow(d, 13, 30, 0, -1, 9), d.push_back({13, 32, 13, 68, 3.6f}), arrow(d, 87, 70, 0, 1, 9), d.push_back({87, 32, 87, 68, 3.6f});
        break;
    case HandHint::kHold: fist(d, 50, 56, 0.8f), d.push_back({4, 30, 96, 30, 5}), d.push_back({30, 34, 30, 44, 6}), d.push_back({44, 32, 44, 44, 6}), d.push_back({58, 32, 58, 44, 6}), d.push_back({70, 34, 70, 44, 6}); break;
    case HandHint::kJump: fist(d, 50, 66, 0.72f), arrow(d, 50, 4, 0, -1, 12), d.push_back({50, 8, 50, 30, 3.8f}); break;
    case HandHint::kGrab: fist(d, 50, 48, 1); break;
    case HandHint::kPunch: fist(d, 50, 56, 0.85f); for (int i = -1; i <= 1; ++i) d.push_back({50 + 24.0f * float(i), 18 + 4.0f * float(i * i), 50 + 30.0f * float(i), 6 + 5.0f * float(i * i), 3.4f}); break;
    case HandHint::kDraw: side(d, Finger::kStraight, 1), arrow(d, 60, 6, 0, -1); d.push_back({60, 8, 60, 24, 3.4f}); break;
    case HandHint::kHolster: side(d, Finger::kStraight, -1), arrow(d, 72, 24, 0, 1); d.push_back({72, 6, 72, 22, 3.4f}); break;
    case HandHint::kFire:
    case HandHint::kVats: side(d, Finger::kBent, h == HandHint::kFire ? 1 : -1), arrow(d, 80, 60, -0.7f, 0.7f, 8); d.push_back({86, 34, 87, 48, 3.4f}), d.push_back({87, 48, 80, 60, 3.4f}); break;
    case HandHint::kReload: side(d, Finger::kClosed, 0), arrow(d, 70, 32, 0, 1); d.push_back({70, 12, 70, 30, 3.4f}); break;
    case HandHint::kCrouch:
    case HandHint::kStand: {
        const bool down = h == HandHint::kCrouch;
        const float y = down ? 26.0f : 70.0f, s = down ? 1.0f : -1.0f;  // la palma, abajo en las dos
        d.push_back({6, y + 2, 24, y, 9}), d.push_back({28, y, 48, y, 10}), d.push_back({52, y - 2, 92, y, 6});
        d.push_back({38, y + 8, 58, y + 13, 5.4f});
        arrow(d, 50, down ? 92.0f : 8.0f, 0, s, 12), d.push_back({50, down ? 58.0f : 42.0f, 50, down ? 90.0f : 10.0f, 3.8f});
        break;
    }
    case HandHint::kFly:
        d.push_back({94, 50, 76, 50, 9}), d.push_back({72, 50, 52, 50, 10}), d.push_back({48, 50, 8, 50, 6}), d.push_back({62, 57, 42, 62, 5.4f});
        arrow(d, 50, 6, 0, -1, 11), d.push_back({50, 8, 50, 34, 3.6f}), arrow(d, 50, 96, 0, 1, 11), d.push_back({50, 74, 50, 94, 3.6f});
        break;
    case HandHint::kPip:
    case HandHint::kLight:
        d.push_back({8, 74, 62, 60, 13}), d.push_back({74, 54, 82, 52, 14}), d.push_back({80, 42, 92, 44, 5.4f});
        d.push_back({30, 60, 46, 56, 15});
        d.push_back({38, 58, 38, 57, 6}), d.push_back({38, 58, 38, 57, 2});
        arrow(d, 38, 34, 0, 1), d.push_back({38, 8, 38, 32, 3.6f});
        break;
    default: pinch(d); break;
    }
    return d;
}

float away(const Stroke& s, float x, float y) {
    const float dx = s.x1 - s.x0, dy = s.y1 - s.y0, l = dx * dx + dy * dy;
    const float t = l > 0 ? std::clamp(((x - s.x0) * dx + (y - s.y0) * dy) / l, 0.0f, 1.0f) : 0;
    return std::hypot(x - s.x0 - dx * t, y - s.y0 - dy * t) - s.r;
}

}  // namespace

std::vector<float> handIcon(HandHint h, int size) {
    const Drawing d = drawing(h);
    const bool flip = handHint(h).hand == 1;
    std::vector<float> out(size_t(size) * size_t(size), 0.0f);
    constexpr int kSub = 3;
    constexpr float kGap = 2.6f;
    for (int y = 0; y < size; ++y)
        for (int x = 0; x < size; ++x) {
            int n = 0;
            for (int j = 0; j < kSub * kSub; ++j) {
                float u = (float(x) + (float(j % kSub) + 0.5f) / kSub) * 100 / float(size), v = (float(y) + (float(j / kSub) + 0.5f) / kSub) * 100 / float(size);
                if (flip) u = 100 - u;
                bool on = false;
                for (const Stroke& s : d) {
                    const float a = away(s, u, v);
                    if (a < 0) on = true;
                    else if (a < kGap) on = false;
                }
                n += on;
            }
            out[size_t(y) * size_t(size) + size_t(x)] = float(n) / (kSub * kSub);
        }
    return out;
}

HandHintLabel::HandHintLabel(const GameData& data) : doc_(data, kW, kH, GameOptions::color(0), false) { doc_.setTransparent(true); }

void HandHintLabel::render(HandHint h, const float rgb[3], std::vector<uint8_t>& out) {
    out.assign(size_t(kW) * size_t(kH) * 4, 0);
    for (size_t i = 0; i < out.size(); i += 4)
        for (size_t k = 0; k < 3; ++k) out[i + k] = uint8_t(std::clamp(rgb[k], 0.0f, 255.0f));
    constexpr int kIcon = 84, kEdge = (kH - kIcon) / 2;
    const HandHintInfo& info = handHint(h);
    doc_.setColor(rgb);
    const float x = kIcon + kEdge + 10, line = doc_.lineHeight(kFont), top = (kH - 2 * line) / 2;
    doc_.drawText(out, kFont, x, top, utf8ToGameText(info.name));
    doc_.drawText(out, kFont, x, top + line, utf8ToGameText(info.hint));
    const std::vector<float> icon = handIcon(h, kIcon);
    for (int y = 0; y < kIcon; ++y)
        for (int px = 0; px < kIcon; ++px)
            out[(size_t(y + kEdge) * kW + size_t(px + kEdge)) * 4 + 3] = uint8_t(std::lround(icon[size_t(y) * kIcon + size_t(px)] * 255));
    // Un borde oscuro: delante del cielo, el verde solo no se lee
    std::vector<uint8_t> ink(size_t(kW) * size_t(kH));
    for (size_t i = 0; i < ink.size(); ++i) ink[i] = out[i * 4 + 3];
    for (int y = 0; y < kH; ++y)
        for (int px = 0; px < kW; ++px) {
            float near = 0;
            for (int j = -3; j <= 3; ++j)
                for (int i = -3; i <= 3; ++i)
                    if (const int a = px + i, b = y + j; a >= 0 && b >= 0 && a < kW && b < kH)
                        near = std::max(near, float(ink[size_t(b) * kW + size_t(a)]) / 255 * std::clamp(1.25f - std::hypot(float(i), float(j)) / 3.4f, 0.0f, 1.0f));
            uint8_t* p = &out[(size_t(y) * kW + size_t(px)) * 4];
            const float a = float(ink[size_t(y) * kW + size_t(px)]) / 255, all = a + (1 - a) * near * 0.7f;
            for (int k = 0; k < 3; ++k) p[k] = uint8_t(all > 0 ? float(p[k]) * a / all : 0);
            p[3] = uint8_t(std::lround(all * 255));
        }
}

bool HandHintPlace::place(const float elbow[3], const float wrist[3], const float eye[3], float lift, float dt, float out[16]) {
    float f[3], to[3], l = 0;
    for (int i = 0; i < 3; ++i) f[i] = wrist[i] - elbow[i], l += f[i] * f[i];
    l = std::sqrt(l);
    float at[3];
    for (int i = 0; i < 3; ++i) at[i] = wrist[i] + (l > 1e-4f ? f[i] / l * 0.08f : 0);
    at[1] += lift + (lift > 0 ? 0.06f * std::max(l > 1e-4f ? f[1] / l : 0.0f, 0.0f) : 0);
    float jump = 0;
    for (int i = 0; i < 3; ++i) jump += (at[i] - at_[i]) * (at[i] - at_[i]);
    const float k = on_ && jump < 0.09f ? 1 - std::exp(-std::max(dt, 0.0f) * 14) : 1;
    for (int i = 0; i < 3; ++i) at_[i] += (at[i] - at_[i]) * k;
    on_ = true;
    l = 0;
    for (int i = 0; i < 3; ++i) to[i] = eye[i] - at_[i], l += to[i] * to[i];
    l = std::sqrt(l);
    const float flat = std::hypot(to[0], to[2]);
    if (l < 0.14f || flat < 0.03f) return false;
    const float z[3] = {to[0] / l, to[1] / l, to[2] / l}, x[3] = {to[2] / flat, 0, -to[0] / flat};
    const float y[3] = {z[1] * x[2] - z[2] * x[1], z[2] * x[0] - z[0] * x[2], z[0] * x[1] - z[1] * x[0]};
    const float w = HandHintLabel::kWide, h = w * float(HandHintLabel::kH) / float(HandHintLabel::kW);
    for (int i = 0; i < 3; ++i) out[i] = x[i] * w, out[4 + i] = y[i] * h, out[8 + i] = z[i], out[12 + i] = at_[i];
    out[3] = out[7] = out[11] = 0, out[15] = 1;
    return true;
}

}  // namespace f3
