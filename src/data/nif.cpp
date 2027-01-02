#include "nif.h"

#include <cstdio>
#include <array>
#include <cctype>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
#include <map>
#include <set>

#include "data/bsa.h"

namespace f3 {

NifXform NifXform::operator*(const NifXform& c) const {
    NifXform o;
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
            o.r[i * 3 + j] = r[i * 3 + 0] * c.r[0 * 3 + j] + r[i * 3 + 1] * c.r[1 * 3 + j] + r[i * 3 + 2] * c.r[2 * 3 + j];
    for (int i = 0; i < 3; ++i)
        o.t[i] = t[i] + s * (r[i * 3 + 0] * c.t[0] + r[i * 3 + 1] * c.t[1] + r[i * 3 + 2] * c.t[2]);
    o.s = s * c.s;
    return o;
}

NifXform NifXform::inverse() const {
    NifXform o;
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) o.r[i * 3 + j] = r[j * 3 + i];
    o.s = s != 0 ? 1.0f / s : 1.0f;
    for (int i = 0; i < 3; ++i)
        o.t[i] = -o.s * (o.r[i * 3 + 0] * t[0] + o.r[i * 3 + 1] * t[1] + o.r[i * 3 + 2] * t[2]);
    return o;
}

void NifXform::apply(const float* in, float* out) const {
    float v[3];
    for (int i = 0; i < 3; ++i) v[i] = t[i] + s * (r[i * 3 + 0] * in[0] + r[i * 3 + 1] * in[1] + r[i * 3 + 2] * in[2]);
    out[0] = v[0]; out[1] = v[1]; out[2] = v[2];
}

void NifXform::applyDir(const float* in, float* out) const {
    float v[3];
    for (int i = 0; i < 3; ++i) v[i] = r[i * 3 + 0] * in[0] + r[i * 3 + 1] * in[1] + r[i * 3 + 2] * in[2];
    out[0] = v[0]; out[1] = v[1]; out[2] = v[2];
}

int NifModel::findNode(const std::string& name) const {
    for (size_t i = 0; i < nodes.size(); ++i) {
        const std::string& n = nodes[i].name;
        if (n.size() != name.size()) continue;
        bool eq = true;
        for (size_t k = 0; k < n.size() && eq; ++k) eq = std::tolower(uint8_t(n[k])) == std::tolower(uint8_t(name[k]));
        if (eq) return int(i);
    }
    return -1;
}

// Las chapas viejas (las casas de Megaton, las chabolas), cada una con su brillo: unas mates, otras a medias y pocas como el acero.
// Una casa es una sola malla: las planchas son sus trozos sueltos, y a cada una le toca según dónde está, siempre lo mismo. Va en el
// tamaño de la w de las tangentes, que del signo ya se usa el lado: 127 es el brillo entero (steelAt en android/relief_gl.h)
static void weatherPlates(NifShape& sh) {
    const size_t nv = sh.positions.size() / 3;
    if (sh.tangents.size() != nv * 4 || sh.normals.size() != nv * 3) return;
    std::vector<uint32_t> top(nv);
    for (size_t v = 0; v < nv; ++v) top[v] = uint32_t(v);
    auto root = [&](uint32_t v) {
        while (top[v] != v) v = top[v] = top[top[v]];
        return v;
    };
    // Los vértices repetidos por la costura de la textura son la misma chapa; los del canto, que miran a otro lado, también se juntan por sus triángulos
    std::map<std::array<int, 6>, uint32_t> same;
    for (size_t v = 0; v < nv; ++v) {
        std::array<int, 6> k;
        for (size_t c = 0; c < 3; ++c) k[c] = int(std::lround(sh.positions[v * 3 + c] * 8)), k[c + 3] = int(std::lround(sh.normals[v * 3 + c] * 8));
        const auto [it, fresh] = same.emplace(k, uint32_t(v));
        if (!fresh) top[root(uint32_t(v))] = root(it->second);
    }
    for (size_t t = 0; t + 2 < sh.indices.size(); t += 3)
        for (size_t c = 1; c < 3; ++c) top[root(sh.indices[t + c])] = root(sh.indices[t]);
    std::vector<std::array<float, 4>> mid(nv, {0, 0, 0, 0});
    for (size_t v = 0; v < nv; ++v) {
        std::array<float, 4>& m = mid[root(uint32_t(v))];
        for (size_t c = 0; c < 3; ++c) m[c] += sh.positions[v * 3 + c];
        m[3] += 1;
    }
    for (size_t v = 0; v < nv; ++v) {
        const std::array<float, 4>& m = mid[root(uint32_t(v))];
        uint32_t h = 2166136261u;
        for (size_t c = 0; c < 3; ++c) h = (h ^ uint32_t(int(std::lround(m[c] / m[3])))) * 16777619u, h ^= h >> 15;
        h *= 2654435761u, h ^= h >> 16;
        const float luck = float(h & 0xFFFF) / 65535.0f;
        const float shine = luck < 0.45f ? 0.03f : 0.03f + 0.97f * std::pow((luck - 0.45f) / 0.55f, 1.6f);
        const int w = std::clamp(int(std::lround(shine * 127)), 1, 127);
        sh.tangents[v * 4 + 3] = int8_t(sh.tangents[v * 4 + 3] < 0 ? -w : w);
    }
}

void turnTangents(const NifXform& x, const std::vector<int8_t>& in, std::vector<int8_t>& out) {
    out.resize(in.size());
    const float* r = x.r;
    const float det = (r[0] * (r[4] * r[8] - r[5] * r[7]) - r[1] * (r[3] * r[8] - r[5] * r[6]) + r[2] * (r[3] * r[7] - r[4] * r[6])) * x.s;
    for (size_t i = 0; i + 3 < in.size(); i += 4) {
        const float t[3] = {float(in[i]), float(in[i + 1]), float(in[i + 2])};
        float o[3];
        x.applyDir(t, o);
        const float len = std::sqrt(o[0] * o[0] + o[1] * o[1] + o[2] * o[2]);
        for (size_t k = 0; k < 3; ++k) out[i + k] = len > 0 ? int8_t(std::lround(o[k] / len * 127.0f)) : int8_t(0);
        out[i + 3] = int8_t(det < 0 ? -in[i + 3] : in[i + 3]);
    }
}

void poseSkinnedShapes(NifModel& model, BonePoseFn pose, const void* ctx) {
    for (NifShape& sh : model.shapes) {
        if (!sh.skinned) continue;
        const NifSkin& sk = sh.skin;
        size_t nb = sk.bones.size();
        std::vector<NifXform> m(nb);
        for (size_t b = 0; b < nb; ++b) {
            NifXform world;
            if (!pose || !pose(ctx, sk.bones[b], world)) {
                int n = model.findNode(sk.bones[b]);
                for (size_t i = 0; b < sk.boneBlock.size() && i < model.nodes.size(); ++i)
                    if (model.nodes[i].block == sk.boneBlock[b] && model.nodes[i].name == sk.bones[b]) n = int(i);
                if (n >= 0) world = model.nodes[size_t(n)].world;
            }
            m[b] = world * sk.boneSkin[b];  // la global (raíz -> piel) no se aplica: el hueso ya da el mundo
        }
        size_t nv = sh.rawPositions.size() / 3;
        sh.positions.assign(nv * 3, 0.0f);
        bool nrm = sh.rawNormals.size() == nv * 3;
        if (nrm) sh.normals.assign(nv * 3, 0.0f);
        const bool tan = sh.rawTangents.size() == nv * 4;
        if (tan) sh.tangents.assign(nv * 4, 0);
        for (size_t v = 0; v < nv; ++v) {
            float tot = 0, side[3] = {0, 0, 0};
            for (int k = 0; k < 4; ++k) {
                float w = sk.vWeight[v * 4 + k];
                if (w <= 0) continue;
                const NifXform& x = m[sk.vBone[v * 4 + k]];
                float p[3], n[3];
                x.apply(&sh.rawPositions[v * 3], p);
                for (int c = 0; c < 3; ++c) sh.positions[v * 3 + c] += p[c] * w;
                if (nrm) {
                    x.applyDir(&sh.rawNormals[v * 3], n);
                    for (int c = 0; c < 3; ++c) sh.normals[v * 3 + c] += n[c] * w;
                }
                if (tan) {
                    const float t[3] = {float(sh.rawTangents[v * 4]), float(sh.rawTangents[v * 4 + 1]), float(sh.rawTangents[v * 4 + 2])};
                    x.applyDir(t, n);
                    for (int c = 0; c < 3; ++c) side[c] += n[c] * w;
                }
                tot += w;
            }
            if (tot > 0 && tot != 1) {
                for (int c = 0; c < 3; ++c) sh.positions[v * 3 + c] /= tot;
            } else if (tot == 0) {
                std::memcpy(&sh.positions[v * 3], &sh.rawPositions[v * 3], 12);
            }
            if (tan) {
                const float len = std::sqrt(side[0] * side[0] + side[1] * side[1] + side[2] * side[2]);
                for (size_t c = 0; c < 3; ++c) sh.tangents[v * 4 + c] = len > 0 ? int8_t(std::lround(side[c] / len * 127.0f)) : int8_t(0);
                sh.tangents[v * 4 + 3] = sh.rawTangents[v * 4 + 3];
            }
        }
    }
}

namespace {

struct Reader {
    const uint8_t* p;
    size_t len;
    size_t pos = 0;
    bool bad = false;

    bool need(size_t n) {
        if (pos + n > len) { bad = true; return false; }
        return true;
    }
    uint8_t u8() { if (!need(1)) return 0; return p[pos++]; }
    uint16_t u16() { if (!need(2)) return 0; uint16_t v; std::memcpy(&v, p + pos, 2); pos += 2; return v; }
    uint32_t u32() { if (!need(4)) return 0; uint32_t v; std::memcpy(&v, p + pos, 4); pos += 4; return v; }
    int32_t i32() { return int32_t(u32()); }
    float f32() { if (!need(4)) return 0; float v; std::memcpy(&v, p + pos, 4); pos += 4; return v; }
    void skip(size_t n) { if (need(n)) pos += n; }
    std::string sized() {
        uint32_t n = u32();
        if (!need(n)) return {};
        std::string s(reinterpret_cast<const char*>(p + pos), n);
        pos += n;
        return s;
    }
    std::string shortStr() {
        uint8_t n = u8();
        if (!need(n)) return {};
        std::string s(reinterpret_cast<const char*>(p + pos), n);
        pos += n;
        while (!s.empty() && s.back() == '\0') s.pop_back();
        return s;
    }
    void floats(std::vector<float>& v, size_t n) {
        if (!need(n * 4)) return;
        size_t old = v.size();
        v.resize(old + n);
        std::memcpy(v.data() + old, p + pos, n * 4);
        pos += n * 4;
    }
};

using Xform = NifXform;

struct AvObject {
    int32_t name = -1;
    uint32_t flags = 0;
    Xform xf;
    std::vector<int32_t> properties;
    std::vector<int32_t> extras;   // extra data
};

void setErr(std::string* e, const std::string& m) {
    if (e) *e = m;
}

bool endsWith(const std::string& s, const char* suf) {
    size_t n = std::strlen(suf);
    return s.size() >= n && s.compare(s.size() - n, n, suf) == 0;
}

// NiObjectNET + NiAVObject (Fallout 3: flags de 32 bits, lista de propiedades)
void readAvObject(Reader& r, AvObject& o) {
    o.name = r.i32();              // nombre (índice en la tabla de cadenas)
    uint32_t nExtra = r.u32();
    if (nExtra > 256) { r.bad = true; return; }
    for (uint32_t i = 0; i < nExtra; ++i) o.extras.push_back(r.i32());
    r.i32();                       // controlador
    o.flags = r.u32();
    o.xf.t[0] = r.f32(); o.xf.t[1] = r.f32(); o.xf.t[2] = r.f32();
    for (float& v : o.xf.r) v = r.f32();
    o.xf.s = r.f32();
    uint32_t nProps = r.u32();
    if (nProps > 64) { r.bad = true; return; }
    for (uint32_t i = 0; i < nProps; ++i) o.properties.push_back(r.i32());
    r.i32();                       // objeto de colisión
}

using Header = NifBlocks;

// minBs: BS version más antigua que se acepta. Los modelos piden la 34; algunas animaciones de criaturas
// (cucarachas, torretas, eyebots...) vienen con la 32 o la 33, y sus bloques de animación son iguales.
bool parseHeader(const uint8_t* data, size_t size, Header& h, std::string* error, uint32_t minBs = 34) {
    Reader r{data, size};
    // Línea de texto de la cabecera
    const char* nl = static_cast<const char*>(std::memchr(data, '\n', size < 128 ? size : 128));
    if (!nl) { setErr(error, "no es un NIF"); return false; }
    r.pos = size_t(nl - reinterpret_cast<const char*>(data)) + 1;
    uint32_t version = r.u32();
    if (version != 0x14020007) { setErr(error, "versión NIF no soportada"); return false; }
    r.u8();                         // endian
    uint32_t userVersion = r.u32();
    uint32_t numBlocks = r.u32();
    uint32_t bsVersion = 0;
    if (userVersion >= 10) {
        bsVersion = r.u32();
        r.shortStr(); r.shortStr(); r.shortStr();  // autor, scripts de exportación
    }
    if (bsVersion < minBs || bsVersion > 34) { setErr(error, "BS version " + std::to_string(bsVersion) + " no es de Fallout 3"); return false; }
    uint16_t numTypes = r.u16();
    h.typeNames.resize(numTypes);
    for (auto& t : h.typeNames) t = r.sized();
    h.blockType.resize(numBlocks);
    for (auto& t : h.blockType) t = r.u16() & 0x7FFF;
    h.blockSize.resize(numBlocks);
    for (auto& s : h.blockSize) s = r.u32();
    uint32_t numStrings = r.u32();
    r.u32();  // longitud máxima
    for (uint32_t i = 0; i < numStrings && !r.bad; ++i) h.strings.push_back(r.sized());
    uint32_t numGroups = r.u32();
    r.skip(size_t(numGroups) * 4);
    if (r.bad) { setErr(error, "cabecera NIF truncada"); return false; }

    h.blockStart.resize(numBlocks);
    size_t pos = r.pos;
    for (uint32_t i = 0; i < numBlocks; ++i) {
        if (h.blockType[i] >= numTypes) { setErr(error, "tipo de bloque inválido"); return false; }
        h.blockStart[i] = pos;
        pos += h.blockSize[i];
    }
    if (pos > size) { setErr(error, "bloques NIF truncados"); return false; }
    return true;
}

}  // namespace

