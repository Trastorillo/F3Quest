// Herramienta de PC para comprobar los lectores con los datos del usuario.
//   f3info bsa <archivo.bsa> [filtro]         lista los ficheros
//   f3info extract <archivo.bsa> <ruta> <salida>
//   f3info checkbsa <archivo.bsa>             descomprime todo y cuenta errores
//   f3info esm <archivo.esm>                  registros por tipo
//   f3info cells <archivo.esm> [filtro]       celdas interiores con su nÂº de referencias
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "data/bsa.h"
#include "data/dds.h"
#include "data/esm.h"
#include "data/game_files.h"
#include "data/nif.h"
#include "preview.h"
#include "hit_boxes.h"
#include "world/game_world.h"
#include "world/new_year_decor.h"
#include "world/fx.h"
#include "world/halo.h"
#include "audio/mixer.h"
#include "world/menu_tiles.h"
#include "world/cell.h"
#include "world/spot.h"
#include "world/origami.h"
#include "world/actor.h"
#include "world/collision.h"
#include "world/exposure.h"
#include "world/relief.h"
#include "world/weather.h"
#include "world/facegen.h"
#include "world/combat.h"
#include "world/combat_anim.h"
#include "world/help_signal.h"
#include "world/player_body.h"

using namespace f3;

int soundCommand(int argc, char** argv);  // f3sound.cpp
int menusCommand(int argc, char** argv);  // tools/f3menus.cpp
int cargaCommand(int argc, char** argv);  // tools/f3carga.cpp

// BSA de mallas y texturas de los plugins cargados (los de Fallout3.esm son obligatorios; el de un DLC, si falta,
// se avisa y se sigue)
bool openGameArchives(const EsmFile& esm, const std::string& dir, GameData& gd, std::string* err) {
    for (const std::string& pl : esm.plugins())
        for (const std::string& n : pluginArchives(pl)) {
            auto a = std::make_unique<BsaArchive>();
            if (!a->open(dir + "/" + n, err)) {
                if (pl == esm.plugins()[0]) return false;
                std::fprintf(stderr, "aviso: %s\n", err->c_str());
                continue;
            }
            gd.addArchive(std::move(a));
        }
    // Las sueltas de un jugador: la carpeta que dentro tiene architecture, landscape...
    if (const char* own = std::getenv("F3_TEXTURAS"); own && *own && !openOwnTextures(gd.own, own)) std::fprintf(stderr, "sin texturas en %s\n", own);
    return true;
}

bool openGameData(const EsmFile& esm, const std::string& dir, GameData& gd, std::string* err) {  // para otras órdenes
    return openGameArchives(esm, dir, gd, err);
}

void layPlacedDead(const EsmFile& esm, const GameData& gd, CellScene& sc);  // tools/f3muertos.cpp
static int usage() {
    std::puts("uso: f3info bsa|extract|checkbsa|esm|cells|cell|creatures|kfcheck ...");
    return 2;
}

