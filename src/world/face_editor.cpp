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

// Nombres en español de los controles de facegen\si.ctl (en minúsculas el original)
const std::pair<const char*, const char*> kControlNames[] = {
    {"brow ridge - high / low", "Arco de las cejas - alto / bajo"},
    {"brow ridge inner - up / down", "Arco de las cejas, interior - arriba / abajo"},
    {"brow ridge outer - up / down", "Arco de las cejas, exterior - arriba / abajo"},
    {"cheekbones - low / high", "Pómulos - bajos / altos"},
    {"cheekbones - shallow / pronounced", "Pómulos - planos / marcados"},
    {"cheekbones - thin / wide", "Pómulos - estrechos / anchos"},
    {"cheeks - concave / convex", "Mejillas - hundidas / abultadas"},
    {"cheeks - round / gaunt", "Mejillas - redondas / chupadas"},
    {"chin - forward / backward", "Barbilla - adelantada / atrasada"},
    {"chin - pronounced / recessed", "Barbilla - marcada / hundida"},
    {"chin - retracted / jutting", "Barbilla - metida / saliente"},
    {"chin - shallow / deep", "Barbilla - plana / profunda"},
    {"chin - small / large", "Barbilla - pequeña / grande"},
    {"chin - tall / short", "Barbilla - alta / baja"},
    {"chin - wide / thin", "Barbilla - ancha / estrecha"},
    {"eyes - down / up", "Ojos - abajo / arriba"},
    {"eyes - small / large", "Ojos - pequeños / grandes"},
    {"eyes - tilt inward / outward", "Ojos - inclinados hacia dentro / hacia fuera"},
    {"eyes - together / apart", "Ojos - juntos / separados"},
    {"face - brow-nose-chin ratio", "Cara - proporción cejas-nariz-barbilla"},
    {"face - forehead-sellion-nose ratio", "Cara - proporción frente-entrecejo-nariz"},
    {"face - heavy / light", "Cara - pesada / ligera"},
    {"face - round / gaunt", "Cara - redonda / chupada"},
    {"face - thin / wide", "Cara - estrecha / ancha"},
    {"forehead - small / large", "Frente - pequeña / grande"},
    {"forehead - tall / short", "Frente - alta / baja"},
    {"forehead - tilt forward / back", "Frente - inclinada hacia delante / hacia atrás"},
    {"jaw - retracted / jutting", "Mandíbula - metida / saliente"},
    {"jaw - wide / thin", "Mandíbula - ancha / estrecha"},
    {"jaw-neck slope high / low", "Mandíbula-cuello - pendiente alta / baja"},
    {"jawline - concave / convex", "Línea de la mandíbula - cóncava / convexa"},
    {"mouth - drawn / pursed", "Boca - estirada / fruncida"},
    {"mouth - happy / sad", "Boca - alegre / triste"},
    {"mouth - high / low", "Boca - alta / baja"},
    {"mouth - lips deflated / inflated", "Boca - labios finos / gruesos"},
    {"mouth - lips large / small", "Boca - labios grandes / pequeños"},
    {"mouth - lips puckered / retracted", "Boca - labios hacia fuera / hacia dentro"},
    {"mouth - protruding / retracted", "Boca - saliente / metida"},
    {"mouth - tilt up / down", "Boca - inclinada hacia arriba / hacia abajo"},
    {"mouth - underbite / overbite", "Boca - mandíbula adelantada / atrasada"},
    {"mouth-chin distance - short / long", "Distancia boca-barbilla - corta / larga"},
    {"nose - bridge shallow / deep", "Nariz - puente plano / marcado"},
    {"nose - bridge short / long", "Nariz - puente corto / largo"},
    {"nose - down / up", "Nariz - abajo / arriba"},
    {"nose - flat / pointed", "Nariz - chata / puntiaguda"},
    {"nose - nostril tilt down / up", "Nariz - fosas inclinadas hacia abajo / arriba"},
    {"nose - nostrils small / large", "Nariz - fosas pequeñas / grandes"},
    {"nose - nostrils wide / thin", "Nariz - fosas anchas / estrechas"},
    {"nose - region concave / convex", "Nariz - zona cóncava / convexa"},
    {"nose - sellion down / up", "Nariz - entrecejo abajo / arriba"},
    {"nose - sellion shallow / deep", "Nariz - entrecejo plano / hundido"},
    {"nose - sellion thin / wide", "Nariz - entrecejo estrecho / ancho"},
    {"nose - short / long", "Nariz - corta / larga"},
    {"nose - tilt down / up", "Nariz - inclinada hacia abajo / arriba"},
    {"temples - thin / wide", "Sienes - estrechas / anchas"},
    {"beard flushed / pale", "Barba - sonrosada / pálida"},
    {"beard light / dark", "Barba - clara / oscura"},
    {"beard cheeks light / dark", "Barba de las mejillas - clara / oscura"},
    {"beard circle light / dark", "Barba en círculo - clara / oscura"},
    {"beard goatee light / dark", "Perilla - clara / oscura"},
    {"beard moustache light / dark", "Bigote - claro / oscuro"},
    {"cheek blush light / red", "Colorete - suave / rojo"},
    {"eye sockets bruised / bright", "Cuencas de los ojos - amoratadas / claras"},
    {"eye sockets dark / light", "Cuencas de los ojos - oscuras / claras"},
    {"eyebrows dark / light", "Cejas - oscuras / claras"},
    {"eyebrows low / high", "Cejas - bajas / altas"},
    {"eyebrows thick / thin", "Cejas - gruesas / finas"},
    {"eyebrows very thin / thick", "Cejas - muy finas / gruesas"},
    {"eyebrows lower light / dark", "Cejas, parte de abajo - clara / oscura"},
    {"eyebrows outer light / dark", "Cejas, parte de fuera - clara / oscura"},
    {"eyebrows upper dark / light", "Cejas, parte de arriba - oscura / clara"},
    {"eyelids light / dark", "Párpados - claros / oscuros"},
    {"eyelids pale / red", "Párpados - pálidos / rojos"},
    {"eyeliner light / dark", "Raya de los ojos - suave / oscura"},
    {"eyeshadow light / dark", "Sombra de ojos - suave / oscura"},
    {"eyes dark brown / light blue", "Ojos - marrón oscuro / azul claro"},
    {"eyes whites dim / bright", "Blanco de los ojos - apagado / brillante"},
    {"lips flushed / pale", "Labios - sonrosados / pálidos"},
    {"lipstick dark red / light blue", "Pintalabios - rojo oscuro / azul claro"},
    {"lipstick dark blue / light red", "Pintalabios - azul oscuro / rojo claro"},
    {"naso labial lines light / dark", "Surcos de la nariz a la boca - suaves / marcados"},
    {"nares small / large", "Fosas nasales - pequeñas / grandes"},
    {"nose pale / red", "Nariz - pálida / roja"},
    {"skin flushed / pale", "Piel - sonrosada / pálida"},
    {"skin shade dark / light", "Piel - oscura / clara"},
    {"skin tint orange / blue", "Tono de piel - naranja / azul"},
    {"skin tint purple / yellow", "Tono de piel - morado / amarillo"},
    {"skin tint red / green", "Tono de piel - rojo / verde"},
    {"brow ridge - forward axis twist", "Arco de las cejas - giro hacia delante"},
    {"cheekbones - protrusion asymmetry", "Pómulos - uno más saliente"},
    {"chin - chin axis twist", "Barbilla - giro sobre sí misma"},
    {"chin - forward axis twist", "Barbilla - giro hacia delante"},
    {"chin - transverse shift", "Barbilla - desplazada a un lado"},
    {"eyes - height disparity", "Ojos - uno más alto"},
    {"eyes - transverse shift", "Ojos - desplazados a un lado"},
    {"face - coronal bend", "Cara - doblada a un lado"},
    {"face - coronal shear", "Cara - torcida a un lado"},
    {"face - vertical axis twist", "Cara - girada"},
    {"forehead - forward axis twist", "Frente - giro hacia delante"},
    {"mouth - corners transverse shift", "Boca - comisuras desplazadas"},
    {"mouth - forward axis twist", "Boca - giro hacia delante"},
    {"mouth - transverse shift", "Boca - desplazada a un lado"},
    {"mouth - twist and shift", "Boca - girada y desplazada"},
    {"mouth-nose - coronal shear", "Boca y nariz - torcidas a un lado"},
    {"mouth-nose - transverse shift", "Boca y nariz - desplazadas a un lado"},
    {"nose - bridge transverse shift", "Nariz - puente desplazado"},
    {"nose - frontal axis twist", "Nariz - giro de frente"},
    {"nose - sellion transverse shift", "Nariz - entrecejo desplazado"},
    {"nose - tip transverse shift", "Nariz - punta desplazada"},
    {"nose - transverse shift", "Nariz - desplazada a un lado"},
    {"nose - vertical axis twist", "Nariz - girada"},
    {"nose region - frontal axis twist", "Zona de la nariz - giro de frente"},
    {"nostrils - frontal axis twist", "Fosas nasales - giro de frente"},
    {"nostrils - transverse shift", "Fosas nasales - desplazadas"},
};

