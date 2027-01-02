// Cooperativo, sala de prueba: la red en el PC, sin gafas.
//   red prueba                      paquetes, movimiento con una wifi mala simulada, y anfitrión e invitado de verdad en este
//                                   PC (no avisa a la red de casa)
//   red amigo invitado [ip|-] [segundos]
//                                   se une a unas gafas que hacen de anfitrión: va a su celda, anda en círculo y saluda
//   red amigo anfitrion <ip|-> <segundos> <Data> <celda> [celda...]
//                                   unas gafas de invitado vienen a su celda; con varias, cambia de una a otra cada 40 s
//                                   (ip: solo a esa dirección, sin avisar a toda la red; -: a toda la red)
//   red baliza ...                  la baliza de ayuda (f3baliza.cpp)
//   red visita ...                  viajar a la partida del amigo (f3visita.cpp)
//   red tres ...                    salas de tres (f3tres.cpp)
//   red foto <Data> <salida> [NPC arma ropa...]    cómo se ve al otro (salida_*.png), con la postura pasada por los paquetes
//   red cabina <Data> <salida>     los tres en el Vertibird (salida_*.png)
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
#include "net/follow.h"
#include "net/deal.h"
#include "net/link.h"
#include "net/seal.h"
#include "preview.h"
#include "world/actor.h"
#include "world/cell.h"
#include "world/collision.h"
#include "world/facegen.h"
#include "world/friend_body.h"
#include "world/help_signal.h"
#include "fake_hand.h"

using namespace f3;
using namespace f3net;

bool openGameData(const EsmFile& esm, const std::string& dir, GameData& gd, std::string* err);
int balizaCommand(int argc, char** argv);
int visitaCommand(int argc, char** argv);
int internetCommand(int argc, char** argv);
int tresCommand(int argc, char** argv);
int vozCommand(int argc, char** argv);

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
    {   // Volar llega al otro (las piernas le cuelgan); saltar o correr, no se confunden con ello
        const float at[3] = {100, 200, 300};
        const auto seen = [&](bool ground, bool fly, float run) {
            Pose p = person(at, 1);
            p.onGround = ground, p.flying = fly, p.run = run;
            const auto d = packPose(5, 1, p);
            const Packet k = unpack(d.data(), d.size());
            return k.kind == Kind::kPose && k.pose.onGround == ground && k.pose.flying == fly && bodyInputOf(k.pose).air == fly;
        };
        bool all = true;
        for (const float run : {0.0f, 0.5f, 1.0f}) all &= seen(true, false, run) && seen(false, false, run) && seen(false, true, run);
        check(all, "volar llega; correr y saltar no se confunden");
    }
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
        auto d = i % 3 ? good : packHello(5, {Role::kGuest, 1, 2, 3, 4, 5, "0.8"});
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

// Los dedos de una mano de mentira
Fingers fingersOf(int h, const FakePose& f) {
    HandShape s;
    Fingers o;
    if ((o.real = handShape(fakeHand(h, f), s))) std::memcpy(o.dir, s.dir, sizeof o.dir), std::memcpy(o.hinge, s.hinge, sizeof o.hinge);
    return o;
}
// Lo que más se aparta una falange de otra, en grados
float apart(const Fingers& a, const Fingers& b) {
    float worst = 0;
    const auto angle = [&](const float* x, const float* y) {
        const float c[3] = {x[1] * y[2] - x[2] * y[1], x[2] * y[0] - x[0] * y[2], x[0] * y[1] - x[1] * y[0]};
        worst = std::max(worst, std::atan2(std::hypot(c[0], c[1], c[2]), x[0] * y[0] + x[1] * y[1] + x[2] * y[2]) * 57.2958f);
    };
    for (int f = 0; f < 5; ++f)
        for (int s = 0; s < 3; ++s) angle(a.dir[f][s], b.dir[f][s]), angle(a.hinge[f][s], b.hinge[f][s]);
    return worst;
}

void testFingers() {
    std::puts("Los dedos");
    std::mt19937 rng(11);
    std::normal_distribution<float> g;
    std::uniform_real_distribution<double> u(0, 1);
    const float at[3] = {100, 200, 300};
    Pose p = person(at, 1);
    check(packHands(5, p).empty(), "con mandos no se manda nada");
    float worst = 0;
    size_t size = 0;
    bool whole = true;
    for (int i = 0; i < 20000; ++i) {
        const int which = 1 + i % 3;
        for (int h = 0; h < 2; ++h) {
            Fingers& f = p.fingers[h];
            f.real = which >> h & 1;
            for (auto* all : {&f.dir, &f.hinge})
                for (auto& finger : *all)
                    for (auto& v : finger) {
                        float n = 0;
                        for (float& x : v) x = g(rng), n += x * x;
                        for (float& x : v) x /= std::sqrt(n);
                    }
        }
        p.time = rng();
        const auto data = packHands(5, p);
        size = std::max(size, data.size());
        const Packet k = unpack(data.data(), data.size());
        if (k.kind != Kind::kHands || k.pose.time != p.time) { whole = false; break; }
        for (int h = 0; h < 2; ++h) {
            whole = whole && k.pose.fingers[h].real == p.fingers[h].real;
            if (p.fingers[h].real) worst = std::max(worst, apart(k.pose.fingers[h], p.fingers[h]));
        }
    }
    char line[200];
    std::snprintf(line, sizeof line, "ida y vuelta: una falange se aparta como mucho %.2f grados; %zu bytes las dos manos", worst, size);
    check(whole && worst < 1.2f && size < 140, line);
    const auto good = packHands(5, p);
    size_t cut = 0;
    for (size_t n = 0; n < good.size(); ++n) cut += unpack(good.data(), n).kind != Kind::kBad;
    auto longer = good;
    longer.push_back(0);
    check(!cut && unpack(longer.data(), longer.size()).kind == Kind::kBad, "cortados o con algo de más se tiran");
    long wild = 0, kept = 0;
    for (int i = 0; i < 200000; ++i) {
        auto d = good;
        for (int n = 1 + int(rng() % 8); n--;) d[9 + rng() % (d.size() - 9)] = uint8_t(rng());
        const Packet k = unpack(d.data(), d.size());
        if (k.kind != Kind::kHands) continue;
        ++kept;
        for (const Fingers& f : k.pose.fingers)
            for (int a = 0; f.real && a < 15; ++a) {
                const float *v = f.dir[a / 3][a % 3], *w = f.hinge[a / 3][a % 3];
                wild += !(std::fabs(std::hypot(v[0], v[1], v[2]) - 1) < 1e-3f) || !(std::fabs(std::hypot(w[0], w[1], w[2]) - 1) < 1e-3f);
            }
    }
    check(!wild && kept > 0, "200.000 estropeados: ninguno trae direcciones imposibles");
    // La mano se abre y se cierra con una wifi regular, y luego deja de verse
    const auto truth = [&](double t) {
        const float k = float(0.5 - 0.5 * std::cos(t * 4));
        FakePose f{"", {70 * k, 60 * k, 75 * k, 80 * k}, 40 * k};
        return fingersOf(1, f);
    };
    struct Fly { double at; uint32_t seq; Pose p; bool hands; };
    std::vector<Fly> fly;
    const uint32_t start = 0xFFFFFFFFu - 3000;
    uint32_t seq = 0;
    for (double t = 0; t < 14; t += 1.0 / kPoseHz) {
        p.time = start + uint32_t(t * 1000), ++seq;
        p.fingers[0].real = false, p.fingers[1] = truth(t);
        for (int hands = 0; hands < (t < 10 && seq % 2 ? 2 : 1); ++hands)
            if (u(rng) >= 0.03) fly.push_back({t + 0.01 + 0.05 * u(rng) * u(rng), seq, p, hands == 1});
    }
    std::sort(fly.begin(), fly.end(), [](const Fly& a, const Fly& b) { return a.at < b.at; });
    PoseTrack track;
    size_t next = 0;
    double sum = 0, most = 0, step = 0;
    long n = 0, missing = 0, left = 0;
    Fingers was;
    for (double t = 0; t < 13.5; t += 1.0 / 72) {
        for (; next < fly.size() && fly[next].at <= t; ++next) {
            const Packet k = [&] { const auto d = fly[next].hands ? packHands(5, fly[next].p) : packPose(5, fly[next].seq, fly[next].p); return unpack(d.data(), d.size()); }();
            if (fly[next].hands) track.addFingers(k.pose.time, k.pose.fingers);
            else track.add(k.seq, k.pose, 1000 + t);
        }
        Pose o;
        if (!track.at(1000 + t, o)) continue;
        if (t > 11) { left += o.fingers[1].real; continue; }
        if (t < 1 || t > 9.9) continue;
        if (!o.fingers[1].real || o.fingers[0].real) { ++missing; continue; }
        const double e = apart(o.fingers[1], truth(t - 0.01 - PoseTrack::kDelay));
        sum += e, most = std::max(most, e), ++n;
        if (was.real) step = std::max(step, double(apart(o.fingers[1], was)));
        was = o.fingers[1];
    }
    std::snprintf(line, sizeof line, "abriendo y cerrando la mano con wifi regular: de media a %.1f grados y como mucho %.0f; lo más que salta en un fotograma, %.0f; sin dedos %ld de %ld",
                  sum / double(std::max(1L, n)), most, step, missing, n);
    check(n > 600 && !missing && sum / double(n) < 6 && step < 25, line);
    check(!left, "si las gafas dejan de verle la mano, vuelve a los tres números de la postura");
}

