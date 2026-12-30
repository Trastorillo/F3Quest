#include "face_anim.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>

#include "audio/decode.h"
#include "data/bsa.h"
#include "world/cell.h"
#include "world/facegen.h"

namespace f3 {
namespace {

uint32_t rd32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | (uint32_t(p[3]) << 24); }
float rdf(const uint8_t* p) {
    float f;
    std::memcpy(&f, p, 4);
    return f;
}

const char* const kNames[kFaceMorphs] = {
    "aah", "bigaah", "oh", "oohq", "ee", "eh", "bmp", "fv", "i", "w",
    "blinkleft", "blinkright", "browupleft", "browupright", "browinleft", "browinright",
    "happy", "squintleft", "squintright", "lookleft", "lookright", "lookup", "lookdown",
};

int morphIndex(const std::string& name) {
    std::string n = name;
    for (char& ch : n) ch = char(std::tolower(static_cast<unsigned char>(ch)));
    for (int i = 0; i < kFaceMorphs; ++i)
        if (n == kNames[i]) return i;
    return -1;
}

std::string triKey(const std::string& model) {
    std::string k = BsaArchive::normalize(model);
    if (k.rfind("meshes\\", 0) != 0) k = "meshes\\" + k;
    size_t dot = k.find_last_of('.');
    if (dot != std::string::npos && k.find('\\', dot) == std::string::npos) k.resize(dot);
    return k + ".tri";
}

// Los .tri leídos (por ruta; nullptr si no hay)
std::mutex triMu;
std::map<std::string, std::shared_ptr<const Tri>> triCache;

std::shared_ptr<const Tri> loadTri(const GameData& gd, const std::string& model) {
    std::string key = triKey(model);
    {
        std::lock_guard<std::mutex> lk(triMu);
        auto it = triCache.find(key);
        if (it != triCache.end()) return it->second;
    }
    std::shared_ptr<Tri> t;
    std::vector<uint8_t> bytes;
    if (gd.read(key, bytes)) {
        t = std::make_shared<Tri>();
        if (!t->load(bytes.data(), bytes.size())) t.reset();
    }
    std::lock_guard<std::mutex> lk(triMu);
    if (triCache.size() > 256) triCache.clear();
    triCache[key] = t;
    return t;
}

float smooth01(float x) {
    x = std::clamp(x, 0.0f, 1.0f);
    return x * x * (3 - 2 * x);
}

}  // namespace

const char* faceMorphName(int m) { return m >= 0 && m < kFaceMorphs ? kNames[m] : "?"; }

bool Tri::load(const uint8_t* data, size_t size) {
    if (size < 64 || std::memcmp(data, "FRTRI003", 8) != 0) return false;
    nv = rd32(data + 8);
    uint32_t nt = rd32(data + 12), nq = rd32(data + 16), nuv = rd32(data + 28), flags = rd32(data + 32);
    uint32_t nm = rd32(data + 36), nmod = rd32(data + 40);
    nmv = rd32(data + 44);
    if (nv > 100000 || nmv > 100000 || nt > 400000 || nq > 400000 || nuv > 400000 || nm > 1000 || nmod > 1000) return false;
    size_t o = 64;
    auto need = [&](size_t n) { return o + n <= size; };
    if (!need(size_t(nv + nmv) * 12)) return false;
    verts.resize(size_t(nv + nmv) * 3);
    for (size_t i = 0; i < verts.size(); ++i) verts[i] = rdf(data + o + i * 4);
    o += size_t(nv + nmv) * 12;
    o += size_t(nt) * 12 + size_t(nq) * 16;
    if (flags & 1) o += size_t(nuv) * 8 + size_t(nt) * 12 + size_t(nq) * 16;
    if (o > size) return false;
    for (uint32_t m = 0; m < nm; ++m) {
        if (!need(4)) return false;
        uint32_t len = rd32(data + o);
        o += 4;
        if (len > 256 || !need(len + 4 + size_t(nv) * 6)) return false;
        Morph mo;
        mo.name.assign(reinterpret_cast<const char*>(data + o), strnlen(reinterpret_cast<const char*>(data + o), len));
        o += len;
        mo.scale = rdf(data + o);
        o += 4;
        mo.d.resize(size_t(nv) * 3);
        std::memcpy(mo.d.data(), data + o, size_t(nv) * 6);
        o += size_t(nv) * 6;
        morphs.push_back(std::move(mo));
    }
    uint32_t next = 0;
    for (uint32_t m = 0; m < nmod; ++m) {
        if (!need(4)) return false;
        uint32_t len = rd32(data + o);
        o += 4;
        if (len > 256 || !need(len + 4)) return false;
        Modifier mo;
        mo.name.assign(reinterpret_cast<const char*>(data + o), strnlen(reinterpret_cast<const char*>(data + o), len));
        o += len;
        uint32_t n = rd32(data + o);
        o += 4;
        if (!need(size_t(n) * 4)) return false;
        for (uint32_t i = 0; i < n; ++i) mo.idx.push_back(rd32(data + o + i * 4));
        o += size_t(n) * 4;
        mo.first = next;
        next += n;
        mods.push_back(std::move(mo));
    }
    return next <= nmv;
}

