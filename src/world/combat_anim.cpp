#include "combat_anim.h"

#include <algorithm>
#include <cctype>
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

// Instante de la primera marca que empieza por eso (en minúsculas); -1 si no está
float markTime(const KfAnim& a, const char* prefix, std::string* rest = nullptr) {
    const size_t n = std::strlen(prefix);
    for (const auto& [t, k] : a.textKeys) {
        std::string l = k;
        for (char& c : l) c = char(std::tolower(uint8_t(c)));
        if (l.rfind(prefix, 0) != 0) continue;
        if (rest) *rest = k.substr(n);
        return t;
    }
    return -1;
}
// Hueso de la última marca "prn:" (las hay con "Bip01 R Hand  -at none" detrás) y el arma en el último fotograma
void readHold(const KfAnim* a, WeaponHold& h) {
    if (!a) return;
    std::string bone;
    for (const auto& [t, k] : a->textKeys) {
        if (k.size() < 4 || std::tolower(uint8_t(k[0])) != 'p' || std::tolower(uint8_t(k[1])) != 'r' ||
            std::tolower(uint8_t(k[2])) != 'n' || k[3] != ':')
            continue;
        bone = k.substr(4);
        bone = bone.substr(0, bone.find_first_of("\r\n"));
        bone = bone.substr(0, bone.find("  "));
        while (!bone.empty() && bone.front() == ' ') bone.erase(0, 1);
        while (!bone.empty() && bone.back() == ' ') bone.pop_back();
    }
    if (!bone.empty() && weaponTrack(*a, a->duration, h.local)) h.bone = bone;
}
}  // namespace

bool readWeaponHold(const KfAnim& equip, WeaponHold& out) {
    out.bone.clear();
    readHold(&equip, out);
    return !out.bone.empty();
}

std::string weaponEquipPath(const std::string& prefix) { return "meshes\\characters\\_male\\" + prefix + "equip.kf"; }

namespace {
// Nombre de la pista de una pieza que se mueve ("##BatonShaft" -> "##batonshaft"); vacío en los demás nodos
std::string partTrack(const NifNode& n) {
    if (n.name.rfind("##", 0) != 0) return {};
    std::string l = n.name;
    for (char& c : l) c = char(std::tolower(uint8_t(c)));
    return l;
}
}  // namespace

bool unfoldWeapon(const KfAnim& equip, NifModel& w) {
    std::map<std::string, KfKey> keys;
    equip.sample(equip.duration, keys);
    // Solo se deslizan: el giro no cambia, así que normales y tangentes valen como están
    std::vector<NifXform> world(w.nodes.size());
    bool any = false;
    for (size_t i = 0; i < w.nodes.size(); ++i) {
        const NifNode& n = w.nodes[i];
        NifXform local = n.local;
        if (const std::string t = partTrack(n); !t.empty())
            if (const auto it = keys.find(t); it != keys.end() && it->second.hasT) {
                std::memcpy(local.t, it->second.t, sizeof(local.t));
                any = true;
            }
        world[i] = n.parent >= 0 ? world[size_t(n.parent)] * local : local;
    }
    if (!any) return false;
    for (NifShape& sh : w.shapes) {
        if (sh.skinned || sh.parentNode < 0) continue;
        const NifXform move = world[size_t(sh.parentNode)] * w.nodes[size_t(sh.parentNode)].world.inverse();
        for (size_t v = 0; v + 2 < sh.positions.size(); v += 3) {
            float o[3];
            move.apply(&sh.positions[v], o);
            std::memcpy(&sh.positions[v], o, sizeof(o));
        }
    }
    for (size_t i = 0; i < w.nodes.size(); ++i) {
        w.nodes[i].world = world[i];
        const int p = w.nodes[i].parent;
        w.nodes[i].local = p >= 0 ? world[size_t(p)].inverse() * world[i] : world[i];
    }
    return true;
}