struct Wifi { const char* name; double delay, jitter, loss, copies; };

// El Vertibird a toda velocidad, visto por un invitado con la wifi simulada: el piloto, en su asiento de aquí, no tiembla
void testRide(const Wifi& net) {
    std::mt19937 rng(9);
    std::uniform_real_distribution<double> u(0, 1);
    const auto truth = [](double t) {
        Vertibird v;
        const double a = t * 0.4;
        v.here = true, v.flying = t > 1, v.power = 1, v.tilt = float(0.5 * std::sin(t));
        v.yaw = float(std::remainder(a, 6.2831853));
        v.pos[0] = float(20000 + 3000 * std::cos(a)), v.pos[1] = float(-9000 + 3000 * std::sin(a)), v.pos[2] = float(9000 + 300 * std::sin(t));
        return v;
    };
    const float lean[3] = {6, -9, 4};  // la cabeza, algo apartada del sitio
    const auto pose = [&](double t, uint8_t seat) {
        const Vertibird v = truth(t);
        const VertibirdSeat& s = kVertibirdSeats[seat == Ride::kPilot ? 0 : 1];
        const float in[3] = {s.eye[0] + lean[0], s.eye[1] + lean[1], s.eye[2] + lean[2]};
        float at[3];
        v.toWorld(in, at), at[2] -= 120;
        Pose p = person(at, v.yaw + 0.3f);
        p.ride.on = true, p.ride.flying = v.flying, p.ride.seat = seat, p.ride.yaw = v.yaw, p.ride.power = v.power, p.ride.tilt = v.tilt;
        std::memcpy(p.ride.pos, v.pos, sizeof v.pos);
        return p;
    };
    struct Fly { double at; uint32_t seq; Pose p; bool ride; };
    std::vector<Fly> fly;
    uint32_t seq = 0;
    for (double t = 0; t < 12; t += 1.0 / kPoseHz) {
        Pose p = pose(t, Ride::kPilot);
        p.time = 0xFFFFFFFFu - 3000 + uint32_t(t * 1000), ++seq;
        for (int ride = 0; ride < (t < 9 ? 2 : 1); ++ride)
            for (int k = u(rng) < net.copies ? 2 : 1; k > 0; --k)
                if (u(rng) >= net.loss) fly.push_back({t + net.delay + net.jitter * u(rng) * u(rng), seq, p, ride == 1});
    }
    std::sort(fly.begin(), fly.end(), [](const Fly& a, const Fly& b) { return a.at < b.at; });
    PoseTrack track;
    size_t next = 0;
    long n = 0, missing = 0, left = 0;
    float worst = 0, shake = 0, turn = 0, was[3] = {};
    for (double t = 0; t < 11.5; t += 1.0 / 72) {
        for (; next < fly.size() && fly[next].at <= t; ++next) {
            const auto d = fly[next].ride ? packRide(5, fly[next].p) : packPose(5, fly[next].seq, fly[next].p);
            const Packet k = unpack(d.data(), d.size());
            if (fly[next].ride) track.addRide(k.pose.time, k.pose.ride);
            else track.add(k.seq, k.pose, 1000 + t);
        }
        Pose o;
        if (!track.at(1000 + t, o)) continue;
        if (t > 10.6) { left += o.ride.on; continue; }
        if (t < 1 || t > 8.9) continue;
        if (!o.ride.on) { ++missing; continue; }
        Vertibird here;
        here.follow(o.ride.pos, o.ride.yaw, o.ride.flying, o.ride.power, o.ride.tilt, 0);
        const float facing = float(std::remainder(o.headYaw - o.ride.yaw - 0.3f, 6.2831853f));
        seatFriend(o, here, 0);
        const float in[3] = {kVertibirdSeats[0].eye[0] + lean[0], kVertibirdSeats[0].eye[1] + lean[1], kVertibirdSeats[0].eye[2] + lean[2]};
        float want[3], off[3];
        here.toWorld(in, want);
        for (int k = 0; k < 3; ++k) off[k] = o.eye[k] - want[k];
        worst = std::max(worst, std::hypot(off[0], off[1], off[2])), turn = std::max(turn, std::fabs(facing));
        if (n) shake = std::max(shake, std::hypot(off[0] - was[0], off[1] - was[1], off[2] - was[2]));
        std::memcpy(was, off, sizeof was), ++n;
    }
    char line[260];
    std::snprintf(line, sizeof line, "%s: el piloto se aparta de su asiento %.2f como mucho y salta %.2f de un fotograma a otro; gira %.1f grados de más; sin aparato %ld de %ld",
                  net.name, worst, shake, turn * 57.3f, missing, n);
    check(n > 500 && !missing && worst < 6 && shake < 4 && turn < 0.06f, line);
    check(!left, "y si deja de decir dónde está, ya no lo hay");
}

void testRadioPackets() {
    std::puts("La emisora del Vertibird");
    std::mt19937 rng(6);
    bool whole = true;
    size_t size = 0;
    for (int i = 0; i < 20000 && whole; ++i) {
        Pose p;
        p.radio.stamp = 1 + rng() % 1000000;
        if (i % 5) for (uint8_t& b : p.radio.uuid) b = uint8_t(rng());
        const auto d = packRadio(5, p);
        size = d.size();
        const Packet k = unpack(d.data(), d.size());
        Radio back;
        whole = k.kind == Kind::kRadio && k.from == 5 && k.pose.radio.stamp == p.radio.stamp && back.set(k.pose.radio.id()) && !std::memcmp(back.uuid, p.radio.uuid, 16);
    }
    check(whole && size < 40, "ida y vuelta, " + std::to_string(size) + " bytes");
    Pose p;
    check(packRadio(5, p).empty(), "sin tocarla no se dice nada");
    Radio r;
    check(!r.set("https://example.com/radio.mp3") && !r.set("b1201e74-2979-44d8-866e-02f74347a8dZ") && !r.set("b1201e74297944d8866e02f74347a8d0") && !r.on(), "una dirección no es una emisora");
    check(r.set("B1201E74-2979-44d8-866e-02f74347a8d0") && r.id() == "b1201e74-2979-44d8-866e-02f74347a8d0", "un número sí");
    p.radio = r, p.radio.stamp = 4000000000u;
    const auto far = packRadio(5, p);
    check(unpack(far.data(), far.size()).kind == Kind::kBad, "una elección imposible de cambiar se tira");
    p.radio.stamp = 3;
    const auto good = packRadio(5, p);
    size_t cut = 0;
    for (size_t n = 0; n < good.size(); ++n) cut += unpack(good.data(), n).kind != Kind::kBad;
    check(!cut, "cortada se tira");
}

