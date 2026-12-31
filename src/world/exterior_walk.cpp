#include "world/exterior_walk.h"

#include <algorithm>
#include <cmath>

namespace f3 {

bool ExteriorWalk::ground(float x, float y, float zTop, float zBottom, float& z) const {
    bool found = false;
    float best = zBottom, h;
    for (const Near& n : near)
        if (n.shown && n.cw->groundHeight(x, y, zTop, best, h) && h >= best) best = h, found = true;
    if (terrain(x, y, h) && h <= zTop && h >= best) best = h, found = true;
    if (found) z = best;
    return found;
}

namespace {
constexpr float kLegs = CollisionWorld::kStepHeight + CollisionWorld::kRadius;
constexpr float kBody[3] = {kLegs, (CollisionWorld::kStepHeight + CollisionWorld::kHeight) * 0.5f, CollisionWorld::kHeight - CollisionWorld::kRadius};
}  // namespace

void ExteriorWalk::findInside(const float pos[3]) {
    in_.resize(near.size());
    inside_ = false;
    std::vector<int> found;
    for (size_t i = 0; i < near.size(); ++i) {
        in_[i].clear();
        for (float h : kBody) {
            const float p[3] = {pos[0], pos[1], pos[2] + h};
            near[i].cw->enclosing(p, found);
            for (int f : found)
                if (std::find(in_[i].begin(), in_[i].end(), f) == in_[i].end()) in_[i].push_back(f);
        }
        inside_ = inside_ || !in_[i].empty();
    }
}

bool ExteriorWalk::crosses(const float a[3], const float b[3], float* t, bool legs) const {
    float dir[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]};
    const float l = std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
    if (l < 1e-4f) return false;
    for (float& v : dir) v /= l;
    bool any = false;
    float best = l;
    for (float h : kBody) {
        const float o[3] = {a[0], a[1], a[2] + h};
        CollisionWorld::RayHit hit;
        for (const Near& n : near)
            if (n.cw->raycast(o, dir, best, hit, true) && !hit.behind)
                any = true, best = hit.t;
        if (legs || (any && !t)) break;
    }
    if (t) *t = best;
    return any;
}

void ExteriorWalk::slide(float pos[3], float dx, float dy) const {
    const float from[3] = {pos[0], pos[1], pos[2]};
    pos[0] += dx, pos[1] += dy;
    for (size_t i = 0; i < near.size(); ++i) near[i].cw->pushOut(pos, guard ? &in_[i] : nullptr);
    if (!guard || !crosses(from, pos)) return;
    // Entre varias rocas los empujones se suman y mandan al otro lado de una: el paso no se da. Solo lo que haga falta para
    // separarse de lo que toca
    pos[0] = from[0], pos[1] = from[1];
    for (size_t i = 0; i < near.size(); ++i) near[i].cw->pushOut(pos, &in_[i]);
    if (crosses(from, pos)) pos[0] = from[0], pos[1] = from[1];
    ++held[0];
}

// Encajado en un hueco entre rocas: no hay hacia dónde andar ni un metro
bool ExteriorWalk::wedged(const float pos[3]) const {
    for (int k = 0; k < 8; ++k) {
        const float a = float(k) * 0.78539816f;
        float p[3] = {pos[0], pos[1], pos[2]};
        for (int i = 0; i < 14; ++i) slide(p, std::sin(a) * 8, std::cos(a) * 8);
        if (std::hypot(p[0] - pos[0], p[1] - pos[1]) > 60) return false;
    }
    return true;
}

