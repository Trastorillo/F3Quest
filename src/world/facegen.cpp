#include "facegen.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <sstream>

#include "data/bsa.h"
#include "world/leveled.h"
#include "data/esm.h"
#include "data/nif.h"
#include "world/cell.h"

namespace f3 {
namespace {

uint32_t rd32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | (uint32_t(p[3]) << 24); }
uint16_t rd16(const uint8_t* p) { return uint16_t(p[0] | (p[1] << 8)); }
float rdf(const uint8_t* p) {
    float f;
    std::memcpy(&f, p, 4);
    return f;
}
std::string zstr(const SubRecord& s) {
    return std::string(reinterpret_cast<const char*>(s.data), strnlen(reinterpret_cast<const char*>(s.data), s.size));
}
std::string lower(std::string s) {
    for (char& c : s) c = char(std::tolower(uint8_t(c)));
    return s;
}

// Plantilla (ACBS, bytes 22-23): "usar rasgos"
constexpr uint16_t kTplTraits = 0x1;

void readFloats(const SubRecord& s, float* out, int n) {
    for (int i = 0; i < n && size_t(i + 1) * 4 <= s.size; ++i) out[i] = rdf(s.data + i * 4);
}

// "Characters\Head\HeadHuman.NIF" -> "meshes\characters\head\headhuman" (sin extensión)
std::string stemOf(const std::string& modelPath) {
    std::string k = BsaArchive::normalize(modelPath);
    if (k.rfind("meshes\\", 0) != 0) k = "meshes\\" + k;
    size_t dot = k.find_last_of('.');
    size_t slash = k.find_last_of('\\');
    if (dot != std::string::npos && (slash == std::string::npos || dot > slash)) k.resize(dot);
    return k;
}

uint64_t fnv(uint64_t h, const void* p, size_t n) {
    const uint8_t* b = static_cast<const uint8_t*>(p);
    for (size_t i = 0; i < n; ++i) {
        h ^= b[i];
        h *= 1099511628211ull;
    }
    return h;
}

// Normales: se sueldan los vértices que comparten posición (las costuras de UV) y cada normal gira lo mismo que
// la normal media de su superficie al deformarla. Así se conserva el sombreado del modelo.
void rotateNormals(const std::vector<float>& before, const std::vector<float>& after, const std::vector<uint16_t>& idx,
                   std::vector<float>& normals) {
    size_t nv = before.size() / 3;
    if (normals.size() != nv * 3 || after.size() != nv * 3) return;
    std::map<std::array<int32_t, 3>, int> weld;
    std::vector<int> group(nv);
    for (size_t v = 0; v < nv; ++v) {
        std::array<int32_t, 3> k;
        for (int c = 0; c < 3; ++c) k[size_t(c)] = int32_t(std::lround(before[v * 3 + c] * 1000.0f));
        auto it = weld.emplace(k, int(weld.size())).first;
        group[v] = it->second;
    }
    std::vector<float> a(weld.size() * 3, 0.0f), b(weld.size() * 3, 0.0f);
    auto acc = [&](const std::vector<float>& P, std::vector<float>& out) {
        for (size_t t = 0; t + 2 < idx.size(); t += 3) {
            const float* p0 = &P[size_t(idx[t]) * 3];
            const float* p1 = &P[size_t(idx[t + 1]) * 3];
            const float* p2 = &P[size_t(idx[t + 2]) * 3];
            float e1[3] = {p1[0] - p0[0], p1[1] - p0[1], p1[2] - p0[2]};
            float e2[3] = {p2[0] - p0[0], p2[1] - p0[1], p2[2] - p0[2]};
            float n[3] = {e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0]};
            for (int k = 0; k < 3; ++k)
                for (int c = 0; c < 3; ++c) out[size_t(group[idx[t + size_t(k)]]) * 3 + size_t(c)] += n[c];
        }
    };
    acc(before, a);
    acc(after, b);
    for (size_t v = 0; v < nv; ++v) {
        float* A = &a[size_t(group[v]) * 3];
        float* B = &b[size_t(group[v]) * 3];
        float la = std::sqrt(A[0] * A[0] + A[1] * A[1] + A[2] * A[2]);
        float lb = std::sqrt(B[0] * B[0] + B[1] * B[1] + B[2] * B[2]);
        if (la < 1e-12f || lb < 1e-12f) continue;
        float u[3] = {A[0] / la, A[1] / la, A[2] / la}, w[3] = {B[0] / lb, B[1] / lb, B[2] / lb};
        float c = u[0] * w[0] + u[1] * w[1] + u[2] * w[2];
        if (c < -0.9f) continue;
        float x[3] = {u[1] * w[2] - u[2] * w[1], u[2] * w[0] - u[0] * w[2], u[0] * w[1] - u[1] * w[0]};
        float* n = &normals[v * 3];
        // Rodrigues para la rotación que lleva u a w: n' = n·c + x×n + x·(x·n)/(1+c)
        float xn[3] = {x[1] * n[2] - x[2] * n[1], x[2] * n[0] - x[0] * n[2], x[0] * n[1] - x[1] * n[0]};
        float d = (x[0] * n[0] + x[1] * n[1] + x[2] * n[2]) / (1 + c);
        for (int k = 0; k < 3; ++k) n[k] = n[k] * c + xn[k] + x[k] * d;
    }
}

}  // namespace

// ------------------------------------------------------------------ ESM