bool readNifBlocks(const uint8_t* data, size_t size, NifBlocks& out, std::string* error) {
    out = {};
    return parseHeader(data, size, out, error);
}

bool dumpNifBlocks(const uint8_t* data, size_t size, const std::string& type, std::string& out) {
    Header h;
    if (!parseHeader(data, size, h, nullptr)) return false;
    char line[128];
    for (size_t b = 0; b < h.blockType.size(); ++b) {
        const std::string& t = h.typeNames[h.blockType[b]];
        if (!type.empty() && t != type) continue;
        std::snprintf(line, sizeof(line), "bloque %zu %s (%u bytes)\n", b, t.c_str(), h.blockSize[b]);
        out += line;
        const uint8_t* p = data + h.blockStart[b];
        for (uint32_t i = 0; i < h.blockSize[b] && i < 256; i += 16) {
            std::string hex, txt;
            for (uint32_t j = i; j < i + 16 && j < h.blockSize[b]; ++j) {
                std::snprintf(line, sizeof(line), "%02x ", p[j]);
                hex += line;
                txt += (p[j] >= 32 && p[j] < 127) ? char(p[j]) : '.';
            }
            std::snprintf(line, sizeof(line), "  %04x  %-48s %s\n", i, hex.c_str(), txt.c_str());
            out += line;
        }
    }
    return true;
}

void nifFooting(const uint8_t* data, size_t size, NifModel& model, bool walls) {
    std::vector<float> all;
    std::map<std::string, int> skipped;
    model.soft = false, model.floor.clear(), model.walls.clear();
    if (!loadNifCollision(data, size, model, all, &skipped)) return;
    model.soft = all.empty();
    for (const auto& [what, n] : skipped) model.soft = model.soft && what.rfind("capa ", 0) == 0;  // lo que no se sabe leer, frena
    if (model.looseMass > 0) return;  // se mueve: su suelo no se queda donde estaba
    for (size_t i = 0; i + 9 <= all.size(); i += 9) {
        const float *a = &all[i], *b = a + 3, *c = a + 6;
        const float u[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, v[3] = {c[0] - a[0], c[1] - a[1], c[2] - a[2]};
        const float n[3] = {u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]};
        if (std::fabs(n[2]) > 0.7f * std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2])) model.floor.insert(model.floor.end(), a, a + 9);
        else if (walls) model.walls.insert(model.walls.end(), a, a + 9);
    }
}

float nifLooseMass(const uint8_t* data, size_t size, float* heaviest) {
    Header h;
    if (!parseHeader(data, size, h, nullptr)) return 0;
    float mass = 0;
    for (size_t b = 0; b < h.blockType.size(); ++b) {
        const std::string& t = h.typeNames[h.blockType[b]];
        if (t != "bhkRigidBody" && t != "bhkRigidBodyT") continue;
        Reader r{data + h.blockStart[b], h.blockSize[b]};
        r.pos = 0xB4;
        const float m = r.f32();
        r.pos = 0xD4;
        const uint8_t motion = uint8_t(r.u16() & 0xFF);
        if (r.bad || !(m > 0) || motion == 6 || motion == 7) return 0;  // 6: lo mueve una animación; 7: fijo
        mass += m;
        if (heaviest) *heaviest = std::max(*heaviest, m);
    }
    return mass;
}

std::vector<int> nifBodyNodes(const uint8_t* data, size_t size, const NifModel& model) {
    std::vector<int> out;
    Header h;
    if (!parseHeader(data, size, h, nullptr)) return out;
    std::set<int32_t> targets;
    for (size_t b = 0; b < h.blockType.size(); ++b) {
        const std::string& t = h.typeNames[h.blockType[b]];
        if (t != "bhkCollisionObject" && t != "bhkBlendCollisionObject") continue;
        Reader r{data + h.blockStart[b], h.blockSize[b]};
        const int32_t node = r.i32();
        r.u16();
        const int32_t body = r.i32();
        if (r.bad || body < 0 || size_t(body) >= h.blockType.size()) continue;
        const std::string& bt = h.typeNames[h.blockType[size_t(body)]];
        if (bt == "bhkRigidBody" || bt == "bhkRigidBodyT") targets.insert(node);
    }
    for (size_t i = 0; i < model.nodes.size(); ++i)
        if (targets.count(model.nodes[i].block)) out.push_back(int(i));
    return out;
}

// Rx * Ry * Rz con los ángulos en sentido horario, como el giro de una referencia (refMatrix, cell.cpp)
static void placedTurn(const float a[3], float r[9]) {
    const float cx = std::cos(a[0]), sx = std::sin(a[0]), cy = std::cos(a[1]), sy = std::sin(a[1]), cz = std::cos(a[2]), sz = std::sin(a[2]);
    const float m[9] = {cy * cz, cy * sz, -sy,
                        sx * sy * cz - cx * sz, sx * sy * sz + cx * cz, sx * cy,
                        cx * sy * cz + sx * sz, cx * sy * sz - sx * cz, cx * cy};
    std::memcpy(r, m, sizeof(m));
}

bool placedSkeleton(const NifModel& sk, const std::vector<PlacedBone>& pose, const float biped[3], std::vector<NifXform>& world) {
    if (!sk.ragdoll || sk.ragdoll->bodies.empty()) return false;
    std::vector<int> boneAt(sk.nodes.size(), -1);
    for (const NifRigidBody& b : sk.ragdoll->bodies) boneAt[size_t(b.node)] = 0;
    int n = 0;
    for (int& b : boneAt)
        if (b == 0) b = n++;
    if (size_t(n) > pose.size()) return false;
    std::vector<NifXform> out(sk.nodes.size());
    int joined = 0, fits = 0;
    std::vector<float> size;  // largo guardado de cada hueso frente al del esqueleto
    for (size_t i = 0; i < sk.nodes.size(); ++i) {
        const NifNode& node = sk.nodes[i];
        const NifXform up = node.parent < 0 ? NifXform() : out[size_t(node.parent)];
        if (boneAt[i] < 0) {
            out[i] = up * node.local;
            continue;
        }
        const PlacedBone& p = pose[size_t(boneAt[i])];
        NifXform x;
        bool broken = false;
        for (int k = 0; k < 3; ++k) {
            if (!std::isfinite(p.t[k]) || !std::isfinite(p.rot[k])) return false;
            broken = broken || std::fabs(p.t[k]) > 1000;
            x.t[k] = p.t[k];
        }
        if (broken) {  // una pieza suelta a miles de unidades (dos protectrones): esa, como en el esqueleto
            if (boneAt[i] == 0) return false;
            out[i] = up * node.local;
            continue;
        }
        placedTurn(p.rot, x.r);
        x.s = node.local.s;
        if (boneAt[i] == 0) {  // el primero cuelga de la referencia misma, con el giro del bípedo
            NifXform turn;
            placedTurn(biped, turn.r);
            out[i] = turn * x;
            continue;
        }
        const float d[3] = {x.t[0] - node.local.t[0], x.t[1] - node.local.t[1], x.t[2] - node.local.t[2]};
        ++joined, fits += d[0] * d[0] + d[1] * d[1] + d[2] * d[2] < 36;
        const float own = std::hypot(node.local.t[0], node.local.t[1], node.local.t[2]);
        if (own > 8) size.push_back(std::hypot(x.t[0], x.t[1], x.t[2]) / own);
        out[i] = up * x;
    }
    if (fits * 2 < joined) {
        // Alguno se guardó con otro tamaño (una hormiga, un tercio mayor): la misma postura, a la medida del esqueleto
        if (size.empty()) return false;
        std::nth_element(size.begin(), size.begin() + size.size() / 2, size.end());
        const float k = size[size.size() / 2];
        if (!(k > 0.5f && k < 2) || std::fabs(k - 1) < 0.03f) return false;
        std::vector<PlacedBone> fitted = pose;
        for (PlacedBone& b : fitted)
            for (float& t : b.t) t /= k;
        return placedSkeleton(sk, fitted, biped, world);
    }
    world = std::move(out);
    return true;
}

bool applyPlacedPose(NifModel& model, const std::vector<int>& bodyNodes, const std::vector<PlacedBone>& pose) {
    if (bodyNodes.empty() || pose.empty()) return false;
    constexpr float kFar = 1000;  // más lejos es un dato estropeado (hay uno con la pieza a un millón de unidades)
    auto within = [](const float* a, const float* b, float d) {
        const float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
        return x * x + y * y + z * z <= d * d;
    };
    for (const PlacedBone& b : pose)
        for (int k = 0; k < 3; ++k)
            if (!std::isfinite(b.t[k]) || !std::isfinite(b.rot[k])) return false;
    std::vector<int> boneAt(model.nodes.size(), -1);
    for (size_t i = 0; i < bodyNodes.size(); ++i) boneAt[size_t(bodyNodes[i])] = int(i);
    // Cuerpo que lleva a cada uno (-1: suelto)
    std::vector<int> carrier(bodyNodes.size(), -1);
    std::vector<int> depth(bodyNodes.size(), 0);
    for (size_t i = 0; i < bodyNodes.size(); ++i) {
        int n = model.nodes[size_t(bodyNodes[i])].parent;
        while (n >= 0 && boneAt[size_t(n)] < 0) n = model.nodes[size_t(n)].parent;
        if (n >= 0) carrier[i] = boneAt[size_t(n)], depth[i] = depth[size_t(carrier[i])] + 1;
    }
    // Unas pocas referencias cambiaron de modelo después de guardar la postura (una pierna con la de un torso). De esas solo
    // vale el primer cuerpo. Se conocen porque ni las profundidades ni los largos de los huesos son los del modelo; las
    // profundidades solas no bastan: las del esqueleto de mujer son de una versión anterior, con los mismos huesos.
    bool same = pose.size() >= bodyNodes.size();
    int joined = 0, fits = 0;
    bool depths = same;
    for (size_t i = 0; same && i < bodyNodes.size(); ++i) {
        depths = depths && pose[i].depth == depth[i];
        if (carrier[i] < 0) continue;
        ++joined, fits += within(pose[i].t, model.nodes[size_t(bodyNodes[i])].local.t, 6);
    }
    same = same && (depths || fits * 2 > joined);

    const std::vector<NifNode> was = model.nodes;
    for (size_t n = 0; n < was.size(); ++n) {
        NifNode& node = model.nodes[n];
        const NifXform up = node.parent < 0 ? NifXform() : model.nodes[size_t(node.parent)].world;
        const int b = boneAt[n];
        node.world = up * node.local;
        // En la raíz del fichero, la postura es la de la referencia, que ya manda
        if (b < 0 || node.parent < 0 || (b > 0 && !same)) continue;
        const PlacedBone& p = pose[size_t(b)];
        const int c = carrier[size_t(b)];
        NifXform x;
        const float none[3] = {0, 0, 0};
        if (within(p.t, none, kFar)) {
            std::memcpy(x.t, p.t, sizeof(x.t));
        } else if (c < 0 && b > 0) {  // en su sitio respecto al primero
            const size_t first = size_t(bodyNodes[0]);
            node.world = model.nodes[first].world * (was[first].world.inverse() * was[n].world);
            node.local = up.inverse() * node.world;
            continue;
        } else {
            return model.nodes = was, false;
        }
        placedTurn(p.rot, x.r);
        x.s = node.local.s;
        node.local = x;
        node.world = up * x;
    }

    for (NifShape& sh : model.shapes) {
        if (sh.skinned || sh.parentNode < 0) continue;
        const size_t n = size_t(sh.parentNode);
        const NifXform move = model.nodes[n].world * was[n].world.inverse();
        for (size_t i = 0; i + 2 < sh.positions.size(); i += 3) {
            const float v[3] = {sh.positions[i], sh.positions[i + 1], sh.positions[i + 2]};
            move.apply(v, &sh.positions[i]);
        }
        for (size_t i = 0; i + 2 < sh.normals.size(); i += 3) {
            const float v[3] = {sh.normals[i], sh.normals[i + 1], sh.normals[i + 2]};
            move.applyDir(v, &sh.normals[i]);
        }
        turnTangents(move, sh.tangents, sh.tangents);
    }
    poseSkinnedShapes(model, nullptr, nullptr);
    return true;
}

