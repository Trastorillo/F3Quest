#include "world/weather.h"

#include <array>
#include <map>

#include "data/nif.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "data/bsa.h"

namespace f3 {
namespace {

uint32_t rd32(const uint8_t* p) { uint32_t v; std::memcpy(&v, p, 4); return v; }
float rdf(const uint8_t* p) { float v; std::memcpy(&v, p, 4); return v; }
std::string zstr(const SubRecord& s) {
    return std::string(reinterpret_cast<const char*>(s.data), strnlen(reinterpret_cast<const char*>(s.data), s.size));
}
float srgbToLinear(uint8_t b) {
    float c = b / 255.0f;
    return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
}
void rgbLinear(const uint8_t* p, float out[3]) {
    for (int k = 0; k < 3; ++k) out[k] = srgbToLinear(p[k]);
}
void setErr(std::string* e, const std::string& m) { if (e) *e = m; }
constexpr float kPi = 3.14159265f;
float frac(float v) { return v - std::floor(v); }
float smooth(float e0, float e1, float x) {
    float t = std::min(1.0f, std::max(0.0f, (x - e0) / (e1 - e0)));
    return t * t * (3 - 2 * t);
}
std::string texPath(const std::string& p) {
    std::string n = BsaArchive::normalize(p);
    return n.rfind("textures\\", 0) == 0 ? n : "textures\\" + n;
}

}  // namespace

// ---------------------------------------------------------------- registros

bool readWeather(const EsmFile& esm, uint32_t id, WeatherDef& out, std::string* error) {
    const Record* r = esm.byFormId(id);
    if (!r || r->type != fourcc("WTHR")) { setErr(error, "no es un WTHR"); return false; }
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (!esm.subRecords(*r, subs, scratch)) { setErr(error, "no se pudo leer el WTHR"); return false; }
    out = WeatherDef();
    out.id = id;
    uint32_t imad[kSkyTimes] = {};
    for (const SubRecord& s : subs) {
        uint32_t t = s.type;
        if (t == fourcc("EDID")) out.editorId = zstr(s);
        // Modificadores de imagen: "\0IAD" amanecer, "\1IAD" día, "\2IAD" atardecer, "\3IAD" noche (y más, sin uso)
        else if ((t >> 8) == (fourcc("xIAD") >> 8) && s.size >= 4 && (t & 0xFF) < kSkyTimes) imad[t & 0xFF] = rd32(s.data);
        else if (t == fourcc("DNAM") || t == fourcc("CNAM") || t == fourcc("ANAM") || t == fourcc("BNAM")) {
            int layer = t == fourcc("DNAM") ? 0 : t == fourcc("CNAM") ? 1 : t == fourcc("ANAM") ? 2 : 3;
            std::string p = texPath(zstr(s));
            // Alpha.dds y NoTexture.dds son capas vacías
            if (p.find("\\alpha.dds") == std::string::npos && p.find("notexture") == std::string::npos && p != "textures\\")
                out.cloudTex[layer] = p;
        } else if (t == fourcc("ONAM") && s.size >= 4) {
            for (int i = 0; i < 4; ++i) out.cloudSpeed[i] = s.data[i] / 2550.0f;  // fracción de vuelta por segundo
        } else if (t == fourcc("PNAM") && s.size >= 64) {
            for (int l = 0; l < 4; ++l)
                for (int k = 0; k < kSkyTimes; ++k) rgbLinear(s.data + (l * kSkyTimes + k) * 4, out.cloudColor[l][k]);
        } else if (t == fourcc("NAM0") && s.size >= kWeatherColors * kSkyTimes * 4) {
            // 10 colores x 4 momentos (Fallout New Vegas trae 6 momentos: se toman los 4 primeros)
            int times = int(s.size / (kWeatherColors * 4));
            for (int c = 0; c < kWeatherColors; ++c)
                for (int k = 0; k < kSkyTimes; ++k) rgbLinear(s.data + (c * times + k) * 4, out.color[c][k]);
        } else if (t == fourcc("FNAM") && s.size >= 16) {
            out.fogNear[0] = rdf(s.data);
            out.fogFar[0] = rdf(s.data + 4);
            out.fogNear[1] = rdf(s.data + 8);
            out.fogFar[1] = rdf(s.data + 12);
            if (s.size >= 24) {
                out.fogPower[0] = rdf(s.data + 16);
                out.fogPower[1] = rdf(s.data + 20);
            }
        } else if (t == fourcc("DATA") && s.size >= 12) {
            out.windSpeed = s.data[0];
            out.classification = s.data[11];
        } else if (t == fourcc("SNAM") && s.size >= 8) {
            out.sounds.push_back({rd32(s.data), rd32(s.data + 4)});
        }
    }
    // Imagen de cada momento, de su IMAD (de cada curva vale la primera clave). Tinte: TNAM (tiempo, r, g, b, cantidad).
    // Ajustes: "\x11IAD" a "\x14IAD" lo que multiplica (tiempo, valor) y, con 0x40 más, lo que suma
    for (int k = 0; k < kSkyTimes; ++k) {
        const Record* m = imad[k] ? esm.byFormId(imad[k]) : nullptr;
        if (!m || m->type != fourcc("IMAD") || !esm.subRecords(*m, subs, scratch)) continue;
        out.hasImage[k] = true;
        for (const SubRecord& s : subs) {
            if (s.type == fourcc("TNAM") && s.size >= 20)
                for (int i = 0; i < 4; ++i) out.tint[k][i] = std::min(1.0f, std::max(0.0f, rdf(s.data + 4 + i * 4)));
            if ((s.type >> 8) != (fourcc("xIAD") >> 8) || s.size < 8) continue;
            const int n = int(s.type & 0xFF), knob = (n & 0x3F) - 0x11;
            const float v = rdf(s.data + 4);
            if (knob < 0 || knob >= kImageKnobs || n >= 0x80 || !std::isfinite(v)) continue;
            (n & 0x40 ? out.imageAdd : out.imageMult)[k][knob] = v;
        }
    }
    return true;
}

bool readClimate(const EsmFile& esm, uint32_t id, ClimateDef& out, std::string* error) {
    const Record* r = esm.byFormId(id);
    if (!r || r->type != fourcc("CLMT")) { setErr(error, "no es un CLMT"); return false; }
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (!esm.subRecords(*r, subs, scratch)) { setErr(error, "no se pudo leer el CLMT"); return false; }
    out = ClimateDef();
    out.id = id;
    for (const SubRecord& s : subs) {
        if (s.type == fourcc("EDID")) out.editorId = zstr(s);
        else if (s.type == fourcc("WLST")) {
            // Fallout 3: tiempo, probabilidad y global (12 bytes); Oblivion, sin la global (8)
            size_t step = s.size % 12 == 0 ? 12 : 8;
            for (size_t i = 0; i + step <= s.size; i += step)
                out.weathers.push_back({rd32(s.data + i), int(rd32(s.data + i + 4)), step == 12 ? rd32(s.data + i + 8) : 0});
        } else if (s.type == fourcc("FNAM")) out.sunTex = texPath(zstr(s));
        else if (s.type == fourcc("GNAM")) out.glareTex = texPath(zstr(s));
        else if (s.type == fourcc("TNAM") && s.size >= 6) {
            // En pasos de 10 minutos
            out.sunriseBegin = s.data[0] / 6.0f;
            out.sunriseEnd = s.data[1] / 6.0f;
            out.sunsetBegin = s.data[2] / 6.0f;
            out.sunsetEnd = s.data[3] / 6.0f;
            out.volatility = s.data[4];
            out.moon = (s.data[5] & 0x80) != 0;
            out.phaseDays = s.data[5] & 0x3F;
        }
    }
    if (out.sunriseEnd <= out.sunriseBegin || out.sunsetBegin <= out.sunriseEnd || out.sunsetEnd <= out.sunsetBegin) {
        out.sunriseBegin = 5; out.sunriseEnd = 9; out.sunsetBegin = 16; out.sunsetEnd = 20;
    }
    return true;
}

uint32_t worldClimate(const EsmFile& esm, uint32_t worldId) {
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    for (int depth = 0; depth < 4 && worldId; ++depth) {
        const Record* w = esm.byFormId(worldId);
        if (!w || w->type != fourcc("WRLD") || !esm.subRecords(*w, subs, scratch)) return 0;
        uint32_t parent = 0;
        for (const SubRecord& s : subs) {
            if (s.type == fourcc("CNAM") && s.size >= 4 && rd32(s.data)) return rd32(s.data);
            if (s.type == fourcc("WNAM") && s.size >= 4) parent = rd32(s.data);
        }
        worldId = parent;
    }
    return 0;
}

uint32_t worldImageSpace(const EsmFile& esm, uint32_t worldId) {
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    for (int depth = 0; depth < 4 && worldId; ++depth) {
        const Record* w = esm.byFormId(worldId);
        if (!w || w->type != fourcc("WRLD") || !esm.subRecords(*w, subs, scratch)) break;
        uint32_t parent = 0, own = 0;
        bool fromParent = false;
        for (const SubRecord& s : subs) {
            if (s.type == fourcc("INAM") && s.size >= 4) own = rd32(s.data);
            if (s.type == fourcc("WNAM") && s.size >= 4) parent = rd32(s.data);
            if (s.type == fourcc("PNAM") && s.size >= 1) fromParent = (s.data[0] & 0x20) != 0;
        }
        if (own && !(fromParent && parent)) return own;
        if (!fromParent) break;
        worldId = parent;
    }
    const Record* d = esm.byEditorId("DefaultImageSpaceExterior");
    return d ? d->formId : 0;
}

std::vector<ClimateDef::Entry> regionWeathers(const EsmFile& esm, uint32_t regionId) {
    std::vector<ClimateDef::Entry> out;
    const Record* r = esm.byFormId(regionId);
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (!r || r->type != fourcc("REGN") || !esm.subRecords(*r, subs, scratch)) return out;
    uint32_t kind = 0;
    for (const SubRecord& s : subs) {
        if (s.type == fourcc("RDAT") && s.size >= 4) kind = rd32(s.data);
        if (kind != 3 || s.type != fourcc("RDWT")) continue;
        size_t step = s.size % 12 == 0 ? 12 : 8;
        for (size_t i = 0; i + step <= s.size; i += step)
            out.push_back({rd32(s.data + i), int(rd32(s.data + i + 4)), step == 12 ? rd32(s.data + i + 8) : 0});
    }
    return out;
}

std::vector<ClimateDef::Entry> cellWeathers(const EsmFile& esm, const Record& cell) {
    std::vector<ClimateDef::Entry> best;
    int bestPrio = -1;
    std::vector<SubRecord> subs, rs;
    std::vector<uint8_t> scratch, rsc;
    if (!esm.subRecords(cell, subs, scratch)) return best;
    for (const SubRecord& s : subs) {
        if (s.type != fourcc("XCLR")) continue;
        for (uint32_t i = 0; i + 4 <= s.size; i += 4) {
            uint32_t rid = rd32(s.data + i);
            const Record* reg = esm.byFormId(rid);
            if (!reg || reg->type != fourcc("REGN") || !esm.subRecords(*reg, rs, rsc)) continue;
            // RDAT: tipo (4 bytes), indicadores, prioridad
            int prio = -1;
            for (const SubRecord& d : rs)
                if (d.type == fourcc("RDAT") && d.size >= 6 && rd32(d.data) == 3) prio = d.data[5];
            if (prio < 0 || prio <= bestPrio) continue;
            auto l = regionWeathers(esm, rid);
            if (l.empty()) continue;
            best = std::move(l);
            bestPrio = prio;
        }
    }
    return best;
}

bool globalValue(const EsmFile& esm, const std::string& editorId, float& out) {
    const Record* r = esm.byEditorId(editorId);
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (!r || r->type != fourcc("GLOB") || !esm.subRecords(*r, subs, scratch)) return false;
    for (const SubRecord& s : subs)
        if (s.type == fourcc("FLTV") && s.size >= 4) { out = rdf(s.data); return true; }
    return false;
}

// ---------------------------------------------------------------- reloj y cielo

bool SkySystem::open(const EsmFile& esm, uint32_t worldId, std::string* error) {
    esm_ = &esm;
    weathers_.clear();
    region_.clear();
    cur_ = prev_ = next_ = 0;
    trans_ = 1;
    nextChange_ = 0;
    loadImageSpace(esm, worldImageSpace(esm, worldId), base_);
    uint32_t cl = worldClimate(esm, worldId);
    if (!cl || !readClimate(esm, cl, climate_, error)) {
        climate_ = ClimateDef();
        compute();  // no heredar el tiempo del mundo anterior
        if (!cl) setErr(error, "el mundo no tiene clima");
        return false;
    }
    float v;
    if (globalValue(esm, "GameHour", v) && v >= 0 && v < 24) hour_ = v;
    if (globalValue(esm, "TimeScale", v) && v > 0) timeScale = v;
    if (globalValue(esm, "GameDaysPassed", v)) days_ = v;
    pickWeather(true);
    compute();
    return true;
}

const WeatherDef* SkySystem::weather(uint32_t id) {
    if (!id || !esm_) return nullptr;
    auto it = weathers_.find(id);
    if (it != weathers_.end()) return &it->second;
    WeatherDef w;
    if (!readWeather(*esm_, id, w)) return nullptr;
    return &(weathers_[id] = std::move(w));
}

void SkySystem::setHour(float h) {
    hour_ = frac(h / 24.0f) * 24.0f;
    compute();
}

void SkySystem::setShift(float h) {
    const float was = shift_;
    shift_ = frac(h / 24.0f) * 24.0f;
    setHour(hour_ + shift_ - was);
}

void SkySystem::setRegionWeathers(const std::vector<ClimateDef::Entry>& list, bool instant) {
    bool same = list.size() == region_.size();
    for (size_t i = 0; same && i < list.size(); ++i)
        same = list[i].weather == region_[i].weather && list[i].chance == region_[i].chance &&
               list[i].global == region_[i].global;
    if (same) return;
    region_ = list;
    // Si el tiempo actual no está en la lista nueva, se cambia (con transición)
    const auto& l = region_.empty() ? climate_.weathers : region_;
    const auto fits = [&](uint32_t id) { return id && std::any_of(l.begin(), l.end(), [&](const ClimateDef::Entry& e) { return e.weather == id && chanceOf(e) > 0; }); };
    if (fits(cur_)) next_ = 0;
    else if (trans_ < 1 && !instant && fits(prev_)) head(prev_);  // se ha vuelto atrás a medio camino
    else if (instant || !fits(next_)) pickWeather(instant);
    if (instant) trans_ = 1, next_ = 0;
}

// Hacia otro tiempo, sin saltos: lo que se ve en medio de un cambio no es ninguno de los dos, así que ese se acaba, o se
// deshace si se vuelve al de antes
void SkySystem::head(uint32_t id) {
    next_ = 0;
    if (id == cur_) return;
    if (trans_ >= 1) prev_ = cur_, cur_ = id, trans_ = 0;
    else if (id == prev_) std::swap(prev_, cur_), trans_ = 1 - trans_;
    else next_ = id;
}

void SkySystem::forceWeather(uint32_t id, bool instant) {
    if (!id) { pickWeather(instant); return; }
    if (!weather(id)) return;
    if (instant) prev_ = cur_ = id, next_ = 0, trans_ = 1;
    else head(id);
    nextChange_ = 6;
    compute();
}

// Probabilidad de un tiempo: la suya o, si nombra una variable global, lo que valga (así Megatón pasa a tener otro cielo
// según lo que se haga con su bomba)
int SkySystem::chanceOf(const ClimateDef::Entry& e) const {
    if (!e.global) return std::max(0, e.chance);
    if (globalOf) return std::max(0, int(globalOf(e.global)));
    const Record* g = esm_->byFormId(e.global);
    float v = 0;
    return g && globalValue(*esm_, esm_->editorId(*g), v) ? std::max(0, int(v)) : std::max(0, e.chance);
}

void SkySystem::pickWeather(bool instant) {
    const auto& l = region_.empty() ? climate_.weathers : region_;
    int total = 0;
    for (const auto& e : l) total += chanceOf(e);
    uint32_t pick = l.empty() ? 0 : l[0].weather;
    if (total > 0) {
        int r = std::uniform_int_distribution<int>(0, total - 1)(rng_);
        for (const auto& e : l) {
            r -= chanceOf(e);
            if (r < 0) { pick = e.weather; break; }
        }
    }
    // Próximo cambio, como en el juego: de 23 horas con un clima nada volátil (todos los suyos) a 1 con el que más
    nextChange_ = 1.0f + (255 - climate_.volatility) * 22 / 255.0f;
    if (!weather(pick)) return;
    if (instant || !cur_) {
        prev_ = cur_ = pick, next_ = 0;
        trans_ = 1;
    } else {
        head(pick);
    }
}

void SkySystem::update(float realSeconds) {
    if (!valid()) return;
    float gameHours = realSeconds * timeScale / 3600.0f;
    hour_ += gameHours;
    while (hour_ >= 24) hour_ -= 24;
    days_ += gameHours / 24;
    nextChange_ -= gameHours;
    if (nextChange_ <= 0) pickWeather(false);
    if (trans_ < 1) {
        trans_ = std::min(1.0f, trans_ + realSeconds / kChange);
        if (trans_ >= 1 && next_) head(next_);
    }
    for (int i = 0; i < 4; ++i) {
        const WeatherDef* w = weather(cur_);
        scroll_[i] = frac(scroll_[i] + realSeconds * (w ? w->cloudSpeed[i] : 0) * 0.05f);
    }
    compute();
}

void SkySystem::timeWeights(float h, float w[kSkyTimes]) const {
    for (int k = 0; k < kSkyTimes; ++k) w[k] = 0;
    const ClimateDef& c = climate_;
    float srMid = (c.sunriseBegin + c.sunriseEnd) / 2, ssMid = (c.sunsetBegin + c.sunsetEnd) / 2;
    auto blend = [&](int a, int b, float t) { w[a] = 1 - t; w[b] = t; };
    if (h < c.sunriseBegin || h >= c.sunsetEnd) w[kNight] = 1;
    else if (h < srMid) blend(kNight, kSunrise, (h - c.sunriseBegin) / (srMid - c.sunriseBegin));
    else if (h < c.sunriseEnd) blend(kSunrise, kDay, (h - srMid) / (c.sunriseEnd - srMid));
    else if (h < c.sunsetBegin) w[kDay] = 1;
    else if (h < ssMid) blend(kDay, kSunset, (h - c.sunsetBegin) / (ssMid - c.sunsetBegin));
    else blend(kSunset, kNight, (h - ssMid) / (c.sunsetEnd - ssMid));
}

// La luna, como en el juego: gira 15 grados por hora alrededor del eje este-oeste, así que sale hacia las 18, está en lo
// más alto a medianoche y se pone hacia las 6, siempre del mismo tamaño. Los datos no traen la inclinación, el tamaño ni
// lo que tarda en aparecer (son ajustes del motor): valen los que se conocen de él.
void SkySystem::moon() {
    SkyState& s = state_;
    s.moon = 0;
    if (!climate_.moon || climate_.phaseDays <= 0) return;
    // El juego solo cambia de fase con la luna escondida: vale la del momento en que salió
    const float turn = frac((hour_ - 18.0f) / 24.0f), deg = turn * 360.0f;
    s.moonPhase = std::max(0, int(days_ - turn)) / climate_.phaseDays % 8;
    if (deg >= 180) return;
    constexpr float kTilt = 35 * kPi / 180, kFade = 15;
    const float a = deg * kPi / 180, ca = std::cos(a), sa = std::sin(a), ct = std::cos(kTilt), st = std::sin(kTilt);
    s.moonDir[0] = st, s.moonDir[1] = ct * ca, s.moonDir[2] = ct * sa;
    s.moonRight[0] = ct, s.moonRight[1] = -st * ca, s.moonRight[2] = -st * sa;
    s.moonUp[0] = 0, s.moonUp[1] = -sa, s.moonUp[2] = ca;
    s.moon = std::min(1.0f, std::min(deg, 180 - deg) / kFade);
}

void SkySystem::compute() {
    SkyState& s = state_;
    moon();
    s.hour = hour_;
    s.weather = cur_;
    s.transition = trans_;
    float tw[kSkyTimes];
    timeWeights(hour_, tw);
    const WeatherDef* wc = weather(cur_);
    const WeatherDef* wp = trans_ < 1 ? weather(prev_) : nullptr;
    if (!wc) {
        s.classification = 0;
        // Sin clima (mundo sin CLMT): mediodía neblinoso fijo, como antes
        const float amb[3] = {0.30f, 0.30f, 0.32f}, sun[3] = {0.95f, 0.88f, 0.75f}, fogc[3] = {0.42f, 0.45f, 0.46f};
        const float dir[3] = {0.35f / 1.0024f, 0.45f / 1.0024f, 0.82f / 1.0024f};
        for (int k = 0; k < 3; ++k) {
            s.ambient[k] = amb[k];
            s.sunlight[k] = sun[k];
            s.sunDir[k] = s.sunPos[k] = dir[k];
            s.ambientG[k] = skyToGamma(amb[k]);
            s.sunlightG[k] = skyToGamma(sun[k]);
            s.fogColor[k] = s.horizon[k] = s.skyLower[k] = fogc[k];
        }
        s.skyUpper[0] = 0.20f; s.skyUpper[1] = 0.27f; s.skyUpper[2] = 0.36f;
        s.fogNear = 12000;
        s.fogFar = 160000;
        s.fogPower = 1;
        s.sunVisible = 0;
        s.stars = s.moon = 0;
        s.image[kSaturation] = s.image[kContrast] = s.image[kBrightness] = 1;
        for (float& t : s.tint) t = 0;
        for (float& v : s.wind) v = 0;
        packGrade(s.image, s.tint, s.grade, s.gradeOff);
        for (auto& c : s.clouds) c = SkyState::Cloud();
        return;
    }
    float t = wp ? smooth(0, 1, trans_) : 1;
    auto col = [&](int which, float out[3]) {
        for (int k = 0; k < 3; ++k) {
            float a = 0, b = 0;
            for (int m = 0; m < kSkyTimes; ++m) {
                a += tw[m] * wc->color[which][m][k];
                if (wp) b += tw[m] * wp->color[which][m][k];
            }
            out[k] = wp ? b + (a - b) * t : a;
        }
    };
    col(kAmbientColor, s.ambient);
    col(kSunlightColor, s.sunlight);
    col(kFogColor, s.fogColor);
    col(kSkyUpper, s.skyUpper);
    col(kSkyLower, s.skyLower);
    col(kHorizonColor, s.horizon);
    col(kSunColor, s.sunColor);
    if (winterLight) {
        // Cielo gris azulado y luz fría, con la misma claridad (de noche sigue siendo de noche). El color de cada zona (imageSpace)
        // lo entibia después: por eso el azul va cargado. Al atardecer se queda un sol dorado
        const float dusk = std::min(1.f, 2.2f*std::max(tw[kSunset], tw[kSunrise]));
        auto cool = [](float* c, float mix, float more = 0) {
            const float y = .213f*c[0] + .715f*c[1] + .072f*c[2];
            const float blue[3] = {.78f - .14f*more, 1.01f, 1.42f + .43f*more};
            for (int i=0; i<3; ++i) c[i] += mix*(y*blue[i]-c[i]);
        };
        cool(s.ambient, .6f);
        cool(s.skyUpper, .95f - .8f*dusk, 1);
        cool(s.skyLower, .95f - .8f*dusk, 1);
        cool(s.horizon, .95f - .7f*dusk, 1);
        cool(s.fogColor, .95f - .7f*dusk, 1);
        for (float& c : s.fogColor) c *= 1.10f;
        cool(s.sunlight, .45f*(1 - dusk));
        s.sunlight[0] *= 1.f + .12f*dusk;
        s.sunlight[2] *= 1.f - .15f*dusk;
    }
    float stars[3];
    col(kStarsColor, stars);
    s.classification = (t >= 0.5f || !wp ? wc : wp)->classification;
    const float world[kImageKnobs] = {base_.saturation, base_.contrastLum, base_.contrast, base_.brightness};
    for (int k = 0; k < 4; ++k) {
        float tint[2] = {0, 0}, mult[2] = {0, 0}, add[2] = {0, 0};
        for (int i = 0; i < (wp ? 2 : 1); ++i) {
            const WeatherDef* w = i ? wp : wc;
            for (int m = 0; m < kSkyTimes; ++m) {
                tint[i] += tw[m] * (w->hasImage[m] ? w->tint[m][k] : base_.tint[k]);
                mult[i] += tw[m] * w->imageMult[m][k];
                add[i] += tw[m] * w->imageAdd[m][k];
            }
        }
        auto mix = [&](const float v[2]) { return wp ? v[1] + (v[0] - v[1]) * t : v[0]; };
        s.tint[k] = mix(tint);
        s.image[k] = world[k] * mix(mult) + mix(add);
    }
    packGrade(s.image, s.tint, s.grade, s.gradeOff);
    // De noche el contraste baja lo oscuro, pero el juego antes sube la imagen entera (su adaptación del ojo, que al aire
    // libre aquí no se hace): sin eso solo quedaría negro, así que esa bajada se quita según la noche que sea
    if (s.gradeOff < 0) s.gradeOff *= 1 - tw[kNight];
    // Viento: hacia el norte (el juego no lo gira nunca), hasta 100 unidades por segundo
    s.wind[0] = s.wind[2] = 0;
    s.wind[1] = 100 / 255.0f * (wp ? wp->windSpeed + (wc->windSpeed - wp->windSpeed) * t : wc->windSpeed);

    // Niebla: de día o de noche según la luz (el amanecer y el atardecer, a medias)
    float night = tw[kNight] + 0.5f * (tw[kSunrise] + tw[kSunset]);
    auto fog = [&](const WeatherDef* w, float& n, float& f, float& p) {
        n = w->fogNear[0] + (w->fogNear[1] - w->fogNear[0]) * night;
        f = w->fogFar[0] + (w->fogFar[1] - w->fogFar[0]) * night;
        p = w->fogPower[0] + (w->fogPower[1] - w->fogPower[0]) * night;
    };
    fog(wc, s.fogNear, s.fogFar, s.fogPower);
    if (wp) {
        float n, f, p;
        fog(wp, n, f, p);
        s.fogNear = n + (s.fogNear - n) * t;
        // Por proporción: de 3 km a 300 m, en línea recta, casi todo se cerraría en los últimos segundos
        s.fogFar = f > 1 && s.fogFar > 1 ? f * std::pow(s.fogFar / f, t) : f + (s.fogFar - f) * t;
        s.fogPower = p + (s.fogPower - p) * t;
    }
    if (s.fogPower <= 0) s.fogPower = 1;

    // El sol sale por el este, pasa por el sur y se pone por el oeste. +x este, +y norte, +z arriba.
    const ClimateDef& c = climate_;
    // Arco del sol del principio del amanecer al final del atardecer (a esas horas el color de la luz es aún el de
    // la noche, así que no hay salto); de noche, la luna en el arco que falta.
    float rise = c.sunriseBegin, set = c.sunsetEnd;
    float dayLen = set - rise;
    float a;  // ángulo en el arco del día (0 = este, pi = oeste)
    bool up = hour_ >= rise && hour_ < set;
    if (up) a = kPi * (hour_ - rise) / dayLen;
    else {
        float h = hour_ < rise ? hour_ + 24 : hour_;
        a = kPi + kPi * (h - set) / (24 - dayLen);  // bajo el horizonte
    }
    const float tilt = 0.35f;  // hacia el sur
    float sp[3] = {std::cos(a), -tilt * std::sin(a), std::sin(a)};
    float len = std::sqrt(sp[0] * sp[0] + sp[1] * sp[1] + sp[2] * sp[2]);
    for (int k = 0; k < 3; ++k) s.sunPos[k] = sp[k] / len;
    float elev = s.sunPos[2];
    // La luz direccional: el sol de día; de noche, la luna (el color "sol" de la noche, desde el arco opuesto).
    // Se apaga cerca del horizonte para que el cambio del sol a la luna no dé un salto.
    float dirFade;
    if (elev > 0) {
        for (int k = 0; k < 3; ++k) s.sunDir[k] = s.sunPos[k];
        dirFade = smooth(0.0f, 0.12f, elev);
    } else {
        for (int k = 0; k < 3; ++k) s.sunDir[k] = -s.sunPos[k];
        s.sunDir[1] = s.sunPos[1];  // la luna también al sur
        dirFade = smooth(0.0f, 0.12f, -elev);
    }
    for (int k = 0; k < 3; ++k) {
        s.sunlight[k] *= dirFade;
        s.ambientG[k] = skyToGamma(s.ambient[k]);
        s.sunlightG[k] = skyToGamma(s.sunlight[k]);
    }
    s.sunVisible = smooth(-0.05f, 0.05f, elev);
    s.stars = std::max(stars[0], std::max(stars[1], stars[2])) * smooth(0.6f, 1.0f, tw[kNight] + 0.5f * (tw[kSunrise] + tw[kSunset]));

    // Nubes: capas del tiempo actual (y del anterior mientras dura la transición)
    for (int set2 = 0; set2 < 2; ++set2) {
        const WeatherDef* w = set2 == 0 ? wc : wp;
        float alpha = set2 == 0 ? t : 1 - t;
        for (int l = 0; l < 4; ++l) {
            SkyState::Cloud& cl = s.clouds[set2 * 4 + l];
            cl = SkyState::Cloud();
            if (!w || w->cloudTex[l].empty() || alpha <= 0.001f) continue;
            cl.tex = w->cloudTex[l];
            for (int k = 0; k < 3; ++k) {
                float v = 0;
                for (int m = 0; m < kSkyTimes; ++m) v += tw[m] * w->cloudColor[l][m][k];
                cl.color[k] = v;
            }
            cl.alpha = alpha;
            cl.scroll = scroll_[l];
        }
    }
}

void SkySystem::apply(CellScene& scene) const {
    const SkyState& s = state_;
    for (int k = 0; k < 3; ++k) {
        scene.ambient[k] = s.ambient[k];
        scene.directional[k] = s.sunlight[k];
        scene.directionalDir[k] = s.sunDir[k];
        scene.fogColor[k] = s.fogColor[k];
    }
    scene.fogNear = s.fogNear;
    scene.fogFar = s.fogFar;
    scene.fogPower = s.fogPower;
    scene.hasCellLighting = true;
    syncLightingGamma(scene);
}

bool loadImageSpace(const EsmFile& esm, uint32_t imgs, ImageSpace& out) {
    out = ImageSpace{};
    const Record* r = imgs ? esm.byFormId(imgs) : nullptr;
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (!r || r->type != fourcc("IMGS") || !esm.subRecords(*r, subs, scratch)) return false;
    for (const SubRecord& s : subs) {
        if (s.type != fourcc("DNAM")) continue;
        const size_t at = s.size >= 152 ? 25 : s.size >= 132 ? 24 : 0;  // primer float del bloque
        if (!at || s.size < (at + 8) * 4) return false;
        float v[8];
        for (int k = 0; k < 8; ++k) {
            v[k] = rdf(s.data + (at + k) * 4);
            if (!std::isfinite(v[k])) v[k] = 0;
        }
        if (s.size >= 28) {
            float h[7];
            for (int k = 0; k < 7; ++k) {
                h[k] = rdf(s.data + k * 4);
                if (!std::isfinite(h[k])) h[k] = 0;
            }
            out.eyeAdapt = h[0];
            out.emissiveMult = std::clamp(h[3], 0.0f, 10.0f);
            out.targetLum = std::max(0.0f, h[4]);
            out.upperLumClamp = std::max(0.0f, h[5]);
            out.brightScale = std::max(0.0f, h[6]);
        }
        out.saturation = std::max(0.0f, v[0]);
        out.contrastLum = v[1];
        out.contrast = v[2];
        out.brightness = v[3];
        for (int k = 0; k < 3; ++k) out.tint[k] = std::min(1.0f, std::max(0.0f, v[4 + k]));
        out.tint[3] = std::min(1.0f, std::max(0.0f, v[7]));
        return true;
    }
    return false;
}

}  // namespace f3

