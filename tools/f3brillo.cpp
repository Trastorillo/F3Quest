// f3info brillo <Data> <trozo de la ruta>...: con qué brilla y qué refleja cada forma de los modelos que lo llevan en su nombre
// f3info brillo <Data> <trozo> <salida.png> [viejo|grados]: una foto del primero, bajo una lámpara. grados: desde dónde. viejo: sin reflejos, y con los
// relieves sin alfa brillando enteros
// f3info halos <Data>: todos los modelos con resplandor, cuánto suman sus halos juntos (antes y después de repartir la luz) y en cuántas
// celdas salen; y las celdas donde se amontonan los de cosas distintas
// f3info reflejos <Data>: por cada par de cubo y máscara, cuánto suma el reflejo a plena luz (antes y después de kMirrorSoft)
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <future>
#include <functional>
#include <map>
#include <mutex>
#include <set>

#include "data/dds.h"
#include "data/esm.h"
#include "data/game_files.h"
#include "preview.h"
#include "world/actor.h"
#include "world/cell.h"
#include "world/fx.h"
#include "world/halo.h"
#include "world/relief.h"
#include "data/nif.h"

using namespace f3;
bool openGameData(const EsmFile& esm, const std::string& dir, GameData& gd, std::string* err);

static int photo(const GameData& gd, const std::string& part, const std::string& out, bool old, float turn) {
    std::vector<uint8_t> b;
    for (const std::string& path : gd.list("meshes\\", ".nif")) {
        NifModel m;
        if (path.find(part) == std::string::npos || !gd.read(path, b) || !loadNif(b.data(), b.size(), m) || m.shapes.empty()) continue;
        CellScene sc;
        std::vector<int> st;
        float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f};
        for (const NifShape& s : m.shapes) {
            addMapTextures(sc.textures, s);
            auto it = std::find(sc.textures.begin(), sc.textures.end(), s.diffuse);
            st.push_back(s.diffuse.empty() ? -1 : int(it - sc.textures.begin()));
            if (!s.diffuse.empty() && it == sc.textures.end()) sc.textures.push_back(s.diffuse);
            for (size_t i = 0; i < s.positions.size(); ++i) lo[i % 3] = std::min(lo[i % 3], s.positions[i]), hi[i % 3] = std::max(hi[i % 3], s.positions[i]);
        }
        float size = 0;
        for (int k = 0; k < 3; ++k) size = std::max(size, hi[k] - lo[k]);
        std::vector<Image> images(sc.textures.size());
        for (size_t i = 0; i < images.size(); ++i)
            if (gd.read(sc.textures[i], b) && decodeSceneTexture(sc.textures[i], b, images[i], 1024) && old && images[i].noAlpha)
                for (size_t a = 3; a < images[i].rgba.size(); a += 4) images[i].rgba[a] = 255;
        Placement p;
        const float id[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        std::memcpy(p.m, id, sizeof id);
        for (int k = 0; k < 3; ++k) p.center[k] = (lo[k] + hi[k]) / 2, sc.ambientG[k] = 0.3f;
        p.model = 0, p.radius = size;
        PointLight L{};
        L.pos[0] = p.center[0] - size * 0.7f, L.pos[1] = p.center[1] - size, L.pos[2] = hi[2] + size * 0.6f, L.radius = size * 4;
        for (int k = 0; k < 3; ++k) L.colorG[k] = 0.8f, L.color[k] = 0.6f;
        sc.lights.push_back(L);
        p.lightCount = 1, p.lights[0] = 0;
        sc.models.push_back(std::move(m)), sc.shapeTexture.push_back(std::move(st)), sc.fxTexture.emplace_back(), sc.modelRig.push_back(-1), sc.placements.push_back(p);
        PreviewMirrors mirrors;
        mirrors.load(gd, sc.models);
        setPreviewMirrors(old ? nullptr : &mirrors);
        PreviewCamera cam{};
        cam.heading = -0.5f + turn, cam.pitch = -0.2f, cam.fovDeg = 60, cam.exposure = cam.emissiveMult = 1;
        const float away = size * 1.25f;
        cam.pos[0] = p.center[0] + std::sin(0.5f - turn) * away, cam.pos[1] = p.center[1] - std::cos(0.5f - turn) * away, cam.pos[2] = p.center[2] + away * 0.2f;
        const bool ok = renderPreview(sc, images, cam, 900, 700, out);
        setPreviewMirrors(nullptr);
        std::printf("%s\n", path.c_str());
        return ok ? 0 : 1;
    }
    return 1;
}

