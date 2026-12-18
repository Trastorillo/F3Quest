#include "combat_anim.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "world/actor.h"

namespace f3 {

std::shared_ptr<const KfAnim> CombatAnimLibrary::load(const std::string& path) {
    auto it = kf_.find(path);
    if (it != kf_.end()) return it->second;
    std::shared_ptr<KfAnim> a;
    std::vector<uint8_t> bytes;
    if (data_.read(path, bytes)) {
        a = std::make_shared<KfAnim>();
        if (!loadKf(bytes.data(), bytes.size(), *a) || a->tracks.empty() || !(a->duration > 0)) a.reset();
    }
    kf_[path] = a;
    return a;
}

std::string CombatAnimLibrary::nameOf(const KfAnim* a) const {
    for (const auto& [path, k] : kf_)
        if (k.get() == a) return path;
    return "(reposo de la escena)";
}

namespace {
// Primera que exista de la lista
std::shared_ptr<const KfAnim> first(CombatAnimLibrary& lib, CombatAnimSet& set, const std::string& dir,
                                    const std::vector<std::string>& names) {
    for (const std::string& n : names) {
        std::string p = dir + n;
        if (auto a = lib.load(p)) {
            set.loaded.push_back(p);
            return a;
        }
    }
    if (names.size()) set.missing.push_back(dir + names.front());
    return nullptr;
}
void all(CombatAnimLibrary& lib, CombatAnimSet& set, const std::string& dir, const std::vector<std::string>& names,
         std::vector<std::shared_ptr<const KfAnim>>& out) {
    for (const std::string& n : names) {
        std::string p = dir + n;
        if (auto a = lib.load(p)) {
            set.loaded.push_back(p);
            out.push_back(a);
        }
    }
    if (out.empty() && names.size()) set.missing.push_back(dir + names.front());
}
}  // namespace

std::shared_ptr<const CombatAnimSet> CombatAnimLibrary::creatureSet(const std::string& folder,
                                                                    std::shared_ptr<const KfAnim> idle) {
    std::string key = "c:" + folder;
    auto it = sets_.find(key);
    if (it != sets_.end()) return it->second;
    auto s = std::make_shared<CombatAnimSet>();
    s->creature = true;
    s->idle = idle;
    s->aim = first(*this, *s, folder, {"h2haim.kf", "mtidle.kf"});
    s->walk = first(*this, *s, folder, {"mtforward.kf", "mtfastforward.kf"});
    s->run = first(*this, *s, folder, {"mtfastforward.kf", "mtforward.kf"});
    // Ataques de las criaturas: los de cuerpo a cuerpo (cada carpeta tiene los suyos)
    all(*this, *s, folder,
        {"h2hattackleft.kf", "h2hattackright.kf", "h2hattackleft_a.kf", "h2hattackright_a.kf", "h2hattackforward.kf",
         "h2hattackforwardpower.kf", "1hmattackleft.kf", "1hmattackright.kf"},
        s->attacks);
    s->hit = first(*this, *s, folder, {"idleanims\\mt_hittorso.kf", "mt_hit.kf"});
    all(*this, *s, folder, {"death.kf", "idleanims\\death.kf", "idleanims\\specialidle_death.kf"}, s->deaths);
    s->deathReverse.assign(s->deaths.size(), false);
    s->equip = first(*this, *s, folder, {"h2hequip.kf"});
    s->unequip = first(*this, *s, folder, {"h2hunequip.kf"});
    s->turnLeft = first(*this, *s, folder, {"mtturnleft.kf"});
    s->turnRight = first(*this, *s, folder, {"mtturnright.kf"});
    s->left = first(*this, *s, folder, {"mtfastleft.kf", "mtleft.kf"});
    s->right = first(*this, *s, folder, {"mtfastright.kf", "mtright.kf"});
    s->back = first(*this, *s, folder, {"mtfastbackward.kf", "mtbackward.kf"});
    if (s->deaths.empty()) s->getUp = first(*this, *s, folder, {"idleanims\\specialidle_getup.kf", "specialidle_getup.kf"});
    if (!s->walk) s->walk = s->run;
    if (!s->run) s->run = s->walk;
    if (s->walk) s->walkSpeed = rootSpeed(*s->walk);
    if (s->run) s->runSpeed = rootSpeed(*s->run);
    s->walkRest = s->walk, s->runRest = s->run;
    s->walkRestSpeed = s->walkSpeed, s->runRestSpeed = s->runSpeed;
    sets_[key] = s;
    return s;
}

std::shared_ptr<const CombatAnimSet> CombatAnimLibrary::humanSet(int weaponAnim, std::shared_ptr<const KfAnim> idle) {
    // Prefijo de las animaciones según el arma (como en el juego: 1hp pistola, 1hm cuerpo a cuerpo con una mano...)
    static const char* kPrefix[] = {"h2h", "1hm", "2hm", "1hp", "1hp", "2hr", "2ha", "2hl", "2hh", "2hl", "1gt", "1lm", "1md"};
    std::string p = weaponAnim >= 0 && weaponAnim < 13 ? kPrefix[weaponAnim] : "h2h";
    std::string key = "h:" + p;
    auto it = sets_.find(key);
    if (it != sets_.end()) return it->second;
    auto s = std::make_shared<CombatAnimSet>();
    s->idle = idle;
    const std::string dir = "meshes\\characters\\_male\\";
    const std::string loc = dir + "locomotion\\";
    auto cat = [&](const char* suffix) { return p + suffix; };
    s->aim = first(*this, *s, dir, {cat("aim.kf"), "h2haim.kf"});
    s->walk = first(*this, *s, loc, {cat("forward.kf"), "male\\mtforward.kf"});
    s->run = first(*this, *s, loc, {cat("fastforward.kf"), "male\\mtfastforward.kf"});
    if (p == "1hp" || p == "2hr" || p == "2ha" || p == "2hl" || p == "2hh")
        all(*this, *s, dir, {cat("attackright.kf"), cat("attackleft.kf"), cat("attack3.kf"), cat("attackloop.kf")}, s->attacks);
    else
        all(*this, *s, dir,
            {cat("attackright_a.kf"), cat("attackleft_a.kf"), cat("attackright.kf"), cat("attackleft.kf"),
             cat("attackrightdown_a.kf"), cat("attackleftdown_a.kf")},
            s->attacks);
    if (s->attacks.empty()) all(*this, *s, dir, {"h2hattackright_a.kf", "h2hattackleft_a.kf"}, s->attacks);
    // Recargas: A, B, C... en su sitio (el arma dice cuál); el diagnóstico solo cuenta las que hay
    for (char c = 'a'; c <= 'k'; ++c) {
        std::string path = dir + p + "reload" + c + ".kf";
        auto a = load(path);
        if (a) s->loaded.push_back(path);
        s->reloads.push_back(a);
    }
    while (!s->reloads.empty() && !s->reloads.back()) s->reloads.pop_back();
    if (s->reloads.empty() && p != "h2h" && p != "1hm" && p != "2hm") s->missing.push_back(dir + p + "reloada.kf");
    s->hit = first(*this, *s, dir, {"idleanims\\mt_hittorso.kf", "idleanims\\mt_hittorsob.kf"});
    {
        const char* parts[6] = {"torso", "head", "armleft", "armright", "legleft", "legright"};
        for (int i = 0; i < 6; ++i) s->hitPart[i] = first(*this, *s, dir, {std::string("idleanims\\mt_hit") + parts[i] + ".kf"});
    }
    if (p != "h2h") {
        s->equip = first(*this, *s, dir, {cat("equip.kf")});
        s->unequip = first(*this, *s, dir, {cat("unequip.kf")});
    }
    s->turnLeft = first(*this, *s, dir, {cat("turnleft.kf"), "h2hturnleft.kf"});
    s->turnRight = first(*this, *s, dir, {cat("turnright.kf"), "h2hturnright.kf"});
    s->left = first(*this, *s, loc, {cat("fastleft.kf"), cat("left.kf"), "male\\mtfastleft.kf"});
    s->right = first(*this, *s, loc, {cat("fastright.kf"), cat("right.kf"), "male\\mtfastright.kf"});
    s->back = first(*this, *s, loc, {cat("fastbackward.kf"), cat("backward.kf"), "male\\mtfastbackward.kf"});
    if (p == "1hm" || p == "2hm") {
        s->block = first(*this, *s, dir, {cat("blockidle.kf"), "1hmblockidle.kf"});
        s->blockHit = first(*this, *s, dir, {cat("blockhit.kf"), "1hmblockhit.kf"});
    }
    s->walkRest = first(*this, *s, loc, {"male\\mtforward.kf"});
    s->runRest = first(*this, *s, loc, {"male\\mtfastforward.kf"});
    // Morir: caer de espaldas o de bruces (las de levantarse, al revés). deathpose2 es de pie y no vale.
    all(*this, *s, dir, {"idleanims\\mt_knockdownfaceup.kf", "idleanims\\mt_knockdownfacedown.kf"}, s->deaths);
    s->deathReverse.assign(s->deaths.size(), true);
    if (s->deaths.empty()) {
        all(*this, *s, dir, {"idleanims\\deathpose1.kf"}, s->deaths);  // tumbado, sin caída
        s->deathReverse.assign(s->deaths.size(), false);
    }
    if (!s->walk) s->walk = s->run;
    if (!s->run) s->run = s->walk;
    if (s->walk) s->walkSpeed = rootSpeed(*s->walk);
    if (s->run) s->runSpeed = rootSpeed(*s->run);
    if (!s->walkRest) s->walkRest = s->walk;
    if (!s->runRest) s->runRest = s->run;
    if (s->walkRest) s->walkRestSpeed = rootSpeed(*s->walkRest);
    if (s->runRest) s->runRestSpeed = rootSpeed(*s->runRest);
    sets_[key] = s;
    return s;
}

void CombatAnimState::play(std::shared_ptr<const KfAnim> a, int clipId, bool loopIt, float rateIt, float fade,
                           bool restart) {
    // La misma otra vez: si ya había acabado (dos golpes iguales seguidos) vuelve a empezar; la de morir no
    if (!restart && a == cur && clipId == clip && loopIt == loop && (loop || clip == kClipDeath || !finished())) {
        rate = rateIt;
        return;
    }
    prev = cur;
    prevT = sampleTime();
    prevReverse_ = reverse;
    reverse = false;
    cur = a;
    clip = clipId;
    t = 0;
    loop = loopIt;
    hold = !loopIt;
    rate = rateIt;
    blend = prev && fade > 0 ? 0.0f : 1.0f;
    blendSpeed_ = fade > 0 ? 1.0f / fade : 1e6f;
}

void CombatAnimState::advance(float dt) {
    t += dt * rate;
    if (cur && cur->duration > 0) {
        if (loop) t = std::fmod(t, cur->duration);
        else t = std::min(t, cur->duration);
    }
    if (prev && prev->duration > 0) {
        prevT += prevReverse_ ? -dt : dt;
        prevT = std::clamp(std::fmod(prevT + prev->duration, prev->duration), 0.0f, prev->duration);
    }
    blend = std::min(1.0f, blend + dt * blendSpeed_);
    if (blend >= 1) prev.reset();
    if (flip >= 0 && flip < 1) flip = std::min(1.0f, flip + dt * 2.5f);
}

bool CombatAnimState::finished() const { return !loop && (!cur || t >= cur->duration - 1e-4f); }
float CombatAnimState::progress() const { return cur && cur->duration > 0 ? std::clamp(t / cur->duration, 0.0f, 1.0f) : 1.0f; }

namespace {
void nlerpQuat(const float* a, const float* b, float w, float* o) {
    float d = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
    float s = d < 0 ? -1.0f : 1.0f;
    float l = 0;
    for (int i = 0; i < 4; ++i) {
        o[i] = a[i] * (1 - w) + b[i] * s * w;
        l += o[i] * o[i];
    }
    l = std::sqrt(l);
    if (l > 1e-6f)
        for (int i = 0; i < 4; ++i) o[i] /= l;
}
}  // namespace

void blendKeys(const std::map<std::string, KfKey>& a, const std::map<std::string, KfKey>& b, float w,
               std::map<std::string, KfKey>& out) {
    out = a;
    for (const auto& [name, kb] : b) {
        auto it = out.find(name);
        if (it == out.end()) {
            out[name] = kb;  // solo la trae b: tal cual (pasa en huesos que el reposo no mueve)
            continue;
        }
        KfKey& k = it->second;
        if (kb.hasT) {
            if (k.hasT) for (int i = 0; i < 3; ++i) k.t[i] = k.t[i] * (1 - w) + kb.t[i] * w;
            else std::memcpy(k.t, kb.t, sizeof(k.t));
            k.hasT = true;
        }
        if (kb.hasR) {
            if (k.hasR) nlerpQuat(k.q, kb.q, w, k.q);
            else std::memcpy(k.q, kb.q, sizeof(k.q));
            k.hasR = true;
        }
        if (kb.hasS) {
            k.s = k.hasS ? k.s * (1 - w) + kb.s * w : kb.s;
            k.hasS = true;
        }
    }
}

void combatPose(const ActorRig& rig, CombatAnimState& st, std::vector<NifXform>& world) {
    std::map<std::string, KfKey> a, b, mix;
    auto sample = [](const std::shared_ptr<const KfAnim>& an, float t, std::map<std::string, KfKey>& out) {
        out.clear();
        if (an && an->duration > 0) an->sample(std::clamp(t, 0.0f, an->duration), out);
    };
    std::shared_ptr<const KfAnim> cur = st.cur ? st.cur : rig.anim;
    sample(cur, st.cur ? st.sampleTime() : 0.0f, b);
    const std::map<std::string, KfKey>* pose = &b;
    if (st.prev && st.blend < 1) {
        sample(st.prev, st.prevT, a);
        blendKeys(a, b, st.blend, mix);
        pose = &mix;
    }
    PoseFix fix = rig.fix;
    poseSkeleton(*rig.skeleton, *pose, world, &fix);

    // Muerto: que el cuerpo quede apoyado en el suelo (la pose de caída lleva la cadera a su altura). Se mide una vez
    // con el último fotograma y se aplica según avanza la caída.
    if (st.clip == kClipDeath && st.cur) {
        if (!st.deathFixed) {
            std::map<std::string, KfKey> last;
            st.cur->sample(st.reverse ? 0.0f : st.cur->duration, last);
            std::vector<NifXform> w;
            PoseFix f2 = rig.fix;
            poseSkeleton(*rig.skeleton, last, w, &f2);
            float lo = 1e9f;
            for (size_t i = 0; i < w.size(); ++i)
                if (rig.skeleton->nodes[i].name.rfind("Bip01", 0) == 0) lo = std::min(lo, w[i].t[2]);
            st.deathFix.dz = lo < 1e8f ? lo - 3.0f : 0.0f;
            st.deathFixed = true;
        }
        float k = st.progress();
        for (NifXform& x : world) x.t[2] -= st.deathFix.dz * k;
    }
    // Criatura sin animación de muerte: se da la vuelta sobre su eje largo y queda patas arriba
    if (st.flip >= 0) {
        float ang = 3.14159265f * std::min(st.flip, 1.0f) * (1.0f - 0.08f);  // casi del todo, un poco ladeada
        float c = std::cos(ang), s = std::sin(ang), h = st.flipHeight * 0.5f;
        NifXform rot;
        // Giro alrededor del eje Y (adelante) por el punto (0, 0, h)
        rot.r[0] = c; rot.r[2] = s;
        rot.r[6] = -s; rot.r[8] = c;
        for (NifXform& x : world) {
            x.t[2] -= h;
            x = rot * x;
            x.t[2] += h;
        }
    }
}

}  // namespace f3
