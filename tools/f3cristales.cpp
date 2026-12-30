// f3info cristales <Data>: los cristales de varios trozos (gradillas de tubos, globos, lunas) se pintan de lejos a cerca.
//   Tira rayos a cada forma desde ocho sitios y cuenta los puntos en que algo de detrás se pinta después que lo de delante, en el orden
//   del fichero y en el de android/glass_gl.h. También que partirla no pierda ni cambie ningún triángulo, y que la niebla del tanque
//   de Proyecto Pureza se transparente y sus ventanas no cuenten como sombras pintadas.
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "data/bsa.h"
#include "data/esm.h"
#include "data/game_files.h"
#include "data/nif.h"
#include "world/cell.h"

using namespace f3;
bool openGameData(const EsmFile& esm, const std::string& dir, GameData& gd, std::string* err);

namespace {
constexpr float kStill[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};

struct Ray { float o[3], d[3]; };
// Distancia al triángulo (< 0: no lo toca) y si se ve por delante
float hit(const NifShape& s, size_t t, const Ray& r, bool& front) {
    const float* p[3];
    for (size_t k = 0; k < 3; ++k) p[k] = &s.positions[s.indices[t + k] * 3u];
    float a[3], b[3], n[3], c[3];
    for (int k = 0; k < 3; ++k) a[k] = p[1][k] - p[0][k], b[k] = p[2][k] - p[0][k], c[k] = r.o[k] - p[0][k];
    const float q[3] = {r.d[1] * b[2] - r.d[2] * b[1], r.d[2] * b[0] - r.d[0] * b[2], r.d[0] * b[1] - r.d[1] * b[0]};
    const float det = a[0] * q[0] + a[1] * q[1] + a[2] * q[2];
    if (std::fabs(det) < 1e-9f) return -1;
    const float u = (c[0] * q[0] + c[1] * q[1] + c[2] * q[2]) / det;
    n[0] = c[1] * a[2] - c[2] * a[1], n[1] = c[2] * a[0] - c[0] * a[2], n[2] = c[0] * a[1] - c[1] * a[0];
    const float v = (r.d[0] * n[0] + r.d[1] * n[1] + r.d[2] * n[2]) / det;
    if (u < 0 || v < 0 || u + v > 1) return -1;
    front = det > 0;
    return (b[0] * n[0] + b[1] * n[1] + b[2] * n[2]) / det;
}

// Puntos mal: algún trozo de detrás pintado después que otro de delante. Dentro de un trozo no se mira: es convexo o casi
void count(const NifShape& s, size_t& seen, size_t& before, size_t& after) {
    float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
    for (size_t i = 0; i < s.positions.size(); ++i) lo[i % 3] = std::min(lo[i % 3], s.positions[i]), hi[i % 3] = std::max(hi[i % 3], s.positions[i]);
    const float size = std::hypot(hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2]);
    for (int view = 0; view < 8; ++view) {
        const float turn = (float(view) + 0.37f) * 0.7853982f, away = 1.2f * size;
        const float eye[3] = {(lo[0] + hi[0]) / 2 + std::sin(turn) * away, (lo[1] + hi[1]) / 2 + std::cos(turn) * away, (lo[2] + hi[2]) / 2 + 0.35f * away};
        std::vector<size_t> rank(s.parts.size()), order(s.parts.size());
        for (size_t i = 0; i < order.size(); ++i) order[i] = i;
        std::sort(order.begin(), order.end(), [&](size_t a, size_t b) { return glassFar2(s.parts[a], kStill, eye) > glassFar2(s.parts[b], kStill, eye); });
        for (size_t i = 0; i < order.size(); ++i) rank[order[i]] = i;
        for (int j = 0; j < 20; ++j)
            for (int i = 0; i < 20; ++i) {
                Ray r;
                const float at[3] = {lo[0] + (hi[0] - lo[0]) * (float(i) + 0.5f) / 20, lo[1] + (hi[1] - lo[1]) * (float((i * 7 + j * 3) % 20) + 0.5f) / 20, lo[2] + (hi[2] - lo[2]) * (float(j) + 0.5f) / 20};
                for (int k = 0; k < 3; ++k) r.o[k] = eye[k], r.d[k] = at[k] - eye[k];
                struct Touch { float t; size_t part; };
                std::vector<Touch> touches;
                for (size_t p = 0; p < s.parts.size(); ++p) {
                    float close = 1e30f;
                    for (size_t t = s.parts[p].first; t < s.parts[p].first + s.parts[p].count; t += 3) {
                        bool front = false;
                        const float d = hit(s, t, r, front);
                        if (d > 0 && (front || s.glass())) close = std::min(close, d);
                    }
                    if (close < 1e30f) touches.push_back({close, p});
                }
                if (touches.size() < 2) continue;
                ++seen;
                bool bad = false, was = false;
                for (const Touch& a : touches)
                    for (const Touch& b : touches)
                        if (a.t < b.t - 1e-4f) bad |= rank[a.part] < rank[b.part], was |= a.part < b.part;
                before += was, after += bad;
            }
    }
}
}  // namespace

