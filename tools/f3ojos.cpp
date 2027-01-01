// f3info ojos: comprueba lo que hace que se pinten los dos ojos de una vez (world/stereo_math.h) y la resolución que se adapta
// sola (world/render_scale.h). No necesita los datos del juego.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <random>
#include <vector>

#include "../android/frustum.h"
#include "world/render_scale.h"
#include "world/draw_lists.h"
#include "world/stereo_math.h"

namespace {

int bad = 0;
void check(bool ok, const char* what) {
    std::printf("  %s  %s\n", ok ? "bien" : "MAL ", what);
    bad += !ok;
}

void drawLists() {
    struct Shape { bool hair, blend, cut = false; };
    f3::DrawLists lists;
    bool same = true;
    for (unsigned mask = 0; mask < 16; ++mask) {
        std::vector<Shape> shapes;
        for (unsigned k = 0; k < 4; ++k)
            if (mask & (1u << k)) shapes.push_back({bool(k & 2), bool(k & 1)});
        lists.begin(2);
        lists.add(3, 0, shapes);
        lists.add(5, 1, std::vector<Shape>{{false, true}, {true, false}, {false, false}, {false, true, true}});
        lists.add(9, 0, shapes);
        const std::vector<std::size_t> both{3, 5, 9}, single{5};
        same &= lists.opaque == ((mask & 1) ? both : single);
        same &= lists.blend == ((mask & 2) ? both : single);
        same &= lists.hair == ((mask & 12) ? both : single);
        same &= lists.cut == single;  // lo macizo con mezcla, en su lista y no en la de transparentes
    }
    check(same, "orden y selección de opacos, pelo y transparentes en 16 combinaciones, con modelos repetidos");
}

struct M { float m[16]; };
M mul(const M& a, const M& b) {
    M o{};
    for (int c = 0; c < 4; ++c)
        for (int r = 0; r < 4; ++r)
            for (int k = 0; k < 4; ++k) o.m[c * 4 + r] += a.m[k * 4 + r] * b.m[c * 4 + k];
    return o;
}
// Como projection() y viewFromPose() de main.cpp, con los ángulos en tangentes y la cabeza girada en dos ejes
M perspective(float l, float r, float d, float u, float n, float f) {
    M p{};
    p.m[0] = 2 / (r - l), p.m[5] = 2 / (u - d), p.m[8] = (r + l) / (r - l), p.m[9] = (u + d) / (u - d);
    p.m[10] = -(f + n) / (f - n), p.m[11] = -1, p.m[14] = -2 * f * n / (f - n);
    return p;
}
M viewOf(float yaw, float pitch, const float at[3]) {
    const float cy = std::cos(yaw), sy = std::sin(yaw), cp = std::cos(pitch), sp = std::sin(pitch);
    const float ax[3][3] = {{cy, 0, -sy}, {sy * sp, cp, cy * sp}, {sy * cp, -sp, cy * cp}};
    M v{};
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) v.m[c * 4 + r] = ax[r][c];
        v.m[12 + r] = -(ax[r][0] * at[0] + ax[r][1] * at[1] + ax[r][2] * at[2]);
    }
    v.m[15] = 1;
    return v;
}
template <class A, class B, class C> void apply(const A* m, const B* p, C* out) {
    for (int r = 0; r < 4; ++r) out[r] = C(m[r] * p[0] + m[4 + r] * p[1] + m[8 + r] * p[2] + m[12 + r] * p[3]);
}

