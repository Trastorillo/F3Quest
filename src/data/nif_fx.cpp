#include "data/nif_fx.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <iterator>
#include <set>
#include <unordered_map>

namespace f3 {
namespace {

struct Rd {
    const uint8_t* p;
    size_t len, pos = 0;
    bool bad = false;
    bool need(size_t n) {
        if (pos + n > len) { bad = true; return false; }
        return true;
    }
    template <class T> T get() {
        T v{};
        if (need(sizeof(T))) std::memcpy(&v, p + pos, sizeof(T)), pos += sizeof(T);
        return v;
    }
    uint8_t u8() { return get<uint8_t>(); }
    uint16_t u16() { return get<uint16_t>(); }
    uint32_t u32() { return get<uint32_t>(); }
    int32_t i32() { return get<int32_t>(); }
    float f32() { return get<float>(); }
    void f(float* v, int n) { for (int i = 0; i < n; ++i) v[i] = f32(); }
    void skip(size_t n) { if (need(n)) pos += n; }
    std::string sized() {
        const uint32_t n = u32();
        if (!need(n)) return {};
        std::string s(reinterpret_cast<const char*>(p + pos), n);
        pos += n;
        return s;
    }
};

bool finite(float v) { return std::fabs(v) < 1e30f; }  // el NIF marca "sin valor" con -FLT_MAX
std::string low(std::string s) {
    for (char& c : s) c = char(std::tolower(uint8_t(c)));
    return s;
}
bool starts(const std::string& s, const char* p) { return s.compare(0, std::strlen(p), p) == 0; }

struct Parser {
    const uint8_t* data;
    NifBlocks h;
    const NifModel& model;
    NifFx& out;
    std::unordered_map<int, int> nodeOf;   // bloque -> índice en model.nodes
    std::unordered_map<int, int> shapeOf;  // bloque -> índice en model.shapes
    // Interpoladores que pone la secuencia de reposo: bloque del controlador -> interpolador, con el reloj de la secuencia
    struct Managed { int32_t interp; FxClock clock; };
    std::unordered_map<int, Managed> managed;
    std::unordered_map<int, Managed> managedOn;           // el encendido de los emisores («EmitterActive»), el segundo de su controlador
    std::unordered_map<std::string, Managed> movedNodes;  // nodos que mueve la secuencia, por nombre (solo once)
    bool once = false;
    std::set<std::string> skipped;

    int32_t count() const { return int32_t(h.blockType.size()); }
    const std::string& type(int32_t b) const {
        static const std::string none;
        return b >= 0 && b < count() ? h.typeNames[h.blockType[size_t(b)]] : none;
    }
    Rd rd(int32_t b) const { return Rd{data + h.blockStart[size_t(b)], h.blockSize[size_t(b)]}; }
    std::string str(int32_t i) const { return i >= 0 && size_t(i) < h.strings.size() ? h.strings[size_t(i)] : std::string(); }
    int node(int32_t b) const { auto it = nodeOf.find(b); return it == nodeOf.end() ? -1 : it->second; }

    // Principio común de los bloques con nombre: devuelve el primer controlador
    int32_t netHead(Rd& r, std::string* name = nullptr) const {
        const std::string n = str(r.i32());
        if (name) *name = n;
        const uint32_t extra = r.u32();
        if (extra > 256) { r.bad = true; return -1; }
        r.skip(size_t(extra) * 4);
        return r.i32();
    }

    // Controladores en cadena de un bloque
    struct Ctl { int32_t block; std::string type; FxClock clock; int32_t target; Rd rest; };
    std::vector<Ctl> chain(int32_t first) const {
        std::vector<Ctl> v;
        for (int32_t b = first; b >= 0 && b < count() && v.size() < 32;) {
            Rd r = rd(b);
            const int32_t next = r.i32();
            FxClock c;
            c.flags = r.u16();
            c.freq = r.f32(); c.phase = r.f32(); c.start = r.f32(); c.stop = r.f32();
            const int32_t target = r.i32();
            if (r.bad) break;
            v.push_back({b, type(b), c, target, r});
            b = next;
        }
        return v;
    }