int focosCommand(int argc, char** argv);  // tools/f3focos.cpp
int origamiCommand(int argc, char** argv);  // tools/f3origami.cpp
int relieveCommand(int argc, char** argv);
int brilloCommand(int argc, char** argv);  // tools/f3brillo.cpp
int halosCommand(int argc, char** argv);
int reflejosCommand(int argc, char** argv);
int main(int argc, char** argv) {
    if (argc < 3) return usage();
    std::string cmd = argv[1], err;
    auto t0 = std::chrono::steady_clock::now();
    auto secs = [&] { return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(); };
    if (int r = soundCommand(argc, argv); r >= 0) return r;
    if (const char* e = std::getenv("F3_SOLIDOS")) CombatWorld::solidByDefault = std::atoi(e) != 0;  // Solid NPCs in Combat, en cualquier orden
    if (const char* e = std::getenv("F3_GESTOS")) GameWorld::gesturesByDefault = std::atoi(e) != 0;  // Extra Gestures
    if (std::getenv("F3_RELIEVE")) nifRelief = true;  // cualquier orden, como en el modo Quality
    {
        // Las figuras de origami, desde la carpeta del repositorio o desde F3_ORIGAMI (vacía: sin ellas)
        const char* at = std::getenv("F3_ORIGAMI");
        std::ifstream f(at ? at : "android/assets/origami.pak", std::ios::binary);
        std::vector<uint8_t> b((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        if (!b.empty() && !loadOrigami(b)) std::fprintf(stderr, "origami.pak no se lee\n");
        std::ifstream y("android/assets/new_year.pak", std::ios::binary);
        const std::vector<uint8_t> own((std::istreambuf_iterator<char>(y)), std::istreambuf_iterator<char>());
        if (!own.empty() && !loadFestive(own)) std::fprintf(stderr, "new_year.pak no se lee\n");
    }
    if (cmd == "origami") { const int r = origamiCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "focos") { const int r = focosCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "relieve") { const int r = relieveCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "reflejos") { const int r = reflejosCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "halos") { const int r = halosCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "brillo") { const int r = brilloCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "menus") { const int r = menusCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "carga") { const int r = cargaCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "ajustes") {
        // ajustes <carpeta vacía>: los valores del menú Ajustes, su fichero y los volúmenes del mezclador
        int bad = 0;
        auto check = [&](bool ok, const char* what) { std::printf("%s %s\n", ok ? "bien" : "MAL ", what); bad += !ok; };
        const std::string file = std::string(argv[2]) + "/ajustes.txt";
        GameOptions o, back;
        {
            GameOptions g;
            check(!g.rescueFlight && changeOption(g, OptionsPage::kFlight, 0, 1) && g.rescueFlight, "vuelo opcional");
            resetOptions(g, OptionsPage::kFlight);
            check(!g.rescueFlight, "vuelo apagado al restablecer");
            FlyState flight;
            float at[3] = {}, vel[3] = {};
            auto walk = [](float* p, float, float, float& vz, float t) {
                p[2] = std::max(0.f, p[2] + (vz - CollisionWorld::kGravity*t)*t);
                return p[2] == 0;
            };
            auto step = [&](bool up, bool down) { return flyStep(flight, at, vel, up, down, 1.f/72, walk); };
            check(!step(false, true), "A en tierra no despega");
            for (int i=0; i<72; ++i) step(true, false);
            check(at[2] > 150 && flight.flying, "B sube");
            for (int i=0; i<180; ++i) step(false, true);
            check(at[2] == 0 && !flight.flying, "A baja y aterriza");
            const auto hand = [&](float lift, int n) { for (int i = 0; i < n; ++i) flyStep(flight, at, vel, false, false, 1.f/72, walk, lift); return at[2]; };
            hand(-1, 30);
            check(!flight.flying, "bajar la mano en tierra no despega");
            const float slow = hand(0.15f, 72), quick = hand(1, 72) - slow;
            check(slow > 40 && quick > 4 * slow && flight.flying, "la mano sube, y más deprisa cuanto más alta");
            hand(0, 72);
            const float still = at[2];
            check(std::fabs(hand(0, 72) - still) < 1, "con la mano en el centro se queda en el aire");
            hand(-1, 400);
            check(at[2] == 0 && !flight.flying, "y bajándola llega al suelo y aterriza");
            const float look[2] = {0, 1}, aim[3] = {0, 0, -1};
            for (float y : {0.f, -500.f, 260.f, 1200.f}) {
                float v[3] = {0, y, -550};
                grenadeVelocity(v, look, aim, 900);
                check(v[1] > 550 && v[2] > 180 && std::hypot(v[1],v[2]) < 901, "granada con arco hacia delante");
            }
        }
        check(o.refreshRate() == 72, "de fábrica, la pantalla a 72 Hz");
        check(!back.load(file + ".no") && back.difficulty == 2, "sin fichero, los de fábrica");
        check(o.volumeGain(GameOptions::kMusic) == 1 && o.brightnessGain() == 1 && o.turnGain() == 1 && o.damageToPlayer() == 1,
              "de fábrica no cambia nada");
        check(o.renderMode == GameOptions::Performance && o.subtitleHeight == 1, "de fábrica Performance y subtítulos bajos");
        GameOptions height;
        const auto display = OptionsPage::kDisplay;
        const auto menu = optionRows(height, display);
        int h = -1;
        for (int i = 0; i < int(menu.size()); ++i) if (menu[size_t(i)].label == "Subtitle Height") h = i;
        const float low = height.subtitleY();
        check(h >= 0 && menu[size_t(h)].value == "Low" && changeOption(height, display, h, 1) &&
              height.subtitleY() < low && changeOption(height, display, h, 1) &&
              height.subtitleY() == -0.38f && low < height.subtitleY(), "alturas Low, Lower y Original");
        resetOptions(height, display);
        check(height.subtitleY() == low, "se recupera la altura de fábrica");
        check(height.objectTextureSize() == 512 && height.anisotropy() == 4, "de fábrica, texturas normales");
        for (int i = 0; i < int(menu.size()); ++i) if (menu[size_t(i)].label == "Textures (restart)") changeOption(height, display, i, 1);
        GameOptions high;
        check(height.objectTextureSize() == 1024 && height.anisotropy() == 8 && height.save(file) && high.load(file) && high.textures == 1,
              "Textures High: se elige y se guarda");
        // Los menús que se abren delante (world/menu_place.h)
        {
            GameOptions m, r;
            const TextPanel box = TextPanel::upright(0, 0.9f, 0.9f * 520 / 640, 1.2f, -0.05f), same = m.menuLook().fit(box);
            check(!m.menuLook().fixed && m.menuLook().usual() && same.halfW == box.halfW && same.halfH == box.halfH && same.dist == box.dist && same.y == box.y,
                  "menús de fábrica: siguen a la cabeza, con el tamaño y la distancia de siempre");
            m.menusFixed = true, m.menuSize = 3, m.menuDistance = 2;
            check(m.save(file) && r.load(file) && r.menuLook() == m.menuLook(), "menús: se guardan quietos, el tamaño y la distancia");
            bool shape = true, wide = true, bigger = true, still = true;
            // Conversaciones y mensajes, el menú de pausa, el Pip-Boy grande y los subtítulos
            for (const TextPanel& p : {box, TextPanel::upright(0, 2.4f, 1.8f, 2.5f, 0), TextPanel::upright(0, 0.97f, 0.73f, 1.0f, -0.1f), TextPanel::upright(0, 1.1f, 0.2f, 1.5f, -0.84f)})
                for (int d = 0; d < 3; ++d)
                    for (int z = 0; z < 4; ++z) {
                        GameOptions g;
                        g.menuDistance = d, g.menuSize = z;
                        const TextPanel q = g.menuLook().fit(p);
                        shape = shape && std::fabs(q.halfW / q.halfH - p.halfW / p.halfH) < 0.001f;
                        wide = wide && std::max(q.halfW, q.halfH) <= MenuLook::kWidest + 0.001f;
                        still = still && q.x == p.x && q.y == p.y && std::fabs(q.dist - p.dist * g.menuLook().distance) < 0.001f;
                        if (z) {
                            GameOptions less = g;
                            less.menuSize = z - 1;
                            bigger = bigger && q.halfW > less.menuLook().fit(p).halfW * 1.02f;
                        }
                    }
            check(shape && still, "menús: a otra distancia, hacia el mismo sitio y sin deformarse");
            check(wide, "menús: ninguno se sale de la vista");
            check(bigger, "menús: cada tamaño se ve más grande que el anterior");
            bool clear = true;
            for (int d = 0; d < 3; ++d)
                for (int z = 0; z < 4; ++z) {
                    GameOptions g;
                    g.menuDistance = d, g.menuSize = z;
                    const MenuLook k = g.menuLook();
                    if (k.usual()) continue;
                    const TextPanel menu = k.fit(box);
                    TextPanel note = k.fit(TextPanel::upright(0, 0.9f, 0.9f * 176 / 640, 1.5f, 0.42f)), sub = k.fit(TextPanel::upright(0, 1.1f, 1.1f * 144 / 768, 1.5f, -0.84f));
                    clearOfMenu(menu, note), clearOfMenu(menu, sub);
                    clear = clear && note.y - note.halfH > menu.y + menu.halfH && sub.y + sub.halfH < menu.y - menu.halfH && note.y < 0.9f && sub.y > -0.9f;
                }
            check(clear, "menús: el aviso y el subtítulo no quedan debajo del menú");

            // Mirando a los lados y moviendo la cabeza, a 72 por segundo
            const float dt = 1 / 72.0f;
            MenuLook quiet, follow;
            quiet.fixed = true;
            auto look = [&](MenuAnchor& a, const MenuLook& l, float yaw, float x, float seconds, bool menu) {
                const float head[3] = {x, 1.7f, 0};
                float moved = 0;
                for (float t = 0; t < seconds; t += dt) {
                    const float y = a.yaw(), px = a.pos()[0];
                    a.update(dt, yaw, head, menu, l);
                    if (t > 0) moved += std::fabs(a.yaw() - y) + std::fabs(a.pos()[0] - px);
                }
                return moved;
            };
            MenuAnchor a;
            look(a, quiet, 0.2f, 0, 0.1f, true);
            check(look(a, quiet, 1.0f, 0.3f, 10, true) + look(a, quiet, -0.7f, -0.3f, 10, true) == 0 && a.yaw() == 0.2f, "quieto: el menú no se mueve al mirar a los lados ni al inclinarse");
            a.reset();
            look(a, quiet, 0.5f, 0.1f, 0.1f, true);
            check(a.yaw() == 0.2f, "quieto: el menú siguiente de una conversación sale en el mismo sitio");
            a.reset();
            look(a, quiet, 1.2f, 0, 0.1f, true);
            check(a.yaw() == 1.2f, "quieto: un menú nuevo se abre delante de donde se mira");
            look(a, quiet, -2.0f, 0, 1.0f, true);
            const bool waits = a.yaw() == 1.2f;
            look(a, quiet, -2.0f, 0, 1.0f, true);
            check(waits && a.yaw() == -2.0f, "quieto: al darle la espalda un rato, vuelve a ponerse delante");
            look(a, quiet, -2.0f, 1.5f, 2.0f, true);
            check(std::fabs(a.pos()[0] - 1.5f) < 0.001f, "quieto: al irse lejos, vuelve a ponerse delante");
            a.recentered();
            look(a, quiet, 0.1f, 0, 0.1f, true);
            check(a.yaw() == 0.1f && a.pos()[0] == 0, "quieto: al centrar la vista, vuelve a ponerse delante");
            check(look(a, quiet, 0.4f, 0.1f, 5, false) == 0, "quieto: los subtítulos no siguen los movimientos pequeños");
            look(a, quiet, 1.4f, 0.6f, 5, false);
            check(std::fabs(a.yaw() - 1.4f) < 0.06f && std::fabs(a.pos()[0] - 0.6f) < 0.04f, "quieto: los subtítulos no se quedan atrás al girarse o andar");
            MenuAnchor b;
            look(b, follow, 0, 0, 0.1f, true);
            look(b, follow, 1.0f, 0, 3, true);
            TextPanel p = box;
            b.pin(p, true);
            check(std::fabs(b.yaw() - 1.0f) < 0.06f && !p.own, "siguiendo a la cabeza: como antes");

            // El cartel en su sitio: la cabeza se mueve y él no; con el menú puesto, solo se acerca
            const float unit[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
            TextDepth depth;
            const float h0[3] = {0, 1.7f, 0}, h1[3] = {0.2f, 1.6f, -0.1f};
            float m0[16], m1[16];
            MenuAnchor c;
            c.update(dt, 0, h0, true, quiet);
            TextPanel pin = box, loose = box;
            c.pin(pin, true);
            depth.view(h0, unit), depth.update(dt, {pin}), depth.model(pin, m0);
            depth.view(h1, unit), depth.update(dt, {pin}), depth.model(pin, m1);
            bool stays = true;
            for (int i = 0; i < 16; ++i) stays = stays && m0[i] == m1[i];
            depth.model(loose, m1);
            check(stays && m1[12] != m0[12], "quieto: el cartel no va con la cabeza");
            float wall = 0.6f;
            depth.ray = [&](const float*, const float*, float) { return wall; };
            for (int i = 0; i < 72; ++i) depth.update(dt, {pin});
            const float near = depth.distance();
            wall = -1;
            for (int i = 0; i < 72 * 5; ++i) depth.update(dt, {pin});
            const float after = depth.distance();
            for (int i = 0; i < 72 * 5; ++i) depth.update(dt, {box});
            check(near < 0.65f && std::fabs(after - near) < 0.01f && depth.distance() > 1.1f, "quieto: si algo se pone delante se acerca, y no va y viene");
        }
        {
            GameOptions g, h;
            const auto value = [](const GameOptions& x) { return optionRows(x, OptionsPage::kHands)[1].value; };
            check(value(g) == "Default" && changeOption(g, OptionsPage::kHands, 1, 1) && value(g) == "Get Ready" && !changeOption(g, OptionsPage::kHands, 1, 1), "Neutral Pose: elegirla empieza a medir, una vez");
            g.restStep = 0, g.rest.ahead = 0.3f, g.rest.palm = -0.2f;
            check(value(g) == "Custom" && g.save(file) && h.load(file) && std::fabs(h.rest.ahead - 0.3f) < 0.001f && std::fabs(h.rest.palm + 0.2f) < 0.001f && value(h) == "Custom", "y se guarda");
            resetOptions(h, OptionsPage::kHands);
            check(value(h) == "Default", "restablecer vuelve a la de fábrica");
            GameOptions same;
            check(same.save(file) && h.load(file) && value(h) == "Default", "la de fábrica, guardada y leída, sigue siéndolo");
        }
        int rows = 0;
        for (int p = 0; p < int(OptionsPage::kCount); ++p)
            for (size_t r = 0; r < optionRows(o, OptionsPage(p)).size(); ++r, ++rows) {
                const auto was = optionRows(o, OptionsPage(p))[r];
                if (was.info) {  // la lista de gestos: ni se cambia ni se sale de su sitio
                    check(!changeOption(o, OptionsPage(p), int(r), 1) && !was.about.empty() && was.about.size() <= 108 && was.value.size() <= 16, (std::string(optionsPageName(OptionsPage(p))) + ": " + was.label).c_str());
                    continue;
                }
                // El modo, a Custom: es el que enseña los ajustes que siguen
                const bool mode = OptionsPage(p) == display && was.value == "Performance";
                const bool moved = changeOption(o, OptionsPage(p), int(r), was.more && !mode ? 1 : -1);
                const auto now = optionRows(o, OptionsPage(p))[r];
                check(moved && (now.value != was.value || now.amount != was.amount), (std::string(optionsPageName(OptionsPage(p))) + ": " + was.label).c_str());
            }
        check(o.renderMode == GameOptions::Custom, "Display: modo Custom");
        {
            GameOptions test = o, other;
            const int index = int(optionRows(other, display).size()) - 1;
            check(changeOption(test, display, index, 1) && test.renderMode == GameOptions::Performance &&
                  test.save(file) && other.load(file) && other.renderMode == test.renderMode &&
                  other.subtitleHeight == 2, "se guardan Performance y la altura de subtítulos");
            check(changeOption(other, display, index, 1) && other.renderMode == GameOptions::BothEyes && other.save(file) &&
                  test.load(file) && test.renderMode == GameOptions::BothEyes && optionRows(other, display).size() == menu.size(),
                  "Performance 2: se guarda y también fija los tres ajustes");
            const auto textures = [&](const GameOptions& g) {
                const auto all = optionRows(g, display);
                for (int i = 0; i < int(all.size()); ++i) if (all[size_t(i)].label == "Textures (restart)") return i;
                return -1;
            };
            other.textures = 0, other.ownTextures = false;
            check(changeOption(other, display, index, 1) && other.renderMode == GameOptions::Quality && other.save(file) &&
                  test.load(file) && test.renderMode == GameOptions::Quality && optionRows(other, display).size() == menu.size() &&
                  other.objectTextureSize() == 1024 && optionRows(other, display)[size_t(textures(other))].value == "High" &&
                  !changeOption(other, display, textures(other), 1) && other.textures == 0,
                  "Quality: se guarda, lleva las texturas altas y no toca las elegidas");
            check(changeOption(other, display, index, 1) && other.renderMode == GameOptions::Custom && other.objectTextureSize() == 512 &&
                  optionRows(other, display).size() == menu.size() + 3 && other.antialias == o.antialias &&
                  other.spaceWarp == o.spaceWarp && other.dynamicResolution == o.dynamicResolution,
                  "Custom recupera los tres ajustes originales");
            other.ownTextures = true;
            check(other.objectTextureSize() == 1024 && optionRows(other, display)[size_t(textures(other))].value == "High" && !changeOption(other, display, textures(other), 1) &&
                  other.save(file) && test.load(file) && test.ownTextures && !GameOptions().ownTextures, "las texturas propias: de serie no; se guardan y piden las altas");
            other.ownTextures = false;
        }
        check(o.save(file) && back.load(file), "se guarda y se lee");
        o.restStep = 0;  // medir la postura no se guarda: solo lo medido
        check(o.vertibird && !back.vertibird, "el Vertibird de prueba se apaga al cerrar el juego");
        o.vertibird = false;
        back.snapTurn = o.snapTurn, back.seated = o.seated;  // estos dos los guarda Android
        bool same = true;
        for (int p = 0; p < int(OptionsPage::kCount); ++p) {
            const auto a = optionRows(o, OptionsPage(p)), b = optionRows(back, OptionsPage(p));
            for (size_t r = 0; r < a.size(); ++r) same = same && a[r].value == b[r].value && std::fabs(a[r].amount - b[r].amount) < 0.001f;
            resetOptions(o, OptionsPage(p));
        }
        check(same, "vuelven los mismos valores");
        check(o.renderMode == GameOptions::Performance && o.subtitleHeight == 1 && o.difficulty == 2 && o.volume[GameOptions::kMusic] == 0.4f && o.seated && !o.snapTurn && o.vatsMode == 1, "restablecer");
        // V.A.T.S. clásico de fábrica; lo ya elegido se queda
        auto vatsOf = [&](const char* text) {
            const std::string f = file + ".vats";
            if (FILE* h = std::fopen(f.c_str(), "w")) std::fputs(text, h), std::fclose(h);
            GameOptions x;
            return x.load(f) ? x.vatsMode : -1;
        };
        check(GameOptions().vatsMode == 1, "V.A.T.S. de fábrica: Classic");
        check(GameOptions().bulletCamera == 0, "cámara de la bala: apagada de fábrica");
        check(vatsOf("iDifficulty=3.000\n") == 1, "ajustes guardados sin el modo de V.A.T.S.: Classic");
        check(vatsOf("vatsModo=0.000\n") == 0 && vatsOf("vatsModo=1.000\n") == 1, "ajustes guardados con el modo de V.A.T.S.: el suyo");
        {
            // Solid NPCs in Combat: encendido de fábrica, también viniendo de la 2.4.1 o de la 2.5 (que lo guardaba apagado con otra
            // clave); si se apaga aquí, así se queda
            const std::string f = file + ".choque";
            const auto from = [&](const char* text) {
                GameOptions g;
                if (FILE* h = std::fopen(f.c_str(), "w")) std::fputs(text, h), std::fclose(h);
                return g.load(f) && g.difficulty == 3 && g.solidNpcs;
            };
            GameOptions x, y;
            std::remove(f.c_str());
            check(x.solidNpcs && !y.load(f) && y.solidNpcs, "Solid NPCs in Combat: encendido de fábrica y sin archivo");
            check(from("iDifficulty=3.000\n"), "Solid NPCs in Combat: encendido con ajustes de la 2.4.1");
            check(from("iDifficulty=3.000\nbSolidNpcs=0.000\n") && from("iDifficulty=3.000\nbSolidNpcs=1.000\n"), "Solid NPCs in Combat: encendido con ajustes de la 2.5");
            const auto page = OptionsPage::kGameplay;
            int row = -1;
            for (int i = 0; i < int(optionRows(x, page).size()); ++i) if (optionRows(x, page)[size_t(i)].label == "Solid NPCs in Combat") row = i;
            check(row >= 0 && optionRows(x, page)[size_t(row)].value == "On" && changeOption(x, page, row, 1) && !x.solidNpcs &&
                  optionRows(x, page)[size_t(row)].value == "Off" && x.save(f) && y.load(f) && !y.solidNpcs && y.save(f) && x.load(f) && !x.solidNpcs, "Solid NPCs in Combat: se apaga en el menú y sigue apagado al volver");
            resetOptions(x, page);
            check(x.solidNpcs && x.save(f) && y.load(f) && y.solidNpcs, "Solid NPCs in Combat: restablecer lo enciende, y se guarda");
            for (row = int(optionRows(x, page).size()) - 1; row >= 0 && optionRows(x, page)[size_t(row)].label != "Extra Gestures";) --row;
            check(row >= 0 && optionRows(x, page)[size_t(row)].value == "On" && changeOption(x, page, row, 1) && !x.moreGestures &&
                  optionRows(x, page)[size_t(row)].value == "Off" && x.save(f) && y.load(f) && !y.moreGestures, "Extra Gestures: encendido de fábrica, se apaga en el menú y se guarda");
            const auto grip = [&] {
                const auto rows = optionRows(x, OptionsPage::kControls);
                for (row = int(rows.size()) - 1; row >= 0 && rows[size_t(row)].label != "Grip Draw/Holster";) --row;
                return row >= 0 ? rows[size_t(row)].value : std::string();
            };
            check(grip() == "On" && changeOption(x, OptionsPage::kControls, row, 1) && !x.gripStow && grip() == "Off" && x.holsters && x.save(f) && y.load(f) && !y.gripStow,
                  "Grip Draw/Holster: encendido de fábrica, se apaga en el menú sin tocar las fundas, y se guarda");
        }
        for (int i = 0; i < 30; ++i) changeOption(o, OptionsPage::kAudio, 1, -1);
        check(o.volume[GameOptions::kMusic] == 0 && !changeOption(o, OptionsPage::kAudio, 1, -1), "la barra se para en 0");
        // Un tono por cada clase de sonido: solo se calla la suya
        auto loud = [](audio::Bus on, audio::Bus muted) {
            audio::Mixer m(48000);
            auto pcm = std::make_shared<audio::Pcm>();
            pcm->rate = 48000, pcm->channels = 1;
            for (int i = 0; i < 4800; ++i) pcm->samples.push_back(int16_t(8000 * std::sin(i * 0.05)));
            audio::VoiceParams v;
            v.bus = on;
            m.setBusGain(muted, 0);
            m.play(pcm, v);
            std::vector<float> out(960);
            m.render(out.data(), 480);
            float top = 0;
            for (float x : out) top = std::max(top, std::fabs(x));
            return top;
        };
        bool buses = true;
        for (int a = 0; a < audio::kBusMusic; ++a)
            for (int b = 0; b < audio::kBusMusic; ++b) buses = buses && (loud(audio::Bus(a), audio::Bus(b)) > 0.01f) == (a != b);
        check(buses, "cada volumen baja solo lo suyo");
        std::printf("%d opciones, %d fallos\n", rows, bad);
        return bad ? 1 : 0;
    }
    if (cmd == "titulo") {
        // titulo <Data> <salida>: el arranque y el menú de inicio, a <salida>_*.png
        if (argc < 4) return usage();
        std::string dir = argv[2], out = argv[3];
        EsmFile esm;
        GameData data;
        if (!esm.load(dir + "/Fallout3.esm", &err)) { std::fprintf(stderr, "%s\n", err.c_str()); return 1; }
        for (const char* n : {"Misc", "Textures"}) {
            auto a = std::make_unique<BsaArchive>();
            if (!a->open(dir + "/Fallout - " + n + ".bsa", &err)) { std::fprintf(stderr, "%s\n", err.c_str()); return 1; }
            data.addArchive(std::move(a));
        }
        StartMenuView view(data, menuSlides(esm, data));
        if (!view.load(&err)) { std::fprintf(stderr, "%s\n", err.c_str()); return 1; }
        auto shot = [&](const char* name, const StartMenuView::State& s) {
            std::vector<uint8_t> px, rgb;
            auto t = std::chrono::steady_clock::now();
            view.render(s, px);
            std::printf("%s: %.0f ms\n", name, 1000 * std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count());
            for (size_t i = 0; i < px.size(); ++i) if (i % 4 != 3) rgb.push_back(px[i]);
            writePng(out + "_" + name + ".png", MenuDoc::kW, MenuDoc::kH, rgb);
            drawHits(rgb, MenuDoc::kW, MenuDoc::kH, view.hits());
            writePng(out + "_zonas_" + name + ".png", MenuDoc::kW, MenuDoc::kH, rgb);
        };
        StartMenuView::State s;
        s.page = StartMenuView::Page::kLogo;
        shot("logo0", s); s.logo = 1; shot("logo1", s); s.logo = 2; shot("logo2", s);
        s.page = StartMenuView::Page::kMain;
        s.items = {"Continue", "New", "Load", "Import", "Settings", "Credits", "Quit"};
        shot("menu", s);
        {
            StartMenuView::State t;
            t.page = StartMenuView::Page::kConfirm, t.items = {"OK"};
            t.warning = "2 PC saves imported.", t.question = "1 file is not a Fallout 3 PC save that can be used here.";
            shot("importadas", t);
        }
        {
            StartMenuView::State t;
            t.page = StartMenuView::Page::kConfirm, t.items = {"Play it", "Skip it"};
            t.warning = "Play it from the day you were born, or skip it and read what happened.";
            t.question = "Do you want to start in Vault 101?";
            shot("empezar", t);
        }
        s.page = StartMenuView::Page::kLoad; s.slide = 3; s.selected = 1;
        s.loadItem = 2;
        s.saves = {{"AUTO", "Vault 101", "20 Dec 2026, 15:00", "Level 1", "00:41:07", "Albert"}, {"3", "Megaton", "19 Dec 2026, 22:10", "Level 4", "06:12:55", "Albert"}};
        shot("cargar", s);
        // Ajustes, con los valores de fábrica y cada apartado
        s = {};
        s.items = {"Continue", "New", "Load", "Import", "Settings", "Credits", "Quit"};
        s.settingsItem = 4;
        for (int p = 0; p < int(OptionsPage::kCount); ++p) s.categories.push_back(optionsPageName(OptionsPage(p)));
        s.categories.push_back("Data");
        s.categories.push_back("Update");
        s.page = StartMenuView::Page::kSettings;
        shot("ajustes", s);
        s.page = StartMenuView::Page::kOptions;
        for (int p = 0; p < int(OptionsPage::kCount); ++p) {
            s.category = p, s.selected = p == 1 ? 2 : 0;
            s.options = optionRows(GameOptions{}, OptionsPage(p));
            shot(("ajustes" + std::to_string(p + 1)).c_str(), s);
            if (p == int(OptionsPage::kHands))
                for (int i : {1, 6, 11, 12, 16}) s.selected = i, shot(("gestos" + std::to_string(i)).c_str(), s);
            if (p == int(OptionsPage::kDisplay)) {
                GameOptions custom;
                custom.renderMode = GameOptions::Custom;
                s.options = optionRows(custom, OptionsPage::kDisplay);
                s.selected = int(s.options.size()) - 1;
                shot("ajustes_custom", s);
            }
        }
        s.items.clear();
        s.categories.resize(size_t(OptionsPage::kCount));
        s.plain = true;
        shot("ajustes_partida", s);
        return 0;
    }

    if (cmd == "bsa" || cmd == "extract" || cmd == "checkbsa") {
        BsaArchive bsa;
        if (!bsa.open(argv[2], &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
        if (cmd == "bsa") {
            std::string filt = argc > 3 ? BsaArchive::normalize(argv[3]) : "";
            size_t shown = 0;
            for (const auto& e : bsa.entries())
                if (filt.empty() || e.path.find(filt) != std::string::npos) {
                    std::printf("%10u %c %s\n", e.size, e.compressed ? 'z' : ' ', e.path.c_str());
                    ++shown;
                }
            std::printf("%zu de %zu ficheros\n", shown, bsa.entries().size());
        } else if (cmd == "extract") {
            if (argc < 5) return usage();
            const auto* e = bsa.find(argv[3]);
            if (!e) { std::fprintf(stderr, "no estÃ¡: %s\n", argv[3]); return 1; }
            std::vector<uint8_t> out;
            if (!bsa.read(*e, out, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
            FILE* f = std::fopen(argv[4], "wb");
            if (!f) return 1;
            std::fwrite(out.data(), 1, out.size(), f);
            std::fclose(f);
            std::printf("%zu bytes -> %s\n", out.size(), argv[4]);
        } else {
            size_t bad = 0, total = 0;
            uint64_t bytes = 0;
            std::vector<uint8_t> out;
            for (const auto& e : bsa.entries()) {
                ++total;
                if (!bsa.read(e, out, &err)) {
                    if (bad++ < 10) std::printf("FALLO %s: %s\n", e.path.c_str(), err.c_str());
                } else {
                    bytes += out.size();
                }
            }
            std::printf("%zu ficheros, %zu fallos, %.1f MB descomprimidos, %.1f s\n", total, bad, bytes / 1e6, secs());
            return bad ? 1 : 0;
        }
        return 0;
    }

    // Los nombres (EDID) que salen leyendo solo el principio de cada registro, contra los de descomprimirlo entero; y el
    // índice, pedido desde dos hilos a la vez como en las gafas (la carga y el menú)
    if (cmd == "nombres") {
        EsmFile esm;
        if (!loadGame(esm, argv[2], &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
        const double before = secs();
        const Record *a = nullptr, *b = nullptr;
        std::thread other([&] { a = esm.byEditorId("Vault101a"); });
        b = esm.byEditorId("MegatonWorld");
        other.join();
        const double took = secs() - before;
        size_t named = 0, bad = !a + !b;
        std::vector<SubRecord> subs;
        std::vector<uint8_t> scratch;
        for (const Record& r : esm.records()) {
            std::string want;
            if (esm.subRecords(r, subs, scratch))
                for (const SubRecord& s : subs)
                    if (s.type == fourcc("EDID")) {
                        want.assign(reinterpret_cast<const char*>(s.data), strnlen(reinterpret_cast<const char*>(s.data), s.size));
                        break;
                    }
            const std::string got = esm.editorId(r);
            named += !got.empty();
            if (got != want && ++bad < 10) std::printf("MAL %08X: «%s» y es «%s»\n", r.formId, got.c_str(), want.c_str());
        }
        std::printf("%zu registros, %zu con nombre, %zu mal; el índice, en %.2f s\n", esm.records().size(), named, bad, took);
        return bad ? 1 : 0;
    }

    if (cmd == "esm" || cmd == "cells") {
        EsmFile esm;
        std::vector<std::string> missing;
        if (!loadGame(esm, argv[2], &err, &missing)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
        std::printf("%zu registros, %zu grupos, cargado en %.1f s\n", esm.records().size(), esm.groups().size(), secs());
        for (size_t i = 0; i < esm.plugins().size(); ++i) {
            const auto& st = esm.pluginStats(i);
            std::printf("plugin %02zX %-18s %7zu nuevos, %6zu sustituidos, %7zu formID renumerados\n", i,
                        esm.plugins()[i].c_str(), st.added, st.overridden, st.remapped);
        }
        for (const auto& m : missing) std::printf("no está: %s (se juega sin él)\n", m.c_str());
        for (const auto& m : esm.masters()) std::printf("mÃ¡ster: %s\n", m.c_str());
        if (cmd == "esm") {
            std::map<std::string, size_t> counts;
            size_t badSubs = 0;
            std::vector<SubRecord> subs;
            std::vector<uint8_t> scratch;
            for (const auto& r : esm.records()) {
                counts[fourccStr(r.type)]++;
                if (!esm.subRecords(r, subs, scratch)) ++badSubs;
            }
            std::vector<std::pair<size_t, std::string>> v;
            for (auto& [k, n] : counts) v.push_back({n, k});
            std::sort(v.rbegin(), v.rend());
            for (auto& [n, k] : v) std::printf("%-5s %8zu\n", k.c_str(), n);
            std::printf("registros con subregistros ilegibles: %zu (%.1f s)\n", badSubs, secs());
            // Comprobación de los formID de cada plugin: la base (NAME) de las referencias y la celda o el
            // mundo de sus grupos tienen que existir
            std::vector<size_t> refs(esm.plugins().size()), badRefs(esm.plugins().size());
            for (const auto& r : esm.records()) {
                if (r.type != fourcc("REFR") && r.type != fourcc("ACHR") && r.type != fourcc("ACRE")) continue;
                ++refs[r.file];
                uint32_t base = 0;
                if (esm.subRecords(r, subs, scratch))
                    for (const auto& s : subs)
                        if (s.type == fourcc("NAME") && s.size >= 4) std::memcpy(&base, s.data, 4);
                if (!esm.byFormId(base) || !esm.cellOf(r)) ++badRefs[r.file];
            }
            size_t bad = 0;
            for (size_t i = 0; i < refs.size(); ++i) {
                std::printf("%-18s %7zu referencias, %zu sin base o sin celda\n", esm.plugins()[i].c_str(), refs[i], badRefs[i]);
                bad += badRefs[i];
            }
            (void)bad;  // Fallout3.esm ya trae unas 800 así: solo se informa
            return badSubs ? 1 : 0;
        }
        std::string filt = argc > 3 ? argv[3] : "";
        std::transform(filt.begin(), filt.end(), filt.begin(), ::tolower);
        size_t n = 0;
        for (const auto& r : esm.records()) {
            if (r.type != fourcc("CELL")) continue;
            const Group* g = r.parentGroup >= 0 ? &esm.groups()[r.parentGroup] : nullptr;
            if (!g || g->type != kGroupInteriorSubBlock) continue;
            std::string id = esm.editorId(r), lid = id;
            std::transform(lid.begin(), lid.end(), lid.begin(), ::tolower);
            if (!filt.empty() && lid.find(filt) == std::string::npos) continue;
            std::printf("%08X %-40s %zu refs\n", r.formId, id.c_str(), esm.cellChildren(r).size());
            ++n;
        }
        std::printf("%zu celdas interiores\n", n);
        return 0;
    }
    if (cmd == "nifcheck" || cmd == "ddscheck") {
        // f3info nifcheck <archivo.bsa>: lee todos los .nif (o .dds) del archivo
        BsaArchive bsa;
        if (!bsa.open(argv[2], &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
        const char* ext = cmd == "nifcheck" ? ".nif" : ".dds";
        size_t ok = 0, bad = 0, shapes = 0, skinned = 0, noTex = 0, tris = 0;
        std::map<std::string, size_t> reasons;
        std::vector<uint8_t> buf;
        for (const auto& e : bsa.entries()) {
            if (e.path.size() < 4 || e.path.compare(e.path.size() - 4, 4, ext) != 0) continue;
            if (!bsa.read(e, buf, &err)) { ++bad; reasons["lectura BSA"]++; continue; }
            if (cmd == "nifcheck") {
                NifModel m;
                if (!loadNif(buf.data(), buf.size(), m, &err)) {
                    ++bad;
                    if (reasons[err]++ < 2) std::printf("  %s: %s\n", e.path.c_str(), err.c_str());
                    continue;
                }
                ++ok;
                // Sentido de los triángulos: ¿el producto vectorial (b-a)x(c-a) apunta como la normal?
                for (const auto& s : m.shapes) {
                    if (s.normals.empty()) continue;
                    for (size_t t = 0; t + 2 < s.indices.size(); t += 3) {
                        const float* a = &s.positions[s.indices[t] * 3];
                        const float* b = &s.positions[s.indices[t + 1] * 3];
                        const float* c = &s.positions[s.indices[t + 2] * 3];
                        float u[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]};
                        float v[3] = {c[0] - a[0], c[1] - a[1], c[2] - a[2]};
                        float n[3] = {u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]};
                        const float* vn = &s.normals[s.indices[t] * 3];
                        float d = n[0] * vn[0] + n[1] * vn[1] + n[2] * vn[2];
                        if (d > 0) reasons["(sentido) antihorario = normal"]++;
                        else if (d < 0) reasons["(sentido) horario = normal"]++;
                    }
                }
                if (m.skippedEditorMarkers) reasons["(marcador) modelos con EditorMarker"]++;
                if (m.skippedRefraction) reasons["(refracción) modelos con formas que solo deforman lo de detrás"]++;
                shapes += m.shapes.size();
                skinned += m.skippedSkinned;
                for (const auto& s : m.shapes) {
                    if (s.diffuse.empty()) ++noTex;
                    tris += s.indices.size() / 3;
                }
            } else {
                Image img;
                if (!decodeDds(buf.data(), buf.size(), img, 512, &err)) {
                    ++bad;
                    if (reasons[err]++ < 2) std::printf("  %s: %s\n", e.path.c_str(), err.c_str());
                    continue;
                }
                ++ok;
            }
        }
        std::printf("%zu bien, %zu mal", ok, bad);
        if (cmd == "nifcheck") std::printf(", %zu formas, %zu triÃ¡ngulos, %zu sin textura, %zu con esqueleto (saltadas)", shapes, tris, noTex, skinned);
        std::printf(", %.1f s\n", secs());
        for (auto& [k, n] : reasons) std::printf("  %6zu  %s\n", n, k.c_str());
        return 0;
    }

    if (cmd == "nifdump") {
        // f3info nifdump <archivo.bsa> <ruta.nif> <tipo de bloque>: muestra en hexadecimal los bloques de ese tipo
        if (argc < 5) return usage();
        BsaArchive bsa;
        if (!bsa.open(argv[2], &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
        std::vector<uint8_t> buf;
        const auto* e = bsa.find(argv[3]);
        if (!e || !bsa.read(*e, buf, &err)) { std::fprintf(stderr, "no se pudo leer\n"); return 1; }
        std::string out;
        if (!dumpNifBlocks(buf.data(), buf.size(), argv[4], out)) { std::fprintf(stderr, "NIF no válido\n"); return 1; }
        std::fputs(out.c_str(), stdout);
        return 0;
    }

    if (cmd == "record") {
        // f3info record <archivo.esm> <EditorID o formID hex> [más...]: subregistros en hexadecimal
        if (argc < 4) return usage();
        EsmFile esm;
        if (!loadGame(esm, argv[2], &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
        for (int a = 3; a < argc; ++a) {
            const Record* r = esm.byEditorId(argv[a]);
            if (!r) r = esm.byFormId(uint32_t(std::strtoul(argv[a], nullptr, 16)));
            if (!r) { std::printf("%s: no está\n", argv[a]); continue; }
            std::printf("== %s %08X %s flags=%08X\n", fourccStr(r->type).c_str(), r->formId, esm.editorId(*r).c_str(), r->flags);
            std::vector<SubRecord> subs;
            std::vector<uint8_t> scratch;
            esm.subRecords(*r, subs, scratch);
            for (const auto& s : subs) {
                std::printf("  %s %4u:", fourccStr(s.type).c_str(), s.size);
                for (uint32_t i = 0; i < s.size && i < 48; ++i) std::printf(" %02x", s.data[i]);
                if (s.size > 48) std::printf(" ...");
                std::printf("\n");
            }
        }
        return 0;
    }

    if (cmd == "render") {
        // f3info render <carpeta Data> <celda> <salida.png> [giro en grados] [dx dy dz] [inclinación]
        if (argc < 5) return usage();
        std::string dir = argv[2];
        EsmFile esm;
        if (!loadGame(esm, dir, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
        GameData gd;
        if (!openGameArchives(esm, dir, gd, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
        CellScene sc;
        if (!buildCell(esm, gd, argv[3], sc, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
        if (const Record* own = std::getenv("F3_NIEVE") ? esm.byEditorId(sc.cellEditorId) : nullptr) addPlaced(esm, gd, festivePlaces(own->formId), sc);
        layPlacedDead(esm, gd, sc);
        if (std::getenv("F3_SUELO")) {  // cada personaje sobre el suelo, como al montar la celda en las gafas
            CollisionWorld ground;
            ground.build(sc);
            placeActorsOnGround(sc, ground);
        }
        std::vector<Image> imgs(sc.textures.size());
        std::vector<uint8_t> buf;
        for (size_t i = 0; i < sc.textures.size(); ++i)
            if (gd.read(sc.textures[i], buf)) decodeSceneTexture(sc.textures[i], buf, imgs[i], std::getenv("F3_LADO") ? std::atoi(std::getenv("F3_LADO")) : 256);  // F3_LADO: más grandes, para compararlas
        PreviewMirrors mirrors;
        if (nifRelief && !std::getenv("F3_SIN_REFLEJOS")) mirrors.load(gd, sc.models), setPreviewMirrors(&mirrors);
        PreviewCamera cam;
        cam.pos[0] = sc.spawn[0];
        cam.pos[1] = sc.spawn[1];
        cam.pos[2] = sc.spawn[2] + 112;  // ojos a 1,6 m
        cam.heading = sc.spawnYaw + (argc > 5 ? float(std::atof(argv[5])) * 3.14159265f / 180 : 0.0f);
        if (argc > 5 && argv[5][0] == '#') {
            // #n: delante de la cara del enésimo personaje de la celda
            int left = std::atoi(argv[5] + 1);
            for (const Placement& p : sc.placements) {
                if (!p.actor || left-- > 0) continue;
                for (int i = 0; i < 3; ++i) cam.pos[i] = p.m[12 + i] + p.m[4 + i] * 55 + (i == 2 ? 112.0f : 0.0f);
                cam.heading = std::atan2(-p.m[4], -p.m[5]), cam.pitch = 0;
                break;
            }
        } else if (argc > 5 && argv[5][0] == '@') {
            // @x,y,z,rumbo[,inclinación]: ojos en ese punto del mundo (grados)
            float v[5] = {0, 0, 0, 0, 0};
            std::sscanf(argv[5] + 1, "%f,%f,%f,%f,%f", &v[0], &v[1], &v[2], &v[3], &v[4]);
            for (int i = 0; i < 3; ++i) cam.pos[i] = v[i];
            cam.heading = v[3] * 3.14159265f / 180;
            cam.pitch = v[4] * 3.14159265f / 180;
        } else if (argc > 8)
            for (int i = 0; i < 3; ++i) cam.pos[i] += float(std::atof(argv[6 + i]));
        if (argc > 9) cam.pitch = float(std::atof(argv[9])) * 3.14159265f / 180;
        // F3_FOCOS=1: con los focos de las lámparas (modo Quality). F3_LINTERNA=1: con la luz del Pip-Boy hacia donde se mira,
        // desde la mano izquierda
        if (std::getenv("F3_FOCOS")) {
            CollisionWorld walls;
            walls.build(sc);
            sceneSpots(sc, walls);
            std::printf("focos: %zu\n", sc.spots.size());
            for (const SpotLight& s : sc.spots)
                std::printf("  (%.0f %.0f %.0f) hacia (%.2f %.2f %.2f) borde %.0f grados, hasta %.0f, radio %.0f, color %.2f %.2f %.2f%s, %s\n", s.pos[0], s.pos[1], s.pos[2], s.dir[0], s.dir[1],
                            s.dir[2], std::acos(s.cosOut) * 57.3f, s.end, s.radius, s.colorG[0], s.colorG[1], s.colorG[2], s.pulse >= 0 ? " parpadea" : "",
                            sc.modelKeys[size_t(sc.placements[size_t(s.source)].model)].c_str());
        }
        SpotLight lamp;
        bool lampOn = false;
        if (PointLight base; std::getenv("F3_LINTERNA") && esm.byEditorId("PipboyLight640") && lightOf(esm, esm.byEditorId("PipboyLight640")->formId, base)) {
            const float sh = std::sin(cam.heading), ch = std::cos(cam.heading);
            const float dir[3] = {sh * std::cos(cam.pitch), ch * std::cos(cam.pitch), std::sin(cam.pitch)};
            const float hand[3] = {cam.pos[0] - ch * 15 + sh * 30, cam.pos[1] + sh * 15 + ch * 30, cam.pos[2] - 25};
            sc.spots.push_back(lamp = pipBoySpot(base, hand, dir));
            lampOn = true;
        }
        // Exposición automática y brillo de lo que emite luz, como en las gafas (--sin-hdr: sin ellos)
        bool hdr = true;
        for (int i = 5; i < argc; ++i) hdr = hdr && std::string(argv[i]) != "--sin-hdr";
        ImageSpace is;
        if (hdr && sc.imageSpace && loadImageSpace(esm, sc.imageSpace, is) && is.targetLum > 0) {
            CollisionWorld cw;
            cw.build(sc);
            AutoExposure ae;
            const float lum = sceneLuminance(sc, cw, cam.pos, cam.heading);
            cam.exposure = ae.update(lum, 0, is.targetLum, is.eyeAdapt, kMaxExposure);
            cam.emissiveMult = is.emissiveMult;
            std::printf("exposición: luminosidad %.3f, objetivo %.2f -> x%.2f; lo que emite luz x%.1f\n", lum, is.targetLum,
                        cam.exposure, cam.emissiveMult);
            if (lampOn)  // la linterna, siempre igual de fuerte
                for (float& c : sc.spots.back().colorG) c *= std::pow(cam.exposure, -1 / 2.2f);
        }
        for (int i = 5; i < argc; ++i)
            if (std::string(argv[i]) == "--sin-brillo") setPreviewGlow(false);  // sin mapas de brillo, para comparar
            else if (std::string(argv[i]) == "--pelo-viejo") setPreviewOldHair(true);
        std::printf("cámara (%.0f, %.0f, %.0f) rumbo %.1f (inicio %.1f)\n", cam.pos[0], cam.pos[1], cam.pos[2], cam.heading * 180 / 3.14159265f, sc.spawnYaw * 180 / 3.14159265f);
        PreviewWater water;  // F3_SIN_AGUA=1: como hasta la 2.6.3, un objeto liso
        if (!std::getenv("F3_SIN_AGUA")) {
            CollisionWorld ground;
            ground.build(sc);
            buildIndoorWater(esm, sc, ground, water.surfaces);
            water.waves.assign(water.surfaces.size(), waterPattern());
            water.time = 12;
            setPreviewWater(&water);
        }
        SceneFx fx;
        FxFrame fxFrame;
        double fxMax = 0;
        const double fxMs = simulateFx(sc, cam, 12, &esm, 12, fx, fxFrame, &fxMax);
        std::printf("efectos: %d partículas a la vista en %d sistemas y %zu lotes (%zu triángulos), %d vivas; CPU %.3f ms, máx. %.3f\n",
                    fxFrame.particles, fxFrame.systems, fxFrame.batches.size(), fxFrame.vertices.size() / 2, fx.alive(), fxMs, fxMax);
        PreviewFx pfx{&fx, &fxFrame};
        FxFrame marks;
        if (nifRelief && !std::getenv("F3_SIN_SOMBRAS")) simulateShadows(sc, cam, nullptr, imgs, marks), pfx.marks = &marks;
        if (nifRelief && !std::getenv("F3_SIN_HALOS")) sceneHalos(gd, sc), festiveHalos(sc), simulateHalos(sc, cam, nullptr, fx, imgs, fxFrame);
        setPreviewFx(&pfx);
        if (!renderPreview(sc, imgs, cam, 1280, 720, argv[4])) { std::fprintf(stderr, "no se pudo escribir\n"); return 1; }
        std::printf("%s (%.1f s)\n", argv[4], secs());
        return 0;
    }

    if (cmd == "walk") {
        // f3info walk <carpeta Data> <celda> [segundos]: simula al jugador andando desde el inicio en 8 direcciones
        if (argc < 4) return usage();
        std::string dir = argv[2];
        EsmFile esm;
        if (!loadGame(esm, dir, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
        GameData gd;
        if (!openGameArchives(esm, dir, gd, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
        CellScene sc;
        if (!buildCell(esm, gd, argv[3], sc, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
        CollisionWorld cw;
        cw.build(sc);
        if (argc > 4 && std::string(argv[4]) == "--stairs") {
            int runs = 0, failed = 0;
            for (const auto& p : sc.placements) {
                if (p.model < 0 || sc.modelKeys[p.model].find("rclgstairs01.nif") == std::string::npos) continue;
                for (float side : {-24.f, 4.f, 32.f}) for (int dir : {1, -1}) {
                    float y = dir > 0 ? -115.f : 110.f;
                    float at[3] = {p.m[12] + p.m[0]*side + p.m[4]*y, p.m[13] + p.m[1]*side + p.m[5]*y, p.m[14] + (dir > 0 ? 0 : 224)};
                    float vz = 0;
                    for (int n = 0; n < 118; ++n) cw.move(at, p.m[4]*dir*2, p.m[5]*dir*2, vz, 1.f/72);
                    const float dz = at[2] - p.m[14];
                    const float end = (at[0]-p.m[12])*p.m[4] + (at[1]-p.m[13])*p.m[5];
                    ++runs;
                    if (dir > 0 ? (dz < 218 || end < 90) : (std::fabs(dz) > 8 || end > -95)) {
                        ++failed;
                        std::printf("%08X lado %.0f dir %d: fin %.1f altura %.1f\n",p.refId,side,dir,end,dz);
                    }
                }
            }
            std::printf("%d tramos, %d fallos\n",runs,failed);
            return !runs || failed;
        }
        placeActorsOnGround(sc, cw);
        std::printf("colisiones: %zu triángulos (%.1f s)\n", cw.triangleCount(), secs());
        float start[3] = {sc.spawn[0], sc.spawn[1], sc.spawn[2]};
        float g;
        if (cw.groundHeight(start[0], start[1], start[2] + 64, start[2] - 512, g)) {
            std::printf("inicio (%.0f, %.0f, %.0f), suelo a %.1f\n", start[0], start[1], start[2], g);
            start[2] = g;
        } else {
            std::printf("inicio (%.0f, %.0f, %.0f): SIN SUELO debajo\n", start[0], start[1], start[2]);
        }
        float seconds = argc > 4 ? float(std::atof(argv[4])) : 6.0f;
        const float dt = 1.0f / 72, speed = 2.0f * 70.0f;
        for (int d = 0; d < 8; ++d) {
            float a = sc.spawnYaw + d * 3.14159265f / 4;   // rumbo del juego: horario desde +Y
            float fx = std::sin(a), fy = std::cos(a);
            float p[3] = {start[0], start[1], start[2]}, vz = 0;
            float zmin = p[2], zmax = p[2];
            int airborne = 0;
            for (int i = 0; i < int(seconds / dt); ++i) {
                if (!cw.move(p, fx * speed * dt, fy * speed * dt, vz, dt)) ++airborne;
                zmin = std::min(zmin, p[2]);
                zmax = std::max(zmax, p[2]);
            }
            float moved = std::sqrt((p[0] - start[0]) * (p[0] - start[0]) + (p[1] - start[1]) * (p[1] - start[1]));
            std::printf("  %3d°: avanza %6.0f de %6.0f, z %7.1f..%7.1f, en el aire %d/%d, fin (%+.0f %+.0f)\n", d * 45, moved,
                        seconds * speed, zmin, zmax, airborne, int(seconds / dt), p[0] - start[0], p[1] - start[1]);
        }
        // Personajes: andar derecho hacia cada uno desde 150 unidades; no debe poder atravesarlo
        std::printf("personajes con colisión: %zu\n", cw.actorCount());
        int tested = 0, crossed = 0;
        float minGap = 1e9f;
        for (const Placement& a : sc.placements) {
            if (!a.actor || a.hidden) continue;
            float ax = a.m[12], ay = a.m[13];
            float p[3] = {ax - 150.0f, ay, a.m[14]}, vz = 0;
            if (!cw.groundHeight(p[0], p[1], p[2] + 64, p[2] - 256, p[2])) continue;
            ++tested;
            float closest = 1e9f;
            for (int i = 0; i < int(3.0f / dt); ++i) {
                cw.move(p, speed * dt, 0, vz, dt);
                closest = std::min(closest, std::sqrt((p[0] - ax) * (p[0] - ax) + (p[1] - ay) * (p[1] - ay)));
            }
            if (p[0] > ax + CollisionWorld::kRadius) ++crossed;  // acabó al otro lado
            minGap = std::min(minGap, closest);
        }
        std::printf("  probados %d, atravesados %d, distancia mínima al centro %.1f (jugador %.0f)\n", tested,
                    crossed, tested ? minGap : 0.0f, CollisionWorld::kRadius);
        // Tamaño de cada cilindro (sale de la caja del modelo)
        for (size_t i = 0; i < cw.actorCount() && i < 12; ++i) {
            int pi;
            float r, h;
            cw.actorCylinder(i, pi, r, h);
            const Placement& a = sc.placements[size_t(pi)];
            const Record* base = esm.byFormId(a.baseId);
            std::printf("    %-28s radio %5.1f alto %5.1f\n", base ? esm.editorId(*base).c_str() : "?", r, h);
        }
        // Salto en el sitio desde el inicio: altura máxima, tiempo en el aire y que vuelva al mismo suelo
        {
            float p[3] = {start[0], start[1], start[2]}, vz = CollisionWorld::jumpVelocity();
            float top = p[2];
            int frames = 0;
            bool landed = false;
            for (; frames < int(3.0f / dt); ++frames) {
                landed = cw.move(p, 0, 0, vz, dt) && frames > 0;
                top = std::max(top, p[2]);
                if (landed) break;
            }
            std::printf("salto: v0 %.0f u/s, sube %.1f (esperado %.0f), en el aire %.2f s, aterriza %s a z %.1f (salió de %.1f)\n",
                        CollisionWorld::jumpVelocity(), top - start[2], CollisionWorld::kJumpHeight, frames * dt,
                        landed ? "sí" : "NO", p[2], start[2]);
            // Salto andando hacia delante, con techo: no debe atravesar nada ni quedarse flotando
            float q[3] = {start[0], start[1], start[2]};
            float a = sc.spawnYaw;
            int jumps = 0, stuckAir = 0;
            float vz2 = 0;
            for (int i = 0; i < int(seconds / dt); ++i) {
                bool on = cw.move(q, std::sin(a) * speed * dt, std::cos(a) * speed * dt, vz2, dt);
                if (on) { vz2 = CollisionWorld::jumpVelocity(); ++jumps; stuckAir = 0; }
                else if (++stuckAir > int(2.0f / dt)) break;
            }
            std::printf("saltando hacia delante %.0f s: %d saltos, %s\n", seconds, jumps,
                        stuckAir > int(2.0f / dt) ? "SE QUEDA EN EL AIRE" : "bien");
        }
        std::printf("(%.1f s)\n", secs());
        return 0;
    }

    if (cmd == "body") {
        // f3info body <carpeta Data> [salida sin extensión]: monta el cuerpo del jugador, lo posa con unos mandos de
        // prueba, mide la IK y pinta dos PNG (de frente y desde los ojos mirando abajo)
        std::string dir = argv[2];
        std::string outBase = argc > 3 ? argv[3] : "cuerpo";
        EsmFile esm;
        if (!loadGame(esm, dir, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
        GameData gd;
        if (!openGameArchives(esm, dir, gd, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
        PlayerBody body;
        // --mujer, --nino (AgeRace -1) y --ropa EDID[,EDID...] ("--ropa -" sin nada): como en la partida
        bool custom = false;
        ActorLook who;
        bool hasWho = false;
        std::vector<uint32_t> outfit;
        for (int i = 4; i < argc; ++i) {
            std::string o = argv[i];
            if (o == "--quien" && i + 1 < argc) {  // la cara y la ropa de un personaje: --quien MisterBurkeRef
                f3net::Look l;
                if (!npcLook(esm, argv[++i], l)) { std::fprintf(stderr, "no se puede vestir de %s\n", argv[i]); return 1; }
                for (uint32_t id : l.outfit) std::printf("  lleva %s\n", esm.editorId(*esm.byFormId(id)).c_str());
                who = lookOf(l), hasWho = custom = true, outfit = l.outfit;
            }
            if (o == "--mujer") FaceState::get().setPlayerFemale(esm, true);
            if (o == "--nino") FaceState::get().agePlayer(esm, -1);
            if (o == "--ropa" && i + 1 < argc) {
                custom = true;
                std::string l = argv[++i];
                for (size_t at = 0; at <= l.size();) {
                    size_t c = std::min(l.find(',', at), l.size());
                    if (const Record* r = esm.byEditorId(l.substr(at, c - at))) outfit.push_back(r->formId);
                    at = c + 1;
                }
            }
        }
        if (!(custom ? buildPlayerBody(esm, gd, body, outfit, &err, true, hasWho ? &who : nullptr) : buildPlayerBody(esm, gd, body, &err))) { std::fprintf(stderr, "cuerpo: %s\n", err.c_str()); return 1; }
        size_t hidden = 0, maxBones = 0;
        for (size_t i = 0; i < body.model.shapes.size(); ++i) {
            hidden += body.visible[i] ? 0 : 1;
            maxBones = std::max(maxBones, body.model.shapes[i].skin.bones.size());
        }
        std::printf("cuerpo: %zu formas (%zu ocultas: cabeza), %zu texturas, escala %.2f, hasta %zu huesos por forma\n",
                    body.model.shapes.size(), hidden, body.textures.size(), body.scale, maxBones);
        for (size_t i = 0; i < body.model.shapes.size(); ++i)
            std::printf("  forma %zu %s %s\n", i, body.visible[i] ? "  " : "X ", body.model.shapes[i].diffuse.c_str());
        if (body.screenValid)
            std::printf("pantalla del Pip-Boy (antebrazo): centro (%.1f %.1f %.1f) normal (%.2f %.2f %.2f) %.1f x %.1f\n",
                        body.screenCenter[0], body.screenCenter[1], body.screenCenter[2], body.screenNormal[0],
                        body.screenNormal[1], body.screenNormal[2], body.screenW, body.screenH);
        else
            std::printf("pantalla del Pip-Boy: NO ENCONTRADA\n");
        std::string weapName = argc > 4 ? argv[4] : "Weap10mmPistol";
        if (loadPlayerWeapon(esm, gd, weapName, body, &err))
            std::printf("arma %s: %zu formas, boca (%.1f %.1f %.1f), cañón (%.0f %.0f %.0f)\n", body.weaponName.c_str(),
                        body.weapon.shapes.size(), body.muzzle[0], body.muzzle[1], body.muzzle[2], body.barrel[0],
                        body.barrel[1], body.barrel[2]);
        else
            std::printf("arma: %s\n", err.c_str());
        err.clear();
        bool loco = loadPlayerLocomotion(gd, body, &err);
        std::printf("andar: %s, ritmo de pie %.0f u/s, agachado %.0f u/s, los ojos bajan %.1f agachado\n",
                    loco ? "todas las animaciones" : ("faltan " + err).c_str(), body.locoSpeed[0], body.locoSpeed[1],
                    body.crouchDrop);
        // Lo que avanza cada media vuelta (un paso) y si los pies de andar y correr van a la vez
        for (int p = 0; p < 2; ++p) {
            static const char* const kWay[] = {"reposo", "adelante", "atrás", "izquierda", "derecha"};
            for (int k = 1; k < PlayerBody::kLocoCount; ++k) {
                const KfAnim *a = body.loco[p][k].get(), *f = body.locoFast[p][k].get();
                if (!a || !f) continue;
                std::printf("  %s %-9s andar %.0f u/s, paso de %.0f u; correr %.0f u/s, paso de %.0f u, fase %+.2f\n", p ? "agachado" : "de pie  ",
                            kWay[k], rootSpeed(*a), rootSpeed(*a) * a->duration / 2, rootSpeed(*f), rootSpeed(*f) * f->duration / 2,
                            body.fastPhase[p][k]);
            }
        }
        // Un segundo a cada velocidad: vueltas de la animación por segundo
        for (auto [v, r] : {std::pair<float, float>{77, 0}, {308, 1}}) {
            BodyPoseInput bi;
            bi.eye[0] = bi.eye[1] = 0, bi.eye[2] = 120, bi.headYaw = 0, bi.feetZ = 0;
            bi.vel[1] = v, bi.run = r, bi.dt = 0.01f;
            BodyPoseState bs;
            std::vector<NifXform> bw;
            float turns = 0, was = 0;
            for (int i = 0; i < 100; ++i) {
                posePlayerBody(body, bs, bi, 0, bw);
                turns += std::fmod(bs.phase - was + 1, 1.0f), was = bs.phase;
            }
            std::printf("  a %.0f u/s: %.2f vueltas por segundo\n", v, turns);
        }

        // Mandos de prueba: puños delante del pecho (ejes del agarre: X derecha, Y arriba, -Z adelante)
        BodyPoseInput in;
        in.eye[0] = 0; in.eye[1] = 0; in.eye[2] = 120;
        in.headYaw = 0;
        in.feetZ = 0;
        const float fist[9] = {1, 0, 0, 0, 0, -1, 0, 1, 0};
        // Mano izquierda girada para mirar el Pip-Boy: el dorso de la muñeca hacia los ojos
        const float c = std::cos(1.4f), s = std::sin(1.4f);  // ~80° alrededor del eje del brazo (adelante, +Y)
        const float roll[9] = {c, 0, s, 0, 1, 0, -s, 0, c};
        float watch[9];
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j)
                watch[i * 3 + j] = roll[i * 3] * fist[j] + roll[i * 3 + 1] * fist[3 + j] + roll[i * 3 + 2] * fist[6 + j];
        // Apuntar: mano derecha a la altura del pecho, el mando inclinado como se sujeta al apuntar (los dedos
        // del agarre, F, van rectos adelante: el mando se levanta kHandPitch)
        const float pc = std::cos(0.6f), pss = std::sin(0.6f);
        const float aim[9] = {1, 0, 0, 0, -pss, -pc, 0, pc, -pss};
        // Andar y agacharse: velocidad del stick (adelante = +Y), fase del paso y cuánto bajan los ojos
        struct Pose {
            const char* name; float l[3], r[3]; const float* lr; const float* rr; bool armed;
            float vy = 0, phase = 0, drop = 0, run = 0, vx = 0;
        };
        const float crouch = body.crouchDrop > 1 ? body.crouchDrop : 40;
        const Pose poses[] = {{"punos", {-14, 32, 75}, {14, 32, 75}, fist, fist, false},
                              {"reloj", {-6, 26, 88}, {22, 28, 60}, watch, fist, false},
                              {"arma", {-14, 30, 75}, {10, 38, 98}, fist, aim, true},
                              {"andar", {-14, 30, 75}, {10, 38, 98}, fist, aim, true, 77, 0.25f, 0},
                              {"andar2", {-14, 30, 75}, {10, 38, 98}, fist, aim, true, 77, 0.75f, 0},
                              {"correr", {-14, 30, 75}, {10, 38, 98}, fist, aim, true, 308, 0.0f, 0, 1},
                              {"correr2", {-14, 30, 75}, {10, 38, 98}, fist, aim, true, 308, 0.25f, 0, 1},
                              {"correr3", {-14, 30, 75}, {10, 38, 98}, fist, aim, true, 308, 0.5f, 0, 1},
                              {"correr4", {-14, 30, 75}, {10, 38, 98}, fist, aim, true, 308, 0.75f, 0, 1},
                              {"correr_lado", {-14, 30, 75}, {10, 38, 98}, fist, aim, true, 1, 0.25f, 0, 1, 308},
                              {"agachado", {-14, 30, 75}, {10, 38, 98}, fist, aim, true, 0, 0, crouch},
                              {"agachado_andar", {-14, 30, 75}, {10, 38, 98}, fist, aim, true, 44, 0.25f, crouch},
                              {"agachado_correr", {-14, 30, 75}, {10, 38, 98}, fist, aim, true, 176, 0.25f, crouch, 1}};
        for (const Pose& ps : poses) {
            in.eye[2] = 120 - ps.drop;
            for (int h = 0; h < 2; ++h) {
                in.hand[h] = true;
                std::memcpy(in.handPos[h], h == 0 ? ps.l : ps.r, sizeof(ps.l));
                in.handPos[h][2] -= ps.drop;
                std::memcpy(in.handRot[h], h == 0 ? ps.lr : ps.rr, sizeof(fist));
            }
            in.weaponDrawn = ps.armed && body.hasWeapon();
            in.vel[0] = ps.vx;
            in.vel[1] = ps.vy;
            in.run = ps.run;
            in.dt = 0;
            BodyPoseState st;
            st.phase = ps.phase;
            std::vector<NifXform> world;
            posePlayerBody(body, st, in, 0, world);
            std::printf("%s: agachado %.2f, andando %.2f, fase %.2f\n", ps.name, st.crouch, st.move, st.phase);
            for (int h = 0; h < 2; ++h) {
                const float* hp = world[size_t(body.hand[h])].t;
                const float* up = world[size_t(body.upper[h])].t;
                const float* fp = world[size_t(body.fore[h])].t;
                auto dist = [](const float* a, const float* b) {
                    return std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
                };
                std::printf("%s, mano %s: hombro (%.0f %.0f %.0f) codo (%.0f %.0f %.0f) muñeca (%.0f %.0f %.0f), "
                            "muñeca-agarre %.1f\n", ps.name, h == 0 ? "izq" : "der", up[0], up[1], up[2], fp[0], fp[1],
                            fp[2], hp[0], hp[1], hp[2], dist(hp, in.handPos[h]));
                // Hacia dónde quedan los dedos y el lado del índice (con los puños: adelante +Y y arriba +Z)
                const char* sn = h == 0 ? "L" : "R";
                int mid = body.rig.skeleton->findNode(std::string("Bip01 ") + sn + " Finger2");
                int i1 = body.rig.skeleton->findNode(std::string("Bip01 ") + sn + " Finger1");
                int i4 = body.rig.skeleton->findNode(std::string("Bip01 ") + sn + " Finger4");
                auto nd = [](const float* a, const float* b, float* o) {
                    float l = 0;
                    for (int k = 0; k < 3; ++k) { o[k] = a[k] - b[k]; l += o[k] * o[k]; }
                    l = std::sqrt(l);
                    for (int k = 0; k < 3; ++k) o[k] /= l > 0 ? l : 1;
                };
                float fw[3], sd[3];
                nd(world[size_t(mid)].t, hp, fw);
                nd(world[size_t(i1)].t, world[size_t(i4)].t, sd);
                std::printf("      dedos (%.2f %.2f %.2f), meñique->índice (%.2f %.2f %.2f)\n", fw[0], fw[1], fw[2], sd[0],
                            sd[1], sd[2]);
            }
            // Piel en la CPU (como el shader) y vista previa
            CellScene sc;
            NifModel posed;
            std::vector<NifXform> pal;
            std::vector<int> st2;
            for (size_t i = 0; i < body.model.shapes.size(); ++i) {
                if (!body.visible[i]) continue;
                NifShape sh = body.model.shapes[i];
                skinPalette(sh.skin, world, pal);
                size_t nv = sh.rawPositions.size() / 3;
                sh.positions.assign(nv * 3, 0.0f);
                for (size_t v = 0; v < nv; ++v) {
                    float tw = 0;
                    for (int k = 0; k < 4; ++k) tw += std::max(0.0f, sh.skin.vWeight[v * 4 + k]);
                    for (int k = 0; k < 4; ++k) {
                        float w = std::max(0.0f, sh.skin.vWeight[v * 4 + k]) / (tw > 0 ? tw : 1);
                        if (w <= 0) continue;
                        float o[3];
                        pal[sh.skin.vBone[v * 4 + k]].apply(&sh.rawPositions[v * 3], o);
                        for (int q = 0; q < 3; ++q) sh.positions[v * 3 + q] += w * o[q];
                    }
                }
                posed.shapes.push_back(std::move(sh));
                st2.push_back(body.shapeTexture[i]);
            }
            if (in.weaponDrawn) {
                // Arma: formas rígidas llevadas con el nodo Weapon
                const NifXform& wx = world[size_t(body.weaponBone)];
                for (size_t i = 0; i < body.weapon.shapes.size(); ++i) {
                    NifShape sh = body.weapon.shapes[i];
                    for (size_t v = 0; v * 3 < sh.positions.size(); ++v) {
                        float o[3];
                        wx.apply(&sh.positions[v * 3], o);
                        std::memcpy(&sh.positions[v * 3], o, sizeof(o));
                    }
                    for (size_t v = 0; v * 3 < sh.normals.size(); ++v) {
                        float o[3];
                        wx.applyDir(&sh.normals[v * 3], o);
                        std::memcpy(&sh.normals[v * 3], o, sizeof(o));
                    }
                    sh.skinned = false;
                    posed.shapes.push_back(std::move(sh));
                    st2.push_back(body.weaponTexture[i]);
                }
                float mz[3], b0[3] = {0, 0, 0}, o0[3];
                wx.apply(body.muzzle, mz);
                wx.apply(b0, o0);
                float d[3] = {mz[0] - o0[0], mz[1] - o0[1], mz[2] - o0[2]};
                float dl = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
                float bw[3];
                wx.applyDir(body.barrel, bw);
                float bl = std::sqrt(bw[0] * bw[0] + bw[1] * bw[1] + bw[2] * bw[2]);
                std::printf("      arma: boca (%.0f %.0f %.0f), cañón hacia (%.2f %.2f %.2f) (adelante = 0 1 0)\n", mz[0],
                            mz[1], mz[2], bw[0] / bl, bw[1] / bl, bw[2] / bl);
                (void)dl;
            }
            sc.models.push_back(std::move(posed));
            sc.shapeTexture.push_back(st2);
            sc.modelRig.push_back(-1);
            sc.textures = body.textures;
            Placement p;
            p.model = 0;
            std::memset(p.m, 0, sizeof(p.m));
            p.m[0] = p.m[5] = p.m[10] = p.m[15] = 1;
            p.center[2] = 80;
            p.radius = 150;
            sc.placements.push_back(p);
            for (float& a : sc.ambient) a = 0.6f;
            sc.directional[0] = sc.directional[1] = sc.directional[2] = 0.5f;
            sc.directionalDir[0] = 0.3f; sc.directionalDir[1] = 0.5f; sc.directionalDir[2] = 0.8f;
            std::vector<Image> imgs(sc.textures.size());
            std::vector<uint8_t> buf;
            for (size_t i = 0; i < sc.textures.size(); ++i)
                if (gd.read(sc.textures[i], buf)) decodeDds(buf.data(), buf.size(), imgs[i], 512);
            PreviewCamera front;
            front.pos[0] = 40; front.pos[1] = 170; front.pos[2] = 100;
            front.heading = 3.14159265f + 0.23f;
            front.pitch = -0.1f;
            front.fovDeg = 60;
            renderPreview(sc, imgs, front, 800, 800, outBase + "_" + ps.name + "_frente.png");
            PreviewCamera eye;
            std::memcpy(eye.pos, in.eye, sizeof(eye.pos));
            eye.heading = 0;
            eye.pitch = -0.75f;
            eye.fovDeg = 100;
            renderPreview(sc, imgs, eye, 800, 800, outBase + "_" + ps.name + "_ojos.png");
            if (ps.vy > 0 || ps.drop > 0) {  // de lado, el cuerpo entero: las piernas
                PreviewCamera side;
                side.pos[0] = 190; side.pos[1] = 10; side.pos[2] = 70;
                side.heading = -1.5707963f;
                side.pitch = -0.05f;
                side.fovDeg = 55;
                renderPreview(sc, imgs, side, 800, 800, outBase + "_" + ps.name + "_cuerpo_lado.png");
            } else if (in.weaponDrawn) {  // de lado y de cerca: cómo empuña la mano
                PreviewCamera side;
                side.pos[0] = in.handPos[1][0] + 45; side.pos[1] = in.handPos[1][1] + 5; side.pos[2] = in.handPos[1][2] + 5;
                side.heading = -1.5707963f;
                side.pitch = -0.1f;
                side.fovDeg = 50;
                renderPreview(sc, imgs, side, 800, 800, outBase + "_" + ps.name + "_lado.png");
            }
        }
        std::printf("PNG: %s_*.png (%.1f s)\n", outBase.c_str(), secs());
        return 0;
    }

    if (cmd == "weaps") {
        // f3info weaps <carpeta Data> [filtro]: armas (WEAP) con su editor ID y su modelo
        if (argc < 3) return usage();
        std::string dir = argv[2];
        std::string filter = argc > 3 ? argv[3] : "";
        for (char& ch : filter) ch = char(std::tolower(uint8_t(ch)));
        EsmFile esm;
        if (!loadGame(esm, dir, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
        std::vector<SubRecord> subs;
        std::vector<uint8_t> scratch;
        for (const Record& r : esm.records()) {
            if (r.type != fourcc("WEAP")) continue;
            std::string ed = esm.editorId(r), low = ed;
            for (char& ch : low) ch = char(std::tolower(uint8_t(ch)));
            if (!filter.empty() && low.find(filter) == std::string::npos) continue;
            std::string model;
            if (esm.subRecords(r, subs, scratch))
                for (const SubRecord& s : subs)
                    if (s.type == fourcc("MODL")) { model.assign(reinterpret_cast<const char*>(s.data), strnlen(reinterpret_cast<const char*>(s.data), s.size)); break; }
            std::printf("%08X %-32s %s\n", r.formId, ed.c_str(), model.c_str());
        }
        return 0;
    }

    if (cmd == "doors") {
        // f3info doors <carpeta Data> <celda>: puertas con destino y comprobación del suelo al otro lado
        if (argc < 4) return usage();
        std::string dir = argv[2];
        EsmFile esm;
        if (!loadGame(esm, dir, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
        GameData gd;
        if (!openGameArchives(esm, dir, gd, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
        CellScene sc;
        if (!buildCell(esm, gd, argv[3], sc, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
        size_t tp = 0;
        for (const Door& d : sc.doors) tp += d.teleport;
        std::printf("%zu puertas: %zu con destino, %zu que se abren en el sitio\n", sc.doors.size(), tp, sc.doors.size() - tp);
        std::map<std::string, std::unique_ptr<CollisionWorld>> cache;
        for (const Door& d : sc.doors) {
            if (!d.teleport) continue;
            std::printf("  %08X '%s' en (%.0f, %.0f, %.0f)%s -> %s %s (%.0f, %.0f, %.0f) giro %.0f°", d.refId, d.name.c_str(),
                        d.pos[0], d.pos[1], d.pos[2], d.placement < 0 ? " [sin modelo]" : "",
                        d.destCell.empty() ? "?" : d.destCell.c_str(), d.destInterior ? "(interior)" : "(exterior)",
                        d.destPos[0], d.destPos[1], d.destPos[2], d.destRot[2] * 180 / 3.14159265f);
            if (d.destInterior && !d.destCell.empty()) {
                auto& cw = cache[d.destCell];
                if (!cw) {
                    CellScene dsc;
                    cw = std::make_unique<CollisionWorld>();
                    if (buildCell(esm, gd, d.destCell, dsc, &err)) cw->build(dsc);
                }
                float g;
                if (cw->groundHeight(d.destPos[0], d.destPos[1], d.destPos[2] + 64, d.destPos[2] - 512, g))
                    std::printf(", suelo a %+.1f", g - d.destPos[2]);
                else
                    std::printf(", SIN SUELO");
            }
            std::printf("\n");
        }
        // Las que se abren en el sitio: si hay suelo a cada lado (a 60, 120 y 200 unidades). Sin suelo, dan al vacío
        CollisionWorld here;
        here.build(sc);
        for (const Door& d : sc.doors) {
            if (d.teleport || d.placement < 0) continue;
            const Placement& p = sc.placements[size_t(d.placement)];
            // La puerta mira por su eje Y
            float n[2] = {p.m[1], p.m[5]};
            const float len = std::hypot(n[0], n[1]);
            if (len < 1e-3f) continue;
            std::string sides[2];
            bool empty = false;
            for (int k = 0; k < 2; ++k) {
                int floors = 0;
                for (float far : {60.0f, 120.0f, 200.0f}) {
                    const float q = (k ? -far : far) / len;
                    float g;
                    const bool ok = here.groundHeight(p.center[0] + n[0] * q, p.center[1] + n[1] * q, d.pos[2] + 64, d.pos[2] - 300, g);
                    floors += ok;
                    sides[k] += ok ? "s" : "-";
                }
                empty = empty || floors < 2;
            }
            std::printf("  %08X '%s' en (%.0f, %.0f, %.0f) suelo %s / %s%s\n", d.refId, d.name.c_str(), d.pos[0], d.pos[1], d.pos[2],
                        sides[0].c_str(), sides[1].c_str(), d.inaccessible ? "  (inaccesible: no se abre)" : empty ? "  <- DA AL VACÍO" : "");
        }
        std::printf("(%.1f s)\n", secs());
        return 0;
    }

    if (cmd == "skincheck") {
        // f3info skincheck <archivo.bsa> <ruta.nif>...: deforma con los huesos del propio fichero y compara
        if (argc < 4) return usage();
        BsaArchive bsa;
        if (!bsa.open(argv[2], &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
        for (int a = 3; a < argc; ++a) {
            const BsaArchive::Entry* e = bsa.find(argv[a]);
            std::vector<uint8_t> bytes;
            NifModel m;
            if (!e || !bsa.read(*e, bytes) || !loadNif(bytes.data(), bytes.size(), m, &err)) {
                std::printf("%s: no se pudo leer (%s)\n", argv[a], err.c_str());
                continue;
            }
            std::vector<std::vector<float>> before;
            for (const auto& sh : m.shapes) before.push_back(sh.positions);
            static NifModel skel;
            if (skel.nodes.empty()) {
                std::vector<uint8_t> sb;
                if (const auto* se = bsa.find("meshes/characters/_male/skeleton.nif"))
                    if (bsa.read(*se, sb)) loadNif(sb.data(), sb.size(), skel, &err);
                std::printf("esqueleto: %zu nodos\n", skel.nodes.size());
            }
            poseSkinnedShapes(m, [](const void* ctx, const std::string& bone, NifXform& w) {
                const NifModel& sk = *static_cast<const NifModel*>(ctx);
                int n = sk.findNode(bone);
                if (n < 0) return false;
                w = sk.nodes[size_t(n)].world;
                return true;
            }, &skel);
            for (const auto& nd : m.nodes)
                std::printf("    nodo '%s' padre %d t (%.1f %.1f %.1f)\n", nd.name.c_str(), nd.parent, nd.world.t[0], nd.world.t[1], nd.world.t[2]);
            std::printf("%s: %zu nodos, %zu formas\n", argv[a], m.nodes.size(), m.shapes.size());
            for (size_t i = 0; i < m.shapes.size(); ++i) {
                const auto& sh = m.shapes[i];
                float maxErr = 0;
                for (size_t k = 0; k < sh.positions.size(); ++k) maxErr = std::max(maxErr, std::fabs(sh.positions[k] - before[i][k]));
                if (sh.skinned) {
                    float rz0 = 1e9f, rz1 = -1e9f;
                    for (size_t k = 2; k < sh.rawPositions.size(); k += 3) { rz0 = std::min(rz0, sh.rawPositions[k]); rz1 = std::max(rz1, sh.rawPositions[k]); }
                    const auto& o = sh.skin.overall;
                    std::printf("    crudo z %.1f..%.1f; global t (%.1f %.1f %.1f) s %.2f r0 (%.2f %.2f %.2f)\n", rz0, rz1, o.t[0], o.t[1], o.t[2], o.s, o.r[0], o.r[1], o.r[2]);
                    for (size_t b = 0; b < sh.skin.bones.size() && b < 3; ++b) {
                        const auto& bs = sh.skin.boneSkin[b];
                        int n = skel.findNode(sh.skin.bones[b]);
                        int own = m.findNode(sh.skin.bones[b]);
                        std::printf("    hueso %s: piel t (%.1f %.1f %.1f); esqueleto t (%.1f %.1f %.1f); propio t (%.1f %.1f %.1f)\n", sh.skin.bones[b].c_str(),
                                    bs.t[0], bs.t[1], bs.t[2], n >= 0 ? skel.nodes[size_t(n)].world.t[0] : 0.f, n >= 0 ? skel.nodes[size_t(n)].world.t[1] : 0.f,
                                    n >= 0 ? skel.nodes[size_t(n)].world.t[2] : 0.f, own >= 0 ? m.nodes[size_t(own)].world.t[0] : 0.f,
                                    own >= 0 ? m.nodes[size_t(own)].world.t[1] : 0.f, own >= 0 ? m.nodes[size_t(own)].world.t[2] : 0.f);
                    }
                }
                float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f};
                for (size_t k = 0; k < sh.positions.size(); ++k) {
                    lo[k % 3] = std::min(lo[k % 3], sh.positions[k]);
                    hi[k % 3] = std::max(hi[k % 3], sh.positions[k]);
                }
                std::printf("  forma %zu: %s, %zu vértices, %zu huesos, error máx %.3f, x %.0f..%.0f y %.0f..%.0f z %.0f..%.0f [%s]\n", i, sh.skinned ? "con piel" : "rígida",
                            sh.positions.size() / 3, sh.skin.bones.size(), maxErr, lo[0], hi[0], lo[1], hi[1], lo[2], hi[2], sh.diffuse.c_str());
            }
        }
        return 0;
    }

    if (cmd == "posecheck") {
        // f3info posecheck <Meshes.bsa> <esqueleto.nif> <animación.kf>: huesos clave en reposo y con el primer fotograma
        if (argc < 5) return usage();
        BsaArchive bsa;
        if (!bsa.open(argv[2], &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
        std::vector<uint8_t> sb, kb;
        NifModel skel;
        std::map<std::string, KfKey> kf;
        const auto* se = bsa.find(argv[3]);
        const auto* ke = bsa.find(argv[4]);
        if (!se || !ke || !bsa.read(*se, sb) || !bsa.read(*ke, kb) || !loadNif(sb.data(), sb.size(), skel, &err) ||
            !loadKfFirstFrame(kb.data(), kb.size(), kf, &err)) {
            std::fprintf(stderr, "error: %s\n", err.c_str());
            return 1;
        }
        std::printf("%zu nodos, %zu pistas\n", skel.nodes.size(), kf.size());
        {
            KfAnim anim;
            if (loadKf(kb.data(), kb.size(), anim, &err)) {
                std::printf("duración %.2f s, %zu pistas\n", anim.duration, anim.tracks.size());
                PoseFix fix;
                for (int i = 0; i <= 8; ++i) {
                    float t = anim.duration * float(i) / 8.0f;
                    std::map<std::string, KfKey> k;
                    anim.sample(t, k);
                    std::vector<NifXform> w;
                    poseSkeleton(skel, k, w, &fix);
                    int h = skel.findNode("Bip01 Head"), lh = skel.findNode("Bip01 L Hand"), sp = skel.findNode("Bip01 Spine2");
                    std::printf("  t %.2f: cabeza (%5.1f %5.1f %5.1f) mano izq (%5.1f %5.1f %5.1f) pecho (%5.1f %5.1f %5.1f)\n", t,
                                w[size_t(h)].t[0], w[size_t(h)].t[1], w[size_t(h)].t[2], w[size_t(lh)].t[0], w[size_t(lh)].t[1], w[size_t(lh)].t[2],
                                w[size_t(sp)].t[0], w[size_t(sp)].t[1], w[size_t(sp)].t[2]);
                }
            }
        }
        for (int variant = 0; variant < 2; ++variant) {
            auto k2 = kf;
            if (variant == 1)
                for (auto& [n, k] : k2) { k.q[1] = -k.q[1]; k.q[2] = -k.q[2]; k.q[3] = -k.q[3]; }
            std::vector<NifXform> w;
            poseSkeleton(skel, k2, w);
            std::printf("%s\n", variant == 0 ? "cuaternión tal cual:" : "cuaternión conjugado:");
            for (const char* b : {"Bip01 Pelvis", "Bip01 Head", "Bip01 L Hand", "Bip01 R Hand", "Bip01 L Foot", "Bip01 R Foot"}) {
                int i = skel.findNode(b);
                if (i < 0) continue;
                const auto& r = skel.nodes[size_t(i)].world.t;
                const auto& p = w[size_t(i)].t;
                std::printf("  %-14s reposo (%6.1f %6.1f %6.1f)  pose (%6.1f %6.1f %6.1f)\n", b, r[0], r[1], r[2], p[0], p[1], p[2]);
            }
        }
        return 0;
    }

    if (cmd == "actors") {
        // f3info actors <archivo.esm> <celda>: ACHR/ACRE de la celda con su base
        if (argc < 4) return usage();
        EsmFile esm;
        if (!loadGame(esm, argv[2], &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
        const Record* cell = esm.byEditorId(argv[3]);
        if (!cell) { std::fprintf(stderr, "no está la celda\n"); return 1; }
        std::vector<SubRecord> subs;
        std::vector<uint8_t> scratch;
        for (const Record* r : esm.cellChildren(*cell)) {
            if (r->type != fourcc("ACHR") && r->type != fourcc("ACRE")) continue;
            esm.subRecords(*r, subs, scratch);
            uint32_t base = 0;
            for (const auto& sr : subs)
                if (sr.type == fourcc("NAME") && sr.size >= 4) std::memcpy(&base, sr.data, 4);
            const Record* b = esm.byFormId(base);
            std::printf("  %s %08X flags %08X -> %s %08X %s\n", fourccStr(r->type).c_str(), r->formId, r->flags,
                        b ? fourccStr(b->type).c_str() : "?", base, b ? esm.editorId(*b).c_str() : "");
        }
        return 0;
    }

    if (cmd == "kfcheck") {
        // f3info kfcheck <Meshes.bsa> <animación.kf>...: versión del fichero y si el lector de .kf lo entiende
        if (argc < 4) return usage();
        BsaArchive bsa;
        if (!bsa.open(argv[2], &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
        for (int i = 3; i < argc; ++i) {
            std::vector<uint8_t> buf;
            const auto* e = bsa.find(argv[i]);
            if (!e || !bsa.read(*e, buf, &err)) { std::printf("%s: no se pudo leer\n", argv[i]); continue; }
            const uint8_t* nl = static_cast<const uint8_t*>(std::memchr(buf.data(), '\n', std::min<size_t>(buf.size(), 128)));
            std::string line = nl ? std::string(reinterpret_cast<const char*>(buf.data()), size_t(nl - buf.data())) : "?";
            uint32_t ver = 0, user = 0, bs = 0;
            if (nl && size_t(nl - buf.data()) + 18 <= buf.size()) {
                const uint8_t* p = nl + 1;
                std::memcpy(&ver, p, 4);
                std::memcpy(&user, p + 5, 4);
                if (user >= 10) std::memcpy(&bs, p + 13, 4);
            }
            KfAnim anim;
            std::string why;
            bool ok = loadKf(buf.data(), buf.size(), anim, &why);
            std::printf("%s: \"%s\" versión %08X user %u bs %u -> %s", argv[i], line.c_str(), ver, user, bs,
                        ok ? "se lee" : ("falla: " + why).c_str());
            if (ok) std::printf(", %.2f s, %zu pistas", anim.duration, anim.tracks.size());
            std::printf("\n");
            if (ok && std::getenv("F3_AVANCE")) {
                std::printf("  bucle de %.2f a %.2f s\n", anim.loopStart, anim.loopStop);
                for (float t = 0; t <= anim.duration; t += anim.duration / 8) {
                    std::map<std::string, KfKey> at;
                    anim.sample(t, at);
                    if (const auto b = at.find("bip01"); b != at.end() && b->second.hasT)
                        std::printf("  %.2f s: raíz en (%.0f, %.0f)\n", t, b->second.t[0], b->second.t[1]);
                }
                // Cuánto se desplaza en planta cada hueso de principio a fin (el que lleva el avance al andar)
                std::map<std::string, KfKey> p0, p1;
                anim.sample(0, p0);
                anim.sample(anim.duration * 0.999f, p1);
                for (const auto& [n, k] : p0) {
                    const auto o = p1.find(n);
                    if (o == p1.end() || !k.hasT || !o->second.hasT) continue;
                    const float d = std::hypot(o->second.t[0] - k.t[0], o->second.t[1] - k.t[1]);
                    if (d > 5) std::printf("  avanza %s: %.0f unidades, %.0f u/s\n", n.c_str(), d, d / anim.duration);
                }
            }
            if (ok && std::getenv("F3_PRIO")) {
                // Prioridad de cada hueso (animación por capas)
                std::map<int, std::vector<std::string>> byPrio;
                for (const KfTrack& t : anim.tracks) byPrio[t.priority].push_back(t.node);
                for (const auto& [p, v] : byPrio) {
                    std::printf("  prioridad %3d (%zu):", p, v.size());
                    for (const std::string& n : v) std::printf(" %s,", n.c_str());
                    std::printf("\n");
                }
            }
        }
        return 0;
    }

    if (cmd == "creatures") {
        // f3info creatures <carpeta Data> [filtro] [--formas]: intenta montar cada criatura (CREA) y resume los fallos.
        // --formas: cada pieza que se pinta, con su textura (y si existe), sombreador y alfa
        std::string dir = argv[2];
        bool listShapes = false;
        std::string filt;
        for (int i = 3; i < argc; ++i)
            if (std::string(argv[i]) == "--formas") listShapes = true;
            else filt = argv[i];
        for (char& c : filt) c = char(std::tolower(uint8_t(c)));
        EsmFile esm;
        if (!loadGame(esm, dir, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
        GameData gd;
        if (!openGameArchives(esm, dir, gd, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
        ActorBuilder ab(esm, gd);
        size_t ok = 0, animated = 0, total = 0;
        std::map<std::string, size_t> fails;
        for (const Record& r : esm.records()) {
            if (r.type != fourcc("CREA")) continue;
            std::string id = esm.editorId(r), low = id;
            for (char& c : low) c = char(std::tolower(uint8_t(c)));
            if (!filt.empty() && low.find(filt) == std::string::npos) continue;
            ++total;
            NifModel m;
            std::string key, why;
            float scale = 1;
            ActorRig rig;
            if (!ab.buildCreature(r, m, key, scale, rig, &why)) { fails[why]++; if (!filt.empty()) std::printf("  falla %s: %s\n", id.c_str(), why.c_str()); continue; }
            ++ok;
            if (rig.anim) ++animated;
            if (listShapes)
                for (const NifShape& sh : m.shapes) {
                    std::string tex = sh.diffuse;
                    if (!tex.empty() && BsaArchive::normalize(tex).rfind("textures\\", 0) != 0) tex = "textures\\" + tex;
                    std::vector<uint8_t> dds;
                    const char* state = tex.empty() ? "SIN TEXTURA" : gd.read(tex, dds) ? "ok" : "NO EXISTE";
                    std::string parts;
                    for (uint16_t p : sh.skin.parts) parts += (parts.empty() ? "" : ",") + std::to_string(p);
                    std::printf("%s | %s | %s | %s | sombreador %d %08llx%s | mezcla %d (%d,%d) recorte %d (%d) alfa %.2f | "
                                "emite %.1f,%.1f,%.1f | huesos %zu (%s) | tri %zu%s | %s | miembros %s\n",
                                id.c_str(), sh.name.c_str(), tex.c_str(), state, sh.shaderType,
                                static_cast<unsigned long long>(sh.shaderFlags & 0xffffffff), sh.unlit ? " sin luz" : "",
                                sh.alphaBlend, sh.blendSrc, sh.blendDst, sh.alphaTest, sh.alphaRef, sh.materialAlpha,
                                sh.emissive[0], sh.emissive[1], sh.emissive[2], sh.skin.bones.size(),
                                sh.skin.bones.empty() ? "" : sh.skin.bones[0].c_str(), sh.indices.size() / 3,
                                sh.startsHidden ? " ESCONDIDA AL EMPEZAR" : "", sh.propertyTypes.c_str(), parts.c_str());
                }
            if (!filt.empty()) {
                size_t nt = 0, maxBones = 0;
                float lo = 1e9f, hi = -1e9f;
                for (const auto& sh : m.shapes) {
                    nt += sh.indices.size() / 3;
                    maxBones = std::max(maxBones, sh.skin.bones.size());
                    for (size_t k = 2; k < sh.positions.size(); k += 3) { lo = std::min(lo, sh.positions[k]); hi = std::max(hi, sh.positions[k]); }
                }
                std::printf("  %s: %zu formas, %zu triángulos, alto %.0f (escala %.2f), máx huesos %zu, %s\n", id.c_str(),
                            m.shapes.size(), nt, (hi - lo) * scale, scale, maxBones,
                            rig.anim ? "con animación de reposo" : "SIN animación");
            }
        }
        std::printf("criaturas: %zu de %zu montadas, %zu con animación de reposo, %.1f s\n", ok, total, animated, secs());
        for (auto& [k, n] : fails) std::printf("  %5zu  %s\n", n, k.c_str());
        return 0;
    }

    if (cmd == "luces") {
        // f3info luces <archivo.esm> <celda>: cada luz (LIGH) de la celda, si empieza encendida y quién la enciende
        if (argc < 4) return usage();
        EsmFile esm;
        if (!loadGame(esm, argv[2], &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
        const Record* cell = esm.byEditorId(argv[3]);
        if (!cell) { std::fprintf(stderr, "no está la celda\n"); return 1; }
        std::vector<SubRecord> subs, bs;
        std::vector<uint8_t> scratch, bscratch;
        size_t on = 0, off = 0;
        std::map<std::string, std::pair<int, int>> byParent;
        for (const Record* r : esm.cellChildren(*cell)) {
            if (r->type != fourcc("REFR")) continue;
            esm.subRecords(*r, subs, scratch);
            uint32_t base = 0, parent = 0;
            float pos[3] = {0, 0, 0}, xrds = 0;
            bool opp = false;
            for (const auto& sr : subs) {
                if (sr.type == fourcc("NAME") && sr.size >= 4) std::memcpy(&base, sr.data, 4);
                else if (sr.type == fourcc("DATA") && sr.size >= 12) std::memcpy(pos, sr.data, 12);
                else if (sr.type == fourcc("XESP") && sr.size >= 5) { std::memcpy(&parent, sr.data, 4); opp = sr.data[4] & 1; }
                else if (sr.type == fourcc("XRDS") && sr.size >= 4) std::memcpy(&xrds, sr.data, 4);
            }
            const Record* b = esm.byFormId(base);
            if (!b || b->type != fourcc("LIGH")) continue;
            uint32_t radius = 0, flags = 0;
            uint8_t col[3] = {0, 0, 0};
            float fade = 1;
            esm.subRecords(*b, bs, bscratch);
            for (const auto& sr : bs) {
                if (sr.type == fourcc("DATA") && sr.size >= 16) { std::memcpy(&radius, sr.data + 4, 4); std::memcpy(col, sr.data + 8, 3); std::memcpy(&flags, sr.data + 12, 4); }
                else if (sr.type == fourcc("FNAM") && sr.size >= 4) std::memcpy(&fade, sr.data, 4);
            }
            bool en = initiallyEnabled(esm, *r);
            (en ? on : off)++;
            const Record* pr = parent ? esm.byFormId(parent) : nullptr;
            std::string pn = pr ? esm.editorId(*pr) + (pr->flags & 0x800 ? "(apagado)" : "") : parent ? "?" : "-";
            if (opp) pn = "!" + pn;
            auto& c = byParent[pn];
            (en ? c.first : c.second)++;
            if (argc > 4)
                std::printf("  %08X %-24s %s r=%4u%s col=%02x%02x%02x x%.2f flags=%04x (%.0f,%.0f,%.0f) padre %s\n", r->formId,
                            esm.editorId(*b).c_str(), en ? "ON " : "off", radius, xrds > 0 ? ("->" + std::to_string(int(xrds))).c_str() : "",
                            col[0], col[1], col[2], fade, flags, pos[0], pos[1], pos[2], pn.c_str());
        }
        std::printf("luces: %zu encendidas al cargar, %zu apagadas\n", on, off);
        for (auto& [p, c] : byParent) std::printf("  padre %-40s %3d encendidas %3d apagadas\n", p.c_str(), c.first, c.second);
        return 0;
    }

    if (cmd == "cell") {
        // f3info cell <carpeta Data> <EditorID de la celda>
        if (argc < 4) return usage();
        std::string dir = argv[2];
        EsmFile esm;
        if (!loadGame(esm, dir, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
        GameData gd;
        if (!openGameArchives(esm, dir, gd, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
        CellScene sc;
        if (!buildCell(esm, gd, argv[3], sc, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
        size_t tris = 0, texOk = 0;
        for (const auto& m : sc.models)
            for (const auto& s : m.shapes) tris += s.indices.size() / 3;
        std::vector<uint8_t> buf;
        if (const char* what = std::getenv("F3_LISTA"))  // dónde está lo que lleva eso en su ruta
            for (const Placement& p : sc.placements)
                if (sc.modelKeys[size_t(p.model)].find(what) != std::string::npos) std::printf("  %08X %s en (%.0f, %.0f, %.0f)\n", p.refId, sc.modelKeys[size_t(p.model)].c_str(), p.center[0], p.center[1], p.center[2]);
        for (const auto& t : sc.textures) {
            Image img;
            if (gd.read(t, buf) && decodeDds(buf.data(), buf.size(), img, 512)) ++texOk;
            else std::printf("  textura que falta: %s\n", t.c_str());
        }
        std::printf("celda %s: %zu referencias, %zu colocadas, %zu modelos distintos (%zu triÃ¡ngulos), %zu sin modelo, %zu modelos fallidos\n",
                    argv[3], sc.refsTotal, sc.placements.size(), sc.models.size(), tris, sc.refsWithoutModel, sc.modelsFailed);
        std::printf("texturas: %zu de %zu\n", texOk, sc.textures.size());
        for (const auto& pl : sc.placements) {
            if (!pl.actor) continue;
            float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f};
            size_t nt = 0;
            for (const auto& sh : sc.models[size_t(pl.model)].shapes) {
                nt += sh.indices.size() / 3;
                for (size_t k = 0; k + 2 < sh.positions.size(); k += 3)
                    for (int c = 0; c < 3; ++c) {
                        float w = pl.m[c] * sh.positions[k] + pl.m[4 + c] * sh.positions[k + 1] + pl.m[8 + c] * sh.positions[k + 2] + pl.m[12 + c];
                        lo[c] = std::min(lo[c], w);
                        hi[c] = std::max(hi[c], w);
                    }
            }
            if (argc > 4)
                for (const auto& sh : sc.models[size_t(pl.model)].shapes) {
                    float z0 = 1e9f, z1 = -1e9f, y0 = 1e9f, y1 = -1e9f;
                    for (size_t k = 0; k + 2 < sh.positions.size(); k += 3) {
                        z0 = std::min(z0, sh.positions[k + 2]); z1 = std::max(z1, sh.positions[k + 2]);
                        y0 = std::min(y0, sh.positions[k + 1]); y1 = std::max(y1, sh.positions[k + 1]);
                    }
                    std::printf("    z %6.1f..%6.1f  y %6.1f..%6.1f  %s\n", z0, z1, y0, y1, sh.diffuse.c_str());
                }
            if (int ri = sc.modelRig[size_t(pl.model)]; ri >= 0) {
                std::vector<NifXform> w, pal;
                float maxErr = 0, maxMove = 0;
                size_t maxBones = 0;
                for (float t : {0.0f, 1.0f, 2.0f}) {
                    rigWorld(sc.rigs[size_t(ri)], t, w);
                    for (const auto& sh : sc.models[size_t(pl.model)].shapes) {
                        if (!sh.skinned) continue;
                        maxBones = std::max(maxBones, sh.skin.bones.size());
                        skinPalette(sh.skin, w, pal);
                        for (size_t v = 0; v * 3 < sh.rawPositions.size(); ++v) {
                            float acc[3] = {0, 0, 0};
                            for (int q = 0; q < 4; ++q) {
                                float wt = sh.skin.vWeight[v * 4 + q];
                                if (wt <= 0) continue;
                                float o[3];
                                pal[sh.skin.vBone[v * 4 + q]].apply(&sh.rawPositions[v * 3], o);
                                for (int c = 0; c < 3; ++c) acc[c] += o[c] * wt;
                            }
                            float tw = 0;
                            for (int q = 0; q < 4; ++q) tw += std::max(0.0f, sh.skin.vWeight[v * 4 + q]);
                            if (tw > 0) for (float& c : acc) c /= tw;
                            for (int c = 0; c < 3; ++c) {
                                float d = std::fabs(acc[c] - sh.positions[v * 3 + c]);
                                if (t == 0.0f) maxErr = std::max(maxErr, d); else maxMove = std::max(maxMove, d);
                            }
                        }
                    }
                }
                std::printf("    piel en GPU: error en t=0 %.3f, movimiento máx en 1-2 s %.1f, máx huesos por forma %zu\n", maxErr, maxMove, maxBones);
            }
            float g = 0;
            std::printf("actor en (%.0f, %.0f, %.0f): %zu formas, %zu triángulos, alto %.0f, ancho %.0f x %.0f, pies a %+.0f del origen\n",
                        pl.m[12], pl.m[13], pl.m[14], sc.models[size_t(pl.model)].shapes.size(), nt, hi[2] - lo[2], hi[0] - lo[0], hi[1] - lo[1], lo[2] - pl.m[14] + g);
        }
        std::printf("luces: %zu; ambiente %.3f %.3f %.3f; direccional %.3f %.3f %.3f; niebla %.0f-%.0f\n", sc.lights.size(), sc.ambient[0], sc.ambient[1], sc.ambient[2], sc.directional[0], sc.directional[1], sc.directional[2], sc.fogNear, sc.fogFar);
        for (const auto& l : sc.lightDebug) std::printf("  %s\n", l.c_str());
        { size_t tot = 0; for (const auto& p : sc.placements) tot += size_t(p.lightCount); std::printf("luces por objeto (media): %.2f\n", sc.placements.empty() ? 0.0 : double(tot) / sc.placements.size()); }
        std::map<std::string, size_t> byKind;
        for (auto& [k, n] : sc.diagnostics) byKind[k.substr(0, k.find(':'))] += n;
        std::puts("resumen de lo que no se pinta:");
        for (auto& [k, n] : byKind) std::printf("  %5zu  %s\n", n, k.c_str());
        if (argc > 4) {
            std::puts("detalle:");
            for (auto& [k, n] : sc.diagnostics) std::printf("  %5zu  %s\n", n, k.c_str());
        }
        std::printf("inicio: (%.0f, %.0f, %.0f) %s, %.1f s\n", sc.spawn[0], sc.spawn[1], sc.spawn[2],
                    sc.hasSpawn ? "COCMarkerHeading" : "centro de las referencias", secs());
        return 0;
    }
    // Exteriores: worlds, exterior, extrender, lod, extdoors (tools/f3info_exterior.cpp)
    int exteriorCommand(const std::string& cmd, int argc, char** argv);
    if (int r = exteriorCommand(cmd, argc, argv); r >= 0) return r == 2 ? usage() : r;
    // Misiones, diálogos y guiones (tools/f3script.cpp)
    int creatureCommand(const std::string& cmd, int argc, char** argv);  // f3criaturas.cpp
    if (int r = creatureCommand(cmd, argc, argv); r >= 0) return r == 2 ? usage() : r;
    int combatCommand(const std::string& cmd, int argc, char** argv);  // f3combat.cpp
    if (int r = combatCommand(cmd, argc, argv); r >= 0) return r == 2 ? usage() : r;
    int faceCommand(const std::string& cmd, int argc, char** argv);
    if (int r = faceCommand(cmd, argc, argv); r >= 0) return r == 2 ? usage() : r;
    int efectosCommand(int argc, char** argv);  // f3efectos.cpp
    int cristalesCommand(int argc, char** argv);  // f3cristales.cpp
    if (cmd == "cristales") { const int r = cristalesCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "efectos") { const int r = efectosCommand(argc, argv); return r == 2 ? usage() : r; }
    int disparosCommand(int argc, char** argv);  // f3disparos.cpp
    if (cmd == "disparos") { const int r = disparosCommand(argc, argv); return r == 2 ? usage() : r; }
    int idleCommand(int argc, char** argv);  // f3idle.cpp
    if (cmd == "idle") return idleCommand(argc, argv) == 2 ? usage() : 0;
    int navCommand(int argc, char** argv);
    if (cmd == "nav")
        if (int r = navCommand(argc, argv)) return r == 2 ? usage() : r;
        else return 0;
    int scriptCommand(const std::string& cmd, int argc, char** argv);
    if (int r = scriptCommand(cmd, argc, argv); r >= 0) return r == 2 ? usage() : r;
    // Personaje: valores de actor, inventario, menús (tools/f3personaje.cpp)
    int sistemasCommand(int argc, char** argv);  // sistemas <esm> <partida.sav>
    if (cmd == "sistemas") return sistemasCommand(argc, argv);
    int companerosCommand(int argc, char** argv);  // companeros <esm> <partida.f3q> [Nombre] [--forzar]
    if (cmd == "companeros") return companerosCommand(argc, argv);
    int rocasCommand(int argc, char** argv);  // f3rocas.cpp
    if (cmd == "rocas") return rocasCommand(argc, argv);
    int bachesCommand(int argc, char** argv);  // f3baches.cpp
    if (cmd == "baches") return bachesCommand(argc, argv);
    int murosCommand(int argc, char** argv);  // f3muros.cpp
    if (cmd == "muros") return murosCommand(argc, argv);
    int afloteCommand(int argc, char** argv);  // f3aflote.cpp
    if (cmd == "aflote") return afloteCommand(argc, argv);
    int puenteCommand(int argc, char** argv);  // f3puente
    if (cmd == "puente") return puenteCommand(argc, argv);
    int cruzarCommand(int argc, char** argv);  // f3cruzar.cpp
    if (cmd == "cruzar") return cruzarCommand(argc, argv);

    int techosCommand(int argc, char** argv);  // f3techos.cpp
    if (cmd == "techos") return techosCommand(argc, argv);

    int nadanCommand(int argc, char** argv);  // nadan <Data> <x,y> ... (f3nadan.cpp)
    int caidaCommand(int argc, char** argv);  // caida <Data> --esqueletos | <celda> ... (f3caida.cpp)
int correrCommand(int argc, char** argv);  // tools/f3correr.cpp
int pipboyCommand(int argc, char** argv);  // tools/f3pipboy.cpp
int dedosCommand(int argc, char** argv);  // tools/f3dedos.cpp
int libresCommand(int argc, char** argv);  // tools/f3libres.cpp
int nieveCommand(int argc, char** argv);  // tools/f3nieve.cpp
int viajesCommand(int argc, char** argv);  // tools/f3viajes.cpp
int gestosCommand(int argc, char** argv);  // tools/f3gestos.cpp
int punteroCommand(int argc, char** argv);  // tools/f3puntero.cpp
int alturaCommand(int argc, char** argv);  // tools/f3altura.cpp
int peloCommand(int argc, char** argv);  // tools/f3pelo.cpp
int paintedCommand(int argc, char** argv);  // tools/f3pintado.cpp
int paintedOutsideCommand(int argc, char** argv);
int sueloCommand(int argc, char** argv);  // tools/f3suelo.cpp
int papelesCommand(int argc, char** argv);  // tools/f3papeles.cpp
int cajasCommand(int argc, char** argv);  // tools/f3cajas.cpp
int vertibirdCommand(int argc, char** argv);  // tools/f3vertibird.cpp
int aguasCommand(int argc, char** argv);  // tools/f3aguas.cpp
int ropaCommand(int argc, char** argv);  // tools/f3ropa.cpp
int calcasCommand(int argc, char** argv);  // tools/f3calcas.cpp
int parpadeoCommand(int argc, char** argv);  // tools/f3parpadeo.cpp
int casquillosCommand(int argc, char** argv);  // tools/f3casquillos.cpp
int tratoCommand();  // tools/f3trato.cpp
int pantallasCommand(int argc, char** argv);  // tools/f3pantallas.cpp
int guardadoCommand(int argc, char** argv);  // tools/f3guardado.cpp
int letrerosCommand(int argc, char** argv);  // tools/f3letreros.cpp
int rusoCommand(int argc, char** argv);  // tools/f3ruso.cpp
int acentosCommand(int argc, char** argv);
int rejasCommand(int argc, char** argv);  // tools/f3rejas.cpp
int palancasCommand(int argc, char** argv);  // tools/f3palancas.cpp
int cintasCommand(int argc, char** argv);  // tools/f3cintas.cpp
int texturasCommand(int argc, char** argv);  // tools/f3texturas.cpp
int vatsCommand(int argc, char** argv);  // f3vats.cpp
int punteriaCommand(int argc, char** argv);  // tools/f3punteria.cpp
int brujulaCommand(int argc, char** argv);  // tools/f3brujula.cpp
int tiendaCommand(int argc, char** argv);  // tools/f3tienda.cpp
int vagabundoCommand(int argc, char** argv);  // tools/f3vagabundo.cpp
int ballenaCommand(int argc, char** argv);  // tools/f3ballena.cpp
int asientosCommand(int argc, char** argv);  // tools/f3asientos.cpp
int terminalesCommand(int argc, char** argv);  // tools/f3terminales.cpp
int iaCommand(int argc, char** argv);  // tools/f3ia.cpp
int registroCommand(int argc, char** argv);  // tools/f3registro.cpp
int marcasCommand(int argc, char** argv);    // tools/f3marcas.cpp
int juguetesCommand(int argc, char** argv);  // tools/f3juguetes.cpp
int empujarCommand(int argc, char** argv);  // tools/f3empujar.cpp
int manosCommand(int argc, char** argv);  // tools/f3manos.cpp
int radioCommand(int argc, char** argv);  // tools/f3radio.cpp
int minasCommand(int argc, char** argv);  // tools/f3minas.cpp
int importaCommand(int argc, char** argv);  // tools/f3importa.cpp
int exportaCommand(int argc, char** argv);  // tools/f3exporta.cpp
int peleasCommand(int argc, char** argv);  // tools/f3peleas.cpp
int animacionesCommand(int argc, char** argv);  // f3anima.cpp
int sondaCommand(int argc, char** argv);  // tools/f3sonda.cpp
int torretasCommand(int argc, char** argv);  // tools/f3torretas.cpp
int testigosCommand(int argc, char** argv);  // tools/f3testigos.cpp
int billeteCommand(int argc, char** argv);  // tools/f3billete.cpp
int anchorageCommand(int argc, char** argv);  // tools/f3anchorage.cpp
int batallaCommand(int argc, char** argv);  // tools/f3batalla.cpp
int giraCommand(int argc, char** argv);     // tools/f3gira.cpp
int choqueCommand(int argc, char** argv);   // tools/f3choque.cpp
int avisosCommand(int argc, char** argv);  // tools/f3avisos.cpp
int refugioCommand(int argc, char** argv);  // tools/f3refugio.cpp
int ventajasCommand(int argc, char** argv);  // tools/f3ventajas.cpp
int botinCommand(int argc, char** argv);  // tools/f3botin.cpp
int muertosCommand(int argc, char** argv);  // tools/f3muertos.cpp
int alcanceCommand(int argc, char** argv);
int premioCommand(int argc, char** argv);  // tools/f3premio.cpp
int trampasCommand(int argc, char** argv);  // tools/f3alcance.cpp
int objetivosCommand(int argc, char** argv);  // tools/f3objetivos.cpp
int eyesCheck();  // tools/f3ojos.cpp
int esqueletosCommand(int argc, char** argv);  // tools/f3esqueletos.cpp
int redCommand(int argc, char** argv);  // tools/f3red.cpp
int cineCommand(int argc, char** argv);  // tools/f3cine.cpp
int misionesCommand(int argc, char** argv);  // tools/f3misiones.cpp
int recorridosCommand(int argc, char** argv);  // tools/f3recorridos.cpp
int dlcCommand(int argc, char** argv);  // tools/f3dlc.cpp
    if (cmd == "muertos") { const int r = muertosCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "botin") { const int r = botinCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "ventajas") { const int r = ventajasCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "ojos") return eyesCheck();
    if (cmd == "esqueletos") { const int r = esqueletosCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "objetivos") { const int r = objetivosCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "trampas") { const int r = trampasCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "premio") { const int r = premioCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "alcance") { const int r = alcanceCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "cine") { const int r = cineCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "red") { const int r = redCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "misiones") { const int r = misionesCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "dlc") { const int r = dlcCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "recorridos") { const int r = recorridosCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "guardado") { const int r = guardadoCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "terminales") { const int r = terminalesCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "ballena") { const int r = ballenaCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "vagabundo") { const int r = vagabundoCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "asientos") { const int r = asientosCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "trato") return tratoCommand();
    if (cmd == "tienda") { const int r = tiendaCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "registro") { const int r = registroCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "marcas") { const int r = marcasCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "manos") { const int r = manosCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "emisora") { const int r = radioCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "exporta") { const int r = exportaCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "importa") { const int r = importaCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "minas") { const int r = minasCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "animaciones") { const int r = animacionesCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "sonda") { const int r = sondaCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "refugio") { const int r = refugioCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "peleas") { const int r = peleasCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "testigos") { const int r = testigosCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "torretas") { const int r = torretasCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "billete") { const int r = billeteCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "anchorage") { const int r = anchorageCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "batalla") { const int r = batallaCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "gira") { const int r = giraCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "choque") { const int r = choqueCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "avisos") { const int r = avisosCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "empujar") { const int r = empujarCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "juguetes") { const int r = juguetesCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "ia") { const int r = iaCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "correr") { const int r = correrCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "vats") { const int r = vatsCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "punteria") { const int r = punteriaCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "letreros") { const int r = letrerosCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "acentos") { const int r = acentosCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "rejas") { const int r = rejasCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "palancas") { const int r = palancasCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "cintas") { const int r = cintasCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "texturas") { const int r = texturasCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "ruso") { const int r = rusoCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "brujula") { const int r = brujulaCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "pantallas") { const int r = pantallasCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "pipboy") { const int r = pipboyCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "altura") { const int r = alturaCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "pelo") { const int r = peloCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "pintadofuera") { const int r = paintedOutsideCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "pintado") { const int r = paintedCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "suelo") { const int r = sueloCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "papeles") { const int r = papelesCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "vertibird") { const int r = vertibirdCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "cajas") { const int r = cajasCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "aguas") { const int r = aguasCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "ropa") { const int r = ropaCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "parpadeo") { const int r = parpadeoCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "calcas") { const int r = calcasCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "casquillos") { const int r = casquillosCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "gestos") { const int r = gestosCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "viajes") { const int r = viajesCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "nieve") { const int r = nieveCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "libres") { const int r = libresCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "puntero") { const int r = punteroCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "dedos") { const int r = dedosCommand(argc, argv); return r == 2 ? usage() : r; }

    if (cmd == "nadan") { const int r = nadanCommand(argc, argv); return r == 2 ? usage() : r; }
    if (cmd == "caida") return caidaCommand(argc, argv) == 2 ? usage() : 0;
    int personajeCommand(const std::string& cmd, int argc, char** argv);
    if (int r = personajeCommand(cmd, argc, argv); r >= 0) return r == 2 ? usage() : r;
    return usage();
}
