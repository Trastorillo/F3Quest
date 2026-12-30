// f3info texturas <Data> interiores i/n   y   f3info texturas <Data> <mundo> <x> <y>: qué memoria de gráfica piden las texturas de un
// sitio (el exterior, 5x5 celdas), hoy y si todas fueran de un mod de alta definición, con cada tope de tamaño.
// f3info texturas <Data> archivos: lo que tarda y ocupa cada clase de archivo de mod (4K, sin comprimir, sin niveles)
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>
#include <string>
#include <vector>

#include "data/bsa.h"
#include "data/game_files.h"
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
