// f3info puntero: los menús con el láser de los dedos (world/menu_pointer), sin gafas. Señalar elige, pellizcar acepta lo que se
// señalaba, arrastrar pasa renglones y el índice toca de cerca. Las zonas de cada menú: f3info pantallas, titulo y red internet pausa.
#include <cmath>
#include <cstdio>
#include <string>

#include "world/compass.h"
#include "world/menu_pointer.h"

using namespace f3;

namespace {
int bad = 0;
void check(bool ok, const std::string& what) {
    std::printf("  %s  %s\n", ok ? "ok " : "MAL", what.c_str());
    bad += !ok;
}

// Un panel de 1 x 0,75 m a 2 m, con diez renglones, dos botones abajo y un valor con flechas
struct Sim {
    MenuHits hits;
    float m[16] = {1, 0, 0, 0, 0, 0.75f, 0, 0, 0, 0, 1, 0, 0, 1.5f, -2, 1};
    MenuPointer p;
    MenuPointer::Panel panel;
    MenuPointer::Ray ray;
    MenuPointer::Out o;
    float u = 0.5f, v = 0.5f, shake = 0;
    int clicks = 0, scrolled = 0, settled = -1, changes = 0, time = 0;
    float pan[2] = {0, 0};
    MenuHit last;
    Sim() {
        for (int i = 0; i < 10; ++i) hits.add(0.05f, 0.1f + i * 0.07f, 0.95f, 0.17f + i * 0.07f, MenuHit::kRow, i);
        hits.add(0.05f, 0.85f, 0.3f, 0.95f, MenuHit::kButton, 4), hits.add(0.35f, 0.85f, 0.6f, 0.95f, MenuHit::kButton, 5);
        hits.add(0.6f, 0.1f, 0.75f, 0.17f, MenuHit::kLess, 0), hits.add(0.75f, 0.1f, 0.95f, 0.17f, MenuHit::kMore, 0);
        panel.id = this, panel.model = m, panel.hits = &hits;
        ray.valid = true, ray.from[0] = 0.2f, ray.from[1] = 1.2f, ray.from[2] = -0.4f;
    }
    void run(float s) {
        for (int i = 0, n = int(std::lround(s * 72)); i < n; ++i, ++time) {
            const float a = shake * std::sin(float(time) * 1.9f), b = shake * std::cos(float(time) * 2.3f);
            const float at[3] = {u - 0.5f + a, 1.5f + (0.5f - v) * 0.75f + b, -2};
            float l = 0;
            for (int k = 0; k < 3; ++k) ray.dir[k] = at[k] - ray.from[k], l += ray.dir[k] * ray.dir[k];
            for (float& x : ray.dir) x /= std::sqrt(l);
            o = p.update(1 / 72.0f, ray, panel);
            clicks += o.click, scrolled += o.scroll;
            if (o.click) last = o.hit;
            if (o.settled >= 0) changes += settled != o.settled, settled = o.settled;
            pan[0] += o.pan[0], pan[1] += o.pan[1];
        }
    }
    void to(float x, float y, float s) {
        const int n = int(s * 72);
        const float dx = (x - u) / n, dy = (y - v) / n;
        for (int i = 0; i < n; ++i) u += dx, v += dy, run(1 / 72.0f);
    }
    void row(int i, float s = 0.3f) { to(0.4f, 0.135f + i * 0.07f, s), run(0.2f); }
};
}  // namespace