int brilloCommand(int argc, char** argv) {
    if (argc < 4) return 2;
    std::string err;
    EsmFile esm;
    GameData gd;
    if (!loadGame(esm, argv[2], &err) || !openGameData(esm, argv[2], gd, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
    nifRelief = true;
    if (const std::string out = argc > 4 ? argv[4] : ""; out.size() > 4 && out.compare(out.size() - 4, 4, ".png") == 0) return photo(gd, argv[3], out, argc > 5 && !std::atof(argv[5]), argc > 5 ? float(std::atof(argv[5])) / 57.2958f : 0);
    std::vector<uint8_t> b;
    std::map<std::string, std::string> alphas;
    auto alpha = [&](const std::string& path) -> const std::string& {
        std::string& a = alphas[path];
        Image im;
        if (!a.empty()) return a;
        if (path.empty() || !gd.read(path, b) || !decodeDds(b.data(), b.size(), im, 128)) return a = "no está";
        double sum[4] = {};
        const size_t n = size_t(im.width) * size_t(im.height);
        for (size_t i = 0; i < n; ++i) for (int k = 0; k < 4; ++k) sum[k] += im.rgba[i * 4 + size_t(k)];
        char s[96];
        std::snprintf(s, sizeof s, "rgb %.2f %.2f %.2f alfa %.2f", sum[0] / 255 / double(n), sum[1] / 255 / double(n), sum[2] / 255 / double(n), sum[3] / 255 / double(n));
        return a = s;
    };
    for (const std::string& path : gd.list("meshes\\", ".nif")) {
        bool ours = false;
        for (int i = 3; i < argc; ++i) ours = ours || path.find(argv[i]) != std::string::npos;
        NifModel m;
        if (!ours || !gd.read(path, b) || !loadNif(b.data(), b.size(), m)) continue;
        std::printf("%s\n", path.c_str());
        for (const NifShape& s : m.shapes) {
            if (s.steel > 0) {  // cuánto acero le toca a cada parte: por vértices, de mate a entero
                size_t n[5] = {};
                for (size_t i = 3; i < s.tangents.size(); i += 4) ++n[std::min(std::abs(int(s.tangents[i])) / 26, 4)];
                std::set<std::string> plates;
                for (size_t i = 3; i < s.tangents.size(); i += 4) plates.insert(std::to_string(std::abs(int(s.tangents[i]))));
                const double all = double(std::max<size_t>(s.tangents.size() / 4, 1)) / 100;
                std::printf("      acero %.2f, de mate a entero: %.0f %.0f %.0f %.0f %.0f %%, %zu grados\n", s.steel, n[0] / all, n[1] / all, n[2] / all, n[3] / all, n[4] / all, plates.size());
            }
            if (!s.unlit) std::printf("   %-22.22s flags %08x tipo %d exp %.0f | %s (%s) | refleja %.2f %s (%s) [%s: %s]\n", s.name.c_str(), unsigned(s.shaderFlags), s.shaderType,
                        s.gloss, s.relief.c_str(), alpha(s.relief).c_str(), s.mirrorScale, s.mirror.c_str(), alpha(s.mirror).c_str(), s.mirrorMask.c_str(), alpha(s.mirrorMask).c_str());
        }
    }
    return 0;
}

// Lo que suman los halos en el peor punto, con lo que de verdad se pinta (Halos), mirando desde away hacia at: 1 es el tope de la
// pantalla, y uno solo y fuerte da 0,62 (0,8 si su luz pasa de 1). Sin paredes que tapen
static float pile(const CellScene& sc, const float at[3], float away) {
    float top = 0;
    const SceneFx fx;
    for (int w = 0; w < 10; ++w) {  // ocho rumbos algo desde arriba, y los dos ejes: las ristras, de punta
        const float a = float(w) * 0.785398f, up = w < 8 ? 0.35f : 0.0f;
        const float d[3] = {w == 9 ? 0.0f : std::cos(a) * std::cos(up), w == 9 ? 1.0f : w == 8 ? 0.0f : std::sin(a) * std::cos(up), std::sin(up)};
        FxView v;
        for (int k = 0; k < 3; ++k) v.eye[k] = at[k] + d[k] * away, v.fwd[k] = -d[k];
        v.dt = 1.0f / 20;
        Halos h;
        FxFrame f;
        for (int i = 0; i < 90; ++i) h.begin(v), h.add(sc, fx, 1), h.build(f, 1, [](const float*, const float*, float) { return -1.0f; });
        struct Quad { float at[3], size, light, dist; };
        std::vector<Quad> q;
        for (size_t i = 0; i + 3 < f.vertices.size(); i += 4) {
            Quad o{{0, 0, 0}, 0, float(f.vertices[i].color[3]) / 255, 0};
            float side = 0;
            for (int k = 0; k < 3; ++k) {
                for (size_t c = 0; c < 4; ++c) o.at[k] += f.vertices[i + c].pos[k] / 4;
                const float x = f.vertices[i + 1].pos[k] - f.vertices[i].pos[k];
                side += x * x, o.at[k] += f.origin[k] - v.eye[k];
            }
            o.size = std::sqrt(side) / 2, o.dist = std::sqrt(o.at[0] * o.at[0] + o.at[1] * o.at[1] + o.at[2] * o.at[2]);
            q.push_back(o);
        }
        for (const Quad& i : q) {
            float sum = 0;
            for (const Quad& j : q) {
                float along = 0, far = 0;
                for (int k = 0; k < 3; ++k) along += j.at[k] * i.at[k] / i.dist;
                for (int k = 0; k < 3; ++k) far += (j.at[k] - i.at[k] / i.dist * along) * (j.at[k] - i.at[k] / i.dist * along);
                if (along > 0) sum += j.light * std::pow(std::max(1 - std::sqrt(far) / j.size, 0.0f), 1.6f);
            }
            top = std::max(top, sum);
        }
    }
    return top;
}

int halosCommand(int argc, char** argv) {
    if (argc < 3) return 2;
    std::string err;
    EsmFile esm;
    GameData gd;
    if (!loadGame(esm, argv[2], &err) || !openGameData(esm, argv[2], gd, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
    nifRelief = true;
    struct One { CellScene sc; std::string kind; float mid[3], away = 0, sum[2] = {}; std::set<uint32_t> cells; size_t refs = 0; };
    const std::vector<std::string> paths = gd.list("meshes\\", ".nif");
    std::map<std::string, One> all;
    auto split = [](const std::function<void(size_t)>& work) {
        std::vector<std::future<void>> jobs;
        for (size_t t = 0; t < 6; ++t) jobs.push_back(std::async(std::launch::async, work, t));
        for (auto& j : jobs) j.get();
    };
    std::mutex mu;
    split([&](size_t t) {
        std::vector<uint8_t> b;
        for (size_t i = t; i < paths.size(); i += 6) {
            One o;
            NifModel m;
            if (!gd.read(paths[i], b) || !loadNif(b.data(), b.size(), m)) continue;
            o.sc.models.push_back(std::move(m)), o.sc.modelKeys.push_back(paths[i]);
            Placement p{};
            p.model = 0;
            for (int k = 0; k < 4; ++k) p.m[k * 5] = 1;
            o.sc.placements.push_back(p);
            sceneHalos(gd, o.sc);
            if (o.sc.halos.empty()) continue;
            bool own = false;
            for (const NifShape& s : o.sc.models[0].shapes) own = own || (s.unlit && s.alphaBlend && s.blendDst == 0);
            std::set<std::string> kinds;
            float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f};
            for (const Halo& h : o.sc.halos) {
                const NifShape& s = o.sc.models[0].shapes[size_t(h.shape)];
                kinds.insert(!h.lit ? "pantalla" : s.glow.empty() ? "bombilla" : "mapa");
                for (int k = 0; k < 3; ++k) lo[k] = std::min(lo[k], h.at[k]), hi[k] = std::max(hi[k], h.at[k]);
            }
            for (const std::string& k : kinds) o.kind += (o.kind.empty() ? "" : "+") + k;
            if (own) o.kind += ", resplandor del juego";
            for (int k = 0; k < 3; ++k) o.mid[k] = (lo[k] + hi[k]) / 2, o.away = std::max(o.away, hi[k] - lo[k]), o.sc.placements[0].center[k] = o.mid[k];
            o.away = std::min(o.away + 300, 2500.0f);
            o.sc.models[0] = {};
            std::lock_guard<std::mutex> lock(mu);
            all[paths[i]] = std::move(o);
        }
    });
    std::vector<One*> list;
    for (auto& [k, o] : all) list.push_back(&o);
    for (int pass = 0; pass < 2; ++pass) haloShare = pass == 1, split([&](size_t t) { for (size_t i = t; i < list.size(); i += 6) list[i]->sum[pass] = pile(list[i]->sc, list[i]->mid, list[i]->away); });
    // Dónde sale cada uno, y qué suman juntas las cosas de una celda
    std::map<uint32_t, One*> bases;
    std::map<uint32_t, CellScene> cells;
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    for (const Record& r : esm.records()) {
        if (r.type == fourcc("REFR") || r.type == fourcc("ACHR") || r.type == fourcc("ACRE") || r.type == fourcc("CELL") || r.type == fourcc("INFO") || r.type == fourcc("LAND") || r.type == fourcc("NAVM")) continue;
        if (!esm.subRecords(r, subs, scratch)) continue;
        for (const SubRecord& s : subs)
            if (s.type == fourcc("MODL") && s.size > 1) {
                const std::string path = BsaArchive::normalize("meshes\\" + std::string(reinterpret_cast<const char*>(s.data), s.size - 1));
                if (auto it = all.find(path); it != all.end()) bases[r.formId] = &it->second;
                break;
            }
    }
    for (const Record& r : esm.records()) {
        if (r.type != fourcc("REFR") || !esm.subRecords(r, subs, scratch)) continue;
        One* o = nullptr;
        float at[6] = {}, scale = 1;
        for (const SubRecord& s : subs) {
            if (s.type == fourcc("NAME") && s.size >= 4) { uint32_t b; std::memcpy(&b, s.data, 4); if (auto it = bases.find(b); it != bases.end()) o = it->second; }
            if (s.type == fourcc("DATA") && s.size >= 24) std::memcpy(at, s.data, 24);
            if (s.type == fourcc("XSCL") && s.size >= 4) std::memcpy(&scale, s.data, 4);
        }
        const Record* cell = o ? esm.cellOf(r) : nullptr;
        if (!cell) continue;
        ++o->refs, o->cells.insert(cell->formId);
        if (!initiallyEnabled(esm, r)) continue;
        CellScene& c = cells[cell->formId];
        Placement p{};
        refMatrix(at, at + 3, scale, p.m);
        for (int k = 0; k < 3; ++k) p.center[k] = at[k];
        p.radius = 500;
        for (Halo h : o->sc.halos) h.placement = int(c.placements.size()), c.halos.push_back(h);
        c.placements.push_back(p);
    }
    std::vector<std::pair<float, std::string>> order;
    size_t bad = 0, still = 0, badRefs = 0;
    for (const auto& [k, o] : all) order.push_back({-o.sum[0], k}), bad += o.sum[0] > 1.3f, badRefs += o.sum[0] > 1.3f ? o.refs : 0, still += o.sum[1] > 1.3f;
    std::sort(order.begin(), order.end());
    std::printf("%zu modelos con halos; suman más de 1,3: %zu antes (%zu puestos), %zu ahora\n", all.size(), bad, badRefs, still);
    for (const auto& [s, k] : order) {
        const One& o = all[k];
        float r = 0, f = 0;
        for (const Halo& h : o.sc.halos) r = std::max(r, h.radius), f = std::max(f, h.strength);
        std::printf("suma %5.2f -> %.2f | %2zu halos, radio %3.0f, fuerza %.2f | %5zu puestos en %4zu celdas | %s | %s\n", o.sum[0], o.sum[1], o.sc.halos.size(), r, f, o.refs, o.cells.size(), k.c_str(), o.kind.c_str());
    }
    struct Crowd { uint32_t id; const CellScene* sc; float at[3], sum[2] = {}; };
    std::vector<Crowd> crowds;
    for (const auto& [id, c] : cells) {  // el sitio donde más se juntan los de cosas distintas
        if (c.placements.size() > 400) continue;  // la celda de lo que siempre está, de un mundo entero
        Crowd w{id, &c, {0, 0, 0}};
        float most = 1;
        std::vector<std::array<float, 3>> at;
        for (const Halo& h : c.halos) { const float* m = c.placements[size_t(h.placement)].m; at.push_back({}); for (int k = 0; k < 3; ++k) at.back()[size_t(k)] = m[k] * h.at[0] + m[4 + k] * h.at[1] + m[8 + k] * h.at[2] + m[12 + k]; }
        for (size_t i = 0; i < at.size(); ++i) {
            float near = 0, other = 0;
            for (size_t j = 0; j < at.size(); ++j) {
                const float d = std::hypot(at[i][0] - at[j][0], at[i][1] - at[j][1], at[i][2] - at[j][2]), l = c.halos[j].strength * std::max(1 - d / (c.halos[j].radius * 3), 0.0f);
                near += l, other += c.halos[j].placement != c.halos[i].placement ? l : 0;
            }
            if (other > 0.5f && near > most) most = near, std::copy(at[i].begin(), at[i].end(), w.at);
        }
        if (most > 1) crowds.push_back(w);
    }
    for (int pass = 0; pass < 2; ++pass) haloShare = pass == 1, split([&](size_t t) { for (size_t i = t; i < crowds.size(); i += 6) crowds[i].sum[pass] = pile(*crowds[i].sc, crowds[i].at, 250); });
    std::sort(crowds.begin(), crowds.end(), [](const Crowd& a, const Crowd& b) { return a.sum[0] > b.sum[0]; });
    size_t many = 0, left = 0;
    for (const Crowd& c : crowds) many += c.sum[0] > 1.3f, left += c.sum[1] > 1.3f;
    std::printf("celdas donde se juntan los de cosas distintas: %zu de %zu; pasan de 1,3 %zu antes y %zu ahora\n", crowds.size(), cells.size(), many, left);
    for (const Crowd& c : crowds) {
        const Record* r = esm.byFormId(c.id);
        std::printf("celda %08X %s: %.2f -> %.2f en (%.0f, %.0f, %.0f)\n", c.id, r ? esm.editorId(*r).c_str() : "?", c.sum[0], c.sum[1], c.at[0], c.at[1], c.at[2]);
    }
    return 0;
}

int reflejosCommand(int argc, char** argv) {
    if (argc < 3) return 2;
    std::string err;
    EsmFile esm;
    GameData gd;
    if (!loadGame(esm, argv[2], &err) || !openGameData(esm, argv[2], gd, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
    nifRelief = true;
    std::map<std::string, size_t> placed;  // por modelo
    {
        std::map<uint32_t, std::string> bases;
        std::vector<SubRecord> subs;
        std::vector<uint8_t> scratch;
        for (const Record& r : esm.records()) {
            if (r.type == fourcc("REFR") || r.type == fourcc("CELL") || r.type == fourcc("INFO") || r.type == fourcc("LAND") || r.type == fourcc("NAVM") || !esm.subRecords(r, subs, scratch)) continue;
            for (const SubRecord& s : subs)
                if (s.type == fourcc("MODL") && s.size > 1) { bases[r.formId] = BsaArchive::normalize("meshes\\" + std::string(reinterpret_cast<const char*>(s.data), s.size - 1)); break; }
        }
        for (const Record& r : esm.records())
            if (r.type == fourcc("REFR") && esm.subRecords(r, subs, scratch))
                for (const SubRecord& s : subs)
                    if (s.type == fourcc("NAME") && s.size >= 4) { uint32_t b; std::memcpy(&b, s.data, 4); if (auto it = bases.find(b); it != bases.end()) ++placed[it->second]; }
    }
    struct One { std::set<std::string> models; };
    using Key = std::array<std::string, 3>;  // cubo, máscara o relieve, escala
    std::map<Key, One> all;
    const std::vector<std::string> paths = gd.list("meshes\\", ".nif");
    std::vector<std::future<std::map<Key, One>>> jobs;
    for (size_t t = 0; t < 6; ++t)
        jobs.push_back(std::async(std::launch::async, [&, t] {
            std::map<Key, One> mine;
            std::vector<uint8_t> b;
            for (size_t i = t; i < paths.size(); i += 6) {
                NifModel m;
                if (!gd.read(paths[i], b) || !loadNif(b.data(), b.size(), m)) continue;
                for (const NifShape& s : m.shapes)
                    if (!s.mirror.empty()) mine[{s.mirror, s.mirrorMask.empty() || !gd.exists(s.mirrorMask) ? "alfa de " + s.relief : s.mirrorMask, std::to_string(s.mirrorScale)}].models.insert(paths[i]);
            }
            return mine;
        }));
    for (auto& j : jobs)
        for (auto& [k, o] : j.get()) all[k].models.insert(o.models.begin(), o.models.end());
    struct Line { float before, after, mean; std::string text; size_t models, refs; };
    std::vector<Line> lines;
    std::vector<uint8_t> b;
    for (const auto& [k, o] : all) {
        Cube c;
        const bool alpha = k[1].rfind("alfa de ", 0) == 0;
        const std::string mask = alpha ? k[1].substr(8) : k[1];
        Image im;
        if (!gd.read(k[0], b) || !decodeCube(b.data(), b.size(), c.face) || !gd.read(mask, b) || !(alpha ? decodeSceneTexture(mask, b, im, 256) : decodeDds(b.data(), b.size(), im, 256))) continue;
        std::vector<float> m, light;
        for (size_t i = 0; i < im.rgba.size(); i += 4) m.push_back(im.rgba[i + (alpha ? 3 : 0)] / 255.0f);
        for (const Image& f : c.face) for (size_t i = 0; i < f.rgba.size(); i += 4) light.push_back(float(std::max({f.rgba[i], f.rgba[i + 1], f.rgba[i + 2]})) / 255.0f);
        float mean = 0;
        for (float v : m) mean += v / float(m.size());
        auto top = [](std::vector<float>& v, float at) { std::nth_element(v.begin(), v.begin() + ptrdiff_t(float(v.size() - 1) * at), v.end()); return v[size_t(float(v.size() - 1) * at)]; };
        const float peak = top(m, 0.95f) * top(light, 0.9f) * kMirror, scale = std::stof(k[2]);  // donde más refleja, con lo claro del cubo de cara
        Line l{std::min(peak * scale, 1.0f), std::min(peak * scale / (1 + peak * kMirrorSoft), 1.0f), mean, "", o.models.size(), 0};
        std::string most;
        size_t n = 0;
        for (const std::string& p : o.models) { const size_t q = placed.count(p) ? placed[p] : 0; l.refs += q; if (most.empty() || q > n) n = q, most = p; }
        char s[600];
        std::snprintf(s, sizeof s, "x%.1f %s con %s, p. ej. %s", scale, k[0].c_str(), k[1].c_str(), most.c_str());
        l.text = s;
        lines.push_back(l);
    }
    std::sort(lines.begin(), lines.end(), [](const Line& a, const Line& b) { return a.before > b.before; });
    size_t high = 0, still = 0, models = 0, low = 0;
    for (const Line& l : lines) high += l.before > 0.6f, models += l.before > 0.6f ? l.models : 0, still += l.after > 0.6f, low += l.before < 0.05f;
    std::printf("%zu pares de cubo y máscara; pasan de 0,6: %zu antes (en %zu modelos), %zu ahora; por debajo de 0,05: %zu\n", lines.size(), high, models, still, low);
    for (const Line& l : lines) std::printf("%.2f -> %.2f, media %.2f | %3zu modelos, %5zu puestos | %s\n", l.before, l.after, l.mean, l.models, l.refs, l.text.c_str());
    return 0;
}