void eyes() {
    std::printf("del ojo izquierdo al derecho\n");
    std::mt19937 rng(7);
    auto in = [&](float a, float b) { return std::uniform_real_distribution<float>(a, b)(rng); };
    double worst[2] = {0, 0}, was = 0, depth = 0, depthWas = 0, matrix = 0;
    int points = 0, wrong = 0, seen = 0;
    for (int n = 0; n < 4000; ++n) {
        const bool ext = n & 1;
        const float nearZ = ext ? 0.1f : 0.05f, farZ = ext ? 3000.0f : 400.0f;
        const float yaw = in(-3, 3), pitch = in(-1.2f, 1.2f), cant = n % 8 == 0 ? 0.05f : 0.0f;  // y con las pantallas giradas
        const float head[3] = {in(-2, 2), in(1, 2), in(-2, 2)}, half = in(0.028f, 0.036f);
        const float ex[3] = {std::cos(yaw) * half, 0, -std::sin(yaw) * half};
        const float a0[3] = {head[0] - ex[0], head[1], head[2] - ex[2]}, a1[3] = {head[0] + ex[0], head[1], head[2] + ex[2]};
        const M p0 = perspective(-1.38f, 0.84f, -1.43f, 0.97f, nearZ, farZ), p1 = perspective(-0.84f, 1.38f, -1.43f, 0.97f, nearZ, farZ);
        const M v0 = viewOf(yaw + cant, pitch, a0), v1 = viewOf(yaw - cant, pitch, a1);
        double fix[16], same[16];
        f3::eyeToEye(p0.m, v0.m, p1.m, v1.m, fix);
        f3::eyeToEye(p0.m, v0.m, p0.m, v0.m, same);
        float ff[16], fs[16];
        for (int i = 0; i < 16; ++i) ff[i] = float(fix[i]), fs[i] = float(same[i]);
        // El mundo del juego: 70 unidades por metro, lejos del origen, girado
        M w{};
        const float s = 1 / 70.0f, t = in(-3, 3);
        w.m[0] = s * std::cos(t), w.m[2] = -s * std::sin(t), w.m[4] = -s * std::sin(t), w.m[6] = -s * std::cos(t), w.m[9] = s, w.m[15] = 1;
        const float at[3] = {in(-90000, 90000), in(-90000, 90000), in(0, 15000)};
        for (int r = 0; r < 3; ++r) w.m[12 + r] = -(w.m[r] * at[0] + w.m[4 + r] * at[1] + w.m[8 + r] * at[2]);
        const M l = mul(mul(p0, v0), w), rr = mul(mul(p1, v1), w);
        M made;
        f3::eyeMatrix(fix, l.m, made.m);
        const Frustum fr(rr.m), fm(made.m);
        for (int k = 0; k < 50; ++k, ++points) {
            const float reach = k % 5 == 0 ? 60.0f : k % 5 == 1 ? 300.0f : 20000.0f;
            const float q[4] = {at[0] + in(-reach, reach), at[1] + in(-reach, reach), at[2] + in(-reach, reach), 1};
            float a[4], b[4], c[4];
            apply(l.m, q, a), apply(rr.m, q, b), apply(made.m, q, c);
            const float r = in(1, 400);
            seen += fr.sphere(q, r), wrong += fr.sphere(q, r) != fm.sphere(q, r);
            if (b[3] < 0.25f || std::fabs(b[0]) > b[3] || std::fabs(b[1]) > b[3]) continue;
            const float one[4] = {a[0], a[1], 1, a[3]};  // lo que hace TO_EYE
            float g[4], h[4];
            apply(ff, one, g), apply(fs, one, h);
            // Lo exacto, en doble precisión: con lo que se compara tanto lo de antes (b) como lo de ahora (g)
            double t0[4], t1[4], t2[4], e[4];
            const double qd[4] = {q[0], q[1], q[2], 1};
            apply(w.m, qd, t0), apply(v1.m, t0, t1), apply(p1.m, t1, t2);
            std::copy(t2, t2 + 4, e);
            auto pixels = [](const auto* x, const auto* y) {
                return std::max(std::fabs(double(x[0]) / x[3] - double(y[0]) / y[3]) * 840, std::fabs(double(x[1]) / x[3] - double(y[1]) / y[3]) * 880);
            };
            worst[0] = std::max(worst[0], double(pixels(h, a))), worst[1] = std::max(worst[1], pixels(g, e)), was = std::max(was, pixels(b, e));
            matrix = std::max(matrix, pixels(c, e));
            // La profundidad, en metros
            auto metres = [&](const auto* x) { return double(p1.m[14]) / (double(x[2]) / double(x[3]) + double(p1.m[10])); };
            if (b[3] < 20) depth = std::max(depth, std::fabs(metres(g) - e[3]) / e[3]), depthWas = std::max(depthWas, std::fabs(metres(b) - e[3]) / e[3]);
        }
    }
    std::printf("  %d puntos; el que más se va de lo exacto: derecho %.3f píxeles (antes, %.3f), con la matriz entera %.3f; profundidad %.3f%% (antes, %.3f%%); %d a la vista, %d distintos\n",
                points, worst[1], was, matrix, depth * 100, depthWas * 100, seen, wrong);
    check(worst[0] < 0.01, "el ojo izquierdo no cambia");
    check(worst[1] < was * 1.25, "el derecho queda tan en su sitio como con su propia matriz");
    check(matrix < was * 1.25, "y la matriz entera, también");
    check(depth < depthWas * 1.25, "la profundidad es igual de buena");
    check(seen > 1000 && wrong < seen / 500, "ve lo mismo que veía");
}

