// f3info aguas <Data> [--celda C] [--ver CARPETA]: el agua de los interiores, de todo el juego con sus DLC
//   Mira que cada forma de agua y cada plano de celda se pinte entero (misma área), a la altura a la que se nada, y que no salga blanco:
//   su color, con la luz de la celda, frente al de la losa lisa sin textura que era antes. Lo que tarda en montarse, también.
//   --ver CARPETA   pinta cada celda, sin el arreglo y con él, desde donde mejor se ve su superficie más grande
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include "data/esm.h"
#include "data/game_files.h"
#include "data/nif.h"
#include "preview.h"
#include "world/cell.h"
#include "world/collision.h"
#include "world/exposure.h"
#include "world/lighting.h"
#include "world/relief.h"
#include "world/spot.h"
#include "world/water.h"

using namespace f3;
bool openGameData(const EsmFile& esm, const std::string& dir, GameData& gd, std::string* err);

namespace {
double areaOf(const float* a, const float* b, const float* c) {
    const double u[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, v[3] = {c[0] - a[0], c[1] - a[1], c[2] - a[2]};
    return 0.5 * std::hypot(u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]);
}
double areaOf(const WaterSurface& s) {
    double sum = 0;
    for (size_t i = 0; i + 2 < s.indices.size(); i += 3) sum += areaOf(&s.vertices[s.indices[i] * 4], &s.vertices[s.indices[i + 1] * 4], &s.vertices[s.indices[i + 2] * 4]);
    return sum;
}

// Un sitio desde donde se vean los más trozos posibles de la superficie, con hueco para la cabeza
bool lookout(const CollisionWorld& cw, const WaterSurface& s, PreviewCamera& cam) {
    int best = 0;
    for (float back : {260.0f, 420.0f, 650.0f})
        for (int a = 0; a < 16; ++a)
            for (float up : {110.0f, 190.0f}) {
                const float yaw = float(a) * 0.3927f, at[3] = {s.center[0] - std::sin(yaw) * back, s.center[1] - std::cos(yaw) * back, s.center[2] + up};
                float h;
                const float down[3] = {0, 0, -1};
                CollisionWorld::RayHit hit;
                if (!cw.groundHeight(at[0], at[1], at[2] - 40, at[2] - 1500, h) || (cw.raycast(at, down, 1500, hit) && hit.behind)) continue;
                int seen = 0;
                for (size_t i = 0; i < 60; ++i) {
                    const float* v = &s.vertices[(i * 7919 % (s.vertices.size() / 4)) * 4];
                    const float to[3] = {v[0], v[1], v[2] + 2}, d[2] = {v[0] - at[0], v[1] - at[1]};
                    const float l = std::hypot(d[0], d[1]);
                    if (v[3] > 1 && l > 60 && l < 1500 && (d[0] * std::sin(yaw) + d[1] * std::cos(yaw)) / l > 0.75f && cw.lineOfSight(at, to)) ++seen;
                }
                if (seen <= best) continue;
                best = seen;
                std::copy(at, at + 3, cam.pos);
                cam.heading = yaw, cam.pitch = -std::atan2(up, back) * 0.8f;
            }
    return best > 0;
}
}  // namespace