bool readNpcLook(const EsmFile& esm, const Record& npc, ActorLook& out) {
    const Record* r = &npc;
    // La plantilla con "usar rasgos" manda en todo lo de la cara
    for (int depth = 0; depth < 8; ++depth) {
        std::vector<SubRecord> subs;
        std::vector<uint8_t> scratch;
        if (!esm.subRecords(*r, subs, scratch)) return false;
        uint16_t tpl = 0;
        uint32_t tplId = 0, flags = 0;
        for (const SubRecord& s : subs) {
            if (s.type == fourcc("ACBS") && s.size >= 24) {
                flags = rd32(s.data);
                tpl = rd16(s.data + 22);
            } else if (s.type == fourcc("TPLT") && s.size >= 4) {
                tplId = rd32(s.data);
            }
        }
        if (tplId && (tpl & kTplTraits)) {
            // Plantilla: un NPC_ o el que le toca de una lista
            const Record* t = esm.byFormId(pickLeveled(esm, tplId, fourcc("NPC_")));
            if (t && t->type == fourcc("NPC_")) { r = t; continue; }
        }
        out = ActorLook();
        out.female = (flags & 1) != 0;
        bool gs = false, ga = false, ts = false;
        for (const SubRecord& s : subs) {
            if (s.type == fourcc("RNAM") && s.size >= 4) out.race = rd32(s.data);
            else if (s.type == fourcc("HNAM") && s.size >= 4) out.hair = rd32(s.data);
            else if (s.type == fourcc("ENAM") && s.size >= 4) out.eyes = rd32(s.data);
            else if (s.type == fourcc("PNAM") && s.size >= 4) out.headParts.push_back(rd32(s.data));
            else if (s.type == fourcc("HCLR") && s.size >= 3) {
                out.hasHairColor = true;
                for (int k = 0; k < 3; ++k) out.hairColor[k] = s.data[k] / 255.0f;
            } else if (s.type == fourcc("FGGS") && s.size >= kFaceGS * 4) { readFloats(s, out.face.gs, kFaceGS); gs = true; }
            else if (s.type == fourcc("FGGA") && s.size >= kFaceGA * 4) { readFloats(s, out.face.ga, kFaceGA); ga = true; }
            else if (s.type == fourcc("FGTS") && s.size >= kFaceTS * 4) { readFloats(s, out.face.ts, kFaceTS); ts = true; }
        }
        out.hasFace = gs || ga || ts;
        return out.race != 0;
    }
    return false;
}

bool readRace(const EsmFile& esm, uint32_t race, RaceInfo& out) {
    const Record* r = esm.byFormId(race);
    if (!r || r->type != fourcc("RACE")) return false;
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (!esm.subRecords(*r, subs, scratch)) return false;
    out = RaceInfo();
    out.id = race;
    int sex = 0;
    for (const SubRecord& s : subs) {
        if (s.type == fourcc("EDID")) out.editorId = zstr(s);
        else if (s.type == fourcc("FULL")) out.name = zstr(s);
        else if (s.type == fourcc("DATA") && s.size >= 36) {
            uint32_t f = rd32(s.data + 32);
            out.playable = (f & 1) != 0;
            out.child = (f & 4) != 0;
        } else if (s.type == fourcc("ONAM") && s.size >= 4) out.older = rd32(s.data);
        else if (s.type == fourcc("YNAM") && s.size >= 4) out.younger = rd32(s.data);
        else if (s.type == fourcc("DNAM") && s.size >= 8) {
            out.defaultHair[0] = rd32(s.data);
            out.defaultHair[1] = rd32(s.data + 4);
        } else if (s.type == fourcc("HNAM")) {
            for (uint32_t i = 0; i + 4 <= s.size; i += 4) out.hairs.push_back(rd32(s.data + i));
        } else if (s.type == fourcc("ENAM")) {
            for (uint32_t i = 0; i + 4 <= s.size; i += 4) out.eyes.push_back(rd32(s.data + i));
        } else if (s.type == fourcc("MNAM")) sex = 0;
        else if (s.type == fourcc("FNAM")) sex = 1;
        else if (s.type == fourcc("FGGS") && s.size >= kFaceGS * 4) { readFloats(s, out.face[sex].gs, kFaceGS); out.hasFace[sex] = true; }
        else if (s.type == fourcc("FGGA") && s.size >= kFaceGA * 4) readFloats(s, out.face[sex].ga, kFaceGA);
        else if (s.type == fourcc("FGTS") && s.size >= kFaceTS * 4) readFloats(s, out.face[sex].ts, kFaceTS);
    }
    return true;
}

void addRaceTone(const EsmFile& esm, ActorLook& look) {
    if (look.withRace) return;
    look.withRace = true;
    RaceInfo ri;
    if (readRace(esm, look.race, ri))
        for (int k = 0; k < kFaceTS; ++k) look.face.ts[k] += ri.face[look.female ? 1 : 0].ts[k];
}

std::vector<uint32_t> playableRaces(const EsmFile& esm) {
    std::vector<uint32_t> out;
    for (const Record& r : esm.records()) {
        if (r.type != fourcc("RACE")) continue;
        RaceInfo ri;
        if (readRace(esm, r.formId, ri) && ri.playable && !ri.child) out.push_back(r.formId);
    }
    return out;
}

bool isBeard(const EsmFile& esm, uint32_t hdpt) {
    const Record* r = hdpt ? esm.byFormId(hdpt) : nullptr;
    if (!r || r->type != fourcc("HDPT")) return false;
    std::string e = lower(esm.editorId(*r));
    return e.rfind("beard", 0) == 0;
}

std::vector<uint32_t> playableBeards(const EsmFile& esm) {
    std::vector<uint32_t> out;
    for (const Record& r : esm.records()) {
        if (r.type != fourcc("HDPT") || !isBeard(esm, r.formId)) continue;
        std::vector<SubRecord> subs;
        std::vector<uint8_t> scratch;
        if (!esm.subRecords(r, subs, scratch)) continue;
        for (const SubRecord& s : subs)
            if (s.type == fourcc("DATA") && s.size >= 1 && (s.data[0] & 1)) { out.push_back(r.formId); break; }
    }
    return out;
}

void swapSexParts(const EsmFile& esm, std::vector<uint32_t>& parts, bool female) {
    for (uint32_t& h : parts) {
        const Record* r = esm.byFormId(h);
        if (!r) continue;
        std::string e = esm.editorId(*r);
        if (e.empty() || e.back() != (female ? 'M' : 'F')) continue;
        e.back() = female ? 'F' : 'M';
        if (const Record* o = esm.byEditorId(e); o && o->type == fourcc("HDPT")) h = o->formId;
    }
}

// ------------------------------------------------------------------ formatos

bool Egm::load(const uint8_t* data, size_t size) {
    if (size < 64 || std::memcmp(data, "FREGM002", 8) != 0) return false;
    nv = rd32(data + 8);
    nSym = int(rd32(data + 12));
    nAsym = int(rd32(data + 16));
    int n = nSym + nAsym;
    if (nv == 0 || nv > 200000 || nSym < 0 || nAsym < 0 || n > 512) return false;
    size_t per = 4 + size_t(nv) * 6;
    if (64 + per * size_t(n) > size) return false;
    scale.resize(size_t(n));
    delta.resize(size_t(n) * nv * 3);
    const uint8_t* p = data + 64;
    for (int m = 0; m < n; ++m) {
        scale[size_t(m)] = rdf(p);
        std::memcpy(&delta[size_t(m) * nv * 3], p + 4, size_t(nv) * 6);
        p += per;
    }
    return true;
}

