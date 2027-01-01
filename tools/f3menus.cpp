// f3info menus <Data> sesion <salida> [--sin-partidas]: recorre el menú de inicio de las gafas y lo guarda en <salida>_*.png
// f3info menus <Data> <ruta.nif>: lo que trae un modelo de los menús (el lector de microfichas de las ilustraciones)
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>

#include "data/bsa.h"
#include "data/nif.h"
#include "data/nif_fx.h"
#include "preview.h"
#include "title_menu_vr.h"
#include "world/title_saves.h"


namespace {

// Maneja el menú de las gafas (android/title_menu_vr.cpp) con un reloj y un mando de mentira
struct Session {
    double clock = 100;
    f3::EsmFile esm;
    std::shared_ptr<f3::GameData> data = std::make_shared<f3::GameData>();
    f3::GameOptions options;
    TitleMenuVr menu;
    std::vector<std::string> sounds;
    std::string out;
    int bad = 0;

    // Un fotograma. A la espera de los otros hilos, que van con el reloj de verdad
    void frame(double dt, float x = 0, float y = 0, bool a = false, bool b = false, bool more = false) {
        clock += dt;
        XrPosef head{};
        head.orientation.w = 1;
        menu.update(head, x, y, a, b, more);
    }
    void settle() {  // que acabe lo que se esté pintando, sin que corra el tiempo
        for (int i = 0; i < 4; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(i ? 60 : 120)), frame(0);
    }
    void run(double seconds) { for (double t = 0; t < seconds - 0.01; t += 0.08) frame(0.08); }
    void press(char k) {
        frame(0.02, k == 'l' ? -1.0f : k == 'r' ? 1.0f : 0.0f, k == 'u' ? 1.0f : k == 'd' ? -1.0f : 0.0f, k == 'a', k == 'b', k == 'y');
        frame(0.02);
        settle();
        frame(1);  // pasado el fundido
        frame(0.02);
    }
    void shot(const char* name) {
        const std::vector<uint8_t>& px = menu.screen().gl().pixels();
        std::vector<uint8_t> rgb;
        for (size_t i = 0; i < px.size(); ++i) if (i % 4 != 3) rgb.push_back(px[i]);
        if (!rgb.empty()) f3::writePng(out + "_" + name + ".png", f3::MenuDoc::kW, f3::MenuDoc::kH, rgb);
    }
    void check(bool ok, const std::string& what) { std::printf("%s %s\n", ok ? "bien" : "MAL ", what.c_str()); bad += !ok; }
    TitleMenuVr::Choice take(std::string* s = nullptr) { std::string x; return menu.take(s ? s : &x); }
    bool heard(const char* s) {
        const bool yes = std::find(sounds.begin(), sounds.end(), s) != sounds.end();
        sounds.clear();
        return yes;
    }
};

int session(const std::string& dir, const std::string& out, bool withSaves) {
    using C = TitleMenuVr::Choice;
    Session s;
    s.out = out;
    std::string err;
    if (!s.esm.load(dir + "/Fallout3.esm", &err)) { std::printf("%s\n", err.c_str()); return 1; }
    for (const char* n : {"Misc", "Textures", "Meshes"}) {
        auto a = std::make_unique<f3::BsaArchive>();
        if (!a->open(dir + "/Fallout - " + n + ".bsa", &err)) { std::printf("%s\n", err.c_str()); return 1; }
        s.data->addArchive(std::move(a));
    }
    std::vector<std::pair<std::string, std::string>> saves;
    std::vector<f3::StartMenuView::State::Save> details;
    const char* const places[] = {"Megaton", "Vault 101", "Springvale", "Super-Duper Mart", "Rivet City", "Megaton", "Vault 101 Atrium"};
    if (withSaves)
        for (int i = 0; i < 7; ++i) {
            f3::SaveHeader h;
            h.place = places[i], h.level = 8 - i, h.played = 41000 - i * 5000, h.when = 1766500000 - uint64_t(i) * 40000;
            const std::string name = i == 0 ? "auto1" : "partida" + std::to_string(8 - i);
            saves.push_back({name, h.place});
            details.push_back(f3::titleSave(name, h, i < 5 ? "Albert" : ""));  // las dos últimas, de antes de guardar el nombre
        }
    std::vector<std::string> removed;
    s.menu.setSaves([](const std::string& n) {
        auto im = std::make_shared<f3::Image>();
        if (n == "partida6") return std::shared_ptr<const f3::Image>();  // una sin foto
        im->width = f3::kSavePictureW, im->height = f3::kSavePictureH;
        im->rgba.resize(size_t(im->width) * size_t(im->height) * 4);
        for (int y = 0; y < im->height; ++y)
            for (int x = 0; x < im->width; ++x) {
                uint8_t* p = &im->rgba[size_t(y * im->width + x) * 4];
                p[0] = uint8_t(x), p[1] = uint8_t(y), p[2] = uint8_t((x / 16 + y / 16) % 2 * 160), p[3] = 255;
            }
        return std::shared_ptr<const f3::Image>(im);
    }, [&removed](const std::string& n) { removed.push_back(n); return true; });
    s.menu.setClock([&s] { return s.clock; });
    s.menu.setSound([&s](const std::string& e) { s.sounds.push_back(e); if (e.rfind("UILoad", 0) == 0) std::printf("  suena %s en %.2f\n", e.c_str(), s.clock - 100); });
    s.menu.setOptions(&s.options);
    s.menu.initGl();
    if (FILE* f = std::fopen((dir + "/Credits.txt").c_str(), "rb")) {
        std::string text(1 << 18, 0);
        text.resize(std::fread(&text[0], 1, text.size(), f));
        std::fclose(f);
        s.menu.setCredits(text);
        bool clean = !s.menu.credits().empty();
        for (const std::string& l : s.menu.credits()) clean = clean && l.find_first_of("*<>") == std::string::npos;
        s.check(clean, "Credits: sin comentarios ni órdenes de formato");
    }
    s.menu.open(saves, details);
    s.menu.setData(s.esm, s.data);
    s.settle();
    s.frame(0.2), s.shot("logo_fundido");
    s.run(1), s.shot("logo");
    s.frame(0.02, 0, 0, true);  // A salta los rótulos
    s.frame(0.02);
    s.settle();
    const char* const enter[] = {"entra0", "entra1", "entra2"};
    for (const char* n : enter) s.run(0.32), s.shot(n);
    s.run(1), s.shot("menu");
    s.check(s.menu.screen().hasSlides(), "fondo animado");
    s.check(s.heard("UILoadScreenInitial"), "sonido de entrada");
    // Las novedades: solas, una vez, y sin que las cierre lo que se estaba pulsando en el menú
    for (int i = 0; i < 80 && s.options.newsSeen == 0 && !s.menu.takeOptionsChanged(); ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100)), s.frame(0.02);
        f3::MenuPointer::Panel p;
        if (s.menu.pointPanel(p) && !p.busy && p.hits->all.size() == 1) break;
    }
    s.settle(), s.frame(1), s.frame(0.02), s.shot("novedades");
    s.check(s.options.newsSeen == 0 && s.take() == C::kNone, "novedades: salen solas");
    s.press('a');
    s.check(s.options.newsSeen == f3::kNews && s.menu.takeOptionsChanged() && s.take() == C::kNone, "novedades: OK las cierra, las da por leídas y no elige nada");
    s.run(0.5), s.settle(), s.shot("novedades_cerradas");
    {
        f3::MenuPointer::Panel p;
        s.check(s.menu.pointPanel(p) && p.hits->all.size() > 3 && s.options.newsSeen == f3::kNews, "novedades: detrás, el menú de siempre");
        const std::string file = out + "_ajustes.txt";
        f3::GameOptions read;
        s.check(s.options.save(file) && read.load(file) && read.newsSeen == f3::kNews, "novedades: siguen leídas la próxima vez");
        std::tm day{};
        int months = 0;
        for (day.tm_mon = 0; day.tm_mon < 12; ++day.tm_mon) months += f3::newsGreets(day);
        s.check(months == 2, "la felicitación, solo en diciembre y enero");
    }
    s.sounds.clear();
    const std::vector<uint8_t> before = s.menu.screen().gl().pixels();
    if (withSaves) {
        for (double t = 0; t < 14 && !s.heard("UILoadScreenMicroFiche01"); t += 0.08) s.frame(0.08);
        const char* const change[] = {"cambio0", "cambio1", "cambio2", "cambio3"};
        for (const char* n : change) s.run(0.4), s.shot(n);
        s.run(1), s.shot("menu2");
        s.check(s.menu.screen().gl().pixels() != before, "cambia de ilustración");
    }
    // Versión nueva: se pregunta una vez en el menú principal
    s.menu.offerUpdate("9.9.9");
    s.frame(0.02), s.settle(), s.frame(1), s.frame(0.02);
    s.shot("version");
    s.press('d'), s.press('a'), s.check(s.take() == C::kNone, "versión nueva: No vuelve al menú");
    s.shot("version_no");
    s.menu.offerUpdate("9.9.9"), s.frame(0.02), s.settle(), s.frame(1), s.frame(0.02);
    s.press('b'), s.check(s.take() == C::kNone, "versión nueva: B, también");
    s.menu.offerUpdate("9.9.9"), s.frame(0.02), s.settle(), s.frame(1), s.frame(0.02);
    s.press('a'), s.check(s.take() == C::kUpdate, "versión nueva: Yes abre la actualización");
    // Recorrido: cada fila hace lo suyo
    std::string save;
    s.sounds.clear();
    s.press('a');
    if (!withSaves) s.check(s.take() == C::kNone, "New: pregunta por dónde se empieza"), s.shot("empezar"), s.press('a');
    C c = s.take(&save);
    if (withSaves) s.check(c == C::kContinue && save == "auto1", "Continue: la última partida");
    else s.check(c == C::kNew, "sin partidas, la primera fila es New");
    s.check(s.heard("UIMenuOK"), "A suena");
    if (withSaves) {
        s.press('d'), s.check(s.heard("UIMenuFocus"), "moverse suena");
        // La columna de las opciones: la pregunta tiene dos filas, y el menú, ocho
        const auto ink = [&s] {
            const std::vector<uint8_t>& px = s.menu.screen().gl().pixels();
            size_t n = 0;
            for (int y = 540; y < 670; ++y)
                for (int x = 1110; x < 1235; ++x) {  // el verde de las letras, que no está en el fondo
                    const uint8_t* p = &px[size_t(y * f3::MenuDoc::kW + x) * 4];
                    n += p[1] > 235 && p[1] - p[2] > 60 && p[1] - p[0] > 25;
                }
            return n;
        };
        const size_t rows = ink();
        s.press('a'), s.check(s.take() == C::kNone, "New: pregunta por dónde se empieza"), s.shot("empezar");
        s.check(rows > 300 && ink() < rows / 2, "y se ve la pregunta en vez del menú: " + std::to_string(rows) + " y " + std::to_string(ink()));
        s.press('b'), s.check(s.take() == C::kNone && ink() > rows / 2, "B: vuelve al menú");
        s.press('a'), s.press('d'), s.press('a'), s.check(s.take() == C::kNewOutside, "Skip it: ya fuera del Refugio");
        s.press('a'), s.press('a'), s.check(s.take() == C::kNew, "Play it: desde el nacimiento");
        s.press('d'), s.press('a'), s.shot("cargar");
        for (int i = 0; i < 5; ++i) s.press('d');
        s.shot("cargar_bajando");
        s.press('a'), s.check(s.take(&save) == C::kLoad && save == "partida3", "Load: la elegida (" + save + ")");
        // Borrar: se pregunta, empieza en «No» y B no borra nada
        s.press('y'), s.shot("borrar");
        s.press('a'), s.check(removed.empty(), "Delete: No, a la lista sin borrar");
        s.press('a'), s.check(s.take(&save) == C::kLoad && save == "partida3", "y sigue elegida la misma");
        s.press('y'), s.press('b'), s.check(removed.empty(), "Delete: B, tampoco borra");
        s.press('y'), s.press('u'), s.press('a');
        s.check(removed == std::vector<std::string>{"partida3"} && s.take() == C::kNone, "Delete: Yes borra la elegida");
        s.shot("borrada");
        s.press('a'), s.check(s.take(&save) == C::kLoad && save == "partida2", "queda elegida la que ocupa su sitio (" + save + ")");
        s.sounds.clear();
        s.press('b'), s.check(s.heard("UIMenuCancel"), "B suena");
        s.press('d');
    } else {
        s.press('d');
    }
    // Partidas del PC: la fila sale de las gafas a elegirlas y, a la vuelta, un aviso con su OK y la lista nueva
    s.press('a'), s.check(s.take() == C::kImport, "Import");
    if (!saves.empty()) s.press('d'), s.press('a'), s.check(s.take() == C::kExport, "Export");
    s.press('d');
    s.press('a'), s.shot("ajustes");
    s.press('a'), s.shot("ajustes1");
    const int was = s.options.difficulty;
    s.press('r'), s.check(s.options.difficulty == was + 1 && s.menu.takeOptionsChanged() && s.heard("UIMenuPrevNext"), "Settings: cambia un valor");
    s.press('y'), s.check(s.options.difficulty == was, "Settings: Defaults");
    s.press('b'), s.press('d'), s.press('a'), s.shot("ajustes2");
    s.press('b'), s.press('d'), s.press('a'), s.shot("ajustes3");
    s.press('b'), s.press('d'), s.press('a'), s.shot("ajustes4");
    s.press('b'), s.press('d'), s.press('a');
    s.press('l'), s.check(!s.options.handHints && s.menu.takeOptionsChanged(), "Settings > Hands: Hand Hints");
    s.press('d'), s.press('a'), s.check(s.options.restStep == 1 && s.menu.takeOptionsChanged(), "Settings > Hands: Neutral Pose empieza a medir"), s.shot("ajustesManos");
    s.press('a'), s.check(s.options.restStep == 1 && !s.menu.takeOptionsChanged(), "Settings > Hands: y mientras mide no vuelve a empezar");
    s.press('d'), s.press('r'), s.press('a'), s.check(!s.menu.takeOptionsChanged(), "Settings > Hands: los gestos solo se leen");
    s.shot("ajustes_manos");
    s.press('y'), s.check(s.options.handHints, "Settings > Hands: Defaults");
    s.press('b'), s.press('d'), s.press('a'), s.shot("ajustes5");
    s.check(s.options.vatsMode == 1, "Settings > V.A.T.S.: de fábrica, Classic");
    s.menu.takeOptionsChanged();
    s.press('l'), s.check(s.options.vatsMode == 0 && s.menu.takeOptionsChanged(), "Settings > V.A.T.S.: Aim");
    s.shot("ajustes5_aim");
    s.press('d'), s.press('r'), s.check(s.options.vatsSize == 2, "Settings > V.A.T.S.: Target Size");
    s.press('d'), s.press('d'), s.press('r'), s.check(s.options.bulletCamera == 1, "Settings > V.A.T.S.: Bullet Camera");
    s.shot("ajustes5_bala");
    s.press('y'), s.check(s.options.vatsMode == 1 && s.options.vatsSize == 1 && s.options.bulletCamera == 0, "Settings > V.A.T.S.: Defaults");
    s.press('b');
    s.press('d'), s.press('d'), s.press('a'), s.check(s.take() == C::kSettings, "Settings > Data");  // antes está Emergency Flight
    s.press('d'), s.press('a'), s.check(s.take() == C::kUpdate, "Settings > Update");
    s.shot("ajustes_update");
    s.press('b');
    s.press('d'), s.press('a'), s.shot("creditos");
    s.press('d'), s.press('b'), s.press('d'), s.shot("quit");
    s.press('a'), s.check(s.take() == C::kQuit, "Credits, volver y Quit");
    {
        auto more = saves;
        auto rows = details;
        more.insert(more.begin(), {"traida", "Rivet City"});
        rows.insert(rows.begin(), f3::StartMenuView::State::Save{});
        rows.front().place = "Rivet City", rows.front().when = "26 Dec 2026, 10:00", rows.front().level = "Level 9", rows.front().player = "Alice";
        s.menu.setList(more, rows);
        s.menu.tell("1 PC save imported.", "You will find it under Continue and Load.");
        s.menu.offerUpdate("9.9.9");
        s.frame(0.02), s.settle(), s.frame(1), s.frame(0.02);
        s.shot("traida");
        s.press('d'), s.press('a'), s.check(s.take() == C::kNone, "aviso de las traídas: solo OK, y no actualiza");
        s.frame(0.02), s.settle(), s.frame(1), s.frame(0.02);
        s.press('b'), s.check(s.take() == C::kNone, "detrás, el de la versión nueva");
        s.press('a'), s.check(s.take(&save) == C::kContinue && save == "traida", "Continue: la que se ha traído (" + save + ")");
    }
    s.menu.close();
    // En plena partida: solo Ajustes, sobre negro y sin ilustraciones
    if (withSaves) {
        s.menu.openSettings();
        s.menu.setData(s.esm, s.data);
        s.settle();
        s.frame(1), s.shot("partida");
        s.check(!s.menu.screen().hasSlides(), "en la partida no hay fondo");
        s.press('b'), s.check(s.take() == C::kClosed, "B vuelve a la pausa");
        s.menu.close();
    }
    std::printf("%d fallos\n", s.bad);
    return s.bad ? 1 : 0;
}

}  // namespace