bool ExteriorWalk::move(float pos[3], float dx, float dy, float& velZ, float dt) {
    const bool wasOnGround = velZ == 0;
    const float start[2] = {pos[0], pos[1]};
    const float z0 = pos[2];
    if (guard) findInside(pos);
    // Paredes, en pasos cortos para no atravesar las finas
    const float len = std::sqrt(dx * dx + dy * dy);
    const int steps = std::max(1, int(std::ceil(len / (CollisionWorld::kRadius * 0.5f))));
    for (int st = 0; st < steps; ++st) slide(pos, dx / float(steps), dy / float(steps));
    pos[2] = z0;
    const bool rising = velZ > 0;  // saltando: no se pega al suelo hasta que empiece a caer
    // Lo que se sube andando: escombros y trozos de carretera (en el juego la cápsula se sube a ellos)
    const float climb = wasOnGround ? kStep : CollisionWorld::kStepHeight;
    float floor = -1e30f, h;
    bool has = ground(pos[0], pos[1], z0 + climb, z0 - 4096.0f, floor);
    // Una rendija más estrecha que el cuerpo no deja caer (CollisionWorld::bridge, lo mismo que en interiores): con suelo a
    // los dos lados, a menos de un radio, se pisa entre ellos
    // Si se acaba el terreno cargado no dar un paso al vacío, tampoco durante un salto.
    if (guard && !has && (dx != 0 || dy != 0) && ground(start[0], start[1], z0 + climb, z0 - 4096.0f, h)) {
        pos[0] = start[0], pos[1] = start[1];
        floor = h;
        has = true;
    }
    if (guard && wasOnGround && (!has || floor < z0 - CollisionWorld::kStepHeight))
        for (int k = 0; k < 4; ++k) {
            const float a = float(k) * 0.7853982f, x = std::cos(a) * CollisionWorld::kRadius, y = std::sin(a) * CollisionWorld::kRadius;
            float g, l;
            if (!ground(pos[0] + x, pos[1] + y, z0 + CollisionWorld::kStepHeight, z0 - CollisionWorld::kStepHeight, g) ||
                !ground(pos[0] - x, pos[1] - y, z0 + CollisionWorld::kStepHeight, z0 - CollisionWorld::kStepHeight, l) ||
                std::fabs(g - l) > CollisionWorld::kStepHeight)
                continue;
            floor = (g + l) * 0.5f, has = true;
            break;
        }
    // Donde no se ve suelo, el que el original pone sin pintarlo
    if (guard && !rising && (!has || floor < z0 - CollisionWorld::kStepHeight)) {
        const float down = wasOnGround ? CollisionWorld::kStepHeight : 2.0f - velZ * dt;
        for (const Near& n : near)
            if (n.shown && n.cw->hiddenFloor(pos[0], pos[1], z0 + 14, std::max(z0 - down, has ? floor : -1e30f), h)) floor = h, has = true;
    }
    bool onGround = false;
    // De pie: se sigue el suelo, también cuesta abajo (hasta 2 escalones) en vez de caer a saltos
    if (!rising && has && (floor >= z0 - 2.0f || (wasOnGround && z0 - floor < CollisionWorld::kStepHeight * 2))) {
        pos[2] = floor;
        velZ = 0;
        onGround = true;
    } else {
        velZ -= CollisionWorld::kGravity * dt;
        float nz = z0 + velZ * dt;
        float top;
        if (velZ > 0 && own && own->ceilingHeight(pos[0], pos[1], z0 + CollisionWorld::kHeight - 1.0f, nz + CollisionWorld::kHeight, top)) {
            nz = std::max(z0, top - CollisionWorld::kHeight);
            velZ = 0;
        }
        if (has && nz <= floor) {
            nz = floor;
            velZ = 0;
            onGround = true;
        }
        pos[2] = nz;
    }
    // Nunca por debajo del terreno
    if (terrain(pos[0], pos[1], h) && pos[2] < h) {
        pos[2] = h;
        velZ = 0;
        onGround = true;
    }
    if (guard) {
        const float a[3] = {pos[0], pos[1], z0};
        float t;
        if (pos[2] < z0 && crosses(a, pos, &t, true)) {
            // Cae sobre una cara empinada, que no es suelo: no la atraviesa. Los empujones lo hacen resbalar por ella y, si
            // no puede, se queda ahí de pie
            ++held[1];
            pos[2] = z0 - std::max(t - 0.5f, 0.0f);
            onGround = z0 - pos[2] < 1 && std::hypot(pos[0] - start[0], pos[1] - start[1]) < 1;
            velZ = onGround ? 0.0f : std::min(velZ, -1.0f);
        } else if (pos[2] > z0 && crosses(a, pos)) {
            // Subiendo un escalón o de un salto se metería en lo que tiene encima
            ++held[2];
            pos[0] = start[0], pos[1] = start[1], pos[2] = z0;
            onGround = wasOnGround, velZ = wasOnGround ? 0.0f : -1.0f;
        }
    }
    // Desatascar: si se intenta andar y no se avanza durante un rato (entre varias rocas), se sube al jugador encima de lo
    // que tenga debajo, como mucho kUnstuckClimb más arriba
    const float want = dx * dx + dy * dy, got = (pos[0] - start[0]) * (pos[0] - start[0]) + (pos[1] - start[1]) * (pos[1] - start[1]);
    if (want > 1.0f && got < want * 0.01f) stuck_ += dt;
    else stuck_ = 0;
    if (stuck_ > kUnstuckSeconds) {
        stuck_ = 0;
        float top;
        if (!guard) {
            if (own && (own->groundHeight(pos[0] + dx, pos[1] + dy, pos[2] + kUnstuckClimb, pos[2], top) ||
                        own->groundHeight(pos[0], pos[1], pos[2] + kUnstuckClimb, pos[2], top))) {
                pos[2] = top + 1;
                velZ = 0;
                onGround = true;
            }
        } else if (wasOnGround && (inside_ || wedged(pos))) {  // empujar de frente contra una pared no es estar atascado
            // Encima de lo más cercano hacia donde va o, si no, hacia cualquier lado
            const float dir = std::atan2(dx, dy);
            bool up = false;
            for (int k = 0; k < 8 && !up; ++k)
                for (float r = 0; r <= 56 && !up; r += 8) {
                    const float a = dir + float((k + 1) / 2) * (k % 2 ? 0.78539816f : -0.78539816f), x = pos[0] + std::sin(a) * r, y = pos[1] + std::cos(a) * r;
                    // Sin estar dentro de una roca, el rescate no debe trepar muros o cruzar escombros.
                    if (!ground(x, y, pos[2] + (inside_ ? kUnstuckClimb : kStep), pos[2] + 8, top)) continue;
                    const float goal[3] = {x, y, top + 1};
                    if (crosses(pos, goal)) continue;
                    pos[0] = x, pos[1] = y, pos[2] = top + 1;
                    velZ = 0, up = onGround = true, ++held[3];
                }
        }
    }
    return onGround;
}

}  // namespace f3