bool FaceShapeRig::empty() const {
    for (int m = 0; m < kFaceMorphs; ++m)
        if (!idx[m].empty()) return false;
    return true;
}

bool faceMorphsFor(const GameData& gd, const std::string& model, uint32_t nv, const Egm* egm, const FaceGenCoords* c,
                   FaceShapeRig& out) {
    auto tri = loadTri(gd, model);
    if (!tri || tri->nv != nv || nv == 0) return false;
    for (int m = 0; m < kFaceMorphs; ++m) { out.idx[m].clear(); out.d[m].clear(); }
    // Diferenciales: escala · delta, solo los vértices que se mueven
    for (const Tri::Morph& mo : tri->morphs) {
        int k = morphIndex(mo.name);
        if (k < 0 || !out.idx[k].empty()) continue;
        for (uint32_t v = 0; v < nv; ++v) {
            const int16_t* d = &mo.d[size_t(v) * 3];
            if (!d[0] && !d[1] && !d[2]) continue;
            out.idx[k].push_back(v);
            for (int a = 0; a < 3; ++a) out.d[k].push_back(mo.scale * float(d[a]));
        }
    }
    // Modificadores: destino absoluto. Con la cara aplicada, el destino también se deforma (el EGM trae primero
    // los vértices del .tri y después los de modificador, en el mismo orden).
    std::vector<float> fg;
    if (egm && c && egm->nv == tri->nv + tri->nmv) {
        fg.assign(size_t(egm->nv) * 3, 0.0f);
        egm->apply(*c, fg.data(), egm->nv);
    }
    for (const Tri::Modifier& mo : tri->mods) {
        int k = morphIndex(mo.name);
        if (k < 0 || !out.idx[k].empty()) continue;
        for (size_t i = 0; i < mo.idx.size(); ++i) {
            uint32_t v = mo.idx[i], t = nv + mo.first + uint32_t(i);
            if (v >= nv || t >= nv + tri->nmv) continue;
            out.idx[k].push_back(v);
            for (int a = 0; a < 3; ++a) {
                float from = tri->verts[size_t(v) * 3 + a] + (fg.empty() ? 0.0f : fg[size_t(v) * 3 + a]);
                float to = tri->verts[size_t(t) * 3 + a] + (fg.empty() ? 0.0f : fg[size_t(t) * 3 + a]);
                out.d[k].push_back(to - from);
            }
        }
    }
    return !out.empty();
}

// ------------------------------------------------------------------ registro

FaceRigs& FaceRigs::get() {
    static FaceRigs r;
    return r;
}

void FaceRigs::put(const std::string& key, std::shared_ptr<const FaceRig> rig) {
    std::lock_guard<std::mutex> lk(mu_);
    rigs_[key] = {std::move(rig), ++clock_};
    // No crece sin fin al cambiar de celda. Fuera los que hace más que no se usan: tirarlos todos dejaba con la cara quieta a
    // los que seguían delante, que ya no se vuelven a montar
    if (rigs_.size() <= 512) return;
    std::vector<uint64_t> age;
    for (const auto& [k, e] : rigs_) age.push_back(e.used);
    std::nth_element(age.begin(), age.begin() + 128, age.end());
    const uint64_t old = age[128];
    for (auto it = rigs_.begin(); it != rigs_.end();) it = it->second.used < old ? rigs_.erase(it) : std::next(it);
}

