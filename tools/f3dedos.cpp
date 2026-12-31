// f3info dedos <carpeta Data> angulos [animación.kf...]: cuánto dobla cada nudillo de las dos manos (grados) en la pose de
// montaje del esqueleto, en el reposo del juego, en los .kf que se pidan (primera o tercera persona, según su carpeta) y en
// las posturas del jugador en VR (abierta, tocando los botones, puño...).
// f3info dedos <carpeta Data> reales <salida>: las manos con los dedos de una mano de verdad (jugar sin mandos).
// f3info dedos <carpeta Data> fotos <salida> [arma...]: las manos de cerca, vistas desde los ojos del jugador (palma, dorso
// y de lado): vacías o, si se piden, con cada arma ("Stimpak": un estimulante en cada mano, como al sacarlo del pecho). Deja además <salida>_huesos.txt con los huesos de las manos y del arma, para
// comparar dos versiones número a número.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "data/bsa.h"
#include "data/dds.h"
#include "data/esm.h"
#include "data/game_files.h"
#include "data/nif.h"
#include "preview.h"
#include "world/actor.h"
#include "world/cell.h"
#include "world/friend_body.h"
#include "world/player_body.h"
#include "fake_hand.h"

using namespace f3;
bool openGameData(const EsmFile& esm, const std::string& dir, GameData& gd, std::string* err);  // tools/f3info.cpp