void testRidePackets() {
    std::puts("El Vertibird");
    std::mt19937 rng(4);
    std::uniform_real_distribution<float> u(-1, 1);
    bool whole = true;
    Pose p;
    size_t size = 0;
    for (int i = 0; i < 20000 && whole; ++i) {
        p.time = rng(), p.ride.on = true, p.ride.flying = i & 1, p.ride.seat = uint8_t(i % 3);
        for (float& v : p.ride.pos) v = u(rng) * 200000;
        p.ride.yaw = u(rng) * 3.14f, p.ride.power = std::fabs(u(rng)), p.ride.tilt = u(rng) * 1.6f;
        const auto d = packRide(5, p);
        size = d.size();
        const Packet k = unpack(d.data(), d.size());
        const Ride &a = k.pose.ride, &b = p.ride;
        whole = k.kind == Kind::kRide && k.pose.time == p.time && a.on && a.flying == b.flying && a.seat == b.seat && !std::memcmp(a.pos, b.pos, sizeof a.pos) &&
                std::fabs(a.yaw - b.yaw) < 0.0005f && std::fabs(a.tilt - b.tilt) < 0.001f && std::fabs(a.power - b.power) < 0.01f;
    }
    check(whole && size < 60, "ida y vuelta, " + std::to_string(size) + " bytes");
    const auto good = packRide(5, p);
    size_t cut = 0;
    for (size_t n = 0; n < good.size(); ++n) cut += unpack(good.data(), n).kind != Kind::kBad;
    auto longer = good;
    longer.push_back(0);
    check(!cut && unpack(longer.data(), longer.size()).kind == Kind::kBad, "cortado o con algo de más se tira");
    long wild = 0;
    for (int i = 0; i < 200000; ++i) {
        auto d = good;
        for (int n = 1 + int(rng() % 6); n--;) d[9 + rng() % (d.size() - 9)] = uint8_t(rng());
        const Packet k = unpack(d.data(), d.size());
        if (k.kind != Kind::kRide) continue;
        const Ride& q = k.pose.ride;
        wild += q.seat > 2 || !std::isfinite(q.pos[0] + q.pos[1] + q.pos[2] + q.yaw + q.tilt + q.power);
    }
    check(!wild, "200.000 estropeados: ninguno trae un sitio ni un asiento imposibles");
    p.ride = {};
    check(packRide(5, p).empty(), "sin Vertibird no se manda nada");
    // Uno al lado del otro en las gafas de los dos: cada invitado va en el mismo asiento de las suyas, y al otro lo ve detrás
    Vertibird mine;
    mine.here = mine.flying = true, mine.pos[0] = 500, mine.pos[1] = 900, mine.pos[2] = 4000, mine.yaw = 1.1f;
    Vertibird his = mine;
    his.pos[0] += 130, his.yaw -= 0.2f;
    float at[3];
    his.toWorld(kVertibirdSeats[1].eye, at), at[2] -= 120;
    Pose q = person(at, his.yaw);
    q.ride.on = q.ride.flying = true, q.ride.seat = Ride::kPassenger, q.ride.yaw = his.yaw;
    std::memcpy(q.ride.pos, his.pos, sizeof his.pos);
    const auto far = [&](int seat) {
        Pose o = q;
        seatFriend(o, mine, seat);
        float eye[3], foot[3];
        mine.toWorld(kVertibirdSeats[seat].eye, eye), mine.toWorld(kVertibirdSeats[seat].floor, foot);
        const float hands = std::fabs(std::hypot(o.handPos[1][0] - o.eye[0], o.handPos[1][1] - o.eye[1]) - std::hypot(q.handPos[1][0] - q.eye[0], q.handPos[1][1] - q.eye[1]));
        return std::hypot(o.eye[0] - eye[0], o.eye[1] - eye[1], o.eye[2] - eye[2]) + std::hypot(o.seatPos[0] - foot[0], o.seatPos[1] - foot[1]) + hands +
               100 * std::fabs(std::remainder(o.headYaw - mine.yaw - kVertibirdSeats[seat].turn, 6.2831853f)) + (o.seated ? 0 : 1000);
    };
    check(far(1) < 0.2f && far(2) < 0.2f, "al otro se le ve en el asiento de al lado, o detrás y mirando hacia dentro");
}

