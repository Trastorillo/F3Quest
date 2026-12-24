// f3info pintado <carpeta Data> <celda> <prefijo de los personajes a la vista> [--desde x,y,z]... [--sitios n] [--abiertas]
// Cuánto se pinta en un interior según adónde se mira, con el recorte de las gafas (android/main.cpp, drawScene): objetos,
// formas y triángulos, sin y con lo que quita world/occlusion.h, cuántos se ven de verdad, y lo que tarda en calcularlo.
// MAL si quita algo que se ve en una imagen de 1000 x 1000 (con todo pintado, también lo transparente).
// Sin --desde ni --sitios, desde al lado de cada personaje. --sitios: en n sitios de la celda con suelo. --abiertas: sin las
// hojas de las puertas.
//   --puerta <formID> x,y,z   fotograma a fotograma a 72 por segundo, con los dos ojos: se abre delante del jugador, se queda
//                             abierta y se cierra
//   --giro x,y,z              una vuelta entera en 0,7 s, y otra parándose en seco cada 60 grados
//   --asomarse x,y,z x,y,z    anda de un sitio a otro mirando al segundo, y luego a los lados
//   --png <base>              además, capturas de la secuencia con todo y con lo que queda, y en cuántos píxeles cambian
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <atomic>
#include <chrono>
#include <mutex>
#include <random>
#include <thread>

#include "../android/frustum.h"
#include "data/esm.h"
#include "data/game_files.h"
#include "world/cell.h"
#include "world/collision.h"
#include "world/occlusion.h"
#include "world/door_anim.h"
#include "data/dds.h"
#include "preview.h"

bool openGameData(const f3::EsmFile& esm, const std::string& dir, f3::GameData& gd, std::string* err);  // tools/f3info.cpp

using namespace f3;