    void keys(int32_t dataBlock, FxCurve& c, bool bytes) const {
        const std::string& t = type(dataBlock);
        if (t != "NiFloatData" && t != "NiBoolData" && t != "NiPosData") return;
        Rd r = rd(dataBlock);
        const uint32_t n = r.u32();
        if (!n || n > 65536) return;
        const int kind = int(r.u32());
        FxCurve o = c;
        o.interp = bytes ? 5 : kind;
        for (uint32_t i = 0; i < n && !r.bad; ++i) {
            o.times.push_back(r.f32());
            for (int k = 0; k < c.dim; ++k) o.values.push_back(bytes ? float(r.u8()) : r.f32());
            if (kind == 2) {
                // Primero la tangente de llegada y luego la de salida (comprobado: de 1 a 0 en FXDustMeshSky01 van -1 y -1)
                for (int k = 0; k < c.dim; ++k) o.in.push_back(bytes ? float(r.u8()) : r.f32());
                for (int k = 0; k < c.dim; ++k) o.out.push_back(bytes ? float(r.u8()) : r.f32());
            } else if (kind == 3) {
                const float tension = r.f32(), bias = r.f32(), continuity = r.f32();
                o.in.insert(o.in.end(), {tension, bias, continuity});
            }
        }
        if (r.bad) return;
        if (kind == 3 && !bytes) tcb(o);
        c = std::move(o);
    }
    // Tangentes de unas claves con tensión, sesgo y continuidad (Kochanek y Bartels)
    static void tcb(FxCurve& c) {
        const std::vector<float> p = std::move(c.in);
        const size_t n = c.times.size();
        c.in.assign(n * size_t(c.dim), 0);
        c.out = c.in;
        for (size_t i = 0; i < n; ++i)
            for (int k = 0; k < c.dim; ++k) {
                auto val = [&](size_t j) { return c.values[j * size_t(c.dim) + size_t(k)]; };
                const float a = i ? val(i) - val(i - 1) : (n > 1 ? val(1) - val(0) : 0);
                const float b = i + 1 < n ? val(i + 1) - val(i) : a;
                const float t = p[i * 3], bi = p[i * 3 + 1], co = p[i * 3 + 2];
                float in = 0.5f * (1 - t) * ((1 + bi) * (1 - co) * a + (1 - bi) * (1 + co) * b);
                float ou = 0.5f * (1 - t) * ((1 + bi) * (1 + co) * a + (1 - bi) * (1 - co) * b);
                if (i && i + 1 < n) {  // intervalos desiguales
                    const float d0 = c.times[i] - c.times[i - 1], d1 = c.times[i + 1] - c.times[i];
                    if (d0 + d1 > 0) in *= 2 * d0 / (d0 + d1), ou *= 2 * d1 / (d0 + d1);
                }
                c.in[i * size_t(c.dim) + size_t(k)] = in;
                c.out[i * size_t(c.dim) + size_t(k)] = ou;
            }
        c.interp = 2;
    }

    // Curva de un controlador. false si no tiene interpolador que se entienda (lo lleva una secuencia que no es la
    // de reposo: se queda el valor del fichero).
    bool curve(const Ctl& c, int32_t interp, int dim, FxCurve& o, bool second = false) const {
        FxCurve n;
        n.dim = dim;
        n.clock = c.clock;
        const auto& from = second && once ? managedOn : managed;
        if (auto it = from.find(c.block); it != from.end() && !starts(type(interp), "NiFloatI")) {
            interp = it->second.interp;
            n.clock = it->second.clock;
        }
        const std::string& t = type(interp);
        Rd r{nullptr, 0};
        if (t == "NiFloatInterpolator" || t == "NiPoint3Interpolator") {
            if ((t == "NiFloatInterpolator") != (dim == 1)) return false;
            r = rd(interp);
            r.f(n.base, dim);
            const int32_t d = r.i32();
            const bool has = finite(n.base[0]);
            if (!has) n.base[0] = n.base[1] = n.base[2] = 0;
            keys(d, n, false);
            n.present = has || !n.times.empty();
        } else if (t == "NiBoolInterpolator" || t == "NiBoolTimelineInterpolator") {
            if (dim != 1) return false;
            r = rd(interp);
            const uint8_t v = r.u8();
            n.base[0] = v == 2 ? 1.0f : float(v);  // 2: sin valor
            keys(r.i32(), n, true);
            n.present = v != 2 || !n.times.empty();
        } else {
            return false;
        }
        if (r.bad || !n.present) return false;
        if (n.clock.stop <= n.clock.start && !n.times.empty()) n.clock.start = n.times.front(), n.clock.stop = n.times.back();
        o = std::move(n);
        return true;
    }

    // La secuencia que el objeto lleva puesta sin que nadie se lo pida
    void readIdle() {
        for (int32_t b = 0; b < count(); ++b) {
            if (type(b) != "NiControllerSequence") continue;
            Rd r = rd(b);
            const std::string name = low(str(r.i32()));
            if (once ? !starts(name, "specialidle") && !starts(name, "idle") : name != "idle" && name != "specialidle") continue;
            const uint32_t n = r.u32();
            r.u32();
            if (n > 1024) continue;
            struct Entry { int32_t ctl, interp; std::string node, kind, id; };
            std::vector<Entry> list;
            for (uint32_t i = 0; i < n && !r.bad; ++i) {
                const int32_t interp = r.i32(), ctl = r.i32();
                r.skip(1);
                const std::string node = str(r.i32());
                r.i32();
                const std::string kind = str(r.i32());
                r.i32();
                list.push_back({ctl, interp, node, kind, str(r.i32())});
            }
            r.f32();  // peso
            r.i32();  // claves de texto
            const uint32_t cycle = r.u32();
            FxClock c;
            c.freq = r.f32();
            c.start = r.f32();
            c.stop = r.f32();
            c.flags = uint16_t(8 | ((cycle & 3) << 1));
            if (r.bad) continue;
            for (const Entry& e : list) {
                if (once && e.id == "EmitterActive") managedOn.emplace(e.ctl, Managed{e.interp, c});
                else if (once && e.kind == "NiTransformController") movedNodes.emplace(e.node, Managed{e.interp, c});
                else managed.emplace(e.ctl, Managed{e.interp, c});
            }
            if (once) out.length = std::max(out.length, (c.stop - c.start) / std::max(0.01f, c.freq));
        }
    }

    FxNode& fxNode(int n) {
        for (FxNode& f : out.nodes) if (f.node == n) return f;
        out.nodes.emplace_back();
        out.nodes.back().node = n;
        return out.nodes.back();
    }