void Egm::apply(const FaceGenCoords& c, float* xyz, size_t count) const {
    if (count > nv) count = nv;
    int n = nSym + nAsym;
    for (int m = 0; m < n; ++m) {
        float coef = m < nSym ? (m < kFaceGS ? c.gs[m] : 0.0f) : (m - nSym < kFaceGA ? c.ga[m - nSym] : 0.0f);
        if (coef == 0) continue;
        float k = coef * scale[size_t(m)];
        const int16_t* d = &delta[size_t(m) * nv * 3];
        for (size_t i = 0; i < count * 3; ++i) xyz[i] += k * float(d[i]);
    }
}

bool Egt::load(const uint8_t* data, size_t size) {
    if (size < 64 || std::memcmp(data, "FREGT003", 8) != 0) return false;
    h = int(rd32(data + 8));
    w = int(rd32(data + 12));
    nSym = int(rd32(data + 16));
    if (w <= 0 || h <= 0 || w > 2048 || h > 2048 || nSym <= 0 || nSym > 256) return false;
    size_t plane = size_t(w) * size_t(h);
    size_t per = 4 + plane * 3;
    if (64 + per * size_t(nSym) > size) return false;
    scale.resize(size_t(nSym));
    delta.resize(plane * 3 * size_t(nSym));
    const uint8_t* p = data + 64;
    for (int m = 0; m < nSym; ++m) {
        scale[size_t(m)] = rdf(p);
        std::memcpy(&delta[plane * 3 * size_t(m)], p + 4, plane * 3);
        p += per;
    }
    return true;
}

void Egt::sum(const float* ts, std::vector<float>& rgb, bool flipRows) const {
    size_t plane = size_t(w) * size_t(h);
    rgb.assign(plane * 3, 0.0f);
    for (int m = 0; m < nSym && m < kFaceTSUsed; ++m) {
        float k = ts[m] * scale[size_t(m)];
        if (k == 0) continue;
        for (int c = 0; c < 3; ++c) {
            const int8_t* d = &delta[plane * (3 * size_t(m) + size_t(c))];
            for (int y = 0; y < h; ++y) {
                int oy = flipRows ? h - 1 - y : y;
                const int8_t* row = d + size_t(y) * size_t(w);
                float* o = &rgb[(size_t(oy) * size_t(w)) * 3 + size_t(c)];
                for (int x = 0; x < w; ++x) o[size_t(x) * 3] += k * float(row[x]);
            }
        }
    }
}

bool FaceGenControls::load(const uint8_t* data, size_t size) {
    if (size < 32 || std::memcmp(data, "FRCTL001", 8) != 0) return false;
    uint32_t nGS = rd32(data + 16), nGA = rd32(data + 20), nTS = rd32(data + 24), nTA = rd32(data + 28);
    if (nGS > 512 || nGA > 512 || nTS > 512 || nTA > 512) return false;
    size_t o = 32;
    auto group = [&](uint32_t n, std::vector<FaceGenControl>* out) -> bool {
        if (o + 4 > size) return false;
        uint32_t count = rd32(data + o);
        o += 4;
        if (count > 1000) return false;
        for (uint32_t i = 0; i < count; ++i) {
            if (o + size_t(n) * 4 + 4 > size) return false;
            FaceGenControl c;
            c.coeff.resize(n);
            for (uint32_t k = 0; k < n; ++k) c.coeff[k] = rdf(data + o + k * 4);
            o += size_t(n) * 4;
            uint32_t len = rd32(data + o);
            o += 4;
            if (o + len > size) return false;
            c.name.assign(reinterpret_cast<const char*>(data + o), strnlen(reinterpret_cast<const char*>(data + o), len));
            o += len;
            if (out) out->push_back(std::move(c));
        }
        return true;
    };
    return group(nGS, &gs) && group(nGA, &ga) && group(nTS, &ts) && group(nTA, nullptr);
}

float FaceGenControls::value(const FaceGenControl& c, const float* coords) {
    float v = 0;
    for (size_t i = 0; i < c.coeff.size(); ++i) v += c.coeff[i] * coords[i];
    return v;
}

void FaceGenControls::set(const FaceGenControl& c, float* coords, float v) {
    float n2 = 0;
    for (float k : c.coeff) n2 += k * k;
    if (n2 < 1e-12f) return;
    float d = (v - value(c, coords)) / n2;
    for (size_t i = 0; i < c.coeff.size(); ++i) coords[i] += d * c.coeff[i];
}

// ------------------------------------------------------------------ caché

FaceGenLibrary& FaceGenLibrary::get() {
    static FaceGenLibrary lib;
    return lib;
}

std::shared_ptr<const Egm> FaceGenLibrary::egm(const GameData& gd, const std::string& modelPath) {
    std::string key = stemOf(modelPath) + ".egm";
    {
        std::lock_guard<std::mutex> lk(mu_);
        for (const auto& [k, v] : egm_)
            if (k == key) return v;
    }
    std::shared_ptr<Egm> e;
    std::vector<uint8_t> bytes;
    if (gd.read(key, bytes)) {
        e = std::make_shared<Egm>();
        if (!e->load(bytes.data(), bytes.size())) e.reset();
    }
    std::lock_guard<std::mutex> lk(mu_);
    egm_.push_back({key, e});  // también los que no hay (nullptr), para no buscarlos otra vez
    return e;
}

