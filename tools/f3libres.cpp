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
    int use = 0, back = 0, jump = 0, pause = 0, more = 0, prev = 0, next = 0, fire = 0, vats = 0, reload = 0, draw = 0, stow = 0, close = 0, offs = 0, lands = 0, up = 0, down = 0, side = 0;
    // El pulgar: apoyado en el índice (0), hacia arriba (1) o hacia delante (2), con el resto de la pose; -1: el de la pose.
    // push: lo que se ha movido, en la sala. Con la mano de canto (roll -90), como quien coge un mando
    int thumb[2] = {-1, -1};
    // Grados que se inclina la mano entera hacia delante (el nudillo baja) y hacia la derecha, vista por el jugador
    float tip[2] = {0, 0}, bank[2] = {0, 0};
    void incline(int h) {
        const float a = -tip[h] * 0.01745329f, b = -bank[h] * 0.01745329f;
        for (int j = 0; j < kHandJoints; ++j)
            for (int w = 0; w < 2; ++w) {
                float* p = w ? in.hand[h].side[j] : in.hand[h].pos[j];
                float v[3];
                for (int k = 0; k < 3; ++k) v[k] = p[k] - (w ? 0 : at[h][k]);
                const float x = v[0] * std::cos(b) - v[1] * std::sin(b), y = v[0] * std::sin(b) + v[1] * std::cos(b);
                const float c = y * std::cos(a) - v[2] * std::sin(a), d = y * std::sin(a) + v[2] * std::cos(a);
                v[0] = x, v[1] = c, v[2] = d;
                for (int k = 0; k < 3; ++k) p[k] = v[k] + (w ? 0 : at[h][k]);
            }
    }
    void lean(int h, float ahead, float right, float s) {
        const int n = std::max(1, int(s * 72));
        const float a = (ahead - tip[h]) / n, b = (right - bank[h]) / n;
        for (int i = 0; i < n; ++i) tip[h] += a, bank[h] += b, run(1 / 72.0f);
    }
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
    float moved = 0, turned = 0, lifted = 0, moreTime = 0;
    Sim() { in.dt = 1 / 72.0f, in.head[1] = 1.6f; }
    void run(float s) {
        for (int i = 0, n = int(std::lround(s * 72)); i < n; ++i) {
            for (int h = 0; h < 2; ++h) {
                in.hand[h] = fakeHand(h, *pose[h], at[h], roll[h], yaw[h]);
                in.hand[h].valid = seen[h];
                place(h);
                incline(h);
            }
            const HandGesturesOutput w = o;
            o = g.update(in);
            in.menuPressed = false;
            if (o.squat >= 0) in.squat = o.squat;  // como el juego
            use += o.use && !w.use, back += o.back && !w.back, jump += o.jump && !w.jump, pause += o.pause && !w.pause;
            more += o.more && !w.more, prev += o.prevTab && !w.prevTab, next += o.nextTab && !w.nextTab, fire += o.fire && !w.fire;
            vats += o.vats && !w.vats, reload += o.reload && !w.reload;
            draw += o.draw, stow += o.stow, close += o.closePip, offs += o.takeOff, lands += o.land, lifted += std::fabs(o.lift);
            if (in.menu) up += o.move[1] > 0.5f && w.move[1] < 0.5f, down += o.move[1] < -0.5f && w.move[1] > -0.5f, side += std::fabs(o.move[0]) > 0.5f && std::fabs(w.move[0]) < 0.5f;
            moved += (std::fabs(o.move[0]) + std::fabs(o.move[1])) * in.dt, turned += o.turn[0] * in.dt, moreTime += o.more ? in.dt : 0;
        }
    }
    int buttons() const { return use + back + jump + pause + more + prev + next + fire + vats + reload + draw + stow + close; }
    bool quiet() const { return !buttons() && in.squat == 0 && moved < 1e-4f && std::fabs(turned) < 1e-4f; }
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
    { Sim s; s.run(0.3f); s.pose[1] = &kPinch; s.run(0.1f); s.slide(1, 0.08f, 0, 0, 0.2f); s.pose[1] = &kRelax; s.run(0.3f); check(s.quiet(), "arrastrar con la derecha ni gira ni usa"); }

    std::printf("andar: el puño izquierdo, como una palanca\n");
    { Sim s; s.fist(0); s.run(2); check(s.quiet(), "cerrado y quieto, nada"); s.lean(0, 4, -3, 0.2f); s.run(1); check(s.quiet(), "un temblor de 4 grados, tampoco");
      s.tip[0] = 16, s.bank[0] = 0; int n = 0; while (s.o.move[1] < 0.16f && n < 40) s.run(1 / 72.0f), ++n;
      std::printf("     echa a andar en %d ms\n", int(n * 1000 / 72)); check(n <= 4, "hacia delante: anda al momento"); s.run(0.5f); check(s.o.move[1] < 0.35f, "pero despacio");
      s.lean(0, 28, 0, 0.1f); check(s.o.move[1] < 0.4f, "acelera poco a poco"); s.run(0.4f); check(s.o.move[1] > 0.48f && s.o.move[1] < 0.51f && s.o.move[0] == 0 && !s.o.run, "al paso entero con 28 grados, sin correr");
      s.lean(0, 34, 0, 0.1f); s.run(0.4f); const float jog = s.o.move[1]; check(s.o.run && jog > 0.6f && jog < 0.85f, "más: corre"); s.lean(0, 45, 0, 0.1f); s.run(0.1f); check(s.o.move[1] < 0.95f, "y tarda en coger velocidad"); s.run(5); check(s.o.move[1] > 0.95f && s.o.run, "a tope, mientras esté inclinado");
      s.lean(0, 0, 0, 0.15f); s.run(0.2f); check(s.o.move[1] == 0, "al enderezarlo se para"); s.lean(0, 25, 0, 0.1f); s.run(0.4f);
      s.pose[0] = &kRelax; s.thumb[0] = -1; s.run(0.12f); check(s.o.move[1] == 0 && !s.buttons(), "y al abrirlo también, sin tocar ningún botón"); }
    { Sim s; s.fist(0); s.lean(0, 0, 36, 0.15f); s.run(0.4f); check(s.o.move[0] > 0.48f && s.o.move[1] == 0 && !s.o.run, "a la derecha: de lado"); s.lean(0, 0, -24, 0.2f); s.run(0.5f); check(s.o.move[0] < -0.48f && s.o.move[1] == 0, "a la izquierda, igual");
      s.lean(0, -32, 6, 0.2f); s.run(0.5f); check(s.o.move[1] < -0.48f && s.o.move[0] == 0 && !s.o.run, "atrás: atrás, sin correr"); s.lean(0, 19, 26, 0.2f); s.run(0.5f); check(s.o.move[0] > 0.3f && s.o.move[1] > 0.3f, "en diagonal, los dos"); }
    { Sim s; s.fist(0); s.lean(0, 26, 12, 0.2f); s.run(0.5f); check(s.o.move[1] > 0.48f && s.o.move[0] == 0, "adelante algo torcido es adelante"); }
    for (float yaw : {-60.0f, 45.0f, 90.0f}) { Sim s; s.yaw[0] = yaw; s.fist(0); s.lean(0, 26, 6, 0.2f); s.run(0.5f); check(s.o.move[1] > 0.45f && std::fabs(s.o.move[0]) < 0.1f, "con el puño apuntando a " + std::to_string(int(yaw)) + " grados, adelante sigue siendo adelante"); }
    for (float roll : {0.0f, -45.0f, -140.0f}) { Sim s; s.roll[0] = roll; s.pose[0] = &kFist; s.run(1); const bool still = s.moved == 0; s.roll[0] = -90; s.run(0.3f); const bool up = s.moved == 0; s.lean(0, 26, 6, 0.2f); s.run(0.5f);
      check(still && up && s.o.move[1] > 0.48f && std::fabs(s.o.move[0]) < 0.1f, "cerrado torcido (" + std::to_string(int(roll)) + ") no anda; recto, sí, y hacia el mismo sitio"); }
    { Sim s; s.fist(0); s.lean(0, 10, 0, 0.1f); s.pose[0] = &kRelax; s.thumb[0] = -1; s.run(0.3f); s.fist(0); s.moved = 0; s.run(0.2f); const float a = s.o.move[1]; s.lean(0, 0, 0, 0.2f); s.run(0.3f); check(a > 0 && s.o.move[1] == 0, "cerrarlo ya algo inclinado no cambia el centro"); }
    { Sim s; s.fist(0); for (int i = 0; i < 72; ++i) s.yaw[0] += 1.0f, s.in.headYaw += 0.01745329f, s.run(1 / 72.0f); check(s.moved == 0, "girarse entero con el puño cerrado no anda"); }
    { Sim s; s.fist(0); s.slide(0, 0.15f, 0.1f, -0.2f, 0.4f); check(s.moved == 0, "mover el puño sin inclinarlo, tampoco"); }
    { Sim s; s.in.still = true; s.fist(0); s.lean(0, 25, 0, 0.2f); s.run(0.3f); check(s.moved == 0, "si el juego no deja andar, no anda"); }
    { Sim s; s.in.busy[0] = true; s.fist(0); s.lean(0, 25, 0, 0.2f); s.run(0.3f); check(s.moved == 0, "con algo cogido, mover la mano es para eso"); }
    { Sim s; s.pose[0] = &kRelax; s.run(0.3f); s.lean(0, 30, 0, 0.2f); s.run(0.3f); check(s.moved == 0, "con la mano sin cerrar no se anda"); }
    { Sim s; s.fist(0); s.lean(0, 25, 0, 0.2f); s.in.menu = true; s.run(0.3f); check(s.o.move[1] == 0 && !s.up, "un menú delante lo para"); s.in.menu = false; s.run(0.3f); check(s.o.move[1] == 0 && !s.buttons(), "y al cerrarlo no sale andando"); }
    { Sim s; s.fist(0); s.lean(0, 25, 0, 0.2f); s.run(0.4f); s.seen[0] = false; s.run(0.15f); check(s.o.move[1] > 0.45f, "un parpadeo de las cámaras no lo para"); s.seen[0] = true; s.run(0.1f); check(s.o.move[1] > 0.45f, "y al volver sigue"); s.seen[0] = false; s.run(0.5f); check(s.o.move[1] == 0, "sin ver la mano más rato, se para"); }

    const FakePose& open = kFakePoses[0];
    std::printf("girar: la palma derecha hacia abajo, ladeada\n");
    { Sim s; s.pose[1] = &open; s.run(1); s.lean(1, 0, 5, 0.2f); s.run(0.5f); check(s.quiet() && s.o.palm, "quieta o con un temblor, nada"); s.lean(1, 0, 48, 0.2f); s.run(0.6f); check(s.o.turn[0] > 0.8f, "a la derecha: gira"); s.run(3); check(s.o.turn[0] > 0.8f, "y sigue girando mientras tanto");
      s.lean(1, 0, 0, 0.15f); s.run(0.2f); check(s.o.turn[0] == 0, "plana otra vez: se queda donde está"); s.lean(1, 0, -21, 0.2f); s.run(0.6f); check(s.o.turn[0] < -0.8f && !s.buttons() && s.in.squat == 0, "a la izquierda basta con menos, y ni salta ni agacha"); s.pose[1] = &kFist; s.run(0.3f); check(s.o.turn[0] == 0, "al cerrarla se para"); }
    { Sim s; s.pose[1] = &open; s.run(0.4f); s.lean(1, 0, 30, 0.2f); s.run(0.3f); const float slow = s.o.turn[0]; s.lean(1, 0, 42, 0.2f); s.run(0.4f); check(slow > 0.1f && slow < 0.3f && s.o.turn[0] > slow + 0.15f, "más ladeada, más deprisa"); }
    { Sim s; s.pose[1] = &open; s.bank[1] = 42; s.run(1); check(s.quiet(), "abrirla ya ladeada no gira"); s.lean(1, 0, 8, 0.2f); s.run(0.3f); check(s.quiet() && s.o.palm, "al ponerla horizontal manda"); s.lean(1, 0, 42, 0.2f); s.run(0.4f); const float a = s.o.turn[0]; s.run(10); s.lean(1, 0, 0, 0.2f); s.run(0.2f); check(a > 0.5f && s.o.turn[0] == 0, "y el centro no se mueve de ahí"); }
    { Sim s; s.fist(1); s.run(0.3f); s.lean(1, 0, 45, 0.2f); s.lean(1, 0, -45, 0.4f); s.slide(1, 0.1f, -0.3f, 0, 0.5f); s.slide(1, 0, 0.3f, 0, 0.3f); check(s.quiet(), "con el puño cerrado ni gira, ni salta, ni agacha"); }
    { Sim s; s.gun(1, 1, 0.5f); s.in.armed = true; s.run(0.4f); s.draw = 0; s.lean(1, 0, 50, 0.2f); s.slide(1, 0, 0.2f, 0, 0.25f); s.slide(1, 0, -0.3f, 0, 0.4f); s.lean(1, 0, -50, 0.3f); check(s.quiet(), "con el arma en la mano, tampoco");
      s.thumb[1] = -1; s.roll[1] = 0; s.bank[1] = 0; s.pose[1] = &open; s.run(0.4f); s.lean(1, 0, 48, 0.2f); s.run(0.6f); check(s.o.turn[0] > 0.8f && !s.buttons(), "abriéndola, sí, y no la guarda"); }
    { Sim s; s.pose[1] = &open; s.roll[1] = -90; s.run(0.5f); s.lean(1, 0, 20, 0.2f); s.run(0.3f); check(s.quiet(), "de canto, nada"); }
    { Sim s; s.pose[1] = &open; s.run(0.4f); s.lean(1, 0, 32, 0.2f); s.in.menu = true; s.run(0.3f); check(s.o.turn[0] == 0, "en un menú no gira"); }
    { Sim s; s.pose[1] = &open; s.run(0.4f); s.lean(1, 0, 48, 0.2f); s.run(0.6f); s.seen[1] = false; s.run(0.15f); check(s.o.turn[0] > 0.8f, "un parpadeo de las cámaras no lo para"); s.run(0.4f); check(s.o.turn[0] == 0, "sin verla más rato, sí"); }
    { Sim s; s.fist(0); s.pose[1] = &open; s.run(0.4f); s.lean(0, 28, 0, 0.2f); s.lean(1, 0, 48, 0.2f); s.run(0.6f); check(s.o.move[1] > 0.48f && s.o.turn[0] > 0.8f && !s.buttons(), "se anda y se gira a la vez"); }

    std::printf("volar: la derecha abierta, con la palma hacia abajo\n");
    {
        const auto up = [&](Sim& s, float y) { s.slide(1, 0, y, 0, 0.4f); s.run(0.8f); return s.o.lift; };
        { Sim s; s.pose[1] = &open; s.run(0.4f); check(up(s, 0.2f) == 0, "sin el modo de volar, nada"); }
        { Sim s; s.in.mayFly = true; s.fist(0); s.pose[1] = &open; s.run(0.4f); up(s, 0.2f); s.lean(1, 0, 48, 0.2f); s.run(0.5f); check(s.o.lift == 0 && !s.offs && s.o.turn[0] > 0.8f, "en el suelo, con el puño cerrado, subir la derecha y girar no despega"); }
        { Sim s; s.in.mayFly = true; s.fist(0); s.run(0.3f); s.slide(0, 0, 0.14f, 0, 0.12f); s.run(0.2f); check(s.jump == 1 && !s.offs, "y el tirón del izquierdo salta, aunque el vuelo esté encendido"); }
        const auto palms = [&](Sim& s) { s.pose[0] = s.pose[1] = &open; s.roll[0] = s.roll[1] = 180; s.run(0.4f); };
        const auto both = [&](Sim& s, float y, float t) { for (int i = 0, n = int(t * 72); i < n; ++i) s.at[0][1] += y / n, s.at[1][1] += y / n, s.run(1 / 72.0f); };
        { Sim s; palms(s); both(s, 0.25f, 0.6f); check(!s.offs && s.quiet(), "las dos palmas arriba, sin el modo de volar, nada"); }
        { Sim s; s.in.mayFly = true; palms(s); s.run(2); check(!s.offs && s.quiet(), "con él, ponerlas no despega"); both(s, 0.06f, 2); check(!s.offs, "ni moverlas un poco"); both(s, 0.2f, 0.5f); check(s.offs == 1 && s.quiet(), "levantar las dos, sí, una vez y sin apretar nada"); both(s, 0.2f, 0.5f); both(s, -0.3f, 0.6f); check(s.offs == 1 && !s.lands, "y seguir moviéndolas no repite"); }
        { Sim s; s.in.mayFly = true; palms(s); s.slide(1, 0, 0.25f, 0, 0.5f); check(!s.offs, "levantar solo una, nada"); }
        { Sim s; s.in.mayFly = true; s.pose[0] = s.pose[1] = &open; s.run(0.4f); both(s, 0.25f, 0.5f); check(!s.offs, "con las palmas hacia abajo, tampoco"); }
        { Sim s; s.in.mayFly = true; s.pose[0] = s.pose[1] = &kFist; s.roll[0] = s.roll[1] = 180; s.run(0.4f); both(s, 0.25f, 0.5f); check(!s.offs, "ni con los puños cerrados"); }
        { Sim s; s.in.mayFly = true; palms(s); both(s, 0.25f, 0.5f); s.in.flying = true; s.run(0.3f);
          for (int i = 0; i < 29; ++i) s.roll[1] -= 180.0f / 29, s.run(1 / 72.0f);
          s.fist(0); s.run(0.5f); s.slide(1, 0, -0.25f, 0, 0.8f); check(s.o.lift == 0 && s.o.palm, "después, volver la palma y bajar el brazo a su sitio no baja al suelo"); s.run(0.6f);
          check(up(s, 0.15f) > 0.2f, "y desde ahí, subirla sube"); check(up(s, -0.30f) < -0.2f, "y bajarla baja");
          Sim z; z.in.mayFly = z.in.flying = true; palms(z); both(z, -0.2f, 0.5f); check(z.lands == 1 && !z.offs, "en el aire, bajar las dos palmas aterriza"); }
        { Sim s; s.in.mayFly = s.in.flying = true; s.pose[1] = &open; s.run(0.4f);
          const float a = up(s, 0.07f), b = up(s, 0.07f), c = up(s, 0.15f);
          std::printf("  a 7, 14 y 29 cm: %.2f, %.2f y %.2f\n", double(a), double(b), double(c));
          check(a > 0.05f && b > 2 * a && c > 0.97f, "más alta, más deprisa");
          check(std::fabs(up(s, -0.29f)) < 0.01f, "de vuelta al centro, quieto");
          const float d = up(s, -0.09f), e = up(s, -0.20f);
          check(d < -0.05f && e < 2 * d && e < -0.95f, "bajarla baja, igual");
          s.pose[1] = &kFist; s.run(0.4f); check(s.o.lift == 0, "cerrarla deja quieto en el aire"); check(s.buttons() == 0, "y no aprieta nada"); }
        // Pilotando el Vertibird, sentado: la mano a la altura del codo, y las piernas 14 cm más abajo
        const auto pilot = [&](Sim& s, float under) { s.in.flying = s.in.craft = true, s.in.head[1] = s.at[1][1] + under, s.pose[1] = &open, s.run(0.4f); };
        { Sim s; pilot(s, 0.47f); const float a = up(s, -0.06f), b = up(s, -0.07f);
          std::printf("  pilotando, 6 y 13 cm por debajo: %.2f y %.2f\n", double(a), double(b));
          check(a < -0.3f && b < -0.95f, "pilotando, bajarla un poco ya baja, y en 13 cm a tope"); check(up(s, 0.10f) == 0, "y volver un poco frena");
          check(up(s, 0.30f) > 0.5f && up(s, -0.33f) < -0.2f, "de subir a bajar no hace falta llegar a las piernas"); }
        { Sim s; pilot(s, 0.64f); s.lifted = 0; check(up(s, 0.13f) == 0 && s.lifted == 0, "levantarla de las piernas a su sitio no sube"); check(up(s, 0.15f) > 0.2f, "seguir subiéndola, sí");
          s.slide(1, 0, -0.26f, 0, 0.6f), s.run(0.8f); check(s.o.lift < -0.9f, "y dejarla otra vez en las piernas baja y aterriza"); }
        { Sim s; pilot(s, 0.47f); s.lifted = 0; s.slide(1, 0, -0.10f, 0, 12); check(s.lifted == 0, "el brazo que se cansa poco a poco no baja"); }
        { Sim s; pilot(s, 0.47f); s.lean(1, 0, 48, 0.3f); s.run(1); check(s.lifted == 0 && s.o.turn[0] > 0.8f, "y girar no sube ni baja"); }
        { Sim s; s.in.mayFly = s.in.flying = true; s.pose[1] = &open; s.roll[1] = 180; s.run(0.4f); check(up(s, 0.2f) == 0, "con la palma hacia arriba, nada"); }
        { Sim s; s.in.mayFly = s.in.flying = true; s.fist(0); s.pose[1] = &open; s.run(0.4f); s.lean(1, 0, 48, 0.3f); s.run(1); s.lean(1, 0, 0, 0.2f); s.run(0.4f); s.lean(1, 0, -30, 0.3f); s.run(1); check(s.lifted == 0 && s.o.turn[0] < -0.8f, "girar a los dos lados ni sube ni baja"); }
        { Sim s; s.in.mayFly = s.in.flying = true; s.pose[1] = &open; s.run(0.4f); up(s, 0.2f); s.in.menu = true; s.run(0.1f); check(s.o.lift == 0, "con un menú delante, quieto"); }
    }
    std::printf("despegar y aterrizar\n");
    {
        HandFlight f;
        float z = 100, vz = 0, top = 0;
        const auto fly = [&](float palm, float t) { for (int i = 0; i < int(t * 72); ++i) { const float l = f.update(z, palm, 1 / 72.0f); vz += (l * 700 - vz) * 5 / 72; z += vz / 72; top = std::max(top, vz); } };
        f.rise(z), fly(0, 3);
        std::printf("  sube %.0f cm, a %.0f cm/s como mucho\n", double((z - 100) / 0.7f), double(top / 0.7f));
        check(std::fabs(z - 128) < 2.5f && top < 45 && f.way == 0, "sube unos 40 cm, despacio, y ahí se queda");
        const float at = z;
        f.sink(), fly(0, 1);
        check(z < at - 30, "aterrizar baja");
        fly(0.1f, 0.1f);
        check(f.way == 0, "y mover la palma lo deja");
    }
    std::printf("la postura de descanso\n");
    {
        // Las manos de quien descansa torcido: el puño 18° adelante y 12° hacia dentro, la palma ladeada 25°
        Sim s; s.fist(0); s.pose[1] = &open; s.tip[0] = 18, s.bank[0] = 12, s.bank[1] = 25; s.run(1);
        HandCalibration c;
        HandRest r;
        const auto measure = [&](float t) { for (int i = 0; i < int(t * 72); ++i) { s.run(1 / 72.0f); c.tick(1 / 72.0f); if (c.update(s.in, r)) return true; } return false; };
        c.start();
        check(!measure(1.5f) && c.step() == HandCalibration::kHold, "hay que estar quieto un momento");
        check(measure(1.5f) && c.step() == HandCalibration::kDone, "y la mide");
        std::printf("  puño %.0f° y %.0f°, palma %.0f°\n", double(r.ahead * 57.3f), double(r.right * 57.3f), double(r.palm * 57.3f));
        Sim q; q.in.rest = r; q.tip[0] = 18, q.bank[0] = 12, q.bank[1] = 25; q.fist(0); q.pose[1] = &open; q.run(2);
        check(q.quiet() && q.o.palm, "con ella, las manos así no andan ni giran");
        q.lean(0, 18 + 28, 12, 0.2f); q.run(0.6f); check(q.o.move[1] > 0.45f && std::fabs(q.o.move[0]) < 0.15f, "inclinar el puño desde ahí anda recto");
        q.lean(0, 18, 12, 0.2f); q.run(0.4f); check(q.o.move[1] == 0, "de vuelta, se para");
        q.lean(1, 0, 25 + 45, 0.2f); q.run(0.6f); const float a = q.o.turn[0]; q.lean(1, 0, 25 - 32, 0.3f); q.run(0.8f); const float b = q.o.turn[0]; q.lean(1, 0, 25, 0.2f); q.run(0.3f);
        std::printf("  a los lados: %.2f y %.2f\n", double(a), double(b));
        check(a > 0.8f && b < -0.8f && q.o.turn[0] == 0, "y la palma gira igual a los dos lados");
        c.start(); s.pose[1] = &kFist; check(!measure(16) && c.step() == HandCalibration::kFail, "con la derecha cerrada no vale, y lo dice");
        c.tick(4); check(c.step() == HandCalibration::kOff, "y se quita solo");
    }
    std::printf("agacharse y levantarse, la palma derecha hacia abajo; saltar, el puño izquierdo\n");
    { Sim s; s.pose[1] = &open; s.run(0.4f); s.slide(1, 0, -0.09f, 0, 0.4f); s.run(0.2f); const float a = s.in.squat; s.slide(1, 0, -0.07f, 0, 0.3f); s.run(0.6f); const float b = s.in.squat;
      std::printf("     a 9 y 16 cm: %.2f y %.2f\n", double(a), double(b)); check(a > 0.12f && a < 0.4f && b > a + 0.25f && b < 0.8f && !s.buttons(), "bajarla agacha tanto como se baje");
      s.pose[1] = &kFist; s.run(0.3f); s.slide(1, 0, 0.25f, 0, 0.4f); s.run(2); check(std::fabs(s.in.squat - b) < 0.05f, "al cerrarla se queda a esa altura"); s.pose[1] = &open; s.run(0.4f); s.slide(1, 0, -0.25f, 0, 0.6f); s.run(0.3f); check(s.in.squat == 1, "y otra vez desde arriba, hasta abajo");
      s.slide(1, 0, 0.12f, 0, 0.4f); s.run(0.5f); check(s.in.squat > 0.1f && s.in.squat < 0.95f, "subirla levanta, también a medias"); s.slide(1, 0, 0.25f, 0, 0.4f); s.run(0.2f); check(s.in.squat == 0 && s.jump == 0, "hasta quedar de pie, sin saltar");
      s.run(0.6f); s.slide(1, 0, 0.12f, 0, 0.25f); s.run(0.3f); check(s.jump == 0, "de pie, subirla no salta"); s.slide(1, 0, -0.12f, 0, 0.4f); s.run(0.3f); check(s.in.squat < 0.6f, "y devolverla a su sitio, como mucho agacha un poco"); }
    { Sim s; s.fist(0); s.run(0.3f); s.slide(0, 0, 0.14f, 0, 0.15f); s.run(0.1f); check(s.jump == 1 && s.buttons() == 1, "un tirón del puño izquierdo hacia arriba: salta, una vez"); s.slide(0, 0, -0.14f, 0, 0.3f); s.run(0.5f); check(s.jump == 1, "y bajarlo, nada"); s.slide(0, 0, 0.14f, 0, 0.15f); s.run(0.1f); check(s.jump == 2, "otro, otra vez"); }
    { Sim s; s.fist(0); s.lean(0, 25, 0, 0.2f); s.run(0.5f); s.slide(0, 0, 0.14f, 0, 0.15f); s.run(0.05f); check(s.jump == 1 && s.o.move[1] > 0.45f, "andando también, sin dejar de andar"); }
    { Sim s; s.fist(0); s.run(0.3f); s.slide(0, 0, 0.15f, 0, 1); check(s.jump == 0, "subirlo despacio, no"); for (int i = 0; i < 10; ++i) s.slide(0, 0.01f, i & 1 ? 0.03f : -0.03f, 0, 0.25f); check(s.jump == 0, "ni el vaivén de andar"); }
    { Sim s; s.at[0][1] = 0.8f; s.roll[0] = -90; s.pose[0] = &kFist; s.slide(0, 0, 0.35f, 0, 0.4f); s.run(0.3f); check(s.jump == 0, "ni levantar el brazo con el puño cerrado hasta su sitio"); }
    { Sim s; s.pose[0] = &kRelax; s.run(0.3f); s.slide(0, 0, 0.2f, 0, 0.15f); s.run(0.2f); check(s.jump == 0, "ni con la mano abierta"); }
    { Sim s; s.pose[1] = &open; s.run(0.4f); s.slide(1, 0, -0.15f, 0, 2.0f); check(s.in.squat > 0.3f && !s.buttons(), "despacio, también"); }
    { Sim s; s.pose[1] = &open; s.run(0.4f); s.slide(1, 0, 0.12f, 0, 2.0f); check(s.quiet(), "subirla despacio estando de pie, nada"); }
    { Sim s; s.at[1][1] = 0.8f; s.pose[1] = &open; s.slide(1, 0, 0.35f, 0, 0.5f); s.run(0.5f); check(s.quiet(), "levantar la mano abierta hasta su sitio no salta"); }
    { Sim s; s.pose[1] = &open; s.run(0.4f); s.slide(1, 0, -0.45f, 0, 0.3f); s.run(0.3f); check(s.in.squat < 0.2f && !s.buttons(), "dejar caer el brazo de golpe no agacha"); }
    { Sim s; s.pose[1] = &open; s.run(0.4f); s.slide(1, 0.2f, 0, -0.2f, 0.4f); s.run(0.3f); check(s.quiet(), "moverla hacia los lados, tampoco"); }
    { Sim s; s.in.near = true; s.pose[1] = &open; s.run(0.4f); s.slide(1, 0, -0.2f, 0, 0.5f); s.run(0.2f); s.pose[1] = &kFist; s.run(0.3f); check(s.quiet() && s.o.grab[1], "bajarla hacia algo que se puede coger: lo coge y no agacha"); }
    { Sim s; s.in.seated = true; s.pose[1] = &open; s.run(0.8f); s.slide(1, 0, -0.15f, 0, 0.5f); s.run(0.5f); check(s.quiet(), "en una silla no agacha"); s.slide(1, 0, 0.12f, 0, 0.25f); s.run(0.3f); check(s.jump == 1, "y subirla de golpe levanta de ella"); }
    { Sim s; s.in.busy[1] = true; s.pose[1] = &open; s.run(0.4f); s.slide(1, 0, -0.2f, 0, 0.5f); check(s.quiet(), "ni con algo ya cogido"); }
    { Sim s; s.pose[1] = &open; s.in.menu = true; s.run(0.4f); s.slide(1, 0, -0.1f, 0, 0.2f); s.in.menu = false; s.slide(1, 0, -0.1f, 0, 0.2f); s.run(0.3f); check(s.quiet(), "ni al bajar el brazo cerrando un menú"); }
    { Sim s; s.pose[1] = &open; s.roll[1] = 180; s.run(0.4f); s.slide(1, 0, -0.2f, 0, 0.4f); s.slide(1, 0, 0.2f, 0, 0.3f); s.pose[0] = &open; s.slide(0, 0, -0.2f, 0, 0.4f); s.slide(0, 0, 0.2f, 0, 0.3f); check(s.quiet(), "con la palma hacia arriba, o con la izquierda, nada"); }
    { Sim s; s.pose[1] = &open; s.yaw[1] = 60; s.run(0.4f); s.slide(1, 0, -0.15f, 0, 0.5f); s.run(0.3f); check(s.in.squat > 0.3f, "con los dedos hacia un lado, delante del pecho, también"); }
    { Sim s; s.pose[1] = &open; s.run(0.4f); s.slide(1, 0, -0.08f, 0, 0.3f); s.seen[1] = false; s.run(0.1f); s.seen[1] = true; s.slide(1, 0, -0.08f, 0, 0.3f); s.run(0.3f); check(s.in.squat > 0.4f && !s.buttons(), "un parpadeo de las cámaras no lo corta"); }
    { Sim s; s.pose[1] = &open; for (int i = 0; i < 12; ++i) s.slide(1, i & 1 ? 0.1f : -0.1f, i & 1 ? 0.02f : -0.02f, 0, 0.4f); check(s.quiet(), "gesticular con la mano abierta, tampoco"); }

    std::printf("pulgar, con el puño cerrado\n");
    { Sim s; s.fist(0); s.run(0.05f); s.lift(0); s.run(0.2f); check(s.reload == 1 && s.buttons() == 1 && s.moved == 0, "un toque con el izquierdo: recarga"); }
    { Sim s; s.fist(1); s.lift(1); s.rest(1); s.run(0.05f); s.lift(1); s.run(0.2f); check(s.use == 1 && s.buttons() == 1, "con el derecho: usa"); }
    { Sim s; s.fist(0); s.fist(1); s.nudge(0, 0, -0.014f, 0.1f); s.nudge(1, 0.012f, -0.013f, 0.1f); s.run(0.5f); check(s.quiet(), "deslizarlo jugando ya no hace nada"); }
    { Sim s; for (int i = 0; i < 5; ++i) { s.roll[0] = s.roll[1] = -90; s.pose[0] = s.pose[1] = &kFist; s.thumb[0] = s.thumb[1] = 0; s.run(0.3f); s.pose[0] = s.pose[1] = &kRelax; s.thumb[0] = s.thumb[1] = -1; s.run(0.3f); } check(s.quiet(), "cerrar y abrir el puño no toca ningún botón"); }
    { Sim s; s.run(0.3f); s.pose[0] = &kGun; s.run(0.17f); s.pose[0] = &kFist; s.run(0.3f); check(s.vats == 0, "cerrar el izquierdo con el índice algo tarde no abre V.A.T.S."); }

    std::printf("sacar y guardar el arma\n");
    { Sim s; s.run(0.3f); s.gun(1, 1, 0.5f); check(s.draw == 1 && s.buttons() == 1, "pulgar arriba e índice estirado: la saca, una vez"); s.in.armed = true; s.run(0.5f);
      for (int i = 0; i < 3; ++i) { s.pose[1] = &kPull; s.run(0.15f); s.pose[1] = &kGun; s.run(0.15f); } check(s.fire == 3 && s.stow == 0, "el índice dispara, y no se guarda sola");
      s.thumb[1] = 2; s.run(0.5f); check(s.stow == 1 && s.fire == 3, "bajar el pulgar con el índice estirado: la guarda"); s.in.armed = false; s.run(0.2f); s.thumb[1] = 1; s.run(3); check(s.draw == 1, "subirlo antes de un segundo no la saca, ni se queda esperando"); s.thumb[1] = 2; s.run(0.3f); s.thumb[1] = 1; s.run(0.4f); check(s.draw == 2, "bajarlo y volver a subirlo, sí"); }
    { Sim s; s.run(0.3f); s.fist(1); s.run(0.5f); check(s.draw == 0, "con el puño cerrado no se saca"); }
    { Sim s; s.in.armed = true; s.gun(1, 1, 0.5f); s.thumb[1] = 2; s.run(0.3f); s.in.armed = false; s.pose[1] = &kRelax; s.run(1); s.gun(1, 1, 0.2f); check(s.stow == 1 && s.draw == 0, "relajar la mano tras guardarla, pasando por el gesto, no la saca"); s.pose[1] = &kRelax; s.run(0.2f); s.gun(1, 1, 0.5f); check(s.draw == 1, "hacerlo a propósito, sí"); }
    { Sim s; s.run(0.3f); s.tip[1] = 75; s.gun(1, 1, 1); check(s.draw == 0, "con el brazo colgando no sale"); s.lean(1, 10, 0, 0.3f); s.run(0.3f); check(s.draw == 1, "y al levantarlo, sí"); }
    { Sim s; s.in.armed = true; s.gun(1, 1, 0.5f); s.pose[1] = &kPull; s.thumb[1] = 2; s.run(0.3f); s.pose[1] = &kGun; s.run(1); check(s.stow == 0 && s.fire == 1, "sujetarla con el pulgar bajado al disparar no la guarda"); }
    { Sim s; s.in.armed = true; s.gun(1, 2, 1); check(s.stow == 0, "ni llevarla con el pulgar abajo desde el principio"); }
    { Sim s; s.in.menu = s.in.pointer = true; s.gun(1, 1, 0.5f); s.in.menu = s.in.pointer = false; s.run(0.5f); check(s.draw == 0, "señalar en un menú y cerrarlo no la saca"); }
    { Sim s; s.in.armed = true; s.gun(1, 1, 0.3f); s.pose[1] = &kFist; s.run(0.1f); s.thumb[1] = 0; s.push[1][0] = 0; s.run(0.2f); check(s.o.fire, "cerrar el índice aprieta el gatillo"); s.nudge(1, 0.012f, 0, 0.1f); s.run(0.2f); check(s.turned == 0, "y mientras, el pulgar no gira"); s.pose[1] = &kRelax; s.thumb[1] = -1; s.run(0.2f); s.fist(1); s.lean(1, 0, 40, 0.2f); s.run(0.2f); check(s.turned == 0 && !s.o.fire, "ni inclinar el puño"); }

    std::printf("el arma con las dos manos\n");
    { Sim s; s.in.armed = true; s.gun(1, 1, 0.4f); s.fist(0); s.in.support = true; s.lean(0, 30, 0, 0.2f); s.run(0.4f); check(s.moved == 0 && s.o.grab[0], "sujetándola, inclinar el puño no anda"); s.lift(0); s.rest(0); s.run(0.05f); s.lift(0); s.run(0.2f); s.pose[0] = &kGun; s.run(0.5f); s.pose[0] = &kPull; s.run(0.3f); check(!s.buttons(), "ni recarga, ni abre V.A.T.S.");
      s.pose[1] = &kPull; s.run(0.2f); s.pose[1] = &kGun; s.run(0.2f); check(s.fire == 1, "la derecha dispara igual"); s.pose[0] = &kFist; s.run(0.1f); s.seen[0] = false; s.run(0.25f); check(s.o.grab[0], "si una mano tapa a la otra un momento, no la suelta"); s.run(0.4f); check(!s.o.grab[0], "si es más rato, sí"); s.seen[0] = true; s.run(0.2f);
      s.in.support = false; s.run(0.3f); check(s.moved == 0, "al soltarla sin abrir el puño no sale andando"); s.pose[0] = &kRelax; s.thumb[0] = -1; s.tip[0] = 0; s.run(0.3f); s.fist(0); s.lean(0, 28, 0, 0.2f); s.run(0.4f); check(s.o.move[1] > 0.48f, "abrirlo y cerrarlo otra vez: anda"); }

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