void menusTracks(const f3::NifSequences& q);
int menusCommand(int argc, char** argv) {
    if (argc < 4) return 2;
    if (!std::strcmp(argv[3], "sesion")) return argc < 5 ? 2 : session(argv[2], argv[4], !(argc > 5 && !std::strcmp(argv[5], "--sin-partidas")));
    f3::BsaArchive bsa;
    std::string err;
    if (!bsa.open(std::string(argv[2]) + "/Fallout - Meshes.bsa", &err)) return 1;
    const auto* e = bsa.find(argv[3]);
    std::vector<uint8_t> b;
    f3::NifModel m;
    if (!e || !bsa.read(*e, b, &err) || !f3::loadNif(b.data(), b.size(), m, &err)) { std::printf("fallo %s\n", err.c_str()); return 1; }
    for (size_t i = 0; i < m.nodes.size(); ++i) {
        const auto& n = m.nodes[i];
        std::printf("nodo %zu b%d '%s' padre %d  t %.2f %.2f %.2f s %.3f\n", i, n.block, n.name.c_str(), n.parent, n.world.t[0], n.world.t[1], n.world.t[2], n.world.s);
    }
    for (size_t i = 0; i < m.shapes.size(); ++i) {
        const auto& s = m.shapes[i];
        float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f};
        for (size_t k = 0; k < s.positions.size(); ++k) lo[k % 3] = std::min(lo[k % 3], s.positions[k]), hi[k % 3] = std::max(hi[k % 3], s.positions[k]);
        std::printf("forma %zu b%d '%s' nodo %d tex '%s' tri %zu blend %d(%d,%d) alfa %.2f emi %.2f %.2f %.2f colores %zu  [%.1f %.1f %.1f]-[%.1f %.1f %.1f] props %s\n", i, s.block, s.name.c_str(),
                    s.parentNode, s.diffuse.c_str(), s.indices.size() / 3, s.alphaBlend, s.blendSrc, s.blendDst, s.materialAlpha, s.emissive[0], s.emissive[1], s.emissive[2], s.colors.size() / 4,
                    lo[0], lo[1], lo[2], hi[0], hi[1], hi[2], s.propertyTypes.c_str());
        for (size_t k = 0; k < s.positions.size() / 3 && k < 8; ++k)
            std::printf("   v %.2f %.2f %.2f uv %.3f %.3f a %d\n", s.positions[k * 3], s.positions[k * 3 + 1], s.positions[k * 3 + 2], s.uvs.empty() ? 0 : s.uvs[k * 2], s.uvs.empty() ? 0 : s.uvs[k * 2 + 1], s.colors.empty() ? 255 : s.colors[k * 4 + 3]);
    }
    auto curve = [](const char* n, const f3::FxCurve& c) {
        if (!c.present) return;
        std::printf("   %s dim %d interp %d reloj %x f %.2f fase %.2f %.2f-%.2f claves", n, c.dim, c.interp, c.clock.flags, c.clock.freq, c.clock.phase, c.clock.start, c.clock.stop);
        for (size_t k = 0; k < c.times.size() && k < 24; ++k) std::printf(" %.3f:%.3f", c.times[k], c.values[k * size_t(c.dim)]);
        std::printf("\n");
    };
    f3::NifFx fx;
    std::printf("fx %d\n", f3::loadNifFx(b.data(), b.size(), m, fx));
    for (const auto& s : fx.shapes) {
        std::printf("fx forma %d metodo %d quieto %.2f %.2f %.2f %.2f %.2f\n", s.shape, s.uvMethod, s.uvStill[0], s.uvStill[1], s.uvStill[2], s.uvStill[3], s.uvStill[4]);
        for (int k = 0; k < 5; ++k) curve(("uv" + std::to_string(k)).c_str(), s.uv[k]);
        curve("alfa", s.alpha), curve("emi", s.emissive), curve("mult", s.emissiveMult), curve("vis", s.visible);
    }
    for (const auto& n : fx.nodes) std::printf("fx nodo %d mueve %d bill %d\n", n.node, n.moves, n.billboard), curve("vis", n.visible);
    for (const auto& s : fx.skipped) std::printf("saltado %s\n", s.c_str());
    f3::NifSequences q;
    if (f3::loadNifSequences(b.data(), b.size(), q)) for (const auto& s : q.sequences) {
        std::printf("secuencia '%s' %.2f s, %zu pistas\n", s.name.c_str(), s.anim.duration, s.anim.tracks.size());
        for (const auto& t : s.anim.tracks) std::printf("   %s cT %zu cR %zu t %zu r %zu e %zu %zu %zu\n", t.node.c_str(), t.cT.size(), t.cR.size(), t.tTime.size(), t.rTime.size(), t.eTime[0].size(), t.eTime[1].size(), t.eTime[2].size());
    }
    menusTracks(q);
    f3::NifBlocks h;
    f3::readNifBlocks(b.data(), b.size(), h);
    for (size_t i = 0; i < h.blockType.size(); ++i) std::printf("%zu:%s ", i, h.typeNames[h.blockType[i]].c_str());
    std::printf("\ncadenas:");
    for (const auto& s : h.strings) std::printf(" '%s'", s.c_str());
    std::puts("");
    return 0;
}

// Posición de cada pieza a lo largo de cada secuencia
void menusTracks(const f3::NifSequences& q) {
    for (const auto& s : q.sequences) {
        std::printf("== %s (inicio %.3f)\n", s.name.c_str(), s.anim.start);
        for (const auto& k : s.anim.textKeys) std::printf("  marca %.3f '%s'\n", k.first, k.second.c_str());
        for (const auto& t : s.anim.tracks) {
            std::printf("  %s:", t.node.c_str());
            for (float x = 0; x <= s.anim.duration + 0.001f; x += s.anim.duration / 16) {
                f3::KfKey k;
                f3::sampleKfTrack(t, s.anim.start + x, k);
                std::printf(" (%.0f %.0f %.0f q%.2f %.2f %.2f %.2f s%.2f)", k.hasT ? k.t[0] : 9999, k.hasT ? k.t[1] : 9999, k.hasT ? k.t[2] : 9999, k.q[0], k.q[1], k.q[2], k.q[3], k.s);
            }
            std::puts("");
        }
    }
}