std::shared_ptr<const FaceRig> FaceRigs::find(const std::string& key) const {
    std::lock_guard<std::mutex> lk(mu_);
    auto it = rigs_.find(key);
    if (it == rigs_.end()) return nullptr;
    it->second.used = ++clock_;
    return it->second.rig;
}

void FaceRigs::clear() {
    std::lock_guard<std::mutex> lk(mu_);
    rigs_.clear();
}

// ------------------------------------------------------------------ animación

FaceAnimator& FaceAnimator::get() {
    static FaceAnimator a;
    return a;
}

float FaceAnimator::rnd() {
    seed_ = seed_ * 1664525u + 1013904223u;
    return float(seed_ >> 8) / float(1u << 24);
}

void FaceAnimator::envelope(const audio::Pcm& pcm, std::vector<float>& open, std::vector<float>& hiss) {
    open.clear();
    hiss.clear();
    if (pcm.rate <= 0 || pcm.channels <= 0) return;
    size_t frames = pcm.frames(), win = size_t(float(pcm.rate) * kFrame);
    if (win == 0) return;
    std::vector<float> rms, zcr;
    for (size_t f0 = 0; f0 < frames; f0 += win) {
        size_t f1 = std::min(frames, f0 + win);
        double e = 0;
        int cross = 0;
        float prev = 0;
        for (size_t f = f0; f < f1; ++f) {
            float s = pcm.samples[f * size_t(pcm.channels)] / 32768.0f;
            e += double(s) * s;
            if ((s >= 0) != (prev >= 0)) ++cross;
            prev = s;
        }
        size_t n = f1 - f0;
        rms.push_back(n ? float(std::sqrt(e / double(n))) : 0.0f);
        zcr.push_back(n ? float(cross) / float(n) : 0.0f);
    }
    // Normaliza con el percentil 90 (las voces del juego vienen a volúmenes muy distintos)
    std::vector<float> sorted = rms;
    std::sort(sorted.begin(), sorted.end());
    float ref = sorted.empty() ? 0.0f : sorted[size_t(float(sorted.size() - 1) * 0.9f)];
    if (ref < 1e-4f) ref = 1e-4f;
    float o = 0;
    for (size_t i = 0; i < rms.size(); ++i) {
        float target = smooth01((rms[i] / ref - 0.12f) / 0.88f);
        // Abre deprisa y cierra algo más despacio, como una boca
        o += (target - o) * (target > o ? 0.75f : 0.45f);
        open.push_back(o);
        // Mucho cruce por cero = s, f, ch: boca más estirada y menos abierta
        hiss.push_back(std::clamp((zcr[i] - 0.06f) / 0.18f, 0.0f, 1.0f));
    }
}

void FaceAnimator::speak(uint32_t ref, const audio::Pcm& pcm) {
    Speech s;
    envelope(pcm, s.open, s.hiss);
    std::lock_guard<std::mutex> lk(mu_);
    if (s.open.empty()) speech_.erase(ref);
    else speech_[ref] = std::move(s);
}

void FaceAnimator::stopSpeaking(uint32_t ref) {
    std::lock_guard<std::mutex> lk(mu_);
    speech_.erase(ref);
}

void FaceAnimator::update(float dt) {
    std::lock_guard<std::mutex> lk(mu_);
    time_ += dt;
    for (auto it = speech_.begin(); it != speech_.end();) {
        it->second.t += dt;
        if (it->second.t > float(it->second.open.size()) * kFrame + 0.3f) it = speech_.erase(it);
        else ++it;
    }
    for (auto& [ref, id] : idle_) {
        if (id.blinkT >= 0) {
            id.blinkT += dt;
            if (id.blinkT > 0.18f) id.blinkT = -1;
        } else if ((id.blinkIn -= dt) <= 0) {
            id.blinkT = 0;
            id.blinkIn = 1.5f + rnd() * 4.5f;
            if (rnd() < 0.15f) id.blinkIn = 0.3f;  // a veces, dos seguidos
        }
        // La mirada salta de vez en cuando a otro sitio cercano
        if ((id.lookIn -= dt) <= 0) {
            id.lookIn = 0.8f + rnd() * 2.5f;
            id.lookToX = (rnd() - 0.5f) * 0.5f;
            id.lookToY = (rnd() - 0.5f) * 0.3f;
        }
        float k = std::min(1.0f, dt * 18.0f);
        id.lookX += (id.lookToX - id.lookX) * k;
        id.lookY += (id.lookToY - id.lookY) * k;
    }
}

