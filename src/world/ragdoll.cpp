#include "world/ragdoll.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstring>

namespace f3 {

namespace {
constexpr float kSubstep = 1.0f / 360.0f;
constexpr float kMaxSpeed = 1500.0f;     // unidades/s: nada cruza una pared en un paso
constexpr float kSkin = 1.5f;            // holgura con la que se buscan los contactos
constexpr float kDepenetrate = 150.0f;   // a lo que sale de donde se haya metido (unidades/s)
constexpr float kFriction = 0.8f;
constexpr float kStillMove = 1.0f, kStillTurn = 0.05f, kStillTime = 0.3f;  // en ese rato, menos que esto: parado
constexpr float kSunken = 100.0f;       // hundido en el terreno hasta esto, vuelve arriba; más, es que está en algo bajo tierra
constexpr int kNudges = 8;               // empujones a uno que no cae
constexpr float kTired = 5.0f, kGiveUp = 12.0f;  // segundos: a partir de aquí se congela aunque tiemble / pase lo que pase

std::string lowered(std::string s) {
    for (char& c : s) c = char(std::tolower(uint8_t(c)));
    return s;
}

// Cuerpos que no se mueven por su cuenta en una persona: van con el anterior
bool followsParent(const std::string& name) {
    for (const char* w : {"hand", "foot", "toe", "finger", "neck", "spine1", "spine2", "spine3", "thumb"})
        if (name.find(w) != std::string::npos) return true;
    return false;
}

NifXform fromMatrix(const float m[16], float& scale) {
    NifXform x;
    scale = std::sqrt(m[0] * m[0] + m[1] * m[1] + m[2] * m[2]);
    if (!(scale > 1e-6f)) scale = 1;
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) x.r[r * 3 + c] = m[c * 4 + r] / scale;
        x.t[r] = m[12 + r];
    }
    x.s = scale;
    return x;
}

void quatOf(const float r[9], float q[4]) {  // x, y, z, w
    const float tr = r[0] + r[4] + r[8];
    if (tr > 0) {
        const float s = std::sqrt(tr + 1) * 2;
        q[3] = s / 4, q[0] = (r[7] - r[5]) / s, q[1] = (r[2] - r[6]) / s, q[2] = (r[3] - r[1]) / s;
    } else if (r[0] > r[4] && r[0] > r[8]) {
        const float s = std::sqrt(1 + r[0] - r[4] - r[8]) * 2;
        q[3] = (r[7] - r[5]) / s, q[0] = s / 4, q[1] = (r[1] + r[3]) / s, q[2] = (r[2] + r[6]) / s;
    } else if (r[4] > r[8]) {
        const float s = std::sqrt(1 + r[4] - r[0] - r[8]) * 2;
        q[3] = (r[2] - r[6]) / s, q[0] = (r[1] + r[3]) / s, q[1] = s / 4, q[2] = (r[5] + r[7]) / s;
    } else {
        const float s = std::sqrt(1 + r[8] - r[0] - r[4]) * 2;
        q[3] = (r[3] - r[1]) / s, q[0] = (r[2] + r[6]) / s, q[1] = (r[5] + r[7]) / s, q[2] = s / 4;
    }
}
}  // namespace