std::shared_ptr<const Egt> FaceGenLibrary::egt(const GameData& gd, const std::string& modelPath) {
    std::string key = stemOf(modelPath) + ".egt";
    {
        std::lock_guard<std::mutex> lk(mu_);
        for (auto it = egt_.begin(); it != egt_.end(); ++it)
            if (it->first == key) {
                auto v = it->second;
                egt_.erase(it);
                egt_.push_back({key, v});  // el último usado, al final
                return v;
            }
    }
    std::shared_ptr<Egt> e;
    std::vector<uint8_t> bytes;
    if (gd.read(key, bytes)) {
        e = std::make_shared<Egt>();
        if (!e->load(bytes.data(), bytes.size())) e.reset();
    }
    std::lock_guard<std::mutex> lk(mu_);
    egt_.push_back({key, e});
    // Los de la cabeza pesan ~10 MB cada uno (los del cuerpo y las manos, mucho menos): hasta 24 MB, los últimos
    // usados (se quitan de la lista los más viejos; los que no existen se quedan como nullptr)
    size_t bytesUsed = 0;
    for (const auto& p : egt_) bytesUsed += p.second ? p.second->delta.size() : 0;
    for (auto it = egt_.begin(); it != egt_.end() && bytesUsed > (24u << 20) && it->second != e;) {
        if (it->second) {
            bytesUsed -= it->second->delta.size();
            it = egt_.erase(it);
        } else {
            ++it;
        }
    }
    return e;
}

std::shared_ptr<const FaceGenControls> FaceGenLibrary::controls(const GameData& gd) {
    std::lock_guard<std::mutex> lk(mu_);
    if (!ctlTried_) {
        ctlTried_ = true;
        std::vector<uint8_t> bytes;
        auto c = std::make_shared<FaceGenControls>();
        if (gd.read("facegen\\si.ctl", bytes) && c->load(bytes.data(), bytes.size())) ctl_ = c;
    }
    return ctl_;
}

void FaceGenLibrary::clear() {
    std::lock_guard<std::mutex> lk(mu_);
    egm_.clear();
    egt_.clear();
    ctl_.reset();
    ctlTried_ = false;
}

// ------------------------------------------------------------------ geometría

int applyFaceGeometry(const Egm& egm, const FaceGenCoords& c, NifModel& m) {
    int changed = 0;
    for (NifShape& sh : m.shapes) {
        if (sh.skinned) {
            size_t nv = sh.rawPositions.size() / 3;
            if (nv == 0 || nv > egm.nv) continue;
            std::vector<float> before = sh.rawPositions;
            egm.apply(c, sh.rawPositions.data(), nv);
            rotateNormals(before, sh.rawPositions, sh.indices, sh.rawNormals);
            // Lo posado se vuelve a calcular al posar; mientras, igual que los datos
            sh.positions = sh.rawPositions;
            sh.normals = sh.rawNormals;
        } else {
            size_t nv = sh.positions.size() / 3;
            if (nv == 0 || nv > egm.nv) continue;
            // Los desplazamientos van en el espacio de los datos: se pasan al del modelo con el giro y la escala
            // de la forma
            NifXform x = sh.local;
            if (sh.parentNode >= 0 && size_t(sh.parentNode) < m.nodes.size()) x = m.nodes[size_t(sh.parentNode)].world * sh.local;
            std::vector<float> d(nv * 3, 0.0f);
            egm.apply(c, d.data(), nv);
            std::vector<float> before = sh.positions;
            for (size_t v = 0; v < nv; ++v) {
                float o[3];
                x.applyDir(&d[v * 3], o);
                for (int k = 0; k < 3; ++k) sh.positions[v * 3 + size_t(k)] += o[k] * x.s;
            }
            rotateNormals(before, sh.positions, sh.indices, sh.normals);
        }
        ++changed;
    }
    return changed;
}

std::string hairEgmModel(const std::string& hairModel, bool hat) {
    std::string m = hairModel;
    size_t dot = m.find_last_of('.');
    if (dot != std::string::npos) m.resize(dot);
    return m + (hat ? "hat.nif" : "nohat.nif");
}

// ------------------------------------------------------------------ textura

bool faceDetailMap(const GameData& gd, const std::string& headModel, const FaceGenCoords& c, uint32_t npcFormId,
                   uint32_t race, bool female, Image& out, std::string* source, bool genericOk) {
    std::vector<uint8_t> bytes;
    // El mapa que exportó el editor del juego para este NPC (con su raza, o el general)
    if (npcFormId && (npcFormId >> 24) == 0) {
        char a[128], b[128];
        std::snprintf(a, sizeof(a), "textures\\characters\\facemods\\fallout3.esm\\%c%08x_%08x_0.dds", female ? 'f' : 'm',
                      race, npcFormId);
        std::snprintf(b, sizeof(b), "textures\\characters\\facemods\\fallout3.esm\\%08x_0.dds", npcFormId);
        for (const char* p : {a, b}) {
            if (p == b && !genericOk) continue;
            Image img;
            if (gd.read(p, bytes) && decodeDds(bytes.data(), bytes.size(), img, 4096) && img.width > 0) {
                out = Image();
                out.width = img.width;
                out.height = img.height;
                out.rgba = std::move(img.rgba);
                if (source) *source = std::string("facemods ") + p;
                return true;
            }
        }
    }
    auto egt = FaceGenLibrary::get().egt(gd, headModel);
    if (!egt) return false;
    std::vector<float> s;
    egt->sum(c.ts, s, true);
    out = Image();
    out.width = egt->w;
    out.height = egt->h;
    out.rgba.assign(size_t(egt->w) * size_t(egt->h) * 4, 255);
    for (size_t i = 0; i < size_t(egt->w) * size_t(egt->h); ++i)
        for (int k = 0; k < 3; ++k) {
            // Medido contra los facemods del juego (f3info facegen-egt): detalle = 128 + Σ/2, filas volteadas
            float v = 128.0f + 0.5f * s[i * 3 + size_t(k)];
            out.rgba[i * 4 + size_t(k)] = uint8_t(std::clamp(v + 0.5f, 0.0f, 255.0f));
        }
    if (source) *source = "egt";
    return true;
}