namespace {

constexpr float kDeg = 57.2957795f;

bool openData(const std::string& dir, EsmFile& esm, GameData& gd) {  // con los DLC
    std::string err;
    if (loadGame(esm, dir, &err) && openGameData(esm, dir, gd, &err)) return true;
    std::fprintf(stderr, "error: %s\n", err.c_str());
    return false;
}

float dot3(const float* a, const float* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
void cross3(const float* a, const float* b, float* o) {
    const float t[3] = {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
    std::memcpy(o, t, sizeof(t));
}
void norm3(float* a) {
    const float l = std::sqrt(dot3(a, a));
    for (int i = 0; i < 3 && l > 1e-6f; ++i) a[i] /= l;
}

// Los huesos del esqueleto van a lo largo de su eje X. Doblar: giro hacia la palma alrededor del eje de los nudillos
void printAngles(const NifModel& skel, const std::vector<NifXform>& w, const char* title) {
    std::printf("%s\n", title);
    for (int h = 0; h < 2; ++h) {
        const std::string b = std::string("Bip01 ") + (h ? "R " : "L ");
        const int hand = skel.findNode(b + "Hand"), i1 = skel.findNode(b + "Finger1"), i4 = skel.findNode(b + "Finger4");
        if (hand < 0 || i1 < 0 || i4 < 0) { std::printf("  sin huesos de la mano\n"); return; }
        const auto xAxis = [&](int n, float* o) { for (int k = 0; k < 3; ++k) o[k] = w[size_t(n)].r[k * 3]; norm3(o); };
        float hx[3], ax[3];
        xAxis(hand, hx);
        for (int k = 0; k < 3; ++k) ax[k] = (w[size_t(i1)].t[k] - w[size_t(i4)].t[k]) * (h ? 1.0f : -1.0f);
        const float d = dot3(ax, hx);
        for (int k = 0; k < 3; ++k) ax[k] -= hx[k] * d;
        norm3(ax);
        std::printf("  %s:", h ? "der" : "izq");
        for (int f = 0; f <= 4; ++f) {
            float prev[3];
            std::memcpy(prev, hx, sizeof(prev));
            float total = 0;
            std::printf(" %s", f == 0 ? "pulgar" : f == 1 ? "índice" : f == 2 ? "corazón" : f == 3 ? "anular" : "meñique");
            for (int s = 0; s < 3; ++s) {
                const int n = skel.findNode(b + (f ? "Finger" + std::to_string(f) : std::string("Thumb1")) + (s ? std::to_string(s) : ""));
                if (n < 0) { std::printf(" ?"); continue; }
                float x[3], c[3];
                xAxis(n, x);
                cross3(prev, x, c);
                float a;
                if (f) a = std::atan2(dot3(c, ax), dot3(prev, x) - dot3(prev, ax) * dot3(x, ax));
                else a = std::acos(std::clamp(dot3(prev, x), -1.0f, 1.0f));  // el pulgar dobla en otro plano: el ángulo sin más
                std::printf("%s%.0f", s ? "/" : " ", a * kDeg);
                total += a;
                if (s == 2 && f) std::printf(" =%.0f (se abre %.0f)", total * kDeg, std::asin(std::clamp(dot3(x, ax), -1.0f, 1.0f)) * kDeg);
                std::memcpy(prev, x, sizeof(prev));
            }
            std::printf(f < 4 ? " |" : "\n");
        }
    }
}

// Ángulo entre rotaciones y eje del giro que lleva de la a a la b
void turnBetween(const float* a, const float* b, float* axis, float& deg) {
    float d[9];
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) d[i * 3 + j] = b[i * 3] * a[j * 3] + b[i * 3 + 1] * a[j * 3 + 1] + b[i * 3 + 2] * a[j * 3 + 2];
    axis[0] = d[7] - d[5], axis[1] = d[2] - d[6], axis[2] = d[3] - d[1];
    deg = std::atan2(std::sqrt(dot3(axis, axis)), d[0] + d[4] + d[8] - 1) * kDeg;
    norm3(axis);
}

// Bisagra de cada falange: lo que gira respecto a la de antes desde la postura 'open' hasta la 'shut', y cuánto se aparta su
// eje de la línea de los nudillos (0: dobla paralelo a la mano). side: + se inclina hacia la punta de los dedos; out: + se
// sale del plano de la palma. Solo cuenta si gira más de 5 grados. Devuelve lo que más se aparta.
float printHinges(const NifModel& skel, const std::vector<NifXform>& open, const std::vector<NifXform>& shut, const char* title,
                  int from = 0) {
    std::printf("%s\n", title);
    float worst = 0;
    for (int h = from; h < 2; ++h) {
        const std::string b = std::string("Bip01 ") + (h ? "R " : "L ");
        const int hand = skel.findNode(b + "Hand"), i1 = skel.findNode(b + "Finger1"), i4 = skel.findNode(b + "Finger4");
        if (hand < 0 || i1 < 0 || i4 < 0) return worst;
        // Ejes de la mano abierta, en el mundo de 'open': dedos (X del hueso), nudillos y normal de la palma
        float hx[3], ax[3], nn[3];
        for (int k = 0; k < 3; ++k) hx[k] = open[size_t(hand)].r[k * 3], ax[k] = (open[size_t(i1)].t[k] - open[size_t(i4)].t[k]) * (h ? 1.0f : -1.0f);
        norm3(hx);
        const float d = dot3(ax, hx);
        for (int k = 0; k < 3; ++k) ax[k] -= hx[k] * d;
        norm3(ax);
        cross3(ax, hx, nn);
        std::printf("  %s:", h ? "der" : "izq");
        for (int f = 1; f <= 4; ++f) {
            std::printf(" %s", f == 1 ? "índice" : f == 2 ? "corazón" : f == 3 ? "anular" : "meñique");
            for (int s = 0; s < 3; ++s) {
                const int n = skel.findNode(b + "Finger" + std::to_string(f) + (s ? std::to_string(s) : ""));
                const int p = n >= 0 ? skel.nodes[size_t(n)].parent : -1;
                if (p < 0) { std::printf(" ?"); continue; }
                const NifXform a = open[size_t(p)].inverse() * open[size_t(n)], c = shut[size_t(p)].inverse() * shut[size_t(n)];
                float k[3], w[3], deg;
                turnBetween(a.r, c.r, k, deg);
                open[size_t(p)].applyDir(k, w);
                norm3(w);
                if (deg < 5) { std::printf("%s%.0f(-)", s ? "/" : " ", deg); continue; }
                const float off = std::acos(std::clamp(dot3(w, ax), -1.0f, 1.0f)) * kDeg;
                worst = std::max(worst, off);
                std::printf("%s%.0f(%.0f: %+.0f %+.0f)", s ? "/" : " ", deg, off, std::asin(std::clamp(dot3(w, hx), -1.0f, 1.0f)) * kDeg,
                            std::asin(std::clamp(dot3(w, nn), -1.0f, 1.0f)) * kDeg);
            }
            std::printf(f < 4 ? " |" : "\n");
        }
    }
    return worst;
}

// Lo que mandan los mandos en cada caso, como en android/main.cpp
struct Fingers { const char* name; float index, grip, thumb; };
const Fingers kFingers[] = {{"abierta", 0, 0.15f, 0}, {"toca", 0.35f, 0.15f, 1}, {"medio", 0.5f, 0.575f, 0.5f},
                            {"agarra", 0, 1, 1}, {"puno", 1, 1, 1}, {"apoya", 0.35f, 0.575f, 1}, {"apoya_agarra", 0.35f, 1, 1},
                            // Solo números: el dedo apoyado en el gatillo y el grip a medias, como en la mano de verdad
                            {"0,35 y 0,3", 0.35f, 0.3f, 0}, {"0,35 y 0,5", 0.35f, 0.5f, 1}, {"0,35 y 0,8", 0.35f, 0.8f, 0},
                            {"0,35 y 0,15 sin pulgar", 0.35f, 0.15f, 0}};
constexpr int kFingerPhotos = 7;

// Ejes del agarre en el mundo (columnas X, Y, Z) con los dedos hacia fwd y el pulgar hacia up
void gripAxes(const float* fwd, const float* up, float* r) {
    float z[3] = {-fwd[0], -fwd[1], -fwd[2]}, x[3], y[3];
    cross3(up, z, x);
    norm3(x);
    cross3(z, x, y);
    for (int k = 0; k < 3; ++k) r[k * 3] = x[k], r[k * 3 + 1] = y[k], r[k * 3 + 2] = z[k];
}

struct Scene {
    CellScene sc;
    std::vector<Image> imgs;
};

void buildScene(const PlayerBody& body, const std::vector<NifXform>& world, bool armed, const GameData& gd,
                std::map<std::string, Image>& cache, Scene& out) {
    NifModel posed;
    std::vector<NifXform> pal;
    std::vector<int> tex;
    for (size_t i = 0; i < body.model.shapes.size(); ++i) {
        if (!body.visible[i]) continue;
        NifShape sh = body.model.shapes[i];
        skinPalette(sh.skin, world, pal);
        const size_t nv = sh.rawPositions.size() / 3;
        sh.positions.assign(nv * 3, 0.0f);
        const bool normals = sh.rawNormals.size() == nv * 3;
        if (normals) sh.normals.assign(nv * 3, 0.0f);
        for (size_t v = 0; v < nv; ++v) {
            float tw = 0;
            for (size_t k = 0; k < 4; ++k) tw += std::max(0.0f, sh.skin.vWeight[v * 4 + k]);
            for (size_t k = 0; k < 4; ++k) {
                const float w = std::max(0.0f, sh.skin.vWeight[v * 4 + k]) / (tw > 0 ? tw : 1);
                if (w <= 0) continue;
                const NifXform& m = pal[sh.skin.vBone[v * 4 + k]];
                float o[3];
                m.apply(&sh.rawPositions[v * 3], o);
                for (size_t q = 0; q < 3; ++q) sh.positions[v * 3 + q] += w * o[q];
                if (!normals) continue;
                m.applyDir(&sh.rawNormals[v * 3], o);
                for (size_t q = 0; q < 3; ++q) sh.normals[v * 3 + q] += w * o[q];
            }
            if (normals) norm3(&sh.normals[v * 3]);
        }
        posed.shapes.push_back(std::move(sh));
        tex.push_back(body.shapeTexture[i]);
    }
    if (armed) {
        const NifXform& wx = world[size_t(body.weaponBone)];
        for (size_t i = 0; i < body.weapon.shapes.size(); ++i) {
            NifShape sh = body.weapon.shapes[i];
            float o[3];
            for (size_t v = 0; v + 2 < sh.positions.size(); v += 3) wx.apply(&sh.positions[v], o), std::memcpy(&sh.positions[v], o, sizeof(o));
            for (size_t v = 0; v + 2 < sh.normals.size(); v += 3) wx.applyDir(&sh.normals[v], o), std::memcpy(&sh.normals[v], o, sizeof(o));
            sh.skinned = false;
            posed.shapes.push_back(std::move(sh));
            tex.push_back(body.weaponTexture[i]);
        }
    }
    out.sc.models.push_back(std::move(posed));
    out.sc.shapeTexture.push_back(tex);
    out.sc.modelRig.push_back(-1);
    out.sc.textures = body.textures;
    Placement p;
    p.model = 0;
    std::memset(p.m, 0, sizeof(p.m));
    p.m[0] = p.m[5] = p.m[10] = p.m[15] = 1;
    p.center[2] = 80;
    p.radius = 150;
    out.sc.placements.push_back(p);
    for (float& a : out.sc.ambient) a = 0.5f;
    for (float& a : out.sc.directional) a = 0.6f;
    out.sc.directionalDir[0] = -0.4f, out.sc.directionalDir[1] = -0.5f, out.sc.directionalDir[2] = 0.75f;
    std::vector<uint8_t> buf;
    for (const std::string& t : out.sc.textures) {
        auto it = cache.find(t);
        if (it == cache.end()) {
            it = cache.emplace(t, Image()).first;
            if (gd.read(t, buf)) decodeDds(buf.data(), buf.size(), it->second, 1024);
        }
        out.imgs.push_back(it->second);
    }
}

// Un estimulante en cada mano, donde lo pintan las gafas
void addStimpaks(const PlayerBody& body, const std::vector<NifXform>& world, const GameData& gd, Scene& out) {
    std::vector<uint8_t> buf;
    NifModel m;
    if (!gd.read("meshes\\clutter\\health\\stimpak01.nif", buf) || !loadNif(buf.data(), buf.size(), m, nullptr)) return;
    std::vector<int> tex;
    for (const NifShape& sh : m.shapes) {
        std::string t = BsaArchive::normalize(sh.diffuse);
        if (t.rfind("textures\\", 0) != 0) t = "textures\\" + t;
        tex.push_back(int(out.sc.textures.size()));
        out.sc.textures.push_back(t);
        out.imgs.emplace_back();
        if (gd.read(t, buf)) decodeDds(buf.data(), buf.size(), out.imgs.back(), 1024);
    }
    for (int h = 0; h < 2; ++h) {
        Placement p = out.sc.placements[0];
        p.model = int(out.sc.models.size());
        const NifXform& hand = world[size_t(body.hand[h])];
        stimpakPlace(body, h, hand, p.m);
        // Hacia dónde va la aguja (la -Z del modelo): del índice al meñique es +1
        const float needle[3] = {-p.m[8], -p.m[9], -p.m[10]};
        float side[3], palm[3], d[3];
        for (int k = 0; k < 3; ++k) side[k] = world[size_t(body.fingers[h][3][0])].t[k] - world[size_t(body.fingers[h][0][0])].t[k];
        norm3(side);
        hand.apply(body.palm[h], palm);
        for (int k = 0; k < 3; ++k) d[k] = p.m[12 + k] - palm[k];
        const float along = dot3(d, needle);
        for (int k = 0; k < 3; ++k) d[k] -= needle[k] * along;
        std::printf("estimulante %s: aguja hacia el meñique %.2f; su eje, a %.1f u del centro de la palma; su centro, %.1f u hacia la aguja\n",
                    h ? "der" : "izq", dot3(needle, side), std::sqrt(dot3(d, d)), along);
        out.sc.models.push_back(m);
        out.sc.modelRig.push_back(-1);
        out.sc.shapeTexture.push_back(tex);
        out.sc.placements.push_back(p);
    }
}

void look(PreviewCamera& c, const float* from, const float* to, float fov) {
    std::memcpy(c.pos, from, sizeof(c.pos));
    const float d[3] = {to[0] - from[0], to[1] - from[1], to[2] - from[2]};
    c.heading = std::atan2(d[0], d[1]);
    c.pitch = std::atan2(d[2], std::hypot(d[0], d[1]));
    c.fovDeg = fov;
    c.exposure = 2.6f;  // de cerca y sin escenario, que se vean los nudillos
}

// Cuánto se aparta cada falange del juego de la de verdad, y la foto de las dos manos
int realPhotos(const GameData& gd, PlayerBody& body, const std::string& out) {
    std::map<std::string, Image> cache;
    float worst = 0;
    for (const FakePose& f : kFakePoses) {
        BodyPoseInput in;
        in.eye[0] = in.eye[1] = 0, in.eye[2] = 120, in.headYaw = 0, in.feetZ = 0;
        HandShape shape[2];
        for (int h = 0; h < 2; ++h) {
            const TrackedHand t = fakeHand(h, f);
            if (!handShape(t, shape[h])) { std::printf("%s: sin forma\n", f.name); return 1; }
            in.hand[h] = in.real[h] = true;
            // De la sala (y arriba, -z adelante) al juego (z arriba, y adelante)
            const auto turn = [](const float* v, float* o) { o[0] = v[0], o[1] = -v[2], o[2] = v[1]; };
            for (int c = 0; c < 3; ++c) {
                const float v[3] = {shape[h].rot[c], shape[h].rot[3 + c], shape[h].rot[6 + c]};
                float w[3];
                turn(v, w);
                for (int k = 0; k < 3; ++k) in.handRot[h][k * 3 + c] = w[k];
            }
            in.handPos[h][0] = h ? 9.0f : -9.0f, in.handPos[h][1] = 30, in.handPos[h][2] = 104;
            std::memcpy(in.realDir[h], shape[h].dir, sizeof in.realDir[h]);
            std::memcpy(in.realHinge[h], shape[h].hinge, sizeof in.realHinge[h]);
        }
        BodyPoseState st;
        std::vector<NifXform> world;
        posePlayerBody(body, st, in, 0, world);
        float off = 0;
        for (int h = 0; h < 2; ++h) {
            const TrackedHand t = fakeHand(h, f);
            for (int d = 0; d < 5; ++d)
                for (int s = 0; s < 3; ++s) {
                    const int a = (d == 4 ? kThumb0 : kIndex1 + d * 5) + s, n = d == 4 ? body.thumbs[h][s] : body.fingers[h][d][s];
                    if (n < 0) continue;
                    float v[3] = {t.pos[a + 1][0] - t.pos[a][0], -(t.pos[a + 1][2] - t.pos[a][2]), t.pos[a + 1][1] - t.pos[a][1]}, x[3];
                    norm3(v);
                    for (int k = 0; k < 3; ++k) x[k] = world[size_t(n)].r[k * 3];
                    norm3(x);
                    off = std::max(off, std::acos(std::clamp(dot3(v, x), -1.0f, 1.0f)) * kDeg);
                }
        }
        worst = std::max(worst, off);
        // Y en las gafas de un amigo, por los paquetes
        const float straight[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
        const f3net::Pose sent = friendPoseOf(in, straight, 1, true);
        const auto a = f3net::packPose(5, 1, sent), b = f3net::packHands(5, sent);
        f3net::Pose got = f3net::unpack(a.data(), a.size()).pose;
        const f3net::Packet hands = f3net::unpack(b.data(), b.size());
        for (int h = 0; h < 2; ++h) got.fingers[h] = hands.pose.fingers[h];
        BodyPoseState st2;
        std::vector<NifXform> theirs;
        posePlayerBody(body, st2, bodyInputOf(got), 0, theirs);
        float away = 0;
        for (int h = 0; h < 2; ++h)
            for (int d = 0; d < 5; ++d)
                for (int s = 0; s < 3; ++s) {
                    const int n = d == 4 ? body.thumbs[h][s] : body.fingers[h][d][s];
                    if (n < 0) continue;
                    float x[3], y[3];
                    for (int k = 0; k < 3; ++k) x[k] = world[size_t(n)].r[k * 3], y[k] = theirs[size_t(n)].r[k * 3];
                    norm3(x), norm3(y);
                    away = std::max(away, std::acos(std::clamp(dot3(x, y), -1.0f, 1.0f)) * kDeg);
                }
        std::printf("%-8s y en las gafas del amigo: %.1f grados\n", f.name, away);
        if (away > 1.5f) worst = 99;
        std::printf("%-8s la falange que más se aparta de la de verdad: %.1f grados; dedos %.2f %.2f %.2f %.2f, pulgar %.2f\n", f.name, off,
                    shape[1].curl[0], shape[1].curl[1], shape[1].curl[2], shape[1].curl[3], shape[1].curl[4]);
        Scene s;
        buildScene(body, world, false, gd, cache, s);
        for (int side = 0; side < 2; ++side) {
            PreviewCamera c;
            const float eye[3] = {side ? 45.0f : 0.0f, side ? 34.0f : 6.0f, side ? 108.0f : 128.0f}, at[3] = {0, 34, 102};
            look(c, eye, at, 50);
            renderPreview(s.sc, s.imgs, c, 640, 420, out + "_" + f.name + (side ? "_lado.png" : ".png"));
        }
    }
    printAngles(*body.rig.skeleton, [&] { std::vector<NifXform> w; poseSkeleton(*body.rig.skeleton, {}, w); return w; }(), "reposo");
    std::printf("%s\n", worst < 1 ? "TODO BIEN" : "MAL");
    return worst < 1 ? 0 : 1;
}

int photos(const EsmFile& esm, const GameData& gd, PlayerBody& body, const std::string& out, const std::vector<std::string>& weapons) {
    std::map<std::string, Image> cache;
    FILE* bones = std::fopen((out + "_huesos.txt").c_str(), "w");
    if (!bones) { std::fprintf(stderr, "no se puede escribir %s\n", out.c_str()); return 1; }
    // Vistas: hacia dónde van los dedos y el pulgar de la mano derecha (la izquierda, en espejo)
    struct View { const char* name; float fwd[3], up[3]; };
    const View views[] = {{"palma", {-0.95f, 0.3f, 0.1f}, {0, 0, 1}},  // cruzada delante, con la palma hacia los ojos
                          {"dorso", {-0.1f, 0.5f, 0.85f}, {-1, 0, 0}},  // palma hacia abajo
                          {"lado", {0, 1, 0.3f}, {0, -0.3f, 1}}};       // pulgar arriba; la cámara va por el lado del pulgar
    const auto shoot = [&](const std::string& weapon, const Fingers& f, const View& v, int from) {
        BodyPoseInput in;
        in.eye[0] = in.eye[1] = 0, in.eye[2] = 120, in.headYaw = 0, in.feetZ = 0;
        for (int h = 0; h < 2; ++h) {
            const float m = h ? 1.0f : -1.0f;
            const float fw[3] = {v.fwd[0] * m, v.fwd[1], v.fwd[2]}, up[3] = {v.up[0] * m, v.up[1], v.up[2]};
            in.hand[h] = true;
            in.handPos[h][0] = 13 * m, in.handPos[h][1] = 32, in.handPos[h][2] = 100;
            gripAxes(fw, up, in.handRot[h]);
            in.index[h] = f.index, in.grip[h] = f.grip, in.thumb[h] = f.thumb;
            // Con arma se mira la derecha: la izquierda, siempre en puño
            if (h == 0 && !weapon.empty()) in.index[h] = in.grip[h] = in.thumb[h] = 1;
        }
        const bool stim = weapon == "Stimpak";
        in.weaponDrawn = !weapon.empty() && !stim;
        if (stim) in.index[0] = in.index[1] = f.index, in.stim = 0;
        BodyPoseState st;
        std::vector<NifXform> world;
        posePlayerBody(body, st, in, 0, world);
        if (in.stim == 0) {  // la otra mano, con la misma cuenta
            std::vector<NifXform> right;
            BodyPoseState s2;
            in.stim = 1;
            posePlayerBody(body, s2, in, 0, right);
            for (size_t i = 0; i < world.size(); ++i)
                for (int n = int(i); n >= 0; n = body.rig.skeleton->nodes[size_t(n)].parent)
                    if (n == body.upper[1]) { world[i] = right[i]; break; }
        }
        const std::string tag = (weapon.empty() ? "vacia" : weapon) + "_" + f.name + "_" + v.name;
        const auto dump = [&](int n) {
            if (n < 0) return;
            const NifXform& x = world[size_t(n)];
            std::fprintf(bones, "%s %s", tag.c_str(), body.rig.skeleton->nodes[size_t(n)].name.c_str());
            for (float k : x.r) std::fprintf(bones, " %.5f", k);
            for (float k : x.t) std::fprintf(bones, " %.4f", k);
            std::fprintf(bones, "\n");
        };
        for (int h = from; h < 2; ++h) {
            dump(body.hand[h]);
            for (const auto& fi : body.fingers[h]) for (int n : fi) dump(n);
            for (int n : body.thumbs[h]) dump(n);
        }
        if (in.weaponDrawn) {
            dump(body.weaponBone);
            float p[4][3];  // de dónde sale y hacia dónde va el tiro o el golpe
            weaponPoints(body, st.weaponStill, p[0], p[1], p[2], p[3]);
            const char* const names[4] = {"boca", "apunta", "agarre", "punta"};
            for (int i = 0; i < 4; ++i) std::fprintf(bones, "%s %s %.5f %.5f %.5f\n", tag.c_str(), names[i], p[i][0], p[i][1], p[i][2]);
        }
        Scene s;
        buildScene(body, world, in.weaponDrawn, gd, cache, s);
        if (stim) addStimpaks(body, world, gd, s);
        for (int h = from; h < 2; ++h) {
            PreviewCamera c;
            const float* hp = in.handPos[h];
            float at[3] = {hp[0] + (h ? 2.0f : -2.0f) * v.fwd[0], hp[1] + 2 * v.fwd[1], hp[2]};
            float eye[3] = {in.eye[0], in.eye[1], in.eye[2]};
            if (!std::strcmp(v.name, "lado")) eye[0] = hp[0] - (h ? 35.0f : -35.0f), eye[1] = hp[1], eye[2] = hp[2] + 8;
            look(c, eye, at, weapon.empty() ? 34.0f : 55.0f);
            renderPreview(s.sc, s.imgs, c, 560, 560, out + "_" + tag + (h ? "_der.png" : "_izq.png"));
        }
    };
    if (weapons.empty())
        for (int i = 0; i < kFingerPhotos; ++i)
            for (const View& v : views) shoot("", kFingers[i], v, 0);
    int bad = 0;
    for (const std::string& w : weapons) {
        std::string err;
        if (w == "Stimpak") {
            for (const View& v : views) shoot(w, kFingers[4], v, 0);
            continue;
        }
        if (!loadPlayerWeapon(esm, gd, w, body, &err)) { std::printf("arma %s: %s\n", w.c_str(), err.c_str()); ++bad; continue; }
        for (const View& v : views) shoot(w, kFingers[0], v, 1);
        for (const View& v : views) shoot(w, kFingers[4], v, 1);
    }
    std::fclose(bones);
    return bad;
}

}  // namespace

int dedosCommand(int argc, char** argv) {
    if (argc < 4) return 2;
    const std::string mode = argv[3];
    if (mode != "angulos" && ((mode != "fotos" && mode != "reales") || argc < 5)) return 2;
    EsmFile esm;
    GameData gd;
    std::string err;
    if (!openData(argv[2], esm, gd)) return 1;
    PlayerBody body;
    if (!buildPlayerBody(esm, gd, body, &err)) { std::fprintf(stderr, "cuerpo: %s\n", err.c_str()); return 1; }
    if (!loadPlayerLocomotion(gd, body, &err)) std::printf("faltan animaciones: %s\n", err.c_str());
    if (mode == "reales") return realPhotos(gd, body, argv[4]);
    if (mode == "fotos") {
        std::vector<std::string> weapons;
        for (int i = 5; i < argc; ++i) weapons.push_back(argv[i]);
        return photos(esm, gd, body, argv[4], weapons);
    }
    std::vector<NifXform> w;
    poseSkeleton(*body.rig.skeleton, {}, w);
    printAngles(*body.rig.skeleton, w, "esqueleto sin animación (tercera persona)");
    // Cerrar poco a poco cada mando de 0 a 1: lo que más gira de golpe una falange (no puede dar saltos)
    for (int what = 0; what < 3; ++what) {
        BodyPoseInput in;
        in.eye[0] = in.eye[1] = 0, in.eye[2] = 120, in.headYaw = 0, in.feetZ = 0;
        const float fwd[3] = {0, 1, 0}, up[3] = {0, 0, 1};
        for (int h = 0; h < 2; ++h) {
            in.hand[h] = true;
            in.handPos[h][0] = h ? 13.0f : -13.0f, in.handPos[h][1] = 32, in.handPos[h][2] = 100;
            gripAxes(fwd, up, in.handRot[h]);
        }
        std::vector<NifXform> was;
        float worst = 0;
        for (int i = 0; i <= 200; ++i) {
            for (int h = 0; h < 2; ++h) {
                in.index[h] = what == 0 ? float(i) / 200 : 0;
                in.grip[h] = what == 1 ? float(i) / 200 : 0.15f;
                in.thumb[h] = what == 2 ? float(i) / 200 : 0;
            }
            BodyPoseState st;
            posePlayerBody(body, st, in, 0, w);
            const auto step = [&](int n) {
                if (n < 0 || was.empty()) return;
                float tr = 0;
                for (int k = 0; k < 9; ++k) tr += was[size_t(n)].r[k] * w[size_t(n)].r[k];
                worst = std::max(worst, std::acos(std::clamp((tr - 1) / 2, -1.0f, 1.0f)) * kDeg);
            };
            for (int h = 0; h < 2; ++h) {
                for (const auto& f : body.fingers[h]) for (int n : f) step(n);
                for (int n : body.thumbs[h]) step(n);
            }
            was = w;
        }
        std::printf("continuo, %s: como mucho %.2f grados por cada 0,005 del mando\n", what == 0 ? "gatillo" : what == 1 ? "agarre" : "pulgar", worst);
    }
    std::vector<NifXform> relaxed;
    float worst = 0;
    for (float crouch : {0.0f, 40.0f})
        for (const Fingers& f : kFingers) {
            BodyPoseInput in;
            in.eye[0] = in.eye[1] = 0, in.eye[2] = 120 - crouch, in.headYaw = 0, in.feetZ = 0;
            const float fwd[3] = {0, 1, 0}, up[3] = {0, 0, 1};
            if (&f == kFingers) relaxed.clear();
            for (int h = 0; h < 2; ++h) {
                in.hand[h] = true;
                in.handPos[h][0] = h ? 13.0f : -13.0f, in.handPos[h][1] = 32, in.handPos[h][2] = 100 - crouch;
                gripAxes(fwd, up, in.handRot[h]);
                in.index[h] = f.index, in.grip[h] = f.grip, in.thumb[h] = f.thumb;
            }
            BodyPoseState st;
            posePlayerBody(body, st, in, 0, w);
            printAngles(*body.rig.skeleton, w, (std::string("VR ") + f.name + (crouch > 0 ? ", agachado" : ", de pie")).c_str());
            if (relaxed.empty()) relaxed = w;
            else worst = std::max(worst, printHinges(*body.rig.skeleton, relaxed, w, "  bisagras desde abierta: giro(se aparta de los nudillos)"));
        }
    std::printf("la bisagra que más se aparta de los nudillos: %.1f grados\n", worst);
    std::vector<uint8_t> bytes;
    NifModel first;
    if (gd.read("meshes\\characters\\_1stperson\\skeleton.nif", bytes) && loadNif(bytes.data(), bytes.size(), first, nullptr)) {
        poseSkeleton(first, {}, w);
        printAngles(first, w, "esqueleto sin animación (primera persona)");
    }
    for (int i = 4; i < argc; ++i) {
        KfAnim a;
        const std::string key = BsaArchive::normalize(argv[i]);
        if (!gd.read(key, bytes) || !loadKf(bytes.data(), bytes.size(), a, &err)) { std::printf("%s: no se pudo leer\n", argv[i]); continue; }
        const NifModel& skel = key.find("_1stperson") != std::string::npos ? first : *body.rig.skeleton;
        int n = 0;
        for (const KfTrack& t : a.tracks) n += t.node.find("finger") != std::string::npos || t.node.find("thumb") != std::string::npos;
        for (float t : {0.0f, 0.5f}) {
            if (t > 0 && a.duration < 0.1f) break;
            std::map<std::string, KfKey> pose;
            a.sample(a.duration * t, pose);
            poseSkeleton(skel, pose, w);
            printAngles(skel, w, (key + " (" + std::to_string(n) + " pistas de dedos), al " + std::to_string(int(t * 100)) + " %").c_str());
            // Desde la mano relajada del mismo esqueleto (la izquierda del reposo, en las dos: relaxed es la de VR abierta)
            if (&skel == body.rig.skeleton.get()) printHinges(skel, relaxed, w, "  bisagras desde abierta: giro(se aparta de los nudillos)");
        }
    }
    return 0;
}