    void nodes() {
        for (size_t i = 0; i < model.nodes.size(); ++i) {
            const int32_t b = model.nodes[i].block;
            Rd r = rd(b);
            const int32_t first = netHead(r);
            for (const Ctl& c : chain(first)) {
                Rd k = c.rest;
                if (c.type == "NiTransformController") {
                    const int32_t ip = k.i32();
                    if (type(ip) != "NiTransformInterpolator") continue;
                    if (!once && ((c.clock.flags & 6) == 4 || !(c.clock.flags & 8))) continue;  // va una sola vez: lo lanza algo (la moto que explota)
                    KfTrack tr;
                    if (!loadNifTransformTrack(data, h, uint32_t(ip), tr)) continue;
                    if (tr.rTime.empty() && tr.tTime.empty() && tr.sTime.empty() && tr.eTime[0].empty() && tr.eTime[1].empty() &&
                        tr.eTime[2].empty()) continue;
                    FxNode& f = fxNode(int(i));
                    f.moves = true;
                    f.clock = c.clock;
                    f.track = std::move(tr);
                } else if (c.type == "NiVisController") {
                    FxCurve v;
                    if (curve(c, k.i32(), 1, v) && !v.times.empty()) fxNode(int(i)).visible = std::move(v);
                }
            }
            if (auto it = movedNodes.find(model.nodes[i].name); it != movedNodes.end()) {
                KfTrack tr;
                if (type(it->second.interp) == "NiTransformInterpolator" && loadNifTransformTrack(data, h, uint32_t(it->second.interp), tr) &&
                    !(tr.rTime.empty() && tr.tTime.empty() && tr.sTime.empty() && tr.eTime[0].empty() && tr.eTime[1].empty() && tr.eTime[2].empty())) {
                    FxNode& f = fxNode(int(i));
                    f.moves = true;
                    f.clock = it->second.clock;
                    f.track = std::move(tr);
                }
            }
            if (type(b) == "NiBillboardNode") {
                r = rd(b);
                avObject(r, nullptr, nullptr);
                const uint32_t kids = r.u32();
                r.skip(size_t(kids) * 4);
                const uint32_t fx = r.u32();
                r.skip(size_t(fx) * 4);
                const uint16_t mode = r.u16();
                if (!r.bad) fxNode(int(i)).billboard = mode;
            }
        }
    }

    // NiAVObject. Devuelve el primer controlador.
    int32_t avObject(Rd& r, NifXform* xf, std::vector<int32_t>* props, uint32_t* flags = nullptr, std::string* name = nullptr) const {
        const int32_t first = netHead(r, name);
        const uint32_t fl = r.u32();
        if (flags) *flags = fl;
        NifXform x;
        r.f(x.t, 3);
        r.f(x.r, 9);
        x.s = r.f32();
        if (xf) *xf = x;
        const uint32_t n = r.u32();
        if (n > 64) { r.bad = true; return first; }
        for (uint32_t i = 0; i < n; ++i) {
            const int32_t p = r.i32();
            if (props) props->push_back(p);
        }
        r.i32();
        return first;
    }

    void shapes() {
        for (size_t i = 0; i < model.shapes.size(); ++i) {
            const int32_t b = model.shapes[i].block;
            if (b < 0) continue;
            Rd r = rd(b);
            std::vector<int32_t> props;
            const int32_t first = avObject(r, nullptr, &props);
            FxShape s;
            s.shape = int(i);
            bool any = false;
            for (const Ctl& c : chain(first)) {
                Rd k = c.rest;
                if (c.type != "NiVisController") continue;
                FxCurve v;
                if (curve(c, k.i32(), 1, v) && !v.times.empty()) s.visible = std::move(v), any = true;
            }
            for (int32_t p : props) {
                if (p < 0 || p >= count()) continue;
                Rd pr = rd(p);
                const int32_t pc = netHead(pr);
                if (type(p) == "NiMaterialProperty") {
                    pr.skip(12);
                    pr.f(s.emissiveBase, 3);
                    pr.skip(8);
                    s.multBase = pr.f32();
                }
                if (type(p) == "NiTexturingProperty") {
                    pr.skip(2);                       // flags
                    pr.u32();                         // número de texturas
                    if (pr.u8()) {                    // la base
                        pr.i32(), pr.skip(2);         // fuente y flags
                        if (pr.u8()) {
                            float x[7];               // desplazar U y V, escalar U y V, girar
                            pr.f(x, 5);
                            const uint32_t method = pr.u32();
                            pr.f(x + 5, 2);
                            if (!pr.bad && method <= 2) {
                                s.uvStill[0] = x[0], s.uvStill[1] = x[1], s.uvStill[2] = x[4], s.uvStill[3] = x[2], s.uvStill[4] = x[3];
                                s.uvCenter[0] = x[5], s.uvCenter[1] = x[6];
                                s.uvMethod = int(method);
                                // Quieta, solo la usan las superficies sin luz (BSShaderNoLighting)
                                if (model.shapes[i].unlit && (x[0] != 0 || x[1] != 0 || x[2] != 1 || x[3] != 1 || x[4] != 0 || method == 2))
                                    s.hasUv = any = true;
                            }
                        }
                    }
                }
                for (const Ctl& c : chain(pc)) {
                    Rd k = c.rest;
                    const int32_t ip = k.i32();
                    FxCurve v;
                    if (c.type == "NiTextureTransformController") {
                        const uint8_t map = k.u8();
                        const uint32_t slot = k.u32(), op = k.u32();
                        if (map || slot || op > 4 || k.bad || !curve(c, ip, 1, v)) continue;  // solo la textura base
                        s.uv[op] = std::move(v);
                        s.hasUv = true;
                    } else if (c.type == "NiAlphaController") {
                        if (!curve(c, ip, 1, v)) continue;
                        s.alpha = std::move(v);
                    } else if (c.type == "NiMaterialColorController") {
                        if (k.u16() != 3 || !curve(c, ip, 3, v)) continue;  // 3: la luz propia, la única que pinta este juego
                        s.emissive = std::move(v);
                    } else if (c.type == "BSMaterialEmittanceMultController") {
                        if (!curve(c, ip, 1, v)) continue;
                        s.emissiveMult = std::move(v);
                    } else {
                        skipped.insert(c.type);
                        continue;
                    }
                    any = true;
                }
            }
            if (any) out.shapes.push_back(std::move(s));
        }
    }