float unfoldTime(const KfAnim& a, const NifModel& w) {
    std::map<std::string, KfKey> from, to, k;
    a.sample(0, from), a.sample(a.duration, to);
    const auto apart = [](const KfKey& x, const KfKey& y) { return std::hypot(x.t[0] - y.t[0], x.t[1] - y.t[1], x.t[2] - y.t[2]); };
    for (const NifNode& n : w.nodes) {
        const std::string t = partTrack(n);
        if (t.empty() || !from.count(t) || !to.count(t) || !to[t].hasT || apart(from[t], to[t]) < 1) continue;
        for (float s = 0; s < a.duration; s += 1.0f / 60) {
            a.sample(s, k);
            if (apart(k[t], to[t]) <= apart(k[t], from[t])) return s;
        }
    }
    return -1;
}

const char* weaponAnimPrefix(int weaponAnim) {
    // Como en el juego: 1hp pistola, 1hm cuerpo a cuerpo con una mano...
    // Los rifles de energía (7) son 2hr: las piezas del rifle láser (##LR_*, ##MicrofusionCell) solo salen en esos .kf; con
    // 2hl, las del lanzamisiles, se lo ponían al hombro.
    static const char* kPrefix[] = {"h2h", "1hm", "2hm", "1hp", "1hp", "2hr", "2ha", "2hr", "2hh", "2hl", "1gt", "1lm", "1md"};
    return weaponAnim >= 0 && weaponAnim < 13 ? kPrefix[weaponAnim] : "h2h";
}

bool weaponTrack(const KfAnim& a, float t, NifXform& local) {
    if (std::none_of(a.tracks.begin(), a.tracks.end(), [](const KfTrack& k) { return k.node == "weapon"; })) return false;
    std::map<std::string, KfKey> keys;
    a.sample(std::clamp(t, 0.0f, a.duration), keys);
    auto it = keys.find("weapon");
    if (it == keys.end() || !it->second.hasT || !it->second.hasR) return false;
    // Un esqueleto de un solo nodo: así el giro sale de la misma cuenta que los demás huesos
    NifModel one;
    one.nodes.resize(1);
    one.nodes[0].name = "Weapon";
    std::vector<NifXform> w;
    poseSkeleton(one, {{"weapon", it->second}}, w);
    if (w.empty()) return false;
    local = w[0];
    return true;
}

