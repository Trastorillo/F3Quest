// f3info texturas <Data> interiores i/n   y   f3info texturas <Data> <mundo> <x> <y>: qué memoria de gráfica piden las texturas de un
// sitio (el exterior, 5x5 celdas), hoy y si todas fueran de un mod de alta definición, con cada tope de tamaño.
// f3info texturas <Data> archivos: lo que tarda y ocupa cada clase de archivo de mod (4K, sin comprimir, sin niveles)
// f3info texturas <Data> propias: el lector de las del jugador (data/own_textures.h), con archivos inventados
// f3info texturas <Data> repaso <carpeta>: todas las de una carpeta: cuántas sustituyen a las del juego, cuáles no se leen y cuánto tardan
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "data/bsa.h"
#include "data/game_files.h"
#include "data/own_textures.h"
#include "world/cell.h"
#include "world/exterior.h"
#include "world/relief.h"

using namespace f3;
bool openGameData(const EsmFile& esm, const std::string& dir, GameData& gd, std::string* err);

namespace {
double gpuBytes(const Image& im) {  // lo que ocupa subida, con sus niveles
    if (!im.blocks.empty()) return double(im.blocks.size());
    return double(im.rgba.size()) * 4 / 3;
}
struct Sum {
    size_t colors = 0, reliefs = 0;
    double now = 0, all[3] = {0, 0, 0}, file = 0;
};
Sum weigh(const GameData& gd, const std::set<std::string>& paths, int colorCap) {
    Sum s;
    std::vector<uint8_t> b;
    for (const std::string& p : paths) {
        Image im;
        if (!gd.read(p, b) || !decodeSceneTexture(p, b, im, isReliefPath(p) ? std::min(colorCap, 1024) : colorCap)) continue;
        const bool relief = isReliefPath(p);
        ++(relief ? s.reliefs : s.colors);
        s.now += gpuBytes(im), s.file += double(b.size());
        const double shape = double(std::min(im.width, im.height)) / std::max(im.width, im.height);  // conserva su proporción
        int k = 0;
        for (int cap : {512, 1024, 2048}) s.all[k++] += double(cap) * cap * shape * 4 / 3;  // DXT5: un byte por punto
    }
    return s;
}
void print(const std::string& name, const Sum& s) {
    std::printf("%-34s %4zu colores %4zu relieves, hoy %4.0f MB | todo de mod: a 512 %4.0f, a 1024 %4.0f, a 2048 %5.0f MB\n", name.c_str(), s.colors, s.reliefs, s.now / 1048576, s.all[0] / 1048576,
                s.all[1] / 1048576, s.all[2] / 1048576);
}

// Un DDS inventado de ese lado
std::vector<uint8_t> fake(int side, int bytesPerBlock, bool mips) {
    std::vector<uint8_t> d(128, 0);
    auto put = [&](size_t at, uint32_t v) { std::memcpy(&d[at], &v, 4); };
    std::memcpy(d.data(), "DDS ", 4);
    int levels = 1;
    if (mips) for (int s = side; s > 1; s /= 2) ++levels;
    put(4, 124), put(12, uint32_t(side)), put(16, uint32_t(side)), put(28, uint32_t(levels)), put(76, 32);
    if (bytesPerBlock) put(80, 4), put(84, bytesPerBlock == 8 ? 0x31545844u : 0x35545844u);
    else put(80, 0x41), put(88, 32), put(92, 0xff0000), put(96, 0xff00), put(100, 0xff), put(104, 0xff000000);
    size_t n = 0;
    for (int l = 0, s = side; l < levels; ++l, s = std::max(1, s / 2)) n += bytesPerBlock ? size_t((s + 3) / 4) * size_t((s + 3) / 4) * size_t(bytesPerBlock) : size_t(s) * size_t(s) * 4;
    d.resize(128 + n);
    for (size_t i = 128; i < d.size(); ++i) d[i] = uint8_t(i * 2654435761u >> 24);
    return d;
}
double ms(std::chrono::steady_clock::time_point from) { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count(); }

int own() {
    namespace fs = std::filesystem;
    int bad = 0;
    const auto check = [&](bool ok, const std::string& what) { std::printf("  %s  %s\n", ok ? "bien" : "MAL ", what.c_str()), bad += !ok; };
    const fs::path at = fs::temp_directory_path() / "f3quest_propias";
    fs::remove_all(at);
    fs::create_directories(at / "Architecture" / "Urban"), fs::create_directories(at / "Interface");
    const auto save = [&](const fs::path& p, const std::vector<uint8_t>& d) { std::ofstream(at / p, std::ios::binary).write(reinterpret_cast<const char*>(d.data()), std::streamsize(d.size())); };
    const auto cut = [](std::vector<uint8_t> d, size_t n) { return d.resize(n), d; };
    const std::vector<uint8_t> big = fake(2048, 16, true), one = fake(512, 8, true);
    save("Architecture/Urban/Wall.DDS", big), save("Architecture/Urban/Wall_n.dds", big), save("small.dds", one);
    save("flat.dds", fake(2048, 8, false)), save("flatalpha.dds", fake(1024, 16, false)), save("raw.dds", fake(1024, 0, true)), save("rawflat.dds", fake(2048, 0, false));
    save("cut.dds", cut(big, 3000)), save("head.dds", cut(big, 90)), save("empty.dds", {}), save("text.dds", std::vector<uint8_t>(5000, 'x'));
    save("Interface/hud.dds", one), save("readme.txt", one);
    OwnTextures o;
    check(openOwnTextures(o, at.string()) && o.count() == 11, "las de la carpeta y sus subcarpetas; ni los menús ni lo que no es una textura");
    std::vector<uint8_t> d;
    Image a, b;
    const std::string wall = "textures\\architecture\\urban\\wall.dds";
    for (int side : {1024, 512, 256}) {
        const bool got = o.read(wall, d, side) && ddsBlocks(d.data(), d.size(), a, 4096) && ddsBlocks(big.data(), big.size(), b, side);
        check(got && a.width == side && a.blocks == b.blocks && a.mipSizes == b.mipSizes, "recortada a " + std::to_string(side) + ", punto por punto la del archivo");
    }
    check(o.read("textures\\architecture\\urban\\wall_n.dds", d) && ddsBlocks(d.data(), d.size(), a, 4096) && a.width == 512, "el relieve, a 512");
    check(o.read("textures\\small.dds", d) && ddsBlocks(d.data(), d.size(), a, 4096) && ddsBlocks(one.data(), one.size(), b, 4096) && a.blocks == b.blocks && d.size() == one.size(), "la que ya cabe, tal cual");
    for (const char* n : {"flat", "flatalpha", "raw", "rawflat"}) check(o.read(std::string("textures\\") + n + ".dds", d) && decodeSceneTexture(n, d, a, 1024) && a.width <= 512 && gpuBytes(a) < 1.5e6, std::string(n) + ": reducida a " + std::to_string(a.width));
    const size_t before = o.failed();
    for (const char* n : {"cut", "head", "empty", "text"}) check(!o.read(std::string("textures\\") + n + ".dds", d), std::string(n) + ": estropeada, vale la del juego");
    check(o.failed() == before + 4 && !o.has("textures\\interface\\hud.dds") && !o.read("textures\\nada.dds", d) && o.failed() == before + 4, "y se cuentan");
    check(OwnTextures::side(0) == 1024 && OwnTextures::side(OwnTextures::kRoom) == 512 && OwnTextures::side(OwnTextures::kTight) == 256, "cuanto más llena la memoria, más pequeñas");
    fs::remove_all(at);
    std::printf(bad ? "%d mal\n" : "todo bien\n", bad);
    return bad ? 1 : 0;
}

int review(const GameData& gd, const std::string& folder) {
    OwnTextures o;
    if (!openOwnTextures(o, folder)) return std::printf("sin texturas en %s\n", folder.c_str()), 1;
    std::vector<uint8_t> d, g;
    Image im, was;
    std::map<std::string, int> sizes;
    size_t used = 0, unread = 0, n = 0, shape = 0;
    double most = 0, all = 0, bytes = 0, old = 0;
    namespace fs = std::filesystem;
    for (const auto& e : fs::recursive_directory_iterator(folder)) {
        const std::string p = BsaArchive::normalize("textures\\" + fs::relative(e.path(), folder).string());
        if (!e.is_regular_file() || !o.has(p)) continue;
        ++n;
        const auto t = std::chrono::steady_clock::now();
        const bool ok = o.read(p, d) && decodeSceneTexture(p, d, im, 1024);
        const double took = ms(t);
        all += took, most = std::max(most, took);
        if (!ok) { ++unread, std::printf("no se lee: %s\n", p.c_str()); continue; }
        ++sizes[std::to_string(im.width) + "x" + std::to_string(im.height) + (im.dxt ? " DXT" + std::to_string(im.dxt) : " sin comprimir")];
        bytes += gpuBytes(im);
        if (!gd.read(p, g) || !decodeSceneTexture(p, g, was, 1024)) continue;
        ++used, old += gpuBytes(was);
        if (was.width * im.height != was.height * im.width) ++shape, std::printf("otra forma: %s %dx%d -> %dx%d\n", p.c_str(), was.width, was.height, im.width, im.height);
    }
    std::printf("%zu texturas, %zu sustituyen a una del juego, %zu no se leen, %zu con otra forma; %.0f MB en la gráfica todas (las del juego, %.0f); %.1f ms cada una, la peor %.0f\n", n, used, unread, shape, bytes / 1048576, old / 1048576, all / double(std::max<size_t>(n, 1)), most);
    for (const auto& s : sizes) std::printf("  %5d de %s\n", s.second, s.first.c_str());
    return unread ? 1 : 0;
}
}  // namespace

