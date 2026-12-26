// f3info focos <Data> [x]: los haces de luz del juego (fxlightbeam*), cuántos hay puestos y de qué tamaño; con x, por celda.
// f3info focos <Data> celda <celda...>: los focos que salen de ellos (world/spot.h) y a cuántos llega cada pieza.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <set>

#include "data/bsa.h"
#include "data/esm.h"
#include "data/game_files.h"
#include "world/cell.h"
#include "world/collision.h"
#include "world/spot.h"

using namespace f3;
bool openGameData(const EsmFile& esm, const std::string& dir, GameData& gd, std::string* err);

int focosCommand(int argc, char** argv) {
    if (argc < 3) return 2;
    std::string err;
    EsmFile esm;
    GameData gd;
    if (!loadGame(esm, argv[2], &err) || !openGameData(esm, argv[2], gd, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
    // f3info focos <Data> celda <celda...>: los focos de cada celda y a cuántas piezas les llegan más de los que caben
    if (argc > 4) {
        for (int a = 4; a < argc; ++a) {
            CellScene sc;
            if (!buildCell(esm, gd, argv[a], sc, &err)) { std::printf("%s: %s\n", argv[a], err.c_str()); continue; }
            CollisionWorld cw;
            cw.build(sc);
            sceneSpots(sc, cw);
            const std::vector<const SpotLight*> on = spotsOn(sc);
            std::map<int, int> hist;
            for (const Placement& p : sc.placements) {
                int n = 0;
                for (const SpotLight* s : on) n += spotReaches(*s, p.center, p.radius);
                ++hist[n];
            }
            std::printf("%-22s %3zu focos, %4zu piezas; les llegan:", argv[a], on.size(), sc.placements.size());
            for (auto& [n, c] : hist) std::printf(" %d:%d", n, c);
            std::printf("\n");
        }
        return 0;
    }
    // Los modelos
    std::vector<uint8_t> bytes;
    for (const std::string& path : gd.list("meshes\\effects\\ambient\\", ".nif")) {
        if (path.find("lightbeam") == std::string::npos && path.find("lightray") == std::string::npos) continue;
        NifModel m;
        if (!gd.read(path, bytes) || !loadNif(bytes.data(), bytes.size(), m)) continue;
        std::printf("%s\n", path.c_str() + 23);
        for (const NifShape& s : m.shapes) {
            float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f};
            for (size_t i = 0; i < s.positions.size(); ++i) lo[i % 3] = std::min(lo[i % 3], s.positions[i]), hi[i % 3] = std::max(hi[i % 3], s.positions[i]);
            float top = 0, bottom = 0, at = 0, ab = 0; int nt = 0, nb = 0;
            const float span = hi[2] - lo[2];
            for (size_t v = 0; v * 3 < s.positions.size(); ++v) {
                const float r = std::hypot(s.positions[v * 3], s.positions[v * 3 + 1]), a = s.colors.size() > v * 4 + 3 ? s.colors[v * 4 + 3] : 255.0f;
                if (s.positions[v * 3 + 2] > hi[2] - span * 0.05f) top = std::max(top, r), at += a, ++nt;
                if (s.positions[v * 3 + 2] < lo[2] + span * 0.05f) bottom = std::max(bottom, r), ab += a, ++nb;
            }
            std::printf("   %3zu v (%.0f %.0f %.0f)-(%.0f %.0f %.0f) radio arriba %.0f abajo %.0f alfa %.0f / %.0f unlit %d emisivo %.2f %.2f %.2f alfa mat %.2f caída %d %s\n", s.positions.size() / 3,
                        lo[0], lo[1], lo[2], hi[0], hi[1], hi[2], top, bottom, at / std::max(nt, 1), ab / std::max(nb, 1), s.unlit, s.emissive[0], s.emissive[1], s.emissive[2],
                        s.materialAlpha, 0, s.diffuse.c_str());
        }
    }
    // Dónde están
    std::map<uint32_t, std::string> bases;
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    std::map<uint32_t, bool> isLight;
    for (const Record& r : esm.records()) {
        if (r.type == fourcc("LIGH")) isLight[r.formId] = true;
        if (r.type != fourcc("STAT") && r.type != fourcc("MSTT") && r.type != fourcc("ACTI")) continue;
        if (!esm.subRecords(r, subs, scratch)) continue;
        for (const SubRecord& s : subs)
            if (s.type == fourcc("MODL") && s.size) {
                const std::string m = BsaArchive::normalize(std::string(reinterpret_cast<const char*>(s.data), strnlen(reinterpret_cast<const char*>(s.data), s.size)));
                if (m.find("lightbeam") != std::string::npos || m.find("lightray") != std::string::npos) bases[r.formId] = m.substr(m.rfind('\\') + 1);
            }
    }
    struct Ref { uint32_t base = 0, emit = 0; float at[6] = {}, scale = 1; bool in = false; };
    std::map<uint32_t, std::vector<Ref>> beams, lights;
    for (const Record& r : esm.records()) {
        if (r.type != fourcc("REFR") || !esm.subRecords(r, subs, scratch)) continue;
        Ref x;
        for (const SubRecord& s : subs) {
            if (s.type == fourcc("NAME") && s.size >= 4) std::memcpy(&x.base, s.data, 4);
            else if (s.type == fourcc("DATA") && s.size >= 24) std::memcpy(x.at, s.data, 24);
            else if (s.type == fourcc("XSCL") && s.size >= 4) std::memcpy(&x.scale, s.data, 4);
            else if (s.type == fourcc("XEMI") && s.size >= 4) std::memcpy(&x.emit, s.data, 4);
        }
        const bool b = bases.count(x.base);
        if (!b && !isLight.count(x.base)) continue;
        const Record* c = esm.cellOf(r);
        if (!c) continue;
        x.in = !esm.inWorldspace(r);
        (b ? beams : lights)[c->formId].push_back(x);
    }
    struct Sum { int in = 0, out = 0, emit = 0, region = 0; std::vector<float> scale, tilt; int lit = 0; };
    std::map<std::string, Sum> sum;
    std::map<int, int> perCell;
    for (auto& [cell, list] : beams) {
        int n = 0;
        for (const Ref& x : list) {
            Sum& s = sum[bases[x.base]];
            ++(x.in ? s.in : s.out);
            n += x.in;
            if (const Record* e = x.emit ? esm.byFormId(x.emit) : nullptr) ++(e->type == fourcc("REGN") ? s.region : s.emit);
            s.scale.push_back(x.scale);
            s.tilt.push_back(std::acos(std::clamp(std::cos(x.at[3]) * std::cos(x.at[4]), -1.0f, 1.0f)) * 57.3f);
            for (const Ref& l : lights[cell]) {
                const float d = std::hypot(l.at[0] - x.at[0], l.at[1] - x.at[1], l.at[2] - x.at[2]);
                if (d < 300) { ++s.lit; break; }
            }
        }
        if (n && argc > 3) std::printf("celda %d %s\n", n, esm.editorId(*esm.byFormId(cell)).c_str());
        if (n) ++perCell[std::min(n / 5 * 5, 40)];
    }
    for (auto& [m, s] : sum) {
        std::sort(s.scale.begin(), s.scale.end()), std::sort(s.tilt.begin(), s.tilt.end());
        std::printf("%-32s dentro %4d fuera %4d; con luz a menos de 4 m %4d; color de LIGH %4d, de región %3d; escala %.2f %.2f %.2f; inclinación media %.0f, 90%% %.0f\n", m.c_str(), s.in, s.out, s.lit, s.emit, s.region,
                    s.scale[s.scale.size() / 10], s.scale[s.scale.size() / 2], s.scale[s.scale.size() * 9 / 10], s.tilt[s.tilt.size() / 2], s.tilt[s.tilt.size() * 9 / 10]);
    }
    std::printf("celdas de interior por número de haces:");
    for (auto& [n, c] : perCell) std::printf(" %d+: %d", n, c);
    std::printf("\n");
    return 0;
}