namespace {
constexpr int kN = 1000;  // píxeles por lado

struct Count {
    int objects = 0, seen = 0, shapes = 0, kept = 0, keptShapes = 0, wrong = 0, occluders = 0;
    long tris = 0, keptTris = 0;
    double ms = 0;
    std::string lost;
};

// Proyección de 100 grados mirando a yaw (rumbo del juego)
void camera(const float eye[3], float yaw, float vp[16]) {
    const float fw[3] = {std::sin(yaw), std::cos(yaw), 0}, rt[3] = {std::cos(yaw), -std::sin(yaw), 0}, up[3] = {0, 0, 1};
    const float s = 1 / std::tan(50 / 57.2958f), n = 3.5f, f = 28000;
    auto dot = [&](const float* a) { return a[0] * eye[0] + a[1] * eye[1] + a[2] * eye[2]; };
    const float a = (f + n) / (f - n), b = -2 * f * n / (f - n);
    for (int c = 0; c < 3; ++c) vp[c * 4] = rt[c] * s, vp[c * 4 + 1] = up[c] * s, vp[c * 4 + 2] = fw[c] * a, vp[c * 4 + 3] = fw[c];
    vp[12] = -dot(rt) * s, vp[13] = -dot(up) * s, vp[14] = -dot(fw) * a + b, vp[15] = -dot(fw);
    for (int i = 0; i < 16; ++i) vp[i] /= 70;  // en metros, como en las gafas (el plano cercano, a 5 cm)
}

struct Raster {
    std::vector<float> z = std::vector<float>(kN * kN);
    std::vector<int> id = std::vector<int>(kN * kN);
    std::vector<int>* touched = nullptr;  // lo transparente: no tapa, solo cuenta los píxeles donde se vería
    void clear() { std::fill(z.begin(), z.end(), 1e30f), std::fill(id.begin(), id.end(), -1); }
    void tri(const float (&v)[3][4], int who, bool twoSided) {
        // Recorte con el plano cercano
        float p[4][4];
        int n = 0;
        for (int i = 0; i < 3; ++i) {
            const float *a = v[i], *b = v[(i + 1) % 3];
            const float da = a[3] - 0.05f, db = b[3] - 0.05f;
            if (da >= 0) std::memcpy(p[n++], a, 16);
            if ((da >= 0) != (db >= 0)) {
                const float t = da / (da - db);
                for (int k = 0; k < 4; ++k) p[n][k] = a[k] + t * (b[k] - a[k]);
                ++n;
            }
        }
        for (int i = 2; i < n; ++i) flat(p[0], p[i - 1], p[i], who, twoSided);
    }
    void flat(const float* a, const float* b, const float* c, int who, bool twoSided) {
        float x[3], y[3], w[3];
        const float* q[3] = {a, b, c};
        for (int i = 0; i < 3; ++i) w[i] = 1 / q[i][3], x[i] = (q[i][0] * w[i] * 0.5f + 0.5f) * kN, y[i] = (q[i][1] * w[i] * 0.5f + 0.5f) * kN;
        float area = (x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0]);
        if (area == 0 || (area < 0 && !twoSided)) return;
        const int x0 = std::max(0, int(std::min({x[0], x[1], x[2]}))), x1 = std::min(kN - 1, int(std::max({x[0], x[1], x[2]})));
        const int y0 = std::max(0, int(std::min({y[0], y[1], y[2]}))), y1 = std::min(kN - 1, int(std::max({y[0], y[1], y[2]})));
        for (int j = y0; j <= y1; ++j)
            for (int i = x0; i <= x1; ++i) {
                const float px = i + 0.5f, py = j + 0.5f;
                const float e0 = ((x[2] - x[1]) * (py - y[1]) - (px - x[1]) * (y[2] - y[1])) / area;
                const float e1 = ((x[0] - x[2]) * (py - y[2]) - (px - x[2]) * (y[0] - y[2])) / area;
                const float e2 = 1 - e0 - e1;
                if (e0 < 0 || e1 < 0 || e2 < 0) continue;
                const float d = 1 / (e0 * w[0] + e1 * w[1] + e2 * w[2]);
                const size_t k = size_t(j) * kN + size_t(i);
                if (d >= z[k]) continue;
                if (touched) ++(*touched)[size_t(who)];
                else z[k] = d, id[k] = who;
            }
    }
};
struct Frame {
    float eye[2][3];
    float yaw = 0, t = 0;
    const char* what = "";
    std::vector<NifXform> door;  // la hoja, si se mueve
    std::vector<char> gone[2];
    int kept[2] = {0, 0}, wrong = 0, wrongPixels = 0;
    double ms = 0;
};

// Lo que se ve de cada objeto (píxeles), con la hoja de la puerta donde esté en ese fotograma
void look(const CellScene& sc, const Frustum& fr, const float vp[16], int leaf, const std::vector<NifXform>& delta, Raster& R, std::vector<int>& px) {
    R.clear();
    px.assign(sc.placements.size(), 0);
    for (int pass = 0; pass < 2; ++pass) {
        R.touched = pass ? &px : nullptr;
        for (size_t i = 0; i < sc.placements.size(); ++i) {
            const Placement& p = sc.placements[i];
            if (p.hidden || (p.radius > 0 && !fr.sphere(p.center, p.radius * 1.2f + 20))) continue;
            float mvp[16];
            for (int col = 0; col < 4; ++col)
                for (int row = 0; row < 4; ++row) {
                    mvp[col * 4 + row] = 0;
                    for (int k = 0; k < 4; ++k) mvp[col * 4 + row] += vp[k * 4 + row] * p.m[col * 4 + k];
                }
            const auto& shapes = sc.models[size_t(p.model)].shapes;
            for (size_t si = 0; si < shapes.size(); ++si) {
                const NifShape& s = shapes[si];
                if (s.startsHidden || (s.alphaBlend || s.alphaTest) != (pass == 1)) continue;
                const NifXform* d = int(i) == leaf && si < delta.size() ? &delta[si] : nullptr;
                for (size_t k0 = 0; k0 + 2 < s.indices.size(); k0 += 3) {
                    float v[3][4];
                    for (int k = 0; k < 3; ++k) {
                        float q[3];
                        std::memcpy(q, &s.positions[size_t(s.indices[k0 + size_t(k)]) * 3], 12);
                        if (d) { float o[3]; d->apply(q, o); std::memcpy(q, o, 12); }
                        for (int row = 0; row < 4; ++row) v[k][row] = mvp[row] * q[0] + mvp[4 + row] * q[1] + mvp[8 + row] * q[2] + mvp[12 + row];
                    }
                    R.tri(v, int(i), s.doubleSided);
                }
            }
        }
    }
    for (int w : R.id)
        if (w >= 0) ++px[size_t(w)];
}

