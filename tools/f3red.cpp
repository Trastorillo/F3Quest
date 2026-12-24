// Cooperativo, fase 1: pruebas de la red en el PC, sin gafas.
//   red prueba                      paquetes, movimiento con una wifi mala simulada y dos enlaces de verdad en este PC
//   red amigo [ip|-] [segundos]     hace de amigo: se une a las gafas de la red, anda en círculo a su lado y saluda
//   red foto <Data> <salida>        cómo se ve al otro (salida_*.png), con la postura pasada por los paquetes
//   red hueco <Data> <celda>...     dónde se aparta el segundo jugador al empezar en el mismo punto
//   red coste <Data>                lo que cuesta posar al otro en cada fotograma
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <random>
#include <string>
#include <thread>

#include "data/dds.h"
#include "data/game_files.h"
#include "net/link.h"
#include "preview.h"
#include "world/actor.h"
#include "world/cell.h"
#include "world/collision.h"
#include "world/friend_body.h"

using namespace f3;
using namespace f3net;

bool openGameData(const EsmFile& esm, const std::string& dir, GameData& gd, std::string* err);

namespace {

int failures = 0;
void check(bool ok, const std::string& what) {
    std::printf("  %s  %s\n", ok ? "bien" : "MAL ", what.c_str());
    failures += !ok;
}

double seconds() {
    static const auto t0 = std::chrono::steady_clock::now();
    return 100 + std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
}

void axes(const float fwd[3], const float up[3], float r[9]) {
    auto norm = [](float v[3]) { const float n = std::hypot(v[0], v[1], v[2]); for (int i = 0; i < 3; ++i) v[i] /= n; };
    float z[3] = {-fwd[0], -fwd[1], -fwd[2]};
    norm(z);
    float x[3] = {up[1] * z[2] - up[2] * z[1], up[2] * z[0] - up[0] * z[2], up[0] * z[1] - up[1] * z[0]};
    norm(x);
    const float y[3] = {z[1] * x[2] - z[2] * x[1], z[2] * x[0] - z[0] * x[2], z[0] * x[1] - z[1] * x[0]};
    for (int k = 0; k < 3; ++k) r[k * 3] = x[k], r[k * 3 + 1] = y[k], r[k * 3 + 2] = z[k];
}

// Alguien de pie en at, mirando a yaw (como BodyPoseInput::headYaw), que inclina la cabeza y tiene las manos en el sitio
// que se dice (derecha, adelante y arriba desde los ojos)
Pose person(const float at[3], float yaw, float pitch, float side, const float hands[2][3], bool wave) {
    BodyPoseInput in;
    in.eye[0] = at[0], in.eye[1] = at[1], in.eye[2] = at[2] + 120;
    in.feetZ = at[2], in.headYaw = yaw, in.scale = 1;
    const float f[2] = {-std::sin(yaw), std::cos(yaw)}, r[2] = {std::cos(yaw), std::sin(yaw)};
    for (int h = 0; h < 2; ++h) {
        in.hand[h] = true;
        for (int k = 0; k < 2; ++k) in.handPos[h][k] = in.eye[k] + r[k] * hands[h][0] + f[k] * hands[h][1];
        in.handPos[h][2] = in.eye[2] + hands[h][2];
        // La que saluda, con los dedos hacia arriba y la palma al frente; la otra, relajada
        const bool up = wave && h == 1;
        const float fw[3] = {up ? 0 : f[0], up ? 0 : f[1], up ? 1.0f : -0.3f}, th[3] = {up ? -r[0] : 0, up ? -r[1] : 0, up ? 0 : 1.0f};
        axes(fw, th, in.handRot[h]);
        in.index[h] = up ? 0 : 0.35f, in.grip[h] = 0.15f, in.thumb[h] = up ? 0 : 1.0f;
    }
    const float look[3] = {f[0] * std::cos(pitch), f[1] * std::cos(pitch), std::sin(pitch)};
    const float top[3] = {-f[0] * std::sin(pitch) + r[0] * side, -f[1] * std::sin(pitch) + r[1] * side, std::cos(pitch)};
    float head[9];
    axes(look, top, head);
    return friendPoseOf(in, head, 0x1234, true);
}

Pose person(const float at[3], float yaw) {
    const float hands[2][3] = {{-16, 14, -42}, {16, 14, -42}};
    return person(at, yaw, 0, 0, hands, false);
}

void testPackets() {
    std::puts("Paquetes");
    std::mt19937 rng(7);
    std::uniform_real_distribution<float> u(-1, 1);
    float worstPos = 0, worstTurn = 0;
    size_t size = 0;
    for (int i = 0; i < 20000; ++i) {
        const float at[3] = {u(rng) * 200000, u(rng) * 200000, u(rng) * 20000};
        const float hands[2][3] = {{u(rng) * 60, u(rng) * 60, u(rng) * 90}, {u(rng) * 60, u(rng) * 60, u(rng) * 90}};
        Pose p = person(at, u(rng) * 3.14f, u(rng) * 1.4f, u(rng), hands, i & 1);
        p.hand[0] = i % 5 != 0;
        p.vel[0] = u(rng) * 400, p.time = rng();
        const auto data = packPose(5, uint32_t(i), p);
        size = std::max(size, data.size());
        const Packet k = unpack(data.data(), data.size());
        if (k.kind != Kind::kPose || k.pose.time != p.time || k.seq != uint32_t(i) || k.pose.hand[0] != p.hand[0]) { check(false, "una postura no vuelve entera"); return; }
        for (int c = 0; c < 3; ++c) {
            worstPos = std::max(worstPos, std::fabs(k.pose.eye[c] - p.eye[c]));
            worstPos = std::max(worstPos, std::fabs(k.pose.handPos[1][c] - p.handPos[1][c]));
        }
        float a[9], b[9];
        matrixOf(k.pose.head, a), matrixOf(p.head, b);
        for (int c = 0; c < 9; ++c) worstTurn = std::max(worstTurn, std::fabs(a[c] - b[c]));
    }
    char line[160];
    std::snprintf(line, sizeof line, "ida y vuelta: error máximo %.3f unidades (%.2f mm) y %.3f grados; %zu bytes", worstPos, worstPos / 70 * 1000, worstTurn * 57.3f, size);
    check(worstPos < 0.05f && worstTurn < 0.001f && size < 110, line);
    // Matriz -> cuaternión -> matriz, con giros cualesquiera
    float worst = 0;
    for (int i = 0; i < 20000; ++i) {
        float q[4], r[9], q2[4], r2[9], n = 0;
        for (float& v : q) v = u(rng), n += v * v;
        if (n < 0.01f) continue;
        for (float& v : q) v /= std::sqrt(n);
        matrixOf(q, r), quatOf(r, q2), matrixOf(q2, r2);
        for (int c = 0; c < 9; ++c) worst = std::max(worst, std::fabs(r[c] - r2[c]));
    }
    check(worst < 1e-4f, "giros de matriz a cuaternión y vuelta");
    // Cortados, con bytes cambiados o al azar: nunca números imposibles
    const float at[3] = {100, 200, 300};
    const auto good = packPose(5, 1, person(at, 1));
    size_t cut = 0;
    for (size_t n = 0; n < good.size(); ++n) cut += unpack(good.data(), n).kind != Kind::kBad;
    check(cut == 0, "los cortados se tiran");
    auto longer = good;
    longer.push_back(0);
    check(unpack(longer.data(), longer.size()).kind == Kind::kBad, "si sobra algo se tira");
    long wild = 0, kept = 0;
    for (int i = 0; i < 400000; ++i) {
        auto d = i % 3 ? good : packHello(5, {1, 2, 3, 4, 5, "0.8"});
        for (int n = 1 + int(rng() % 6); n--;) d[4 + rng() % (d.size() - 4)] = uint8_t(rng());
        if (i % 7 == 0) d.resize(rng() % 300, uint8_t(rng()));
        const Packet k = unpack(d.data(), d.size());
        if (k.kind != Kind::kPose) continue;
        ++kept;
        const Pose& p = k.pose;
        for (float v : {p.eye[0], p.eye[1], p.eye[2], p.feetZ, p.scale, p.headYaw, p.vel[0], p.vel[1], p.run, p.handPos[0][0], p.handPos[1][2], p.head[0], p.head[3]})
            wild += !std::isfinite(v) || std::fabs(v) > 4.1e6f;
    }
    check(wild == 0 && kept > 0, "400.000 paquetes estropeados: ninguno trae números imposibles");
}

struct Net { const char* name; double delay, jitter, loss, copies; };

void testMotion(const Net& net) {
    // El otro anda en círculo (y a veces se para) con la wifi simulada; se compara lo que se pinta con lo que hizo
    std::mt19937 rng(3);
    std::uniform_real_distribution<double> u(0, 1);
    const auto truth = [](double t) {
        const double a = t * 0.9 + 0.3 * std::sin(t);
        const float at[3] = {float(5000 + 220 * std::cos(a)), float(-3000 + 220 * std::sin(a)), 50};
        const float hands[2][3] = {{-16, 14, -42}, {22, 16, float(8 + 10 * std::sin(t * 6))}};
        Pose p = person(at, float(a), float(0.3 * std::sin(t * 2)), 0, hands, true);
        const double va = 0.9 + 0.3 * std::cos(t);
        p.vel[0] = float(-220 * std::sin(a) * va), p.vel[1] = float(220 * std::cos(a) * va);
        return p;
    };
    struct Fly { double at; uint32_t seq; Pose p; };
    std::vector<Fly> fly;
    const uint32_t start = 0xFFFFFFFFu - 20000;  // el reloj del otro da la vuelta a mitad de la prueba
    uint32_t seq = 0xFFFFFFF0u;
    for (double t = 0; t < 60; t += 1.0 / kPoseHz) {
        Pose p = truth(t);
        p.time = start + uint32_t(t * 1000);
        ++seq;
        for (int n = 0; n < (u(rng) < net.copies ? 2 : 1); ++n)
            if (u(rng) >= net.loss) fly.push_back({t + net.delay + net.jitter * u(rng) * u(rng), seq, p});
    }
    std::sort(fly.begin(), fly.end(), [](const Fly& a, const Fly& b) { return a.at < b.at; });
    PoseTrack track;
    size_t next = 0;
    double worst = 0, sum = 0, step = 0;
    long n = 0;
    Pose was{};
    bool have = false;
    for (double t = 0; t < 59; t += 1.0 / 72) {
        for (; next < fly.size() && fly[next].at <= t; ++next) track.add(fly[next].seq, fly[next].p, 1000 + t);
        Pose p;
        if (!track.at(1000 + t, p) || t < 1) continue;
        // Respecto a donde estaba con el retraso de la red más el que se le pone
        const Pose real = truth(t - net.delay - PoseTrack::kDelay);
        const double e = std::hypot(p.eye[0] - real.eye[0], p.eye[1] - real.eye[1]);
        worst = std::max(worst, e), sum += e, ++n;
        if (have) step = std::max(step, double(std::hypot(p.eye[0] - was.eye[0], p.eye[1] - was.eye[1])) * 72);
        was = p, have = true;
    }
    char line[256];
    std::snprintf(line, sizeof line, "%s: se aparta de media %.1f cm y como mucho %.0f; lo más rápido que se le ve, %.0f u/s (anda a 264); perdidas %u de %u",
                  net.name, sum / double(n) / 70 * 100, worst / 70 * 100, step, track.missed(), track.received() + track.missed());
    check(sum / double(n) < 4 && worst < 45 && step < 1500, line);
}

struct Node {
    Link link;
    Pose pose;
    bool on = true;
    std::string said;
    bool open(const Link::Config& c) {
        link.log = [this](const std::string& s) { said += s + "\n"; };
        std::string err;
        const bool ok = link.open(c, &err);
        if (!ok) std::printf("  no se abre: %s\n", err.c_str());
        return ok;
    }
    void tick() { if (on) link.update(seconds(), &pose); }
};

template <class F> bool until(double limit, F done, std::initializer_list<Node*> nodes) {
    for (const double end = seconds() + limit; seconds() < end;) {
        for (Node* n : nodes) n->tick();
        if (done()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return done();
}

void testLinks() {
    std::puts("Dos enlaces de verdad en este PC");
    const float at[3] = {10, 20, 30}, bt[3] = {500, 20, 30};
    Node a, b;
    a.pose = person(at, 0), b.pose = person(bt, 1);
    Link::Config c;
    c.version = "prueba", c.data = 77, c.port = 0, c.broadcast = false;
    if (!a.open(c)) { check(false, "abrir la red"); return; }
    const std::string home = "127.0.0.1:" + std::to_string(a.link.port());
    c.address = home;
    if (!b.open(c)) { check(false, "abrir la red"); return; }
    const auto linked = [&] { return a.link.state() == Link::State::kLinked && b.link.state() == Link::State::kLinked; };
    const double t0 = seconds();
    const bool met = until(4, linked, {&a, &b});
    check(met, "se encuentran y se ven (" + std::to_string(int((seconds() - t0) * 1000)) + " ms)");
    until(2.5, [] { return false; }, {&a, &b});
    Pose p;
    check(a.link.friendPose(seconds(), p) && std::fabs(p.eye[0] - 500) < 0.1f, "la postura del otro llega bien");
    check(a.link.second() != b.link.second(), "solo uno de los dos se aparta al empezar");
    const Link::Stats s = a.link.stats();
    char line[160];
    std::snprintf(line, sizeof line, "%u posturas en 2,5 s, %u perdidas; ida y vuelta %.0f ms", s.poses, s.missed, a.link.rttMs());
    check(s.poses >= 60 && s.poses <= 90 && a.link.rttMs() >= 0 && a.link.rttMs() < 50, line);
    b.on = false;
    check(until(3, [&] { return a.link.state() == Link::State::kSilent; }, {&a, &b}), "el otro se quita las gafas: se nota");
    check(a.link.friendPose(seconds(), p), "y sigue a la vista, quieto");
    check(until(4, [&] { return !a.link.friendPose(seconds(), p); }, {&a, &b}), "a los 5 s deja de verse");
    b.on = true;
    check(until(3, linked, {&a, &b}), "se las pone: vuelve solo");
    // Un tercero no se mete
    Node third;
    third.pose = person(at, 0);
    third.open(c);
    until(1.5, [] { return false; }, {&a, &b, &third});
    check(linked() && third.link.state() == Link::State::kSearching, "un tercero no se cuela");
    third.link.close();
    b.link.close();
    check(until(1, [&] { return a.link.state() == Link::State::kSearching; }, {&a}), "al irse, se despide");
    check(b.open(c) && until(4, linked, {&a, &b}), "vuelve a abrir la app: se encuentran otra vez");
    b.link.close();
    // Se cierra de golpe (sin despedirse) y vuelve: es otro número
    Node crash;
    crash.pose = person(bt, 1);
    crash.open(c);
    until(4, [&] { return a.link.state() == Link::State::kLinked; }, {&a, &crash});
    crash.on = false;
    Node back;
    back.pose = person(bt, 1);
    back.open(c);
    check(until(6, [&] { return a.link.state() == Link::State::kLinked && back.link.state() == Link::State::kLinked; }, {&a, &back}), "se le cierra la app de golpe y vuelve a entrar");
    back.link.close();
    crash.link.close();
    until(1, [&] { return a.link.state() == Link::State::kSearching; }, {&a});
    c.data = 78;
    Node other;
    other.open(c);
    check(until(3, [&] { return a.link.state() == Link::State::kData && other.link.state() == Link::State::kData; }, {&a, &other}), "con otros datos del juego no se entra, y los dos lo saben");
    other.link.close();
    std::string err;
    c.address = "casa";
    const bool opened = other.link.open(c, &err);
    check(!opened, "una dirección mal escrita se dice: " + err);
}

int fakeFriend(const std::string& ip, double howLong) {
    Link link;
    link.log = [](const std::string& s) { std::printf("%s\n", s.c_str()); std::fflush(stdout); };
    Link::Config c;
    c.version = "f3info", c.address = ip == "-" ? "" : ip;
    std::string err;
    if (!link.open(c, &err)) { std::printf("%s\n", err.c_str()); return 1; }
    std::printf("este PC: %s, puerto %u. Buscando unas gafas en Tests > Co-op test...\n", link.myAddress().c_str(), link.port());
    std::fflush(stdout);
    float center[3] = {0, 0, 0};
    bool placed = false;
    double from = 0, said = 0;
    Pose mine;
    for (const double end = seconds() + howLong; seconds() < end;) {
        const double now = seconds();
        Pose theirs;
        if (link.friendPose(now, theirs) && theirs.place) {
            if (!placed || theirs.place != mine.place) {
                // Alrededor de donde está ahora quien lleva las gafas
                center[0] = theirs.eye[0], center[1] = theirs.eye[1], center[2] = theirs.feetZ;
                placed = true, from = now;
            }
            // Un rato anda en círculo y otro se para a saludar mirando al jugador
            const double t = now - from, turn = std::fmod(t, 12.0);
            const bool walks = turn < 8;
            const double angle = (std::floor(t / 12) * 8 + std::min(turn, 8.0)) * 0.9;
            const float at[3] = {center[0] + float(110 * std::cos(angle)), center[1] + float(110 * std::sin(angle)), center[2]};
            float hands[2][3] = {{-16, 12, -40}, {16, 12, -40}};
            float yaw = float(angle);  // hacia donde anda
            if (walks) hands[0][1] += float(8 * std::sin(t * 6)), hands[1][1] -= float(8 * std::sin(t * 6));
            else {
                yaw = std::atan2(-(theirs.eye[0] - at[0]), theirs.eye[1] - at[1]);
                hands[1][0] = 20 + float(7 * std::sin(t * 8)), hands[1][1] = 14, hands[1][2] = 4;
            }
            mine = person(at, yaw, walks ? 0 : float(0.25 * std::sin(t * 3)), 0, hands, !walks);
            mine.place = theirs.place;
            if (walks) mine.vel[0] = float(-99 * std::sin(angle)), mine.vel[1] = float(99 * std::cos(angle));
        }
        link.update(now, placed ? &mine : nullptr);
        // Hasta saber dónde está el otro no hay postura que enviar, pero él sí envía la suya
        if (now - said > 5) {
            said = now;
            const Link::Stats s = link.stats();
            static const char* const names[] = {"sin red", "buscando", "juntos", "callado", "otra versión", "otros datos"};
            std::printf("%s: %u posturas, %u perdidas, ida y vuelta %.0f ms, enviados %.1f kB, recibidos %.1f kB\n", names[int(link.state())], s.poses, s.missed,
                        link.rttMs(), double(s.sentBytes) / 1000, double(s.receivedBytes) / 1000);
            std::fflush(stdout);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(8));
    }
    return 0;
}

bool loadBody(const std::string& dir, EsmFile& esm, GameData& gd, PlayerBody& body) {
    std::string err;
    if (!loadGame(esm, dir, &err) || !openGameData(esm, dir, gd, &err) || !buildPlayerBody(esm, gd, body, &err)) {
        std::fprintf(stderr, "error: %s\n", err.c_str());
        return false;
    }
    if (!loadPlayerLocomotion(gd, body, &err)) std::printf("faltan animaciones: %s\n", err.c_str());
    if (!loadPlayerWeapon(esm, gd, "Weap10mmPistol", body, &err)) std::printf("arma: %s\n", err.c_str());
    return true;
}

int photos(const std::string& dir, const std::string& out) {
    EsmFile esm;
    GameData gd;
    PlayerBody body;
    if (!loadBody(dir, esm, gd, body)) return 1;
    std::vector<Image> images(body.textures.size());
    std::vector<uint8_t> buf;
    for (size_t i = 0; i < images.size(); ++i)
        if (gd.read(body.textures[i], buf)) decodeDds(buf.data(), buf.size(), images[i], 1024);
    struct Shot { const char* name; float yaw, pitch, side; float hands[2][3]; bool wave, armed; float eyeDrop, vel; };
    const Shot shots[] = {{"quieto", 0, 0, 0, {{-16, 12, -42}, {16, 12, -42}}, false, false, 0, 0},
                          {"saluda", 0, 0, 0.2f, {{-16, 12, -42}, {24, 14, 6}}, true, false, 0, 0},
                          {"abajo", 0, -0.8f, 0, {{-14, 20, -30}, {14, 20, -30}}, false, false, 0, 0},
                          {"arriba", 0, 0.7f, 0, {{-14, 20, -30}, {14, 20, -30}}, false, false, 0, 0},
                          {"lado", 0.55f, 0, 0, {{-14, 20, -30}, {14, 20, -30}}, false, false, 0, 0},
                          {"arma", 0, 0, 0, {{-10, 22, -28}, {8, 32, -10}}, false, true, 0, 0},
                          {"agachado", 0, 0, 0, {{-14, 20, -30}, {14, 20, -30}}, false, false, 42, 0},
                          {"anda", 0, 0, 0, {{-16, 20, -40}, {16, 4, -40}}, false, false, 0, 100}};
    int bad = 0;
    for (const Shot& s : shots) {
        const float at[3] = {0, 0, 0};
        Pose p = person(at, s.yaw, s.pitch, s.side, s.hands, s.wave);
        p.eye[2] -= s.eyeDrop;
        for (auto& h : p.handPos) h[2] -= s.eyeDrop;
        p.armed = s.armed, p.vel[1] = s.vel;
        const auto data = packPose(1, 1, p);
        const Packet k = unpack(data.data(), data.size());
        if (k.kind != Kind::kPose) return 1;
        BodyPoseInput in = bodyInputOf(k.pose);
        BodyPoseState st;
        std::vector<NifXform> world, pal;
        // El cuerpo mira al frente antes de girar la cabeza; y unos fotogramas para que se agache o eche a andar
        in.headYaw = 0, in.dt = 1.0f / 72;
        for (int i = 0; i < 60; ++i) {
            if (i == 1) in.headYaw = k.pose.headYaw;
            posePlayerBody(body, st, in, float(i) / 72, world);
        }
        poseFriendHead(body, st, k.pose, world);
        CellScene sc;
        NifModel posed;
        std::vector<int> tex;
        for (size_t i = 0; i < body.model.shapes.size(); ++i) {
            if (!body.visible[i] && !body.headShape[i]) continue;
            NifShape sh = body.model.shapes[i];
            skinPalette(sh.skin, world, pal);
            const size_t nv = sh.rawPositions.size() / 3;
            const bool normals = sh.rawNormals.size() == nv * 3;
            sh.positions.assign(nv * 3, 0);
            if (normals) sh.normals.assign(nv * 3, 0);
            for (size_t v = 0; v < nv; ++v)
                for (size_t b = 0; b < 4; ++b) {
                    const float w = sh.skin.vWeight[v * 4 + b];
                    if (w <= 0) continue;
                    float o[3];
                    pal[sh.skin.vBone[v * 4 + b]].apply(&sh.rawPositions[v * 3], o);
                    for (size_t q = 0; q < 3; ++q) sh.positions[v * 3 + q] += w * o[q];
                    if (!normals) continue;
                    pal[sh.skin.vBone[v * 4 + b]].applyDir(&sh.rawNormals[v * 3], o);
                    for (size_t q = 0; q < 3; ++q) sh.normals[v * 3 + q] += w * o[q];
                }
            sh.skinned = false;
            posed.shapes.push_back(std::move(sh)), tex.push_back(body.shapeTexture[i]);
        }
        if (s.armed)
            for (size_t i = 0; i < body.weapon.shapes.size(); ++i) {
                NifShape sh = body.weapon.shapes[i];
                float o[3];
                const NifXform& w = world[size_t(body.weaponBone)];
                for (size_t v = 0; v + 2 < sh.positions.size(); v += 3) w.apply(&sh.positions[v], o), std::memcpy(&sh.positions[v], o, sizeof o);
                for (size_t v = 0; v + 2 < sh.normals.size(); v += 3) w.applyDir(&sh.normals[v], o), std::memcpy(&sh.normals[v], o, sizeof o);
                posed.shapes.push_back(std::move(sh)), tex.push_back(body.weaponTexture[i]);
            }
        sc.models.push_back(std::move(posed));
        sc.shapeTexture.push_back(tex);
        sc.modelRig.push_back(-1);
        sc.textures = body.textures;
        Placement pl;
        pl.model = 0;
        std::memset(pl.m, 0, sizeof pl.m);
        pl.m[0] = pl.m[5] = pl.m[10] = pl.m[15] = 1;
        pl.center[2] = 60, pl.radius = 150;
        sc.placements.push_back(pl);
        for (float& a : sc.ambient) a = 0.5f;
        for (float& a : sc.directional) a = 0.6f;
        sc.directionalDir[0] = -0.4f, sc.directionalDir[1] = 0.6f, sc.directionalDir[2] = 0.7f;
        for (int view = 0; view < 2; ++view) {
            PreviewCamera cam;
            const float eye[2][3] = {{70, 150, 110}, {-45, 55, 122 - s.eyeDrop}}, to[2][3] = {{0, 0, 62}, {0, 0, 110 - s.eyeDrop}};
            std::memcpy(cam.pos, eye[view], sizeof cam.pos);
            const float d[3] = {to[view][0] - eye[view][0], to[view][1] - eye[view][1], to[view][2] - eye[view][2]};
            cam.heading = std::atan2(d[0], d[1]), cam.pitch = std::atan2(d[2], std::hypot(d[0], d[1]));
            cam.fovDeg = 52, cam.exposure = 2;
            bad += !renderPreview(sc, images, cam, 420, 560, out + "_" + s.name + (view ? "_cara.png" : ".png"));
        }
    }
    return bad;
}

int room(const std::string& dir, int n, char** cells) {
    EsmFile esm;
    GameData gd;
    std::string err;
    if (!loadGame(esm, dir, &err) || !openGameData(esm, dir, gd, &err)) { std::printf("%s\n", err.c_str()); return 1; }
    for (int i = 0; i < n; ++i) {
        CellScene sc;
        if (!buildCell(esm, gd, cells[i], sc, &err)) { std::printf("%s: %s\n", cells[i], err.c_str()); return 1; }
        CollisionWorld col;
        col.build(sc);
        float from[3], to[3], z;
        std::memcpy(from, sc.spawn, sizeof from);
        if (col.groundHeight(from[0], from[1], from[2] + 64, from[2] - 512, z)) from[2] = z;
        if (stepAside([&](float* p, float x, float y, float& vz, float t) { return col.move(p, x, y, vz, t); }, from, to))
            std::printf("%s: a %.0f unidades, %+.0f de altura\n", cells[i], std::hypot(to[0] - from[0], to[1] - from[1]), to[2] - from[2]);
        else std::printf("%s: no cabe, se quedan juntos\n", cells[i]);
    }
    return 0;
}

int cost(const std::string& dir) {
    EsmFile esm;
    GameData gd;
    PlayerBody body;
    if (!loadBody(dir, esm, gd, body)) return 1;
    size_t tris = 0, draws = 0;
    for (size_t i = 0; i < body.model.shapes.size(); ++i)
        if (body.visible[i] || body.headShape[i]) tris += body.model.shapes[i].indices.size() / 3, ++draws;
    const float at[3] = {0, 0, 0};
    const Pose p = person(at, 0);
    BodyPoseState st;
    std::vector<NifXform> world, pal;
    BodyPoseInput in = bodyInputOf(p);
    in.dt = 1.0f / 72, in.vel[1] = 100;
    const int n = 2000;
    const double t0 = seconds();
    for (int i = 0; i < n; ++i) {
        posePlayerBody(body, st, in, float(i) / 72, world);
        poseFriendHead(body, st, p, world);
        for (size_t k = 0; k < body.model.shapes.size(); ++k)
            if (body.visible[k] || body.headShape[k]) skinPalette(body.model.shapes[k].skin, world, pal);
    }
    std::printf("el otro jugador: %zu piezas, %zu triángulos; posarlo, %.3f ms en este PC\n", draws, tris, (seconds() - t0) * 1000 / n);
    return 0;
}

}  // namespace

int redCommand(int argc, char** argv) {
    const std::string mode = argc > 2 ? argv[2] : "";
    if (mode == "amigo") return fakeFriend(argc > 3 ? argv[3] : "-", argc > 4 ? std::atof(argv[4]) : 600);
    if (mode == "foto" && argc > 4) return photos(argv[3], argv[4]);
    if (mode == "hueco" && argc > 4) return room(argv[3], argc - 4, argv + 4);
    if (mode == "coste" && argc > 3) return cost(argv[3]);
    if (mode != "prueba") return 2;
    testPackets();
    std::puts("Movimiento");
    for (const Net& n : {Net{"wifi buena", 0.004, 0.01, 0, 0}, Net{"wifi regular", 0.01, 0.06, 0.03, 0.02}, Net{"wifi mala", 0.02, 0.12, 0.15, 0.05}}) testMotion(n);
    testLinks();
    std::printf(failures ? "%d fallos\n" : "todo bien\n", failures);
    return failures ? 1 : 0;
}