// Nombre de un color de pelo según su tono (RGB 0-255)
std::string toneName(const float c[3]) {
    float r = c[0] * 255, g = c[1] * 255, b = c[2] * 255;
    float mx = std::max({r, g, b}), mn = std::min({r, g, b});
    float sat = mx > 0 ? (mx - mn) / mx : 0;
    if (mx < 30) return "Negro";
    if (sat < 0.14f) return mx < 70 ? "Negro grisáceo" : mx < 130 ? "Gris oscuro" : mx < 190 ? "Gris" : "Canoso";
    if (r > g * 1.45f && r - b > 50 && mx >= 90) return mx < 110 ? "Caoba" : mx < 170 ? "Pelirrojo" : "Cobrizo";
    if (mx < 55) return "Castaño muy oscuro";
    if (mx < 90) return "Castaño oscuro";
    if (mx < 130) return "Castaño";
    if (mx < 175) return "Castaño claro";
    if (mx < 210) return "Rubio oscuro";
    return "Rubio";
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

std::string spanishControlName(const std::string& name) {
    std::string l = name;
    for (char& ch : l) ch = char(std::tolower(static_cast<unsigned char>(ch)));
    for (const auto& [en, es] : kControlNames)
        if (l == en) return es;
    return name;
}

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
    rows_.push_back({Kind::kHeader, -1, "PERSONAJE"});
    rows_.push_back({Kind::kRace, -1, "Raza"});
    rows_.push_back({Kind::kSex, -1, "Sexo"});
    rows_.push_back({Kind::kPreset, -1, "Cara"});
    rows_.push_back({Kind::kHair, -1, "Pelo"});
    rows_.push_back({Kind::kHairColor, -1, "Color del pelo"});
    rows_.push_back({Kind::kBeard, -1, "Barba"});
    rows_.push_back({Kind::kEyes, -1, "Ojos"});
    rows_.push_back({Kind::kDone, -1, "Hecho"});
    if (!ctl_) return;
    rows_.push_back({Kind::kHeader, -1, "FORMA DE LA CARA"});
    for (size_t i = 0; i < ctl_->gs.size(); ++i) rows_.push_back({Kind::kGeoSym, int(i), spanishControlName(ctl_->gs[i].name)});
    rows_.push_back({Kind::kHeader, -1, "TONO Y DETALLES"});
    for (size_t i = 0; i < ctl_->ts.size(); ++i) rows_.push_back({Kind::kTexSym, int(i), spanishControlName(ctl_->ts[i].name)});
    rows_.push_back({Kind::kHeader, -1, "ASIMETRÍA"});
    for (size_t i = 0; i < ctl_->ga.size(); ++i) rows_.push_back({Kind::kGeoAsym, int(i), spanishControlName(ctl_->ga[i].name)});
    rows_.push_back({Kind::kDone, -1, "Hecho"});
}

void FaceEditor::begin(const ActorLook& look) {
    look_ = look;
    if (!look_.race && !races_.empty()) look_.race = races_.front();
    if (!look_.hasFace) resetFace();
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
            const auto& tones = hairTones(esm_);
            if (hairColor_ <= 0 || size_t(hairColor_) >= tones.size()) return look_.hasHairColor ? "El suyo" : "Natural";
            return tones[size_t(hairColor_)].name;
        }
        case Kind::kBeard: {
            if (look_.female) return "-";
            uint32_t b = beard();
            return b ? nameOf(b) : "Ninguna";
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