    // Nodo que lleva a cada bloque (para los emisores y las fuerzas, que se nombran por bloque)
    int carrier(int32_t b) const {
        if (int n = node(b); n >= 0) return n;
        return -1;
    }

    void systems() {
        // De qué nodo cuelga cada sistema de partículas
        for (size_t i = 0; i < model.nodes.size(); ++i) {
            Rd r = rd(model.nodes[i].block);
            avObject(r, nullptr, nullptr);
            const uint32_t n = r.u32();
            if (n > 4096) continue;
            for (uint32_t k = 0; k < n && !r.bad; ++k) {
                const int32_t c = r.i32();
                const std::string& t = type(c);
                if (t == "NiParticleSystem" || t == "BSStripParticleSystem") system(c, int(i));
                else if (t == "NiMeshParticleSystem") skipped.insert(t);
            }
        }
    }

    void system(int32_t b, int parent) {
        FxSystem s;
        s.node = parent;
        s.strip = type(b) == "BSStripParticleSystem";
        Rd r = rd(b);
        std::vector<int32_t> props;
        uint32_t flags = 0;
        const int32_t first = avObject(r, &s.local, &props, &flags, &s.name);
        if (flags & 1) { skipped.insert("sistema oculto"); return; }
        const int32_t dataRef = r.i32();
        r.i32();                                  // piel
        const uint32_t mats = r.u32();
        if (mats > 16) return;
        r.skip(size_t(mats) * 8 + 4 + 1);         // materiales, el activo y si hay que refrescarlo
        s.worldSpace = r.u8() != 0;
        const uint32_t n = r.u32();
        if (r.bad || n > 256) return;
        std::vector<int32_t> mods(n);
        for (int32_t& m : mods) m = r.i32();
        if (r.bad || !particleData(dataRef, s)) return;
        material(props, s);
        std::vector<std::pair<uint32_t, int32_t>> order;
        for (int32_t m : mods) {
            if (m < 0 || m >= count()) continue;
            Rd q = rd(m);
            q.i32();
            order.push_back({q.u32(), m});
        }
        std::stable_sort(order.begin(), order.end(), [](auto& x, auto& y) { return x.first < y.first; });
        for (auto& [o, m] : order) modifier(m, s);
        controllers(first, s);
        for (const FxEmitter& e : s.emitters)
            if (e.rate.present) {
                out.systems.push_back(std::move(s));
                return;
            }
        // Solo suelta partículas en una secuencia que alguien tiene que pedir (o no tiene emisor)
        skipped.insert(s.emitters.empty() ? "sistema sin emisor" : "sistema sin ritmo en reposo");
    }

    bool particleData(int32_t b, FxSystem& s) {
        const std::string& t = type(b);
        if (t != "NiPSysData" && t != "BSStripPSysData") return false;
        Rd r = rd(b);
        r.i32();
        s.maxParticles = r.u16();
        r.skip(2 + 1);                            // conservar y comprimir; hay vértices (no van en el fichero)
        r.u16();
        r.u8();                                   // normales
        r.skip(16 + 1 + 2 + 4);                   // esfera, hay colores, consistencia, datos de más
        r.u8();                                   // radios
        r.u16();                                  // activas
        r.skip(4);                                // tamaños, giros, ángulos, ejes
        r.u8();                                   // índices de textura
        const int frames = r.u8();
        for (int i = 0; i < frames * 4; ++i) s.frames.push_back(r.f32());
        r.u8();                                   // velocidad de giro
        if (t == "BSStripPSysData") {
            s.strip = true;
            s.stripPoints = r.u16();
            r.skip(8 + 1);
        }
        return !r.bad && s.maxParticles > 0;
    }

    void material(const std::vector<int32_t>& props, FxSystem& s) {
        for (int32_t p : props) {
            if (p < 0 || p >= count()) continue;
            const std::string& t = type(p);
            Rd r = rd(p);
            const int32_t first = netHead(r);
            if (t == "NiAlphaProperty") {
                const uint16_t fl = r.u16();
                s.alphaRef = r.u8();
                s.blend = fl & 1;
                s.src = uint8_t((fl >> 1) & 0xF);
                s.dst = uint8_t((fl >> 5) & 0xF);
                s.alphaTest = (fl & 0x200) != 0;
            } else if (t == "NiMaterialProperty") {
                r.skip(12);
                r.f(s.emissive, 3);
                r.f32();
                s.materialAlpha = r.f32();
                s.emissiveMult = r.f32();
            } else if (t == "BSShaderNoLightingProperty") {
                r.skip(2 + 4 * 4 + 4);
                s.texture = r.sized();
            } else if (t == "BSShaderPPLightingProperty") {
                r.skip(2 + 4 * 4 + 4);
                const int32_t set = r.i32();
                if (type(set) == "BSShaderTextureSet") {
                    Rd ts = rd(set);
                    if (ts.i32() > 0) s.texture = ts.sized();
                }
            }
            for (const Ctl& c : chain(first)) {
                Rd k = c.rest;
                FxCurve v;
                if (c.type == "NiAlphaController" && curve(c, k.i32(), 1, v)) s.alphaC = std::move(v);
                else if (c.type == "NiMaterialColorController") {
                    const int32_t ip = k.i32();
                    if (k.u16() == 3 && curve(c, ip, 3, v)) s.emissiveC = std::move(v);
                }
            }
        }
    }