namespace {

uint16_t to565(const float* c) {
    int r = std::clamp(int(c[0] * 31.0f / 255.0f + 0.5f), 0, 31);
    int g = std::clamp(int(c[1] * 63.0f / 255.0f + 0.5f), 0, 63);
    int b = std::clamp(int(c[2] * 31.0f / 255.0f + 0.5f), 0, 31);
    return uint16_t((r << 11) | (g << 5) | b);
}
void from565(uint16_t v, float* c) {
    c[0] = float((v >> 11) & 31) * 255.0f / 31.0f;
    c[1] = float((v >> 5) & 63) * 255.0f / 63.0f;
    c[2] = float(v & 31) * 255.0f / 31.0f;
}

// Un bloque de 4 × 4: extremos en el eje principal (aproximado por la diagonal de la caja) y cada píxel al color
// más cercano de los cuatro
void encodeBlock(const uint8_t px[16][4], uint8_t* out) {
    float mn[3] = {255, 255, 255}, mx[3] = {0, 0, 0}, mean[3] = {0, 0, 0};
    for (int i = 0; i < 16; ++i)
        for (int k = 0; k < 3; ++k) {
            mn[k] = std::min(mn[k], float(px[i][k]));
            mx[k] = std::max(mx[k], float(px[i][k]));
            mean[k] += px[i][k] / 16.0f;
        }
    // Eje: covarianza con unas iteraciones de potencia
    float cov[6] = {0, 0, 0, 0, 0, 0};
    for (int i = 0; i < 16; ++i) {
        float d[3] = {px[i][0] - mean[0], px[i][1] - mean[1], px[i][2] - mean[2]};
        cov[0] += d[0] * d[0]; cov[1] += d[0] * d[1]; cov[2] += d[0] * d[2];
        cov[3] += d[1] * d[1]; cov[4] += d[1] * d[2]; cov[5] += d[2] * d[2];
    }
    float ax[3] = {mx[0] - mn[0], mx[1] - mn[1], mx[2] - mn[2]};
    for (int it = 0; it < 4; ++it) {
        float n[3] = {cov[0] * ax[0] + cov[1] * ax[1] + cov[2] * ax[2], cov[1] * ax[0] + cov[3] * ax[1] + cov[4] * ax[2],
                      cov[2] * ax[0] + cov[4] * ax[1] + cov[5] * ax[2]};
        float l = std::max({std::fabs(n[0]), std::fabs(n[1]), std::fabs(n[2])});
        if (l < 1e-6f) break;
        for (int k = 0; k < 3; ++k) ax[k] = n[k] / l;
    }
    float lo = 1e30f, hi = -1e30f;
    for (int i = 0; i < 16; ++i) {
        float t = (px[i][0] - mean[0]) * ax[0] + (px[i][1] - mean[1]) * ax[1] + (px[i][2] - mean[2]) * ax[2];
        lo = std::min(lo, t);
        hi = std::max(hi, t);
    }
    float l2 = ax[0] * ax[0] + ax[1] * ax[1] + ax[2] * ax[2];
    float e0[3], e1[3];
    for (int k = 0; k < 3; ++k) {
        e0[k] = l2 > 1e-12f ? mean[k] + ax[k] * hi / l2 : mean[k];
        e1[k] = l2 > 1e-12f ? mean[k] + ax[k] * lo / l2 : mean[k];
    }
    uint16_t c0 = to565(e0), c1 = to565(e1);
    if (c0 < c1) std::swap(c0, c1);
    uint32_t bits = 0;
    if (c0 != c1) {
        float pal[4][3];
        from565(c0, pal[0]);
        from565(c1, pal[1]);
        for (int k = 0; k < 3; ++k) {
            pal[2][k] = (2 * pal[0][k] + pal[1][k]) / 3;
            pal[3][k] = (pal[0][k] + 2 * pal[1][k]) / 3;
        }
        for (int i = 0; i < 16; ++i) {
            int best = 0;
            float bd = 1e30f;
            for (int p = 0; p < 4; ++p) {
                float d = 0;
                for (int k = 0; k < 3; ++k) d += (px[i][k] - pal[p][k]) * (px[i][k] - pal[p][k]);
                if (d < bd) { bd = d; best = p; }
            }
            bits |= uint32_t(best) << (2 * i);
        }
    }
    out[0] = uint8_t(c0);
    out[1] = uint8_t(c0 >> 8);
    out[2] = uint8_t(c1);
    out[3] = uint8_t(c1 >> 8);
    for (int k = 0; k < 4; ++k) out[4 + k] = uint8_t(bits >> (8 * k));
}

void put32(std::vector<uint8_t>& v, size_t o, uint32_t x) {
    for (int k = 0; k < 4; ++k) v[o + size_t(k)] = uint8_t(x >> (8 * k));
}

}  // namespace

std::vector<uint8_t> encodeDxt1Dds(const Image& img) {
    int w = img.width, h = img.height;
    if (w <= 0 || h <= 0 || img.rgba.size() < size_t(w) * size_t(h) * 4) return {};
    int mips = 1;
    for (int a = w, b = h; a > 1 || b > 1; a = std::max(1, a / 2), b = std::max(1, b / 2)) ++mips;
    std::vector<uint8_t> out(128, 0);
    std::memcpy(out.data(), "DDS ", 4);
    put32(out, 4, 124);
    put32(out, 8, 0x1 | 0x2 | 0x4 | 0x1000 | 0x20000 | 0x80000);  // caps, alto, ancho, formato, mips, tamaño
    put32(out, 12, uint32_t(h));
    put32(out, 16, uint32_t(w));
    put32(out, 20, uint32_t(((w + 3) / 4) * ((h + 3) / 4) * 8));
    put32(out, 28, uint32_t(mips));
    put32(out, 76, 32);
    put32(out, 80, 0x4);         // DDPF_FOURCC
    put32(out, 84, 0x31545844);  // "DXT1"
    put32(out, 108, 0x1000 | 0x400000 | 0x8);  // textura, con mips, compleja
    std::vector<uint8_t> level = img.rgba;
    int lw = w, lh = h;
    for (int m = 0; m < mips; ++m) {
        int bw = (lw + 3) / 4, bh = (lh + 3) / 4;
        size_t base = out.size();
        out.resize(base + size_t(bw) * size_t(bh) * 8);
        for (int by = 0; by < bh; ++by)
            for (int bx = 0; bx < bw; ++bx) {
                uint8_t px[16][4];
                for (int y = 0; y < 4; ++y)
                    for (int x = 0; x < 4; ++x) {
                        int X = std::min(bx * 4 + x, lw - 1), Y = std::min(by * 4 + y, lh - 1);
                        std::memcpy(px[y * 4 + x], &level[(size_t(Y) * size_t(lw) + size_t(X)) * 4], 4);
                    }
                encodeBlock(px, &out[base + (size_t(by) * size_t(bw) + size_t(bx)) * 8]);
            }
        if (lw == 1 && lh == 1) break;
        int nw = std::max(1, lw / 2), nh = std::max(1, lh / 2);
        std::vector<uint8_t> next(size_t(nw) * size_t(nh) * 4);
        for (int y = 0; y < nh; ++y)
            for (int x = 0; x < nw; ++x)
                for (int k = 0; k < 4; ++k) {
                    int s = 0, n = 0;
                    for (int dy = 0; dy < 2; ++dy)
                        for (int dx = 0; dx < 2; ++dx) {
                            int X = std::min(x * 2 + dx, lw - 1), Y = std::min(y * 2 + dy, lh - 1);
                            s += level[(size_t(Y) * size_t(lw) + size_t(X)) * 4 + size_t(k)];
                            ++n;
                        }
                    next[(size_t(y) * size_t(nw) + size_t(x)) * 4 + size_t(k)] = uint8_t((s + n / 2) / n);
                }
        level.swap(next);
        lw = nw;
        lh = nh;
    }
    return out;
}