bool FaceAnimator::speaking(uint32_t ref) const {
    std::lock_guard<std::mutex> lk(mu_);
    return speech_.count(ref) != 0;
}

bool FaceAnimator::weights(uint32_t ref, float w[kFaceMorphs]) {
    std::lock_guard<std::mutex> lk(mu_);
    std::fill(w, w + kFaceMorphs, 0.0f);
    if (idle_.size() > 400) idle_.clear();  // celdas viejas; antes de coger el suyo, que si no se borraba en uso
    auto [it, fresh] = idle_.try_emplace(ref);
    Idle& id = it->second;
    if (fresh) {
        id.phase = rnd() * 100.0f;
        id.blinkIn = 0.5f + rnd() * 4.0f;
    }
    // Parpadeo: cierra en 0.07 s y abre en 0.11 s
    if (id.blinkT >= 0) {
        float b = id.blinkT < 0.07f ? id.blinkT / 0.07f : 1.0f - (id.blinkT - 0.07f) / 0.11f;
        w[kFmBlinkLeft] = w[kFmBlinkRight] = std::clamp(b, 0.0f, 1.0f);
    }
    // Reposo: cejas y algo de sonrisa que van y vienen despacio
    float t = time_ + id.phase;
    float brow = 0.5f + 0.5f * std::sin(t * 0.37f) * std::sin(t * 0.13f + 1.0f);
    w[kFmBrowUpLeft] = w[kFmBrowUpRight] = 0.12f * brow;
    w[kFmBrowInLeft] = w[kFmBrowInRight] = 0.08f * (1 - brow);
    w[kFmHappy] = 0.06f + 0.06f * std::sin(t * 0.21f);
    w[kFmLookLeft] = std::max(0.0f, id.lookX);
    w[kFmLookRight] = std::max(0.0f, -id.lookX);
    w[kFmLookUp] = std::max(0.0f, id.lookY);
    w[kFmLookDown] = std::max(0.0f, -id.lookY);
    auto sp = speech_.find(ref);
    if (sp == speech_.end()) return false;
    const Speech& s = sp->second;
    float pos = s.t / kFrame;
    size_t i = size_t(pos);
    float f = pos - float(i);
    auto at = [](const std::vector<float>& v, size_t k) { return k < v.size() ? v[k] : 0.0f; };
    float open = at(s.open, i) * (1 - f) + at(s.open, i + 1) * f;
    float hiss = at(s.hiss, i) * (1 - f) + at(s.hiss, i + 1) * f;
    // Vocal según el siseo: abierta (Aah/Oh) o estirada (Ee/I); con el sonido muy bajo, los labios juntos (BMP)
    float wave = 0.5f + 0.5f * std::sin(s.t * 7.3f);  // alterna redondeada y abierta para que no sea monótono
    w[kFmAah] = open * (1 - hiss) * (0.55f + 0.25f * wave);
    w[kFmBigAah] = std::max(0.0f, open - 0.75f) * 1.6f * (1 - hiss);
    w[kFmOh] = open * (1 - hiss) * 0.35f * (1 - wave);
    w[kFmEh] = open * 0.25f;
    w[kFmEe] = open * hiss * 0.6f;
    w[kFmI] = open * hiss * 0.3f;
    w[kFmFV] = hiss * (1 - open) * 0.3f;
    w[kFmBMP] = open < 0.08f && s.t > 0.1f ? 0.25f : 0.0f;
    w[kFmBrowUpLeft] += open * 0.15f;
    w[kFmBrowUpRight] += open * 0.15f;
    return true;
}

}  // namespace f3