    void modifier(int32_t b, FxSystem& s) {
        const std::string& t = type(b);
        Rd r = rd(b);
        const std::string name = str(r.i32());
        r.u32();
        r.i32();
        const bool active = r.u8() != 0;
        FxCurve on;
        on.base[0] = active ? 1.0f : 0.0f;
        on.present = true;
        if (t == "NiPSysBoxEmitter" || t == "NiPSysCylinderEmitter" || t == "NiPSysSphereEmitter" || t == "NiPSysMeshEmitter") {
            FxEmitter e;
            e.name = name;
            e.speed = r.f32(); e.speedVar = r.f32();
            e.decl = r.f32(); e.declVar = r.f32();
            e.planar = r.f32(); e.planarVar = r.f32();
            r.f(e.color, 4);
            e.radius = r.f32(); e.radiusVar = r.f32();
            e.life = r.f32(); e.lifeVar = r.f32();
            if (t == "NiPSysMeshEmitter") {
                e.volume = FxVolume::Mesh;
                const uint32_t n = r.u32();
                if (n > 64) return;
                for (uint32_t i = 0; i < n; ++i) emitterMesh(r.i32(), e);
                e.velocityType = int(r.u32());
                e.emitFrom = int(r.u32());
                r.f(e.axis, 3);
                if (e.points.empty()) { skipped.insert("NiPSysMeshEmitter sin malla"); return; }
            } else {
                e.node = carrier(r.i32());
                e.volume = t == "NiPSysBoxEmitter" ? FxVolume::Box : t == "NiPSysSphereEmitter" ? FxVolume::Sphere : FxVolume::Cylinder;
                r.f(e.size, e.volume == FxVolume::Box ? 3 : e.volume == FxVolume::Cylinder ? 2 : 1);
            }
            if (!r.bad) s.emitters.push_back(std::move(e));
        } else if (t == "NiPSysGrowFadeModifier") {
            s.hasGrow = active;
            s.grow = r.f32(); s.growGeneration = r.u16();
            s.fade = r.f32(); s.fadeGeneration = r.u16();
            s.growBase = r.f32();
        } else if (t == "BSPSysSimpleColorModifier") {
            s.hasColor = active;
            s.fadeIn = r.f32(); s.fadeOut = r.f32();
            s.c1End = r.f32(); s.c1Start = r.f32(); s.c2End = r.f32(); s.c2Start = r.f32();
            r.f(s.colors[0], 12);
        } else if (t == "NiPSysRotationModifier") {
            s.hasSpin = active;
            s.spin = r.f32(); s.spinVar = r.f32();
            s.angle = r.f32(); s.angleVar = r.f32();
            s.spinRandomSign = r.u8() != 0;
        } else if (t == "NiPSysGravityModifier") {
            FxForce f;
            f.name = name;
            f.on = on;
            f.node = carrier(r.i32());
            r.f(f.axis, 3);
            f.decay = r.f32(); f.strength = r.f32();
            f.type = int(r.u32());
            f.turbulence = r.f32(); f.turbulenceScale = r.f32();
            f.worldAligned = r.u8() != 0;
            if (!r.bad) s.forces.push_back(std::move(f));
        } else if (t == "NiPSysDragModifier") {
            FxForce f;
            f.kind = FxForce::Drag;
            f.name = name;
            f.on = on;
            f.node = carrier(r.i32());
            r.f(f.axis, 3);
            f.strength = r.f32();
            f.range = r.f32(); f.rangeFalloff = r.f32();
            if (!r.bad) s.forces.push_back(std::move(f));
        } else if (t == "NiPSysBombModifier") {
            FxForce f;
            f.kind = FxForce::Bomb;
            f.name = name;
            f.on = on;
            f.node = carrier(r.i32());
            r.f(f.axis, 3);
            f.decay = r.f32(); f.strength = r.f32();
            f.type = int(r.u32()); f.symmetry = int(r.u32());
            if (!r.bad) s.forces.push_back(std::move(f));
        } else if (t == "BSWindModifier") {  // el viento del tiempo que hace; solo lo llevan dos explosiones
            FxForce f;
            f.kind = FxForce::Wind;
            f.name = name;
            f.on = on;
            f.strength = r.f32();
            if (!r.bad) s.forces.push_back(std::move(f));
        } else if (t == "NiPSysAgeDeathModifier") {
            s.spawnOnDeath = r.u8() != 0;
            const int32_t sp = r.i32();
            if (s.spawnOnDeath && type(sp) == "NiPSysSpawnModifier") {
                Rd q = rd(sp);
                q.skip(13);
                s.spawnGenerations = q.u16();
                s.spawnChance = q.f32();
                s.spawnMin = q.u16(); s.spawnMax = q.u16();
                s.spawnSpeedVar = q.f32(); s.spawnDirVar = q.f32();
                s.spawnLife = q.f32(); s.spawnLifeVar = q.f32();
                if (q.bad) s.spawnOnDeath = false;
            } else {
                s.spawnOnDeath = false;
            }
        } else if (t == "BSPSysStripUpdateModifier") {
            s.stripStep = r.f32();
        } else if (t == "NiPSysColliderManager") {
            int32_t c = r.i32();
            for (int guard = 0; guard < 32 && c >= 0 && c < count(); ++guard) {
                Rd q = rd(c);
                FxPlane p;
                p.sphere = type(c) == "NiPSysSphericalCollider";
                if (!p.sphere && type(c) != "NiPSysPlanarCollider") break;
                p.bounce = q.f32();
                p.spawnOn = q.u8() != 0;
                p.dieOn = q.u8() != 0;
                q.i32();
                q.i32();
                const int32_t next = q.i32();
                p.node = carrier(q.i32());
                p.width = q.f32();
                if (!p.sphere) {
                    p.height = q.f32();
                    q.f(p.x, 3);
                    q.f(p.y, 3);
                }
                if (!q.bad) s.planes.push_back(p);
                c = next;
            }
        } else if (t != "NiPSysPositionModifier" && t != "NiPSysBoundUpdateModifier" && t != "NiPSysSpawnModifier") {
            skipped.insert(t);  // BSParentVelocityModifier...
        }
    }