std::string bakeFaceTexture(const GameData& gd, const std::string& baseTexture, const std::string& headModel,
                            const FaceGenCoords& c, uint32_t npcFormId, uint32_t race, bool female, int maxSize,
                            std::string* source, bool genericOk) {
    std::string base = BsaArchive::normalize(baseTexture);
    if (base.empty()) return "";
    if (base.rfind("textures\\", 0) != 0) base = "textures\\" + base;
    // Huella: textura, cabeza, coordenadas de textura y de qué NPC es (por si hay mapa ya hecho)
    uint64_t hsh = 1469598103934665603ull;
    hsh = fnv(hsh, base.data(), base.size());
    std::string hm = lower(headModel);
    hsh = fnv(hsh, hm.data(), hm.size());
    hsh = fnv(hsh, c.ts, sizeof(c.ts));
    uint32_t ids[5] = {npcFormId, race, female ? 1u : 0u, uint32_t(maxSize), genericOk ? 1u : 0u};
    hsh = fnv(hsh, ids, sizeof(ids));
    char path[64];
    std::snprintf(path, sizeof(path), "textures\\facegen\\%016llx.dds", static_cast<unsigned long long>(hsh));
    if (gd.exists(path)) {
        if (source) *source = "ya horneada";
        return path;
    }

    std::vector<uint8_t> bytes;
    Image img;
    if (!gd.read(base, bytes) || !decodeDds(bytes.data(), bytes.size(), img, maxSize) || img.width < 4 ||
        img.height < 4 || (img.width % 4) || (img.height % 4))
        return "";
    Image detail;
    if (!faceDetailMap(gd, headModel, c, npcFormId, race, female, detail, source, genericOk)) return "";
    // base + 2 · (detalle - 0,5), como los shaders de piel del juego (SKIN2000.pso: add r, FaceGenMap0, -0.5; mad r, r, 2,
    // BaseMap), con el detalle muestreado (bilineal) a la resolución de la base. Multiplicando, la piel oscura salía clara
    int W = img.width, H = img.height, dw = detail.width, dh = detail.height;
    for (int y = 0; y < H; ++y) {
        float fy = (float(y) + 0.5f) * float(dh) / float(H) - 0.5f;
        int y0 = std::clamp(int(std::floor(fy)), 0, dh - 1), y1 = std::min(y0 + 1, dh - 1);
        float ty = std::clamp(fy - float(y0), 0.0f, 1.0f);
        for (int x = 0; x < W; ++x) {
            float fx = (float(x) + 0.5f) * float(dw) / float(W) - 0.5f;
            int x0 = std::clamp(int(std::floor(fx)), 0, dw - 1), x1 = std::min(x0 + 1, dw - 1);
            float tx = std::clamp(fx - float(x0), 0.0f, 1.0f);
            uint8_t* o = &img.rgba[(size_t(y) * size_t(W) + size_t(x)) * 4];
            for (int k = 0; k < 3; ++k) {
                auto at = [&](int X, int Y) { return float(detail.rgba[(size_t(Y) * size_t(dw) + size_t(X)) * 4 + size_t(k)]); };
                float d = (at(x0, y0) * (1 - tx) + at(x1, y0) * tx) * (1 - ty) + (at(x0, y1) * (1 - tx) + at(x1, y1) * tx) * ty;
                float v = float(o[k]) + 2.0f * d - 255.0f;
                o[k] = uint8_t(std::clamp(v + 0.5f, 0.0f, 255.0f));
            }
        }
    }
    std::vector<uint8_t> dds = encodeDxt1Dds(img);
    if (dds.empty()) return "";
    gd.putGenerated(path, std::move(dds));
    return path;
}

// ------------------------------------------------------------------ estado de la partida

static thread_local FaceState* tlFaces = nullptr;

FaceState& FaceState::get() {
    static FaceState s;
    return tlFaces ? *tlFaces : s;
}

std::shared_ptr<void> FaceState::apart() {
    FaceState* prev = tlFaces;
    tlFaces = new FaceState;
    return std::shared_ptr<void>(tlFaces, [prev](void* p) { tlFaces = prev, delete static_cast<FaceState*>(p); });
}

bool FaceState::playerLook(ActorLook& out) const {
    std::lock_guard<std::mutex> lk(mu_);
    if (!hasPlayer_) return false;
    out = player_;
    return true;
}

void FaceState::setPlayerLook(const ActorLook& look) {
    std::lock_guard<std::mutex> lk(mu_);
    player_ = look;
    player_.hasFace = player_.withRace = true;
    hasPlayer_ = true;
    playerRev_ = ++rev_;
}

void FaceState::ensurePlayer(const EsmFile& esm) {
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (hasPlayer_) return;
    }
    const Record* p = esm.byFormId(kFacePlayerNpc);
    ActorLook l;
    if (!p || !readNpcLook(esm, *p, l)) return;
    addRaceTone(esm, l);  // el jugador, siempre con la raza dentro: lo que dan el editor y las partidas guardadas
    std::lock_guard<std::mutex> lk(mu_);
    if (hasPlayer_) return;
    player_ = l;
    hasPlayer_ = true;
}

