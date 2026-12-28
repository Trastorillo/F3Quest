// f3info esqueletos <Data>: monta todos los esqueletos tirados del juego (REFR de meshes\clutter\skeleton con postura guardada, XRGD)
// y mide lo que levantan del suelo con esa postura y sin ella. Los que siguen altos se listan con su celda, para mirarlos.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "data/esm.h"
#include "data/game_files.h"
#include "world/cell.h"

using namespace f3;
bool openGameData(const EsmFile& esm, const std::string& dir, GameData& gd, std::string* err);

// Lo que ocupa de alto una colocación (mundo) y si le queda algún vértice sin sentido
static float tall(const CellScene& sc, const Placement& p, bool& broken) {
    float lo = 1e30f, hi = -1e30f;
    for (const NifShape& s : sc.models[size_t(p.model)].shapes)
        for (size_t i = 0; i + 2 < s.positions.size(); i += 3) {
            const float z = p.m[2] * s.positions[i] + p.m[6] * s.positions[i + 1] + p.m[10] * s.positions[i + 2];
            broken = broken || !std::isfinite(z);
            lo = std::min(lo, z), hi = std::max(hi, z);
        }
    return hi - lo;
}

int skeletonCheck(const EsmFile& esm, const GameData& gd) {
    std::vector<const Record*> refs;
    std::vector<SubRecord> subs, baseSubs;
    std::vector<uint8_t> scratch, baseScratch;
    for (const Record& r : esm.records()) {
        if (r.type != fourcc("REFR") || (r.flags & 0x800) || !esm.subRecords(r, subs, scratch)) continue;
        const Record* base = nullptr;
        bool posed = false;
        for (const SubRecord& s : subs) {
            if (s.type == fourcc("NAME") && s.size >= 4) base = esm.byFormId(uint32_t(s.data[0]) | uint32_t(s.data[1]) << 8 | uint32_t(s.data[2]) << 16 | uint32_t(s.data[3]) << 24);
            posed = posed || s.type == fourcc("XRGD");
        }
        if (!posed || !base || (base->type != fourcc("MSTT") && base->type != fourcc("ACTI")) || !esm.subRecords(*base, baseSubs, baseScratch)) continue;
        for (const SubRecord& s : baseSubs)
            if (s.type == fourcc("MODL")) {
                std::string m(reinterpret_cast<const char*>(s.data), s.size);
                for (char& c : m) c = char(std::tolower(uint8_t(c)));
                if (m.find("clutter\\skeleton\\") == 0) refs.push_back(&r);
            }
    }
    CellScene now;
    addReferences(esm, gd, refs, now);
    size_t posed = 0, standing = 0, was = 0, bad = 0;
    std::vector<float> heights;
    for (const Placement& p : now.placements) {
        const std::string& key = now.modelKeys[size_t(p.model)];
        const bool own = key.find('#') != std::string::npos;
        posed += own;
        bool broken = false;
        const float h = tall(now, p, broken);
        heights.push_back(h);
        bad += broken;
        // De pie: el modelo tal como viene mide unas 125
        was += key.find("whole") != std::string::npos || key.find("50s") != std::string::npos;
        if (h < 95) continue;
        ++standing;
        const Record* r = esm.byFormId(p.refId);
        const Record* cell = r ? esm.cellOf(*r) : nullptr;
        std::printf("  alto %.0f: %08X en %s (%.0f, %.0f, %.0f) %s\n", h, p.refId, cell ? esm.editorId(*cell).c_str() : "?", p.m[12], p.m[13], p.m[14], key.c_str());
    }
    std::sort(heights.begin(), heights.end());
    std::printf("%zu referencias, %zu colocadas, %zu con su postura, %zu enteros (antes de pie), %zu altas ahora, %zu con vértices rotos; alto medio %.0f, el 90%% por debajo de %.0f\n",
                refs.size(), now.placements.size(), posed, was, standing, bad, heights.empty() ? 0.0f : heights[heights.size() / 2],
                heights.empty() ? 0.0f : heights[heights.size() * 9 / 10]);
    return bad || posed != now.placements.size() ? 1 : 0;
}

int esqueletosCommand(int argc, char** argv) {
    if (argc < 3) return 2;
    std::string err;
    EsmFile esm;
    GameData gd;
    if (!loadGame(esm, argv[2], &err) || !openGameData(esm, argv[2], gd, &err)) {
        std::fprintf(stderr, "error: %s\n", err.c_str());
        return 1;
    }
    return skeletonCheck(esm, gd);
}