bool loadNifCollision(const uint8_t* data, size_t size, const NifModel& model, std::vector<float>& tris,
                      std::map<std::string, int>* skipped) {
    tris.clear();
    Header h;
    if (!parseHeader(data, size, h, nullptr)) return false;
    constexpr float kUnits = 6.9991f;  // unidades del juego por metro de la física
    const int32_t n = int32_t(h.blockType.size());
    auto type = [&](int32_t b) -> const std::string& {
        static const std::string none;
        return b >= 0 && b < n ? h.typeNames[h.blockType[size_t(b)]] : none;
    };
    auto reader = [&](int32_t b) { return Reader{data + h.blockStart[size_t(b)], h.blockSize[size_t(b)]}; };
    auto put = [&](const Xform& xf, const float* a, const float* b, const float* c) {
        for (const float* v : {a, b, c}) {
            float o[3];
            xf.apply(v, o);
            tris.insert(tris.end(), o, o + 3);
        }
    };
    std::function<void(int32_t, const Xform&, int)> shape = [&](int32_t b, const Xform& xf, int depth) {
        if (b < 0 || b >= n || depth > 8) return;
        const std::string& t = type(b);
        Reader r = reader(b);
        if (t == "bhkMoppBvTreeShape") {
            shape(r.i32(), xf, depth + 1);
        } else if (t == "bhkListShape") {
            const uint32_t k = r.u32();
            for (uint32_t i = 0; i < k && !r.bad; ++i) shape(r.i32(), xf, depth + 1);
        } else if (t == "bhkConvexTransformShape" || t == "bhkTransformShape") {
            const int32_t inner = r.i32();
            r.u32(), r.f32(), r.skip(8);
            Xform m;  // la matriz viene por columnas
            for (int col = 0; col < 4; ++col)
                for (int row = 0; row < 4; ++row) {
                    const float v = r.f32();
                    if (row > 2) continue;
                    if (col < 3) m.r[row * 3 + col] = v;
                    else m.t[row] = v * kUnits;
                }
            if (!r.bad) shape(inner, xf * m, depth + 1);
        } else if (t == "bhkPackedNiTriStripsShape") {
            r.skip(16);  // datos de usuario, dos sin uso y el radio
            float scale[3];
            for (float& v : scale) v = r.f32();
            r.skip(4 + 4 + 16);
            const int32_t d = r.i32();
            if (r.bad || type(d) != "hkPackedNiTriStripsData") { if (skipped) ++(*skipped)["bhkPacked sin datos"]; return; }
            Reader q = reader(d);
            const uint32_t nt = q.u32();
            const size_t at = q.pos;
            q.skip(size_t(nt) * 8);
            const uint32_t nv = q.u32();
            const bool half = q.u8() != 0;
            if (q.bad || half) { if (skipped) ++(*skipped)["vértices comprimidos o mal"]; return; }
            std::vector<float> v(size_t(nv) * 3);
            for (float& f : v) f = q.f32();
            if (q.bad) { if (skipped) ++(*skipped)["hkPacked corto"]; return; }
            for (size_t i = 0; i < v.size(); ++i) v[i] *= kUnits * scale[i % 3];
            Reader i = reader(d);
            i.pos = at;
            for (uint32_t k = 0; k < nt; ++k) {
                const uint16_t x = i.u16(), y = i.u16(), z = i.u16();
                i.u16();
                if (x < nv && y < nv && z < nv) put(xf, &v[size_t(x) * 3], &v[size_t(y) * 3], &v[size_t(z) * 3]);
            }
        } else if (t == "bhkBoxShape") {
            r.u32(), r.f32(), r.skip(8);
            float e[3], c[8][3];
            for (float& v : e) v = r.f32() * kUnits;
            if (r.bad) return;
            for (int k = 0; k < 8; ++k)
                for (int a = 0; a < 3; ++a) c[k][a] = (k >> a) & 1 ? e[a] : -e[a];
            static const int f[12][3] = {{0, 1, 3}, {0, 3, 2}, {4, 5, 7}, {4, 7, 6}, {0, 1, 5}, {0, 5, 4},
                                         {2, 3, 7}, {2, 7, 6}, {0, 2, 6}, {0, 6, 4}, {1, 3, 7}, {1, 7, 5}};
            for (const auto& k : f) put(xf, c[k[0]], c[k[1]], c[k[2]]);
        } else if (t == "bhkConvexVerticesShape") {
            r.u32(), r.f32(), r.skip(24);
            const uint32_t nv = r.u32();
            if (nv > 512) return;
            std::vector<float> v(size_t(nv) * 3);
            for (uint32_t i = 0; i < nv; ++i) {
                for (int k = 0; k < 3; ++k) v[i * 3 + size_t(k)] = r.f32() * kUnits;
                r.f32();
            }
            if (r.bad) return;
            // Las caras: cada trío con todos los demás a un lado (son pocos vértices)
            for (uint32_t a = 0; a < nv; ++a)
                for (uint32_t b2 = a + 1; b2 < nv; ++b2)
                    for (uint32_t c = b2 + 1; c < nv; ++c) {
                        const float *A = &v[a * 3], *B = &v[b2 * 3], *C = &v[c * 3];
                        const float u[3] = {B[0] - A[0], B[1] - A[1], B[2] - A[2]}, w[3] = {C[0] - A[0], C[1] - A[1], C[2] - A[2]};
                        float m[3] = {u[1] * w[2] - u[2] * w[1], u[2] * w[0] - u[0] * w[2], u[0] * w[1] - u[1] * w[0]};
                        const float l = std::sqrt(m[0] * m[0] + m[1] * m[1] + m[2] * m[2]);
                        if (l < 1e-4f) continue;
                        bool up = false, down = false;
                        for (uint32_t k = 0; k < nv && !(up && down); ++k) {
                            const float d = ((v[k * 3] - A[0]) * m[0] + (v[k * 3 + 1] - A[1]) * m[1] + (v[k * 3 + 2] - A[2]) * m[2]) / l;
                            up = up || d > 0.05f, down = down || d < -0.05f;
                        }
                        if (!(up && down)) put(xf, A, B, C);
                    }
        } else if (skipped) {
            ++(*skipped)[t];
        }
    };
    for (int32_t b = 0; b < n; ++b) {
        if (type(b) == "bhkBlendCollisionObject" && skipped) ++(*skipped)["articulado"];
        if (type(b) != "bhkCollisionObject") continue;
        Reader r = reader(b);
        const int32_t target = r.i32();
        r.u16();
        const int32_t body = r.i32();
        if (r.bad || (type(body) != "bhkRigidBody" && type(body) != "bhkRigidBodyT")) continue;
        Xform node;
        for (const NifNode& k : model.nodes)
            if (k.block == target) node = k.world;
        Reader br = reader(body);
        const int32_t sh = br.i32();
        const uint8_t layer = br.u8();
        if (layer == 12 || layer == 15 || layer == 6 || layer == 7) {  // disparadores, sin choque, proyectiles
            if (skipped) ++(*skipped)["capa " + std::to_string(layer)];
            continue;
        }
        br.pos = 52;
        Xform xf;
        float t[3], q[4];
        for (float& v : t) v = br.f32() * kUnits;
        br.f32();
        for (float& v : q) v = br.f32();
        if (br.bad) continue;
        if (type(body) == "bhkRigidBodyT") {
            const float x = q[0], y = q[1], z = q[2], w = q[3];
            const float m[9] = {1 - 2 * (y * y + z * z), 2 * (x * y - w * z), 2 * (x * z + w * y),
                                2 * (x * y + w * z), 1 - 2 * (x * x + z * z), 2 * (y * z - w * x),
                                2 * (x * z - w * y), 2 * (y * z + w * x), 1 - 2 * (x * x + y * y)};
            std::memcpy(xf.r, m, sizeof(m));
            std::memcpy(xf.t, t, sizeof(t));
        }
        shape(sh, node * xf, 0);
    }
    return true;
}

bool loadNifRagdoll(const uint8_t* data, size_t size, const NifModel& skel, NifRagdoll& out,
                    std::map<std::string, int>* skipped) {
    out = {};
    Header h;
    if (!parseHeader(data, size, h, nullptr)) return false;
    constexpr float kUnits = 6.9991f;  // unidades del juego por metro de la física
    const int32_t n = int32_t(h.blockType.size());
    auto type = [&](int32_t b) -> const std::string& {
        static const std::string none;
        return b >= 0 && b < n ? h.typeNames[h.blockType[size_t(b)]] : none;
    };
    auto reader = [&](int32_t b) { return Reader{data + h.blockStart[size_t(b)], h.blockSize[size_t(b)]}; };
    auto skip = [&](const std::string& t) { if (skipped) ++(*skipped)[t]; };
    auto vec = [](Reader& r, float* v, float k) {
        for (int i = 0; i < 3; ++i) v[i] = r.f32() * k;
        r.f32();
    };

    // Formas: cápsulas y esferas tal cual; cajas y mallas convexas, como la cápsula que mejor las llena
    auto fromBox = [](const float lo[3], const float hi[3], NifCapsule& c) {
        int ax = 0;
        float half[3];
        for (int i = 0; i < 3; ++i) {
            half[i] = (hi[i] - lo[i]) * 0.5f;
            c.a[i] = c.b[i] = (hi[i] + lo[i]) * 0.5f;
            if (half[i] > half[ax]) ax = i;
        }
        c.r = std::max(0.5f, (half[(ax + 1) % 3] + half[(ax + 2) % 3]) * 0.5f);
        const float l = std::max(0.0f, half[ax] - c.r);
        c.a[ax] -= l;
        c.b[ax] += l;
    };
    std::function<void(int32_t, const Xform&, std::vector<NifCapsule>&, int)> shape =
        [&](int32_t b, const Xform& xf, std::vector<NifCapsule>& caps, int depth) {
            if (b < 0 || b >= n || depth > 6) return;
            const std::string& t = type(b);
            Reader r = reader(b);
            NifCapsule c;
            if (t == "bhkCapsuleShape") {
                r.u32();                  // material
                c.r = r.f32() * kUnits;
                r.skip(8);
                vec(r, c.a, kUnits);      // extremo y su radio (el mismo)
                vec(r, c.b, kUnits);
            } else if (t == "bhkSphereShape") {
                r.u32();
                c.r = r.f32() * kUnits;
            } else if (t == "bhkBoxShape") {
                r.u32(), r.f32(), r.skip(8);
                float half[3], lo[3];
                vec(r, half, kUnits);
                for (int i = 0; i < 3; ++i) lo[i] = -half[i];
                fromBox(lo, half, c);
            } else if (t == "bhkConvexVerticesShape") {
                r.u32(), r.f32(), r.skip(24);
                const uint32_t nv = r.u32();
                float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f};
                for (uint32_t i = 0; i < nv && !r.bad; ++i) {
                    float v[3];
                    vec(r, v, kUnits);
                    for (int k = 0; k < 3 && !r.bad; ++k) lo[k] = std::min(lo[k], v[k]), hi[k] = std::max(hi[k], v[k]);
                }
                if (nv == 0 || r.bad) return;
                fromBox(lo, hi, c);
            } else if (t == "bhkConvexTransformShape" || t == "bhkTransformShape") {
                const int32_t inner = r.i32();
                r.u32(), r.f32(), r.skip(8);
                Xform m;  // la matriz viene por columnas
                for (int col = 0; col < 4; ++col)
                    for (int row = 0; row < 4; ++row) {
                        const float v = r.f32();
                        if (row > 2) continue;
                        if (col < 3) m.r[row * 3 + col] = v;
                        else m.t[row] = v * kUnits;
                    }
                if (!r.bad) shape(inner, xf * m, caps, depth + 1);
                return;
            } else if (t == "bhkListShape") {
                const uint32_t k = r.u32();
                for (uint32_t i = 0; i < k && !r.bad; ++i) shape(r.i32(), xf, caps, depth + 1);
                return;
            } else {
                skip(t);
                return;
            }
            if (r.bad || !(c.r > 0)) return;
            NifCapsule o = c;
            xf.apply(c.a, o.a);
            xf.apply(c.b, o.b);
            caps.push_back(o);
        };

    // Cada objeto de colisión dice a qué hueso va su cuerpo
    std::map<int32_t, int> bodyOf;  // bloque del cuerpo -> índice en out.bodies
    for (int32_t b = 0; b < n; ++b) {
        if (type(b) != "bhkBlendCollisionObject" && type(b) != "bhkCollisionObject") continue;
        Reader r = reader(b);
        const int32_t target = r.i32();
        r.u16();
        const int32_t body = r.i32();
        if (r.bad || target < 0 || target >= n || (type(body) != "bhkRigidBody" && type(body) != "bhkRigidBodyT")) continue;
        Reader nr = reader(target);
        const int32_t name = nr.i32();
        if (name < 0 || size_t(name) >= h.strings.size()) continue;
        NifRigidBody o;
        o.node = skel.findNode(h.strings[size_t(name)]);
        if (o.node < 0) continue;
        Reader br = reader(body);
        const int32_t sh = br.i32();
        br.skip(48);
        Xform xf;
        float t[3], q[4];
        vec(br, t, kUnits);
        for (float& v : q) v = br.f32();  // x, y, z, w
        if (type(body) == "bhkRigidBodyT") {  // solo este tipo aplica su transformación
            const float x = q[0], y = q[1], z = q[2], w = q[3];
            const float m[9] = {1 - 2 * (y * y + z * z), 2 * (x * y - w * z), 2 * (x * z + w * y),
                                2 * (x * y + w * z), 1 - 2 * (x * x + z * z), 2 * (y * z - w * x),
                                2 * (x * z - w * y), 2 * (y * z + w * x), 1 - 2 * (x * x + y * y)};
            std::memcpy(xf.r, m, sizeof(m));
            std::memcpy(xf.t, t, sizeof(t));
        }
        br.pos = 0xB4;
        o.mass = br.f32();
        if (br.bad) continue;
        shape(sh, xf, o.shapes, 0);
        if (o.shapes.empty()) continue;
        if (!(o.mass > 0.01f)) o.mass = 1;
        bodyOf[body] = int(out.bodies.size());
        out.bodies.push_back(std::move(o));
    }

    for (int32_t b = 0; b < n; ++b) {
        const std::string& t = type(b);
        if (t.size() < 13 || t.compare(0, 3, "bhk") != 0 || !endsWith(t, "Constraint")) continue;
        Reader r = reader(b);
        r.u32();
        const int32_t ea = r.i32(), eb = r.i32();
        r.u32();
        int kind = t == "bhkRagdollConstraint" ? 7 : t == "bhkLimitedHingeConstraint" ? 2 : -1;
        if (t == "bhkMalleableConstraint") {  // lleva otra dentro
            kind = int(r.u32());
            r.skip(16);
        }
        auto ia = bodyOf.find(ea), ib = bodyOf.find(eb);
        if ((kind != 7 && kind != 2) || ia == bodyOf.end() || ib == bodyOf.end()) { skip(t + " " + std::to_string(kind)); continue; }
        NifJoint j;
        j.child = ia->second;
        j.parent = ib->second;
        j.hinge = kind == 2;
        float unused[3];
        for (int e = 0; e < 2; ++e) {
            vec(r, j.main[e], 1);
            vec(r, j.side[e], 1);
            vec(r, unused, 1);
            vec(r, j.pivot[e], kUnits);
        }
        if (j.hinge) {
            j.minAngle = r.f32(), j.maxAngle = r.f32();
        } else {
            j.cone = r.f32(), j.planeMin = r.f32(), j.planeMax = r.f32();
            j.minAngle = r.f32(), j.maxAngle = r.f32();
        }
        if (!r.bad && j.child != j.parent) out.joints.push_back(j);
    }
    return !out.bodies.empty() && !out.joints.empty();
}