bool FaceState::agePlayer(const EsmFile& esm, int steps) {
    ensurePlayer(esm);
    std::lock_guard<std::mutex> lk(mu_);
    if (!hasPlayer_) return false;
    uint32_t r = player_.race;
    for (int i = 0; i < std::abs(steps); ++i) {
        RaceInfo ri;
        if (!readRace(esm, r, ri)) break;
        uint32_t next = steps < 0 ? ri.younger : ri.older;
        if (!next) break;
        r = next;
    }
    if (r == player_.race) return false;
    player_.race = r;
    playerRev_ = ++rev_;
    return true;
}

bool FaceState::setPlayerFemale(const EsmFile& esm, bool female) {
    ensurePlayer(esm);
    std::lock_guard<std::mutex> lk(mu_);
    if (!hasPlayer_ || player_.female == female) return false;
    player_.female = female;
    if (female)  // sin barba
        player_.headParts.erase(std::remove_if(player_.headParts.begin(), player_.headParts.end(),
                                               [&](uint32_t h) { return isBeard(esm, h); }),
                                player_.headParts.end());
    swapSexParts(esm, player_.headParts, female);
    RaceInfo ri;
    if (readRace(esm, player_.race, ri)) {
        int i = female ? 1 : 0;
        if (ri.hasFace[i]) player_.face = ri.face[i], player_.hasFace = player_.withRace = true;
        if (ri.defaultHair[i]) player_.hair = ri.defaultHair[i];
    }
    playerRev_ = ++rev_;
    return true;
}

void FaceState::setPlayerYoung(bool young) {
    std::lock_guard<std::mutex> lk(mu_);
    if (young_ == young) return;
    young_ = young;
    playerRev_ = ++rev_;
}

bool FaceState::playerYoung() const {
    std::lock_guard<std::mutex> lk(mu_);
    return young_;
}

FaceState::Npc& FaceState::npc(uint32_t base) {
    for (Npc& n : npcs_)
        if (n.base == base) return n;
    npcs_.push_back(Npc());
    npcs_.back().base = base;
    return npcs_.back();
}

void FaceState::matchRace(const EsmFile& esm, uint32_t npcBase, const ActorLook& src) {
    if (npcBase == kFacePlayerNpc) return;
    // Edad del NPC: ¿su raza del ESM es la "vieja" o la "joven" de otra?
    int age = 0;
    ActorLook mine;
    if (const Record* r = esm.byFormId(npcBase); r && readNpcLook(esm, *r, mine))
        for (const Record& rr : esm.records()) {
            if (rr.type != fourcc("RACE")) continue;
            RaceInfo ri;
            if (!readRace(esm, rr.formId, ri)) continue;
            if (ri.older == mine.race) { age = 1; break; }
            if (ri.younger == mine.race) { age = -1; break; }
        }
    // La raza de src llevada a la edad del NPC: primero a la adulta (la vieja de una de niño, la joven de una vieja)
    uint32_t race = src.race;
    RaceInfo si;
    if (readRace(esm, race, si)) {
        if (si.child && si.older) race = si.older;
        else
            for (const Record& rr : esm.records()) {
                RaceInfo ri;
                if (rr.type == fourcc("RACE") && readRace(esm, rr.formId, ri) && ri.older == race && !ri.child) {
                    race = rr.formId;
                    break;
                }
            }
        RaceInfo ai;
        if (age != 0 && readRace(esm, race, ai)) {
            uint32_t t = age > 0 ? ai.older : ai.younger;
            if (t) race = t;
        }
    }
    std::lock_guard<std::mutex> lk(mu_);
    Npc& n = npc(npcBase);
    n.hasRace = true;
    n.race = race;
    n.rev = ++rev_;
}

void FaceState::matchFaceGeometry(const EsmFile& esm, uint32_t npcBase, const ActorLook& src, float percent) {
    if (npcBase == kFacePlayerNpc) return;
    ActorLook mine;
    const Record* r = esm.byFormId(npcBase);
    if (!r || !readNpcLook(esm, *r, mine)) return;
    float t = std::clamp(percent / 100.0f, 0.0f, 1.0f);
    std::lock_guard<std::mutex> lk(mu_);
    Npc& n = npc(npcBase);
    FaceGenCoords cur = n.hasFace ? n.face : mine.face;
    for (int i = 0; i < kFaceGS; ++i) cur.gs[i] += (src.face.gs[i] - cur.gs[i]) * t;
    for (int i = 0; i < kFaceGA; ++i) cur.ga[i] += (src.face.ga[i] - cur.ga[i]) * t;
    n.hasFace = true;
    n.face = cur;
    n.rev = ++rev_;
}

bool FaceState::lookFor(const EsmFile& esm, uint32_t npcBase, ActorLook& out) const {
    if (npcBase == kFacePlayerNpc) {
        bool young;
        {
            std::lock_guard<std::mutex> lk(mu_);
            if (!hasPlayer_) return false;
            out = player_;
            young = young_;
        }
        if (young) {
            // Pelo por defecto: el de la raza (DNAM) o el primero de su lista que sirva para el sexo
            RaceInfo ri;
            if (readRace(esm, out.race, ri)) {
                uint32_t h = ri.defaultHair[out.female ? 1 : 0];
                if (!h)
                    for (uint32_t c : ri.hairs) {
                        const Record* hr = esm.byFormId(c);
                        std::vector<SubRecord> subs;
                        std::vector<uint8_t> scratch;
                        if (!hr || !esm.subRecords(*hr, subs, scratch)) continue;
                        uint8_t f = 0;
                        for (const SubRecord& s : subs)
                            if (s.type == fourcc("DATA") && s.size >= 1) f = s.data[0];
                        if (f & (out.female ? 0x4 : 0x2)) continue;  // no es para este sexo
                        h = c;
                        break;
                    }
                if (h) out.hair = h;
            }
        }
        // De niño o de mujer, sin barba
        RaceInfo cur;
        if (young || out.female || (readRace(esm, out.race, cur) && cur.child))
            out.headParts.erase(std::remove_if(out.headParts.begin(), out.headParts.end(),
                                               [&](uint32_t h) { return isBeard(esm, h); }),
                                out.headParts.end());
        return true;
    }
    Npc n;
    {
        std::lock_guard<std::mutex> lk(mu_);
        bool found = false;
        for (const Npc& x : npcs_)
            if (x.base == npcBase) { n = x; found = true; break; }
        if (!found) return false;
    }
    const Record* r = esm.byFormId(npcBase);
    if (!r || !readNpcLook(esm, *r, out)) return false;
    if (n.hasRace) out.race = n.race;
    if (n.hasFace) {
        std::memcpy(out.face.gs, n.face.gs, sizeof(out.face.gs));
        std::memcpy(out.face.ga, n.face.ga, sizeof(out.face.ga));
        out.hasFace = true;
    }
    return true;
}