namespace f3 {

bool buildSkyDome(const NifShape& dome, SkyDome& out) {
    out = SkyDome{};
    const size_t nv = dome.positions.size() / 3;
    if (!nv || dome.colors.size() / 4 != nv) return false;
    // Filas de vértices a la misma altura: elevación (seno) y color medio
    std::map<int, std::array<double, 6>> rows;
    for (size_t v = 0; v < nv; ++v) {
        const float* p = &dome.positions[v * 3];
        auto& r = rows[int(std::lround(p[2]))];
        for (int k = 0; k < 4; ++k) r[k] += dome.colors[v * 4 + k];
        r[4] += std::hypot(p[0], p[1]);
        r[5] += 1;
    }
    for (const auto& [z, r] : rows) {
        if (out.n >= SkyDome::kMax) break;
        const double rad = r[4] / r[5];
        out.s[out.n] = float(z / std::max(1e-3, std::hypot(double(z), rad)));
        // los colores pueden venir de 0 a 1 o de 0 a 255
        const double scale = (r[0] + r[1] + r[2] + r[3]) / r[5] > 4.5 ? 1.0 / 255 : 1.0;
        for (int k = 0; k < 4; ++k) out.w[out.n][k] = float(r[k] / r[5] * scale);
        ++out.n;
    }
    return out.n > 1;
}

}  // namespace f3