void testMotion(const Wifi& net) {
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

// Unas gafas de mentira: el enlace y, si es invitado, ir a la celda del anfitrión (con una carga que tarda)
struct Node {
    Link link;
    Pose pose;
    bool on = true;
    std::string said;
    Follow follow;
    uint32_t loadingPlace = 0, broken = 0;  // broken: una celda que no se puede cargar
    double loadedAt = 0;
    int loads = 0, besides = 0, ticks = 0;
    bool open(const Link::Config& c) {
        link.log = [this](const std::string& s) { said += s + "\n"; };
        std::string err;
        const bool ok = link.open(c, &err);
        if (!ok) std::printf("  no se abre: %s\n", err.c_str());
        return ok;
    }
    void tick() {
        if (!on) return;
        ++ticks;
        const double now = seconds();
        link.update(now, pose.place ? &pose : nullptr);
        if (link.role() == Role::kHost) return;
        if (loadingPlace && now >= loadedAt) pose.place = loadingPlace == broken ? 0 : loadingPlace, loadingPlace = 0;
        Pose h;
        const bool here = link.friendPose(now, h);
        switch (follow.update(now, here ? &h : nullptr, link.friendId(), pose.place, loadingPlace != 0)) {
            case Follow::Do::kLoad: ++loads, loadingPlace = h.place, loadedAt = now + 0.3, pose.place = 0; break;
            case Follow::Do::kBeside: ++besides, pose.eye[0] = h.eye[0] + 90, pose.eye[1] = h.eye[1]; break;
            default: break;
        }
    }
    bool with(const Node& host) const {
        return link.state() == Link::State::kLinked && pose.place == host.pose.place && !loadingPlace && std::fabs(pose.eye[0] - host.pose.eye[0] - 90) < 1;
    }
};

template <class F> bool until(double limit, F done, std::initializer_list<Node*> nodes) {
    for (const double end = seconds() + limit; seconds() < end;) {
        for (Node* n : nodes) n->tick();
        if (done()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return done();
}
void run(double time, std::initializer_list<Node*> nodes) { until(time, [] { return false; }, nodes); }

constexpr uint32_t kA = 0x1111, kB = 0x2222, kC = 0x3333;

Link::Config config(Role role, uint16_t to) {
    Link::Config c;
    c.role = role, c.version = "prueba", c.data = 77, c.port = 0, c.broadcast = false;
    if (to) c.address = "127.0.0.1:" + std::to_string(to);
    return c;
}

Pose standing(float x, uint32_t place) {
    const float at[3] = {x, 20, 30};
    Pose p = person(at, 0);
    p.place = place;
    return p;
}

void testLinks() {
    std::puts("Anfitrión e invitado de verdad en este PC");
    using State = Link::State;
    Node host, guest;
    host.pose = standing(1000, kA);
    // El invitado entra primero y espera: sin celda, sin moverse
    if (!guest.open(config(Role::kGuest, 0))) { check(false, "abrir la red"); return; }
    run(1.5, {&guest});
    check(guest.link.state() == State::kSearching && !guest.loads && !guest.pose.place, "el invitado llega antes: espera sin cargar nada");
    if (!host.open(config(Role::kHost, guest.link.port()))) { check(false, "abrir la red"); return; }
    const double t0 = seconds();
    const auto together = [&] { return guest.with(host) && host.link.state() == State::kLinked; };
    const bool met = until(4, together, {&host, &guest});
    check(met && guest.loads == 1 && guest.besides == 1, "llega el anfitrión: el invitado carga su celda y aparece a su lado (" + std::to_string(int((seconds() - t0) * 1000)) + " ms, 300 de la carga)");
    const int ticks0 = host.ticks;
    run(2.5, {&host, &guest});
    const int ticks = host.ticks - ticks0;
    Pose p;
    check(host.link.friendPose(seconds(), p) && std::fabs(p.eye[0] - 1090) < 0.1f && p.place == kA, "el anfitrión ve al invitado en su sitio");
    const Link::Stats s = guest.link.stats();
    char line[160];
    std::snprintf(line, sizeof line, "%u posturas, %u perdidas; ida y vuelta %.0f ms (%d vueltas del programa en 2,5 s)", s.poses, s.missed, guest.link.rttMs(), ticks);
    // Con el PC ocupado el programa da menos vueltas: no puede enviar más posturas que vueltas, ni contestar antes
    // Los dedos del anfitrión, por la red de verdad; el invitado lleva mandos
    host.pose.fingers[0] = fingersOf(0, kFakePoses[5]), host.pose.fingers[1] = fingersOf(1, kFakePoses[3]);
    const bool seen = until(2, [&] {
        Pose a, b;
        return guest.link.friendPose(seconds(), a) && a.fingers[0].real && a.fingers[1].real && apart(a.fingers[0], host.pose.fingers[0]) < 1.2f &&
               apart(a.fingers[1], host.pose.fingers[1]) < 1.2f && host.link.friendPose(seconds(), b) && !b.fingers[0].real && !b.fingers[1].real;
    }, {&host, &guest});
    check(seen, "el invitado ve los dedos del anfitrión, uno a uno");
    host.pose.fingers[0] = host.pose.fingers[1] = {};
    check(int(s.poses) >= std::min(75, ticks) * 9 / 10 && s.poses <= 110 && !s.missed && guest.link.rttMs() >= 0 && guest.link.rttMs() < 20 + 2 * 2500.0f / float(std::max(1, ticks)), line);
    // Cambia de celda; y otra vez mientras el invitado carga
    host.pose = standing(-4000, kB);
    check(until(3, together, {&host, &guest}) && guest.loads == 2 && guest.besides == 2, "el anfitrión cambia de celda: el invitado le sigue");
    host.pose = standing(50, kC);
    run(0.25, {&host, &guest});
    host.pose = standing(700, kA);
    check(until(4, together, {&host, &guest}) && guest.pose.place == kA, "cambia dos veces seguidas: acaba con él");
    // Andar no arrastra al invitado
    const int moves = guest.loads + guest.besides;
    host.pose = standing(900, kA);
    run(0.7, {&host, &guest});
    check(guest.loads + guest.besides == moves && std::fabs(guest.pose.eye[0] - 790) < 1, "si el anfitrión anda por su celda, el invitado se queda donde quiera");
    // Un tercero no se mete, de ningún papel
    Node third, boss;
    third.pose = standing(0, 0), boss.pose = standing(0, kB);
    third.open(config(Role::kGuest, host.link.port()));
    boss.open(config(Role::kHost, guest.link.port()));
    run(2.2, {&host, &guest, &third, &boss});
    check(host.link.state() == State::kLinked && guest.link.state() == State::kLinked && guest.pose.place == kA && guest.loads + guest.besides == moves, "un tercero no molesta a los dos que ya están");
    check(third.link.state() == State::kBusy && !third.loads && boss.link.state() == State::kBusy, "y se le dice que ya están con otro");
    third.link.close(), boss.link.close();
    // Un corte de la wifi: ninguno de los dos oye al otro
    guest.on = false;
    run(1, {&host});
    host.on = false;
    std::this_thread::sleep_for(std::chrono::milliseconds(2500));
    host.on = guest.on = true;
    until(0.5, [&] { return false; }, {&host, &guest});
    check(until(4, [&] { return host.link.state() == State::kLinked && guest.link.state() == State::kLinked; }, {&host, &guest}) && guest.loads + guest.besides == moves, "tras un corte vuelven solos, cada uno donde estaba");
    // Se le cierra la app al anfitrión y vuelve a entrar en la misma celda, por la puerta
    host.on = false;
    Node host2;
    host2.pose = standing(3000, kA);
    host2.open(config(Role::kHost, guest.link.port()));
    check(until(6, [&] { return guest.with(host2) && host2.link.state() == State::kLinked; }, {&host2, &guest}) && guest.loads == moves - guest.besides + 1, "al anfitrión se le cierra la app y vuelve: el invitado va a su lado sin cargar otra vez");
    // Y al invitado
    guest.on = false;
    Node guest2;
    guest2.open(config(Role::kGuest, host2.link.port()));
    check(until(6, [&] { return guest2.with(host2) && host2.link.state() == State::kLinked; }, {&host2, &guest2}) && guest2.loads == 1, "al invitado se le cierra la app y vuelve: carga la celda y va a su lado");
    guest2.on = false;
    check(until(3, [&] { return host2.link.state() == State::kSilent; }, {&host2}), "si uno se quita las gafas, el otro lo nota");
    check(host2.link.friendPose(seconds(), p), "y le sigue viendo, quieto");
    check(until(4, [&] { return !host2.link.friendPose(seconds(), p); }, {&host2}), "a los 5 s deja de verle");
    guest2.on = true;
    until(3, [&] { return host2.link.state() == State::kLinked; }, {&host2, &guest2});
    guest2.link.close();
    check(until(1, [&] { return host2.link.state() == State::kSearching; }, {&host2}), "al salir, se despide");
}

// Los ejemplos de la norma (RFC 8439, 2.8.2), y que no cuele nada cambiado
void testSeal() {
    std::puts("Cifrado");
    auto hex = [](const std::string& s) {
        std::vector<uint8_t> v;
        for (size_t i = 0; i + 1 < s.size(); i += 2) v.push_back(uint8_t(std::stoi(s.substr(i, 2), nullptr, 16)));
        return v;
    };
    Key key{};
    for (size_t i = 0; i < 32; ++i) key[i] = uint8_t(0x80 + i);
    const Nonce nonce = {7, 0, 0, 0, 0x40, 0x41, 0x42, 0x43, 0x44, 0x45, 0x46, 0x47};
    const std::vector<uint8_t> head = hex("50515253c0c1c2c3c4c5c6c7");
    const std::string text = "Ladies and Gentlemen of the class of '99: If I could offer you only one tip for the future, sunscreen would be it.";
    const std::vector<uint8_t> plain(text.begin(), text.end());
    const std::vector<uint8_t> want = hex(
        "d31a8d34648e60db7b86afbc53ef7ec2a4aded51296e08fea9e2b5a736ee62d63dbea45e8ca9671282fafb69da92728b1a71de0a9e060b2905d6a5b67ecd3b36"
        "92ddbd7f2d778b8c9803aee328091b58fab324e4fad675945585808b4831d7bc3ff4def08e4b7a9de576d26586cec64b61161ae10b594f09e26a7e902ecbd0600691");
    std::vector<uint8_t> got = seal(key, nonce, head, plain), back;
    check(got == want, "igual que el ejemplo de la norma");
    check(unseal(key, nonce, head, got.data(), got.size(), back) && back == plain, "y se descifra");
    bool no = true;
    for (size_t i = 0; i < got.size(); ++i) got[i] ^= 1, no = no && !unseal(key, nonce, head, got.data(), got.size(), back), got[i] ^= 1;
    std::vector<uint8_t> head2 = head;
    head2[0] ^= 1;
    Key other = key;
    other[31] ^= 1;
    no = no && !unseal(key, nonce, head2, got.data(), got.size(), back) && !unseal(other, nonce, head, got.data(), got.size(), back) && !unseal(key, nonce, head, got.data(), 15, back);
    check(no, "con un bit cambiado en cualquier sitio, no vale");
    std::mt19937 rng(3);
    bool all = true;
    for (size_t n = 0; n < 1300; ++n) {
        std::vector<uint8_t> p(n);
        for (uint8_t& b : p) b = uint8_t(n % 3 ? rng() : 255);
        const auto s = seal(key, nonce, {}, p);
        all = all && unseal(key, nonce, {}, s.data(), s.size(), back) && back == p;
    }
    check(all, "de 0 a 1.300 bytes, va y vuelve");
}

void testRefusals() {
    {
        Follow f;
        const Pose p = standing(0, kA);
        using Do = Follow::Do;
        check(f.update(0, &p, 41, kB, false) == Do::kLoad &&
              f.update(1, &p, 41, kB, false) == Do::kNothing &&
              f.update(2, &p, 42, kB, false) == Do::kLoad &&
              f.update(3, &p, 42, kA, false) == Do::kBeside &&
              f.update(4, &p, 42, kA, false) == Do::kNothing,
              "un nuevo anfitrión no hereda la espera por la misma celda");
    }
    std::puts("Los que no se unen");
    using State = Link::State;
    for (const Role role : {Role::kHost, Role::kGuest}) {
        Node a, b;
        a.pose = standing(0, kA), b.pose = standing(500, kB);
        a.open(config(role, 0)), b.open(config(role, a.link.port()));
        const bool both = until(3, [&] { return a.link.state() == State::kSameRole && b.link.state() == State::kSameRole; }, {&a, &b});
        run(2.5, {&a, &b});
        check(both && a.link.state() == State::kSameRole && b.link.state() == State::kSameRole && !a.link.friendId() && !b.link.friendId() && !a.loads && !b.loads,
              role == Role::kHost ? "dos anfitriones no se unen, y los dos lo saben" : "dos invitados no se unen, y los dos lo saben");
        // Uno sale y entra con el otro papel
        b.link.close();
        Node c;
        c.pose = standing(500, role == Role::kHost ? 0 : kB);
        c.open(config(role == Role::kHost ? Role::kGuest : Role::kHost, a.link.port()));
        Node &h = role == Role::kHost ? a : c, &g = role == Role::kHost ? c : a;
        g.pose.place = 0;
        check(until(4, [&] { return g.with(h); }, {&a, &c}), "uno vuelve con el otro papel: se unen");
    }
    Node a, b;
    a.pose = standing(0, kA);
    a.open(config(Role::kHost, 0));
    Link::Config c = config(Role::kGuest, a.link.port());
    c.data = 78;
    b.open(c);
    check(until(3, [&] { return a.link.state() == State::kData && b.link.state() == State::kData; }, {&a, &b}), "con otros datos del juego no se entra, y los dos lo saben");
    b.link.close();
    // La celda del anfitrión no se puede cargar: no se queda intentándolo sin parar
    Node g;
    g.broken = kA;
    g.open(config(Role::kGuest, a.link.port()));
    until(3, [&] { return g.loads > 0; }, {&a, &g});
    run(1.5, {&a, &g});
    Pose h;
    check(g.loads == 1 && g.link.friendPose(seconds(), h) && g.follow.failed(&h, g.pose.place, false), "una celda que no se puede cargar: se dice y se espera antes de repetir");
    a.pose = standing(0, kB);
    check(until(3, [&] { return g.with(a); }, {&a, &g}), "y si el anfitrión va a otra, le sigue");
    // Uno de la versión 1 del protocolo (la primera sala de prueba): se le dice que no casa, y él lo dice también
    Hello old;
    auto packet = packHello(9, old);
    packet[3] = 1;
    const Packet k = unpack(packet.data(), packet.size());
    check(k.kind == Kind::kHello && k.protocol == 1 && k.from == 9, "a la versión anterior se la reconoce");
    std::string err;
    c.address = "casa";
    const bool opened = b.link.open(c, &err);
    check(!opened, "una dirección mal escrita se dice: " + err);
}

// Pelear juntos: que cada recado vuelva entero, y que la basura no pase
void testFight() {
    std::puts("Pelear juntos");
    std::mt19937 rng(11);
    std::uniform_real_distribution<float> u(-1, 1);
    auto good = [](const Fight& e) {
        for (const float* v : {e.from, e.dir, e.seen}) for (int i = 0; i < 3; ++i) if (!std::isfinite(v[i])) return false;
        return std::isfinite(e.amount) && e.amount >= -1e6f && e.amount <= 1e6f && e.place && e.attacker != 0x14 && e.type >= Fight::Shot && e.type <= Fight::Spawn;
    };
    bool same = true, cut = true, junk = true;
    for (int type = Fight::Shot; type <= Fight::Spawn; ++type) {
        Fight e, b;
        e.type = Fight::Type(type), e.place = 7, e.weapon = 0x434F, e.attacker = 0x1234, e.amount = 1.5f, e.dir[0] = 0.6f, e.dir[1] = 0.8f, e.from[2] = 500, e.critical = true;
        const auto data = packFight(e);
        same = same && unpackFight(data, b) && b.type == e.type && packFight(b) == data;
        for (size_t n = 0; n < data.size(); ++n) cut = cut && !unpackFight({data.begin(), data.begin() + long(n)}, b);
        for (int i = 0; i < 20000; ++i) {
            auto x = data;
            for (int k = 0; k < 3; ++k) x[1 + rng() % (x.size() - 1)] = uint8_t(rng());
            if (unpackFight(x, b)) junk = junk && good(b);
        }
    }
    check(same && cut && junk, "los recados vuelven enteros; cortados o con basura, no hacen nada raro");
    Actors a;
    a.place = 7, a.origin[0] = 90000, a.origin[1] = -80000;
    for (size_t i = 0; i < kMaxActors; ++i) {
        ActorState s;
        s.ref = uint32_t(100 + i), s.weapon = 5, s.maximum = 100, s.health = 40, s.limbs = 9, s.beat = uint8_t(i & 7), s.action = ActorState::Attack;
        for (int k = 0; k < 3; ++k) s.pos[k] = a.origin[k] + 12000 * u(rng);
        a.all.push_back(s);
    }
    for (size_t i = 0; i < kMaxSeen; ++i) a.shots.push_back({0x14, 5, {a.origin[0], a.origin[1], a.origin[2]}, {a.origin[0] + 30000, a.origin[1] + 15000, 0}});
    const auto data = packActors(3, 9, a);
    const Packet k = unpack(data.data(), data.size());
    float worst = 0;
    for (size_t i = 0; i < k.actors.all.size(); ++i)
        for (int c = 0; c < 3; ++c) worst = std::max(worst, std::fabs(k.actors.all[i].pos[c] - a.all[i].pos[c]));
    bool safe = true;
    for (size_t n = 0; n < data.size(); ++n) safe = safe && unpack(data.data(), n).kind != Kind::kActors;
    for (int i = 0; i < 50000; ++i) {
        auto x = data;
        for (int j = 0; j < 4; ++j) x[rng() % x.size()] = uint8_t(rng());
        const Packet q = unpack(x.data(), x.size());
        if (q.kind == Kind::kActors)
            for (const ActorState& s : q.actors.all) safe = safe && std::isfinite(s.pos[0]) && std::isfinite(s.yaw) && s.health >= 0 && s.health <= s.maximum && s.ref != 0x14;
    }
    const bool line = k.actors.shots.size() == kMaxSeen && std::fabs((k.actors.shots[0].to[1] - a.origin[1]) / (k.actors.shots[0].to[0] - a.origin[0]) - 0.5f) < 0.001f;
    check(k.kind == Kind::kActors && data.size() <= kMaxPacket && worst < 0.5f && line && safe, "36 enemigos y 7 disparos caben en " + std::to_string(data.size()) + " bytes, y la basura no pasa");
}

// El mundo del anfitrión, a trozos, por una red que pierde, repite y retrasa paquetes: un puente entre los dos
void testWorld() {
    std::puts("Pasar el mundo");
    for (const double loss : {0.0, 0.05, 0.25}) {
        Link host, guest;
        Udp in, out;  // in: a donde llama el invitado; out: con quien habla el anfitrión
        Link::Config h, g;
        h.role = Role::kHost, h.port = 0, h.broadcast = false, h.name = "Alice";
        g.role = Role::kGuest, g.port = 0, g.broadcast = false, g.name = "Bob";
        if (!host.open(h, nullptr) || !in.open(0, nullptr) || !out.open(0, nullptr)) return check(false, "no hay red");
        g.address = "127.0.0.1:" + std::to_string(in.port());
        if (!guest.open(g, nullptr)) return check(false, "no hay red");
        Address toHost, toGuest;
        Address::parse("127.0.0.1:" + std::to_string(host.port()), toHost);
        std::mt19937 rng(5);
        std::uniform_real_distribution<double> u(0, 1);
        struct Fly { double at; bool up; std::vector<uint8_t> data; };
        std::vector<Fly> fly;
        std::vector<uint8_t> world(300000), got;
        for (uint8_t& b : world) b = uint8_t(rng());
        guest.askWorld();
        bool waited = false, early = false;
        double given = 0, done = 0, now = 100;
        // Y a la vez, recados en los dos sentidos: 300 de cada uno
        std::vector<uint8_t> heard[2];
        int told = 0;
        auto all = [&] { return heard[0].size() >= 300 && heard[1].size() >= 300 && host.allHeard() && guest.allHeard(); };
        for (; now < 130 && !(done && all()); now += 0.014) {  // a 72 vueltas por segundo
            host.update(now, nullptr), guest.update(now, nullptr);
            for (; host.friendId() && guest.friendId() && told < 300 && told < (now - 100) * 60; ++told) host.post({uint8_t(told)}), guest.post({uint8_t(told + 1)});
            for (const auto& m : guest.takeMail()) heard[0].push_back(m[0]);
            for (const auto& m : host.takeMail()) heard[1].push_back(uint8_t(m[0] - 1));
            waited = waited || guest.toldToWait();
            early = early || (!given && guest.worldProgress() > 0);
            if (!given && waited && now > 101.5 && host.worldAsked()) given = now, host.giveWorld(world);
            if (!done && guest.takeWorld(got)) done = now;
            for (Udp* s : {&in, &out}) {
                uint8_t buf[kMaxPacket + 1];
                size_t n = 0;
                Address from;
                int e = 0;
                for (Udp::Got r; (r = s->receive(buf, sizeof buf, n, from, &e)) != Udp::Got::kNothing && r != Udp::Got::kBroken;) {
                    if (r == Udp::Got::kSkip) continue;
                    if (s == &in) toGuest = from;
                    for (int k = u(rng) < 0.05 ? 2 : 1; k > 0; --k)
                        if (u(rng) >= loss) fly.push_back({now + 0.003 + 0.02 * u(rng) * u(rng), s == &in, {buf, buf + n}});
                }
            }
            for (size_t i = 0; i < fly.size();) {
                if (fly[i].at > now) { ++i; continue; }
                if (fly[i].up) out.send(toHost, fly[i].data);
                else in.send(toGuest, fly[i].data);
                fly.erase(fly.begin() + long(i));
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        char line[200];
        std::snprintf(line, sizeof line, "perdiendo el %.0f %%: 300 kB enteros en %.1f s", loss * 100, done - given);
        check(done && got == world && waited && !early && done - given < 12 && guest.friendName() == "Alice" && host.friendName() == "Bob", line);
        check(!host.worldAsked() && !guest.takeWorld(got), "se da una vez");
        bool order = heard[0].size() == 300 && heard[0] == heard[1];
        for (size_t i = 0; order && i < 300; ++i) order = heard[0][i] == uint8_t(i);
        check(order, "y 300 recados de cada uno, una vez y en orden");
        host.post({1, 2, 3});
        host.update(now, nullptr);
        host.close();
        check(host.takeUnheard() == std::vector<std::vector<uint8_t>>{{1, 2, 3}} && host.takeUnheard().empty(), "al irse, sabe cuál se quedó sin llegar");
    }
    {
        Deal d;
        d.what = Deal::What::kInside, d.ref = 0x1234, d.more = true;
        for (size_t i = 0; i < kMaxDealItems; ++i) d.items.push_back({uint32_t(i + 1), int(i) + 5, 0.5f});
        const auto whole = packDeal(d);
        Deal back, bad;
        check(whole.size() <= kPiece && unpackDeal(whole, back) && back.items.size() == kMaxDealItems && back.items[7].count == 12 && back.more && back.ref == 0x1234, "un contenedor con " + std::to_string(kMaxDealItems) + " cosas cabe en un recado");
        bool no = true;
        for (size_t n = 0; n < whole.size(); ++n) no = no && !unpackDeal({whole.begin(), whole.begin() + long(n)}, bad);
        Deal none = d, many = d;
        Deal trade;
        trade.what = Deal::What::kOffer, trade.ref = 0x1234, trade.price = -250, trade.given = 2, trade.items = {{5, 3, 0.5f}, {6, 1, 1}, {7, 40, 1}};
        Deal over = trade;
        over.given = 4;
        check(unpackDeal(packDeal(trade), back) && back.what == Deal::What::kOffer && back.price == -250 && back.given == 2 && back.items.size() == 3 && back.items[2].count == 40 && !unpackDeal(packDeal(over), bad), "un trato entero, con lo que da, lo que se lleva y la diferencia");
        none.what = Deal::What::kTake, none.items.clear();
        many.items.assign(1, {5, kMaxGoods + 1, 1});
        check(no && !unpackDeal(packDeal(none), bad) && !unpackDeal(packDeal(many), bad), "cortado, sin decir qué, o con una cantidad imposible, no vale");
    }
    // Lo que no puede ser, se tira
    const std::vector<uint8_t> bytes(kPiece, 7);
    auto piece = packPiece(5, 9, 3, bytes.data(), bytes.size());
    const bool whole = unpack(piece.data(), piece.size()).world.bytes == bytes;
    piece.push_back(1);
    check(whole && unpack(piece.data(), piece.size()).kind == Kind::kBad && unpack(piece.data(), 9).kind == Kind::kBad, "un trozo vuelve entero; más largo de la cuenta o cortado, no vale");
    const auto huge = packWorld(5, 9, kMaxWorld + 1), empty = packWorld(5, 9, 0), later = packWorld(5, 0, 0);
    check(unpack(huge.data(), huge.size()).kind == Kind::kBad && unpack(empty.data(), empty.size()).kind == Kind::kBad && unpack(later.data(), later.size()).kind == Kind::kWorld, "ni un mundo sin fin, ni uno vacío");
}

// Lo del amigo falso que no depende del papel
struct Fake {
    Link link;
    double said = 0;
    bool open(Role role, const std::string& ip) {
        link.log = [](const std::string& s) { std::printf("%s\n", s.c_str()); std::fflush(stdout); };
        Link::Config c;
        c.role = role, c.version = "f3info", c.address = ip == "-" ? "" : ip, c.broadcast = ip == "-";
        std::string err;
        if (!link.open(c, &err)) { std::printf("%s\n", err.c_str()); return false; }
        std::printf("este PC: %s, puerto %u, de %s\n", link.myAddress().c_str(), link.port(), role == Role::kHost ? "anfitrión" : "invitado");
        std::fflush(stdout);
        return true;
    }
    void note(double now) {
        if (now - said < 5) return;
        said = now;
        const Link::Stats s = link.stats();
        static const char* const names[] = {"sin red", "buscando", "juntos", "callado", "otra versión", "otros datos", "mismo papel", "ya está con otro"};
        std::printf("%s: %u posturas, %u perdidas, ida y vuelta %.0f ms, enviados %.1f kB, recibidos %.1f kB\n", names[int(link.state())], s.poses, s.missed,
                    link.rttMs(), double(s.sentBytes) / 1000, double(s.receivedBytes) / 1000);
        std::fflush(stdout);
    }
};

// Un rato anda en círculo alrededor de center y otro se para a saludar mirando al otro (nullptr: al frente)
Pose stroll(const float center[3], float radius, double t, const Pose* theirs) {
    const double turn = std::fmod(t, 12.0);
    const bool walks = turn < 8;
    const double speed = 99.0 / radius, angle = (std::floor(t / 12) * 8 + std::min(turn, 8.0)) * speed;
    const float at[3] = {center[0] + float(radius * std::cos(angle)), center[1] + float(radius * std::sin(angle)), center[2]};
    float hands[2][3] = {{-16, 12, -40}, {16, 12, -40}};
    float yaw = float(angle);  // hacia donde anda
    if (walks) hands[0][1] += float(8 * std::sin(t * 6)), hands[1][1] -= float(8 * std::sin(t * 6));
    else {
        if (theirs) yaw = std::atan2(-(theirs->eye[0] - at[0]), theirs->eye[1] - at[1]);
        hands[1][0] = 20 + float(7 * std::sin(t * 8)), hands[1][1] = 14, hands[1][2] = 4;
    }
    Pose p = person(at, yaw, walks ? 0 : float(0.25 * std::sin(t * 3)), 0, hands, !walks);
    if (walks) p.vel[0] = float(-99 * std::sin(angle)), p.vel[1] = float(99 * std::cos(angle));
    return p;
}

int fakeGuest(const std::string& ip, double howLong) {
    Fake f;
    if (!f.open(Role::kGuest, ip)) return 1;
    std::puts("Buscando unas gafas en Tests > Co-op test: host...");
    Follow follow;
    bool fingers = false;
    float center[3] = {0, 0, 0};
    uint32_t place = 0, going = 0;
    double from = 0, arrives = 0;
    Pose mine;
    for (const double end = seconds() + howLong; seconds() < end; std::this_thread::sleep_for(std::chrono::milliseconds(8))) {
        const double now = seconds();
        Pose h;
        const bool here = f.link.friendPose(now, h);
        if (going && now >= arrives) place = going, going = 0;
        switch (follow.update(now, here ? &h : nullptr, f.link.friendId(), place, going != 0)) {
            case Follow::Do::kLoad:
                going = h.place, arrives = now + 2, place = 0;  // lo que tardaría en cargar
                std::printf("el anfitrión está en %08X: allá va\n", h.place);
                break;
            case Follow::Do::kBeside:
                center[0] = h.eye[0], center[1] = h.eye[1], center[2] = h.feetZ, from = now;
                std::puts("a su lado");
                break;
            default: break;
        }
        if (place) mine = stroll(center, 110, now - from, here ? &h : nullptr), mine.place = place, mine.fingers[1] = fingersOf(1, kFakePoses[5]);
        if (here && h.fingers[1].real != fingers) fingers = !fingers, std::puts(fingers ? "se le ven los dedos" : "ya no se le ven los dedos");
        f.link.update(now, place ? &mine : nullptr);
        f.note(now);
    }
    return 0;
}

int fakeHost(const std::string& ip, double howLong, const std::string& dir, int n, char** cells) {
    EsmFile esm;
    GameData gd;
    std::string err;
    if (!loadGame(esm, dir, &err) || !openGameData(esm, dir, gd, &err)) { std::printf("%s\n", err.c_str()); return 1; }
    struct Spot { std::string name; uint32_t place; float at[3], radius; };
    std::vector<Spot> spots;
    for (int i = 0; i < n; ++i) {
        const Record* c = esm.byEditorId(cells[i]);
        CellScene sc;
        if (!c || !buildCell(esm, gd, cells[i], sc, &err)) { std::printf("%s: %s\n", cells[i], c ? err.c_str() : "no hay una celda con ese nombre"); return 1; }
        CollisionWorld col;
        col.build(sc);
        Spot s{cells[i], c->formId, {sc.spawn[0], sc.spawn[1], sc.spawn[2]}, 0};
        float z;
        if (col.groundHeight(s.at[0], s.at[1], s.at[2] + 64, s.at[2] - 512, z)) s.at[2] = z;
        // El círculo más grande que se puede andar entero sin chocar
        for (s.radius = 110; s.radius > 20; s.radius -= 15) {
            bool fits = true;
            float p[3] = {s.at[0], s.at[1], s.at[2]}, vz = 0;
            for (int k = 0; k < int(s.radius / 5); ++k) col.move(p, 5, 0, vz, 1.0f / 72);
            for (int k = 0; k <= 72 && fits; ++k) {
                const float a = float(k) * 0.0872665f, x = s.at[0] + s.radius * std::cos(a), y = s.at[1] + s.radius * std::sin(a);
                col.move(p, x - p[0], y - p[1], vz, 1.0f / 72);
                fits = std::hypot(x - p[0], y - p[1]) < 3 && std::fabs(p[2] - s.at[2]) < 20;
            }
            if (fits) break;
        }
        std::printf("%s (%08X): anda en un círculo de %.0f unidades\n", cells[i], s.place, s.radius);
        spots.push_back(s);
    }
    Fake f;
    if (!f.open(Role::kHost, ip)) return 1;
    std::puts("Esperando unas gafas en Tests > Co-op test: guest...");
    size_t now_in = 0;
    double from = seconds();
    bool with = false, fingers = false;
    for (const double end = seconds() + howLong; seconds() < end; std::this_thread::sleep_for(std::chrono::milliseconds(8))) {
        const double now = seconds();
        Pose g;
        const bool here = f.link.friendPose(now, g) && g.place == spots[now_in].place;
        if (here && !with) std::printf("el invitado está en %s\n", spots[now_in].name.c_str()), from = now;
        with = here;
        // Los 40 s cuentan con el invitado ya dentro
        if (spots.size() > 1 && with && now - from > 40) {
            now_in = (now_in + 1) % spots.size(), from = now, with = false;
            std::printf("el anfitrión se va a %s\n", spots[now_in].name.c_str());
        }
        Pose mine = stroll(spots[now_in].at, spots[now_in].radius, now - from, here ? &g : nullptr);
        mine.place = spots[now_in].place, mine.fingers[1] = fingersOf(1, kFakePoses[5]);
        if (here && g.fingers[1].real != fingers) fingers = !fingers, std::puts(fingers ? "se le ven los dedos" : "ya no se le ven los dedos");
        f.link.update(now, &mine);
        f.note(now);
    }
    return 0;
}

bool loadBody(const std::string& dir, EsmFile& esm, GameData& gd, PlayerBody& body, const std::vector<std::string>& who = {}) {
    std::string err;
    if (!loadGame(esm, dir, &err) || !openGameData(esm, dir, gd, &err)) {
        std::fprintf(stderr, "error: %s\n", err.c_str());
        return false;
    }
    if (who.size() > 1) {  // con la cara de ese NPC_, esa arma y esa ropa, y todo pasado por el recado
        ActorLook a;
        const Record *npc = esm.byEditorId(who[0]), *gun = esm.byEditorId(who[1]);
        f3net::Look l, got;
        if (!npc || !gun || !readNpcLook(esm, *npc, a)) return std::fprintf(stderr, "no está %s o %s\n", who[0].c_str(), who[1].c_str()), false;
        addRaceTone(esm, a);
        l.race = a.race, l.hair = a.hair, l.eyes = a.eyes, l.female = a.female, l.hasHairColor = a.hasHairColor, l.hasFace = a.hasFace, l.headParts = a.headParts, l.weapon = gun->formId;
        std::copy(a.hairColor, a.hairColor + 3, l.hairColor);
        l.face.assign(a.face.gs, a.face.gs + kFaceGS), l.face.insert(l.face.end(), a.face.ga, a.face.ga + kFaceGA), l.face.insert(l.face.end(), a.face.ts, a.face.ts + kFaceTS);
        for (size_t i = 2; i < who.size(); ++i)
            if (const Record* r = esm.byEditorId(who[i])) l.outfit.push_back(r->formId);
        const ActorLook b = f3net::unpackLook(f3net::packLook(l), got) ? lookOf(got) : ActorLook{};
        if (!buildPlayerBody(esm, gd, body, got.outfit, &err, true, &b) || !loadPlayerLocomotion(gd, body, &err) || !loadPlayerWeapon(esm, gd, who[1], body, &err))
            return std::fprintf(stderr, "error: %s\n", err.c_str()), false;
        return true;
    }
    if (!buildPlayerBody(esm, gd, body, &err)) return std::fprintf(stderr, "error: %s\n", err.c_str()), false;
    if (!loadPlayerLocomotion(gd, body, &err)) std::printf("faltan animaciones: %s\n", err.c_str());
    if (!loadPlayerWeapon(esm, gd, "Weap10mmPistol", body, &err)) std::printf("arma: %s\n", err.c_str());
    return true;
}

// El cuerpo ya posado, como un modelo fijo
void skinned(const PlayerBody& body, const std::vector<NifXform>& world, NifModel& posed, std::vector<int>& tex) {
    std::vector<NifXform> pal;
    for (size_t i = 0; i < body.model.shapes.size(); ++i) {
        if (!body.visible[i] && !body.headShape[i]) continue;
        NifShape sh = body.model.shapes[i];
        skinPalette(sh.skin, world, pal);
        const size_t nv = sh.rawPositions.size() / 3;
        const bool normals = sh.rawNormals.size() == nv * 3;
        sh.positions.assign(nv * 3, 0);
        if (normals) sh.normals.assign(nv * 3, 0);
        for (size_t v = 0; v < nv; ++v) {
            float all = 0;  // hay mallas del juego que no suman 1: como en las gafas
            for (size_t b = 0; b < 4; ++b) all += std::max(0.0f, sh.skin.vWeight[v * 4 + b]);
            for (size_t b = 0; b < 4 && all > 0; ++b) {
                const float w = sh.skin.vWeight[v * 4 + b] / all;
                if (w <= 0) continue;
                float o[3];
                pal[sh.skin.vBone[v * 4 + b]].apply(&sh.rawPositions[v * 3], o);
                for (size_t q = 0; q < 3; ++q) sh.positions[v * 3 + q] += w * o[q];
                if (!normals) continue;
                pal[sh.skin.vBone[v * 4 + b]].applyDir(&sh.rawNormals[v * 3], o);
                for (size_t q = 0; q < 3; ++q) sh.normals[v * 3 + q] += w * o[q];
            }
        }
        sh.skinned = false;
        posed.shapes.push_back(std::move(sh)), tex.push_back(body.shapeTexture[i]);
    }
}

// La cabina del Vertibird con el piloto y dos invitados, vista por cada uno: el de al lado se ve desde el del piloto, el de atrás desde
// los dos de delante, y los tres desde el fondo
int cabin(const std::string& dir, const std::string& out) {
    EsmFile esm;
    GameData gd;
    PlayerBody body;
    VertibirdModel m;
    std::string err;
    if (!loadBody(dir, esm, gd, body, {})) return 1;
    if (!buildVertibird(gd, m, &err) || !loadPlayerSeat(gd, vertibirdSeatPose(), body)) return std::printf("sin cabina o sin postura: %s\n", err.c_str()), 1;
    Vertibird v;
    v.here = v.flying = true, v.power = 1;
    float home[3];  // desde dentro, que es cuando no se pinta el casco
    v.toWorld(kVertibirdSeats[0].eye, home);
    poseVertibird(m, v, home);
    const size_t own = m.scene.textures.size();
    for (const std::string& t : body.textures) m.scene.textures.push_back(t);
    int bad = 0;
    for (int seat = 0; seat < 3; ++seat) {
        const VertibirdSeat& from = kVertibirdSeats[seat ? 1 : 0];
        float at[3];
        v.toWorld(from.eye, at), at[2] -= 120;
        const float hands[2][3] = {{-12, 24, -34}, {12, 24, -34}};
        Pose p = person(at, v.yaw, 0, 0, hands, false);
        p.ride.on = p.ride.flying = true, p.ride.seat = seat ? Ride::kPassenger : Ride::kPilot;
        seatFriend(p, v, seat);
        const BodyPoseInput in = bodyInputOf(p);
        BodyPoseState st;
        std::vector<NifXform> world;
        for (int i = 0; i < 30; ++i) posePlayerBody(body, st, in, float(i) / 72, world);
        poseFriendHead(body, st, p, world);
        const NifXform& head = world[size_t(body.head)];
        const float far = std::hypot(head.t[0] - p.eye[0], head.t[1] - p.eye[1], head.t[2] - p.eye[2]);
        std::printf("asiento %d: la cabeza, a %.0f de los ojos\n", seat, far), bad += far > 25;
        NifModel posed;
        std::vector<int> tex;
        skinned(body, world, posed, tex);
        for (int& x : tex) if (x >= 0) x += int(own);
        Placement pl;
        pl.model = int(m.scene.models.size());
        std::memset(pl.m, 0, sizeof pl.m);
        pl.m[0] = pl.m[5] = pl.m[10] = pl.m[15] = 1;
        std::memcpy(pl.center, p.eye, sizeof pl.center), pl.radius = 200, pl.lightCount = 0;
        m.scene.models.push_back(std::move(posed)), m.scene.shapeTexture.push_back(tex), m.scene.modelRig.push_back(-1);
        m.scene.placements.push_back(pl);
    }
    for (float& c : m.scene.ambientG) c = 0.9f;
    for (float& c : m.scene.ambient) c = 0.6f;
    std::vector<Image> images(m.scene.textures.size());
    std::vector<uint8_t> buf;
    for (size_t i = 0; i < images.size(); ++i)
        if (gd.read(m.scene.textures[i], buf)) decodeSceneTexture(m.scene.textures[i], buf, images[i], 512);
    struct Look { const char* name; float eye[3], to[3]; };
    const Look looks[] = {{"piloto", {44, -322, 181}, {-45, -300, 165}}, {"atras", {-45, -290, 185}, {50, -60, 215}}, {"fondo", {-30, 20, 250}, {10, -300, 175}}, {"fuera", {-45, -318, 181}, {-60, -700, 120}}};
    for (const Look& l : looks) {
        PreviewCamera cam;
        float to[3];
        v.toWorld(l.eye, cam.pos), v.toWorld(l.to, to);
        const float d[3] = {to[0] - cam.pos[0], to[1] - cam.pos[1], to[2] - cam.pos[2]};
        cam.heading = std::atan2(d[0], d[1]), cam.pitch = std::atan2(d[2], std::hypot(d[0], d[1])), cam.fovDeg = 85, cam.exposure = 2;
        bad += !renderPreview(m.scene, images, cam, 560, 420, out + "_" + l.name + ".png");
    }
    return bad;
}

int photos(const std::string& dir, const std::string& out, const std::vector<std::string>& who) {
    EsmFile esm;
    GameData gd;
    PlayerBody body;
    if (!loadBody(dir, esm, gd, body, who)) return 1;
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
        skinned(body, world, posed, tex);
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
    if (mode == "amigo") {
        const std::string role = argc > 3 ? argv[3] : "";
        if (role == "invitado") return fakeGuest(argc > 4 ? argv[4] : "-", argc > 5 ? std::atof(argv[5]) : 600);
        if (role == "anfitrion" && argc > 7) return fakeHost(argv[4], std::atof(argv[5]), argv[6], argc - 7, argv + 7);
        return 2;
    }
    if (mode == "baliza") return balizaCommand(argc, argv);
    if (mode == "visita") return visitaCommand(argc, argv);
    if (mode == "internet") return internetCommand(argc, argv);
    if (mode == "tres") return tresCommand(argc, argv);
    if (mode == "voz") return vozCommand(argc, argv);
    if (mode == "foto" && argc > 4) return photos(argv[3], argv[4], {argv + 5, argv + argc});
    if (mode == "cabina" && argc > 4) return cabin(argv[3], argv[4]);
    if (mode == "hueco" && argc > 4) return room(argv[3], argc - 4, argv + 4);
    if (mode == "coste" && argc > 3) return cost(argv[3]);
    if (mode != "prueba") return 2;
    testPackets();
    testFingers();
    std::puts("Movimiento");
    for (const Wifi& n : {Wifi{"wifi buena", 0.004, 0.01, 0, 0}, Wifi{"wifi regular", 0.01, 0.06, 0.03, 0.02}, Wifi{"wifi mala", 0.02, 0.12, 0.15, 0.05}}) testMotion(n);
    testRidePackets();
    testRadioPackets();
    for (const Wifi& n : {Wifi{"wifi buena", 0.004, 0.01, 0, 0}, Wifi{"wifi regular", 0.01, 0.06, 0.03, 0.02}, Wifi{"wifi mala", 0.02, 0.12, 0.15, 0.05}}) testRide(n);
    testLinks();
    testSeal();
    testRefusals();
    testFight();
    testWorld();
    std::printf(failures ? "%d fallos\n" : "todo bien\n", failures);
    return failures ? 1 : 0;
}