bool nifKeepUnshaded = false;

void finishGlass(NifShape& s) {
    if (!s.alphaBlend || s.hair || s.cutSolid() || s.blendDst != 7) return;
    if (s.tinted) {
        if (s.colors.empty()) s.colors.assign(s.positions.size() / 3 * 4, 255);
        for (size_t i = 0; i < s.colors.size(); ++i)
            if (i % 4 != 3) s.colors[i] = uint8_t(std::min(255.0f, float(s.colors[i]) * s.emissive[i % 4] + 0.5f));
    }
    if (s.unlit) {
        uint8_t top = 0;
        for (size_t i = 0; i < s.colors.size(); ++i)
            if (i % 4 != 3) top = std::max(top, s.colors[i]);
        s.pane = s.diffuse.empty() && (top >= 128 || s.tinted);
        if (!s.pane) return;
    }
    // Trozos: triángulos que comparten vértices (por posición: los de una arista viva están repetidos)
    const size_t nv = s.positions.size() / 3, nt = s.indices.size() / 3;
    if (nt < 2) return;
    std::vector<uint32_t> up(nv);
    std::map<std::array<int, 3>, uint32_t> same;
    const auto root = [&](uint32_t v) { while (up[v] != v) v = up[v] = up[up[v]]; return v; };
    for (size_t v = 0; v < nv; ++v) {
        std::array<int, 3> k;
        for (size_t c = 0; c < 3; ++c) k[c] = int(std::lround(std::clamp(s.positions[v * 3 + c], -1e6f, 1e6f) * 50));
        up[v] = same.emplace(k, uint32_t(v)).first->second;
    }
    for (size_t t = 0; t < nt; ++t)
        for (size_t k = 1; k < 3; ++k) up[root(s.indices[t * 3 + k])] = root(s.indices[t * 3]);
    struct Box { float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f}; };
    std::map<uint32_t, Box> boxes;
    for (uint16_t i : s.indices) {
        Box& b = boxes[root(i)];
        for (size_t c = 0; c < 3; ++c) b.lo[c] = std::min(b.lo[c], s.positions[i * 3u + c]), b.hi[c] = std::max(b.hi[c], s.positions[i * 3u + c]);
    }
    if (boxes.size() < 2 || boxes.size() > 400) return;
    // Los que se meten uno en otro (la pared de dentro de un vaso, las dos caras de una luna) van juntos: con centros casi iguales, su
    // orden bailaría al mover la cabeza
    for (bool again = true; again;) {
        again = false;
        for (auto a = boxes.begin(); a != boxes.end() && !again; ++a)
            for (auto b = std::next(a); b != boxes.end(); ++b) {
                bool meet = true;
                for (int c = 0; c < 3; ++c) {
                    const float slack = 0.15f * std::min(a->second.hi[c] - a->second.lo[c], b->second.hi[c] - b->second.lo[c]);
                    meet = meet && a->second.lo[c] + slack <= b->second.hi[c] && b->second.lo[c] + slack <= a->second.hi[c];
                }
                if (!meet) continue;
                for (int c = 0; c < 3; ++c) a->second.lo[c] = std::min(a->second.lo[c], b->second.lo[c]), a->second.hi[c] = std::max(a->second.hi[c], b->second.hi[c]);
                up[b->first] = a->first;
                boxes.erase(b);
                again = true;
                break;
            }
    }
    if (boxes.size() < 2 || boxes.size() > size_t(kMostGlassParts)) return;
    std::vector<uint16_t> sorted;
    sorted.reserve(s.indices.size());
    for (const auto& [r, b] : boxes) {
        NifShape::Part p;
        p.first = uint32_t(sorted.size());
        for (size_t t = 0; t < nt; ++t)
            if (root(s.indices[t * 3]) == r) sorted.insert(sorted.end(), &s.indices[t * 3], &s.indices[t * 3] + 3);
        p.count = uint32_t(sorted.size()) - p.first;
        for (int c = 0; c < 3; ++c) p.center[c] = (b.lo[c] + b.hi[c]) / 2;
        s.parts.push_back(p);
    }
    s.indices = std::move(sorted);
}

