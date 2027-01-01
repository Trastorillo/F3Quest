// f3info parpadeo <Data> <mundo> <x> <y> <z> [lado] [todo]: superficies que se intercambian al mover la cabeza décimas de milímetro.
//   Pinta lo que hay alrededor de ese punto (pies del jugador; lado x lado sitios) con las mismas cuentas que la gráfica: matrices en
//   float, profundidad de 24 bits y el empujón de las calcas (android/decal_gl.h). Dos veces: así y con las cuentas exactas. Lo que
//   parpadea en la segunda es que está a la misma altura.
// f3info parpadeo <Data> <mundo> prueba: que al cargar se separan las láminas pegadas y los carteles quedan fuera de la pared
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "data/bsa.h"
#include "data/charset.h"
#include "data/esm.h"
#include "data/game_files.h"
#include "data/nif.h"
#include "data/nif_layers.h"
#include "world/exterior.h"
#include "world/stick_clicks.h"

using namespace f3;
bool openGameData(const EsmFile& esm, const std::string& dir, GameData& gd, std::string* err);

namespace {
constexpr int kSide = 300, kLooks = 8, kNods = 6;
enum Sums { kGame, kExact, kWays };
const char* const kNames[] = {"del juego", "exactas"};

struct Piece { const ExteriorCell* cell; const Placement* p; const NifShape* s; int rank, first = 0; };  // rank: en qué turno se pinta; first: su primer triángulo
struct Seen {
    int id = -1;
    float w = 0;
    std::array<std::pair<int, float>, 6> near{};  // todo lo que cae en ese punto, para no contar los bordes que se mueven
    int count = 0;
    bool has(int i) const {
        for (int k = 0; k < std::min(count, 6); ++k)
            if (near[size_t(k)].first == i && std::fabs(near[size_t(k)].second - w) * 70 < 1) return true;
        return false;
    }
};
using Pair = std::pair<int, int>;

// La matriz del ojo como la hace main.cpp: metros, y el mundo con su desplazamiento. En float al final
void camera(const double eye[3], double yaw, double out[16]) {
    const double near = 0.1, far = 1500, f = 1.0;  // 90 grados
    const double c = std::cos(yaw), s = std::sin(yaw), k = 1 / 70.0;
    const double R[3][3] = {{c, -s, 0}, {0, 0, 1}, {s, c, 0}};  // derecha, arriba, adelante
    double v[4][4] = {};
    for (int j = 0; j < 3; ++j) {
        const double x = R[0][j] * k, y = R[1][j] * k, z = R[2][j] * k;
        v[0][j] = f * x, v[1][j] = f * y, v[2][j] = z * (far + near) / (far - near), v[3][j] = z;
    }
    for (int r = 0; r < 4; ++r) v[r][3] = -(v[r][0] * eye[0] + v[r][1] * eye[1] + v[r][2] * eye[2]);
    v[2][3] -= 2 * far * near / (far - near);
    for (int r = 0; r < 4; ++r)
        for (int j = 0; j < 4; ++j) out[j * 4 + r] = v[r][j];
}

struct Eye {
    std::vector<Seen> top;
    std::vector<uint32_t> depth;
    void look(const std::vector<Piece>& all, const double eye[3], double yaw, Sums way) {
        top.assign(kSide * kSide, {}), depth.assign(kSide * kSide, 0xFFFFFF);
        double exact[16];
        camera(eye, yaw, exact);
        float vp[16];
        for (int i = 0; i < 16; ++i) vp[i] = float(exact[i]);
        // La profundidad sale de w, como en Stereo (stereoEye): z = a·w + b
        const double za = (1500.1 / 1499.9), zb = -2 * 1500 * 0.1 / 1499.9;
        std::vector<std::array<double, 3>> c;  // x, y, w de recorte
        for (size_t id = 0; id < all.size(); ++id) {
            const NifShape& s = *all[id].s;
            const float* m = all[id].p->m;
            const size_t n = s.positions.size() / 3;
            c.resize(n);
            for (size_t i = 0; i < n; ++i) {
                const float* q = &s.positions[i * 3];
                if (way == kExact) {
                    double w[3];
                    for (int r = 0; r < 3; ++r) w[r] = double(m[r]) * q[0] + double(m[4 + r]) * q[1] + double(m[8 + r]) * q[2] + m[12 + r];
                    const int rows[3] = {0, 1, 3};
                    for (int r = 0; r < 3; ++r) c[i][size_t(r)] = exact[rows[r]] * w[0] + exact[4 + rows[r]] * w[1] + exact[8 + rows[r]] * w[2] + exact[12 + rows[r]];
                    continue;
                }
                float w[3];
                for (int r = 0; r < 3; ++r) w[r] = m[r] * q[0] + m[4 + r] * q[1] + m[8 + r] * q[2] + m[12 + r];
                const int rows[3] = {0, 1, 3};
                for (int r = 0; r < 3; ++r) {
                    float sum = vp[rows[r]] * w[0];
                    sum += vp[4 + rows[r]] * w[1];
                    sum += vp[8 + rows[r]] * w[2];
                    c[i][size_t(r)] = sum + vp[12 + rows[r]];
                }
            }
            for (size_t t = 0; t + 2 < s.indices.size(); t += 3) {
                const auto &A = c[s.indices[t]], &B = c[s.indices[t + 1]], &C = c[s.indices[t + 2]];
                if (A[2] < 0.1 || B[2] < 0.1 || C[2] < 0.1) continue;
                double x[3], y[3], z[3], iw[3];
                int k = 0;
                for (const auto* v : {&A, &B, &C}) {
                    iw[k] = 1 / (*v)[2];
                    x[k] = ((*v)[0] * iw[k] * 0.5 + 0.5) * kSide, y[k] = ((*v)[1] * iw[k] * 0.5 + 0.5) * kSide;
                    z[k] = float(0.5 + 0.5 * float(za + zb * iw[k]));
                    ++k;
                }
                const double area = (x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0]);
                if (area == 0 || (area < 0 && !s.doubleSided)) continue;
                const int x0 = std::max(0, int(std::min({x[0], x[1], x[2]}))), x1 = std::min(kSide - 1, int(std::max({x[0], x[1], x[2]})));
                const int y0 = std::max(0, int(std::min({y[0], y[1], y[2]}))), y1 = std::min(kSide - 1, int(std::max({y[0], y[1], y[2]})));
                if (x0 > x1 || y0 > y1) continue;
                const double dzx = ((z[1] - z[0]) * (y[2] - y[0]) - (z[2] - z[0]) * (y[1] - y[0])) / area, dzy = ((z[2] - z[0]) * (x[1] - x[0]) - (z[1] - z[0]) * (x[2] - x[0])) / area;
                // glPolygonOffset(-1, -4), con los píxeles de las gafas, que son más
                const double nudge = s.decal() ? -std::max(std::fabs(dzx), std::fabs(dzy)) * kSide / 1700.0 - 4.0 / 16777216 : 0;
                for (int py = y0; py <= y1; ++py)
                    for (int px = x0; px <= x1; ++px) {
                        const double X = px + 0.5, Y = py + 0.5;
                        const double b = ((X - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (Y - y[0])) / area, g = ((x[1] - x[0]) * (Y - y[0]) - (X - x[0]) * (y[1] - y[0])) / area;
                        if (b < 0 || g < 0 || b + g > 1) continue;
                        const double d = std::clamp(z[0] + dzx * (X - x[0]) + dzy * (Y - y[0]) + nudge, 0.0, 1.0);
                        const uint32_t q = uint32_t(d * 16777215 + 0.5);
                        const size_t at = size_t(py) * kSide + size_t(px);
                        const float fw = float(1 / (iw[0] + b * (iw[1] - iw[0]) + g * (iw[2] - iw[0])));
                        Seen& seen = top[at];
                        if (seen.id < 0 || fw < seen.w + 0.05f) seen.near[size_t(seen.count++ % 6)] = {all[id].first + int(t / 3), fw};
                        if (q >= depth[at]) continue;  // GL_LESS
                        if (!s.alphaBlend || s.alphaTest) depth[at] = q;
                        seen.id = all[id].first + int(t / 3), seen.w = fw;
                    }
            }
        }
    }
};
// f3info parpadeo <Data> <mundo> donde <celda x> <celda y> <radio> <texto>...: qué hay con ese modelo o esa textura, y mirando adónde
int where(const EsmFile& esm, GameData& gd, Worldspace& ws, int argc, char** argv) {
    const int cx = std::atoi(argv[5]), cy = std::atoi(argv[6]), r = std::atoi(argv[7]);
    LandTextures tex(esm, gd);
    for (int y = cy - r; y <= cy + r; ++y)
        for (int x = cx - r; x <= cx + r; ++x) {
            ExteriorCell c;
            if (!buildExteriorCell(esm, gd, ws, tex, x, y, true, c, nullptr)) continue;
            for (const Placement& p : c.scene.placements) {
                if (p.model < 0) continue;
                const std::string& key = c.scene.modelKeys[size_t(p.model)];
                for (const NifShape& s : c.scene.models[size_t(p.model)].shapes) {
                    bool yes = false;
                    for (int i = 8; i < argc; ++i) {
                        std::string a = key + "|" + s.diffuse;
                        for (char& k : a) k = char(std::tolower(uint8_t(k)));
                        yes = yes || a.find(argv[i]) != std::string::npos;
                    }
                    if (!yes || s.positions.empty() || s.normals.empty()) continue;
                    const float *q = s.positions.data(), *n = s.normals.data();
                    float at[3], to[3];
                    for (int k = 0; k < 3; ++k) at[k] = p.m[k] * q[0] + p.m[4 + k] * q[1] + p.m[8 + k] * q[2] + p.m[12 + k], to[k] = p.m[k] * n[0] + p.m[4 + k] * n[1] + p.m[8 + k] * n[2];
                    std::printf("  %d,%d %08X %s [%s]%s%s%s en (%.0f, %.0f, %.0f), de cara a (%.2f, %.2f, %.2f)\n", x, y, p.refId, key.c_str(), s.diffuse.c_str(), s.decal() ? " calca" : "", s.alphaTest ? " recorte" : "", s.alphaBlend ? " mezcla" : "", at[0], at[1], at[2], to[0], to[1], to[2]);
                }
            }
        }
    return 0;
}
// f3info parpadeo <Data> <mundo> hueco <celda x> <celda y> <radio>: a cuánto está cada trozo de calca de la pared que tiene detrás o
// delante (negativo: metida en ella)
int gaps(const EsmFile& esm, GameData& gd, Worldspace& ws, int cx, int cy, int r, bool posters) {
    int in = 0, out = 0;
    LandTextures tex(esm, gd);
    std::map<int, int> steps;
    for (int y = cy - r; y <= cy + r; ++y)
        for (int x = cx - r; x <= cx + r; ++x) {
            ExteriorCell c;
            if (!buildExteriorCell(esm, gd, ws, tex, x, y, true, c, nullptr)) continue;
            const auto world = [](const Placement& p, const float* q, double out[3]) { for (int k = 0; k < 3; ++k) out[k] = double(p.m[k]) * q[0] + double(p.m[4 + k]) * q[1] + double(p.m[8 + k]) * q[2] + p.m[12 + k]; };
            struct Tri { double a[3], e[3], f[3], n[3]; };
            for (const Placement& p : c.scene.placements) {
                if (p.model < 0 || p.radius > 400 || (posters && c.scene.modelKeys[size_t(p.model)].find("poster") == std::string::npos)) continue;  // carteles y señales
                for (const NifShape& s : c.scene.models[size_t(p.model)].shapes) {
                    if (!s.decal()) continue;
                    std::vector<Tri> near;
                    for (const Placement& o : c.scene.placements) {
                        if (o.model < 0 || &o == &p || std::hypot(o.center[0] - p.center[0], o.center[1] - p.center[1], o.center[2] - p.center[2]) > o.radius + p.radius) continue;
                        for (const NifShape& w : c.scene.models[size_t(o.model)].shapes)
                            for (size_t t = 0; !w.decal() && !w.skinned && !w.alphaBlend && t + 2 < w.indices.size(); t += 3) {
                                double v[3][3];
                                Tri g;
                                for (int k = 0; k < 3; ++k) world(o, &w.positions[size_t(w.indices[t + size_t(k)]) * 3], v[k]);
                                for (int k = 0; k < 3; ++k) g.a[k] = v[0][k], g.e[k] = v[1][k] - v[0][k], g.f[k] = v[2][k] - v[0][k];
                                for (int k = 0; k < 3; ++k) g.n[k] = g.e[(k + 1) % 3] * g.f[(k + 2) % 3] - g.e[(k + 2) % 3] * g.f[(k + 1) % 3];
                                near.push_back(g);
                            }
                    }
                    for (size_t t = 0; t + 2 < s.indices.size(); t += 3) {
                        double v[3][3], at[3], n[3], len = 0;
                        for (int k = 0; k < 3; ++k) world(p, &s.positions[size_t(s.indices[t + size_t(k)]) * 3], v[k]);
                        for (int k = 0; k < 3; ++k) at[k] = (v[0][k] + v[1][k] + v[2][k]) / 3;
                        for (int k = 0; k < 3; ++k) n[k] = (v[1][(k + 1) % 3] - v[0][(k + 1) % 3]) * (v[2][(k + 2) % 3] - v[0][(k + 2) % 3]) - (v[1][(k + 2) % 3] - v[0][(k + 2) % 3]) * (v[2][(k + 1) % 3] - v[0][(k + 1) % 3]);
                        for (double k : n) len += k * k;
                        if ((len = std::sqrt(len)) < 1e-6) continue;
                        for (double& k : n) k /= len;
                        double best = 1e9;
                        for (const Tri& g : near) {
                            double d = 0, up = 0, gl = 0;
                            for (int k = 0; k < 3; ++k) d += g.n[k] * n[k], up += g.n[k] * (at[k] - g.a[k]), gl += g.n[k] * g.n[k];
                            if (gl < 1e-9 || d < 0.9 * std::sqrt(gl)) continue;  // que miren los dos hacia el mismo lado
                            const double gap = up / d;
                            if (std::fabs(gap) > 12 || std::fabs(gap) > std::fabs(best)) continue;
                            double w[3], ee = 0, ff = 0, ef = 0, we = 0, wf = 0;
                            for (int k = 0; k < 3; ++k) w[k] = at[k] - n[k] * gap - g.a[k];
                            for (int k = 0; k < 3; ++k) ee += g.e[k] * g.e[k], ff += g.f[k] * g.f[k], ef += g.e[k] * g.f[k], we += w[k] * g.e[k], wf += w[k] * g.f[k];
                            const double det = ee * ff - ef * ef, i = (ff * we - ef * wf) / det, j = (ee * wf - ef * we) / det;
                            if (i >= 0 && j >= 0 && i + j <= 1) best = gap;
                        }
                        if (best > 1e8) continue;
                        ++steps[int(std::floor(best * 10 + 0.5))];
                        if (best > -4) (best < 0.2 ? in : out)++;  // más adentro, no se ven tampoco en el juego
                        if (!posters) std::printf("  %08X %-40s triángulo %zu en (%.0f, %.0f, %.0f): a %.4f de la pared\n", p.refId, c.scene.modelKeys[size_t(p.model)].substr(7).c_str(), t / 3, at[0], at[1], at[2], best);
                    }
                }
            }
        }
    for (const auto& [k, n] : steps) std::printf("  a %5.1f: %d triángulos\n", k / 10.0, n);
    if (posters) std::printf("  %s carteles: %d triángulos fuera de la pared, %d dentro o a ras\n", in || out < 14 ? "MAL " : "bien", out, in);
    return in || out < 14;
}
// Láminas que miran al mismo lado a menos de near, una encima de otra (sin contar los triángulos repetidos): por centros, sin atajos
int stuck(const NifModel& m, float near) {
    struct Tri { const float* v[3]; double n[3], c[3]; };
    std::vector<Tri> all;
    for (const NifShape& s : m.shapes)
        for (size_t t = 0; !s.skinned && t + 2 < s.indices.size(); t += 3) {
            Tri g;
            double l = 0;
            for (size_t k = 0; k < 3; ++k) g.v[k] = &s.positions[size_t(s.indices[t + k]) * 3];
            for (int k = 0; k < 3; ++k) {
                const int i = (k + 1) % 3, j = (k + 2) % 3;
                g.n[k] = double(g.v[1][i] - g.v[0][i]) * (g.v[2][j] - g.v[0][j]) - double(g.v[1][j] - g.v[0][j]) * (g.v[2][i] - g.v[0][i]);
                l += g.n[k] * g.n[k], g.c[k] = (double(g.v[0][k]) + g.v[1][k] + g.v[2][k]) / 3;
            }
            if (l < 4) continue;
            for (double& k : g.n) k /= std::sqrt(l);
            all.push_back(g);
        }
    int n = 0;
    for (const Tri& x : all)
        for (const Tri& y : all) {
            if (&x == &y || x.n[0] * y.n[0] + x.n[1] * y.n[1] + x.n[2] * y.n[2] < 0.999) continue;
            double gap = 0;
            for (int k = 0; k < 3; ++k) gap += y.n[k] * (x.c[k] - y.v[0][k]);
            if (gap < 0 || gap > near) continue;
            bool in = true, same = true;
            for (int e = 0; e < 3 && in; ++e) {
                const float *p = y.v[e], *q = y.v[(e + 1) % 3];
                double side = 0, len = 0;
                for (int k = 0; k < 3; ++k) {
                    const int i = (k + 1) % 3, j = (k + 2) % 3;
                    side += y.n[k] * ((q[i] - p[i]) * (x.c[j] - p[j]) - (q[j] - p[j]) * (x.c[i] - p[i])), len += double(q[k] - p[k]) * (q[k] - p[k]);
                }
                in = side > 0.01 * std::sqrt(len);
            }
            for (const float* p : x.v) same = same && std::any_of(y.v, y.v + 3, [&](const float* q) { return std::fabs(p[0] - q[0]) + std::fabs(p[1] - q[1]) + std::fabs(p[2] - q[2]) < 0.01f; });
            n += in && !same;
        }
    return n;
}

int test(const EsmFile& esm, GameData& gd, Worldspace& ws) {
    int bad = 0;
    {   // «chien féroce», como lo trae la edición francesa, y lo que se recuerda de una partida a otra
        const uint8_t dog[] = {'c', 'h', 'i', 'e', 'n', ' ', 'f', 0xE9, 'r', 'o', 'c', 'e', 0};
        const bool accent = gameTextToUtf8(dog, sizeof dog) == "chien f\xC3\xA9roce";
        StickClicks k;
        k.start(true);
        const bool runs = k.run && k.update(false, true, true, false, 0.01f).run && !k.run;
        std::printf("  %s acentos\n  %s correr, como se dejó\n", accent ? "bien" : "MAL ", runs ? "bien" : "MAL ");
        bad += !accent + !runs;
    }
    std::vector<uint8_t> raw;
    for (const char* k : {"clutter\\signs\\signnoparking01.nif", "clutter\\signs\\signnouturn01.nif", "clutter\\signs\\sign25mph01.nif", "architecture\\urban\\artdeco\\artdecocor01.nif"}) {
        NifModel m;
        if (!gd.read(std::string("meshes\\") + k, raw) || !loadNif(raw.data(), raw.size(), m)) { ++bad; continue; }
        const int before = stuck(m, 0.15f), moved = separateLayers(m), after = stuck(m, 0.15f);
        const bool ok = before > 0 && after * 2 <= before;
        bad += !ok;
        std::printf("  %s %s: %d láminas pegadas, %d después (%d triángulos apartados)\n", ok ? "bien" : "MAL ", k, before, after, moved);
    }
    // Todos los modelos: lo que tarda y lo que mueve
    double ms = 0, worst = 0, far = 0;
    int models = 0, with = 0;
    std::string slow;
    for (const std::string& path : gd.list("meshes\\", ".nif")) {
        if (path.find("\\clutter\\") == std::string::npos && path.find("\\urban\\") == std::string::npos && path.find("\\dungeons\\") == std::string::npos) continue;
        NifModel m;
        if (!gd.read(path, raw) || !loadNif(raw.data(), raw.size(), m, nullptr, true)) continue;
        const NifModel was = m;
        const auto t = std::chrono::steady_clock::now();
        const int n = separateLayers(m);
        const double took = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count();
        ++models, with += n > 0, ms += took;
        if (took > worst) worst = took, slow = path;
        for (size_t s = 0; s < m.shapes.size(); ++s)
            for (size_t i = 0; i + 2 < m.shapes[s].positions.size(); i += 3)
                far = std::max(far, std::sqrt(std::pow(double(m.shapes[s].positions[i]) - was.shapes[s].positions[i], 2) + std::pow(double(m.shapes[s].positions[i + 1]) - was.shapes[s].positions[i + 1], 2) + std::pow(double(m.shapes[s].positions[i + 2]) - was.shapes[s].positions[i + 2], 2)));
    }
    const bool quick = worst < 80 && far < kLayerMost + 0.01;
    bad += !quick;
    std::printf("  %s %d modelos, %d con láminas pegadas; %.2f ms de media, %.1f el que más (%s); nada se mueve más de %.2f\n", quick ? "bien" : "MAL ", models, with, ms / std::max(models, 1), worst, slow.c_str(), far);
    // Los carteles que cuenta la gente, junto a la fábrica Red Racer
    bad += gaps(esm, gd, ws, 3, -13, 0, true);
    std::printf("%d mal\n", bad);
    return bad != 0;
}
}  // namespace