int sequence(CellScene& sc, CollisionWorld& cw, const GameData& gd, const Occlusion& built, int argc, char** argv) {
    constexpr float kDt = 1 / 72.0f;
    std::vector<Frame> frames;
    auto add = [&](const float at[3], float yaw, const char* what) {
        Frame f;
        for (int e = 0; e < 2; ++e) {  // 64 mm entre los ojos
            const float side = e ? 2.24f : -2.24f;
            f.eye[e][0] = at[0] + std::cos(yaw) * side, f.eye[e][1] = at[1] - std::sin(yaw) * side, f.eye[e][2] = at[2];
        }
        f.yaw = yaw, f.t = float(frames.size()) * kDt, f.what = what;
        frames.push_back(std::move(f));
    };
    int leaf = -1;
    std::string png;
    DoorAnimator doors;
    size_t opens = 0, closes = 0;
    for (int i = 5; i < argc; ++i) {
        const std::string a = argv[i];
        float p[3], q[3];
        if (a == "--png" && i + 1 < argc) png = argv[++i];
        else if (a == "--puerta" && i + 2 < argc) {
            const uint32_t id = uint32_t(std::strtoul(argv[++i], nullptr, 16));
            for (size_t k = 0; k < sc.placements.size(); ++k)
                if (sc.placements[k].refId == id) leaf = int(k);
            if (leaf < 0)
                for (const Door& d : sc.doors)
                    if (d.placement >= 0 && !d.teleport)
                        std::printf("puerta %08X %s (%.0f, %.0f, %.0f)\n", d.refId, sc.modelKeys[size_t(sc.placements[size_t(d.placement)].model)].c_str(), d.pos[0], d.pos[1], d.pos[2]);
            if (leaf < 0 || std::sscanf(argv[++i], "%f,%f,%f", p, p + 1, p + 2) != 3) return 2;
            const float* c = sc.placements[size_t(leaf)].center;
            const float yaw = std::atan2(c[0] - p[0], c[1] - p[1]);
            for (int n = 0; n < 20; ++n) add(p, yaw, "cerrada");
            opens = frames.size();
            for (int n = 0; n < 150; ++n) add(p, yaw, "se abre");
            closes = frames.size();
            for (int n = 0; n < 230; ++n) add(p, yaw, "se cierra");
        } else if (a == "--giro" && i + 1 < argc && std::sscanf(argv[++i], "%f,%f,%f", p, p + 1, p + 2) == 3) {
            for (int n = 0; n <= 50; ++n) add(p, float(n) / 50 * 6.2832f, "giro");
            for (int n = 0; n < 6; ++n)
                for (int k = 0; k < 8; ++k) add(p, float(n) * 1.0472f + 0.4f, "salto");
        } else if (a == "--asomarse" && i + 2 < argc && std::sscanf(argv[i + 1], "%f,%f,%f", p, p + 1, p + 2) == 3 &&
                   std::sscanf(argv[i + 2], "%f,%f,%f", q, q + 1, q + 2) == 3) {
            i += 2;
            const float yaw = std::atan2(q[0] - p[0], q[1] - p[1]), len = std::hypot(q[0] - p[0], q[1] - p[1]);
            for (float turn : {0.0f, 1.2f, -1.2f})
                for (float d = 0; d < len; d += 200 * kDt * 2) {
                    const float at[3] = {p[0] + (q[0] - p[0]) * d / len, p[1] + (q[1] - p[1]) * d / len, p[2] + (q[2] - p[2]) * d / len};
                    add(at, yaw + turn, "asomarse");
                }
        }
    }
    if (frames.empty()) return -1;
    // Primero, lo que haría el juego, en orden y con su memoria
    Occlusion oc = built;
    std::vector<char> door(sc.placements.size());
    for (const Door& d : sc.doors)
        if (d.placement >= 0) door[size_t(d.placement)] = 1;
    for (size_t n = 0; n < frames.size(); ++n) {
        Frame& f = frames[n];
        if (leaf >= 0 && n && n == opens) std::printf("la hoja %s\n", doors.setOpen(sc, cw, leaf, true) ? "se mueve" : "NO trae animación");
        if (leaf >= 0 && n && n == closes) doors.setOpen(sc, cw, leaf, false);
        doors.update(sc, kDt, &cw);
        if (leaf >= 0)
            if (const auto* d = doors.shapeDeltas(leaf)) f.door = *d;
        const auto t0 = std::chrono::steady_clock::now();
        for (int e = 0; e < 2; ++e) {
            float vp[16];
            camera(f.eye[e], f.yaw, vp);
            const Frustum fr(vp);
            oc.begin(sc, vp, f.eye[e], [&](int i) { return !doors.shapeDeltas(i); });
            f.gone[e].assign(sc.placements.size(), 0);
            for (size_t i = 0; i < sc.placements.size(); ++i) {
                const Placement& p = sc.placements[i];
                if (p.hidden || (p.radius > 0 && !fr.sphere(p.center, p.radius * 1.2f + 20))) continue;
                f.gone[e][i] = oc.hides(sc, int(i), doors.shapeDeltas(int(i)) != nullptr);
                f.kept[e] += !f.gone[e][i];
            }
        }
        f.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    }
    // Y luego, qué se veía de verdad en cada uno
    std::atomic<size_t> next{0};
    std::vector<std::thread> pool;
    for (unsigned th = 0; th < std::max(2u, std::thread::hardware_concurrency() / 2); ++th)
        pool.emplace_back([&] {
            Raster R;
            std::vector<int> px;
            for (size_t n; (n = next++) < frames.size();)
                for (int e = 0; e < 2; ++e) {
                    Frame& f = frames[n];
                    float vp[16];
                    camera(f.eye[e], f.yaw, vp);
                    look(sc, Frustum(vp), vp, leaf, f.door, R, px);
                    for (size_t i = 0; i < px.size(); ++i)
                        if (f.gone[e][i] && px[i]) ++f.wrong, f.wrongPixels = std::max(f.wrongPixels, px[i]);
                }
        });
    for (std::thread& th : pool) th.join();
    int bad = 0;
    double most = 0, sum = 0;
    const char* what = "";
    for (size_t n = 0; n < frames.size(); ++n) {
        const Frame& f = frames[n];
        sum += f.ms, most = std::max(most, f.ms);
        if (f.wrong) ++bad, std::printf("  MAL  %.3f s, %s, rumbo %.0f: faltan %d que se ven, el mayor de %d píxeles\n", f.t, f.what, f.yaw * 57.2958f, f.wrong, f.wrongPixels);
        if (what != f.what || n == opens + 1 || n == opens + 30 || n == closes + 30 || n + 1 == frames.size())
            std::printf("  %.3f s, %s: %d y %d objetos por ojo\n", f.t, f.what, f.kept[0], f.kept[1]), what = f.what;
    }
    std::printf("%zu fotogramas, %d con algo que falta; calcularlo en los dos ojos, %.2f ms de media y %.2f el peor\n", frames.size(), bad, sum / double(frames.size()), most);
    if (!png.empty()) {
        std::vector<Image> images(sc.textures.size());
        std::vector<uint8_t> buf;
        for (size_t i = 0; i < images.size(); ++i)
            if (gd.read(sc.textures[i], buf)) decodeDds(buf.data(), buf.size(), images[i], 256);
        const size_t step = std::max<size_t>(1, frames.size() / 8);
        std::vector<size_t> pick;
        if (opens) pick = {opens - 1, opens, opens + 1, opens + 4, opens + 10, opens + 20, opens + 40, opens + 100, closes + 60, closes + 225};
        else for (size_t n = step / 2; n < frames.size(); n += step) pick.push_back(n);
        for (size_t n : pick) {
            const Frame& f = frames[n];
            const NifModel saved = leaf >= 0 ? sc.models[size_t(sc.placements[size_t(leaf)].model)] : NifModel{};
            const int own = leaf >= 0 ? sc.placements[size_t(leaf)].model : -1;
            if (leaf >= 0 && !f.door.empty()) {  // solo esa hoja, en un modelo aparte
                sc.models.push_back(saved), sc.modelRig.push_back(sc.modelRig[size_t(own)]), sc.shapeTexture.push_back(sc.shapeTexture[size_t(own)]);
                if (sc.modelKeys.size() + 1 == sc.models.size()) sc.modelKeys.push_back("puerta");
                sc.placements[size_t(leaf)].model = int(sc.models.size()) - 1;
                NifModel& m = sc.models.back();
                for (size_t si = 0; si < m.shapes.size() && si < f.door.size(); ++si)
                    for (size_t k = 0; k + 2 < m.shapes[si].positions.size(); k += 3) {
                        float o[3];
                        f.door[si].apply(&m.shapes[si].positions[k], o);
                        std::memcpy(&m.shapes[si].positions[k], o, 12);
                    }
            }
            PreviewCamera cam{};
            std::memcpy(cam.pos, f.eye[0], 12);
            cam.heading = f.yaw, cam.fovDeg = 100;
            char name[300];
            std::snprintf(name, sizeof(name), "%s_%03zu_todo.png", png.c_str(), n);
            renderPreview(sc, images, cam, 640, 640, name);
            std::vector<char> was(sc.placements.size());
            for (size_t i = 0; i < was.size(); ++i) was[i] = sc.placements[i].hidden, sc.placements[i].hidden |= f.gone[0][i] != 0;
            std::snprintf(name, sizeof(name), "%s_%03zu_queda.png", png.c_str(), n);
            renderPreview(sc, images, cam, 640, 640, name);
            for (size_t i = 0; i < was.size(); ++i) sc.placements[i].hidden = was[i] != 0;
            if (leaf >= 0 && !f.door.empty()) {
                sc.placements[size_t(leaf)].model = own;
                sc.models.pop_back(), sc.modelRig.pop_back(), sc.shapeTexture.pop_back();
                if (sc.modelKeys.size() > sc.models.size()) sc.modelKeys.pop_back();
            }
        }
    }
    return bad ? 1 : 0;
}
}  // namespace

