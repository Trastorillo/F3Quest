// f3info nadan <Data> <x,y> --quien REF [REF...] [opciones]: ¿qué hacen los personajes con el agua del Yermo?
//   Pone a cada uno (la referencia del ESM, en hexadecimal, viva en el exterior) en --de, y al jugador en --a, con las celdas de
//   5x5 alrededor de la celda x,y y el juego de verdad (GameWorld y CombatWorld). Mide la altura de sus pies, la del agua y la
//   del fondo: anda por encima, por el fondo, nada o se queda en la orilla.
//   --mapa          en vez de eso, dibuja la zona: . seco, - hasta 40 de agua, ~ hasta 90, # honda, y las alturas de la orilla
//   --de x,y[,z] --a x,y[,z]  dónde está él y dónde el jugador
//   --sigue         fuera de combate: sigue al jugador con un paquete del juego, en vez de pelear con él
//   --vuelve N      a los N segundos el jugador pasa a donde estaba el otro, y él tiene que volver
//   --segundos N    (40)       --detalle  una línea por segundo
//   --foto base     capturas cada --cada N segundos (5): <base>_<ref>_<s>.png
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "data/bsa.h"
#include "data/dds.h"
#include "data/esm.h"
#include "data/game_files.h"
#include "preview.h"
#include "script/opcodes.h"
#include "world/actor.h"
#include "world/cell.h"
#include "world/character.h"
#include "world/collision.h"
#include "world/combat.h"
#include "world/exterior.h"
#include "world/game_world.h"
#include "world/hooks.h"
#include "world/player_stats.h"
#include "world/weather.h"
#include "world/water.h"

using namespace f3;
bool openGameData(const EsmFile& esm, const std::string& dir, GameData& gd, std::string* err);

namespace {

class River : public GameView {
public:
    std::map<std::pair<int, int>, std::unique_ptr<ExteriorCell>> cells;
    std::vector<std::unique_ptr<ExteriorCell>> donors;  // las celdas de donde vienen los personajes: solo ellos
    std::map<uint32_t, std::pair<ExteriorCell*, int>> where;
    CombatWorld* combat = nullptr;

    void log(const std::string&) override {}
    void movePlayer(uint32_t, const std::string&, const float[3], float) override {}
    void enableRef(uint32_t ref, bool on) override {
        if (auto i = where.find(ref); i != where.end()) showObject(i->second.first->scene, i->second.first->collision, i->second.second, on);
    }
    // Como ExteriorView::moveRef
    void moveRef(uint32_t ref, const float pos[3], const float rot[3]) override {
        auto i = where.find(ref);
        if (i == where.end()) return;
        Placement& p = i->second.first->scene.placements[size_t(i->second.second)];
        float to[3] = {pos[0], pos[1], pos[2]};
        if (p.actor) to[2] = actorFloor(pos, false, 60, 400, [this](float x, float y, float top, float bottom, float& z) { return ground(x, y, top, bottom, z); });
        if (p.actor && combat) to[2] = combat->waterLine(ref, to);
        movePlacement(p, to, rot);
        i->second.first->collision.setActors(i->second.first->scene);
    }
    bool terrain(float x, float y, float& h) const {
        auto it = cells.find({cellCoord(x), cellCoord(y)});
        if (it == cells.end() || !it->second->hasLand) return false;
        h = it->second->terrain.heightAt(x, y);
        return true;
    }
    bool ground(float x, float y, float top, float bottom, float& z) const {
        bool any = false;
        float best = bottom, h;
        for (const auto& [k, c] : cells)
            if (c->collision.groundHeight(x, y, top, best, h) && h >= best) best = h, any = true;
        if (terrain(x, y, h) && h <= top && h >= best) best = h, any = true;
        if (any) z = best;
        return any;
    }
    bool water(float x, float y, float& z) const {
        auto it = cells.find({cellCoord(x), cellCoord(y)});
        return it != cells.end() && it->second->collision.waterAt(x, y, 1e6f, z, true);
    }
};

struct Seen { float feet = 0, water = 0, bottom = 0; bool wet = false; };

bool numbers(const char* s, float out[3]) {
    out[2] = 1e9f;
    return std::sscanf(s, "%f,%f,%f", &out[0], &out[1], &out[2]) >= 2;
}

uint16_t opOf(const char* name) {
    for (uint32_t op = 0; op < 0x1400; ++op)
        if (const char* n = opcodeName(uint16_t(op)); n && !std::strcmp(n, name)) return uint16_t(op);
    return 0;
}

double middle(std::vector<float> v) {
    if (v.empty()) return 0;
    std::nth_element(v.begin(), v.begin() + long(v.size() / 2), v.end());
    return v[v.size() / 2];
}

}  // namespace