bool loadNif(const uint8_t* data, size_t size, NifModel& out, std::string* error, bool ignoreRoot, int stage) {
    out = {};
    Header h;
    if (!parseHeader(data, size, h, error)) return false;
    const auto& typeNames = h.typeNames;
    const auto& blockType = h.blockType;
    const auto& blockSize = h.blockSize;
    const auto& blockStart = h.blockStart;
    uint32_t numBlocks = uint32_t(blockType.size());

    auto typeOf = [&](int32_t b) -> const std::string& {
        static const std::string none;
        return (b >= 0 && uint32_t(b) < numBlocks) ? typeNames[blockType[b]] : none;
    };
    auto blockReader = [&](int32_t b) { return Reader{data + blockStart[b], blockSize[b]}; };

    // El portón de Megaton comparte texturas con las casas, pero lleva su propio brillo: poco por fuera, donde se alza, y menos por dentro, que es
    // otro modelo (las hojas y su muro). out.nodes: la raíz ya está puesta al leer sus formas
    auto rootHas = [&](const char* part) {
        std::string n = out.nodes.empty() ? "" : out.nodes[0].name;
        for (char& c : n) c = char(std::tolower(uint8_t(c)));
        return n.find(part) != std::string::npos;
    };
    // Textura difusa y modo alfa a partir de la lista de propiedades
    // Puertas, chapas, máquinas y muebles de metal que el juego dejó mates, por su mapa de relieve. Ni paredes ni suelos: son media pantalla
    static constexpr const char* kSteel[] = {
        "\\metalscrapdoor", "\\metalscrapshingle", "\\metalscrapbeams", "\\metalfuselag", "\\mainfuselag", "\\metalpiperusted", "\\metalscraplight",
        "\\utilitydoor", "\\enclavedoor", "\\metalinddoor", "\\rcsmdoor", "\\vdoor", "\\vgeardoor", "\\vgeardrill", "\\citadelmaingate", "\\washmetalgate",
        "\\rollupgates", "\\metalconsolebase", "\\controlpanelvault", "\\vcontrolpanels", "\\industrialmachine", "\\enclavepod", "\\metallamp",
        "\\mailbox", "\\vertibird", "\\dlc03vertibird", "\\locker", "\\metalbox", "\\metaldesk", "\\filecabinet", "\\safe0", "\\bankvault"};
    auto shadeInfo = [&](const std::vector<int32_t>& props, NifShape& sh) {
        bool emits = false;  // tiene luz propia, o un controlador que se la puede dar
        bool changesColor = false;   // le cambia el color un controlador propio, no una animación que se pone aparte
        float gloss = 0, reflects = 0;
        for (int32_t pr : props) {
            const std::string& t = typeOf(pr);
            if (!sh.propertyTypes.empty()) sh.propertyTypes += ',';
            sh.propertyTypes += t;
            if (t == "NiAlphaProperty") {
                Reader a = blockReader(pr);
                a.i32(); a.skip(size_t(a.u32()) * 4); a.i32();
                uint16_t fl = a.u16();
                uint8_t ref = a.u8();
                sh.alphaBlend = (fl & 1) != 0;
                sh.blendSrc = uint8_t((fl >> 1) & 0xF);
                sh.blendDst = uint8_t((fl >> 5) & 0xF);
                sh.alphaTest = (fl & 0x200) != 0;
                sh.alphaRef = ref;
            } else if (t == "NiStencilProperty") {
                // Bits 10-11 de las flags: modo de caras (3 = las dos). En la práctica, Fallout 3 solo la usa
                // para pintar las dos caras.
                Reader s = blockReader(pr);
                s.i32(); s.skip(size_t(s.u32()) * 4); s.i32();
                uint16_t fl = s.u16();
                int mode = (fl >> 10) & 3;
                sh.doubleSided = s.bad || mode == 3 || mode == 0;
            } else if (t == "NiMaterialProperty") {
                // Fallout 3: sin colores ambiente/difuso; especular, emisivo, brillo, alfa, multiplicador
                Reader m = blockReader(pr);
                m.i32(); m.skip(size_t(m.u32()) * 4);
                const int32_t control = m.i32();
                const bool changes = control >= 0;
                m.skip(12);  // color del brillo: casi todos lo traen a cero, y brillan
                float e[3] = {m.f32(), m.f32(), m.f32()};
                const float shine = m.f32();
                float alpha = m.f32();
                float mult = m.f32();
                if (!m.bad) {
                    for (int k = 0; k < 3; ++k) sh.emissive[k] = e[k] * mult;
                    int left = 16;
                    for (int32_t c = control; c >= 0 && uint32_t(c) < numBlocks && left--;) {
                        Reader k = blockReader(c);
                        const int32_t after = k.i32();
                        if (typeOf(c) == "NiMaterialColorController") {
                            k.skip(22);
                            changesColor |= typeOf(k.i32()).rfind("NiBlend", 0) != 0;
                        }
                        c = after;
                    }
                    emits = changes || e[0] * mult > 0 || e[1] * mult > 0 || e[2] * mult > 0;
                    sh.materialAlpha = alpha;
                    gloss = shine;
                }
            } else if (t == "BSShaderPPLightingProperty") {
                Reader s = blockReader(pr);
                s.i32(); s.skip(size_t(s.u32()) * 4); s.i32();  // NiObjectNET
                s.u16();                                        // flags de NiShadeProperty
                const uint32_t kind = s.u32();                  // tipo
                uint32_t flags = s.u32();
                s.u32();                                        // flags2
                const float around = s.f32();                   // cuánto refleja el entorno
                s.u32();                                        // modo de repetición de textura
                if (!s.bad) sh.shaderFlags = flags, sh.shaderType = int(kind), reflects = flags & 0x80 ? around : 0;
                int32_t set = s.i32();
                if (typeOf(set) == "BSShaderTextureSet") {
                    Reader ts = blockReader(set);
                    int32_t n = ts.i32();
                    if (n > 0 && n < 16) sh.diffuse = ts.sized();
                    if (n > 2 && n < 16) {
                        sh.relief = ts.sized();
                        sh.glow = ts.sized();
                        if (ts.bad) sh.glow.clear(), sh.relief.clear();
                        else if (n > 5) {
                            ts.sized();  // la de altura, que no se usa
                            sh.mirror = ts.sized(), sh.mirrorMask = ts.sized();
                            if (ts.bad) sh.mirror.clear(), sh.mirrorMask.clear();
                        }
                    }
                }
            } else if (t == "BSShaderNoLightingProperty") {
                Reader s = blockReader(pr);
                s.i32(); s.skip(size_t(s.u32()) * 4); s.i32();
                s.u16();
                s.u32();
                const uint32_t flags = s.u32();
                s.u32(); s.f32();
                s.u32();
                sh.diffuse = s.sized();  // a menudo vacío: entonces se pinta con colores de vértice y material
                sh.unlit = true;
                sh.externalEmit = (flags & 0x20000000) != 0;
                float fo[4];
                for (float& v : fo) v = s.f32();
                if (!s.bad && (flags & 0x40)) {
                    sh.hasFalloff = true;
                    std::memcpy(sh.falloff, fo, sizeof(fo));
                }
            } else if (t == "NiTexturingProperty" && sh.diffuse.empty()) {
                // poco habitual en Fallout 3; se deja sin textura
            }
        }
        // Sin mezcla en el fichero, pero casi opaca: el juego la mezcla igual (la niebla del tanque de Proyecto Pureza, que tapaba
        // la sala como una pared gris; los globos, los tubos de vacío)
        if (!sh.alphaBlend && sh.materialAlpha < 1) sh.alphaBlend = true, sh.blendSrc = 6, sh.blendDst = 7;
        // Lo que se pinta sin luz lleva el color de su material. En las luces, que lo usan como intensidad, no se aplica
        const float strongest = std::max({sh.emissive[0], sh.emissive[1], sh.emissive[2]});
        sh.tinted = sh.unlit && sh.alphaBlend && sh.blendSrc == 6 && sh.blendDst == 7 && !sh.externalEmit && !changesColor && strongest > 0 && strongest <= 1.05f;
        // El mapa de brillo solo sirve con luz propia: sin ella no se carga
        if (!emits || sh.unlit) sh.glow.clear();
        if (!nifRelief || sh.unlit) sh.relief.clear();
        if (!nifRelief || sh.unlit || !(reflects > 0) || sh.relief.empty()) sh.mirror.clear();
        if (sh.mirror.empty()) sh.mirrorMask.clear();
        else sh.mirrorScale = reflects;
        for (std::string* path : {&sh.glow, &sh.relief, &sh.mirror, &sh.mirrorMask}) {
            if (path->empty()) continue;
            *path = BsaArchive::normalize(*path);
            if (path->rfind("data\\", 0) == 0) path->erase(0, 5);
            if (path->rfind("textures\\", 0) != 0) *path = "textures\\" + *path;
        }
        if (!isReliefPath(sh.relief)) sh.relief.clear();
        // El acero de la Magnum .44, que es el que mejor queda de todo el juego: el metal pelado es oscuro y refleja una franja de luz,
        // con un brillo cerrado; cuánto y dónde, steelBare y steelSky (world/relief.h). El cubo de abajo solo enciende el reflejo. Los robots reflejaban uno claro, muy fuerte y solo a manchas, y las puertas y las chapas, nada
        auto has = [&](const char* part) { return sh.relief.find(part) != std::string::npos; };
        if (!sh.relief.empty() && !has("glass") && !has("brain_") && !has("decal"))
            for (const char* robot : {"\\sentrybot", "\\snowsentrybot", "\\mrhandy", "\\misterhandy", "\\mistergutsy", "\\robobrain", "\\eyebot", "turret", "libertyprime", "protectron"})
                if (has(robot)) {
                    sh.steel = 0.36f, sh.mirrorScale = 1.45f, gloss = 32, sh.satin = true;  // con el de la Magnum, de pie en la puerta de Megaton quedaban casi negros
                    break;
                }
        if (!sh.relief.empty() && sh.steel <= 0 && !sh.alphaBlend)  // también las que ya reflejaban algo: el motor y las aletas del portón de Megaton
            for (const char* metal : kSteel)
                if (has(metal)) {
                    if (has("\\metalscrapdoor")) break;  // las puertas de las casas de Megaton quedan mejor mates
                    sh.steel = 0.27f, sh.mirrorScale = 1.0f, gloss = 40;
                    // Con el acero entero, unas chapas tan grandes son negras con rayas blancas y no se les ve la textura
                    if (rootHas("megatongates") || rootHas("megatongatehouseout")) sh.steel = 0.1f, sh.mirrorScale = 0.5f, gloss = 20;
                    else if (has("\\vertibird") || has("\\dlc03vertibird")) gloss = 28, sh.satin = true;
                    else if (rootHas("megatongatehouse") && !has("\\metalfuselag04")) sh.steel = 0.13f, sh.mirrorScale = 0.6f, gloss = 25;  // menos el motor
                    else if (has("\\metalscrapshingle") || has("\\metalscrapbeams")) sh.steel = 0.2f, sh.mirrorScale = 0.8f, gloss = 30;
                    break;
                }
        if (sh.steel > 0) sh.mirror = "textures\\effects\\shinybright_e.dds", sh.shaderFlags = sh.shaderFlags < 0 ? 1 : sh.shaderFlags | 1;
        // Los cristales apenas tienen más color que su reflejo: el doble también, que kMirrorSoft es para los metales pintados
        if (!sh.mirror.empty() && sh.alphaBlend && !sh.alphaTest) sh.mirrorScale *= 2;
        // Bit 0: brilla. Demasiado cerrado, en las gafas el brillo son puntos que chispean
        if (!sh.relief.empty() && sh.shaderFlags >= 0 && (sh.shaderFlags & 1) && gloss > 0) sh.gloss = std::min(std::max(gloss, 4.0f), 60.0f);
    };

    auto readGeometry = [&](int32_t dataBlock, const Xform& xf, NifShape& sh) -> bool {
        const std::string& t = typeOf(dataBlock);
        bool strips = t == "NiTriStripsData";
        if (!strips && t != "NiTriShapeData") return false;
        Reader g = blockReader(dataBlock);
        g.i32();                 // id de grupo
        uint16_t nv = g.u16();
        g.u8(); g.u8();          // keep / compress flags
        bool hasVerts = g.u8() != 0;
        std::vector<float> pos, nrm, uv, col, tan, bin;
        if (hasVerts) g.floats(pos, size_t(nv) * 3);
        uint16_t bsFlags = g.u16();
        bool hasNormals = g.u8() != 0;
        if (hasNormals) {
            g.floats(nrm, size_t(nv) * 3);
            if ((bsFlags & 0x1000) && !sh.relief.empty()) g.floats(bin, size_t(nv) * 3), g.floats(tan, size_t(nv) * 3);  // primero la de la v (f3info relieve)
            else if (bsFlags & 0x1000) g.skip(size_t(nv) * 24);  // tangentes y bitangentes
        }
        g.skip(16);              // centro y radio
        bool hasColors = g.u8() != 0;
        if (hasColors) g.floats(col, size_t(nv) * 4);
        int uvSets = bsFlags & 1;
        if (uvSets) {
            g.floats(uv, size_t(nv) * 2);
        }
        g.u16();                 // consistency flags
        g.i32();                 // additional data
        uint16_t numTris = g.u16();
        std::vector<uint16_t> idx;
        if (!strips) {
            g.u32();             // nº de puntos
            bool hasTris = g.u8() != 0;
            if (hasTris) {
                idx.resize(size_t(numTris) * 3);
                for (auto& v : idx) v = g.u16();
            }
        } else {
            uint16_t numStrips = g.u16();
            std::vector<uint16_t> lens(numStrips);
            for (auto& l : lens) l = g.u16();
            bool hasPoints = g.u8() != 0;
            if (hasPoints) {
                for (uint16_t l : lens) {
                    std::vector<uint16_t> s(l);
                    for (auto& v : s) v = g.u16();
                    for (size_t k = 2; k < s.size(); ++k) {
                        uint16_t a = s[k - 2], b = s[k - 1], c = s[k];
                        if (a == b || b == c || a == c) continue;
                        if (k & 1) { idx.push_back(a); idx.push_back(c); idx.push_back(b); }
                        else { idx.push_back(a); idx.push_back(b); idx.push_back(c); }
                    }
                }
            }
        }
        if (g.bad || pos.empty() || idx.empty()) return false;
        for (uint16_t i : idx)
            if (i >= nv) return false;

        sh.positions.resize(pos.size());
        for (size_t v = 0; v < nv; ++v) xf.apply(&pos[v * 3], &sh.positions[v * 3]);
        if (!nrm.empty()) {
            sh.normals.resize(nrm.size());
            for (size_t v = 0; v < nv; ++v) xf.applyDir(&nrm[v * 3], &sh.normals[v * 3]);
        }
        if (tan.size() == size_t(nv) * 3 && bin.size() == tan.size() && nrm.size() == tan.size() && uv.size() == size_t(nv) * 2) {
            sh.tangents.resize(size_t(nv) * 4);
            for (size_t v = 0; v < nv; ++v) {
                float tv[3], b[3];
                xf.applyDir(&tan[v * 3], tv);
                xf.applyDir(&bin[v * 3], b);
                const float* n = &sh.normals[v * 3];
                const float len = std::sqrt(tv[0] * tv[0] + tv[1] * tv[1] + tv[2] * tv[2]);
                const float side = (n[1] * tv[2] - n[2] * tv[1]) * b[0] + (n[2] * tv[0] - n[0] * tv[2]) * b[1] + (n[0] * tv[1] - n[1] * tv[0]) * b[2];
                for (size_t k = 0; k < 3; ++k) sh.tangents[v * 4 + k] = std::isfinite(len) && len > 0 ? int8_t(std::lround(tv[k] / len * 127.0f)) : int8_t(0);
                sh.tangents[v * 4 + 3] = side < 0 ? int8_t(-127) : int8_t(127);
            }
        } else {
            sh.relief.clear(), sh.gloss = 0;
        }
        sh.uvs = std::move(uv);
        if (col.size() == size_t(nv) * 4) {
            sh.colors.resize(col.size());
            for (size_t k = 0; k < col.size(); ++k) {
                float c = col[k] < 0 ? 0 : col[k] > 1 ? 1 : col[k];
                sh.colors[k] = uint8_t(c * 255.0f + 0.5f);
            }
        }
        // Si la transformación acumulada es un espejo (determinante negativo, p. ej. la puerta izquierda de un
        // armario hecha reflejando la derecha), los triángulos quedan del revés y se descartarían por la cara de atrás
        const float* r = xf.r;
        float det = (r[0] * (r[4] * r[8] - r[5] * r[7]) - r[1] * (r[3] * r[8] - r[5] * r[6]) +
                     r[2] * (r[3] * r[7] - r[4] * r[6])) * xf.s;
        if (det < 0) {
            for (size_t k = 0; k + 2 < idx.size(); k += 3) std::swap(idx[k + 1], idx[k + 2]);
            sh.mirrored = true;
        }
        sh.indices = std::move(idx);
        return true;
    };

    std::vector<bool> visited(numBlocks, false);
    auto nameOf = [&](int32_t idx) -> std::string {
        return (idx >= 0 && size_t(idx) < h.strings.size()) ? h.strings[size_t(idx)] : std::string();
    };

    // NiSkinInstance / BSDismemberSkinInstance + NiSkinData -> NifSkin. false si no se entiende.
    auto readSkin = [&](int32_t inst, size_t nv, NifSkin& sk) -> bool {
        const std::string& it = typeOf(inst);
        if (it != "NiSkinInstance" && it != "BSDismemberSkinInstance") return false;
        Reader r = blockReader(inst);
        int32_t dataRef = r.i32();
        r.i32();  // partición
        r.i32();  // raíz del esqueleto
        uint32_t nb = r.u32();
        if (r.bad || nb > 256) return false;
        std::vector<int32_t> boneRefs(nb);
        for (auto& b : boneRefs) b = r.i32();
        for (int32_t b : boneRefs) {
            if (b < 0 || uint32_t(b) >= numBlocks) return false;
            Reader nr = blockReader(b);
            sk.bones.push_back(nameOf(nr.i32()));
            sk.boneBlock.push_back(b);
        }
        if (it == "BSDismemberSkinInstance") {
            const uint32_t np = r.u32();
            for (uint32_t i = 0; i < np && i < 256 && !r.bad; ++i) {
                r.u16();  // flags
                const uint16_t part = r.u16();
                if (!r.bad) sk.parts.push_back(part);
            }
        }
        if (typeOf(dataRef) != "NiSkinData") return false;
        Reader d = blockReader(dataRef);
        auto readXf = [&](Xform& x) {
            for (float& v : x.r) v = d.f32();
            for (float& v : x.t) v = d.f32();
            x.s = d.f32();
        };
        readXf(sk.overall);
        uint32_t nb2 = d.u32();
        bool hasWeights = d.u8() != 0;
        if (nb2 != nb || !hasWeights) return false;
        sk.boneSkin.resize(nb);
        sk.vBone.assign(nv * 4, 0);
        sk.vWeight.assign(nv * 4, 0.0f);
        for (uint32_t b = 0; b < nb; ++b) {
            readXf(sk.boneSkin[b]);
            d.skip(16);  // esfera envolvente
            uint16_t n = d.u16();
            for (uint16_t k = 0; k < n; ++k) {
                uint16_t v = d.u16();
                float w = d.f32();
                if (v >= nv || w <= 0) continue;
                // Se guardan los 4 pesos mayores
                int slot = -1;
                for (int q = 0; q < 4; ++q)
                    if (sk.vWeight[v * 4 + q] == 0) { slot = q; break; }
                if (slot < 0) {
                    int lo = 0;
                    for (int q = 1; q < 4; ++q)
                        if (sk.vWeight[v * 4 + q] < sk.vWeight[v * 4 + lo]) lo = q;
                    if (sk.vWeight[v * 4 + lo] >= w) continue;
                    slot = lo;
                }
                sk.vBone[v * 4 + slot] = uint16_t(b);
                sk.vWeight[v * 4 + slot] = w;
            }
        }
        return !d.bad;
    };

    // Lo que un NiVisController tiene escondido en el instante 0. El fichero no lo marca como oculto.
    std::vector<bool> hiddenAtStart(numBlocks, false);
    for (uint32_t b = 0; b < numBlocks; ++b) {
        if (typeOf(int32_t(b)) != "NiVisController") continue;
        Reader c = blockReader(int32_t(b));
        c.i32(); c.u16(); c.skip(16);  // siguiente, flags, frecuencia, fase, principio y fin
        const int32_t target = c.i32(), interp = c.i32();
        if (c.bad || target < 0 || uint32_t(target) >= numBlocks || typeOf(interp) != "NiBoolInterpolator") continue;
        Reader r = blockReader(interp);
        uint8_t on = r.u8();
        const int32_t keys = r.i32();
        if (!r.bad && typeOf(keys) == "NiBoolData") {
            Reader d = blockReader(keys);
            const uint32_t n = d.u32();
            if (n) d.u32();  // tipo de interpolación
            for (uint32_t k = 0; k < n && !d.bad; ++k) {
                const float t = d.f32();
                const uint8_t v = d.u8();
                if (!d.bad && (k == 0 || t <= 0)) on = v;
            }
        }
        hiddenAtStart[size_t(target)] = on == 0;
    }
    int hiddenDepth = 0;
    int orderedDepth = 0;
    int shadedDepth = 0;  // nodos por encima con un sombreador, que vale para lo que cuelga de ellos
    const auto shaded = [&](const std::vector<int32_t>& props) {
        return std::any_of(props.begin(), props.end(), [&](int32_t p) { return typeOf(p).find("Shader") != std::string::npos; });
    };

    std::function<void(int32_t, const Xform&, int)> walk = [&](int32_t b, const Xform& parent, int parentNode) {
        if (b < 0 || uint32_t(b) >= numBlocks || visited[b]) return;
        visited[b] = true;
        const std::string& t = typeOf(b);
        const bool isStage = stage > 0 && t == "BSDamageStage";
        bool isNode = endsWith(t, "Node") || t == "BSMasterParticleSystem" || isStage;
        // BSSegmentedTriShape (bloques de LOD lejano) es un NiTriShape con una lista de segmentos al final
        bool isGeom = t == "NiTriShape" || t == "NiTriStrips" || t == "BSSegmentedTriShape";
        if (!isNode && !isGeom) return;
        Reader rd = blockReader(b);
        AvObject av;
        readAvObject(rd, av);
        if (rd.bad || ((av.flags & 1) && !isStage)) return;  // oculto (los de una etapa siempre lo están: los enseña el juego)
        if (isStage) {
            Reader end = rd;
            for (int list = 0; list < 2; ++list)
                for (uint32_t n = std::min<uint32_t>(end.u32(), 4096); n && !end.bad; --n) end.i32();
            const int first = end.u8(), last = end.u8();
            if (end.bad || stage < first || stage > last) return;
        }
        struct Depth {
            int& n;
            const bool on;
            Depth(int& c, bool o) : n(c), on(o) { n += on; }
            ~Depth() { n -= on; }
        } depth(hiddenDepth, hiddenAtStart[size_t(b)]), lit(shadedDepth, isNode && shaded(av.properties)), inOrder(orderedDepth, t == "BSOrderedNode");
        std::string name = (av.name >= 0 && size_t(av.name) < h.strings.size()) ? h.strings[size_t(av.name)] : "";
        // Los nodos "EditorMarker" solo se ven en el editor del juego: el motor los descarta por el nombre.
        if (name.size() >= 12) {
            std::string low = name.substr(0, 12);
            for (char& ch : low) ch = char(std::tolower(uint8_t(ch)));
            if (low == "editormarker") { out.skippedEditorMarkers++; return; }
        }
        // Objetos de la celda: el juego pone la raíz donde dice la referencia y descarta su transformación propia.
        // VDnWallEndCorInR01 (la pared de detrás de la barra del cumpleaños) la trae girada 180° y, aplicándola, se veía
        // por detrás (hueco); la camilla del parto (OperatingTable01), girada 90°
        if (ignoreRoot && parentNode < 0 && isNode) av.xf = Xform();
        Xform xf = parent * av.xf;
        if (isNode) {
            NifNode node;
            node.name = name;
            node.parent = parentNode;
            node.block = b;
            node.local = av.xf;
            node.world = xf;
            for (int32_t e : av.extras) {
                if (e < 0 || uint32_t(e) >= numBlocks || typeOf(e) != "NiStringExtraData") continue;
                Reader x = blockReader(e);
                const int32_t key = x.i32(), value = x.i32();
                if (x.bad || key < 0 || value < 0 || size_t(key) >= h.strings.size() || size_t(value) >= h.strings.size()) continue;
                // "UPB" suele llevar datos de exportación (ColGroupInfo...); solo cuenta si nombra un hueso
                const std::string& k = h.strings[size_t(key)];
                const std::string& v = h.strings[size_t(value)];
                if (k == "Prn" || (k == "UPB" && v.rfind("Bip01", 0) == 0)) node.prn = v;
            }
            int me = int(out.nodes.size());
            out.nodes.push_back(std::move(node));
            uint32_t n = rd.u32();
            if (n > 4096) return;
            std::vector<int32_t> kids(n);
            for (auto& k : kids) k = rd.i32();
            if (rd.bad) return;
            // NiSwitchNode / NiLODNode: solo el primer hijo (el de más detalle)
            if (t == "NiSwitchNode" || t == "NiLODNode") {
                if (!kids.empty()) walk(kids[0], xf, me);
                return;
            }
            for (int32_t k : kids) walk(k, xf, me);
        } else {
            int32_t dataRef = rd.i32();
            int32_t skin = rd.i32();
            // Mallas con esqueleto: de momento se pintan quietas, en su pose de reposo (vale para objetos
            // como el osito o la fregona; los personajes necesitarán el esqueleto de verdad).
            if (skin >= 0) out.skippedSkinned++;
            NifShape sh;
            sh.parentNode = parentNode;
            sh.block = b;
            sh.name = name;
            sh.startsHidden = hiddenDepth > 0;
            sh.local = av.xf;
            shadeInfo(av.properties, sh);
            if (!nifKeepUnshaded && !av.properties.empty() && !shadedDepth && !shaded(av.properties)) { out.skippedUnshaded++; return; }
            // Deformar lo de detrás pediría copiar la imagen a medio pintar, muy caro en las gafas: no se cargan. Pintadas
            // como una malla cualquiera son manchas blancas (los propulsores de Andy en el cumpleaños)
            if (sh.shaderFlags >= 0 && (sh.shaderFlags & kShaderRefraction)) { out.skippedRefraction++; return; }
            if (!readGeometry(dataRef, xf, sh)) return;
            if (sh.steel > 0 && skin < 0 && (sh.relief.find("\\metalscrapshingle") != std::string::npos || sh.relief.find("\\metalscrapbeams") != std::string::npos)) weatherPlates(sh);
            sh.ordered = orderedDepth > 0;
            finishGlass(sh);
            if (skin >= 0) {
                // Se guarda la geometría sin transformar para poder deformarla con otra pose
                Xform inv = xf.inverse();
                size_t nv = sh.positions.size() / 3;
                sh.rawPositions.resize(nv * 3);
                for (size_t v = 0; v < nv; ++v) inv.apply(&sh.positions[v * 3], &sh.rawPositions[v * 3]);
                if (!sh.normals.empty()) {
                    sh.rawNormals.resize(nv * 3);
                    for (size_t v = 0; v < nv; ++v) inv.applyDir(&sh.normals[v * 3], &sh.rawNormals[v * 3]);
                }
                if (!sh.tangents.empty()) turnTangents(inv, sh.tangents, sh.rawTangents);
                sh.skinned = readSkin(skin, nv, sh.skin);
                if (!sh.skinned) {
                    sh.rawTangents.clear();
                    sh.rawPositions.clear();
                    sh.rawNormals.clear();
                    sh.skin = {};
                }
            }
            out.shapes.push_back(std::move(sh));
        }
    };

    // Las raíces vienen al final del fichero (footer); en la práctica la raíz es el bloque 0.
    Xform identity;
    walk(0, identity, -1);

    // Cuáles se ordenan solas (NifShape::alone). Las calcas y lo grande (un muro con su capa de mugre) no: comparten sitio con lo que
    // tapan, y manda el orden del fichero
    constexpr float kSmallGlass = 120;
    std::vector<NifShape*> glass;
    for (NifShape& s : out.shapes) {
        if (s.ordered || s.skinned || s.positions.empty() || !(s.pane || (s.glass() && !s.decal()))) continue;
        float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
        for (size_t i = 0; i < s.positions.size(); ++i) lo[i % 3] = std::min(lo[i % 3], s.positions[i]), hi[i % 3] = std::max(hi[i % 3], s.positions[i]);
        for (int k = 0; k < 3; ++k) s.center[k] = (lo[k] + hi[k]) / 2;
        s.alone = s.pane;
        if (!s.pane && std::hypot(hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2]) < kSmallGlass) glass.push_back(&s);
    }
    if (glass.size() > 1)
        for (NifShape* s : glass) s->alone = true;
    return true;
}

