#include "face_editor.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <mutex>
#include <utility>

#include "data/esm.h"
#include "world/cell.h"

namespace f3 {
namespace {

// Nombre de un color de pelo según su tono (RGB 0-255)
std::string toneName(const float c[3]) {
    float r = c[0] * 255, g = c[1] * 255, b = c[2] * 255;
    float mx = std::max({r, g, b}), mn = std::min({r, g, b});
    float sat = mx > 0 ? (mx - mn) / mx : 0;
    if (mx < 30) return "Black";
    if (sat < 0.14f) return mx < 70 ? "Soft Black" : mx < 130 ? "Dark Gray" : mx < 190 ? "Gray" : "White";
    if (r > g * 1.45f && r - b > 50 && mx >= 90) return mx < 110 ? "Mahogany" : mx < 170 ? "Red" : "Copper";
    if (mx < 55) return "Darkest Brown";
    if (mx < 90) return "Dark Brown";
    if (mx < 130) return "Brown";
    if (mx < 175) return "Light Brown";
    if (mx < 210) return "Dark Blonde";
    return "Blonde";
}

// Normal(0, 1) con una semilla fija (Box-Muller sobre un generador lineal)
struct Rng {
    uint64_t s;
    float uniform() {
        s = s * 6364136223846793005ull + 1442695040888963407ull;
        return (float((s >> 40) & 0xFFFFFF) + 0.5f) / 16777216.0f;
    }
    float normal() {
        float u = uniform(), v = uniform();
        return std::sqrt(-2.0f * std::log(u)) * std::cos(6.2831853f * v);
    }
};

}  // namespace

const std::vector<HairTone>& hairTones(const EsmFile& esm) {
    static std::mutex mu;
    static const EsmFile* forEsm = nullptr;
    static std::vector<HairTone> tones;
    std::lock_guard<std::mutex> lk(mu);
    if (forEsm == &esm && !tones.empty()) return tones;
    forEsm = &esm;
    tones.clear();
    tones.push_back({"Natural", {1, 1, 1}, 0});
    // HCLR de todos los NPC_, agrupados: cada color se suma al grupo más parecido (distancia < 30 en 0-255) o
    // abre uno nuevo; se quedan los 20 grupos con más NPC
    struct Group { double sum[3] = {0, 0, 0}; int n = 0; float c[3] = {0, 0, 0}; };
    std::vector<Group> groups;
    for (const Record& r : esm.records()) {
        if (r.type != fourcc("NPC_")) continue;
        std::vector<SubRecord> subs;
        std::vector<uint8_t> scratch;
        if (!esm.subRecords(r, subs, scratch)) continue;
        for (const SubRecord& s : subs) {
            if (s.type != fourcc("HCLR") || s.size < 3) continue;
            float c[3] = {float(s.data[0]), float(s.data[1]), float(s.data[2])};
            Group* best = nullptr;
            float bestD = 30 * 30;
            for (Group& g : groups) {
                float d = 0;
                for (int k = 0; k < 3; ++k) d += (g.c[k] - c[k]) * (g.c[k] - c[k]);
                if (d < bestD) { bestD = d; best = &g; }
            }
            if (!best) { groups.emplace_back(); best = &groups.back(); }
            best->n++;
            for (int k = 0; k < 3; ++k) {
                best->sum[k] += c[k];
                best->c[k] = float(best->sum[k] / best->n);
            }
            break;
        }
    }
    std::sort(groups.begin(), groups.end(), [](const Group& a, const Group& b) { return a.n > b.n; });
    if (groups.size() > 20) groups.resize(20);
    auto lum = [](const Group& g) { return 0.3f * g.c[0] + 0.59f * g.c[1] + 0.11f * g.c[2]; };
    std::sort(groups.begin(), groups.end(), [&](const Group& a, const Group& b) { return lum(a) < lum(b); });
    std::map<std::string, int> seen;
    for (const Group& g : groups) {
        HairTone t;
        for (int k = 0; k < 3; ++k) t.rgb[k] = g.c[k] / 255.0f;
        t.npcs = g.n;
        t.name = toneName(t.rgb);
        if (int n = ++seen[t.name]; n > 1) t.name += " " + std::to_string(n);
        tones.push_back(t);
    }
    return tones;
}

FaceEditor::FaceEditor(const EsmFile& esm, const GameData& gd) : esm_(esm), gd_(gd) {
    ctl_ = FaceGenLibrary::get().controls(gd_);
    races_ = playableRaces(esm_);
    beards_ = playableBeards(esm_);
    hairTones(esm_);
    buildRows();
}

uint32_t FaceEditor::beard() const {
    for (uint32_t h : look_.headParts)
        if (isBeard(esm_, h)) return h;
    return 0;
}

void FaceEditor::setBeard(uint32_t hdpt) {
    auto& v = look_.headParts;
    v.erase(std::remove_if(v.begin(), v.end(), [&](uint32_t h) { return isBeard(esm_, h); }), v.end());
    if (hdpt) v.push_back(hdpt);
}

int FaceEditor::nearestHairColor() const {
    if (!look_.hasHairColor) return 0;
    const auto& tones = hairTones(esm_);
    int best = 0;
    float bestD = 1e9f;
    for (size_t i = 1; i < tones.size(); ++i) {
        float d = 0;
        for (int k = 0; k < 3; ++k) d += (tones[i].rgb[k] - look_.hairColor[k]) * (tones[i].rgb[k] - look_.hairColor[k]);
        if (d < bestD) { bestD = d; best = int(i); }
    }
    return best;
}

void FaceEditor::buildRows() {
    rows_.clear();
    rows_.push_back({Kind::kHeader, -1, "CHARACTER"});
    rows_.push_back({Kind::kRace, -1, "Race"});
    rows_.push_back({Kind::kSex, -1, "Sex"});
    rows_.push_back({Kind::kPreset, -1, "Face"});
    rows_.push_back({Kind::kHair, -1, "Hair"});
    rows_.push_back({Kind::kHairColor, -1, "Hair Color"});
    rows_.push_back({Kind::kBeard, -1, "Facial Hair"});
    rows_.push_back({Kind::kEyes, -1, "Eyes"});
    rows_.push_back({Kind::kDone, -1, "Done"});
    if (!ctl_) return;
    rows_.push_back({Kind::kHeader, -1, "FACE SHAPE"});
    for (size_t i = 0; i < ctl_->gs.size(); ++i) rows_.push_back({Kind::kGeoSym, int(i), ctl_->gs[i].name});
    rows_.push_back({Kind::kHeader, -1, "TONE AND DETAILS"});
    for (size_t i = 0; i < ctl_->ts.size(); ++i) rows_.push_back({Kind::kTexSym, int(i), ctl_->ts[i].name});
    rows_.push_back({Kind::kHeader, -1, "ASYMMETRY"});
    for (size_t i = 0; i < ctl_->ga.size(); ++i) rows_.push_back({Kind::kGeoAsym, int(i), ctl_->ga[i].name});
    rows_.push_back({Kind::kDone, -1, "Done"});
}

void FaceEditor::begin(const ActorLook& look) {
    look_ = look;
    if (!look_.race && !races_.empty()) look_.race = races_.front();
    if (!look_.hasFace) resetFace();
    addRaceTone(esm_, look_);
    fixHairAndEyes();
    // El color que ya lleva (no se pierde al abrir el editor): el de la paleta más parecido, para moverse desde ahí
    hairColor_ = nearestHairColor();
    preset_ = 0;
    sel_ = 1;
    ++rev_;
}

std::string FaceEditor::nameOf(uint32_t form) const {
    const Record* r = form ? esm_.byFormId(form) : nullptr;
    if (!r) return "-";
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (esm_.subRecords(*r, subs, scratch))
        for (const SubRecord& s : subs)
            if (s.type == fourcc("FULL") && s.size > 1)
                return std::string(reinterpret_cast<const char*>(s.data), strnlen(reinterpret_cast<const char*>(s.data), s.size));
    return esm_.editorId(*r);
}

std::vector<uint32_t> FaceEditor::hairsFor() const {
    std::vector<uint32_t> out;
    RaceInfo ri;
    if (!readRace(esm_, look_.race, ri)) return out;
    for (uint32_t h : ri.hairs) {
        const Record* r = esm_.byFormId(h);
        std::vector<SubRecord> subs;
        std::vector<uint8_t> scratch;
        if (!r || !esm_.subRecords(*r, subs, scratch)) continue;
        uint8_t f = 0;
        for (const SubRecord& s : subs)
            if (s.type == fourcc("DATA") && s.size >= 1) f = s.data[0];
        if (!(f & 1)) continue;                          // no jugable
        if (f & (look_.female ? 0x4 : 0x2)) continue;   // no es para este sexo
        out.push_back(h);
    }
    return out;
}

void FaceEditor::resetFace() {
    RaceInfo ri;
    look_.face = FaceGenCoords();
    if (readRace(esm_, look_.race, ri) && ri.hasFace[look_.female ? 1 : 0]) look_.face = ri.face[look_.female ? 1 : 0];
    look_.hasFace = look_.withRace = true;
}

void FaceEditor::fixHairAndEyes() {
    std::vector<uint32_t> hairs = hairsFor();
    if (!hairs.empty() && std::find(hairs.begin(), hairs.end(), look_.hair) == hairs.end()) look_.hair = hairs.front();
    RaceInfo ri;
    if (readRace(esm_, look_.race, ri) && !ri.eyes.empty() &&
        std::find(ri.eyes.begin(), ri.eyes.end(), look_.eyes) == ri.eyes.end())
        look_.eyes = ri.eyes.front();
}

std::string FaceEditor::valueText(size_t row) const {
    if (row >= rows_.size()) return "";
    const Row& r = rows_[row];
    char buf[48];
    switch (r.kind) {
        case Kind::kRace: return nameOf(look_.race);
        case Kind::kSex: return look_.female ? "Female" : "Male";
        case Kind::kPreset:
            if (preset_ == 0) return "Race Average";
            std::snprintf(buf, sizeof(buf), "Random %d", preset_);
            return buf;
        case Kind::kHair: return nameOf(look_.hair);
        case Kind::kHairColor: {
            const auto& tones = hairTones(esm_);
            if (hairColor_ <= 0 || size_t(hairColor_) >= tones.size()) return look_.hasHairColor ? "Own" : "Natural";
            return tones[size_t(hairColor_)].name;
        }
        case Kind::kBeard: {
            if (look_.female) return "-";
            uint32_t b = beard();
            return b ? nameOf(b) : "None";
        }
        case Kind::kEyes: return nameOf(look_.eyes);
        case Kind::kGeoSym:
        case Kind::kGeoAsym:
        case Kind::kTexSym: {
            if (!ctl_) return "";
            const auto& list = r.kind == Kind::kGeoSym ? ctl_->gs : r.kind == Kind::kGeoAsym ? ctl_->ga : ctl_->ts;
            const float* coords = r.kind == Kind::kGeoSym ? look_.face.gs : r.kind == Kind::kGeoAsym ? look_.face.ga : look_.face.ts;
            std::snprintf(buf, sizeof(buf), "%+.2f", FaceGenControls::value(list[size_t(r.control)], coords));
            return buf;
        }
        default: return "";
    }
}

void FaceEditor::move(int dRow) {
    if (rows_.empty() || dRow == 0) return;
    int n = int(rows_.size());
    int s = sel_;
    for (int tries = 0; tries < n; ++tries) {
        s = (s + (dRow > 0 ? 1 : -1) + n) % n;
        if (rows_[size_t(s)].kind != Kind::kHeader) break;
    }
    sel_ = s;
}

template <class T>
static uint32_t cycle(const std::vector<T>& list, uint32_t cur, int dir) {
    if (list.empty()) return cur;
    auto it = std::find(list.begin(), list.end(), cur);
    int i = it == list.end() ? 0 : int(it - list.begin()) + dir;
    int n = int(list.size());
    return list[size_t((i % n + n) % n)];
}

bool FaceEditor::change(int dir) {
    if (sel_ < 0 || size_t(sel_) >= rows_.size() || dir == 0) return false;
    const Row& r = rows_[size_t(sel_)];
    switch (r.kind) {
        case Kind::kRace: {
            uint32_t next = cycle(races_, look_.race, dir);
            if (next == look_.race) return false;
            look_.race = next;
            resetFace();
            preset_ = 0;
            fixHairAndEyes();
            break;
        }
        case Kind::kSex:
            look_.female = !look_.female;
            if (look_.female) setBeard(0);
            swapSexParts(esm_, look_.headParts, look_.female);  // cejas de hombre <-> de mujer
            resetFace();
            preset_ = 0;
            fixHairAndEyes();
            break;
        case Kind::kPreset: {
            preset_ = std::max(0, preset_ + dir);
            resetFace();
            if (preset_ > 0) {
                // Al azar alrededor de la media de la raza: FaceGen mide en desviaciones típicas
                Rng g{uint64_t(preset_) * 0x9E3779B97F4A7C15ull + look_.race};
                for (float& v : look_.face.gs) v += 0.8f * g.normal();
                for (float& v : look_.face.ga) v += 0.25f * g.normal();
                for (float& v : look_.face.ts) v += 0.6f * g.normal();
            }
            break;
        }
        case Kind::kHair: {
            uint32_t next = cycle(hairsFor(), look_.hair, dir);
            if (next == look_.hair) return false;
            look_.hair = next;
            break;
        }
        case Kind::kHairColor: {
            const auto& tones = hairTones(esm_);
            int n = int(tones.size());
            hairColor_ = ((hairColor_ + dir) % n + n) % n;
            look_.hasHairColor = hairColor_ != 0;
            std::memcpy(look_.hairColor, tones[size_t(hairColor_)].rgb, sizeof(look_.hairColor));
            break;
        }
        case Kind::kBeard: {
            if (look_.female || beards_.empty()) return false;
            // Ninguna y después las del juego, en orden
            std::vector<uint32_t> opts{0};
            opts.insert(opts.end(), beards_.begin(), beards_.end());
            uint32_t next = cycle(opts, beard(), dir);
            if (next == beard()) return false;
            setBeard(next);
            break;
        }
        case Kind::kEyes: {
            RaceInfo ri;
            if (!readRace(esm_, look_.race, ri)) return false;
            uint32_t next = cycle(ri.eyes, look_.eyes, dir);
            if (next == look_.eyes) return false;
            look_.eyes = next;
            break;
        }
        case Kind::kGeoSym:
        case Kind::kGeoAsym:
        case Kind::kTexSym: {
            if (!ctl_) return false;
            const auto& list = r.kind == Kind::kGeoSym ? ctl_->gs : r.kind == Kind::kGeoAsym ? ctl_->ga : ctl_->ts;
            float* coords = r.kind == Kind::kGeoSym ? look_.face.gs : r.kind == Kind::kGeoAsym ? look_.face.ga : look_.face.ts;
            const FaceGenControl& c = list[size_t(r.control)];
            float v = FaceGenControls::value(c, coords) + 0.25f * float(dir);
            FaceGenControls::set(c, coords, std::clamp(v, -5.0f, 5.0f));
            break;
        }
        default: return false;
    }
    look_.hasFace = true;
    ++rev_;
    return true;
}

bool FaceEditor::accept() {
    if (sel_ < 0 || size_t(sel_) >= rows_.size()) return false;
    Kind k = rows_[size_t(sel_)].kind;
    if (k == Kind::kDone) return true;
    if (k == Kind::kPreset) {
        // Otra cara al azar
        change(+1);
    }
    return false;
}

bool RaceMenuAuto::open(GameMenu menu, int arg, std::function<void()> done) {
    (void)arg;
    if (menu != GameMenu::kRace) return false;
    FaceState& fs = FaceState::get();
    fs.ensurePlayer(esm_);
    ActorLook l;
    if (fs.playerLook(l)) {
        FaceEditor ed(esm_, gd_);
        ed.begin(l);
        if (preset_ > 0) {
            for (int i = 0; i < 64 && ed.rows()[size_t(ed.selected())].kind != FaceEditor::Kind::kPreset; ++i) ed.move(+1);
            for (int i = 0; i < preset_; ++i) ed.change(+1);
        }
        fs.setPlayerLook(ed.look());
        if (log) log("  (caras) editor de cara: " + describeLook(esm_, ed.look()));
    }
    if (hold > 0 && done) {
        left_ = hold;
        done_ = std::move(done);
    } else if (done) done();
    return true;
}

}  // namespace f3