std::shared_ptr<const CombatAnimSet> CombatAnimLibrary::creatureSet(const std::string& folder,
                                                                    std::shared_ptr<const KfAnim> idle) {
    std::string key = "c:" + folder;
    auto it = sets_.find(key);
    if (it != sets_.end()) return it->second;
    auto s = std::make_shared<CombatAnimSet>();
    s->creature = true;
    s->idle = idle;
    s->aim = first(*this, *s, folder, {"h2haim.kf", "mtidle.kf"});
    // Las de moverse suelen estar en la subcarpeta locomotion; solo unas pocas criaturas las tienen sueltas
    const auto moving = [&](std::vector<std::string> names) {
        std::vector<std::string> v;
        for (const std::string& n : names) v.push_back("locomotion\\" + n), v.push_back(n);
        return first(*this, *s, folder, v);
    };
    s->walk = moving({"mtforward.kf", "mtfastforward.kf"});
    s->run = moving({"mtfastforward.kf", "mtforward.kf"});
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
    s->turnLeft = moving({"mtturnleft.kf"});
    s->turnRight = moving({"mtturnright.kf"});
    s->left = moving({"mtfastleft.kf", "mtleft.kf"});
    s->right = moving({"mtfastright.kf", "mtright.kf"});
    s->back = moving({"mtfastbackward.kf", "mtbackward.kf"});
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

std::shared_ptr<const CombatAnimSet> CombatAnimLibrary::humanSet(int weaponAnim, std::shared_ptr<const KfAnim> idle, bool servo) {
    std::string p = weaponAnimPrefix(weaponAnim);
    std::string key = (servo ? "h:pa" : "h:") + p;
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
    if (p == "1gt") {
        all(*this, *s, dir, {"1gtattackthrow.kf"}, s->attacks);
        if (!s->attacks.empty()) s->releaseTime = std::max(0.0f, markTime(*s->attacks[0], "release"));
    } else if (p == "1hp" || p == "2hr" || p == "2ha" || p == "2hl" || p == "2hh")
        all(*this, *s, dir, {cat("attackright.kf"), cat("attackleft.kf"), cat("attack3.kf")}, s->attacks);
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
        std::vector<std::string> in{cat("equip.kf")}, out{cat("unequip.kf")};
        if (servo && load(dir + "pa" + p + "holster.kf"))
            in.insert(in.begin(), "pa" + in[0]), out.insert(out.begin(), "pa" + out[0]);
        s->equip = first(*this, *s, dir, in);
        s->unequip = first(*this, *s, dir, out);
    }
    {
        // Los puños americanos y el servopuño también (h2h: van siempre puestos, en Bip01 R ForeTwist), aunque a puñetazos
        // no se reproduzca lo de sacarlos
        std::shared_ptr<const KfAnim> eq = s->equip ? s->equip : load(dir + cat("equip.kf")), stow;
        if (servo) stow = load(dir + "pa" + p + "holster.kf");
        if (!stow) stow = load(dir + cat("holster.kf"));
        readHold(eq.get(), s->grip);
        readHold(stow.get(), s->holster);
        // Las pesadas no se cuelgan: se quedan en la mano. 2hhholster.kf las deja a 20 unidades de ella; *unequip.kf, bien
        if (s->unequip && !s->holster.bone.empty() && s->holster.bone == s->grip.bone) readHold(s->unequip.get(), s->holster);
        if (s->equip) s->attachTime = std::max(0.0f, markTime(*s->equip, "attach"));
        if (s->unequip) {
            s->detachTime = markTime(*s->unequip, "detach");
            if (s->detachTime < 0) s->detachTime = s->unequip->duration;
        }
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
    // Las pesadas tienen el suyo (ActStimpakSource y su hijo 3rdP2HHStimpak)
    s->aid = p == "2hh" ? first(*this, *s, dir, {"idleanims\\3rdp_2hh_stimpak.kf", "idleanims\\3rdp_specialidle_stempak.kf"})
                        : first(*this, *s, dir, {"idleanims\\3rdp_specialidle_stempak.kf"});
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
    // Muerte o levantarse: el cuerpo entero, sin capa de abajo
    if (clipId == kClipDeath || clipId == kClipGetUp) {
        base.reset();
        baseW = baseTarget = 0;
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
    // Pasa a primer plano la que iba debajo (acaba la recarga y sigue corriendo): sin perder el paso
    if (base && a == base && a->duration > 0) t = std::fmod(baseT, a->duration);
    // Una en bucle (moverse, reposo, cubrirse) ya mueve el cuerpo entero: la de abajo sobra
    if (loopIt) baseTarget = 0;
}

void CombatAnimState::setBase(std::shared_ptr<const KfAnim> a, float rateIt) {
    if (!a || a->duration <= 0) {
        baseTarget = 0;
        return;
    }
    if (a != base) {
        // Otra (cambia de dirección): sigue en el mismo punto del paso
        float ph = base && base->duration > 0 ? baseT / base->duration : 0.0f;
        if (!base) baseW = 0;
        base = a;
        baseT = ph * a->duration;
    }
    baseRate = rateIt;
    baseTarget = 1;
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
    if (base) {
        if (base->duration > 0) baseT = std::fmod(baseT + dt * baseRate, base->duration);
        const float step = dt * 6.0f;  // ~0.17 s en entrar o salir
        baseW = baseW < baseTarget ? std::min(baseTarget, baseW + step) : std::max(baseTarget, baseW - step);
        if (baseW <= 0 && baseTarget <= 0) base.reset();
    }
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

void layeredKeys(const std::vector<AnimLayer>& layers, std::map<std::string, KfKey>& out) {
    out.clear();
    struct Contrib { int prio; float w; KfKey k; };
    std::map<std::string, std::vector<Contrib>> bones;
    std::map<std::string, KfKey> s;
    for (const AnimLayer& l : layers) {
        if (!l.anim || l.w <= 1e-4f) continue;
        s.clear();
        l.anim->sample(l.anim->duration > 0 ? std::clamp(l.t, 0.0f, l.anim->duration) : 0.0f, s);
        for (auto& [name, k] : s) bones[name].push_back({k.prio, l.w, k});
    }
    for (auto& [name, cs] : bones) {
        std::stable_sort(cs.begin(), cs.end(), [](const Contrib& a, const Contrib& b) { return a.prio > b.prio; });
        KfKey o;
        o.prio = cs.front().prio;
        // Canal por canal (posición, giro, escala): de la prioridad más alta a la más baja hasta completar el peso
        for (int ch = 0; ch < 3; ++ch) {
            auto has = [ch](const KfKey& k) { return ch == 0 ? k.hasT : ch == 1 ? k.hasR : k.hasS; };
            float acc[4] = {0, 0, 0, 0}, taken = 0, remaining = 1;
            const float* ref = nullptr;  // giro de referencia para alinear los cuaterniones
            for (size_t i = 0; i < cs.size() && remaining > 1e-4f;) {
                size_t j = i;
                float gsum = 0;
                for (; j < cs.size() && cs[j].prio == cs[i].prio; ++j)
                    if (has(cs[j].k)) gsum += cs[j].w;
                if (gsum > 1e-5f) {
                    float share = std::min(remaining, gsum);
                    for (size_t m = i; m < j; ++m) {
                        if (!has(cs[m].k)) continue;
                        float w = cs[m].w / gsum * share;
                        const KfKey& k = cs[m].k;
                        if (ch == 0) for (int c = 0; c < 3; ++c) acc[c] += w * k.t[c];
                        else if (ch == 2) acc[0] += w * k.s;
                        else {
                            if (!ref) ref = k.q;
                            float d = ref[0] * k.q[0] + ref[1] * k.q[1] + ref[2] * k.q[2] + ref[3] * k.q[3];
                            float sg = d < 0 ? -1.0f : 1.0f;
                            for (int c = 0; c < 4; ++c) acc[c] += w * sg * k.q[c];
                        }
                    }
                    taken += share;
                    remaining -= share;
                }
                i = j;
            }
            if (taken <= 1e-5f) continue;
            if (ch == 0) {
                o.hasT = true;
                for (int c = 0; c < 3; ++c) o.t[c] = acc[c] / taken;
            } else if (ch == 2) {
                o.hasS = true;
                o.s = acc[0] / taken;
            } else {
                float l = std::sqrt(acc[0] * acc[0] + acc[1] * acc[1] + acc[2] * acc[2] + acc[3] * acc[3]);
                if (l <= 1e-6f) continue;
                o.hasR = true;
                for (int c = 0; c < 4; ++c) o.q[c] = acc[c] / l;
            }
        }
        if (o.hasT || o.hasR || o.hasS) out[name] = o;
    }
}

void combatPose(const ActorRig& rig, CombatAnimState& st, std::vector<NifXform>& world) {
    std::map<std::string, KfKey> pose;
    std::vector<AnimLayer> layers;
    const bool mixing = st.prev && st.blend < 1;
    if (st.cur) layers.push_back({st.cur.get(), st.sampleTime(), mixing ? st.blend : 1.0f});
    else if (rig.anim) layers.push_back({rig.anim.get(), 0.0f, 1.0f});
    if (mixing) layers.push_back({st.prev.get(), st.prevT, 1 - st.blend});
    if (st.base && st.baseW > 0) layers.push_back({st.base.get(), st.baseT, st.baseW});
    layeredKeys(layers, pose);
    PoseFix fix = rig.fix;
    poseSkeleton(*rig.skeleton, pose, world, &fix);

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