namespace {

std::string lower(std::string s) {
    for (char& c : s) c = char(std::tolower(uint8_t(c)));
    return s;
}

bool validF(float v) { return std::fabs(v) < 1e30f; }  // el NIF marca "sin valor" con FLT_MAX

void quatToRows(const float q[4], float r[9]) {
    float w = q[0], x = q[1], y = q[2], z = q[3];
    float n = std::sqrt(w * w + x * x + y * y + z * z);
    if (n > 0) { w /= n; x /= n; y /= n; z /= n; }
    r[0] = 1 - 2 * (y * y + z * z); r[1] = 2 * (x * y - w * z);     r[2] = 2 * (x * z + w * y);
    r[3] = 2 * (x * y + w * z);     r[4] = 1 - 2 * (x * x + z * z); r[5] = 2 * (y * z - w * x);
    r[6] = 2 * (x * z - w * y);     r[7] = 2 * (y * z + w * x);     r[8] = 1 - 2 * (x * x + y * y);
}

}  // namespace

namespace {

// B-spline cúbica abierta y uniforme (nudos repetidos en los extremos), evaluada con de Boor.
// cp: n puntos de dim componentes. x en [0, 1].
void bsplineEval(const std::vector<float>& cp, int n, int dim, float x, float* out) {
    if (n <= 0) return;
    if (n < 4) {
        for (int c = 0; c < dim; ++c) out[c] = cp[size_t(c)];
        return;
    }
    const int p = 3;
    auto knot = [&](int j) -> float {
        if (j <= p) return 0.0f;
        if (j >= n) return 1.0f;
        return float(j - p) / float(n - p);
    };
    x = x < 0 ? 0 : x > 1 ? 1 : x;
    int s = p + int(x * float(n - p));
    if (s > n - 1) s = n - 1;
    float d[4][4];
    for (int j = 0; j <= p; ++j)
        for (int c = 0; c < dim; ++c) d[j][c] = cp[size_t((j + s - p) * dim + c)];
    for (int r = 1; r <= p; ++r)
        for (int j = p; j >= r; --j) {
            float k0 = knot(j + s - p), k1 = knot(j + 1 + s - r);
            float a = k1 > k0 ? (x - k0) / (k1 - k0) : 0.0f;
            for (int c = 0; c < dim; ++c) d[j][c] = (1 - a) * d[j - 1][c] + a * d[j][c];
        }
    for (int c = 0; c < dim; ++c) out[c] = d[p][c];
}

// Claves con tiempo: interpolación lineal (cuaterniones normalizados por el camino corto)
void keyEval(const std::vector<float>& times, const std::vector<float>& vals, int dim, float t, float* out, bool quat) {
    size_t n = times.size();
    if (n == 0) return;
    if (t <= times[0] || n == 1) { for (int c = 0; c < dim; ++c) out[c] = vals[size_t(c)]; return; }
    if (t >= times[n - 1]) { for (int c = 0; c < dim; ++c) out[c] = vals[(n - 1) * dim + c]; return; }
    size_t i = 0;
    while (i + 1 < n && times[i + 1] < t) ++i;
    float span = times[i + 1] - times[i];
    float f = span > 0 ? (t - times[i]) / span : 0.0f;
    const float* a = &vals[i * dim];
    const float* b = &vals[(i + 1) * dim];
    float sign = 1;
    if (quat) {
        float dp = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
        if (dp < 0) sign = -1;
    }
    for (int c = 0; c < dim; ++c) out[c] = a[c] * (1 - f) + b[c] * sign * f;
}

}  // namespace

