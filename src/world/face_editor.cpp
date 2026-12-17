#include "face_editor.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "data/esm.h"
#include "world/cell.h"

namespace f3 {
namespace {

struct HairColor {
    const char* name;
    float rgb[3];
};
const HairColor kHairColors[] = {
    {"Natural", {1.0f, 1.0f, 1.0f}},       {"Negro", {0.10f, 0.09f, 0.08f}},
    {"Castano oscuro", {0.22f, 0.15f, 0.10f}}, {"Castano", {0.38f, 0.25f, 0.15f}},
    {"Castano claro", {0.55f, 0.40f, 0.26f}},  {"Rubio oscuro", {0.70f, 0.56f, 0.36f}},
    {"Rubio", {0.86f, 0.74f, 0.50f}},      {"Pelirrojo", {0.58f, 0.24f, 0.10f}},
    {"Cobrizo", {0.72f, 0.38f, 0.18f}},    {"Gris", {0.55f, 0.55f, 0.55f}},
    {"Blanco", {0.85f, 0.85f, 0.82f}},
};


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

int hairColorCount() { return int(sizeof(kHairColors) / sizeof(kHairColors[0])); }

void hairColor(int i, float out[3], const char** name) {
    i = std::clamp(i, 0, hairColorCount() - 1);
    std::memcpy(out, kHairColors[i].rgb, sizeof(float) * 3);
    if (name) *name = kHairColors[i].name;
}

FaceEditor::FaceEditor(const EsmFile& esm, const GameData& gd) : esm_(esm), gd_(gd) {
    ctl_ = FaceGenLibrary::get().controls(gd_);
    races_ = playableRaces(esm_);
    buildRows();
}

void FaceEditor::buildRows() {
    rows_.clear();
    rows_.push_back({Kind::kHeader, -1, "PERSONAJE"});
    rows_.push_back({Kind::kRace, -1, "Raza"});
    rows_.push_back({Kind::kSex, -1, "Sexo"});
    rows_.push_back({Kind::kPreset, -1, "Cara"});
    rows_.push_back({Kind::kHair, -1, "Pelo"});
    rows_.push_back({Kind::kHairColor, -1, "Color del pelo"});
    rows_.push_back({Kind::kEyes, -1, "Ojos"});
    rows_.push_back({Kind::kDone, -1, "Hecho"});
    if (!ctl_) return;
    rows_.push_back({Kind::kHeader, -1, "FORMA DE LA CARA"});
    for (size_t i = 0; i < ctl_->gs.size(); ++i) rows_.push_back({Kind::kGeoSym, int(i), ctl_->gs[i].name});
    rows_.push_back({Kind::kHeader, -1, "TONO Y DETALLES"});
    for (size_t i = 0; i < ctl_->ts.size(); ++i) rows_.push_back({Kind::kTexSym, int(i), ctl_->ts[i].name});
    rows_.push_back({Kind::kHeader, -1, "ASIMETRIA"});
    for (size_t i = 0; i < ctl_->ga.size(); ++i) rows_.push_back({Kind::kGeoAsym, int(i), ctl_->ga[i].name});
    rows_.push_back({Kind::kDone, -1, "Hecho"});
}

void FaceEditor::begin(const ActorLook& look) {
    look_ = look;
    if (!look_.race && !races_.empty()) look_.race = races_.front();
    if (!look_.hasFace) resetFace();
    fixHairAndEyes();
    hairColor_ = 0;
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
    look_.hasFace = true;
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
        case Kind::kSex: return look_.female ? "Mujer" : "Hombre";
        case Kind::kPreset:
            if (preset_ == 0) return "Media de la raza";
            std::snprintf(buf, sizeof(buf), "Al azar %d", preset_);
            return buf;
        case Kind::kHair: return nameOf(look_.hair);
        case Kind::kHairColor: {
            const char* n = "";
            float c[3];
            hairColor(hairColor_, c, &n);
            return n;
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
            int n = hairColorCount();
            hairColor_ = ((hairColor_ + dir) % n + n) % n;
            look_.hasHairColor = hairColor_ != 0;
            hairColor(hairColor_, look_.hairColor);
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