int paintedCommand(int argc, char** argv) {
    if (argc < 5) {
        std::fprintf(stderr, "uso: f3info pintado <Data> <celda> <prefijo de personajes> [--desde x,y,z]... [--sitios n] [--abiertas]\n");
        return 2;
    }
    std::string dir = argv[2], err;
    EsmFile esm;
    GameData gd;
    CellScene sc;
    if (!loadGame(esm, dir, &err) || !openGameData(esm, dir, gd, &err) || !buildCell(esm, gd, argv[3], sc, &err)) {
        std::fprintf(stderr, "error: %s\n", err.c_str());
        return 1;
    }
    CollisionWorld cw;
    cw.build(sc);
    placeActorsOnGround(sc, cw);
    struct View { std::string name; float eye[3]; };
    std::vector<View> from;
    int places = 0;
    bool open = false;
    for (int i = 5; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--desde" && i + 1 < argc) {
            View v{argv[++i], {}};
            if (std::sscanf(argv[i], "%f,%f,%f", v.eye, v.eye + 1, v.eye + 2) == 3) from.push_back(v);
        } else if (a == "--sitios" && i + 1 < argc) places = std::atoi(argv[++i]);
        else if (a == "--abiertas") open = true;
    }
    const bool people = from.empty() && !places;
    std::vector<char> door(sc.placements.size());
    for (const Door& d : sc.doors)
        if (d.placement >= 0) {
            door[size_t(d.placement)] = 1;
            if (open && !d.teleport) sc.placements[size_t(d.placement)].hidden = true;
        }
    for (Placement& p : sc.placements) {
        if (!p.actor) continue;
        const Record* r = esm.byFormId(p.refId);
        const std::string name = r ? esm.editorId(*r) : "";
        p.hidden = name.rfind(argv[4], 0) != 0;
        if (!p.hidden && people) from.push_back({name, {p.m[12] + 40, p.m[13], p.m[14] + 80}});
    }
    std::mt19937 rnd(7);
    for (int n = 0; n < places * 40 && int(from.size()) < places; ++n) {  // al lado de cualquier objeto, a la altura de los ojos
        const Placement& p = sc.placements[rnd() % sc.placements.size()];
        const float a = float(rnd() % 628) * 0.01f, x = p.center[0] + 90 * std::cos(a), y = p.center[1] + 90 * std::sin(a);
        float z, top;
        if (!cw.groundHeight(x, y, p.center[2] + 40, p.center[2] - 300, z)) continue;
        if (cw.ceilingHeight(x, y, z + 40, z + 130, top)) continue;
        from.push_back({"sitio", {x, y, z + (n % 3 ? 120.0f : 70.0f)}});
    }
    Occlusion shared;
    const auto t0 = std::chrono::steady_clock::now();
    shared.build(sc);
    std::printf("%zu objetos, %zu sitios; preparar lo que tapa, %.0f ms al cargar\n", sc.placements.size(), from.size(),
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
    if (const int s = sequence(sc, cw, gd, shared, argc, argv); s >= 0) return s;
    std::vector<std::vector<Count>> all(from.size(), std::vector<Count>(8));
    std::atomic<size_t> next{0};
    auto work = [&] {
        Occlusion oc = shared;
        Raster R;
        std::vector<int> px(sc.placements.size());
        for (size_t at; (at = next++) < from.size() * 8;) {
            const float* eye = from[at / 8].eye;
            Count& c = all[at / 8][at % 8];
            float vp[16];
            camera(eye, (float(at % 8) * 45 + 3.7f) / 57.2958f, vp);
            const Frustum fr(vp);
            oc = shared;  // sin memoria de la vista anterior
            // Medio segundo mirando a ese sitio (los dos ojos, aquí en el mismo punto). El tiempo, el de una vez
            for (uint32_t k = 0; k + 1 < Occlusion::kKeep; ++k) {
                oc.begin(sc, vp, eye, [](int) { return true; });
                for (size_t i = 0; i < sc.placements.size(); ++i) {
                    const Placement& p = sc.placements[i];
                    if (!p.hidden && (p.radius <= 0 || fr.sphere(p.center, p.radius * 1.2f + 20))) oc.hides(sc, int(i), door[i] != 0);
                }
            }
            const auto t = std::chrono::steady_clock::now();
            oc.begin(sc, vp, eye, [](int) { return true; });
            std::vector<char> gone(sc.placements.size());
            std::vector<int> in;
            for (size_t i = 0; i < sc.placements.size(); ++i) {
                const Placement& p = sc.placements[i];
                if (p.hidden || (p.radius > 0 && !fr.sphere(p.center, p.radius * 1.2f + 20))) continue;
                in.push_back(int(i));
                gone[i] = oc.hides(sc, int(i), door[i] != 0);
            }
            c.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count();
            c.occluders = oc.triangles();
            R.clear();
            std::fill(px.begin(), px.end(), 0);
            for (int pass = 0; pass < 2; ++pass) {
                R.touched = pass ? &px : nullptr;
                for (int i : in) {
                    const Placement& p = sc.placements[size_t(i)];
                    float mvp[16];
                    for (int col = 0; col < 4; ++col)
                        for (int row = 0; row < 4; ++row) {
                            mvp[col * 4 + row] = 0;
                            for (int k = 0; k < 4; ++k) mvp[col * 4 + row] += vp[k * 4 + row] * p.m[col * 4 + k];
                        }
                    for (const NifShape& s : sc.models[size_t(p.model)].shapes) {
                        if (s.startsHidden) continue;
                        // Lo que lleva recorte deja ver por sus agujeros: aquí no tapa, y se cuenta como si se viera entero
                        if ((s.alphaBlend || s.alphaTest) != (pass == 1)) continue;
                        for (size_t t = 0; t + 2 < s.indices.size(); t += 3) {
                            float v[3][4];
                            for (int k = 0; k < 3; ++k) {
                                const float* q = &s.positions[size_t(s.indices[t + size_t(k)]) * 3];
                                for (int row = 0; row < 4; ++row) v[k][row] = mvp[row] * q[0] + mvp[4 + row] * q[1] + mvp[8 + row] * q[2] + mvp[12 + row];
                            }
                            R.tri(v, i, s.doubleSided);
                        }
                    }
                }
            }
            for (int w : R.id)
                if (w >= 0) ++px[size_t(w)];
            for (int i : in) {
                const Placement& p = sc.placements[size_t(i)];
                const auto& shapes = sc.models[size_t(p.model)].shapes;
                long tris = 0;
                for (const NifShape& s : shapes) tris += long(s.indices.size() / 3);
                ++c.objects, c.shapes += int(shapes.size()), c.tris += tris, c.seen += px[size_t(i)] > 0;
                if (!gone[size_t(i)]) ++c.kept, c.keptShapes += int(shapes.size()), c.keptTris += tris;
                else if (px[size_t(i)] > 0) {
                    ++c.wrong;
                    char b[120];
                    std::snprintf(b, sizeof(b), "    MAL  quita %08X (%s), %d píxeles\n", p.refId, sc.modelKeys.empty() ? "" : sc.modelKeys[size_t(p.model)].c_str(), px[size_t(i)]);
                    c.lost += b;
                }
            }
        }
    };
    std::vector<std::thread> pool;
    for (unsigned i = 0; i < std::max(2u, std::thread::hardware_concurrency() / 2); ++i) pool.emplace_back(work);
    for (std::thread& th : pool) th.join();
    double shapes = 0, kept = 0, ms = 0, worstMs = 0;
    int worst = 0, worstKept = 0, wrong = 0, objects = 0;
    for (size_t f = 0; f < from.size(); ++f) {
        if (!places) std::printf("%s (%.0f, %.0f, %.0f)\n  rumbo  objetos -> quedan (se ven)   formas -> quedan   triángulos -> quedan   ms\n", from[f].name.c_str(), from[f].eye[0], from[f].eye[1], from[f].eye[2]);
        for (int k = 0; k < 8; ++k) {
            const Count& c = all[f][size_t(k)];
            if (!places) std::printf("  %5d %8d -> %6d (%d) %12d -> %6d %12ld -> %7ld   %.2f\n", k * 45, c.objects, c.kept, c.seen, c.shapes, c.keptShapes, c.tris, c.keptTris, c.ms);
            if (c.wrong) std::printf("  desde (%.0f, %.0f, %.0f) a %d grados:\n%s", from[f].eye[0], from[f].eye[1], from[f].eye[2], k * 45, c.lost.c_str());
            shapes += c.shapes, kept += c.keptShapes, ms += c.ms, worstMs = std::max(worstMs, c.ms);
            worst = std::max(worst, c.shapes), worstKept = std::max(worstKept, c.keptShapes), wrong += c.wrong, objects += c.objects;
        }
    }
    const double n = std::max<double>(1, double(from.size() * 8));
    std::printf("formas por ojo: media %.0f -> %.0f, la peor %d -> %d; %.2f ms de media y %.2f el peor; %d quitados que se ven, de %d\n",
                shapes / n, kept / n, worst, worstKept, ms / n, worstMs, wrong, objects);
    return wrong ? 1 : 0;
}