uint32_t FaceState::revision() const {
    std::lock_guard<std::mutex> lk(mu_);
    return rev_;
}

std::vector<uint32_t> FaceState::changedSince(uint32_t rev) const {
    std::lock_guard<std::mutex> lk(mu_);
    std::vector<uint32_t> out;
    if (playerRev_ > rev) out.push_back(kFacePlayerNpc);
    for (const Npc& n : npcs_)
        if (n.rev > rev) out.push_back(n.base);
    return out;
}

namespace {
void putCoords(std::ostringstream& o, const float* v, int n) {
    for (int i = 0; i < n; ++i) o << ' ' << v[i];
}
bool getCoords(std::istringstream& in, float* v, int n) {
    for (int i = 0; i < n; ++i)
        if (!(in >> v[i])) return false;
    return true;
}
}  // namespace

std::string FaceState::save() const {
    std::lock_guard<std::mutex> lk(mu_);
    std::ostringstream o;
    o.precision(7);
    o << "caras 1\n";
    if (hasPlayer_) {
        const ActorLook& p = player_;
        o << std::hex << "jugador " << p.race << ' ' << (p.female ? 1 : 0) << ' ' << p.hair << ' ' << p.eyes << ' '
          << (young_ ? 1 : 0) << ' ' << (p.hasHairColor ? 1 : 0) << std::dec;
        putCoords(o, p.hairColor, 3);
        putCoords(o, p.face.gs, kFaceGS);
        putCoords(o, p.face.ga, kFaceGA);
        putCoords(o, p.face.ts, kFaceTS);
        o << '\n';
        if (!p.headParts.empty()) {  // barba y demás partes de la cabeza (HDPT)
            o << "partes" << std::hex;
            for (uint32_t h : p.headParts) o << ' ' << h;
            o << std::dec << '\n';
        }
    }
    for (const Npc& n : npcs_) {
        o << std::hex << "npc " << n.base << ' ' << (n.hasRace ? n.race : 0) << ' ' << (n.hasFace ? 1 : 0) << std::dec;
        if (n.hasFace) {
            putCoords(o, n.face.gs, kFaceGS);
            putCoords(o, n.face.ga, kFaceGA);
        }
        o << '\n';
    }
    return o.str();
}

std::string FaceState::visit(const std::string& theirs, const std::string& mine) {
    std::string out = "caras 1\n";
    for (const bool own : {true, false}) {
        std::istringstream all(own ? mine : theirs);
        std::string line;
        while (std::getline(all, line))
            if (own ? line.rfind("jugador ", 0) == 0 || line.rfind("partes", 0) == 0 : line.rfind("npc ", 0) == 0) out += line + "\n";
    }
    return out;
}

bool FaceState::load(const std::string& text) {
    std::istringstream all(text);
    std::string line;
    if (!std::getline(all, line) || line.rfind("caras 1", 0) != 0) return false;
    bool hasPlayer = false, young = false;
    ActorLook p;
    std::vector<Npc> npcs;
    while (std::getline(all, line)) {
        std::istringstream in(line);
        std::string kind;
        in >> kind;
        if (kind == "jugador") {
            int fem = 0, yg = 0, hc = 0;
            in >> std::hex >> p.race >> fem >> p.hair >> p.eyes >> yg >> hc >> std::dec;
            p.female = fem != 0;
            young = yg != 0;
            p.hasHairColor = hc != 0;
            p.hasFace = p.withRace = true;  // también las partidas de antes: el tono del jugador no cambia al cargar
            if (!getCoords(in, p.hairColor, 3) || !getCoords(in, p.face.gs, kFaceGS) ||
                !getCoords(in, p.face.ga, kFaceGA) || !getCoords(in, p.face.ts, kFaceTS))
                return false;
            hasPlayer = true;
        } else if (kind == "partes") {
            uint32_t h;
            p.headParts.clear();
            while (in >> std::hex >> h) p.headParts.push_back(h);
        } else if (kind == "npc") {
            Npc n;
            int hf = 0;
            in >> std::hex >> n.base >> n.race >> hf >> std::dec;
            n.hasRace = n.race != 0;
            n.hasFace = hf != 0;
            if (n.hasFace && (!getCoords(in, n.face.gs, kFaceGS) || !getCoords(in, n.face.ga, kFaceGA))) return false;
            npcs.push_back(n);
        }
    }
    std::lock_guard<std::mutex> lk(mu_);
    hasPlayer_ = hasPlayer;
    player_ = p;
    young_ = young;
    npcs_ = npcs;
    ++rev_;
    playerRev_ = rev_;
    for (Npc& n : npcs_) n.rev = rev_;
    return true;
}

void FaceState::reset() {
    std::lock_guard<std::mutex> lk(mu_);
    hasPlayer_ = young_ = false;
    player_ = ActorLook();
    npcs_.clear();
    playerRev_ = ++rev_;
}

std::string describeLook(const EsmFile& esm, const ActorLook& l) {
    auto ed = [&](uint32_t id) {
        const Record* r = id ? esm.byFormId(id) : nullptr;
        return r ? esm.editorId(*r) : std::string(id ? "?" : "-");
    };
    char buf[256];
    std::snprintf(buf, sizeof(buf), "raza %s, %s, pelo %s, ojos %s%s", ed(l.race).c_str(), l.female ? "mujer" : "hombre",
                  ed(l.hair).c_str(), ed(l.eyes).c_str(), l.hasFace ? "" : ", sin FaceGen");
    std::string out = buf;
    for (uint32_t h : l.headParts) out += ", " + ed(h);
    if (l.hasHairColor) {
        char c[48];
        std::snprintf(c, sizeof(c), ", color de pelo %d,%d,%d", int(l.hairColor[0] * 255 + 0.5f),
                      int(l.hairColor[1] * 255 + 0.5f), int(l.hairColor[2] * 255 + 0.5f));
        out += c;
    }
    return out;
}

}  // namespace f3