    // Superficie de la que salen partículas. Se guarda en el espacio del modelo (la pose del fichero).
    void emitterMesh(int32_t b, FxEmitter& e) {
        const std::string& t = type(b);
        if (t != "NiTriShape" && t != "NiTriStrips") return;
        Rd r = rd(b);
        NifXform x;
        avObject(r, &x, nullptr);
        const int32_t d = r.i32();
        if (r.bad || (type(d) != "NiTriShapeData" && type(d) != "NiTriStripsData")) return;
        // Nodo del que cuelga
        for (size_t i = 0; i < model.nodes.size() && e.node < 0; ++i) {
            Rd p = rd(model.nodes[i].block);
            avObject(p, nullptr, nullptr);
            const uint32_t n = p.u32();
            for (uint32_t k = 0; k < n && !p.bad; ++k)
                if (p.i32() == b) e.node = int(i);
        }
        Rd g = rd(d);
        g.i32();
        const uint16_t nv = g.u16();
        g.skip(2);
        if (!g.u8()) return;
        const size_t base = e.points.size() / 3;
        for (int i = 0; i < nv && !g.bad; ++i) {
            float v[3];
            g.f(v, 3);
            x.apply(v, v);
            e.points.insert(e.points.end(), v, v + 3);
        }
        const uint16_t bs = g.u16();
        const bool nrm = g.u8() != 0;
        for (int i = 0; i < nv; ++i) {
            float v[3] = {0, 0, 1};
            if (nrm) g.f(v, 3), x.applyDir(v, v);
            e.normals.insert(e.normals.end(), v, v + 3);
        }
        if (nrm && (bs & 0x1000)) g.skip(size_t(nv) * 24);
        g.skip(16);
        if (g.u8()) g.skip(size_t(nv) * 16);
        if (bs & 1) g.skip(size_t(nv) * 8);
        g.skip(6);
        const uint16_t tris = g.u16();
        if (type(d) == "NiTriShapeData") {
            g.u32();
            if (g.u8())
                for (int i = 0; i < tris * 3 && !g.bad; ++i) {
                    const uint16_t v = g.u16();
                    e.tris.push_back(uint16_t(base + std::min<int>(v, nv - 1)));
                }
        } else {
            std::vector<uint16_t> lens(g.u16());
            for (uint16_t& l : lens) l = g.u16();
            if (g.u8())
                for (uint16_t l : lens) {
                    uint16_t a = 0, c = 0;
                    for (int k = 0; k < l && !g.bad; ++k) {
                        const uint16_t v = std::min<uint16_t>(g.u16(), uint16_t(nv - 1));
                        if (k > 1 && a != c && c != v && a != v)
                            for (uint16_t q : {a, c, v}) e.tris.push_back(uint16_t(base + q));
                        a = c;
                        c = v;
                    }
                }
        }
        if (g.bad) e.points.clear(), e.normals.clear(), e.tris.clear();
    }

