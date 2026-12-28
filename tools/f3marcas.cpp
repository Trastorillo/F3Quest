// f3info marcas <carpeta vacía>
// Prueba las marcas del láser de depuración (world/bug_marks.h): a qué apunta el rayo en una escena hecha a mano (lo de detrás,
// lo escondido, los haces de luz, una puerta abierta y un personaje en su pose), la clave, el fichero, las fotos y borrar.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

#include "world/bug_marks.h"
#include "world/weather.h"

namespace fs = std::filesystem;
using namespace f3;

namespace {

int bad = 0;
void check(const char* what, bool ok, const std::string& more = "") {
    std::printf("%s  %s%s%s\n", ok ? "OK " : "MAL", what, more.empty() ? "" : ": ", more.c_str());
    bad += !ok;
}
std::string slurp(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}

// Un cuadrado de 20 de lado de cara a -Y, a la distancia y
NifShape square(float y = 0) {
    NifShape s;
    s.positions = {-10, y, -10, 10, y, -10, 10, y, 10, -10, y, 10};
    s.indices = {0, 1, 2, 0, 2, 3};
    s.diffuse = "textures\\prueba.dds";
    return s;
}

int put(CellScene& sc, NifShape shape, const char* key, float x, float y, float z, uint32_t ref) {
    NifModel m;
    m.shapes.push_back(std::move(shape));
    sc.models.push_back(std::move(m));
    sc.modelKeys.push_back(key);
    Placement p{};
    p.model = int(sc.models.size()) - 1;
    const float at[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, x, y, z, 1};
    std::memcpy(p.m, at, sizeof at);
    p.center[0] = x, p.center[1] = y, p.center[2] = z;
    p.radius = 15;
    p.refId = ref;
    sc.placements.push_back(p);
    return int(sc.placements.size()) - 1;
}

}  // namespace