float Ragdoll::len(V a) { return std::sqrt(dot(a, a)); }
Ragdoll::V Ragdoll::norm(V a) {
    const float l = len(a);
    return l > 1e-8f ? mul(a, 1 / l) : V{0, 0, 1};
}
Ragdoll::V Ragdoll::rot(const Q& q, V v) {
    const V u{q.x, q.y, q.z};
    const V t = mul(cross(u, v), 2);
    return add(add(v, mul(t, q.w)), cross(u, t));
}
Ragdoll::V Ragdoll::unrot(const Q& q, V v) { return rot({-q.x, -q.y, -q.z, q.w}, v); }
Ragdoll::Q Ragdoll::qmul(const Q& a, const Q& b) {
    return {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
            a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}
void Ragdoll::turn(Q& q, V r) {
    // Un giro de más de medio radián de golpe no es una corrección: se recorta
    const float l = len(r);
    if (l > 0.5f) r = mul(r, 0.5f / l);
    const Q d = qmul({r.x, r.y, r.z, 0}, q);
    q = {q.x + d.x * 0.5f, q.y + d.y * 0.5f, q.z + d.z * 0.5f, q.w + d.w * 0.5f};
    const float n = 1 / std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    q = {q.x * n, q.y * n, q.z * n, q.w * n};
}

// Punto del triángulo más cercano a p (por regiones de Voronoi)
Ragdoll::V Ragdoll::closest(V p, const Tri& t) {
    const V ab = sub(t.b, t.a), ac = sub(t.c, t.a), ap = sub(p, t.a);
    const float d1 = dot(ab, ap), d2 = dot(ac, ap);
    if (d1 <= 0 && d2 <= 0) return t.a;
    const V bp = sub(p, t.b);
    const float d3 = dot(ab, bp), d4 = dot(ac, bp);
    if (d3 >= 0 && d4 <= d3) return t.b;
    const float vc = d1 * d4 - d3 * d2;
    if (vc <= 0 && d1 >= 0 && d3 <= 0) return add(t.a, mul(ab, d1 / (d1 - d3)));
    const V cp = sub(p, t.c);
    const float d5 = dot(ab, cp), d6 = dot(ac, cp);
    if (d6 >= 0 && d5 <= d6) return t.c;
    const float vb = d5 * d2 - d1 * d6;
    if (vb <= 0 && d2 >= 0 && d6 <= 0) return add(t.a, mul(ac, d2 / (d2 - d6)));
    const float va = d3 * d6 - d5 * d4;
    if (va <= 0 && d4 - d3 >= 0 && d5 - d6 >= 0)
        return add(t.b, mul(sub(t.c, t.b), (d4 - d3) / ((d4 - d3) + (d5 - d6))));
    const float den = va + vb + vc;
    if (std::fabs(den) < 1e-12f) return t.a;
    return add(t.a, add(mul(ab, vb / den), mul(ac, vc / den)));
}

std::shared_ptr<Ragdoll> Ragdoll::create(const NifModel& skel, const std::vector<NifXform>& world, const float m[16]) {
    if (!skel.ragdoll || world.size() != skel.nodes.size() || world.empty()) return nullptr;
    const NifRagdoll& src = *skel.ragdoll;
    const size_t n = src.bodies.size();

    // Árbol: la articulación que une cada cuerpo con su padre
    std::vector<int> jointOf(n, -1);
    for (size_t j = 0; j < src.joints.size(); ++j)
        if (jointOf[size_t(src.joints[j].child)] < 0) jointOf[size_t(src.joints[j].child)] = int(j);
    // Los que se quedan sin articulación (las del Protectron que no se leen: la que se rompe y las que resbalan) van fijos al del
    // hueso de encima; sueltos, cada uno caía por su lado y estiraba el cuerpo entero
    std::vector<int> stuck(n, -1);
    auto parentOf = [&](int b) { return stuck[size_t(b)] >= 0 ? stuck[size_t(b)] : jointOf[size_t(b)] < 0 ? -1 : src.joints[size_t(jointOf[size_t(b)])].parent; };
    std::vector<int> bodyAt(skel.nodes.size(), -1);
    for (size_t b = 0; b < n; ++b) bodyAt[size_t(src.bodies[b].node)] = int(b);
    auto under = [&](int b, int top) {  // ¿cuelga b de top?
        for (size_t guard = 0; b >= 0 && guard <= n; ++guard, b = parentOf(b)) if (b == top) return true;
        return false;
    };
    for (size_t b = 0; b < n; ++b) {
        if (jointOf[b] >= 0) continue;
        int up = skel.nodes[size_t(src.bodies[b].node)].parent;
        while (up >= 0 && (bodyAt[size_t(up)] < 0 || under(bodyAt[size_t(up)], int(b)))) up = skel.nodes[size_t(up)].parent;
        if (up >= 0) stuck[b] = bodyAt[size_t(up)];
    }

    // Qué cuerpos se pegan a su padre: los pequeños por nombre y, si aún sobran, los más ligeros
    std::vector<bool> merged(n, false);
    size_t left = n;
    for (size_t b = 0; b < n; ++b)
        if (stuck[b] >= 0 || (parentOf(int(b)) >= 0 && followsParent(lowered(skel.nodes[size_t(src.bodies[b].node)].name)))) merged[b] = true, --left;
    while (left > size_t(kMaxBodies)) {
        int light = -1;
        for (size_t b = 0; b < n; ++b)
            if (!merged[b] && parentOf(int(b)) >= 0 && (light < 0 || src.bodies[b].mass < src.bodies[size_t(light)].mass)) light = int(b);
        if (light < 0) break;
        merged[size_t(light)] = true;
        --left;
    }
    std::vector<int> group(n, -1);  // cuerpo original -> cuerpo de la simulación
    auto rd = std::make_shared<Ragdoll>();
    std::vector<int> lead;          // el original que da sus ejes a cada uno
    auto top = [&](int b) {
        for (size_t guard = 0; guard <= n && merged[size_t(b)]; ++guard) b = parentOf(b);
        return b;
    };
    for (size_t b = 0; b < n; ++b)
        if (!merged[b]) group[b] = int(lead.size()), lead.push_back(int(b));
    for (size_t b = 0; b < n; ++b)
        if (merged[b]) group[b] = group[size_t(top(int(b)))];
    if (lead.size() < 2) return nullptr;

    float scale = 1;
    const NifXform place = fromMatrix(m, scale);
    rd->scale_ = scale;
    for (int i = 0; i < 3; ++i) rd->origin_[i] = m[12 + i];
    std::vector<NifXform> w(world.size());  // huesos en el mundo, respecto a origin_
    for (size_t i = 0; i < world.size(); ++i) {
        w[i] = place * world[i];
        for (int k = 0; k < 3; ++k) w[i].t[k] -= rd->origin_[k];
    }
    auto at = [](const NifXform& x, const float* p) {
        float o[3];
        x.apply(p, o);
        return V{o[0], o[1], o[2]};
    };
    auto dir = [](const NifXform& x, const float* p) {
        V o{x.r[0] * p[0] + x.r[1] * p[1] + x.r[2] * p[2], x.r[3] * p[0] + x.r[4] * p[1] + x.r[5] * p[2],
            x.r[6] * p[0] + x.r[7] * p[1] + x.r[8] * p[2]};
        return norm(o);
    };

    rd->totalMass_ = 0;
    for (size_t g = 0; g < lead.size(); ++g) {
        // Cápsulas en el mundo, centro de masas e inercia (como un cilindro de su largo y su grosor)
        Body b;
        float mass = 0, thick = 0;
        V com;
        std::vector<NifCapsule> caps;
        for (size_t k = 0; k < n; ++k) {
            if (group[k] != int(g)) continue;
            const NifRigidBody& sb = src.bodies[k];
            const NifXform& x = w[size_t(sb.node)];
            V mid;
            for (const NifCapsule& c : sb.shapes) {
                NifCapsule o;
                const V a = at(x, c.a), e = at(x, c.b);
                o.a[0] = a.x, o.a[1] = a.y, o.a[2] = a.z;
                o.b[0] = e.x, o.b[1] = e.y, o.b[2] = e.z;
                o.r = std::max(0.8f, c.r * x.s);
                mid = add(mid, mul(add(a, e), 0.5f));
                thick = std::max(thick, o.r);
                caps.push_back(o);
            }
            com = add(com, mul(mid, sb.mass / float(sb.shapes.size())));
            mass += sb.mass;
        }
        com = mul(com, 1 / mass);
        // Eje largo: hacia la punta más alejada del centro
        V far;
        float reach = 0;
        for (const NifCapsule& c : caps)
            for (const float* p : {c.a, c.b}) {
                const V d = sub({p[0], p[1], p[2]}, com);
                if (len(d) > reach) reach = len(d), far = d;
            }
        reach += thick;
        const float perp = mass * (reach * reach / 3 + thick * thick / 4);
        const float along = std::max(mass * thick * thick * 0.5f, perp * 0.35f);  // muy fina gira como loca: se le pone un mínimo
        const NifXform& lx = w[size_t(src.bodies[size_t(lead[g])].node)];
        float q[4];
        quatOf(lx.r, q);
        b.q = {q[0], q[1], q[2], q[3]};
        b.x = com;
        b.im = 1 / mass;
        b.iPerp = 1 / perp;
        b.iAxis = 1 / along;
        b.axis = unrot(b.q, reach > thick + 0.1f ? norm(far) : V{1, 0, 0});
        for (NifCapsule& c : caps) {
            const V a = unrot(b.q, sub({c.a[0], c.a[1], c.a[2]}, com)), e = unrot(b.q, sub({c.b[0], c.b[1], c.b[2]}, com));
            c.a[0] = a.x, c.a[1] = a.y, c.a[2] = a.z;
            c.b[0] = e.x, c.b[1] = e.y, c.b[2] = e.z;
            // Puntos de choque: las dos puntas, y el medio si es larga
            const float l = len(sub(e, a));
            rd->spheres_.push_back({int(g), a, c.r, {}});
            if (l > c.r * 0.7f) rd->spheres_.push_back({int(g), e, c.r, {}});
            if (l > c.r * 5) rd->spheres_.push_back({int(g), mul(add(a, e), 0.5f), c.r, {}});
        }
        b.caps = std::move(caps);
        b.px = b.x, b.pq = b.q;
        rd->totalMass_ += mass;
        rd->bodies_.push_back(std::move(b));
    }

    for (const NifJoint& s : src.joints) {
        Joint j;
        j.c = group[size_t(s.child)], j.p = group[size_t(s.parent)];
        if (j.c == j.p) continue;
        const NifXform& xc = w[size_t(src.bodies[size_t(s.child)].node)];
        const NifXform& xp = w[size_t(src.bodies[size_t(s.parent)].node)];
        const Body &c = rd->bodies_[size_t(j.c)], &p = rd->bodies_[size_t(j.p)];
        // El punto de unión, donde está ahora el del hijo: así no da un tirón al empezar
        const V o = at(xc, s.pivot[0]);
        j.rc = unrot(c.q, sub(o, c.x));
        j.rp = unrot(p.q, sub(o, p.x));
        j.hinge = s.hinge;
        j.mc = unrot(c.q, dir(xc, s.main[0]));
        j.mp = unrot(p.q, dir(xp, s.main[1]));
        j.sc = unrot(c.q, dir(xc, s.side[0]));
        j.sp = unrot(p.q, dir(xp, s.side[1]));
        // Lo que doblaban las articulaciones que se han quitado por el camino (la columna) lo dobla esta
        float extra = 1;
        for (size_t k = 0; k < n; ++k)
            if (merged[k] && group[k] == j.c && lowered(skel.nodes[size_t(src.bodies[k].node)].name).find("spine") != std::string::npos)
                extra += 0.6f;
        j.lo = s.minAngle * extra, j.hi = s.maxAngle * extra;
        j.cone = std::min(s.cone * extra, 3.0f), j.planeLo = s.planeMin * extra, j.planeHi = s.planeMax * extra;
        j.cosCone = std::cos(j.cone);
        j.sinLo = std::sin(std::clamp(j.planeLo, -1.5707f, 1.5707f)), j.sinHi = std::sin(std::clamp(j.planeHi, -1.5707f, 1.5707f));
        rd->joints_.push_back(j);
    }

    // Cada hueso, con el cuerpo de su antepasado más cercano que tenga uno; los de arriba, con la cadera
    std::vector<int> own(skel.nodes.size(), -1);
    int root = 0;
    for (size_t b = 0; b < n; ++b) {
        own[size_t(src.bodies[b].node)] = group[b];
        if (parentOf(int(b)) < 0 && group[b] >= 0 && src.bodies[b].mass >= src.bodies[size_t(lead[size_t(root)])].mass) root = group[b];
    }
    if (root != 0) {  // la cadera, la primera (rootPos)
        std::swap(rd->bodies_[0], rd->bodies_[size_t(root)]);
        auto sw = [&](int& i) { i = i == 0 ? root : i == root ? 0 : i; };
        for (Joint& j : rd->joints_) sw(j.c), sw(j.p);
        for (Sphere& s : rd->spheres_) sw(s.body);
        for (int& o : own)
            if (o >= 0) sw(o);
    }
    rd->nodeBody_.assign(skel.nodes.size(), 0);
    rd->nodeRel_.resize(skel.nodes.size());
    for (size_t i = 0; i < skel.nodes.size(); ++i) {
        const int pa = skel.nodes[i].parent;
        rd->nodeBody_[i] = own[i] >= 0 ? own[i] : pa >= 0 ? rd->nodeBody_[size_t(pa)] : 0;
        const Body& b = rd->bodies_[size_t(rd->nodeBody_[i])];
        NifXform bx;
        const V c0 = rot(b.q, {1, 0, 0}), c1 = rot(b.q, {0, 1, 0}), c2 = rot(b.q, {0, 0, 1});
        const float r[9] = {c0.x, c1.x, c2.x, c0.y, c1.y, c2.y, c0.z, c1.z, c2.z};
        std::memcpy(bx.r, r, sizeof(r));
        bx.t[0] = b.x.x, bx.t[1] = b.x.y, bx.t[2] = b.x.z;
        rd->nodeRel_[i] = bx.inverse() * w[i];
    }
    // El tronco, para saber de qué lado cae
    rd->chest_ = 0;
    for (size_t i = 0; i < skel.nodes.size(); ++i)
        if (lowered(skel.nodes[i].name).find("spine") != std::string::npos) { rd->chest_ = rd->nodeBody_[i]; break; }
    const Q cq = rd->bodies_[size_t(rd->chest_)].q;
    rd->front_ = unrot(cq, norm({place.r[1], place.r[4], place.r[7]}));
    rd->up_ = unrot(cq, {0, 0, 1});
    rd->left_ = unrot(cq, norm({-place.r[0], -place.r[3], -place.r[6]}));
    // Al empezar, los puntos de choque "vienen" de la cadera: un brazo metido en la pared sale por su lado
    for (Sphere& s : rd->spheres_) s.prev = rd->bodies_[0].x;
    rd->tall_ = rd->bodies_[0].x.z + rd->origin_[2] - rd->lowest();
    return rd;
}

// ------------------------------------------------------------------ resolver

Ragdoll::V Ragdoll::invInertia(const Body& b, V t) const {
    const V u = rot(b.q, b.axis);
    return add(mul(t, b.iPerp), mul(u, dot(u, t) * (b.iAxis - b.iPerp)));
}

float Ragdoll::invMassAt(const Body& b, V r, V n) const {
    const V rn = cross(r, n);
    return b.im + dot(rn, invInertia(b, rn));
}

void Ragdoll::push(Body& b, V r, V p, float sign) {
    p = mul(p, sign);
    b.x = add(b.x, mul(p, b.im));
    turn(b.q, invInertia(b, cross(r, p)));
}

void Ragdoll::solvePoint(Joint& j) {
    Body &c = bodies_[size_t(j.c)], &p = bodies_[size_t(j.p)];
    const V rc = rot(c.q, j.rc), rp = rot(p.q, j.rp);
    const V d = sub(add(p.x, rp), add(c.x, rc));
    const float l = len(d);
    if (l < 1e-5f) return;
    const V n = mul(d, 1 / l);
    const V imp = mul(d, 1 / (invMassAt(c, rc, n) + invMassAt(p, rp, n)));
    push(c, rc, imp, 1);
    push(p, rp, imp, -1);
}

// Gira el hijo 'angle' radianes respecto al padre alrededor de axis (unitario), repartido según la inercia
void Ragdoll::turnPair(Body& c, Body& p, V axis, float angle, float k) {
    const float ic = dot(axis, invInertia(c, axis)), ip = dot(axis, invInertia(p, axis));
    const float l = angle * k / (ic + ip);
    turn(c.q, mul(invInertia(c, axis), l));
    turn(p.q, mul(invInertia(p, axis), -l));
}

namespace {
float beyond(float a, float lo, float hi) { return a < lo ? lo - a : a > hi ? hi - a : 0.0f; }
}  // namespace

void Ragdoll::solveLimits(Joint& j) {
    Body &c = bodies_[size_t(j.c)], &p = bodies_[size_t(j.p)];
    constexpr float kSoft = 0.35f;  // el tope cede un poco en cada subpaso: frena sin rebotar
    if (j.hinge) {
        // Los dos ejes, juntos
        const V ac = rot(c.q, j.mc), ap = rot(p.q, j.mp);
        const V x = cross(ac, ap);
        const float s = len(x);
        if (s > 1e-5f) turnPair(c, p, mul(x, 1 / s), std::atan2(s, dot(ac, ap)), 0.8f);
        const V ax = rot(p.q, j.mp), sc = rot(c.q, j.sc), sp = rot(p.q, j.sp);
        const float a = std::atan2(dot(cross(sp, sc), ax), dot(sp, sc));
        if (const float e = beyond(a, j.lo, j.hi)) turnPair(c, p, ax, e, kSoft);
        return;
    }
    // Cono: cuánto se aparta el hueso del eje del padre
    {
        const V tc = rot(c.q, j.mc), tp = rot(p.q, j.mp);
        if (const float d = dot(tc, tp); d < j.cosCone) {
            const V x = cross(tc, tp);
            const float s = len(x);
            if (s > 1e-5f) turnPair(c, p, mul(x, 1 / s), std::atan2(s, d) - j.cone, kSoft);
        }
    }
    // Plano: lo recorta hacia un lado y hacia el otro
    {
        const V tc = rot(c.q, j.mc), np = rot(p.q, j.sp);
        if (const float d = dot(tc, np); d < j.sinLo || d > j.sinHi) {
            const V x = cross(tc, np);
            const float s = len(x), e = beyond(std::asin(std::clamp(d, -1.0f, 1.0f)), j.planeLo, j.planeHi);
            if (e != 0 && s > 1e-4f) turnPair(c, p, mul(x, 1 / s), e, kSoft);
        }
    }
    // Torsión alrededor del hueso
    {
        const V tc = rot(c.q, j.mc), tp = rot(p.q, j.mp);
        const V sum = add(tc, tp);
        if (len(sum) > 0.3f) {
            const V ax = norm(sum);
            V a = rot(p.q, j.sp), b = rot(c.q, j.sc);
            a = sub(a, mul(ax, dot(a, ax)));
            b = sub(b, mul(ax, dot(b, ax)));
            if (len(a) > 0.05f && len(b) > 0.05f)
                if (const float e = beyond(std::atan2(dot(cross(a, b), ax), dot(a, b)), j.lo, j.hi)) turnPair(c, p, ax, e, kSoft);
        }
    }
}

void Ragdoll::bounds(V& lo, V& hi, float margin) const {
    lo = {1e30f, 1e30f, 1e30f}, hi = {-1e30f, -1e30f, -1e30f};
    auto grow = [&](V p, float r) {
        lo = {std::min(lo.x, p.x - r), std::min(lo.y, p.y - r), std::min(lo.z, p.z - r)};
        hi = {std::max(hi.x, p.x + r), std::max(hi.y, p.y + r), std::max(hi.z, p.z + r)};
    };
    for (const Sphere& s : spheres_) {
        const Body& b = bodies_[size_t(s.body)];
        grow(add(b.x, rot(b.q, s.at)), s.r + margin);
        grow(s.prev, 1);
    }
}

// Los planos contra los que puede chocar cada punto en este paso (se buscan una vez; los subpasos solo los usan)
void Ragdoll::collect(float dt, const GatherFn& gather) {
    contacts_.clear();
    float fast = 0;
    for (const Body& b : bodies_) fast = std::max(fast, len(b.v) + len(b.w) * 15);
    fast = std::min(fast, kMaxSpeed) + kGravity * dt;
    V lo, hi;
    bounds(lo, hi, fast * dt + kSkin);
    const float wlo[3] = {lo.x + origin_[0], lo.y + origin_[1], lo.z + origin_[2]};
    const float whi[3] = {hi.x + origin_[0], hi.y + origin_[1], hi.z + origin_[2]};
    static thread_local std::vector<CollisionTri> found;
    found.clear();
    gather(wlo, whi, found);
    tris_.clear();
    for (const CollisionTri& t : found) {
        auto v = [&](const float* p) { return V{p[0] - origin_[0], p[1] - origin_[1], p[2] - origin_[2]}; };
        Tri o{v(t.a), v(t.b), v(t.c), {}, {}};
        o.lo = {std::min({o.a.x, o.b.x, o.c.x}), std::min({o.a.y, o.b.y, o.c.y}), std::min({o.a.z, o.b.z, o.c.z})};
        o.hi = {std::max({o.a.x, o.b.x, o.c.x}), std::max({o.a.y, o.b.y, o.c.y}), std::max({o.a.z, o.b.z, o.c.z})};
        if ((o.land = t.land)) o.n = norm(cross(sub(o.b, o.a), sub(o.c, o.a)));
        tris_.push_back(o);
    }
    cost_.tris = std::max(cost_.tris, tris_.size());
    keepOut();
    struct Near { float d; V n, q; };
    std::vector<Near> near;
    for (size_t i = 0; i < spheres_.size(); ++i) {
        const Sphere& s = spheres_[i];
        const Body& b = bodies_[size_t(s.body)];
        const V r = rot(b.q, s.at), c = add(b.x, r);
        const float reach = s.r + kSkin + (std::min(kMaxSpeed, len(add(b.v, cross(b.w, r)))) + kGravity * dt) * dt;
        near.clear();
        for (const Tri& t : tris_) {
            if (t.land) {  // siempre hacia arriba, aunque el centro ya esté por debajo
                if (float up; overLand(c, t, up) && up < reach) near.push_back({up, t.n, sub(c, mul(t.n, up))});
                continue;
            }
            if (b.ghost > 0) continue;
            if (t.hi.x < c.x - reach || t.lo.x > c.x + reach || t.hi.y < c.y - reach || t.lo.y > c.y + reach ||
                t.hi.z < c.z - reach || t.lo.z > c.z + reach)
                continue;
            const V q = closest(c, t), d = sub(c, q);
            const float l = len(d);
            if (l < reach && l > 1e-4f) near.push_back({l, mul(d, 1 / l), q});
        }
        std::sort(near.begin(), near.end(), [](const Near& a, const Near& b2) { return a.d < b2.d; });
        // Lo que queda detrás de un plano ya elegido (la arista del triángulo vecino en un suelo liso) no cuenta
        const size_t first = contacts_.size();
        for (const Near& k : near) {
            bool hidden = false;
            for (size_t e = first; e < contacts_.size() && !hidden; ++e)
                hidden = dot(sub(k.q, contacts_[e].q), contacts_[e].n) < 0.3f;
            if (!hidden) contacts_.push_back({int(i), k.n, k.q, false});
            if (contacts_.size() - first >= 4) break;
        }
    }
}

// Lo que hay de p al plano de un triángulo del terreno, si lo tiene justo encima o debajo
bool Ragdoll::overLand(V p, const Tri& t, float& height) {
    auto side = [&](V a, V b) { return (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x); };
    if (side(t.a, t.b) < 0 || side(t.b, t.c) < 0 || side(t.c, t.a) < 0) return false;
    height = dot(sub(p, t.a), t.n);
    return height > -kSunken;
}

// Si un punto ha cruzado un triángulo desde el paso anterior, su cuerpo vuelve al lado bueno
void Ragdoll::keepOut() {
    bool moved = false;
    for (Sphere& s : spheres_) {
        Body& b = bodies_[size_t(s.body)];
        const V c = add(b.x, rot(b.q, s.at));
        if (b.ghost > 0) {
            s.prev = c;
            continue;
        }
        const V d = sub(c, s.prev);
        float best = 1;
        V n;
        for (const Tri& t : tris_) {
            if (t.land || t.hi.x < std::min(c.x, s.prev.x) || t.lo.x > std::max(c.x, s.prev.x) || t.hi.y < std::min(c.y, s.prev.y) ||
                t.lo.y > std::max(c.y, s.prev.y) || t.hi.z < std::min(c.z, s.prev.z) || t.lo.z > std::max(c.z, s.prev.z))
                continue;
            const V e1 = sub(t.b, t.a), e2 = sub(t.c, t.a), p = cross(d, e2);
            const float det = dot(e1, p);
            if (std::fabs(det) < 1e-9f) continue;
            const V o = sub(s.prev, t.a);
            const float u = dot(o, p) / det;
            const V q = cross(o, e1);
            const float v = dot(d, q) / det, k = dot(e2, q) / det;
            if (u < 0 || v < 0 || u + v > 1 || k < 0 || k >= best) continue;
            best = k;
            n = norm(cross(e1, e2));
        }
        if (best < 1) {
            if (dot(n, d) > 0) n = mul(n, -1);
            const V good = add(add(s.prev, mul(d, best)), mul(n, 0.5f));
            const V fix = sub(good, c);
            b.x = add(b.x, fix);
            b.px = add(b.px, fix);
            const float vn = dot(b.v, n);
            if (vn < 0) b.v = sub(b.v, mul(n, vn));
            s.prev = good;
            moved = true;
        } else {
            s.prev = c;
        }
    }
    // Las articulaciones se vuelven a juntar aquí, antes de los subpasos: así recolocarlo no le da velocidad
    if (moved)
        for (int i = 0; i < 10; ++i)
            for (Joint& j : joints_) solvePoint(j);
}

// Lo que sale de una pared o del suelo no rebota: la corrección de posición no puede dejarle velocidad hacia fuera
void Ragdoll::calmContacts() {
    for (const Contact& k : contacts_) {
        if (!k.pressed) continue;
        const Sphere& s = spheres_[size_t(k.sphere)];
        Body& b = bodies_[size_t(s.body)];
        const V r = sub(rot(b.q, s.at), mul(k.n, s.r));
        const float vn = dot(add(b.v, cross(b.w, r)), k.n);
        if (vn <= 0) continue;
        const V p = mul(k.n, -vn / invMassAt(b, r, k.n));
        b.v = add(b.v, mul(p, b.im));
        b.w = add(b.w, invInertia(b, cross(r, p)));
    }
}

void Ragdoll::solveContacts(float h) {
    for (Contact& k : contacts_) {
        k.pressed = false;
        const Sphere& s = spheres_[size_t(k.sphere)];
        Body& b = bodies_[size_t(s.body)];
        V r = rot(b.q, s.at);
        const float d = dot(sub(add(b.x, r), k.q), k.n) - s.r;
        if (d >= 0) continue;
        touching_ = k.pressed = true;
        seated_ = seated_ || (s.body == 0 && k.n.z > 0.5f);
        r = sub(r, mul(k.n, s.r));  // el punto de la superficie que toca
        const float depth = std::min(-d, kDepenetrate * h + std::max(0.0f, -dot(sub(b.x, b.px), k.n)) + 0.02f);
        const float ln = depth / invMassAt(b, r, k.n);
        push(b, r, mul(k.n, ln), 1);
        // Rozamiento: deshace lo que ha resbalado en este subpaso, hasta donde da el apoyo
        const V now = add(b.x, r), was = add(b.px, rot(b.pq, unrot(b.q, r)));
        V slide = sub(now, was);
        slide = sub(slide, mul(k.n, dot(slide, k.n)));
        const float l = len(slide);
        if (l > 1e-6f) {
            const V t = mul(slide, 1 / l);
            const float lt = std::min(l / invMassAt(b, r, t), kFriction * grip_ * ln);
            push(b, r, mul(t, lt), -1);
        }
    }
}

void Ragdoll::step(float dt, const GatherFn& gather) {
    if (frozen_ || !(dt > 0)) return;
    const auto t0 = std::chrono::steady_clock::now();
    dt = std::min(dt, 1.0f / 20);
    age_ += dt;
    collect(dt, gather);
    const int n = std::max(3, int(std::ceil(dt / kSubstep - 0.01f)));
    const float h = dt / float(n);
    // Ya en el suelo y casi parado: se va frenando para que acabe de asentarse en vez de temblar
    const float calm = touching_ && age_ > 0.8f && !upright() && grabBody_ < 0 && maxSpeed() < 70 ? 5.0f + 8.0f * std::max(0.0f, age_ - 2.0f) : 0.0f;
    touching_ = seated_ = false;
    for (int i = 0; i < n; ++i) {
        for (Body& b : bodies_) {
            b.px = b.x, b.pq = b.q;
            b.v.z -= kGravity * h;
            b.v = mul(b.v, 1 - (0.25f + calm) * h);
            b.w = mul(b.w, 1 - (1.5f + calm) * h);
            const float sp = len(b.v), tw = len(b.w);
            if (sp > kMaxSpeed) b.v = mul(b.v, kMaxSpeed / sp);
            if (tw > 30) b.w = mul(b.w, 30 / tw);
            b.x = add(b.x, mul(b.v, h));
            turn(b.q, mul(b.w, h));
        }
        if (grabBody_ >= 0) {  // la mano tira, sin llegar a clavarlo: un cuerpo pesa
            Body& b = bodies_[size_t(grabBody_)];
            const V r = rot(b.q, grabAt_), d = sub(grabTo_, add(b.x, r));
            const float l = len(d);
            if (l > 1e-4f) {
                const V dirTo = mul(d, 1 / l);
                push(b, r, mul(dirTo, std::min(l * 0.3f, 500.0f * h) / invMassAt(b, r, dirTo)), 1);
            }
        }
        for (Joint& j : joints_) solveLimits(j);
        for (Joint& j : joints_) solvePoint(j);
        solveContacts(h);
        for (Body& b : bodies_) {
            b.v = mul(sub(b.x, b.px), 1 / h);
            Q d = qmul(b.q, {-b.pq.x, -b.pq.y, -b.pq.z, b.pq.w});
            const float s = d.w < 0 ? -2 / h : 2 / h;
            b.w = {d.x * s, d.y * s, d.z * s};
        }
        calmContacts();
        // Las articulaciones rozan: el cuerpo se queda quieto en vez de balancearse
        for (Joint& j : joints_) {
            Body &c = bodies_[size_t(j.c)], &p = bodies_[size_t(j.p)];
            const V rel = mul(sub(p.w, c.w), std::min(1.0f, 9.0f * h));
            const float l = len(rel);
            if (l < 1e-6f) continue;
            const V ax = mul(rel, 1 / l);
            const float ic = dot(ax, invInertia(c, ax)), ip = dot(ax, invInertia(p, ax));
            const float k = l / (ic + ip);
            c.w = add(c.w, mul(invInertia(c, ax), k));
            p.w = sub(p.w, mul(invInertia(p, ax), k));
        }
    }
    // ¿Parado?
    const float fast = maxSpeed();
    bool stopped = false;
    if ((still_ += dt) >= kStillTime) {
        stopped = touching_;
        for (Body& b : bodies_) {
            const float same = std::fabs(b.q.x * b.sq.x + b.q.y * b.sq.y + b.q.z * b.sq.z + b.q.w * b.sq.w);
            stopped = stopped && len(sub(b.x, b.sx)) < kStillMove && 2 * std::acos(std::min(1.0f, same)) < kStillTurn;
            b.sx = b.x, b.sq = b.q;
        }
        still_ = 0;
    }
    // Una articulación abierta: su cuerpo se ha quedado al otro lado de algo. Deja de chocar hasta volver con los demás
    for (Body& b : bodies_) b.ghost = std::max(0.0f, b.ghost - dt);
    for (Joint& j : joints_) {
        Body &c = bodies_[size_t(j.c)], &p = bodies_[size_t(j.p)];
        const bool apart = len(sub(add(p.x, rot(p.q, j.rp)), add(c.x, rot(c.q, j.rc)))) > 2.5f;
        c.stuck = apart ? c.stuck + dt : 0;
        if (c.stuck > 0.12f) c.ghost = 0.25f;
    }
    const bool stands = grabBody_ < 0 && age_ > 0.9f && fast < 90 && nudges_ < kNudges && (upright() || kneels());
    grip_ = stands ? 0.12f : 1.0f;  // los pies le resbalan
    if (stands && age_ > nextNudge_) nudge();
    if (grabBody_ < 0 && ((stopped && !stands) || (age_ > kTired && touching_ && fast < 25 && !stands) || age_ > kGiveUp)) freeze();
    const double us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
    cost_.total += us;
    cost_.worst = std::max(cost_.worst, us);
    ++cost_.steps;
}

// ¿Sigue en pie? (un perro sobre sus patas, una persona apoyada en las rodillas con el tronco recto)
bool Ragdoll::upright() const { return tall_ > 12 && bodies_[0].x.z + origin_[2] - lowest() > tall_ * 0.62f; }

// De rodillas o encajado, con el tronco derecho y la cadera en el aire. En una silla o contra un bulto, sentado, se puede quedar
bool Ragdoll::kneels() const {
    return tall_ > 40 && !seated_ && rot(bodies_[size_t(chest_)].q, up_).z > 0.7f && bodies_[0].x.z + origin_[2] - lowest() > tall_ * 0.3f;
}

// Un muerto no se tiene en pie: un empujón de lado, cada vez más fuerte
void Ragdoll::nudge() {
    ++nudges_;
    nextNudge_ = age_ + 0.5f;
    still_ = 0;
    const V side = mul(rot(bodies_[size_t(chest_)].q, left_), 45.0f * float(nudges_));
    for (int i : {0, chest_}) {
        Body& b = bodies_[size_t(i)];
        b.v = add(b.v, {side.x, side.y, 0});
    }
}

void Ragdoll::freeze() {
    frozen_ = true;
    still_ = 0;
    grabBody_ = -1;
    for (Body& b : bodies_) b.v = b.w = {};
    // Congelada no guarda nada del escenario
    std::vector<Contact>().swap(contacts_);
    std::vector<Tri>().swap(tris_);
}

void Ragdoll::wake() {
    if (frozen_)
        for (Sphere& s : spheres_) {
            const Body& b = bodies_[size_t(s.body)];
            s.prev = add(b.x, rot(b.q, s.at));
        }
    frozen_ = false;
    age_ = still_ = 0;
    nudges_ = 0;
    nextNudge_ = 0;
}

void Ragdoll::addVelocity(const float v[3]) {
    for (Body& b : bodies_) b.v = add(b.v, {v[0], v[1], v[2]});
}

void Ragdoll::hit(const float at[3], const float mo[3], int node) {
    const V p{at[0] - origin_[0], at[1] - origin_[1], at[2] - origin_[2]};
    int bi = node >= 0 && size_t(node) < nodeBody_.size() ? nodeBody_[size_t(node)] : -1;
    if (bi < 0) {
        float best = 1e30f;
        for (size_t i = 0; i < bodies_.size(); ++i)
            if (const float d = len(sub(bodies_[i].x, p)); d < best) best = d, bi = int(i);
    }
    Body& b = bodies_[size_t(bi)];
    const V j{mo[0], mo[1], mo[2]};
    V r = sub(p, b.x);
    if (const float l = len(r); l > 15) r = mul(r, 15 / l);
    // Parte al hueso y parte a todo el cuerpo: solo al hueso, un brazo fino saldría volando
    const float own = std::min(b.im * 0.35f, 400.0f / std::max(1.0f, len(j)));
    b.v = add(b.v, mul(j, own));
    b.w = add(b.w, mul(invInertia(b, cross(r, j)), own / b.im));
    for (Body& o : bodies_) o.v = add(o.v, mul(j, 0.65f / totalMass_));
}

bool Ragdoll::grab(const float at[3], float maxDist) {
    const V p{at[0] - origin_[0], at[1] - origin_[1], at[2] - origin_[2]};
    float best = maxDist;
    int found = -1;
    for (size_t i = 0; i < bodies_.size(); ++i) {
        const Body& b = bodies_[i];
        for (const NifCapsule& c : b.caps) {
            const V a = add(b.x, rot(b.q, {c.a[0], c.a[1], c.a[2]})), e = add(b.x, rot(b.q, {c.b[0], c.b[1], c.b[2]}));
            const V d = sub(e, a);
            const float dd = dot(d, d), t = dd > 1e-6f ? std::clamp(dot(sub(p, a), d) / dd, 0.0f, 1.0f) : 0.0f;
            const V q = add(a, mul(d, t));
            const float l = std::max(0.0f, len(sub(p, q)) - c.r);
            if (l < best) best = l, found = int(i), grabAt_ = unrot(b.q, sub(q, b.x));
        }
    }
    if (found < 0) return false;
    wake();
    grabBody_ = found;
    grabTo_ = p;
    return true;
}

void Ragdoll::moveGrab(const float to[3]) { grabTo_ = {to[0] - origin_[0], to[1] - origin_[1], to[2] - origin_[2]}; }
void Ragdoll::release() {
    grabBody_ = -1;
    age_ = still_ = 0;
}

// ------------------------------------------------------------------ resultado

void Ragdoll::pose(const float m[16], std::vector<NifXform>& out) const {
    float s;
    NifXform place = fromMatrix(m, s);
    for (int k = 0; k < 3; ++k) place.t[k] -= origin_[k];
    const NifXform inv = place.inverse();
    static thread_local std::vector<NifXform> bx;
    bx.resize(bodies_.size());
    for (size_t i = 0; i < bodies_.size(); ++i) {
        const Body& b = bodies_[i];
        const V c0 = rot(b.q, {1, 0, 0}), c1 = rot(b.q, {0, 1, 0}), c2 = rot(b.q, {0, 0, 1});
        NifXform x;
        const float r[9] = {c0.x, c1.x, c2.x, c0.y, c1.y, c2.y, c0.z, c1.z, c2.z};
        std::memcpy(x.r, r, sizeof(r));
        x.t[0] = b.x.x, x.t[1] = b.x.y, x.t[2] = b.x.z;
        bx[i] = inv * x;
    }
    out.resize(nodeRel_.size());
    for (size_t i = 0; i < nodeRel_.size(); ++i) out[i] = bx[size_t(nodeBody_[i])] * nodeRel_[i];
}

void Ragdoll::rootPos(float out[3]) const {
    out[0] = bodies_[0].x.x + origin_[0], out[1] = bodies_[0].x.y + origin_[1], out[2] = bodies_[0].x.z + origin_[2];
}

float Ragdoll::lowest() const {
    float lo = 1e30f;
    for (const Sphere& s : spheres_) {
        const Body& b = bodies_[size_t(s.body)];
        lo = std::min(lo, b.x.z + rot(b.q, s.at).z - s.r);
    }
    return lo + origin_[2];
}

bool Ragdoll::faceUp() const { return rot(bodies_[size_t(chest_)].q, front_).z > 0; }
bool Ragdoll::leftUp() const { return rot(bodies_[size_t(chest_)].q, left_).z > 0; }

void Ragdoll::save(const NifModel& skel, const float origin[3], std::vector<float>& out) const {
    out.clear();
    if (!skel.ragdoll || skel.nodes.size() != nodeRel_.size()) return;
    const float m[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, origin[0], origin[1], origin[2], 1};
    std::vector<NifXform> world;
    pose(m, world);
    for (const NifRigidBody& b : skel.ragdoll->bodies) {
        const NifXform& x = world[size_t(b.node)];
        float q[4];
        quatOf(x.r, q);
        out.insert(out.end(), {x.t[0], x.t[1], x.t[2], q[0], q[1], q[2], q[3]});
    }
    if (!frozen_) out.push_back(tall_);  // a medio caer
}

std::shared_ptr<Ragdoll> Ragdoll::restore(const NifModel& skel, std::vector<NifXform> world, const float m[16],
                                          const float origin[3], const std::vector<float>& in) {
    const size_t full = skel.ragdoll ? skel.ragdoll->bodies.size() * 7 : 0;
    const bool falling = in.size() == full + 1;
    if (!skel.ragdoll || (in.size() != full && !falling) || world.size() != skel.nodes.size()) return nullptr;
    for (float v : in)
        if (!std::isfinite(v)) return nullptr;
    float s;
    const NifXform inv = fromMatrix(m, s).inverse();
    std::vector<int> saved(world.size(), -1);
    for (size_t b = 0; b < skel.ragdoll->bodies.size(); ++b) saved[size_t(skel.ragdoll->bodies[b].node)] = int(b);
    const std::vector<NifXform> base = world;
    for (size_t i = 0; i < world.size(); ++i) {  // el padre va siempre antes que el hijo
        const int pa = skel.nodes[i].parent;
        if (saved[i] < 0) {
            if (pa >= 0) world[i] = world[size_t(pa)] * (base[size_t(pa)].inverse() * base[i]);
            continue;
        }
        const float* f = &in[size_t(saved[i]) * 7];
        Q q{f[3], f[4], f[5], f[6]};
        if (dot({q.x, q.y, q.z}, {q.x, q.y, q.z}) + q.w * q.w < 0.5f) return nullptr;
        turn(q, {});  // normaliza
        const V c0 = rot(q, {1, 0, 0}), c1 = rot(q, {0, 1, 0}), c2 = rot(q, {0, 0, 1});
        const float r[9] = {c0.x, c1.x, c2.x, c0.y, c1.y, c2.y, c0.z, c1.z, c2.z};
        NifXform x;
        std::memcpy(x.r, r, sizeof(r));
        for (int k = 0; k < 3; ++k) x.t[k] = f[k] + origin[k];
        x.s = base[i].s * s;
        world[i] = inv * x;
    }
    auto rd = create(skel, world, m);
    if (rd && falling) rd->tall_ = in.back();
    else if (rd) rd->freeze();
    return rd;
}

void Ragdoll::capsules(std::vector<Capsule>& out) const {
    out.clear();
    for (size_t i = 0; i < bodies_.size(); ++i) {
        const Body& b = bodies_[i];
        for (const NifCapsule& c : b.caps) {
            const V a = add(b.x, rot(b.q, {c.a[0], c.a[1], c.a[2]})), e = add(b.x, rot(b.q, {c.b[0], c.b[1], c.b[2]}));
            out.push_back({{a.x + origin_[0], a.y + origin_[1], a.z + origin_[2]},
                           {e.x + origin_[0], e.y + origin_[1], e.z + origin_[2]}, c.r, int(i)});
        }
    }
}

float Ragdoll::maxSpeed() const {
    float v = 0;
    for (const Body& b : bodies_) v = std::max(v, len(b.v));
    return v;
}

float Ragdoll::jointGap() const {
    float g = 0;
    for (const Joint& j : joints_) {
        const Body &c = bodies_[size_t(j.c)], &p = bodies_[size_t(j.p)];
        g = std::max(g, len(sub(add(p.x, rot(p.q, j.rp)), add(c.x, rot(c.q, j.rc)))));
    }
    return g;
}

float Ragdoll::limitError() const {
    float worst = 0;
    for (const Joint& j : joints_) {
        const Body &c = bodies_[size_t(j.c)], &p = bodies_[size_t(j.p)];
        const V mc = rot(c.q, j.mc), mp = rot(p.q, j.mp), sc = rot(c.q, j.sc), sp = rot(p.q, j.sp);
        const float sw = std::atan2(len(cross(mc, mp)), dot(mc, mp));
        if (j.hinge) {
            worst = std::max({worst, sw, std::fabs(beyond(std::atan2(dot(cross(sp, sc), mp), dot(sp, sc)), j.lo, j.hi))});
        } else {
            worst = std::max({worst, sw - j.cone,
                              std::fabs(beyond(std::asin(std::clamp(dot(mc, sp), -1.0f, 1.0f)), j.planeLo, j.planeHi))});
        }
    }
    return worst;
}

float Ragdoll::penetration(const GatherFn& gather) const {
    V lo, hi;
    bounds(lo, hi, 1);
    const float wlo[3] = {lo.x + origin_[0], lo.y + origin_[1], lo.z + origin_[2]};
    const float whi[3] = {hi.x + origin_[0], hi.y + origin_[1], hi.z + origin_[2]};
    std::vector<CollisionTri> found;
    gather(wlo, whi, found);
    float worst = 0;
    for (const Sphere& s : spheres_) {
        const Body& b = bodies_[size_t(s.body)];
        const V c = add(b.x, rot(b.q, s.at));
        for (const CollisionTri& t : found) {
            auto v = [&](const float* p) { return V{p[0] - origin_[0], p[1] - origin_[1], p[2] - origin_[2]}; };
            Tri o;
            o.a = v(t.a), o.b = v(t.b), o.c = v(t.c);
            if (t.land) {
                o.n = norm(cross(sub(o.b, o.a), sub(o.c, o.a)));
                if (float up; overLand(c, o, up)) worst = std::max(worst, s.r - up);
            } else {
                worst = std::max(worst, s.r - len(sub(c, closest(c, o))));
            }
        }
    }
    return worst;
}

}  // namespace f3