void scale() {
    std::printf("resolución que se adapta sola\n");
    // Una gráfica con un gasto fijo y otro que va con los píxeles. La medida cambia una vez por segundo: es lo peor que puede pasar
    struct Run { float last, least; int changes; double over; };
    auto run = [](const std::function<float(double)>& full, double seconds, float period) {
        f3::RenderScale r;
        std::vector<float> past;
        Run out{1, 1, 0, 0};
        for (int i = 0; i < int(seconds * 72); ++i) {
            const double now = 100 + i / 72.0;
            const float ms = full(now - 100) * (0.25f + 0.75f * r.value() * r.value());
            past.push_back(ms);
            if (r.due(now)) out.changes += r.update(now, past[size_t(i / 72 * 72)], period);
            out.least = std::min(out.least, r.value());
            out.over += now - 100 > 6 && ms > period ? 1 / 72.0 : 0;
        }
        out.last = r.value();
        return out;
    };
    const float hz72 = 13.89f;
    const Run light = run([](double) { return 9.0f; }, 30, hz72);
    check(light.changes == 0, "si sobra, no se toca");
    const Run near = run([](double) { return 12.7f; }, 30, hz72);
    check(near.changes == 0, "ni cuando va llena sin pasarse: ahí el sistema aún le sube la velocidad");
    const Run heavy = run([](double) { return 17.0f; }, 30, hz72);
    std::printf("  a 17 ms: se queda en %.2f, %d cambios, %.1f s pasada de tiempo\n", heavy.last, heavy.changes, heavy.over);
    check(heavy.last < 0.95f && heavy.last >= 0.8f && heavy.changes <= 3 && heavy.over < 0.5, "si no llega, baja lo justo y se queda ahí");
    const Run awful = run([](double) { return 40.0f; }, 30, hz72);
    check(std::fabs(awful.last - f3::RenderScale::kMin) < 1e-4f, "nunca por debajo del 70 %");
    {
        // Con SpaceWarp hay 27,8 ms, doblen las gafas el periodo o no; y al quitarlo, otra vez 13,9
        f3::frameBudget(11.111, false);  // las gafas, al abrir el juego: no debe quedarse con este
        const float title = f3::frameBudget(13.889, false), doubled = f3::frameBudget(27.778, true), same = f3::frameBudget(13.889, true), late = f3::frameBudget(27.778, false);
        check(std::fabs(f3::frameBudget(11.111, true) - 22.222f) < .01f && std::fabs(f3::frameBudget(22.222, true) - 22.222f) < .01f, "a 90 Hz, también");
        check(std::fabs(title - 13.889f) < .01f && std::fabs(doubled - 27.778f) < .01f && std::fabs(same - 27.778f) < .01f &&
              std::fabs(late - 13.889f) < .01f, "lo que tiene la gráfica con SpaceWarp y sin él");
        f3::RenderScale r;  // al norte de Megatón, medido: 28,5 ms
        for (double t = 0; t < 10; t += 1 / 36.0)
            if (r.due(t)) r.update(t, 28.5f * r.value() * r.value(), doubled);
        check(r.value() < 0.99f && r.value() > 0.85f, "con 27,8 ms y la gráfica a tope, baja lo justo");
        // En Springvale, medido: el sistema frena la gráfica para que ronde los 20 ms, se pinte lo que se pinte
        f3::RenderScale calm;
        calm.setLeast(f3::RenderScale::kMinWarp);
        int changes = 0;
        for (double t = 0; t < 60; t += 1 / 36.0)
            if (calm.due(t)) changes += calm.update(t, 20.4f + 1.3f * float(std::sin(t)), doubled);
        check(changes == 0 && calm.value() > 0.999f, "si el sistema la frena a 20 ms, la imagen sigue entera");
        for (double t = 60; t < 90; t += 1 / 36.0)
            if (calm.due(t)) calm.update(t, 40, doubled);
        check(std::fabs(calm.value() - f3::RenderScale::kMinWarp) < 1e-4f, "con SpaceWarp, siempre entera");
        calm.setLeast(f3::RenderScale::kMin);
        for (double t = 90; t < 120; t += 1 / 36.0)
            if (calm.due(t)) calm.update(t, 40, title);
        const float low = calm.value();
        calm.setLeast(f3::RenderScale::kMinWarp);
        check(low < 0.71f && calm.value() > 0.999f, "al volver de un menú a SpaceWarp, sube en el acto");
        // Con una imagen de cada tamaño: solo esos tamaños, sin ir y venir, y sin pasarse de tiempo si basta con el menor
        using R = f3::RenderScale;
        bool sizes = true, settles = true, fits = true;
        for (float ms = 15; ms < 60; ms += 0.5f) {
            R w;
            w.setLeast(R::kMin);
            for (double t = 0; t < 10; t += 1 / 72.0)
                if (w.due(t)) w.update(t, 40, title);  // al 70 %, por un menú
            int moves = 0;
            for (double t = 10; t < 80; t += 1 / 36.0) {
                w.setLeast(R::kMinWhole, R::kWholeSteps);
                const float was = w.value(), cost = ms * (0.25f + 0.75f * was * was);
                sizes &= was > 0.999f || std::any_of(std::begin(R::kWhole), std::end(R::kWhole), [&](float s) { return std::fabs(s - was) < 1e-3f; });
                if (w.due(t)) moves += w.update(t, cost, doubled);
                if (t > 40 && ms * (0.25f + 0.75f * R::kMinWhole * R::kMinWhole) < doubled * R::kFull) fits &= cost <= doubled * R::kFull + 0.01f;
            }
            settles &= moves <= 4;
        }
        check(sizes, "con imágenes enteras, solo los tamaños que hay");
        check(settles && fits, "y se queda en el que cabe, sin ir y venir");
        // Las gafas le dan a la gráfica el reloj más bajo con el que tarda unos 20 ms (medido volando: 19,2 ms a 593 MHz, 17,6 a 529).
        // work: lo que costaría la imagen entera a 640
        struct Flight { float last; int moves; double over, mean; };
        auto fly = [&](const std::function<float(double)>& work, bool clocked, double seconds, double door = -1) {
            static constexpr float kClocks[] = {285, 317, 350, 421, 456, 492, 545, 599, 640};
            R w;
            w.setLeast(R::kMinWhole, R::kWholeSteps);
            for (double t = 0; t < 10; t += 1 / 36.0)
                if (w.due(t)) w.update(t, 40, doubled);  // al 80 %, por un sitio cargado
            Flight f{0, 0, 0, 0};
            float clock = 640, seen = 20, mhz = 640;
            for (int i = 0; i < int(seconds * 36); ++i) {
                const double t = 10 + i / 36.0;
                if (door >= 0 && t - 10 >= door) w.arrive(), door = -1;
                const float cost = work(t - 10) * (0.25f + 0.75f * w.value() * w.value());
                float want = 640;
                for (float c : kClocks) if (cost * 640 / c <= 20.5f) { want = c; break; }
                if (i % 4 == 0) clock = want;
                const float ms = cost * 640 / clock;
                f.over += t > 14 && ms > doubled ? 1 / 36.0 : 0;
                f.mean += w.value() / (seconds * 36);
                seen += (ms - seen) * 0.2f, mhz = clock;  // el tiempo llega con retraso; el reloj, no
                if (w.due(t)) f.moves += clocked ? w.update(t, seen, doubled, mhz, R::kClockHigh) : w.update(t, seen, doubled);
            }
            f.last = w.value();
            return f;
        };
        const auto steady = [](double t) { return 24.0f + 0.8f * float(std::sin(t * 2)); };  // 17,5 ms al 80 %: lo medido
        const Flight before = fly(steady, false, 90), now = fly(steady, true, 90);
        std::printf("  volando como se midió: antes se quedaba en %.2f; contando el reloj, %.2f, %d cambios, %.1f s pasada de tiempo\n", before.last, now.last, now.moves, now.over);
        check(before.last < 0.81f && now.last > 0.89f && now.moves <= 2 && now.over < 0.1, "si el reloj está bajo, sobra más de lo que dicen los ms");
        int restless = 0;
        double behind = 0, worse = 0;
        for (float ms = 14; ms < 40; ms += 0.5f) {
            const auto load = [&](double t) { return ms * (1 + 0.06f * float(std::sin(t * 1.3)) + 0.05f * float(std::sin(t * 0.21))); };
            const Flight a = fly(load, false, 120), b = fly(load, true, 120);
            restless = std::max(restless, b.moves), behind = std::max(behind, b.over - a.over), worse = std::max(worse, a.mean - b.mean);
        }
        std::printf("  en 120 s con cualquier carga, %d cambios como mucho, %.1f s más pasada de tiempo y %.3f menos de resolución\n", restless, behind, worse);
        check(restless <= 8 && behind < 1.5 && worse < 0.01, "y no se pasa el rato subiendo y bajando, ni va peor");
        // La ciudad, que va y viene alrededor de lo que cabe, y luego un interior al que le sobra casi todo: lo medido el 1 de enero,
        // 12 a 17 ms al 80 % con el reloj a 500. Allí tiene que subir en unos segundos, aunque en la ciudad tocase esperar
        const auto town = [](double t) { return 25.5f + 5.5f * (std::fmod(t, 24.0) < 8 ? -1.0f : 1.0f) + 0.6f * float(std::sin(t * 2)); };
        const auto room = [](double t) { return 15.0f + 2.5f * float(std::sin(t * 0.7)); };
        double wait = 0;
        for (int cut = 90; cut < 130; cut += 3) {
            double entire = 0;
            for (int s = 5; s <= 90 && !entire; s += 5)
                if (fly([&](double t) { return t < cut ? town(t) : room(t); }, true, cut + s, cut).last > 0.999f) entire = s;
            wait = std::max(wait, entire ? entire : 99);
        }
        std::printf("  de la ciudad a un interior, entera en %.0f s como mucho\n", wait);
        check(wait <= 15, "donde sobra de verdad, sube enseguida");
        // Mirar al suelo y a la ciudad cada pocos segundos: que no cambie de tamaño a cada vistazo
        int looks = 0;
        for (double every = 4; every <= 20; every += 2)
            looks = std::max(looks, fly([&](double t) { return std::fmod(t, every) < every / 2 ? 13.0f : 32.0f; }, true, 120).moves);
        std::printf("  mirando al suelo y a la ciudad sin parar 120 s, %d cambios como mucho\n", looks);
        check(looks <= 10, "y al mirar de un lado a otro no baila");
    }
    {
        // El calor, en unas gafas de mentira: tienden a un calor que sale de lo que se pinta y del sitio, en unos minutos
        using R = f3::RenderScale;
        struct Hot { float top, last, least; int moves; };
        auto play = [](const std::function<float(double)>& room, double minutes) {
            f3::HeatGuard guard;
            R r;
            float heat = 0.35f;
            Hot h{0, 1, 1, 0};
            for (double t = 0; t < minutes * 60; t += 0.25) {
                r.setLeast(R::kMinWhole, R::kWholeSteps);
                const float s = r.value();
                heat += (room(t) + 0.45f * s * s - heat) * float(0.25 / 180);
                if (std::fmod(t, 10.0) < 0.2 && guard.update(t, std::round(heat * 100) / 100, 0)) ++h.moves, r.setMost(guard.most());
                if (r.due(t)) r.update(t, 12, 27.8f);  // a la gráfica le sobra tiempo: por ella, entera
                h.top = std::max(h.top, heat), h.last = r.value(), h.least = std::min(h.least, r.value());
            }
            return h;
        };
        const Hot usual = play([](double) { return 0.08f; }, 60);
        check(usual.moves == 0 && usual.last > 0.999f, "con el calor de siempre (53 %), la resolución no se toca");
        const Hot warm = play([](double) { return 0.24f; }, 60);
        std::printf("  en un sitio caluroso: %.0f %% como mucho (entera llegaría al 69), resolución %.2f, %d cambios en una hora\n", 100 * double(warm.top), warm.last, warm.moves);
        check(warm.top < 0.67f && warm.least < 0.91f && warm.moves <= 12, "si pasa del límite, baja un tamaño y se enfría");
        const Hot burning = play([](double) { return 0.5f; }, 60);
        check(std::fabs(burning.last - 0.8f) < 1e-3f, "si no basta, se queda en el 80 %");
        const Hot over = play([](double t) { return t < 1200 ? 0.5f : 0.08f; }, 60);
        check(over.least < 0.81f && over.last > 0.999f, "y al enfriarse vuelve a estar entera");
        f3::HeatGuard g;
        check(!g.update(0, NAN, -1) && g.most() == 1 && g.update(10, NAN, 1) && g.most() < 0.91f, "sin termómetro no se toca, y con un aviso del sistema baja");
    }
    const Run spike = run([](double t) { return t > 9.9 && t < 11.1 ? 18000.0f : 10.0f; }, 30, hz72);
    check(spike.changes == 0, "las medidas absurdas de una carga no la mueven");
    const Run back = run([](double t) { return t < 15 ? 18.0f : 9.0f; }, 60, hz72);
    check(back.least < 0.95f && back.last > 0.999f, "al salir de lo cargado vuelve a estar entera");
    const Run warp = run([](double) { return 17.0f; }, 30, hz72 * 2);
    check(warp.changes == 0, "con SpaceWarp hay el doble de tiempo");
    int most = 0;
    for (float ms = 12; ms < 26; ms += 0.1f) most = std::max(most, run([&](double) { return ms; }, 60, hz72).changes);
    std::printf("  en 60 s con cualquier carga fija, %d cambios como mucho\n", most);
    check(most <= 6, "no se pasa el rato subiendo y bajando");
    bool fits = true;
    for (int i = 14; i <= 20; ++i) {
        const auto r = f3::RenderScale::rect(1680, 1760, float(i) * 0.05f);
        fits &= r.x >= 0 && r.y >= 0 && r.x + r.w <= 1680 && r.y + r.h <= 1760 && std::abs(r.w - 84 * i) <= 4 && std::abs(r.h - 88 * i) <= 4;
    }
    check(fits, "el trozo que se pinta cabe en la imagen y va en el centro");
}

}  // namespace