namespace {

// Movimiento de un nodo (NiTransformInterpolator y sus claves)
void readTransform(const uint8_t* data, const Header& h, int32_t interp, KfTrack& tr) {
    uint32_t numBlocks = uint32_t(h.blockType.size());
    auto typeOf = [&](int32_t b) -> std::string {
        return (b >= 0 && uint32_t(b) < numBlocks) ? h.typeNames[h.blockType[size_t(b)]] : std::string();
    };
    auto blockReader = [&](int32_t b) { return Reader{data + h.blockStart[size_t(b)], h.blockSize[size_t(b)]}; };
    KfKey& k = tr.base;
    Reader t = blockReader(interp);
    float tv[3] = {t.f32(), t.f32(), t.f32()};
    float q[4] = {t.f32(), t.f32(), t.f32(), t.f32()};
    float sc = t.f32();
    int32_t dataRef = t.i32();
    if (validF(tv[0])) { k.hasT = true; std::memcpy(k.t, tv, 12); }
    if (validF(q[0])) { k.hasR = true; std::memcpy(k.q, q, 16); }
    if (validF(sc)) { k.hasS = true; k.s = sc; }
    if (typeOf(dataRef) == "NiTransformData") {
        Reader d = blockReader(dataRef);
        uint32_t nr = d.u32();
        if (nr > 0) {
            uint32_t type = d.u32();
            if (type == 4) {
                // Rotación por ejes (XYZ): tres grupos de claves de un ángulo cada uno
                for (int ax = 0; ax < 3 && !d.bad; ++ax) {
                    uint32_t nk = d.u32();
                    uint32_t kt = nk > 0 ? d.u32() : 0;
                    if (nk > 4096) { d.bad = true; break; }
                    for (uint32_t j = 0; j < nk && !d.bad; ++j) {
                        tr.eTime[ax].push_back(d.f32());
                        tr.eVal[ax].push_back(d.f32());
                        if (kt == 2) d.skip(8);        // tangentes
                        else if (kt == 3) d.skip(12);  // tensión, continuidad, sesgo
                    }
                }
            } else {
                for (uint32_t j = 0; j < nr && !d.bad; ++j) {
                    tr.rTime.push_back(d.f32());
                    for (int c = 0; c < 4; ++c) tr.rVal.push_back(d.f32());
                    if (type == 3) d.skip(12);
                }
            }
        }
        if (!d.bad) {
            uint32_t nt = d.u32();
            uint32_t type = nt > 0 ? d.u32() : 0;
            for (uint32_t j = 0; j < nt && !d.bad; ++j) {
                tr.tTime.push_back(d.f32());
                for (int c = 0; c < 3; ++c) tr.tVal.push_back(d.f32());
                if (type == 2) d.skip(24);
                else if (type == 3) d.skip(12);
            }
        }
        if (!d.bad) {
            uint32_t ns = d.u32();
            uint32_t type = ns > 0 ? d.u32() : 0;
            for (uint32_t j = 0; j < ns && !d.bad; ++j) {
                tr.sTime.push_back(d.f32());
                tr.sVal.push_back(d.f32());
                if (type == 2) d.skip(8);
                else if (type == 3) d.skip(12);
            }
        }
        if (d.bad) {
            // Si algo no se entiende, mejor quieto que roto
            if (tr.rVal.size() != tr.rTime.size() * 4) { tr.rTime.clear(); tr.rVal.clear(); }
            if (tr.tVal.size() != tr.tTime.size() * 3) { tr.tTime.clear(); tr.tVal.clear(); }
            if (tr.sVal.size() != tr.sTime.size()) { tr.sTime.clear(); tr.sVal.clear(); }
            for (int ax = 0; ax < 3; ++ax)
                if (tr.eVal[ax].size() != tr.eTime[ax].size()) { tr.eTime[ax].clear(); tr.eVal[ax].clear(); }
        }
    }
}

// Lee un bloque NiControllerSequence (en un .kf o dentro de un NIF): pistas, inicio y fin
void parseSequence(const uint8_t* data, const Header& h, uint32_t b, KfAnim& anim, std::string* name) {
    uint32_t numBlocks = uint32_t(h.blockType.size());
    auto typeOf = [&](int32_t b) -> std::string {
        return (b >= 0 && uint32_t(b) < numBlocks) ? h.typeNames[h.blockType[size_t(b)]] : std::string();
    };
    auto blockReader = [&](int32_t b) { return Reader{data + h.blockStart[size_t(b)], h.blockSize[size_t(b)]}; };
    auto str = [&](int32_t i) { return (i >= 0 && size_t(i) < h.strings.size()) ? h.strings[size_t(i)] : std::string(); };

    {
        Reader r = blockReader(int32_t(b));
        std::string seqName = str(r.i32());
        if (name) *name = seqName;
        uint32_t n = r.u32();
        r.u32();                      // array grow by
        if (n > 1024) return;
        for (uint32_t i = 0; i < n && !r.bad; ++i) {
            int32_t interp = r.i32();
            r.i32();                  // controlador
            int prio = r.u8();        // prioridad
            std::string node = str(r.i32());
            r.i32();                  // propiedad
            const std::string controller = str(r.i32());
            r.i32(); r.i32();         // ids
            if (node.empty()) continue;
            std::string it = typeOf(interp);
            if (controller == "NiVisController" && it == "NiBoolInterpolator") {
                KfVis v;
                v.node = lower(node);
                Reader b = blockReader(interp);
                const uint8_t fixed = b.u8();  // 2: no lo trae
                const int32_t keys = b.i32();
                if (typeOf(keys) == "NiBoolData") {
                    Reader d = blockReader(keys);
                    const uint32_t count = d.u32();
                    if (count) d.u32();  // tipo de interpolación
                    for (uint32_t k = 0; k < count; ++k) {
                        const float t = d.f32();
                        const uint8_t on = d.u8();
                        if (d.bad) break;
                        v.times.push_back(t), v.values.push_back(on);
                    }
                }
                if (v.values.empty() && !b.bad && fixed < 2) v.times.push_back(0), v.values.push_back(fixed);
                if (!v.values.empty()) anim.vis.push_back(std::move(v));
                continue;
            }
            KfTrack tr;
            tr.node = lower(node);
            tr.priority = prio;
            KfKey& k = tr.base;
            if (it == "NiTransformInterpolator") {
                readTransform(data, h, interp, tr);
            } else if (it == "NiBSplineCompTransformInterpolator") {
                Reader t = blockReader(interp);
                tr.start = t.f32();
                tr.stop = t.f32();
                int32_t splineRef = t.i32();
                int32_t basisRef = t.i32();
                float tv[3] = {t.f32(), t.f32(), t.f32()};
                float q[4] = {t.f32(), t.f32(), t.f32(), t.f32()};
                float sc = t.f32();
                uint32_t hT = t.u32(), hR = t.u32(), hS = t.u32();
                float tOff = t.f32(), tHalf = t.f32(), rOff = t.f32(), rHalf = t.f32(), sOff = t.f32(), sHalf = t.f32();
                if (t.bad) continue;
                if (validF(tv[0])) { k.hasT = true; std::memcpy(k.t, tv, 12); }
                if (validF(q[0])) { k.hasR = true; std::memcpy(k.q, q, 16); }
                if (validF(sc)) { k.hasS = true; k.s = sc; }
                if (typeOf(basisRef) == "NiBSplineBasisData") {
                    Reader bd = blockReader(basisRef);
                    tr.nCp = int(bd.u32());
                }
                if (typeOf(splineRef) == "NiBSplineData" && tr.nCp > 0) {
                    Reader d = blockReader(splineRef);
                    uint32_t nf = d.u32();
                    d.skip(size_t(nf) * 4);
                    uint32_t nc = d.u32();
                    size_t base = d.pos;
                    auto comp = [&](uint32_t idx, float off, float half) {
                        Reader c = d;
                        c.pos = base + size_t(idx) * 2;
                        int16_t v = int16_t(c.u16());
                        return off + (float(v) / 32767.0f) * half;
                    };
                    uint32_t cpn = uint32_t(tr.nCp);
                    if (hT != 0xFFFF && hT + cpn * 3 <= nc)
                        for (uint32_t j = 0; j < cpn * 3; ++j) tr.cT.push_back(comp(hT + j, tOff, tHalf));
                    if (hR != 0xFFFF && hR + cpn * 4 <= nc)
                        for (uint32_t j = 0; j < cpn * 4; ++j) tr.cR.push_back(comp(hR + j, rOff, rHalf));
                    if (hS != 0xFFFF && hS + cpn <= nc)
                        for (uint32_t j = 0; j < cpn; ++j) tr.cS.push_back(comp(hS + j, sOff, sHalf));
                }
            } else {
                continue;
            }
            bool any = k.hasT || k.hasR || k.hasS || !tr.rTime.empty() || !tr.tTime.empty() || !tr.sTime.empty() ||
                       !tr.eTime[0].empty() || !tr.eTime[1].empty() || !tr.eTime[2].empty() ||
                       !tr.cT.empty() || !tr.cR.empty() || !tr.cS.empty();
            if (any) anim.tracks.push_back(std::move(tr));
        }
        // Tras los bloques controlados: peso, claves de texto, tipo de ciclo, frecuencia, inicio, fin
        float w = r.f32();
        (void)w;
        r.i32();
        const uint32_t cycle = r.u32();
        r.f32();
        float st = r.f32(), en = r.f32();
        if (!r.bad && cycle < 3) anim.cycle = int(cycle);
        if (!r.bad && en > st) {
            anim.duration = en - st;
            anim.start = st;
        }
    }
    if (anim.duration <= 0)
        for (const KfTrack& t : anim.tracks) {
            anim.duration = std::max(anim.duration, t.stop - t.start);
            if (!t.rTime.empty()) anim.duration = std::max(anim.duration, t.rTime.back());
            if (!t.tTime.empty()) anim.duration = std::max(anim.duration, t.tTime.back());
            for (int ax = 0; ax < 3; ++ax)
                if (!t.eTime[ax].empty()) anim.duration = std::max(anim.duration, t.eTime[ax].back());
        }
}

}  // namespace

bool loadNifTransformTrack(const uint8_t* data, const NifBlocks& h, uint32_t block, KfTrack& out) {
    out = {};
    if (block >= h.blockType.size() || h.typeNames[h.blockType[block]] != "NiTransformInterpolator") return false;
    readTransform(data, h, int32_t(block), out);
    return true;
}

bool loadKf(const uint8_t* data, size_t size, KfAnim& anim, std::string* error) {
    anim = {};
    Header h;
    if (!parseHeader(data, size, h, error, 24)) return false;  // las hay de antes (BS 26 a 31), con las mismas pistas
    for (uint32_t b = 0; b < h.blockType.size(); ++b) {
        if (h.typeNames[h.blockType[b]] != "NiControllerSequence") continue;
        parseSequence(data, h, b, anim, nullptr);
        break;  // la primera secuencia
    }
    for (uint32_t b = 0; b < h.blockType.size(); ++b) {
        if (h.typeNames[h.blockType[b]] != "NiTextKeyExtraData") continue;
        Reader r{data + h.blockStart[b], h.blockSize[b]};
        r.i32();
        uint32_t n = r.u32();
        for (uint32_t i = 0; i < n && i < 256 && !r.bad; ++i) {
            float t = r.f32() - anim.start;
            int32_t si = r.i32();
            if (si >= 0 && size_t(si) < h.strings.size()) anim.textKeys.emplace_back(std::max(0.0f, t), h.strings[size_t(si)]);
            std::string k = si >= 0 && size_t(si) < h.strings.size() ? lower(h.strings[size_t(si)]) : std::string();
            if (k == "startloop") anim.loopStart = std::max(0.0f, t);
            else if (k == "endloop") anim.loopStop = t;
        }
        break;
    }
    if (anim.loopStart >= 0 && anim.loopStop <= anim.loopStart) anim.loopStart = anim.loopStop = -1;
    if (anim.tracks.empty()) {
        setErr(error, "sin pistas de transformación");
        return false;
    }
    return true;
}

bool loadFurnitureMarkers(const uint8_t* data, size_t size, std::vector<FurnitureMarker>& out) {
    Header h;
    if (!parseHeader(data, size, h, nullptr)) return false;
    for (uint32_t b = 0; b < h.blockType.size(); ++b) {
        if (h.typeNames[h.blockType[b]] != "BSFurnitureMarker") continue;
        Reader r{data + h.blockStart[b], h.blockSize[b]};
        r.i32();
        uint32_t n = r.u32();
        for (uint32_t i = 0; i < n && i < 64 && !r.bad; ++i) {
            FurnitureMarker m;
            for (float& c : m.offset) c = r.f32();
            m.heading = float(r.u16()) / 1000.0f;  // milirradianes
            m.id = r.u8();
            r.u8();
            if (!r.bad) out.push_back(m);
        }
    }
    return !out.empty();
}