int aguasCommand(int argc, char** argv) {
    if (argc < 3) return 2;
    EsmFile esm;
    GameData gd;
    std::string err, only, folder;
    for (int i = 3; i + 1 < argc; ++i)
        if (std::string(argv[i]) == "--celda") only = argv[i + 1];
        else if (std::string(argv[i]) == "--ver") folder = argv[i + 1];
    if (!folder.empty()) nifRelief = true;
    if (!loadGame(esm, argv[2], &err) || !openGameData(esm, argv[2], gd, &err)) return std::printf("%s\n", err.c_str()), 1;
    auto name = [&](uint32_t id) { const Record* r = esm.byFormId(id); return r ? esm.editorId(*r) : std::string("?"); };
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    int cells = 0, watery = 0, planes = 0, surfaces = 0, bad = 0, otherKind = 0;
    double slowest = 0, brightest = 0;
    size_t mostVertices = 0, mostSurfaces = 0;
    std::string slowCell, brightCell;
    std::map<std::string, int> kinds;
    for (const Record& r : esm.records()) {
        if (r.type != fourcc("CELL") || !esm.subRecords(r, subs, scratch)) continue;
        bool interior = false;
        for (const SubRecord& s : subs) if (s.type == fourcc("DATA") && s.size) interior = s.data[0] & 1;
        const std::string id = esm.editorId(r);
        if (!interior || id.empty() || (!only.empty() && id != only) || esm.byEditorId(id) != &r) continue;
        ++cells;
        CellScene sc;
        if (!buildCell(esm, gd, id, sc, &err)) { std::printf("%s: %s\n", id.c_str(), err.c_str()); continue; }
        std::map<int, double> asked;  // por colocación: el área de sus formas de agua
        for (size_t pi = 0; pi < sc.placements.size(); ++pi) {
            const Placement& p = sc.placements[pi];
            if (p.model < 0) continue;
            for (const NifShape& s : sc.models[size_t(p.model)].shapes) {
                if (!isWaterShape(s)) continue;
                std::vector<float> w(s.positions.size());
                for (size_t i = 0; i + 2 < w.size(); i += 3)
                    for (size_t k = 0; k < 3; ++k) w[i + k] = p.m[k] * s.positions[i] + p.m[4 + k] * s.positions[i + 1] + p.m[8 + k] * s.positions[i + 2] + p.m[12 + k];
                for (size_t t = 0; t + 2 < s.indices.size(); t += 3) asked[int(pi)] += areaOf(&w[s.indices[t] * 3], &w[s.indices[t + 1] * 3], &w[s.indices[t + 2] * 3]);
            }
        }
        if (asked.empty() && !sc.hasWater) continue;
        CollisionWorld cw;
        cw.build(sc);
        std::vector<WaterSurface> water;
        const auto t0 = std::chrono::steady_clock::now();
        buildIndoorWater(esm, sc, cw, water);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        ++watery, surfaces += int(water.size());
        if (ms > slowest) slowest = ms, slowCell = id;
        size_t vertices = 0;
        for (const WaterSurface& s : water) vertices += s.vertices.size() / 4;
        mostVertices = std::max(mostVertices, vertices), mostSurfaces = std::max(mostSurfaces, water.size());
        std::printf("%s: %zu superficies, %zu vértices, %.1f ms%s\n", id.c_str(), water.size(), vertices, ms, sc.hasWater ? ", con plano" : "");
        planes += sc.hasWater;
        bool plane = false;
        size_t biggest = 0;
        for (size_t si = 0; si < water.size(); ++si) {
            const WaterSurface& s = water[si];
            const double area = areaOf(s);
            if (area > areaOf(water[biggest])) biggest = si;
            const uint32_t type = s.placement < 0 ? sc.waterType : placedWater(esm, sc.placements[size_t(s.placement)].baseId, sc.waterType);
            const WaterKind &a = waterKind(esm, type), &b = waterKind(esm, sc.waterType);
            const bool other = a.drinkRads != b.drinkRads || a.damages != b.damages || a.drinkHealth != b.drinkHealth;
            otherKind += other, ++kinds[name(type) + (s.murky ? " (turbia)" : " (clara)")];
            std::string wrong;
            if (s.placement < 0) plane = true;
            else {
                const double want = asked[s.placement];
                if (std::fabs(area - want) > want * 0.01) wrong += " MAL: le falta agua";
                asked.erase(s.placement);
            }
            // Color medio, mirado a 45 grados, y la altura a la que se nada
            double white = 0, lum = 0;
            int off = 0, deep = 0, shore = 0, n = 0;
            for (size_t i = 0; i < s.vertices.size(); i += 4 * std::max<size_t>(1, s.vertices.size() / 800), ++n) {
                const float *v = &s.vertices[i], slope[6] = {}, toEye[3] = {120, 0, 120};
                const Placement* pl = s.placement < 0 ? nullptr : &sc.placements[size_t(s.placement)];
                float c[3], through, light[3];
                const float up[3] = {0, 0, 1}, none[3] = {0, 0, 0};
                shadeIndoorWater(sc, s, v, slope, std::max(v[3], 200.0f), toEye, 1, c, through);
                Placement dummy{};
                pixelLight(sc, pl ? *pl : dummy, v, up, none, light);
                lum += double(c[0] + c[1] + c[2]) / 3, white += 0.6 * double(light[0] + light[1] + light[2]) / 3;
                float z;
                const float in[2] = {v[0] + (s.center[0] - v[0]) * 0.01f, v[1] + (s.center[1] - v[1]) * 0.01f};
                off += !cw.waterAt(in[0], in[1], v[2] + 1, z) || std::fabs(z - v[2]) > 1;
                deep += v[3] >= 1000, shore += v[3] < 0.1f;
            }
            lum /= n, white /= n;
            const double ratio = lum / std::max(white, 1e-4);
            if (ratio > brightest && lum > 0.01) brightest = ratio, brightCell = id;
            if (ratio > 0.8 && lum > 0.01) wrong += " MAL: casi como la losa blanca";
            if (off * 20 > n && s.placement >= 0) wrong += " ojo: se nada a otra altura";
            bad += wrong.find("MAL") != std::string::npos;
            std::printf("    %s [%s]%s a %.0f, radio %.0f, %d luces; color %.4f (antes %.3f); orilla %d %%, sin fondo %d %%%s%s\n",
                        s.placement < 0 ? "plano de la celda" : name(sc.placements[size_t(s.placement)].baseId).c_str(), name(type).c_str(), s.murky ? "" : " clara", s.center[2], s.radius,
                        s.lightCount, lum, white, 100 * shore / std::max(n, 1), 100 * deep / std::max(n, 1), other ? "; al beber cuenta otro tipo" : "", wrong.c_str());
        }
        for (auto& [pi, area] : asked) ++bad, std::printf("    MAL: %08X sin pintar\n", sc.placements[size_t(pi)].refId);
        if (sc.hasWater && !plane) std::printf("    el plano de la celda, a %.0f, no tiene suelo debajo o ya lo cubre el agua colocada\n", sc.waterHeight);
        if (folder.empty() || water.empty()) continue;
        PreviewCamera cam;
        if (!lookout(cw, water[biggest], cam)) { std::printf("    sin un sitio desde donde verla\n"); continue; }
        std::vector<Image> imgs(sc.textures.size());
        std::vector<uint8_t> buf;
        for (size_t i = 0; i < sc.textures.size(); ++i)
            if (gd.read(sc.textures[i], buf)) decodeSceneTexture(sc.textures[i], buf, imgs[i], 256);
        ImageSpace is;
        if (sc.imageSpace && loadImageSpace(esm, sc.imageSpace, is) && is.targetLum > 0) {
            AutoExposure ae;
            cam.exposure = ae.update(sceneLuminance(sc, cw, cam.pos, cam.heading), 0, is.targetLum, is.eyeAdapt, kMaxExposure);
            cam.emissiveMult = is.emissiveMult;
        }
        std::printf("    vista: @%.0f,%.0f,%.0f,%.0f,%.0f\n", cam.pos[0], cam.pos[1], cam.pos[2], cam.heading * 57.29578f, cam.pitch * 57.29578f);
        renderPreview(sc, imgs, cam, 640, 360, folder + "/" + id + "_antes.png");
        PreviewWater pw;
        pw.surfaces = std::move(water);
        pw.waves.assign(pw.surfaces.size(), waterPattern());
        pw.time = 12;
        setPreviewWater(&pw);
        renderPreview(sc, imgs, cam, 640, 360, folder + "/" + id + "_despues.png");
        setPreviewWater(nullptr);
    }
    std::printf("== %d celdas interiores, %d con agua (%d con plano): %d superficies, %d mal\n", cells, watery, planes, surfaces, bad);
    std::printf("   lo más claro, %.2f veces la losa de antes (%s); montarla, %.1f ms como mucho (%s); como mucho %zu vértices y %zu superficies en una celda\n", brightest,
                brightCell.c_str(), slowest, slowCell.c_str(), mostVertices, mostSurfaces);
    std::printf("   %d superficies cuyo tipo no es el de la celda, que es el que cuenta al beber y al nadar\n", otherKind);
    for (auto& [k, v] : kinds) std::printf("  %4d %s\n", v, k.c_str());
    return bad ? 1 : 0;
}
