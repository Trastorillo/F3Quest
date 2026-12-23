#include "world/idle.h"

#include <algorithm>
#include <cmath>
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
              const KfAnim* match) {
    std::map<std::string, KfKey> pose;
    anim.sample(t, pose);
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
        std::vector<SubRecord> subs;
        std::vector<uint8_t> scratch;
        if (esm_->subRecords(*r, subs, scratch))
            for (const SubRecord& s : subs) {
                if (s.type == fourcc("MODL")) {
                    const char* p = reinterpret_cast<const char*>(s.data);
                    path.assign(p, strnlen(p, s.size));
                } else if (s.type == fourcc("DATA") && s.size >= 3) {
                    c.loops = s.data[2] == 255 ? -1 : std::max<int>(1, (int(s.data[1]) + s.data[2] + 1) / 2);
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
    auto running = [&](const Play& p) { return p.clip.anim && (p.clip.loops < 0 || now - p.start < p.clip.length()); };
    if (idle.empty()) {
        if (it != playing_.end() && it->second.clip.anim) {
            Play& p = it->second;
            if (!running(p)) { playing_.erase(it); return 0; }
            p.from = p.clip;
            p.fromStart = p.start;
            p.clip = Clip();
            p.start = now;
        }
        return 0;
    }
    Clip c = load(idle);
    if (!c.anim) return -1;
    c.anchor = anchor;
    // Las de sentarse y levantarse (ancladas) se ponen una vez: un .kf suelto se carga como bucle, y entonces el que
    // se sentaba se subía de pie, caía y volvía a empezar sin llegar a la postura de sentado
    if (anchor >= 0) c.loops = 1;
    if (!match.empty()) c.match = load(match).anim;
    Play n;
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

void IdlePlayer::setBase(uint32_t ref, const std::string& kf, double now) {
    if (kf.empty()) { base_.erase(ref); return; }
    Base b;
    b.clip = load(kf);
    b.start = now;
    if (b.clip.anim) base_[ref] = b;
}

bool IdlePlayer::pose(uint32_t ref, const NifModel& skel, double now, std::vector<NifXform>& world) {
    bool any = false;
    if (auto b = base_.find(ref); b != base_.end() && now >= b->second.start) {
        poseIdle(skel, *b->second.clip.anim, b->second.clip.time(float(now - b->second.start)), world);
        any = true;
    }
    auto it = playing_.find(ref);
    if (it == playing_.end()) return any;
    Play& p = it->second;
    const float t = float(now - p.start);
    std::vector<NifXform> w, f;
    const bool rest = world.size() == skel.nodes.size();
    if (!p.clip.anim) {  // saliendo
        if (t >= kFade || !rest) { playing_.erase(it); return any; }
        poseIdle(skel, *p.from.anim, p.from.time(float(now - p.fromStart)), w, p.from.anchor, p.from.match.get());
        blend(world, w, 1 - t / kFade);
        return true;
    }
    const float len = p.clip.length();
    if (len >= 0 && t >= len) { playing_.erase(it); return any; }
    poseIdle(skel, *p.clip.anim, p.clip.time(t), w, p.clip.anchor, p.clip.match.get());
    if (t < kFade) {
        if (p.from.anim) poseIdle(skel, *p.from.anim, p.from.time(float(now - p.fromStart)), f, p.from.anchor, p.from.match.get());
        else if (rest) f = world;
        if (f.size() == w.size()) {
            blend(f, w, t / kFade);
            w.swap(f);
        }
    }
    if (len >= 0 && rest && t > len - kFade) blend(w, world, 1 - (len - t) / kFade);
    world.swap(w);
    return true;
}

bool furnitureSeat(const EsmFile& esm, const GameData& data, uint32_t furniture, uint32_t npc, float pos[3], float rot[3],
                   std::string& kf, int seat, std::string* enter, std::string* exit) {
    const Record* r = esm.byFormId(furniture);
    if (!r || r->type != fourcc("FURN")) return false;
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch, buf;
    std::string path;
    uint32_t mask = 0;
    if (!esm.subRecords(*r, subs, scratch)) return false;
    for (const SubRecord& s : subs) {
        if (s.type == fourcc("MODL")) path.assign(reinterpret_cast<const char*>(s.data), strnlen(reinterpret_cast<const char*>(s.data), s.size));
        else if (s.type == fourcc("MNAM") && s.size >= 4) std::memcpy(&mask, s.data, 4);
    }
    std::vector<FurnitureMarker> marks;
    if (path.empty() || !data.read(BsaArchive::normalize("meshes\\" + path), buf) || !loadFurnitureMarkers(buf.data(), buf.size(), marks))
        return false;
    std::vector<FurnitureMarker> seats;
    for (size_t i = 0; i < marks.size(); ++i)  // 1 a 4: camas. Sillas: todas las marcas llevan al mismo sitio
        if (!(mask && i < 30 && !(mask & (1u << i))) && marks[i].id >= 11) seats.push_back(marks[i]);
    if (!seats.empty()) {
        const FurnitureMarker& m = seats[size_t(std::max(0, seat)) % seats.size()];
        // La marca es donde se pone de pie antes de sentarse, mirando al asiento: de lado (11 y 12), por detrás (13) o
        // por delante (14). El asiento está a un paso fijo. Los taburetes (15 en adelante) van con otra medida.
        float x = m.offset[0], y = m.offset[1], face = m.heading;
        // No todo es sentarse: 17 en el suelo, 18 atado a una silla, 19 apoyado en la pared y 22 de pie haciendo algo
        // (la barra, una pizarra, un fogón). Antes todos iban sentados en un taburete invisible.
        const std::string dir0 = "meshes\\characters\\_male\\idleanims\\";
        auto other = [&](const char* pose, const char* in, const char* out) {
            const float c = std::cos(rot[2]), s = std::sin(rot[2]);
            pos[0] += c * x + s * y;
            pos[1] += -s * x + c * y;
            pos[2] += m.offset[2];
            rot[0] = rot[1] = 0;
            rot[2] = std::remainder(rot[2] + face, 6.2831853f);
            kf = pose && *pose ? dir0 + pose : std::string();
            if (enter) *enter = in && *in ? dir0 + in : std::string();
            if (exit) *exit = out && *out ? dir0 + out : std::string();
            return true;
        };
        if (m.id == 17) return other("sitfloordynamicidle.kf", "sitfloorenter.kf", "sitfloorexit.kf");
        if (m.id == 18) return other("dynamicidle_restrainedsit.kf", "restrainedsitenter.kf", "restrainedsitexit.kf");
        if (m.id == 19) {  // la marca mira a la pared (como las de las sillas miran al asiento): la espalda contra ella
            face += 3.14159265f;
            // El origen del mueble queda a un paso de la pared (42 en la de Butch) y la postura no lleva la raíz
            // hacia atrás: se le acerca para que la espalda toque la pared (la espalda va ~15 por detrás de la raíz)
            x -= std::sin(face) * 26.0f;
            y -= std::cos(face) * 26.0f;
            return other("dynamicidle_walllean.kf", "wallfrontentry.kf", "wallfrontexit.kf");
        }
        if (m.id >= 20) return other("", "", "");
        const bool stool = m.id >= 15;
        if (!stool) {
            const float step = m.id == 11 || m.id == 12 ? 51.5f : 54.5f;
            x += std::sin(m.heading) * step;
            y += std::cos(m.heading) * step;
            const float turn[4] = {-1.5708f, 1.5708f, 0, 3.14159f};
            face += turn[m.id - 11];
        } else {
            x = y = 0;
        }
        // Niño: otra postura, con los pies más altos
        bool child = false;
        if (const Record* n = esm.byFormId(npc); n && n->type == fourcc("NPC_") && esm.subRecords(*n, subs, scratch)) {
            uint32_t race = 0;
            for (const SubRecord& s : subs)
                if (s.type == fourcc("RNAM") && s.size >= 4) std::memcpy(&race, s.data, 4);
            if (const Record* ra = esm.byFormId(race); ra && esm.subRecords(*ra, subs, scratch))
                for (const SubRecord& s : subs)
                    if (s.type == fourcc("DATA") && s.size >= 36) {
                        uint32_t flags;
                        std::memcpy(&flags, s.data + 32, 4);
                        child = (flags & 4) != 0;
                    }
        }
        const std::string dir = "meshes\\characters\\_male\\idleanims\\";
        kf = dir + (stool ? "dynamicidle_sitstool.kf" : child ? "dynamicidle_chairchildsit.kf" : "dynamicidle_sit.kf");
        // Sentarse y levantarse por el lado de la marca
        static const char* const side[4] = {"left", "right", "back", "forward"};
        std::string in, out;
        if (stool) in = "stoolenter", out = "stoolexit";
        else if (child) in = std::string("chairchild_") + (m.id == 13 ? "forward" : side[m.id - 11]) + "enter",
                        out = std::string("chairchild_") + (m.id == 13 ? "forward" : side[m.id - 11]) + "exit";
        else in = std::string("chair_") + side[m.id - 11] + "enter", out = std::string("chair_") + side[m.id - 11] + "exit";
        if (enter) *enter = dir + in + ".kf";
        if (exit) *exit = dir + out + ".kf";
        const float c = std::cos(rot[2]), s = std::sin(rot[2]);  // horario desde +Y
        pos[0] += c * x + s * y;
        pos[1] += -s * x + c * y;
        pos[2] += m.offset[2];
        rot[0] = rot[1] = 0;
        rot[2] = std::remainder(rot[2] + face, 6.2831853f);
        return true;
    }
    return false;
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