int cristalesCommand(int argc, char** argv) {
    if (argc < 3) return 2;
    EsmFile esm;
    GameData gd;
    std::string err;
    if (!esm.load(std::string(argv[2]) + "/Fallout3.esm", &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
    for (const char* dlc : {"Anchorage.esm", "ThePitt.esm", "BrokenSteel.esm", "PointLookout.esm", "Zeta.esm"}) esm.addPlugin(std::string(argv[2]) + "/" + dlc, &err);
    if (!openGameData(esm, argv[2], gd, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
    const std::vector<std::string> nifs = gd.list("meshes\\", ".nif");
    std::atomic<size_t> next{0}, shapes{0}, pieces{0}, seen{0}, before{0}, after{0}, broken{0};
    std::mutex mu;
    std::vector<std::array<std::string, 2>> worst;
    auto work = [&] {
        std::vector<uint8_t> buf;
        for (size_t i; (i = next++) < nifs.size();) {
            NifModel m;
            if (!gd.read(nifs[i], buf) || !loadNif(buf.data(), buf.size(), m, nullptr, true)) continue;
            for (const NifShape& s : m.shapes) {
                if (s.parts.empty()) continue;
                ++shapes, pieces += s.parts.size();
                size_t at = 0;
                bool ok = s.parts.size() >= 2 && s.parts.size() <= size_t(kMostGlassParts);
                for (const NifShape::Part& p : s.parts) ok = ok && p.first == at && p.count && p.count % 3 == 0, at += p.count;
                if (!ok || at != s.indices.size()) ++broken;
                size_t n = 0, b = 0, a = 0;
                count(s, n, b, a);
                seen += n, before += b, after += a;
                if (n && a * 10 > n) {
                    std::lock_guard<std::mutex> lk(mu);
                    worst.push_back({nifs[i] + " " + s.name, std::to_string(a) + " de " + std::to_string(n) + " (antes " + std::to_string(b) + ")"});
                }
            }
        }
    };
    std::vector<std::thread> pool;
    for (unsigned i = 0, n = std::max(1u, std::min(6u, std::thread::hardware_concurrency() / 2)); i < n; ++i) pool.emplace_back(work);
    for (auto& t : pool) t.join();
    int bad = 0;
    auto check = [&](bool ok, const char* what) { std::printf("%s %s\n", ok ? "OK  " : "MAL ", what); bad += !ok; };
    std::printf("%zu cristales de varios trozos (%zu trozos); de %zu puntos con uno detrás de otro, mal pintados: %zu en el orden del fichero, %zu ahora\n",
                shapes.load(), pieces.load(), seen.load(), before.load(), after.load());
    std::sort(worst.begin(), worst.end());
    for (size_t i = 0; i < worst.size() && i < 25; ++i) std::printf("  %s: %s\n", worst[i][0].c_str(), worst[i][1].c_str());
    check(!broken, "partir un cristal no pierde triángulos");
    check(shapes > 0 && after * 4 < before, "los trozos van de lejos a cerca");
    std::vector<uint8_t> buf;
    auto load = [&](const char* path, NifModel& m) { return gd.read(path, buf) && loadNif(buf.data(), buf.size(), m, nullptr, true); };
    NifModel fog, lab, rack;
    size_t thin = 0, panes = 0;
    if (load("meshes\\effects\\ppurityfx\\ppurityfxtankfog01.nif", fog))
        for (const NifShape& s : fog.shapes) thin += s.name.rfind("Fog", 0) == 0 && s.alphaBlend && s.tinted;
    check(thin == 2, "la niebla del tanque de Proyecto Pureza se transparenta y lleva su color");
    if (load("meshes\\architecture\\urban\\jeffersonmemorial\\pplab02.nif", lab))
        for (const NifShape& s : lab.shapes) panes += s.pane && !s.paintedShadow();
    check(panes == 9, "sus ventanas son lunas y no sombras pintadas");
    size_t tubes = 0;
    if (load("meshes\\clutter\\lab\\chemtuberack01.nif", rack))
        for (const NifShape& s : rack.shapes) tubes = std::max(tubes, s.parts.size());
    std::printf("     la gradilla tiene %zu tubos sueltos\n", tubes);
    check(tubes >= 2, "los tubos de la gradilla se ordenan uno a uno");
    NifModel lab2;
    size_t flasks = 0;
    if (load("meshes\\clutter\\lab\\chemistryexperiment01.nif", lab2))
        for (const NifShape& s : lab2.shapes) flasks += s.alone;
    std::printf("     el aparato de química tiene %zu vidrios que van por su sitio\n", flasks);
    check(flasks >= 7, "los matraces del aparato de química se ordenan uno a uno");
    return bad ? 1 : 0;
}
