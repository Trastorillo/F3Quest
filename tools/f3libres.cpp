// f3info libres: jugar sin mandos, con una mano de mentira (world/free_hands). Cada gesto hace lo suyo y nada más, y los
// parecidos no se confunden: cerrar la mano no dispara, un pellizco corto no anda, perder de vista las manos lo suelta todo.
// Los dedos en el cuerpo del jugador: f3info dedos <Data> reales <salida>.
#include <cmath>
#include <cstdio>
#include <functional>
#include <string>

#include "fake_hand.h"

using namespace f3;

namespace {

int bad = 0;
void check(bool ok, const std::string& what) {
    std::printf("  %s  %s\n", ok ? "ok " : "MAL", what.c_str());
    bad += !ok;
}

const FakePose kRelax = kFakePoses[1], kFist = kFakePoses[2], kPoint = kFakePoses[3], kPinch = kFakePoses[4];
const FakePose kGun = {"empuna", {12, 72, 74, 76}, 30}, kPull = {"aprieta", {62, 72, 74, 76}, 30};

struct Sim {
    HandGestures g;
    HandGesturesInput in;
    const FakePose* pose[2] = {&kRelax, &kRelax};
    float at[2][3] = {{-0.2f, 1.1f, -0.35f}, {0.2f, 1.1f, -0.35f}}, roll[2] = {0, 0}, yaw[2] = {0, 0};
    bool seen[2] = {true, true};
    HandGesturesOutput o;
    // Veces que se ha apretado cada botón
    int use = 0, back = 0, jump = 0, crouch = 0, pause = 0, more = 0, prev = 0, next = 0, fire = 0, vats = 0, reload = 0, up = 0, down = 0, side = 0;
    float moved = 0, turned = 0, moreTime = 0;
    Sim() { in.dt = 1 / 72.0f, in.head[1] = 1.6f; }
    void run(float s) {
        for (int i = 0, n = int(std::lround(s * 72)); i < n; ++i) {
            for (int h = 0; h < 2; ++h) {
                in.hand[h] = fakeHand(h, *pose[h], at[h], roll[h], yaw[h]);
                in.hand[h].valid = seen[h];
            }
            const HandGesturesOutput w = o;
            o = g.update(in);
            in.thumb[0] = in.thumb[1] = {};
            in.menuPressed = false;
            use += o.use && !w.use, back += o.back && !w.back, jump += o.jump && !w.jump, crouch += o.crouch && !w.crouch, pause += o.pause && !w.pause;
            more += o.more && !w.more, prev += o.prevTab && !w.prevTab, next += o.nextTab && !w.nextTab, fire += o.fire && !w.fire;
            vats += o.vats && !w.vats, reload += o.reload && !w.reload;
            if (in.menu) up += o.move[1] > 0.5f && w.move[1] < 0.5f, down += o.move[1] < -0.5f && w.move[1] > -0.5f, side += std::fabs(o.move[0]) > 0.5f && std::fabs(w.move[0]) < 0.5f;
            moved += (std::fabs(o.move[0]) + std::fabs(o.move[1])) * in.dt, turned += o.turn[0] * in.dt, moreTime += o.more ? in.dt : 0;
        }
    }
    int buttons() const { return use + back + jump + crouch + pause + more + prev + next + fire + vats + reload; }
    bool quiet() const { return !buttons() && moved < 1e-4f && std::fabs(turned) < 1e-4f; }
    void slide(int h, float x, float y, float z, float s) {
        const int n = int(s * 72);
        for (int i = 0; i < n; ++i) at[h][0] += x / n, at[h][1] += y / n, at[h][2] += z / n, run(1 / 72.0f);
    }
};

}  // namespace