int marcasCommand(int argc, char** argv) {
    if (argc < 3) return 2;
    const fs::path dir = argv[2];
    fs::create_directories(dir);
    if (!fs::is_empty(dir)) {
        std::fprintf(stderr, "la carpeta tiene que estar vacía\n");
        return 1;
    }

    // ---- El rayo
    CellScene sc;
    const int wall = put(sc, square(), "muro.nif", 0, 500, 0, 0x100);
    const int box = put(sc, square(), "caja.nif", 0, 200, 0, 0x101);
    NifShape beam = square();
    beam.alphaBlend = beam.unlit = true;
    const int light = put(sc, beam, "haz.nif", 0, 100, 0, 0x102);
    const float from[3] = {0, 0, 0}, ahead[3] = {0, 1, 0}, back[3] = {0, -1, 0};
    const auto aim = [&](const float d[3], RayPick& p, const std::function<PickPose(int)>& pose = nullptr, float range = 6000) {
        p = {};
        p.dist = range;
        return pickScene(sc, from, d, pose, p);
    };
    RayPick p;
    check("lo más cercano que es macizo", aim(ahead, p) && p.placement == box && std::fabs(p.dist - 200) < 0.01f);
    check("el haz que cruza queda apuntado", p.through.size() == 1 && p.through[0].first == light);
    check("hacia atrás no hay nada", !aim(back, p) && p.placement == -1);
    check("fuera del alcance, tampoco", !aim(ahead, p, nullptr, 50));
    sc.placements[size_t(box)].hidden = true;
    check("lo escondido no cuenta", aim(ahead, p) && p.placement == wall);
    sc.placements[size_t(wall)].hidden = true;
    check("si detrás del haz no hay nada, el haz", aim(ahead, p) && p.placement == light && p.through.empty());
    sc.placements[size_t(box)].hidden = sc.placements[size_t(wall)].hidden = false;

    std::vector<NifXform> open(1);
    open[0].t[0] = 100;  // la puerta se ha apartado
    const auto opened = [&](int i) { PickPose q; if (i == box) q.pieces = &open; return q; };
    check("una puerta abierta deja pasar", aim(ahead, p, opened) && p.placement == wall);
    std::vector<FxShapeState> gone(1);
    gone[0].hidden = true;
    check("una pieza que esconde su animación, también", aim(ahead, p, [&](int i) { PickPose q; if (i == box) q.fx = &gone; return q; }) && p.placement == wall);

    // Un personaje: la malla guardada está a un lado y el hueso la lleva delante
    NifShape skin = square();
    skin.rawPositions = skin.positions;
    for (size_t i = 0; i < 4; ++i) skin.positions[i * 3] += 1000;
    skin.skinned = true;
    skin.skin.vBone.assign(16, 0), skin.skin.vWeight.assign(16, 0);
    for (size_t i = 0; i < 4; ++i) skin.skin.vWeight[i * 4] = 0.8f;  // no suman 1: se normaliza
    const int man = put(sc, skin, "npc", 0, 50, 0, 0x103);
    sc.placements[size_t(man)].actor = true;
    std::vector<std::vector<float>> bones = {{1, 0, 0, 0, 0, 1, 0, 5, 0, 0, 1, 0}};
    check("sin pose, el personaje no está ahí", aim(ahead, p) && p.placement == box);
    check("con su pose, sí", aim(ahead, p, [&](int i) { PickPose q; if (i == man) q.bones = &bones; return q; }) && p.placement == man && std::fabs(p.dist - 55) < 0.01f);

    // ---- La clave
    const std::string own = (dir / "privada").u8string(), shared = (dir / "comun").u8string();
    fs::create_directories(own), fs::create_directories(shared);
    BugMark m;
    aim(ahead, p);
    describe(sc, nullptr, p, m);
    m.version = "prueba", m.place = "Vault\"101\\a \xE9";
    m.dist = p.dist;
    {
        BugMarks none;
        check("sin clave no hay Port Dev, ni marca", !none.unlock(own, shared) && none.add(m) == 0 && !fs::exists(shared + "/marks"));
        std::ofstream(shared + "/port_dev.txt") << "una cosa cualquiera";
        check("con un fichero que no es una clave, tampoco", !none.unlock(own, shared) && fs::exists(shared + "/port_dev.txt"));
        std::ofstream(shared + "/port_dev.txt") << std::string(64, 'a') << "\r\n";
        check("con ella, sí, y pasa a la carpeta privada", none.unlock(own, shared) && !fs::exists(shared + "/port_dev.txt") && slurp(own + "/port_dev.txt") == std::string(64, 'a'));
    }

    // ---- El fichero
    BugMarks marks;
    check("la próxima vez ya está", marks.unlock(own, shared) && marks.folder().empty());
    check("la primera marca", marks.add(m) == 1 && marks.count() == 1);
    marks.nextKind();
    const BugMark empty;
    check("la segunda, sin nada delante", marks.add(empty) == 2 && marks.lastText() == "COLLISION: nothing", marks.lastText());
    Image im;
    im.width = 8, im.height = 6;
    im.rgba.assign(8 * 6 * 4, 200);
    marks.photo(1, im), marks.photo(2, im), marks.photo(7, im);
    check("borrar la última", marks.undo() == 2 && marks.count() == 1 && marks.last() == 1);
    marks.photo(2, im);  // su foto llega tarde
    check("la siguiente no repite número", marks.add(m) == 3);
    marks.wait();
    const std::string at = marks.folder(), text = slurp(at + "/marks.jsonl");
    check("cuatro líneas", std::count(text.begin(), text.end(), '\n') == 4);
    check("dice qué es", text.find("\"ref\":\"00000101\"") != std::string::npos && text.find("\"model\":\"caja.nif\"") != std::string::npos && text.find("\"through\":[\"haz.nif #0\"]") != std::string::npos);
    check("los nombres raros no rompen el fichero", text.find("Vault\\\"101\\\\a \\u00e9") != std::string::npos);
    check("la foto de la primera, y ninguna más", slurp(at + "/mark_001.png").compare(1, 3, "PNG") == 0 && !fs::exists(at + "/mark_002.png") && !fs::exists(at + "/mark_007.png"));
    BugMarks again;
    again.unlock(own, shared);
    check("otra sesión, otra carpeta", again.add(m) == 1 && again.folder() != at);

    // ---- El cielo a otra hora: la de la partida lo pone en cada fotograma, y el desfase se queda
    SkySystem sky;
    const auto near = [&](float h) { return std::fabs(sky.hour() - h) < 0.01f; };
    float clock = 22;
    const auto frames = [&] { for (int i = 0; i < 100; ++i) clock += 0.001f, sky.setClock(clock), sky.update(1 / 72.0f); };
    frames();
    check("sin desfase, la hora de la partida", near(22.1f) && sky.shift() == 0);
    sky.setShift(sky.shift() + 3);
    check("se ve en el acto", near(1.1f));
    frames();
    check("y sigue fotograma a fotograma, pasada la medianoche", near(1.2f) && sky.shift() == 3);
    sky.setShift(sky.shift() + 3), frames();
    check("otras tres", near(4.3f) && sky.shift() == 6);
    sky.setShift(0);
    check("al quitarlo vuelve", near(22.3f) && sky.shift() == 0);
    frames();
    check("y ahí se queda", near(22.4f));
    for (int i = 0; i < 8; ++i) sky.setShift(sky.shift() + 3);
    check("ocho veces, la vuelta entera", std::fabs(sky.shift()) < 0.01f || std::fabs(sky.shift() - 24) < 0.01f);
    std::printf("%s\n", at.c_str());
    std::printf(bad ? "%d mal\n" : "todo bien\n", bad);
    return bad ? 1 : 0;
}