int nadanCommand(int argc, char** argv) {
    if (argc < 5) return 2;
    int cx = 0, cy = 0;
    if (std::sscanf(argv[3], "%d,%d", &cx, &cy) != 2) return 2;
    std::vector<uint32_t> who;
    float from[3] = {0, 0, 0}, to[3] = {0, 0, 0}, seconds = 40, back = -1, each = 5;
    bool map = false, follow = false, verbose = false, placed = false, small = false;
    std::string photo;
    for (int i = 4; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--mapa") map = true;
        else if (a == "--sigue") follow = true;
        else if (a == "--detalle") verbose = true;
        else if (a == "--quien") while (i + 1 < argc && argv[i + 1][0] != '-') who.push_back(uint32_t(std::strtoul(argv[++i], nullptr, 16)));
        else if (a == "--de" && i + 1 < argc) placed = numbers(argv[++i], from);
        else if (a == "--a" && i + 1 < argc) numbers(argv[++i], to);
        else if (a == "--segundos" && i + 1 < argc) seconds = float(std::atof(argv[++i]));
        else if (a == "--vuelve" && i + 1 < argc) back = float(std::atof(argv[++i]));
        else if (a == "--foto" && i + 1 < argc) photo = argv[++i];
        else if (a == "--cada" && i + 1 < argc) each = float(std::atof(argv[++i]));
        else if (a == "--cerca") small = true;
        else return 2;
    }
    std::string err;
    EsmFile esm;
    GameData gd;
    QuestDb db;
    if (!loadGame(esm, argv[2], &err) || !db.load(esm, &err) || !openGameData(esm, argv[2], gd, &err)) return std::fprintf(stderr, "error: %s\n", err.c_str()), 1;
    Worldspace ws;
    if (!ws.open(esm, "Wasteland", &err)) return std::fprintf(stderr, "error: %s\n", err.c_str()), 1;
    LandTextures tex(esm, gd);
    River base;
    const int reach = small ? 1 : 2;
    const auto mount = [&](River& r) {
        for (int dy = -reach; dy <= reach; ++dy)
            for (int dx = -reach; dx <= reach; ++dx) {
                auto c = std::make_unique<ExteriorCell>();
                if (!buildExteriorCell(esm, gd, ws, tex, cx + dx, cy + dy, true, *c, &err)) continue;
                c->collision.build(c->scene);
                placeActorsOnGround(c->scene, c->collision);
                if (c->terrainPlacement >= 0) c->collision.setEnabled(c->terrainPlacement, false);
                r.cells[{cx + dx, cy + dy}] = std::move(c);
            }
    };
    if (map) {
        mount(base);
        const float x0 = float(cx - reach) * 4096, y0 = float(cy - reach) * 4096, side = float(2 * reach + 1) * 4096;
        constexpr int kN = 100;
        for (int j = kN / 2 - 1; j >= 0; --j) {
            const float y = y0 + (float(j) + 0.5f) * side / (kN / 2);
            std::printf("%7.0f ", y);
            for (int i = 0; i < kN; ++i) {
                const float x = x0 + (float(i) + 0.5f) * side / kN;
                float g, w;
                const bool has = base.ground(x, y, 1e6f, -1e6f, g), wet = base.water(x, y, w);
                std::putchar(!has ? ' ' : !wet || w < g ? (g - w > 250 && wet && w > -1e6f ? 'o' : '.') : w - g < 40 ? '-' : w - g < 90 ? '~' : '#');
            }
            std::printf("\n");
        }
        std::printf("x de %.0f a %.0f, %.0f por letra; o: a más de 250 sobre el agua\n", x0, x0 + side, side / kN);
        return 0;
    }
    if (who.empty() || !placed) return 2;
    mount(base);
    const uint16_t moveTo = opOf("MoveTo"), addPackage = opOf("AddScriptPackage");
    const Record* pack = esm.byEditorId("MQ07Stage90KidFollowPlayer");
    int bad = 0;
    for (uint32_t id : who) {
        // Su celda: solo para tener su modelo, su esqueleto y su ficha
        const Record* rr = esm.byFormId(id);
        std::vector<SubRecord> subs;
        std::vector<uint8_t> scratch;
        float home[3] = {0, 0, 0};
        if (!rr || !esm.subRecords(*rr, subs, scratch)) { std::printf("%08X: no está\n", id); ++bad; continue; }
        for (const SubRecord& s : subs) if (s.type == fourcc("DATA") && s.size >= 12) std::memcpy(home, s.data, 12);
        River view;
        view.cells.swap(base.cells);
        auto donor = std::make_unique<ExteriorCell>();
        if (!buildExteriorCell(esm, gd, ws, tex, cellCoord(home[0]), cellCoord(home[1]), true, *donor, &err)) { std::printf("%08X: sin celda\n", id); base.cells.swap(view.cells); ++bad; continue; }
        for (size_t i = 0; i < donor->scene.placements.size(); ++i) {
            Placement& p = donor->scene.placements[i];
            if (p.refId == id && p.actor) view.where[id] = {donor.get(), int(i)}, p.hidden = p.disabled = false;
            else p.hidden = p.disabled = true, p.actor = false, p.refId = 0;
        }
        donor->collision.build(donor->scene);
        for (size_t i = 0; i < donor->scene.placements.size(); ++i)
            if (!donor->scene.placements[i].actor) donor->collision.setEnabled(int(i), false);
        if (!view.where.count(id)) { std::printf("%08X: no está en su celda\n", id); base.cells.swap(view.cells); ++bad; continue; }
        {
            CharacterSystem character(esm);
            character.load(&err);
            CombatWorld combat(esm, gd);
            combat.seed(7);
            view.combat = &combat;
            combat.terrain = [&](float x, float y, float& z) { return view.terrain(x, y, z); };
            GameWorld world(esm, db, view);
            character.attachQuests(&db, &world.objectivesShown(), &world.objectivesDone());
            GameHooks h;
            h.actors = &character, h.character = &character, h.combat = &combat;
            world.setHooks(h);
            std::string named;
            for (int r = 0; r < 40 && named.empty(); ++r)
                for (int dy = -r; dy <= r && named.empty(); ++dy)
                    for (int dx = -r; dx <= r && named.empty(); ++dx)
                        if (std::max(std::abs(dx), std::abs(dy)) == r)
                            if (const Worldspace::CellInfo* n = ws.cell(cx + dx, cy + dy); n && n->cell) named = esm.editorId(*n->cell);
            world.cellReady(true);
            if (!world.newGame(named, "DialogueMegaton")) { std::printf("no se puede empezar\n"); return 1; }
            const auto ground = [&](float p[3]) { return view.ground(p[0], p[1], p[2] > 1e8f ? 1e6f : p[2] + 60, -1e6f, p[2]); };
            float a[3], b[3];
            std::memcpy(a, from, sizeof a), std::memcpy(b, to, sizeof b);
            ground(a), ground(b);
            world.setPlayerPos(a, 0);
            for (const auto& [k, c] : view.cells) world.exteriorCellShown(k.first, k.second);
            world.tick(0.1f);
            for (const auto& [k, c] : view.cells) {
                for (Placement& p : c->scene.placements) if (p.actor) p.hidden = p.disabled = true;  // solo él
                combat.addArea(&c->scene, &c->collision);
            }
            combat.addArea(&donor->scene, &donor->collision);
            world.exteriorCellShown(cellCoord(home[0]), cellCoord(home[1]));
            const auto call = [&](uint16_t op, uint32_t on, uint32_t form) {
                ScriptCall k;
                ScriptArg v;
                v.form = form, v.kind = ScriptArg::kForm;
                k.op = op, k.target = on, k.explicitTarget = true, k.args = {v};
                world.call(k);
            };
            call(opOf("Enable"), id, 0);
            call(moveTo, id, kHookPlayerRef);
            donor->scene.placements[size_t(view.where[id].second)].hidden = donor->scene.placements[size_t(view.where[id].second)].disabled = false;
            float t = 0;
            double worst = 0, sum = 0;
            int frames = 0;
            const float dt = 1.0f / 72;
            float feet[3];
            std::memcpy(feet, b, sizeof b);
            const auto step = [&] {
                PlayerCombatInput in;
                std::memcpy(in.feet, feet, sizeof feet), std::memcpy(in.eye, feet, sizeof feet);
                in.eye[2] += 112;
                combat.playerInput(in);
                combat.setAnimTime(t);
                world.setPlayerPos(feet, 0);
                character.restoreAV(kHookPlayerRef, av::Health, 1e9);
                const auto s = std::chrono::steady_clock::now();
                world.tick(dt);
                const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - s).count();
                worst = std::max(worst, ms), sum += ms, ++frames;
                character.tick(dt);
                if (world.menuOpen()) world.pressButton(0);
                character.closeMenu();
                t += dt;
            };
            const auto look = [&](const float p[3]) {
                Seen s;
                s.feet = p[2];
                float w;
                s.wet = view.water(p[0], p[1], w);
                s.water = s.wet ? w : -1e9f;
                if (!view.ground(p[0], p[1], p[2] + 30, -1e6f, s.bottom)) s.bottom = p[2];
                return s;
            };
            const auto shot = [&](const Combatant& c, const std::string& file) {
                PreviewCamera cam{};
                const float turn = c.yaw + 1.9f, away = 330 + c.height;
                cam.pos[0] = c.pos[0] + std::sin(turn) * away, cam.pos[1] = c.pos[1] + std::cos(turn) * away;
                float w = c.pos[2], g = c.pos[2];
                view.water(cam.pos[0], cam.pos[1], w), view.ground(cam.pos[0], cam.pos[1], 1e6f, -1e6f, g);
                cam.pos[2] = std::max({c.pos[2] + 110, w + 70, g + 60});
                cam.heading = std::atan2(c.pos[0] - cam.pos[0], c.pos[1] - cam.pos[1]);
                cam.pitch = -std::atan2(cam.pos[2] - c.pos[2] - c.height * 0.6f, away);
                cam.fovDeg = 75;
                CellScene all;
                exteriorDaylight(all);
                PreviewWater water;
                const auto add = [&](const CellScene& s, size_t only) {
                    const int tb = int(all.textures.size());
                    all.textures.insert(all.textures.end(), s.textures.begin(), s.textures.end());
                    std::map<int, int> done;
                    for (size_t i = 0; i < s.placements.size(); ++i) {
                        Placement p = s.placements[i];
                        if (p.hidden || (only != size_t(-1) && i != only)) continue;
                        if (only == size_t(-1) && std::hypot(p.center[0] - c.pos[0], p.center[1] - c.pos[1]) > p.radius + 5000) continue;
                        auto it = done.find(p.model);
                        if (it == done.end()) {
                            NifModel m = s.models[size_t(p.model)];
                            if (p.actor) {
                                const ActorRig& rig = s.rigs[size_t(s.modelRig[size_t(p.model)])];
                                std::vector<NifXform> pose;
                                if (!combat.actorPose(&s, int(i), pose)) rigWorld(rig, t, pose);
                                const std::pair<const std::vector<NifXform>*, const NifModel*> ctx{&pose, rig.skeleton.get()};
                                poseSkinnedShapes(m, [](const void* cx2, const std::string& bone, NifXform& x) {
                                    const auto& q = *static_cast<const std::pair<const std::vector<NifXform>*, const NifModel*>*>(cx2);
                                    const int n = q.second->findNode(bone);
                                    if (n < 0 || size_t(n) >= q.first->size()) return false;
                                    x = (*q.first)[size_t(n)];
                                    return true;
                                }, &ctx);
                            }
                            std::vector<int> st = s.shapeTexture[size_t(p.model)];
                            for (int& x : st) if (x >= 0) x += tb;
                            it = done.emplace(p.model, int(all.models.size())).first;
                            all.models.push_back(std::move(m));
                            all.modelKeys.push_back(s.modelKeys[size_t(p.model)]);
                            all.modelRig.push_back(-1);
                            all.shapeTexture.push_back(std::move(st));
                        }
                        p.model = it->second, p.lightCount = 0;
                        all.placements.push_back(p);
                    }
                };
                for (const auto& [k, x] : view.cells) {
                    add(x->scene, size_t(-1));
                    for (const WaterSurface& s : x->water) water.surfaces.push_back(s), water.waves.push_back(waterPattern());
                }
                add(donor->scene, size_t(view.where[id].second));
                std::vector<Image> im(all.textures.size());
                std::vector<uint8_t> buf;
                for (size_t i = 0; i < im.size(); ++i) if (gd.read(all.textures[i], buf)) decodeDds(buf.data(), buf.size(), im[i], 256);
                SkySystem sky;
                if (sky.open(esm, ws.formId(), &err)) {
                    sky.forceWeather(0, true), sky.setHour(12);
                    setPreviewSky(&sky.state()), water.time = t, setPreviewWater(&water);
                }
                renderPreview(all, im, cam, 960, 600, file);
                setPreviewWater(nullptr), setPreviewSky(nullptr);
            };
            for (int i = 0; i < 20; ++i) step();
            const Combatant* c = combat.combatant(id);
            if (!c || c->off) { std::printf("%08X: no ha llegado a la escena (%s, activado %d)\n", id, c ? "escondido" : "sin personaje", int(world.refEnabled(id))); ++bad; base.cells.swap(view.cells); continue; }
            if (follow) call(addPackage, id, pack ? pack->formId : 0);
            else combat.startCombat(id, kHookPlayerRef);
            int shots = 0, wetFrames = 0, onTop = 0, onBottom = 0, afloat = 0, n = 0;
            float deepest = 0, closest = 1e9f;
            std::vector<float> aboveBottom, belowWater;
            combat.log = [&](const std::string& s) { if (verbose && s.find("detección") == std::string::npos) std::printf("      %s\n", s.c_str()); };
            float nextLine = 0, nextShot = each;
            int rounds = c->rounds;
            const float high = c->height;
            std::printf("%08X %-26s alto %.0f, %s: ", id, c->edid.c_str(), high, follow ? "sigue al jugador" : "pelea");
            if (verbose) std::printf("\n");
            while (t < seconds) {
                if (back > 0 && t >= back) back = -1, std::memcpy(feet, a, sizeof a);
                step();
                c = combat.combatant(id);
                if (!c || c->state == Combatant::kDead) break;
                if (!follow && !combat.isInCombat(id)) combat.startCombat(id, kHookPlayerRef);
                shots += c->rounds < rounds, rounds = c->rounds;
                const Seen s = look(c->pos);
                const float deep = s.water - s.bottom, dist = std::hypot(c->pos[0] - feet[0], c->pos[1] - feet[1]);
                closest = std::min(closest, dist), ++n;
                deepest = std::max(deepest, s.water - s.feet);
                if (deep > 0.7f * high) {
                    ++wetFrames;
                    aboveBottom.push_back(s.feet - s.bottom), belowWater.push_back(s.water - s.feet);
                    onTop += s.feet > s.water - 10, onBottom += s.feet < s.bottom + 5, afloat += s.feet >= s.bottom + 5 && s.feet <= s.water - 10;
                }
                if (verbose && t >= nextLine) {
                    nextLine += 1;
                    std::printf("  %5.1f s (%.0f, %.0f) pies %.0f, agua %.0f, fondo %.0f (honda %.0f), a %.0f; estado %d, %s\n", t, c->pos[0], c->pos[1], s.feet, s.wet ? s.water : 0.0f,
                                s.bottom, std::max(0.0f, deep), dist, int(c->state), combat.nameOfClip(*c).c_str());
                }
                if (!photo.empty() && t >= nextShot) {
                    char at[32];
                    std::snprintf(at, sizeof at, "_%08X_%02d.png", id, int(t));
                    shot(*c, photo + at), nextShot += each;
                }
            }
            const float end = c ? std::hypot(c->pos[0] - feet[0], c->pos[1] - feet[1]) : -1;
            std::printf("en agua honda %.1f s (sobre el agua %.1f, por el fondo %.1f, a flote %.1f); pies a %.0f del fondo y %.0f bajo el agua; lo más hondo %.0f; "
                        "acaba a %.0f del jugador (mínimo %.0f), %d tiros; paso %.3f ms, peor %.1f\n",
                        wetFrames * dt, onTop * dt, onBottom * dt, afloat * dt, middle(aboveBottom), middle(belowWater), std::max(0.0f, deepest), end, closest, shots, sum / frames, worst);
            std::fflush(stdout);
        }
        base.cells.swap(view.cells);
    }
    return bad ? 1 : 0;
}
