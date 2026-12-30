// f3info juguetes <Data> <celda> <EditorID o formID de una referencia, o "todo"> [opciones]
// Coge un objeto con la mano como en las gafas (world/loose.*), lo lleva a la altura de los ojos de un bebé, lo suelta o lo
// lanza y cuenta dónde se para. Con "todo", todos los de la celda que se pueden coger, cada uno por su lado.
//   --lanzar vx,vy,vz   velocidad de la mano al soltarlo (unidades/s)
//   --en x,y,z          adónde lo lleva la mano (si no, 40 por encima de donde está)
//   --png base          capturas: <base>_antes.png, <base>_mano.png y <base>_despues.png
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "data/bsa.h"
#include "data/dds.h"
#include "data/esm.h"
#include "data/game_files.h"
#include "preview.h"
#include "world/cell.h"
#include "world/collision.h"
#include "world/loose.h"

using namespace f3;

bool openGameData(const EsmFile& esm, const std::string& dir, GameData& gd, std::string* err);  // f3info.cpp

int juguetesCommand(int argc, char** argv) {
    if (argc < 5) return 2;
    std::string err, png;
    float thrown[3] = {0, 0, 0}, to[3];
    bool hasTo = false;
    for (int i = 5; i + 1 < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--png") png = argv[++i];
        else if (a == "--lanzar") std::sscanf(argv[++i], "%f,%f,%f", &thrown[0], &thrown[1], &thrown[2]);
        else if (a == "--en") hasTo = std::sscanf(argv[++i], "%f,%f,%f", &to[0], &to[1], &to[2]) == 3;
    }
    EsmFile esm;
    GameData gd;
    if (!loadGame(esm, argv[2], &err) || !openGameData(esm, argv[2], gd, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
    CellScene sc;
    if (!buildCell(esm, gd, argv[3], sc, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
    CollisionWorld cw;
    cw.build(sc);
    std::vector<Image> imgs(sc.textures.size());
    if (!png.empty()) {
        std::vector<uint8_t> buf;
        for (size_t i = 0; i < sc.textures.size(); ++i)
            if (gd.read(sc.textures[i], buf)) decodeDds(buf.data(), buf.size(), imgs[i], 256);
    }
    auto find = [&](uint32_t ref) { for (size_t i = 0; i < sc.placements.size(); ++i) if (sc.placements[i].refId == ref) return int(i); return -1; };

    LooseObjects lo;
    float rest[3] = {0, 0, 0};
    bool rested = false;
    lo.place = [&](uint32_t ref, const NifModel*& model, const float*& m) {
        const int pi = find(ref);
        if (pi < 0 || sc.placements[size_t(pi)].hidden || sc.placements[size_t(pi)].actor) return false;
        model = &sc.models[size_t(sc.placements[size_t(pi)].model)], m = sc.placements[size_t(pi)].m;
        return true;
    };
    lo.move = [&](uint32_t ref, const float p[3], const float r[3]) { movePlacement(sc.placements[size_t(find(ref))], p, r); };
    lo.unsolid = [&](uint32_t ref) { cw.setEnabled(find(ref), false); };
    lo.gather = [&](const float a[3], const float b[3], std::vector<CollisionTri>& out) { cw.trianglesIn(a, b, out); };
    uint32_t want = 0;
    int grabs = 0;
    lo.onGrab = [&](uint32_t, bool) { ++grabs; };
    lo.onRest = [&](uint32_t ref, const float p[3], const float*) { if (ref == want) std::memcpy(rest, p, sizeof(rest)), rested = true; };

    std::vector<uint32_t> list;
    const bool all = std::string(argv[4]) == "todo";
    if (all) {
        for (const Placement& p : sc.placements)
            if (p.refId && lo.grabbable(p.refId)) list.push_back(p.refId);
    } else {
        const Record* r = esm.byEditorId(argv[4]);
        list.push_back(r ? r->formId : uint32_t(std::strtoul(argv[4], nullptr, 16)));
    }
    // Lo que se mete en el suelo su peor vértice, cada uno sobre el suelo que tiene en su sitio (en lo grande, el del centro no vale)
    auto sunk = [&](const NifModel& model, const float* m) {
        float most = 0;
        for (const NifShape& sh : model.shapes)
            for (size_t i = 0; i + 2 < sh.positions.size(); i += 3 * 4) {
                float v[3], g = 0;
                for (int k = 0; k < 3; ++k) v[k] = m[k] * sh.positions[i] + m[4 + k] * sh.positions[i + 1] + m[8 + k] * sh.positions[i + 2] + m[12 + k];
                if (cw.groundHeight(v[0], v[1], v[2] + 20, v[2], g)) most = std::max(most, g - v[2]);
            }
        return most;
    };
    size_t bad = 0, stopped = 0;
    double worst = 0, total = 0;
    size_t ticks = 0;
    uint32_t worstRef = 0;
    for (uint32_t ref : list) {
        want = ref;
        rested = false;
        const Record* rec = esm.byFormId(ref);
        const std::string edid = rec ? esm.editorId(*rec) : "";
        const int pi = find(ref);
        if (pi < 0 || !lo.grabbable(ref)) { std::printf("%s [%08X]: no se puede coger\n", edid.c_str(), ref); ++bad; continue; }
        Placement& p = sc.placements[size_t(pi)];
        const NifModel& model = sc.models[size_t(p.model)];
        LooseBody probe;
        probe.create(model, p.m);
        // El giro va y vuelve igual (euler <-> matriz)
        float e[3], o[3], before[16], turned = 0;
        std::memcpy(before, p.m, sizeof(before));
        probe.euler(e), probe.origin(o);
        movePlacement(p, o, e);
        for (int i = 0; i < 16; ++i) turned = std::max(turned, std::fabs(before[i] - p.m[i]) / (i > 11 ? 10.0f : 1.0f));
        PreviewCamera cam{};
        cam.pos[0] = o[0] - 55, cam.pos[1] = o[1] + 55, cam.pos[2] = o[2] + 45;
        cam.heading = 135 * 3.14159265f / 180, cam.pitch = -0.4f;
        auto shot = [&](const char* w) { if (!png.empty()) renderPreview(sc, imgs, cam, 1280, 720, png + "_" + w + ".png"); };
        shot("antes");
        LooseObjects::Hand hand, left;
        hand.valid = true;
        int side = 0;
        float goal[3] = {o[0], o[1], o[2] + 40};
        if (hasTo) std::memcpy(goal, to, sizeof(goal));
        std::memcpy(hand.pos, probe.center(), sizeof(hand.pos));  // la mano va a cogerlo y lo lleva en medio segundo
        const float dt = 1.0f / 72;
        auto tick = [&] {
            const auto t0 = std::chrono::steady_clock::now();
            if (side) left = hand;
            lo.update(dt, side ? LooseObjects::Hand() : hand, -1e9f, &left);
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            if (ms > worst) worst = ms, worstRef = ref;
            total += ms, ++ticks;
        };
        lo.grab(ref, hand);
        for (int i = 0; i < 72; ++i) {
            for (int k = 0; k < 3; ++k) hand.pos[k] = probe.center()[k] + (goal[k] - probe.center()[k]) * std::min(1.0f, float(i) / 36);
            tick();
        }
        // De una mano a la otra: no se suelta por el camino ni se mueve del sitio
        const int events = grabs;
        const bool passed = lo.grab(ref, hand, {}, 1) && !lo.held(0) && lo.held(1) == ref && grabs == events;
        side = 1;
        for (int i = 0; i < 20; ++i) tick();
        LooseBody held;
        held.create(model, p.m);
        const float gap = std::hypot(held.center()[0] - goal[0], held.center()[1] - goal[1], held.center()[2] - goal[2]);
        shot("mano");
        for (int i = 0; i < 12; ++i) {
            for (int k = 0; k < 3; ++k) hand.pos[k] += thrown[k] * dt;
            tick();
        }
        lo.release(0);  // la derecha ya no lo tiene
        const bool kept = lo.held(1) == ref;
        rested = false;  // la de antes no cuenta, si se le escapó al primer tirón
        lo.release(1);
        float t = 0, last[3];
        for (; t < 20 && !rested; t += dt) tick();
        std::memcpy(last, p.m + 12, sizeof(last));
        // Se queda apoyado: justo debajo tiene algo, y no se ha metido en el suelo
        LooseBody end;
        end.create(model, p.m);
        float g = 0;
        const bool floor = cw.groundHeight(end.center()[0], end.center()[1], end.center()[2] + 1, end.center()[2] - 200, g);
        const float over = floor ? end.lowest() - g : 999;
        // En una pendiente lo grande baja más que el suelo de su centro: hundido está si se mete en el que tiene cada punto suyo
        cw.setEnabled(pi, false);
        const bool above = over > -3 || sunk(model, p.m) < 3;
        cw.setEnabled(pi, true);
        if (gap >= 15) ++stopped;  // algo lo frena por el camino (la balda de encima de una estantería)
        const bool ok = rested && passed && kept && grabs == events + 1 && (all || gap < 15) && turned < 0.01f && above && over < 60 && t < 16;
        if (!ok) ++bad;
        if (!all || !ok) {
            cw.setEnabled(pi, false);
            std::printf("     hundido %.1f al empezar y %.1f al final; radio %.0f\n", sunk(model, before), sunk(model, p.m), end.radius());
            std::printf("%s %s [%08X] masa %.1f: en la mano a %.1f de donde toca, giro %.4f; de (%.0f, %.0f, %.0f) y se para en %.1f s en (%.0f, %.0f, %.0f), %.1f sobre lo que tiene debajo\n",
                        ok ? "OK  " : "MAL ", edid.c_str(), ref, model.looseMass, gap, turned, o[0], o[1], o[2], t, last[0], last[1], last[2], over);
        }
        shot("despues");
        lo.clear();
        cw.setEnabled(pi, true);
        std::memcpy(p.m, before, sizeof(before));
    }
    std::printf("%zu objetos, %zu mal, %zu frenados por algo al subirlos; por fotograma, %.3f ms de media y %.2f el peor (%08X)\n", list.size(), bad, stopped, ticks ? total / double(ticks) : 0, worst, worstRef);
    return bad ? 1 : 0;
}