int parpadeoCommand(int argc, char** argv) {
    if (argc < 5 || (argc < 7 && std::string(argv[4]) != "prueba")) return 2;
    EsmFile esm;
    GameData gd;
    std::string err;
    Worldspace ws;
    if (!loadGame(esm, argv[2], &err) || !openGameData(esm, argv[2], gd, &err) || !ws.open(esm, argv[3], &err)) return std::fprintf(stderr, "error: %s\n", err.c_str()), 1;
    if (std::string(argv[4]) == "hueco") return argc < 8 ? 2 : gaps(esm, gd, ws, std::atoi(argv[5]), std::atoi(argv[6]), std::atoi(argv[7]), false);
    if (std::string(argv[4]) == "prueba") return test(esm, gd, ws);
    if (std::string(argv[4]) == "donde") return argc < 9 ? 2 : where(esm, gd, ws, argc, argv);
    const double at[3] = {std::atof(argv[4]), std::atof(argv[5]), std::atof(argv[6])};
    const int side = argc > 7 ? std::max(1, std::atoi(argv[7])) : 1;
    LandTextures tex(esm, gd);
    std::vector<std::unique_ptr<ExteriorCell>> cells;
    for (int dy = -1; dy <= 1; ++dy)
        for (int dx = -1; dx <= 1; ++dx) {
            auto c = std::make_unique<ExteriorCell>();
            if (buildExteriorCell(esm, gd, ws, tex, cellCoord(float(at[0])) + dx, cellCoord(float(at[1])) + dy, true, *c, &err)) c->collision.build(c->scene), cells.push_back(std::move(c));
        }
    int total[kWays] = {};
    std::map<Pair, std::array<int, kWays>> who;
    std::map<int, Piece> named;
    std::map<std::pair<const Placement*, const NifShape*>, int> ids;
    int spots = 0;
    for (int sy = 0; sy < side; ++sy)
        for (int sx = 0; sx < side; ++sx) {
            double eye[3] = {at[0] + (sx - (side - 1) / 2.0) * 500, at[1] + (sy - (side - 1) / 2.0) * 500, at[2]};
            float ground;
            bool on = false;
            for (const auto& c : cells) on = on || (c->collision.groundHeight(float(eye[0]), float(eye[1]), float(at[2] + 300), float(at[2] - 600), ground) && (eye[2] = ground, true));
            eye[2] += 120, ++spots;
            std::vector<Piece> all;
            for (const auto& c : cells)
                for (const Placement& p : c->scene.placements) {
                    if (p.hidden || p.actor || p.model < 0 || std::hypot(p.center[0] - eye[0], p.center[1] - eye[1]) > 4000 + p.radius) continue;
                    for (const NifShape& s : c->scene.models[size_t(p.model)].shapes)
                        if (!s.skinned) all.push_back({c.get(), &p, &s, s.alphaBlend && !s.alphaTest ? 2 : s.alphaTest ? 1 : 0});
                }
            const auto far = [&](const Piece& a) { return std::hypot(a.p->center[0] - eye[0], a.p->center[1] - eye[1], a.p->center[2] - eye[2]) - a.p->radius; };
            std::stable_sort(all.begin(), all.end(), [&](const Piece& a, const Piece& b) { return a.rank != b.rank ? a.rank < b.rank : a.rank == 2 ? far(a) > far(b) : far(a) < far(b); });
            int count = 0;
            for (Piece& x : all) x.first = count, count += int(x.s->indices.size() / 3);
            const auto pieceOf = [&](int tri) { return int(std::upper_bound(all.begin(), all.end(), tri, [](int t, const Piece& x) { return t < x.first; }) - all.begin()) - 1; };
            std::array<std::map<Pair, int>, kLooks * kWays> flips;
            std::atomic<int> next{0};
            std::vector<std::thread> pool;
            for (int t = 0; t < 4; ++t)
                pool.emplace_back([&] {
                    for (int j; (j = next++) < kLooks * kWays;) {
                        std::vector<Seen> first;
                        for (int n = 0; n < kNods; ++n) {
                            const double e[3] = {eye[0] + 0.013 * n, eye[1] - 0.017 * n, eye[2] + 0.011 * n};
                            Eye i;
                            i.look(all, e, (j / kWays) * 6.283185307 / kLooks + 0.1, Sums(j % kWays));
                            if (n)
                                for (size_t k = 0; k < first.size(); ++k)
                                    if (const Seen &a = first[k], &b = i.top[k]; a.id >= 0 && b.id >= 0 && a.id != b.id && a.has(b.id) && b.has(a.id)) {
                                        const int x = pieceOf(a.id), y = pieceOf(b.id);
                                        ++flips[size_t(j)][{std::min(x, y), std::max(x, y)}];
                                    }
                            if (!n) first = std::move(i.top);
                        }
                    }
                });
            for (auto& t : pool) t.join();
            const auto idOf = [&](int i) {
                const auto [it, fresh] = ids.try_emplace({all[size_t(i)].p, all[size_t(i)].s}, int(ids.size()));
                if (fresh) named[it->second] = all[size_t(i)];
                return it->second;
            };
            for (int j = 0; j < kLooks * kWays; ++j)
                for (const auto& [pair, n] : flips[size_t(j)]) {
                    total[j % kWays] += n;
                    who[{idOf(pair.first), idOf(pair.second)}][size_t(j % kWays)] += n;
                }
        }
    std::printf("%d sitios, %d direcciones y %d posturas; puntos que cambian de superficie:\n", spots, kLooks, kNods);
    for (int w = 0; w < kWays; ++w) std::printf("  cuentas %-22s %7d\n", kNames[w], total[w]);
    std::vector<std::pair<Pair, std::array<int, kWays>>> list(who.begin(), who.end());
    std::sort(list.begin(), list.end(), [](const auto& a, const auto& b) { return a.second[0] > b.second[0]; });
    const auto name = [&](int i) {
        const Piece& x = named[i];
        const std::string& k = x.cell->scene.modelKeys[size_t(x.p->model)];
        char b[260];
        std::snprintf(b, sizeof b, "%08X %s [%s]%s%s", x.p->refId, k.substr(k.rfind('\\') + 1).c_str(), x.s->diffuse.substr(x.s->diffuse.rfind('\\') + 1).c_str(), x.s->decal() ? " calca" : "", x.s->alphaBlend ? " mezcla" : "");
        return std::string(b);
    };
    for (size_t i = 0; i < list.size() && i < 25; ++i) std::printf("  %6d %6d  %s  <->  %s\n", list[i].second[0], list[i].second[1], name(list[i].first.first).c_str(), name(list[i].first.second).c_str());
    return 0;
}