int punteroCommand(int, char**) {
    std::printf("señalar\n");
    { Sim s; s.row(3); check(s.o.on && s.o.hover && s.settled == 3 && !s.clicks, "el renglón señalado queda elegido"); check(std::fabs(s.o.at[0] + 0.1f) < 0.01f && std::fabs(s.o.at[2] + 2) < 1e-3f, "el punto cae en el panel, donde apunta el dedo"); }
    { Sim s; s.row(3); s.changes = 0, s.shake = 0.006f; s.run(3); check(s.changes == 0 && s.settled == 3, "el temblor de la mano no cambia de renglón"); }
    { Sim s; s.v = 2; s.run(0.3f); check(!s.o.on, "fuera del panel no hay nada"); s.ray.dir[2] = 1; }
    { Sim s; s.ray.valid = false; s.run(0.2f); check(!s.o.on, "sin ver la mano, tampoco"); }

    std::printf("pellizcar\n");
    { Sim s; s.row(4); s.ray.press = true; s.run(0.1f); check(s.clicks == 1 && s.last.kind == MenuHit::kRow && s.last.index == 4, "acepta al momento, una vez"); s.run(1); s.ray.press = false; s.run(0.2f); check(s.clicks == 1, "mantenido no repite"); }
    { Sim s; s.row(4); s.to(0.4f, 0.135f + 4 * 0.07f + 0.045f, 0.05f); s.ray.press = true; s.run(0.05f); check(s.clicks == 1 && s.last.index == 4, "si al juntar los dedos se va un poco, vale el de antes"); }
    { Sim s; s.u = 0.45f, s.v = 0.9f; s.run(0.3f); s.ray.press = true; s.run(0.1f); check(s.clicks == 1 && s.last.kind == MenuHit::kButton && s.last.index == 5, "los botones de abajo se pulsan"); }
    { Sim s; s.ray.press = true; s.row(2); check(s.clicks == 0, "entrar ya pellizcando no pulsa"); }
    { Sim s; s.u = 0.85f, s.v = 0.135f; s.run(0.3f); s.ray.press = true; s.run(0.1f); check(s.clicks == 1 && s.last.kind == MenuHit::kMore, "la flecha de un valor lo cambia"); s.run(1); check(s.clicks > 4 && s.clicks < 9, "y mantenida, sigue"); }
    { Sim s; s.panel.busy = true; s.row(4); s.ray.press = true; s.run(0.1f); check(s.clicks == 0 && s.settled < 0, "con la imagen por cambiar no se pulsa la de antes"); }
    { Sim s; s.row(4); s.ray.press = true; s.run(0.1f); int other = 0; s.panel.id = &other; s.run(0.3f); check(s.clicks == 1, "el menú que se abre no recibe ese pellizco"); }

    std::printf("arrastrar\n");
    { Sim s; s.hits.step = 0.07f; s.row(6); s.ray.press = true; s.run(0.1f); check(s.clicks == 0, "en una lista larga se espera a soltar"); s.ray.press = false; s.run(0.1f); check(s.clicks == 1 && s.last.index == 6, "y al soltar, acepta"); }
    { Sim s; s.hits.step = 0.07f; s.row(8); s.ray.press = true; s.run(0.05f); s.to(0.4f, 0.135f + 5 * 0.07f, 0.4f); s.run(0.3f); s.ray.press = false; s.run(0.1f); check(s.scrolled == 3 && s.clicks == 0, "subir la mano tres renglones baja la lista tres, sin aceptar"); }
    { Sim s; s.hits.all.clear(), s.hits.map[0] = 2, s.hits.map[1] = 2; s.run(0.2f); s.ray.press = true; s.run(0.05f); s.to(0.7f, 0.5f, 0.4f); s.run(0.4f); check(std::fabs(s.pan[0] - 0.1f) < 0.025f && std::fabs(s.pan[1]) < 0.01f, "el mapa va con el dedo"); }
    { Sim s; s.hits.all.clear(), s.hits.add(0.1f, 0.4f, 0.9f, 0.6f, MenuHit::kSlide, 0); s.run(0.2f); s.ray.press = true; s.to(0.3f, 0.5f, 0.3f); s.run(0.3f); check(std::fabs(s.o.slide - 0.25f) < 0.02f && !s.clicks, "la ganzúa se pone donde se señala"); }

    std::printf("tocar\n");
    {
        Sim s;
        // La pantalla de la muñeca: 7,7 x 5,5 cm a 35 cm de la cara, mirando hacia atrás
        const float w[16] = {0.077f, 0, 0, 0, 0, 0.055f, 0, 0, 0, 0, 1, 0, 0, 1.3f, -0.35f, 1};
        for (int i = 0; i < 16; ++i) s.m[i] = w[i];
        s.panel.near = true, s.ray.finger = true;
        const auto finger = [&](float u, float v, float high) {
            s.ray.tip[0] = (u - 0.5f) * 0.077f, s.ray.tip[1] = 1.3f + (0.5f - v) * 0.055f, s.ray.tip[2] = -0.35f + high;
            s.ray.point[0] = 0, s.ray.point[1] = 0, s.ray.point[2] = -1;
            s.o = s.p.update(1 / 72.0f, s.ray, s.panel);
            s.clicks += s.o.click;
            if (s.o.click) s.last = s.o.hit;
        };
        for (int k = 0; k < 30; ++k) finger(0.4f, 0.135f + 5 * 0.07f, 0.06f);
        check(s.o.on && s.o.close && s.o.hit.index == 5 && !s.clicks, "de cerca apunta el índice");
        for (int k = 0; k < 20; ++k) finger(0.4f, 0.135f + 5 * 0.07f, 0.06f - 0.003f * float(k));
        check(s.clicks == 1 && s.last.index == 5, "tocar la pantalla acepta");
        for (int k = 0; k < 20; ++k) finger(0.4f, 0.135f + 5 * 0.07f, k % 2 ? 0.004f : 0.012f);
        check(s.clicks == 1, "un toque que tiembla cuenta uno");
        for (int k = 0; k < 20; ++k) finger(0.4f, 0.135f + 5 * 0.07f, 0.05f);
        for (int k = 0; k < 20; ++k) finger(0.4f, 0.135f + 5 * 0.07f, 0.002f);
        check(s.clicks == 2, "levantar y volver a tocar, otro");
    }

    std::printf("pie y listas\n");
    {
        const auto feet = [](const std::string& t) {
            MenuHits h;
            h.footer(t, 0, 1, [](size_t i) { return float(i) / 100; });
            std::string all;
            for (const MenuHit& b : h.all) all += t.substr(size_t(std::lround(b.x0 * 100)), size_t(std::lround((b.x1 - b.x0) * 100))) + "=" + std::to_string(b.index) + ";";
            return all;
        };
        const std::string a = feet("A: ACCEPT  Y: DELETE  B: RESUME"), b = feet("STICK: MOVE  A: TURN  B: EXIT"), c = feet("TRIES: 4   A: TRY   B: EXIT"), d = feet("CAPS: YOU 12  THEM 30");
        std::printf("     %s | %s | %s | %s\n", a.c_str(), b.c_str(), c.c_str(), d.c_str());
        check(a == "A: ACCEPT=4;Y: DELETE=8;B: RESUME=5;" && b == "A: TURN=4;B: EXIT=5;" && c == "A: TRY=4;B: EXIT=5;" && d.empty(), "cada letra del pie es un botón");
    }
    {
        KeptScroll k;
        check(k.place("a", 7, 6, 20, 0, 4) == 4 && k.place("a", 4, 6, 20, 0, 1) == 4 && k.place("a", 9, 6, 20, 0, 6) == 4, "elegir uno que se ve no mueve la lista");
        check(k.place("a", 10, 6, 20, 0, 7) == 5 && k.place("a", 13, 6, 20, 3, 0) == 8 && k.place("a", 13, 6, 20, 3, 0) == 8, "arrastrar, sí, y solo lo arrastrado");
        check(k.place("a", 19, 6, 20, 90, 0) == 14 && k.place("b", 0, 6, 3, 90, 0) == 0, "sin salirse, y otra lista empieza de nuevo");
    }

    std::printf("salud junto a la mano\n");
    {
        const float eye[3] = {0, 1.6f, 0};
        float worst = 0, tilt = 0, face = 1, low = 1;
        for (int i = 0; i < 60; ++i) {
            HandHealth h;
            float m[16];
            // Por todas partes delante del cuerpo, con el antebrazo en cualquier dirección
            const float a = float(i) * 0.7f, wrist[3] = {0.3f * std::sin(a), 1.1f + 0.3f * std::sin(a * 1.7f), -0.35f - 0.15f * std::cos(a)};
            const float elbow[3] = {wrist[0] - 0.2f * std::cos(a * 2.1f), wrist[1] - 0.15f * std::sin(a * 1.3f), wrist[2] + 0.2f * std::sin(a * 2.1f)};
            if (!h.place(elbow, wrist, eye, 0.014f, m)) { worst = 1; continue; }
            float b[4], mid[3], to[3], l = 0, near = 0;
            CompassView::healthBox(b);
            for (int k = 0; k < 3; ++k) mid[k] = m[k] * (b[0] + b[2] / 2) + m[4 + k] * (b[1] + b[3] / 2) + m[12 + k], to[k] = eye[k] - mid[k], l += to[k] * to[k], near += (mid[k] - wrist[k]) * (mid[k] - wrist[k]);
            worst = std::max(worst, std::sqrt(near));
            tilt = std::max(tilt, std::fabs(m[1]) / std::hypot(m[0], m[2]));
            face = std::min(face, (m[8] * to[0] + m[9] * to[1] + m[10] * to[2]) / std::sqrt(l));
            low = std::min(low, -m[5]);  // el lienzo va hacia abajo: su -y, hacia arriba
        }
        check(worst < 0.21f, "siempre al lado de la mano");
        check(tilt < 1e-3f && low > 0, "nunca se tuerce, gire como gire la muñeca");
        check(face > 0.999f, "y mira a los ojos");
    }
    std::printf("%s\n", bad ? "HAY FALLOS" : "TODO BIEN");
    return bad ? 1 : 0;
}