    void controllers(int32_t first, FxSystem& s) {
        for (const Ctl& c : chain(first)) {
            Rd k = c.rest;
            const int32_t ip = k.i32();
            FxCurve v;
            if (c.type == "NiVisController") {
                if (curve(c, ip, 1, v)) s.visible = std::move(v);
                continue;
            }
            const std::string target = str(k.i32());
            auto emitter = [&]() -> FxEmitter* {
                for (FxEmitter& e : s.emitters) if (e.name == target) return &e;
                return nullptr;
            };
            FxEmitter* e = emitter();
            if (c.type == "NiPSysEmitterCtlr" || c.type == "BSPSysMultiTargetEmitterCtlr") {
                const int32_t vis = k.i32();
                if (!e) continue;
                if (curve(c, ip, 1, v)) e->rate = std::move(v);
                FxCurve w;
                if (curve(c, vis, 1, w, true)) e->on = std::move(w);
            } else if (starts(c.type, "NiPSysEmitter") && e) {
                if (!curve(c, ip, 1, v)) continue;
                if (c.type == "NiPSysEmitterSpeedCtlr") e->speedC = std::move(v);
                else if (c.type == "NiPSysEmitterLifeSpanCtlr") e->lifeC = std::move(v);
                else if (c.type == "NiPSysEmitterInitialRadiusCtlr") e->radiusC = std::move(v);
                else if (c.type == "NiPSysEmitterDeclinationVarCtlr") e->declVarC = std::move(v);
                else if (c.type == "NiPSysEmitterPlanarAngleVarCtlr") e->planarVarC = std::move(v);
                else skipped.insert(c.type);
            } else if (c.type == "NiPSysGravityStrengthCtlr" || c.type == "NiPSysModifierActiveCtlr") {
                if (!curve(c, ip, 1, v)) continue;
                for (FxForce& f : s.forces)
                    if (f.name == target) (c.type == "NiPSysGravityStrengthCtlr" ? f.strengthC : f.on) = v;
            } else if (c.type != "NiPSysUpdateCtlr" && c.type != "NiPSysResetOnLoopCtlr") {
                skipped.insert(c.type);
            }
        }
    }
};

}  // namespace

float FxClock::at(double t) const {
    const double s = t * double(freq) + double(phase), len = double(stop) - double(start);
    if (len <= 0) return start;
    const int cycle = (flags >> 1) & 3;
    if (cycle == 2) return float(std::min(double(stop), std::max(double(start), s)));
    double x = std::fmod(s - double(start), cycle == 1 ? 2 * len : len);
    if (x < 0) x += cycle == 1 ? 2 * len : len;
    if (x > len) x = 2 * len - x;
    return float(double(start) + x);
}

void FxCurve::sample(double wt, float* v) const {
    const size_t n = times.size(), d = size_t(dim);
    if (!n) { for (size_t k = 0; k < d; ++k) v[k] = base[k]; return; }
    const float t = clock.at(wt);
    size_t j = size_t(std::upper_bound(times.begin(), times.end(), t) - times.begin());
    if (j == 0 || j == n) {
        const size_t i = j ? n - 1 : 0;
        for (size_t k = 0; k < d; ++k) v[k] = values[i * d + k];
        return;
    }
    const size_t i = j - 1;
    const float x = (t - times[i]) / std::max(1e-6f, times[j] - times[i]);
    for (size_t k = 0; k < d; ++k) {
        const float a = values[i * d + k], b = values[j * d + k];
        if (interp == 5) v[k] = a;
        else if (interp == 2 && out.size() == values.size()) {
            const float x2 = x * x, x3 = x2 * x;
            v[k] = a * (2 * x3 - 3 * x2 + 1) + b * (3 * x2 - 2 * x3) + out[i * d + k] * (x3 - 2 * x2 + x) + in[j * d + k] * (x3 - x2);
        } else v[k] = a + (b - a) * x;
    }
}

void fxUvMatrix(int method, const float t[5], const float center[2], float U[3], float V[3]) {
    const float tu = t[0], tv = t[1], su = t[3], sv = t[4], cu = center[0], cv = center[1];
    const float c = std::cos(t[2]), n = std::sin(t[2]);
    if (method == 1) {
        const float x = -cu - tu, y = tv - cv;
        U[0] = c * su, U[1] = n * su, U[2] = (n * y + c * x) * su + cu;
        V[0] = -n * sv, V[1] = c * sv, V[2] = (c * y - n * x) * sv + cv;
    } else if (method == 2) {
        const float x = tu - cu, y = 1 - (tv + cv);
        U[0] = c * su, U[1] = -n * sv, U[2] = n * y + c * x + cu;
        V[0] = -n * su, V[1] = -c * sv, V[2] = -n * x + c * y + cv;
    } else {
        const float x = tu - cu, y = tv - cv;
        U[0] = c * su, U[1] = -n * sv, U[2] = c * x - n * y + cu;
        V[0] = n * su, V[1] = c * sv, V[2] = n * x + c * y + cv;
    }
}

bool loadNifFx(const uint8_t* data, size_t size, const NifModel& model, NifFx& out, bool once) {
    out = {};
    Parser p{data, {}, model, out, {}, {}, {}, {}, {}, once, {}};
    if (!readNifBlocks(data, size, p.h)) return false;
    bool any = false;
    for (const std::string& t : p.h.typeNames)
        any |= starts(t, "NiParticle") || starts(t, "BSStripParticle") || starts(t, "NiBillboard") || (t.size() > 10 && t.compare(t.size() - 10, 10, "Controller") == 0);
    if (!any) return false;
    for (size_t i = 0; i < model.nodes.size(); ++i) p.nodeOf[model.nodes[i].block] = int(i);
    for (size_t i = 0; i < model.shapes.size(); ++i) p.shapeOf[model.shapes[i].block] = int(i);
    p.readIdle();
    p.nodes();
    p.shapes();
    p.systems();
    out.skipped.assign(p.skipped.begin(), p.skipped.end());
    if (once) {
        // Sin secuencia: hasta que acaba el último controlador que no se repite
        auto upTo = [&](const FxClock& c) {
            if ((c.flags & 6) == 4) out.length = std::max(out.length, c.stop / std::max(0.01f, c.freq));
        };
        auto curveEnd = [&](const FxCurve& c) { if (c.present && !c.times.empty()) upTo(c.clock); };
        for (const FxNode& n : out.nodes) { if (n.moves) upTo(n.clock); curveEnd(n.visible); }
        for (const FxShape& s : out.shapes) curveEnd(s.alpha), curveEnd(s.visible), curveEnd(s.emissive);
        for (const FxSystem& s : out.systems) for (const FxEmitter& e : s.emitters) curveEnd(e.rate), curveEnd(e.on);
    }
    return !out.empty();
}

std::vector<NifAddOn> nifAddOns(const uint8_t* data, size_t size, const NifModel& model) {
    std::vector<NifAddOn> out;
    NifFx none;
    Parser p{data, {}, model, none, {}, {}, {}, {}, {}, true, {}};
    if (!readNifBlocks(data, size, p.h)) return out;
    for (size_t i = 0; i < model.nodes.size(); ++i) {
        if (p.type(model.nodes[i].block) != "BSValueNode") continue;
        Rd r = p.rd(model.nodes[i].block);
        p.avObject(r, nullptr, nullptr);
        for (int list = 0; list < 2; ++list) {  // hijos y efectos
            const uint32_t n = r.u32();
            r.skip(size_t(n) * 4);
        }
        const int32_t index = r.i32();
        if (!r.bad) out.push_back({int(i), index});
    }
    return out;
}

std::vector<NifStageSpot> nifStageSpots(const uint8_t* data, size_t size) {
    std::vector<NifStageSpot> out;
    NifModel empty;
    NifFx none;
    Parser p{data, {}, empty, none, {}, {}, {}, {}, {}, true, {}};
    if (!readNifBlocks(data, size, p.h)) return out;
    struct Step { int32_t block; NifXform parent; int first, last, depth; };
    std::vector<Step> todo{{0, {}, -1, -1, 0}};
    for (size_t done = 0; !todo.empty() && done < 4096; ++done) {
        Step s = todo.back();
        todo.pop_back();
        const std::string& t = p.type(s.block);
        const bool stage = t == "BSDamageStage", blast = t == "BSBlastNode";
        if (!stage && !blast && t != "BSValueNode" && t != "NiNode" && t != "BSFadeNode") continue;
        Rd r = p.rd(s.block);
        NifXform local;
        p.avObject(r, &local, nullptr);
        const NifXform at = s.depth ? s.parent * local : NifXform{};  // la raíz no cuenta, como en loadNif
        std::vector<int32_t> kids(std::min<uint32_t>(r.u32(), 4096));
        for (int32_t& k : kids) k = r.i32();
        r.skip(size_t(r.u32()) * 4);
        if (r.bad) continue;
        if (stage || blast) {
            const uint16_t range = r.u16();  // primera y última
            if (r.bad) continue;
            s.first = range & 0xFF, s.last = range >> 8;
            if (blast) out.push_back({s.first, s.last, true, -1, at});
        } else if (t == "BSValueNode" && s.first >= 0) {
            const int32_t index = r.i32();
            if (!r.bad) out.push_back({s.first, s.last, false, index, at});
        }
        if (s.depth < 32) for (size_t i = kids.size(); i-- > 0;) todo.push_back({kids[i], at, s.first, s.last, s.depth + 1});
    }
    return out;
}

void addFxAt(NifModel& model, NifFx& fx, int node, const NifModel& src, const NifFx& srcFx) {
    const int base = int(model.nodes.size());
    auto at = [&](int n) { return n < 0 ? node : base + n; };
    for (const NifNode& n : src.nodes) {
        NifNode q = n;
        q.parent = at(n.parent);
        q.world = model.nodes[size_t(q.parent)].world * q.local;
        q.block = -1;
        model.nodes.push_back(std::move(q));
    }
    for (FxNode n : srcFx.nodes) n.node = at(n.node), fx.nodes.push_back(std::move(n));
    for (FxSystem s : srcFx.systems) {
        s.node = at(s.node);
        for (FxEmitter& e : s.emitters) if (e.node >= 0) e.node = at(e.node);
        for (FxForce& f : s.forces) if (f.node >= 0) f.node = at(f.node);
        for (FxPlane& p : s.planes) if (p.node >= 0) p.node = at(p.node);
        fx.systems.push_back(std::move(s));
    }
}

int addCreatureFx(NifModel& model, NifFx& fx, const NifModel& part, NifFx partFx, const std::vector<FxBone>& boneOf,
                  const std::vector<int>& shapeAt) {
    auto once = [](const FxClock& c) { return (c.flags & 6) == 4; };
    auto drop = [&](FxCurve& c) { if (c.present && once(c.clock)) c = FxCurve(); };
    const int base = int(model.nodes.size());
    std::vector<FxNode> nodes;
    std::vector<FxShape> shapes;
    for (FxNode& n : partFx.nodes) {
        drop(n.visible);
        if (n.moves && once(n.clock)) n.moves = false;
        if (!n.moves && n.billboard < 0 && !n.visible.present) continue;
        n.node += base;
        nodes.push_back(std::move(n));
    }
    for (FxShape& s : partFx.shapes) {
        const int at = shapeAt[size_t(s.shape)];
        for (FxCurve& c : s.uv) drop(c);
        for (FxCurve* c : {&s.alpha, &s.emissive, &s.emissiveMult, &s.visible}) drop(*c);
        if (at < 0 || !(s.hasUv || s.alpha.present || s.emissive.present || s.emissiveMult.present || s.visible.present)) continue;
        s.shape = at;
        shapes.push_back(std::move(s));
    }
    if (nodes.empty() && shapes.empty()) return -1;
    for (NifNode n : part.nodes) {
        if (n.parent >= 0) n.parent += base;
        n.block = -1;
        model.nodes.push_back(std::move(n));
    }
    fx.bones.insert(fx.bones.end(), boneOf.begin(), boneOf.end());
    std::move(nodes.begin(), nodes.end(), std::back_inserter(fx.nodes));
    std::move(shapes.begin(), shapes.end(), std::back_inserter(fx.shapes));
    return base;
}

}  // namespace f3