int libresCommand(int, char**) {
    std::printf("quieto\n");
    { Sim s; s.run(2); check(s.quiet(), "las manos relajadas no hacen nada"); }
    { Sim s; s.pose[0] = s.pose[1] = &kFakePoses[0]; s.run(1); check(s.quiet() && !s.o.grab[0] && !s.o.grab[1], "abiertas, tampoco"); }
    { Sim s; s.slide(0, 0.3f, 0.1f, -0.2f, 1); s.slide(1, -0.3f, 0.2f, 0.1f, 1); check(s.quiet(), "moverlas, tampoco"); }

    std::printf("pellizco\n");
    { Sim s; s.run(0.3f); s.pose[1] = &kPinch; s.run(0.2f); s.pose[1] = &kRelax; s.run(0.5f); check(s.use == 1 && s.buttons() == 1 && s.moved == 0, "corto con la derecha: usar, una vez"); }
    { Sim s; s.run(0.3f); s.pose[1] = &kPinch; s.run(1); s.pose[1] = &kRelax; s.run(0.5f); check(s.quiet(), "largo y quieto: nada"); }
    { Sim s; s.run(0.3f); s.pose[0] = &kPinch; s.run(0.2f); s.pose[0] = &kRelax; s.run(0.5f); check(s.quiet(), "corto con la izquierda, jugando: nada"); }
    { Sim s; s.run(0.3f); s.pose[0] = &kPinch; s.run(0.1f); s.slide(0, 0, 0, -0.08f, 0.3f); s.run(0.3f);
      check(s.o.move[1] > 0.95f && std::fabs(s.o.move[0]) < 0.05f && !s.o.run, "izquierda y adelante: anda"); s.slide(0, 0, 0, -0.08f, 0.3f); check(s.o.run, "más lejos: corre");
      s.pose[0] = &kRelax; s.run(0.1f); check(s.o.move[1] == 0 && !s.buttons(), "al soltar se para"); }
    { Sim s; s.in.headYaw = 1.5708f; s.run(0.3f); s.pose[0] = &kPinch; s.run(0.1f); s.slide(0, -0.08f, 0, 0, 0.3f); check(s.o.move[1] > 0.95f && std::fabs(s.o.move[0]) < 0.05f, "adelante es hacia donde mira la cabeza"); }
    { Sim s; s.run(0.3f); s.pose[1] = &kPinch; s.run(0.1f); s.slide(1, 0.08f, 0, 0, 0.2f); check(s.o.turn[0] > 0.9f, "derecha a la derecha: gira"); s.pose[1] = &kRelax; s.run(0.3f); check(s.o.turn[0] == 0 && !s.buttons(), "y al soltar ni gira ni usa"); }

    std::printf("pulgar\n");
    { Sim s; s.run(0.2f); s.in.thumb[0].forward = true; s.run(1); check(s.o.move[1] == 1 && !s.o.run, "izquierdo adelante: anda solo"); s.in.thumb[0].forward = true; s.run(0.5f); check(s.o.run, "otra vez: corre");
      s.in.thumb[0].tap = true; s.run(0.2f); check(s.o.move[1] == 0 && !s.buttons(), "un toque: se para, sin recargar"); s.in.thumb[0].tap = true; s.run(0.2f); check(s.reload == 1, "un toque parado: recarga"); }
    { Sim s; s.in.thumb[0].forward = true; s.run(0.5f); s.in.thumb[0].back = true; s.run(0.2f); check(s.o.move[1] == 0, "izquierdo atrás: se para"); s.in.thumb[0].back = true; s.run(0.2f); check(s.o.move[1] == -1, "atrás parado: un paso atrás"); s.run(1); check(s.o.move[1] == 0, "y solo uno"); }
    { Sim s; s.in.thumb[0].forward = true; s.run(0.5f); s.seen[0] = false; s.run(0.2f); check(s.o.move[1] == 1, "un parpadeo de las cámaras no lo para"); s.run(0.5f); check(s.o.move[1] == 0, "sin ver la izquierda, sí"); }
    { Sim s; s.in.thumb[0].forward = true; s.run(0.5f); s.in.menu = true; s.run(0.2f); s.in.menu = false; s.run(0.2f); check(s.o.move[1] == 0 && s.up == 0, "un menú delante lo para"); }
    { Sim s; s.in.still = true; s.in.thumb[0].forward = true; s.run(0.5f); s.in.still = false; s.run(0.2f); check(s.moved == 0, "si el juego no deja andar, no echa a andar luego"); }
    { Sim s; s.in.thumb[1].right = true; s.run(1); const float a = s.turned; s.in.thumb[1].left = true; s.run(1); check(a > 0.3f && a < 0.4f && std::fabs(s.turned) < 0.01f && !s.buttons(), "derecho a los lados: gira unos 45 grados y vuelve"); }
    { Sim s; s.in.thumb[1].tap = true; s.run(0.5f); s.in.thumb[1].forward = true; s.run(0.5f); s.in.thumb[1].back = true; s.run(0.5f); check(s.use == 1 && s.jump == 1 && s.crouch == 1 && s.buttons() == 3, "derecho: toque usa, adelante salta, atrás se agacha"); }
    { Sim s; s.run(0.2f); s.pose[1] = &kPinch; s.run(0.15f); s.pose[1] = &kRelax; s.in.thumb[1].tap = true; s.run(0.5f); check(s.use == 1, "pellizco y toque a la vez cuentan uno"); }

    std::printf("mano cerrada y gatillos\n");
    { Sim s; s.in.armed = true; s.run(0.3f); s.pose[0] = s.pose[1] = &kFist; s.run(1); check(s.o.grab[0] && s.o.grab[1] && !s.buttons(), "cerrarlas de golpe agarra y no dispara"); s.pose[0] = s.pose[1] = &kRelax; s.run(0.3f); check(!s.o.grab[0] && !s.o.grab[1] && !s.buttons(), "al abrirlas suelta"); }
    { Sim s; s.in.armed = true; s.run(0.3f); s.pose[1] = &kGun; s.run(0.5f); check(!s.buttons() && s.o.grab[1], "empuñar no dispara"); for (int i = 0; i < 3; ++i) { s.pose[1] = &kPull; s.run(0.2f); s.pose[1] = &kGun; s.run(0.2f); } check(s.fire == 3 && s.buttons() == 3, "doblar el índice tres veces: tres tiros"); }
    { Sim s; s.run(0.3f); s.pose[1] = &kGun; s.run(0.5f); s.pose[1] = &kPull; s.run(0.2f); check(!s.buttons(), "sin arma, nada"); }
    { Sim s; s.in.armed = true; s.run(0.3f); s.pose[0] = &kGun; s.run(0.5f); s.pose[0] = &kPull; s.run(0.2f); check(s.vats == 1 && s.buttons() == 1, "el índice izquierdo: V.A.T.S."); s.pose[0] = &kGun; s.in.menu = s.in.vats = true; s.run(0.4f); s.pose[1] = &kGun; s.run(0.3f); s.pose[1] = &kPull; s.run(0.2f); check(s.fire == 1, "y dentro el derecho sigue disparando"); }
    { Sim s; s.in.armed = s.in.menu = true; s.pose[0] = s.pose[1] = &kGun; s.run(0.5f); s.pose[0] = s.pose[1] = &kPull; s.run(0.2f); check(!s.buttons(), "en otro menú, no"); }

    std::printf("pausa y Pip-Boy\n");
    { Sim s; s.roll[0] = 180; s.run(0.3f); s.pose[0] = &kPinch; s.at[0][1] = 1.2f; s.at[0][2] = -0.25f; s.run(0.2f); s.pose[0] = &kRelax; s.run(0.5f); check(s.pause == 1 && s.buttons() == 1, "pellizco con la palma izquierda hacia la cara: pausa"); s.in.menuPressed = true; s.run(0.8f); check(s.pause == 2, "o el gesto de menú de las gafas"); }
    { Sim s; s.roll[1] = 180; s.at[1][1] = 1.2f; s.at[1][2] = -0.25f; s.run(0.3f); s.pose[1] = &kPinch; s.run(0.2f); s.pose[1] = &kRelax; s.run(0.5f); check(s.quiet(), "con la derecha es el menú de las gafas: el juego, nada"); }
    const auto onWrist = [](Sim& s, bool on) {
        s.pose[1] = &kPoint;
        // La yema del índice derecho, apuntando a la izquierda, sobre el reverso de la muñeca izquierda
        s.yaw[1] = 90;
        const TrackedHand h = fakeHand(1, kPoint, nullptr, 0, 90);
        for (int k = 0; k < 3; ++k) s.at[1][k] = s.at[0][k] - h.pos[kIndexTip][k] + (k == 1 ? (on ? 0.03f : 0.2f) : k == 2 ? 0.03f : 0);
    };
    { Sim s; onWrist(s, false); s.run(0.3f); onWrist(s, true); s.run(0.3f); onWrist(s, false); s.run(0.5f); check(s.more == 1 && s.buttons() == 1, "el índice en la muñeca: Pip-Boy"); s.in.menu = true; s.run(0.2f); onWrist(s, true); s.run(0.3f); onWrist(s, false); s.run(0.3f); check(s.back == 1 && s.more == 1, "y otra vez lo cierra"); }
    { Sim s; onWrist(s, false); s.run(0.3f); onWrist(s, true); s.run(2); onWrist(s, false); s.run(0.5f); check(s.more == 1 && s.moreTime > 0.45f, "mantenido: la luz"); }
    { Sim s; onWrist(s, false); s.run(0.3f); onWrist(s, true); s.seen[0] = false; s.run(0.2f); onWrist(s, false); s.run(0.1f); s.seen[0] = true; s.run(0.3f); check(s.more == 1, "aunque la derecha tape a la izquierda"); }

    std::printf("menús\n");
    { Sim s; s.in.menu = true; s.run(0.3f); s.pose[1] = &kPinch; s.run(0.1f); s.slide(1, 0, -0.09f, 0, 0.5f); s.run(0.6f); check(s.down == 3 && s.up == 0 && s.side == 0, "bajar 9 cm: tres renglones"); s.slide(1, 0, 0.07f, 0, 0.4f); s.run(0.4f); check(s.up == 2 && s.down == 3, "subir 7: dos de vuelta"); s.pose[1] = &kRelax; s.run(0.3f); check(!s.buttons(), "soltar no elige"); }
    { Sim s; s.in.menu = true; s.run(0.3f); s.pose[1] = &kPinch; s.run(0.15f); s.pose[1] = &kRelax; s.run(0.3f); s.pose[0] = &kPinch; s.run(0.15f); s.pose[0] = &kRelax; s.run(0.3f); check(s.use == 1 && s.back == 1 && s.buttons() == 2, "pellizco corto: derecha elige, izquierda vuelve"); }
    { Sim s; s.in.menu = true; for (int i = 0; i < 3; ++i) { s.in.thumb[1].back = true; s.run(0.3f); } s.in.thumb[1].forward = true; s.run(0.3f); s.in.thumb[1].right = true; s.run(0.3f); s.in.thumb[1].tap = true; s.run(0.3f); check(s.down == 3 && s.up == 1 && s.side == 1 && s.use == 1 && s.buttons() == 1, "pulgar derecho: mueve y elige"); }
    { Sim s; s.in.menu = true; s.in.thumb[0].left = true; s.run(0.3f); s.in.thumb[0].right = true; s.run(0.3f); s.in.thumb[0].forward = true; s.run(0.3f); s.in.thumb[0].tap = true; s.run(0.3f); check(s.prev == 1 && s.next == 1 && s.more == 1 && s.back == 1 && s.buttons() == 4, "izquierdo: pestañas, más opciones y volver"); }
    { Sim s; s.in.menu = s.in.map = true; s.run(0.3f); s.pose[1] = &kPinch; s.run(0.1f); s.slide(1, 0.08f, 0, 0, 0.3f); check(s.o.pan[0] > 0.9f && s.side == 0, "en el mapa, arrastrar con la derecha lo mueve"); }
    { Sim s; s.run(0.3f); s.pose[1] = &kPinch; s.run(0.1f); s.in.menu = true; s.run(0.1f); s.pose[1] = &kRelax; s.run(0.3f); check(!s.buttons(), "un pellizco empezado antes del menú no elige en él"); }

    std::printf("perder las manos\n");
    { Sim s; s.in.armed = true; s.pose[1] = &kGun; s.run(0.5f); s.pose[1] = &kPull; s.run(0.1f); s.seen[1] = false; s.run(0.1f); check(!s.o.fire && !s.o.grab[1], "suelta el gatillo"); const int f = s.fire; s.seen[1] = true; s.run(0.3f); check(s.fire == f, "y al volver a verla no dispara sola"); }
    { Sim s; s.run(0.2f); s.pose[1] = &kPinch; s.run(0.1f); s.seen[1] = false; s.run(0.5f); check(s.quiet(), "a medio pellizco, no usa nada"); }
    std::printf("%s\n", bad ? "HAY FALLOS" : "TODO BIEN");
    return bad ? 1 : 0;
}
