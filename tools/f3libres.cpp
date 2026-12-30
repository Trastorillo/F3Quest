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
    int use = 0, back = 0, jump = 0, crouch = 0, pause = 0, more = 0, prev = 0, next = 0, fire = 0, vats = 0, reload = 0, draw = 0, stow = 0, close = 0, up = 0, down = 0, side = 0;
    // El pulgar: apoyado en el índice (0), hacia arriba (1) o hacia delante (2), con el resto de la pose; -1: el de la pose.
    // push: lo que se ha movido, en la sala. Con la mano de canto (roll -90), como quien coge un mando
    int thumb[2] = {-1, -1};
    float push[2][3] = {};
    void place(int h) {
        TrackedHand& H = in.hand[h];
        if (thumb[h] < 0) return;
        const float c = std::cos(yaw[h] * 0.01745329f), s = std::sin(yaw[h] * 0.01745329f), f[3] = {-s, 0, -c};
        float* t = H.pos[kThumbTip];
        if (thumb[h] == 0)
            for (int k = 0; k < 3; ++k) t[k] = (H.pos[kIndex1][k] + H.pos[kIndex2][k]) / 2 + (k == 1 ? 0.018f : 0) + push[h][k];
        else
            for (int k = 0; k < 3; ++k) t[k] = H.pos[kThumb1][k] + (thumb[h] == 1 ? (k == 1 ? 0.06f : 0) : f[k] * 0.06f);
    }
    void fist(int h) { roll[h] = -90, pose[h] = &kFist, thumb[h] = -1, run(0.3f), rest(h); }
    void rest(int h) { thumb[h] = 0, push[h][0] = push[h][1] = push[h][2] = 0, run(0.05f); }
    void lift(int h) { push[h][1] = 0.04f, run(0.1f); }
    void gun(int h, int t, float s) { roll[h] = -90, pose[h] = &kGun, thumb[h] = t, run(s); }
    void nudge(int h, float x, float z, float s) {
        const int n = std::max(1, int(s * 72));
        for (int i = 0; i < n; ++i) push[h][0] += x / n, push[h][2] += z / n, run(1 / 72.0f);
    }
    float moved = 0, turned = 0, moreTime = 0;
    Sim() { in.dt = 1 / 72.0f, in.head[1] = 1.6f; }
    void run(float s) {
        for (int i = 0, n = int(std::lround(s * 72)); i < n; ++i) {
            for (int h = 0; h < 2; ++h) {
                in.hand[h] = fakeHand(h, *pose[h], at[h], roll[h], yaw[h]);
                in.hand[h].valid = seen[h];
                place(h);
            }
            const HandGesturesOutput w = o;
            o = g.update(in);
            in.menuPressed = false;
            use += o.use && !w.use, back += o.back && !w.back, jump += o.jump && !w.jump, crouch += o.crouch && !w.crouch, pause += o.pause && !w.pause;
            more += o.more && !w.more, prev += o.prevTab && !w.prevTab, next += o.nextTab && !w.nextTab, fire += o.fire && !w.fire;
            vats += o.vats && !w.vats, reload += o.reload && !w.reload;
            draw += o.draw, stow += o.stow, close += o.closePip;
            if (in.menu) up += o.move[1] > 0.5f && w.move[1] < 0.5f, down += o.move[1] < -0.5f && w.move[1] > -0.5f, side += std::fabs(o.move[0]) > 0.5f && std::fabs(w.move[0]) < 0.5f;
            moved += (std::fabs(o.move[0]) + std::fabs(o.move[1])) * in.dt, turned += o.turn[0] * in.dt, moreTime += o.more ? in.dt : 0;
        }
    }
    int buttons() const { return use + back + jump + crouch + pause + more + prev + next + fire + vats + reload + draw + stow + close; }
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

    std::printf("pulgar, con el puño cerrado\n");
    { Sim s; s.fist(0); s.run(1); check(s.quiet(), "apoyado y quieto, nada");
      s.push[0][2] = -0.009f; s.run(1 / 72.0f); int n = 1; while (s.o.move[1] < 0.2f && n < 40) s.run(1 / 72.0f), ++n;
      std::printf("     echa a andar en %d ms\n", int(n * 1000 / 72)); check(n <= 3, "adelante: anda al momento");
      s.nudge(0, 0, -0.005f, 0.1f); s.run(0.1f); check(s.o.move[1] > 0.95f && std::fabs(s.o.move[0]) < 0.1f && !s.o.run, "a tope con 14 mm");
      s.nudge(0, 0, -0.008f, 0.1f); s.run(0.1f); check(s.o.run, "más lejos: corre"); s.run(3); check(s.o.move[1] > 0.95f, "y sigue mientras se empuja");
      s.lift(0); check(s.o.move[1] == 0 && !s.buttons(), "al levantarlo se para, sin recargar"); }
    { Sim s; s.fist(0); s.nudge(0, 0.011f, 0, 0.1f); s.run(0.1f); check(s.o.move[0] > 0.5f && std::fabs(s.o.move[1]) < 0.1f, "a la derecha: de lado"); s.nudge(0, -0.022f, 0, 0.15f); s.run(0.1f); check(s.o.move[0] < -0.5f, "a la izquierda, igual"); s.nudge(0, 0.011f, 0.012f, 0.1f); s.run(0.1f); check(s.o.move[1] < -0.5f, "atrás: atrás"); }
    { Sim s; s.fist(0); s.run(0.05f); s.lift(0); s.run(0.2f); check(s.reload == 1 && s.buttons() == 1 && s.moved == 0, "un toque con el izquierdo: recarga"); }
    { Sim s; s.fist(1); s.lift(1); s.rest(1); s.run(0.05f); s.lift(1); s.run(0.2f); check(s.use == 1 && s.buttons() == 1, "con el derecho: usa"); }
    { Sim s; s.fist(1); s.nudge(1, 0.012f, 0, 0.1f); s.run(0.3f); check(s.o.turn[0] > 0.6f && s.jump == 0, "derecho a la derecha: gira"); s.lift(1); const float t = s.turned; s.run(0.5f); check(s.turned == t && !s.buttons(), "y al levantarlo se queda donde está"); }
    { Sim s; s.fist(1); s.nudge(1, 0, -0.013f, 0.08f); s.run(0.5f); check(s.jump == 1 && std::fabs(s.turned) < 0.01f, "derecho adelante: salta, una vez"); s.nudge(1, 0, 0.026f, 0.15f); s.run(0.4f); check(s.crouch == 1 && s.jump == 1, "atrás: se agacha"); }
    { Sim s; s.in.still = true; s.fist(0); s.nudge(0, 0, -0.014f, 0.1f); s.run(0.3f); check(s.moved == 0, "si el juego no deja andar, no anda"); }
    { Sim s; s.fist(0); s.nudge(0, 0, -0.014f, 0.1f); s.run(0.3f); s.in.menu = true; s.run(0.3f); s.in.menu = false; s.run(0.2f); check(s.o.move[1] == 0 && !s.buttons() && !s.up, "un menú delante lo para"); }
    { Sim s; s.fist(0); s.nudge(0, 0, -0.014f, 0.1f); s.seen[0] = false; s.run(0.1f); check(s.o.move[1] == 0, "sin ver la mano, se para"); }
    { Sim s; for (int i = 0; i < 5; ++i) { s.roll[0] = s.roll[1] = -90; s.pose[0] = s.pose[1] = &kFist; s.thumb[0] = s.thumb[1] = 0; s.run(0.3f); s.pose[0] = s.pose[1] = &kRelax; s.thumb[0] = s.thumb[1] = -1; s.run(0.3f); } check(s.quiet(), "cerrar y abrir el puño no toca ningún botón"); }

    std::printf("sacar y guardar el arma\n");
    { Sim s; s.run(0.3f); s.gun(1, 1, 0.5f); check(s.draw == 1 && s.buttons() == 1, "pulgar arriba e índice estirado: la saca, una vez"); s.in.armed = true; s.run(0.5f);
      for (int i = 0; i < 3; ++i) { s.pose[1] = &kPull; s.run(0.15f); s.pose[1] = &kGun; s.run(0.15f); } check(s.fire == 3 && s.stow == 0, "el índice dispara, y no se guarda sola");
      s.thumb[1] = 2; s.run(0.5f); check(s.stow == 1 && s.fire == 3, "bajar el pulgar con el índice estirado: la guarda"); s.in.armed = false; s.run(0.5f); s.thumb[1] = 1; s.run(0.4f); check(s.draw == 2, "y volver a subirlo la saca otra vez"); }
    { Sim s; s.run(0.3f); s.fist(1); s.run(0.5f); check(s.draw == 0, "con el puño cerrado no se saca"); }
    { Sim s; s.in.armed = true; s.gun(1, 1, 0.5f); s.pose[1] = &kPull; s.thumb[1] = 2; s.run(0.3f); s.pose[1] = &kGun; s.run(1); check(s.stow == 0 && s.fire == 1, "sujetarla con el pulgar bajado al disparar no la guarda"); }
    { Sim s; s.in.armed = true; s.gun(1, 2, 1); check(s.stow == 0, "ni llevarla con el pulgar abajo desde el principio"); }
    { Sim s; s.in.menu = s.in.pointer = true; s.gun(1, 1, 0.5f); s.in.menu = s.in.pointer = false; s.run(0.5f); check(s.draw == 0, "señalar en un menú y cerrarlo no la saca"); }
    { Sim s; s.in.armed = true; s.gun(1, 1, 0.3f); s.pose[1] = &kFist; s.run(0.1f); s.thumb[1] = 0; s.push[1][0] = 0; s.run(0.2f); check(s.o.fire, "cerrar el índice aprieta el gatillo"); s.nudge(1, 0.012f, 0, 0.1f); s.run(0.2f); check(s.turned == 0, "y mientras, el pulgar no gira"); s.pose[1] = &kRelax; s.thumb[1] = -1; s.run(0.2f); s.fist(1); s.nudge(1, 0.012f, 0, 0.1f); s.run(0.2f); check(s.o.turn[0] > 0.5f && !s.o.fire, "abrir y cerrar el puño: vuelve a girar"); }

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

    const auto watch = [](Sim& s, bool on) {
        s.yaw[0] = on ? -80.0f : 0.0f;
        s.at[0][0] = on ? -0.12f : -0.2f, s.at[0][1] = on ? 1.32f : 0.9f, s.at[0][2] = -0.32f;
        const float d[3] = {s.at[0][0], s.at[0][1] - 1.6f, s.at[0][2]}, l = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        for (int k = 0; k < 3; ++k) s.in.look[k] = on ? d[k] / l : k == 2 ? -1.0f : 0.0f;
    };
    { Sim s; watch(s, false); s.run(0.5f); watch(s, true); s.run(0.2f); check(!s.buttons(), "pasar la vista por la muñeca no lo abre"); s.run(0.4f); check(s.more == 1 && s.buttons() == 1, "mirarla como un reloj: Pip-Boy");
      s.in.menu = s.in.pip = s.in.pipWrist = s.in.pointer = true; s.run(3); check(s.close == 0, "leerlo no lo cierra"); watch(s, false); s.run(0.7f); check(s.close == 1, "bajar el brazo, sí"); }
    { Sim s; watch(s, false); s.run(0.5f); watch(s, true); s.run(0.5f); s.in.menu = s.in.pip = s.in.pointer = true; watch(s, false); s.run(2); check(s.close == 0, "puesto delante, bajar el brazo no lo cierra"); watch(s, true); s.run(0.5f); check(s.close == 1 && s.more == 1, "y mirarse otra vez la muñeca, sí"); s.in.menu = s.in.pip = s.in.pointer = false; s.run(1); check(s.more == 1, "sin volver a abrirlo"); }
    { Sim s; watch(s, true); s.in.look[1] = 0, s.in.look[2] = -1, s.in.look[0] = 0; s.run(1); check(!s.buttons(), "el brazo delante sin mirarlo, nada"); }

    std::printf("láser\n");
    { Sim s; s.in.menu = s.in.pointer = true; s.run(0.3f); s.pose[1] = &kPinch; s.run(0.1f); check(s.o.press, "el pellizco derecho pulsa"); s.slide(1, 0, -0.09f, 0, 0.5f); s.run(0.3f); s.pose[1] = &kRelax; s.run(0.3f); check(!s.o.press && s.quiet() && !s.up && !s.down, "y no hace nada más"); }
    { Sim s; s.in.menu = s.in.pointer = true; s.run(0.3f); s.pose[1] = &kPinch; s.run(0.1f); s.in.pointer = false; s.run(0.05f); s.pose[1] = &kRelax; s.run(0.1f); s.in.pointer = true; s.run(0.3f); check(!s.buttons(), "si el menú cambia a medio pellizco, soltar no acepta otra vez"); }
    { Sim s; s.in.menu = s.in.pointer = true; s.run(0.3f); s.pose[0] = &kPinch; s.run(0.15f); s.pose[0] = &kRelax; s.run(0.3f); check(s.back == 1 && s.buttons() == 1, "el izquierdo vuelve"); }
    { Sim s; s.in.menu = s.in.pointer = s.in.pip = s.in.pipWrist = true; s.in.look[0] = -0.3f, s.in.look[1] = -0.74f, s.in.look[2] = -0.6f; onWrist(s, false); s.run(0.3f); onWrist(s, true); s.run(0.5f); onWrist(s, false); s.run(0.3f); check(!s.buttons(), "tocar la pantalla de la muñeca no la cierra"); }
    { Sim s; s.run(0.3f); s.pose[1] = &kPinch; s.run(0.1f); s.in.menu = s.in.pointer = true; s.run(0.2f); check(!s.o.press, "un pellizco empezado antes del menú no pulsa en él"); }

    std::printf("menús sin láser\n");
    { Sim s; s.in.menu = true; s.run(0.3f); s.pose[1] = &kPinch; s.run(0.1f); s.slide(1, 0, -0.09f, 0, 0.5f); s.run(0.6f); check(s.down == 3 && s.up == 0 && s.side == 0, "bajar 9 cm: tres renglones"); s.slide(1, 0, 0.07f, 0, 0.4f); s.run(0.4f); check(s.up == 2 && s.down == 3, "subir 7: dos de vuelta"); s.pose[1] = &kRelax; s.run(0.3f); check(!s.buttons(), "soltar no elige"); }
    { Sim s; s.in.menu = true; s.run(0.3f); s.pose[1] = &kPinch; s.run(0.15f); s.pose[1] = &kRelax; s.run(0.3f); s.pose[0] = &kPinch; s.run(0.15f); s.pose[0] = &kRelax; s.run(0.3f); check(s.use == 1 && s.back == 1 && s.buttons() == 2, "pellizco corto: derecha elige, izquierda vuelve"); }
    { Sim s; s.in.menu = true; s.fist(1); s.nudge(1, 0, 0.013f, 0.08f); s.run(0.2f); check(s.down == 1 && s.buttons() == 0, "pulgar derecho atrás: baja uno"); s.run(1); check(s.down > 4, "y mantenido, sigue"); s.lift(1); const int d = s.down; s.rest(1); s.run(0.05f); s.lift(1); s.run(0.3f); check(s.use == 1 && s.down <= d + 1, "un toque elige"); }
    { Sim s; s.in.menu = true; s.fist(0); s.nudge(0, -0.013f, 0, 0.08f); s.run(0.3f); s.nudge(0, 0.026f, 0, 0.15f); s.run(0.3f); s.lift(0); s.rest(0); s.nudge(0, 0, -0.013f, 0.08f); s.run(0.3f); s.lift(0); s.rest(0); s.run(0.05f); s.lift(0); s.run(0.3f); check(s.prev == 1 && s.next == 1 && s.more == 1 && s.back == 1 && s.buttons() == 4, "izquierdo: pestañas, más opciones y volver"); }
    { Sim s; s.in.menu = s.in.map = true; s.run(0.3f); s.pose[1] = &kPinch; s.run(0.1f); s.slide(1, 0.08f, 0, 0, 0.3f); check(s.o.pan[0] > 0.9f && s.side == 0, "en el mapa, arrastrar con la derecha lo mueve"); }
    { Sim s; s.run(0.3f); s.pose[1] = &kPinch; s.run(0.1f); s.in.menu = true; s.run(0.1f); s.pose[1] = &kRelax; s.run(0.3f); check(!s.buttons(), "un pellizco empezado antes del menú no elige en él"); }

    std::printf("perder las manos\n");
    { Sim s; s.in.armed = true; s.pose[1] = &kGun; s.run(0.5f); s.pose[1] = &kPull; s.run(0.1f); s.seen[1] = false; s.run(0.1f); check(!s.o.fire && !s.o.grab[1], "suelta el gatillo"); const int f = s.fire; s.seen[1] = true; s.run(0.3f); check(s.fire == f, "y al volver a verla no dispara sola"); }
    { Sim s; s.run(0.2f); s.pose[1] = &kPinch; s.run(0.1f); s.seen[1] = false; s.run(0.5f); check(s.quiet(), "a medio pellizco, no usa nada"); }
    std::printf("%s\n", bad ? "HAY FALLOS" : "TODO BIEN");
    return bad ? 1 : 0;
}
