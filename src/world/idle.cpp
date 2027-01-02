#include "world/idle.h"

#include "world/combat_anim.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

#include "data/bsa.h"
#include "data/esm.h"
#include "world/actor.h"

namespace f3 {

namespace {

constexpr float kFade = 0.3f;  // s de mezcla al entrar, al salir y entre dos animaciones

std::string low(std::string s) {
    for (char& c : s) c = char(std::tolower(uint8_t(c)));
    return s;
}

void rowsFromQuat(const float* q, float* r) {
    float n = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    if (n < 1e-6f) return;
    float w = q[0] / n, x = q[1] / n, y = q[2] / n, z = q[3] / n;
    r[0] = 1 - 2 * (y * y + z * z); r[1] = 2 * (x * y - w * z);     r[2] = 2 * (x * z + w * y);
    r[3] = 2 * (x * y + w * z);     r[4] = 1 - 2 * (x * x + z * z); r[5] = 2 * (y * z - w * x);
    r[6] = 2 * (x * z - w * y);     r[7] = 2 * (y * z + w * x);     r[8] = 1 - 2 * (x * x + y * y);
}

// Mezcla de dos poses ya en el espacio del actor: posiciones en línea y ejes mezclados y vueltos a ortogonalizar
void blend(std::vector<NifXform>& a, const std::vector<NifXform>& b, float k) {
    for (size_t i = 0; i < a.size() && i < b.size(); ++i) {
        NifXform& x = a[i];
        const NifXform& y = b[i];
        for (int c = 0; c < 3; ++c) x.t[c] += (y.t[c] - x.t[c]) * k;
        x.s += (y.s - x.s) * k;
        float m[9];
        for (int c = 0; c < 9; ++c) m[c] = x.r[c] + (y.r[c] - x.r[c]) * k;
        float* u = m;
        float* v = m + 3;
        float lu = std::sqrt(u[0] * u[0] + u[1] * u[1] + u[2] * u[2]);
        if (lu < 1e-4f) { std::memcpy(x.r, k < 0.5f ? x.r : y.r, sizeof(x.r)); continue; }
        for (int c = 0; c < 3; ++c) u[c] /= lu;
        float d = u[0] * v[0] + u[1] * v[1] + u[2] * v[2];
        for (int c = 0; c < 3; ++c) v[c] -= d * u[c];
        float lv = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
        if (lv < 1e-4f) { std::memcpy(x.r, y.r, sizeof(x.r)); continue; }
        for (int c = 0; c < 3; ++c) v[c] /= lv;
        m[6] = u[1] * v[2] - u[2] * v[1];
        m[7] = u[2] * v[0] - u[0] * v[2];
        m[8] = u[0] * v[1] - u[1] * v[0];
        std::memcpy(x.r, m, sizeof(x.r));
    }
}

}  // namespace

namespace {
NifXform keyXform(const KfKey& k) {
    NifXform x;
    if (k.hasT) std::memcpy(x.t, k.t, sizeof(x.t));
    if (k.hasR) rowsFromQuat(k.q, x.r);
    return x;
}
}  // namespace

void poseIdle(const NifModel& skel, const KfAnim& anim, float t, std::vector<NifXform>& world, int anchor,
              const KfAnim* match, const KfAnim* under, float underT) {
    std::map<std::string, KfKey> pose;
    if (under) layeredKeys({{&anim, t, 1}, {under, underT, 1}}, pose);
    else anim.sample(t, pose);
    // Movimiento de la raíz respecto al principio o al final
    NifXform rootDelta;
    bool rooted = false;
    if (anchor >= 0) {
        auto r = pose.find("bip01");
        if (r != pose.end()) {
            std::map<std::string, KfKey> at;
            anim.sample(anchor ? anim.duration : 0, at);
            auto a = at.find("bip01");
            if (a != at.end()) {
                rootDelta = keyXform(a->second).inverse() * keyXform(r->second);
                rooted = true;
                // Que en ese momento la cadera esté donde la pone la postura de referencia (solo giro y suelo)
                std::map<std::string, KfKey> ref;
                if (match) match->sample(0, ref);
                auto mh = ref.find("bip01 nonaccum"), ah = at.find("bip01 nonaccum");
                if (match && mh != ref.end() && ah != at.end()) {
                    const NifXform want = keyXform(mh->second), have = keyXform(ah->second);
                    // El giro vertical que mejor lleva una postura a la otra (mirar solo un eje falla con la cadera
                    // inclinada: quedaban ~50° torcidos al acabar de sentarse)
                    NifXform m = want * have.inverse();
                    NifXform fix;
                    const float d = std::atan2(m.r[3] - m.r[1], m.r[0] + m.r[4]), c = std::cos(d), s = std::sin(d);
                    fix.r[0] = c, fix.r[1] = -s, fix.r[3] = s, fix.r[4] = c;
                    float p[3];
                    fix.applyDir(have.t, p);
                    fix.t[0] = want.t[0] - p[0];
                    fix.t[1] = want.t[1] - p[1];
                    rootDelta = fix * rootDelta;
                }
            }
        }
    }
    world.resize(skel.nodes.size());
    // La animación da "Bip01 NonAccum" respecto al actor: la altura y el giro que la raíz "Bip01" trae en el reposo
    // se sumarían otra vez
    auto hip = pose.find("bip01 nonaccum");
    const bool hipMoves = hip != pose.end() && hip->second.hasT;
    for (size_t i = 0; i < skel.nodes.size(); ++i) {
        const NifNode& n = skel.nodes[i];
        NifXform local = n.local;
        auto it = pose.find(low(n.name));
        if (it != pose.end()) {
            const KfKey& k = it->second;
            if (k.hasT) std::memcpy(local.t, k.t, sizeof(local.t));
            if (k.hasR) rowsFromQuat(k.q, local.r);
            if (k.hasS) local.s = k.s;
        }
        if (hipMoves && n.parent <= 0 && low(n.name) == "bip01") {
            // Ni la altura ni el giro de reposo de la raíz: la cadera ya los trae respecto al actor (dynamicidle_sit.kf
            // pone a Bip01 sin giro; con el giro de reposo, los sentados quedaban de lado y el padre del parto lejos
            // del bebé). La madre del parto queda a lo largo de la camilla ahora que la camilla tampoco se gira por su
            // raíz (nif.cpp)
            local = rooted ? rootDelta : NifXform();
        }
        world[i] = n.parent >= 0 ? world[size_t(n.parent)] * local : local;
    }
}

float IdlePlayer::Clip::length() const {
    if (!anim) return 0;
    if (loops < 0) return -1;
    const float l = anim->loopStart >= 0 ? anim->loopStop - anim->loopStart : anim->duration;
    return anim->duration + float(loops - 1) * l;
}

float IdlePlayer::Clip::time(float t) const {
    const float a = anim->loopStart >= 0 ? anim->loopStart : 0, b = anim->loopStart >= 0 ? anim->loopStop : anim->duration;
    t = std::max(0.0f, t);
    if (t > b && b > a) {
        if (loops < 0 || t < a + float(loops) * (b - a)) t = a + std::fmod(t - a, b - a);
        else t -= float(loops - 1) * (b - a);
    }
    return std::min(t, anim->duration);
}

IdlePlayer::Clip IdlePlayer::load(const std::string& idle) {
    std::string key = low(idle);
    auto it = cache_.find(key);
    if (it != cache_.end()) return it->second;
    Clip c;
    std::string path;
    if (key.size() > 3 && key.compare(key.size() - 3, 3, ".kf") == 0) {
        path = idle;
        c.loops = -1;
    } else if (const Record* r = esm_ ? esm_->byEditorId(idle) : nullptr; r && r->type == fourcc("IDLE")) {
        c.idle = r->formId;
        std::vector<SubRecord> subs;
        std::vector<uint8_t> scratch;
        if (esm_->subRecords(*r, subs, scratch))
            for (const SubRecord& s : subs) {
                if (s.type == fourcc("MODL")) {
                    const char* p = reinterpret_cast<const char*>(s.data);
                    path.assign(p, strnlen(p, s.size));
                } else if (s.type == fourcc("DATA") && s.size >= 3) {
                    // Como el original: con un cero, una vez; si no, de la primera a una menos que la segunda
                    const int lo = s.data[1], hi = s.data[2];
                    c.loops = lo == 255 ? -1 : 1;
                    c.least = !lo || !hi ? 1 : hi <= lo ? hi : lo;
                    c.most = !lo || !hi || hi <= lo ? c.least : hi - 1;
                } else if (s.type == fourcc("CTDA") && s.size >= 12 && s.data[8] == 242 && !s.data[9]) {
                    // Solo para quien está apagado (GetUnconscious 1): si se hace una vez, como el robot centinela, se queda así
                    float want = 0;
                    std::memcpy(&want, s.data + 4, 4);
                    c.hold = s.data[0] >> 5 == 0 && want == 1;
                }
            }
    }
    if (!path.empty() && data_) {
        path = BsaArchive::normalize(path);
        if (path.rfind("meshes\\", 0) != 0) path = "meshes\\" + path;
        std::vector<uint8_t> buf;
        auto a = std::make_shared<KfAnim>();
        if (data_->read(path, buf) && loadKf(buf.data(), buf.size(), *a) && a->duration > 0) c.anim = a;
    }
    cache_[key] = c;
    return c;
}

float IdlePlayer::play(uint32_t ref, const std::string& idle, double now, int anchor, const std::string& match) {
    auto it = playing_.find(ref);
    auto running = [&](const Play& p) { return p.clip.anim && (p.clip.loops < 0 || (p.clip.hold && p.clip.anchor < 0) || now - p.start < p.clip.length()); };
    if (idle.empty()) {
        if (it != playing_.end() && it->second.clip.anim) {
            Play& p = it->second;
            if (!running(p) || (p.shown < 0 && p.clip.anchor < 0)) { playing_.erase(it); return 0; }  // o no ha llegado a verse
            p.cut.clear();
            if (now - p.lastAt < 0.2 && now - std::max(p.start, p.shown) < kFade) p.cut = p.last;
            p.from = p.clip;
            p.fromStart = p.start;
            p.clip = Clip();
            p.start = now;
        }
        return 0;
    }
    Clip c = load(idle);
    if (!c.anim) return -1;
    if (c.loops > 0) c.loops = c.least + std::rand() % (c.most - c.least + 1);
    c.anchor = anchor;
    // Las de sentarse y levantarse (ancladas) se ponen una vez: un .kf suelto se carga como bucle, y entonces el que
    // se sentaba se subía de pie, caía y volvía a empezar sin llegar a la postura de sentado
    if (anchor >= 0) c.loops = 1;
    if (!match.empty()) c.match = load(match).anim;
    Play n;
    if (it != playing_.end() && now - it->second.lastAt < 0.2 && now - std::max(it->second.start, it->second.shown) < kFade) n.cut = std::move(it->second.last);
    if (it != playing_.end() && running(it->second)) {
        Play& p = it->second;
        if (p.clip.anim == c.anim) return c.anim->duration;
        n.from = p.clip;
        n.fromStart = p.start;
    }
    n.clip = c;
    n.start = now;
    playing_[ref] = std::move(n);
    return c.loops < 0 ? c.anim->duration : c.length();
}

void IdlePlayer::since(uint32_t ref, float seconds) {
    if (const auto it = playing_.find(ref); it != playing_.end()) it->second.start -= seconds, it->second.from = Clip();
}

void IdlePlayer::hold(float dt) {
    for (auto& [ref, p] : playing_) p.start += dt, p.fromStart += dt, p.lastAt += dt, p.shown += p.shown < 0 ? 0 : dt;
    for (auto& [ref, b] : base_) b.start += dt;
}

float IdlePlayer::length(uint32_t ref) const {
    const auto it = playing_.find(ref);
    return it == playing_.end() ? 0 : it->second.clip.length();
}

void IdlePlayer::setBase(uint32_t ref, const std::string& kf, double now) {
    if (kf.empty()) { base_.erase(ref); return; }
    Base b;
    b.clip = load(kf);
    b.start = now;
    if (b.clip.anim) base_[ref] = b;
}

float IdlePlayer::sit(uint32_t ref, SitPhase phase, const SeatClips& c, double now) {
    if (phase == SitPhase::kEnter) {
        const float d = c.enter.empty() ? 0 : std::max(0.0f, play(ref, c.enter, now, 1, c.pose));
        setBase(ref, c.pose, now + std::max(0.0f, d - 0.3f));
        return d;
    }
    if (phase == SitPhase::kSeated) {
        playing_.erase(ref);
        setBase(ref, c.pose, now);
        return 0;
    }
    if (phase == SitPhase::kExit) {
        const float d = c.exit.empty() ? 0 : std::max(0.0f, play(ref, c.exit, now, 0, c.pose));
        // Sale de la postura de sentado. Sin ella enlazaba con la de reposo, y al levantarse se le veía un instante de
        // pie encima de la silla antes de empezar
        if (const auto b = base_.find(ref); d > 0 && b != base_.end()) {
            Play& p = playing_[ref];
            p.seat = b->second.clip, p.seatStart = b->second.start;
            p.cut.clear();
            if (!p.from.anim) p.from = p.seat, p.fromStart = p.seatStart, p.seat = Clip();
        }
        if (d > 0) playing_[ref].clip.hold = true;
        base_.erase(ref);
        return d;
    }
    base_.erase(ref);
    auto it = playing_.find(ref);
    if (it == playing_.end() || !it->second.clip.hold) return 0;
    // El actor ya está en la marca: lo que queda de la animación, contado desde su final, se funde con el reposo
    Play& p = it->second;
    p.cut.clear();
    p.from = p.clip;
    p.from.anchor = 1;
    p.from.match = nullptr;
    p.fromStart = p.start;
    p.clip = Clip();
    p.start = now;
    return 0;
}

bool IdlePlayer::pose(uint32_t ref, const NifModel& skel, double now, std::vector<NifXform>& world, const ActorRig* creature, float restT) {
    bool any = false;
    const KfAnim* under = nullptr;
    float underT = 0;
    if (auto b = base_.find(ref); b != base_.end() && now >= b->second.start) {
        under = b->second.clip.anim.get();
        underT = b->second.clip.time(float(now - b->second.start));
        poseIdle(skel, *under, underT, world);
        any = true;
    }
    // Un gesto va encima de la postura; sentarse y levantarse (ancladas) la llevan ellas
    auto over = [&](const Clip& c, float at, std::vector<NifXform>& out) {
        if (creature) {
            const KfAnim* still = creature->anim.get();
            const float d = still ? still->duration : 0;
            std::map<std::string, KfKey> keys;
            layeredKeys({{c.anim.get(), at, 1}, {still, d > 0 ? std::fmod(std::max(0.0f, restT), d) : 0, 1}}, keys);
            PoseFix fix = creature->fix;
            poseSkeleton(skel, keys, out, &fix);
            return;
        }
        poseIdle(skel, *c.anim, at, out, c.anchor, c.match.get(), c.anchor < 0 ? under : nullptr, underT);
    };
    auto it = playing_.find(ref);
    if (it == playing_.end()) return any;
    Play& p = it->second;
    const float t = float(now - p.start);
    std::vector<NifXform> w, f, first;
    const bool rest = world.size() == skel.nodes.size();
    if (!p.clip.anim) {  // saliendo
        if (t >= kFade || !rest) { playing_.erase(it); return any; }
        if (p.cut.size() == world.size()) w = p.cut;
        else over(p.from, p.from.time(float(now - p.fromStart)), w);
        blend(world, w, 1 - t / kFade);
        p.last = world;
        p.lastAt = now;
        return true;
    }
    const float len = p.clip.length();
    if (len >= 0 && t >= len && !p.clip.hold) { playing_.erase(it); return any; }
    over(p.clip, p.clip.time(t), w);
    if (p.shown < 0) {
        p.shown = p.clip.anchor < 0 && t < 2 * kFade ? now : p.start;
        if (p.shown > p.start + 0.1) p.from = Clip(), p.cut.clear();
    }
    const float in = float(now - p.shown);  // lo que lleva entrando
    if (in < kFade) {
        if (p.cut.size() == w.size()) f = p.cut;
        else if (p.from.anim && p.seat.anim && p.from.anchor < 0)  // un gesto de sentado
            poseIdle(skel, *p.from.anim, p.from.time(float(now - p.fromStart)), f, -1, nullptr, p.seat.anim.get(), p.seat.time(float(now - p.seatStart)));
        else if (p.from.anim) over(p.from, p.from.time(float(now - p.fromStart)), f);
        else if (rest) f = world;
        // Sentarse: el actor ya está en el asiento, pero hasta ahora estaba de pie en la marca
        if (p.clip.anchor == 1 && f.size() == w.size()) {
            poseIdle(skel, *p.clip.anim, 0, first, 1, p.clip.match.get());
            const int root = skel.findNode("Bip01");
            if (root >= 0 && size_t(root) < first.size())
                for (NifXform& x : f) x = first[size_t(root)] * x;
        }
        if (f.size() == w.size()) {
            blend(f, w, in / kFade);
            w.swap(f);
        }
    }
    if (len >= 0 && rest && !p.clip.hold && t > len - kFade) blend(w, world, 1 - (len - t) / kFade);
    world.swap(w);
    if (in < kFade) p.last = world, p.lastAt = now;
    return true;
}

const std::vector<IdlePlayer::Prop>& IdlePlayer::propsOf(uint32_t idle) {
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (!propsIndexed_ && esm_) {
        propsIndexed_ = true;
        for (const Record& r : esm_->records()) {
            if (r.type != fourcc("ANIO") || !esm_->subRecords(r, subs, scratch)) continue;
            std::string model;
            uint32_t of = 0;
            for (const SubRecord& s : subs) {
                if (s.type == fourcc("MODL")) model.assign(reinterpret_cast<const char*>(s.data), strnlen(reinterpret_cast<const char*>(s.data), s.size));
                else if (s.type == fourcc("DATA") && s.size >= 4) std::memcpy(&of, s.data, 4);
            }
            // El original pone dos como mucho
            if (std::vector<std::string>& m = propModels_[of]; !model.empty() && m.size() < 2) m.push_back(model);
        }
    }
    const auto [it, fresh] = props_.try_emplace(idle);
    const auto names = propModels_.find(idle);
    if (!fresh || names == propModels_.end() || !data_) return it->second;
    for (const std::string& model : names->second) {
        std::string path = BsaArchive::normalize(model);
        if (path.rfind("meshes\\", 0) != 0) path = "meshes\\" + path;
        std::vector<uint8_t> buf;
        Prop p;
        p.model = model;
        // La raíz, sin su transformación: el juego la quita al colgarlo
        if (data_->read(path, buf) && loadNif(buf.data(), buf.size(), p.nif, nullptr, true) && !p.nif.nodes.empty()) it->second.push_back(std::move(p));
    }
    return it->second;
}

void IdlePlayer::objects(uint32_t ref, const NifModel& skel, double now, const std::vector<NifXform>& world, std::vector<IdleObject>& out) {
    out.clear();
    const auto it = playing_.find(ref);
    if (it == playing_.end() || !it->second.clip.anim || !it->second.clip.idle) return;
    const Play& p = it->second;
    const float t = float(now - p.start), len = p.clip.length();
    if (t < 0 || (len >= 0 && t >= len)) return;
    for (const Prop& prop : propsOf(p.clip.idle)) {
        const int bone = prop.nif.nodes[0].prn.empty() ? -1 : skel.findNode(prop.nif.nodes[0].prn);
        std::vector<NifXform> at(prop.nif.nodes.size());
        const float s = p.clip.time(t);
        for (size_t i = 0; i < at.size(); ++i) {
            const NifNode& n = prop.nif.nodes[i];
            NifXform local = n.local;
            const std::string name = low(n.name);
            for (const KfTrack& tr : p.clip.anim->tracks) {
                if (tr.node != name || skel.findNode(n.name) >= 0) continue;
                KfKey k;
                sampleKfTrack(tr, s, k);
                if (k.hasT) std::memcpy(local.t, k.t, sizeof(local.t));
                if (k.hasR) rowsFromQuat(k.q, local.r);
                if (k.hasS) local.s = k.s;
            }
            at[i] = n.parent >= 0 ? at[size_t(n.parent)] * local : bone >= 0 && size_t(bone) < world.size() ? world[size_t(bone)] * local : local;
        }
        for (size_t k = 0; k < prop.nif.shapes.size(); ++k) {
            const NifShape& sh = prop.nif.shapes[k];
            if (sh.positions.empty() || sh.startsHidden) continue;
            const size_t n = sh.parentNode < 0 || sh.skinned ? 0 : size_t(sh.parentNode);
            out.push_back({prop.model + "#forma:" + std::to_string(k), at[n]});
        }
    }
}

void PlayerCamera::begin(const float marker[3], float markerYaw, const float feet[3], float facing) {
    // El margen, por la cabeza fuera del centro y por lo que el suelo se aparta del marcador
    const bool there = std::hypot(marker[0] - feet[0], marker[1] - feet[1]) < 64 && std::fabs(marker[2] - feet[2]) < 128;
    std::memcpy(base, there ? marker : feet, sizeof(base));
    yaw = there ? markerYaw : facing;
    lying = false;
    measured_ = false;
}

float PlayerCamera::stand(float eyeZ, float units) {
    if (!measured_) zero_ = units, measured_ = true;
    const float lowest = std::min(eyeZ, base[2] + 24);
    return std::max(eyeZ + units - zero_, lowest) - units;
}

void PlayerCamera::eye(const NifXform& x, float out[3]) {
    constexpr float kLow = 90;  // de pie está a 118: un escalón por debajo ya no son ojos de alguien de pie
    lying = lying || x.t[2] < kLow || x.r[8] < 0.7f;
    const float c = std::cos(yaw), s = std::sin(yaw);
    out[0] = base[0] + c * x.t[0] + s * x.t[1], out[1] = base[1] - s * x.t[0] + c * x.t[1], out[2] = base[2] + x.t[2];
}

bool ImageEffect::sample(const std::vector<float>& keys, float t, float out[4]) const {
    if (animated && t >= duration) return false;
    const float x = animated && duration > 0 ? t / duration : 0;
    out[0] = out[1] = out[2] = 1;
    out[3] = 0;
    const size_t n = keys.size() / 5;
    for (size_t i = 0; i < n; ++i) {
        const float* k = &keys[i * 5];
        if (x < k[0] && i) {
            const float* p = k - 5;
            const float f = k[0] > p[0] ? (x - p[0]) / (k[0] - p[0]) : 1;
            for (int c = 0; c < 4; ++c) out[c] = p[1 + c] + (k[1 + c] - p[1 + c]) * f;
            return true;
        }
        std::memcpy(out, k + 1, 16);
    }
    return true;
}

bool loadImageEffect(const EsmFile& esm, uint32_t imad, ImageEffect& out) {
    out = ImageEffect();
    const Record* r = esm.byFormId(imad);
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (!r || r->type != fourcc("IMAD") || !esm.subRecords(*r, subs, scratch)) return false;
    for (const SubRecord& s : subs) {
        if (s.type == fourcc("DNAM") && s.size >= 8) {
            uint32_t a;
            std::memcpy(&a, s.data, 4);
            out.animated = a != 0;
            std::memcpy(&out.duration, s.data + 4, 4);
        } else if (s.type == fourcc("NAM3")) {
            out.fade.resize(s.size / 20 * 5);
            std::memcpy(out.fade.data(), s.data, out.fade.size() * 4);
        } else if (s.type == fourcc("TNAM")) {
            out.tint.resize(s.size / 20 * 5);
            std::memcpy(out.tint.data(), s.data, out.tint.size() * 4);
        }
    }
    return true;
}

}  // namespace f3