int texturasCommand(int argc, char** argv) {
    if (argc < 4) return 2;
    reliefBlocks = colorBlocks = nifRelief = true;  // como en Quality
    const std::string what = argv[3];
    if (what == "archivos") {
        struct { const char* name; int side, block; bool mips; } kinds[] = {{"1024 DXT5 con niveles", 1024, 16, true}, {"2048 DXT5 con niveles", 2048, 16, true}, {"4096 DXT5 con niveles", 4096, 16, true},
            {"2048 DXT5 sin niveles", 2048, 16, false}, {"4096 DXT5 sin niveles", 4096, 16, false}, {"2048 sin comprimir", 2048, 0, true}, {"4096 sin comprimir, sin niveles", 4096, 0, false}};
        for (const auto& k : kinds) {
            const std::vector<uint8_t> d = fake(k.side, k.block, k.mips);
            Image im;
            const auto t = std::chrono::steady_clock::now();
            const bool ok = decodeSceneTexture("textures\\mod.dds", d, im, 1024);
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count();
            std::printf("%-34s archivo %5.1f MB -> %s %dx%d, %5.1f MB en la gráfica, %5.1f ms\n", k.name, double(d.size()) / 1048576, ok ? "sale" : "NO SALE", im.width, im.height, gpuBytes(im) / 1048576, ms);
        }
        return 0;
    }
    if (what == "propias") return own();
    EsmFile esm;
    GameData gd;
    std::string err;
    if (!loadGame(esm, argv[2], &err) || !openGameData(esm, argv[2], gd, &err)) { std::fprintf(stderr, "%s\n", err.c_str()); return 1; }
    if (what == "interiores") {
        int part = 0, of = 1;
        if (argc > 4) std::sscanf(argv[4], "%d/%d", &part, &of);
        int n = 0;
        for (const Record& r : esm.records()) {
            if (r.type != fourcc("CELL") || esm.worldOf(r) || esm.editorId(r).empty() || n++ % of != part) continue;
            CellScene sc;
            if (!buildCell(esm, gd, esm.editorId(r), sc, &err)) continue;
            print(esm.editorId(r), weigh(gd, {sc.textures.begin(), sc.textures.end()}, 1024));
        }
        return 0;
    }
    if (what == "repaso" && argc > 4) return review(gd, argv[4]);
    if (argc < 6) return 2;
    Worldspace ws;
    if (!ws.open(esm, what, &err)) { std::fprintf(stderr, "%s\n", err.c_str()); return 1; }
    LandTextures land(esm, gd);
    std::set<std::string> paths;
    const int cx = std::atoi(argv[4]), cy = std::atoi(argv[5]);
    for (int y = -2; y <= 2; ++y)
        for (int x = -2; x <= 2; ++x) {
            ExteriorCell c;
            if (!buildExteriorCell(esm, gd, ws, land, cx + x, cy + y, true, c)) continue;
            paths.insert(c.scene.textures.begin(), c.scene.textures.end());
            paths.insert(c.terrain.textures.begin(), c.terrain.textures.end());
        }
    print(what + " " + argv[4] + "," + argv[5], weigh(gd, paths, 1024));
    return 0;
}