int eyesCheck() {
    for (int n : {1, 2, 4}) {
        check(f3::eyeSamples(true, n, 4) == 1, "sin MSAA mientras se generan fotogramas con SpaceWarp");
        check(f3::eyeSamples(false, n, 4) == n, "se recupera el suavizado al salir de SpaceWarp");
    }
    check(f3::eyeSamples(false, 4, 2) == 2 && f3::eyeSamples(false, 4, 1) == 1,
          "se respeta el máximo de la gráfica y el modo por ojo");
    check(f3::eyeSamples(true, 2, 2, true) == 2 && f3::eyeSamples(true, 2, 1, true) == 1 &&
          f3::eyeSamples(true, 2, 2, false) == 1, "SpaceWarp y MSAA solo con copia de profundidad por ojo");
    {
        // La muestra más cercana, desde lo que deja la gráfica al juntar las dos en 16 bits: de 0,05 a 2000 m, solas y con otra
        // más lejana. Hasta un 0,3 % más lejos vale; más cerca, nunca (salvo dos pasos de la profundidad de 24 bits: a lo que se
        // mueve se le dan 16 de ventaja, en space_warp.cpp)
        auto half = [](double v, int up) { int e; const double m = std::frexp(v, &e); return float(std::ldexp((std::floor(m * 2048) + up) / 2048, e)); };
        double off = 0, ahead = 0;
        for (double z = 0.06; z < 1900; z *= 1.07)
            for (double far = z; far < 1950; far *= 1.31)
                for (int up = 0; up < 2; ++up) {
                    auto near = [](double m) { return 1 - (2000 / 1999.95) * (1 - 0.05 / m); };
                    const float a = half(half(near(z) * 1024, up) / 2, 0), b = half(half(near(far) * 1024, up) / 2, 0);
                    const double step = 2.0 / (1 << 24), got = 1 - double(f3::nearestDepth(b, a)), rel = (got - near(z)) / near(z), one = step / near(z);
                    off = std::max(off, -rel - one), ahead = std::max(ahead, rel - one);
                }
        std::printf("    como mucho, un %.3f %% más lejos y un %.3f %% más cerca\n", off * 100, ahead * 100);
        check(off < 3e-3 && ahead <= 0, "la profundidad de los bordes es la de lo más cercano, no la media");
        check(f3::nearestDepth(0, 0) == 1 && f3::nearestDepth(512, 512) < 0.002f, "el fondo y lo pegado a los ojos");
    }
    drawLists();
    eyes();
    scale();
    std::printf(bad ? "%d MAL\n" : "todo bien\n", bad);
    return bad ? 1 : 0;
}