bool loadNifSequences(const uint8_t* data, size_t size, NifSequences& out, std::string* error) {
    out = {};
    Header h;
    if (!parseHeader(data, size, h, error)) return false;
    for (uint32_t b = 0; b < h.blockType.size(); ++b) {
        if (h.typeNames[h.blockType[b]] != "NiControllerSequence") continue;
        NifSequence s;
        parseSequence(data, h, b, s.anim, &s.name);
        out.hides = out.hides || !s.anim.vis.empty();
        if (!s.anim.tracks.empty() || !s.anim.vis.empty()) out.sequences.push_back(std::move(s));
        else if (s.anim.duration > 0) out.still.push_back(std::move(s));
    }
    return true;
}

namespace {
const NifSequence* namedSequence(const std::vector<NifSequence>& list, const std::string& name) {
    for (const NifSequence& s : list)
        if (s.name.size() == name.size() &&
            std::equal(s.name.begin(), s.name.end(), name.begin(),
                       [](char a, char b) { return std::tolower(uint8_t(a)) == std::tolower(uint8_t(b)); }))
            return &s;
    return nullptr;
}
}  // namespace

const NifSequence* NifSequences::find(const std::string& name) const { return namedSequence(sequences, name); }
const NifSequence* NifSequences::mover(const std::string& name) const {
    const NifSequence* s = find(name);
    return s && !s->anim.tracks.empty() ? s : nullptr;
}
const NifSequence* NifSequences::findAny(const std::string& name) const {
    const NifSequence* s = find(name);
    return s ? s : namedSequence(still, name);
}

bool KfVis::seen(float t) const {
    size_t k = 0;
    while (k + 1 < times.size() && times[k + 1] <= t + 1e-4f) ++k;
    return values.empty() || values[k];
}

void sampleKfTrack(const KfTrack& tr, float t, KfKey& k) {
    k = tr.base;
    k.prio = tr.priority;
    float span = tr.stop - tr.start;
    float x = span > 0 ? (t - tr.start) / span : 0.0f;
    if (!tr.cT.empty()) { bsplineEval(tr.cT, tr.nCp, 3, x, k.t); k.hasT = true; }
    if (!tr.cR.empty()) { bsplineEval(tr.cR, tr.nCp, 4, x, k.q); k.hasR = true; }
    if (!tr.cS.empty()) { bsplineEval(tr.cS, tr.nCp, 1, x, &k.s); k.hasS = true; }
    if (!tr.rTime.empty()) { keyEval(tr.rTime, tr.rVal, 4, t, k.q, true); k.hasR = true; }
    if (!tr.eTime[0].empty() || !tr.eTime[1].empty() || !tr.eTime[2].empty()) {
        // Ángulos por eje -> cuaternión de Rz * Ry * Rx (primero gira X y al final Z). Al revés, los huesos con
        // giro en varios ejes salían mal: las hormigas y los escorpiones, erguidos. Es el orden que reproduce el
        // reposo de los esqueletos (f3info criaturas <Data> --ejes)
        float a[3] = {0, 0, 0};
        for (int ax = 0; ax < 3; ++ax)
            if (!tr.eTime[ax].empty()) keyEval(tr.eTime[ax], tr.eVal[ax], 1, t, &a[ax], false);
        float q[4] = {1, 0, 0, 0};
        for (int ax = 0; ax < 3; ++ax) {
            float h = a[ax] * 0.5f, c = std::cos(h), sn = std::sin(h);
            float b[4] = {c, ax == 0 ? sn : 0, ax == 1 ? sn : 0, ax == 2 ? sn : 0};
            float r[4] = {b[0] * q[0] - b[1] * q[1] - b[2] * q[2] - b[3] * q[3],
                          b[0] * q[1] + b[1] * q[0] + b[2] * q[3] - b[3] * q[2],
                          b[0] * q[2] - b[1] * q[3] + b[2] * q[0] + b[3] * q[1],
                          b[0] * q[3] + b[1] * q[2] - b[2] * q[1] + b[3] * q[0]};
            std::memcpy(q, r, sizeof(q));
        }
        std::memcpy(k.q, q, sizeof(q));
        k.hasR = true;
    }
    if (!tr.tTime.empty()) { keyEval(tr.tTime, tr.tVal, 3, t, k.t, false); k.hasT = true; }
    if (!tr.sTime.empty()) { keyEval(tr.sTime, tr.sVal, 1, t, &k.s, false); k.hasS = true; }
}

void KfAnim::sample(float t, std::map<std::string, KfKey>& out) const {
    out.clear();
    for (const KfTrack& tr : tracks) sampleKfTrack(tr, t, out[tr.node]);
}

bool loadKfFirstFrame(const uint8_t* data, size_t size, std::map<std::string, KfKey>& out, std::string* error) {
    KfAnim a;
    if (!loadKf(data, size, a, error)) return false;
    a.sample(0, out);
    return true;
}

void poseSkeleton(const NifModel& skel, const std::map<std::string, KfKey>& pose, std::vector<NifXform>& world,
                  PoseFix* fix) {
    world.resize(skel.nodes.size());
    // "Bip01 NonAccum" viene en la animación respecto al actor, así que el reposo de la raíz "Bip01" se sumaría otra
    // vez. En las personas y las criaturas con pies lo compensa lo de abajo (PoseFix). En las que no (hormigas,
    // escorpiones, cucarachas, moscardas...) la altura salía doble y flotaban, y en las que traen la raíz tumbada 90°
    // (centauro, centinela, torreta de techo) el giro salía doble y quedaban de lado: ahí la raíz va sin su reposo.
    auto hip = pose.find("bip01 nonaccum");
    const bool hipMoves = hip != pose.end() && hip->second.hasT && hip->second.hasR;
    const bool noFeet = hipMoves && skel.findNode("Bip01 L Foot") < 0 && skel.findNode("Bip01 R Foot") < 0;
    for (size_t i = 0; i < skel.nodes.size(); ++i) {
        const NifNode& n = skel.nodes[i];
        NifXform local = n.local;
        std::string nm = lower(n.name);
        if (hipMoves && nm == "bip01" && (noFeet || n.local.r[8] < 0.9f)) local = NifXform();
        // "Bip01" es la raíz de acumulación: su movimiento lo aplica el juego al actor (giro y avance), no al esqueleto
        auto it = nm == "bip01" ? pose.end() : pose.find(nm);
        if (it != pose.end()) {
            const KfKey& k = it->second;
            if (k.hasT) std::memcpy(local.t, k.t, 12);
            if (k.hasR) quatToRows(k.q, local.r);
            if (k.hasS) local.s = k.s;
        }
        world[i] = n.parent >= 0 ? world[size_t(n.parent)] * local : local;
    }
    PoseFix local;
    if (!fix) fix = &local;
    if (!fix->valid) {
        fix->valid = true;
        // La animación lleva la altura de la cadera por su cuenta: se apoya la pose en el suelo igualando la
        // altura del pie más bajo con la del reposo.
        float restFoot = 1e9f, poseFoot = 1e9f;
        for (size_t i = 0; i < skel.nodes.size(); ++i) {
            std::string nm = lower(skel.nodes[i].name);
            if (nm != "bip01 l foot" && nm != "bip01 r foot") continue;
            restFoot = std::min(restFoot, skel.nodes[i].world.t[2]);
            poseFoot = std::min(poseFoot, world[i].t[2]);
        }
        if (restFoot < 1e8f) fix->dz = poseFoot - restFoot;
        // Que mire hacia donde mira el reposo: se compara la línea entre los muslos (izquierda -> derecha)
        int l = skel.findNode("Bip01 L Thigh"), r = skel.findNode("Bip01 R Thigh");
        if (l >= 0 && r >= 0) {
            const float* rl = skel.nodes[size_t(l)].world.t;
            const float* rr = skel.nodes[size_t(r)].world.t;
            float a0 = std::atan2(rr[1] - rl[1], rr[0] - rl[0]);
            float a1 = std::atan2(world[size_t(r)].t[1] - world[size_t(l)].t[1], world[size_t(r)].t[0] - world[size_t(l)].t[0]);
            fix->yaw = a0 - a1;
            int p = skel.findNode("Bip01 Pelvis");
            if (p >= 0) {
                fix->pivot[0] = world[size_t(p)].t[0];
                fix->pivot[1] = world[size_t(p)].t[1];
                fix->target[0] = skel.nodes[size_t(p)].world.t[0];
                fix->target[1] = skel.nodes[size_t(p)].world.t[1];
            }
        }
    }
    NifXform rot;
    float c = std::cos(fix->yaw), sn = std::sin(fix->yaw);
    rot.r[0] = c; rot.r[1] = -sn; rot.r[3] = sn; rot.r[4] = c;
    for (NifXform& w : world) {
        w.t[2] -= fix->dz;
        w.t[0] -= fix->pivot[0];
        w.t[1] -= fix->pivot[1];
        w = rot * w;
        w.t[0] += fix->target[0];
        w.t[1] += fix->target[1];
    }
}

namespace {
// ¿Está escondido un nodo antes de que nadie ponga una secuencia? El fichero no lo marca: lo dice la secuencia con la que empieza. Las paredes
// que se rompen de la mansión de Point Lookout traen a la vez la entera y la rota, y el agujero asoma a mitad de Forward
bool hiddenAtRest(const NifSequences& seqs, const std::string& node) {
    const auto track = [&](const char* name) -> const KfVis* {
        if (const NifSequence* s = seqs.find(name))
            for (const KfVis& v : s->anim.vis) if (v.node == node) return &v;
        return nullptr;
    };
    const auto never = [](const KfVis& v) { return std::none_of(v.values.begin(), v.values.end(), [](uint8_t on) { return on != 0; }); };
    for (const char* idle : {"Idle", "SpecialIdle"}) if (const KfVis* v = track(idle)) return never(*v);
    if (const KfVis* v = track("Close")) return !v->values.back();
    for (const char* first : {"Forward", "Open"}) if (const KfVis* v = track(first)) return !v->values.front() && !never(*v);
    return false;
}
}  // namespace

bool hideShapes(const NifModel& model, const NifSequences& seqs, const KfAnim* anim, float t, std::vector<NifXform>& delta) {
    if (!seqs.hides) return false;
    std::map<std::string, bool> gone;  // los nodos que nombra alguna; los que no salen en esta, como en reposo
    for (const NifSequence& s : seqs.sequences)
        for (const KfVis& v : s.anim.vis)
            if (const auto it = gone.try_emplace(v.node, false); it.second) it.first->second = hiddenAtRest(seqs, v.node);
    if (anim)
        for (const KfVis& v : anim->vis) gone[v.node] = !v.seen(t);
    const auto hidden = [&](const std::string& name) {
        const auto it = gone.find(lower(name));
        return it != gone.end() && it->second;
    };
    std::vector<uint8_t> off(model.nodes.size());
    for (size_t i = 0; i < off.size(); ++i) {
        const NifNode& n = model.nodes[i];
        off[i] = (n.parent >= 0 && off[size_t(n.parent)]) || hidden(n.name);
    }
    delta.resize(model.shapes.size());
    bool any = false;
    for (size_t i = 0; i < model.shapes.size(); ++i) {
        const NifShape& sh = model.shapes[i];
        if (!(sh.parentNode >= 0 && size_t(sh.parentNode) < off.size() && off[size_t(sh.parentNode)]) && !hidden(sh.name)) continue;
        delta[i].s = 0;
        any = true;
    }
    return any;
}

void poseRigidShapes(const NifModel& model, const std::map<std::string, KfKey>& pose, std::vector<NifXform>& delta) {
    auto posed = [&](const std::string& name, NifXform local) {
        auto it = pose.find(lower(name));
        if (it != pose.end()) {
            const KfKey& k = it->second;
            if (k.hasT) std::memcpy(local.t, k.t, 12);
            if (k.hasR) quatToRows(k.q, local.r);
            if (k.hasS) local.s = k.s;
        }
        return local;
    };
    std::vector<NifXform> world(model.nodes.size());
    for (size_t i = 0; i < model.nodes.size(); ++i) {
        const NifNode& n = model.nodes[i];
        NifXform local = posed(n.name, n.local);
        world[i] = n.parent >= 0 ? world[size_t(n.parent)] * local : local;
    }
    delta.assign(model.shapes.size(), NifXform{});
    for (size_t i = 0; i < model.shapes.size(); ++i) {
        const NifShape& sh = model.shapes[i];
        if (sh.skinned) continue;
        size_t p = size_t(sh.parentNode);
        bool hasParent = sh.parentNode >= 0 && p < model.nodes.size();
        NifXform rest = hasParent ? model.nodes[p].world * sh.local : sh.local;
        NifXform now = hasParent ? world[p] * posed(sh.name, sh.local) : posed(sh.name, sh.local);
        delta[i] = now * rest.inverse();
    }
}

}  // namespace f3
