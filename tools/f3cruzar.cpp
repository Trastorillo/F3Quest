// f3info cruzar <Data> <puerta> <x,y[,z]> [x,y ...] [opciones]
// El jugador anda por el exterior desde el primer punto, pasando por los demás, hasta la puerta con destino que se dice
// (EditorID o formID), la apunta, la activa y sale al otro lado. Con la partida de verdad (guiones, disparadores,
// paquetes), las animaciones de los activadores y las colisiones de las celdas de alrededor, como en las gafas.
//   --segundos N    tiempo máximo hasta llegar a la puerta (60)
//   --vuelta        después espera, y vuelve a cruzar por la puerta del otro lado
//   --lejos x,y     con --vuelta: después se va andando a ese punto (se descargan las celdas de la puerta, como en las
//                   gafas), vuelve por donde se fue y cruza otra vez
//   --descarga N   a más de N celdas se descargan (3)
//   --tarda N       las celdas tardan N segundos en llegar al cambiar de mundo (el hilo de carga de las gafas; 3)
//   --adelantada x,y  no anda hasta la puerta: va en línea recta del primer punto al segundo, y las celdas se piden desde
//                   su sitio más x,y (el centro de la zona de juego, con la cabeza a un lado). Al final todo lo activado
//                   de las celdas montadas tiene que verse; con --png, <base>_final.png
//   --antes         sin que la colisión siga a las animaciones de PlayGroup (como estaba)
//   --png base      capturas: <base>_llegada.png, <base>_puerta.png y <base>_dentro.png
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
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
#include "world/actor.h"
#include "world/cell.h"
#include "world/character.h"
#include "world/collision.h"
#include "world/door_anim.h"
#include "world/exterior.h"
#include "world/game_world.h"
#include "world/hooks.h"

using namespace f3;

namespace {

std::string formName(const EsmFile& esm, uint32_t id) {
    char b[16];
    std::snprintf(b, sizeof b, "%08X", id);
    const Record* r = esm.byFormId(id);
    std::string e = r ? esm.editorId(*r) : "";
    return e.empty() ? b : e + " [" + b + "]";
}

// Lo que hacen las gafas con el exterior (ExteriorView), sin pintar: celdas alrededor, animaciones y choques
class Outside : public GameView {
public:
    struct Cell {
        std::unique_ptr<ExteriorCell> data;
        DoorAnimator doors;
        bool shown = false;
    };
    Outside(const EsmFile& esm, const GameData& gd) : esm_(esm), gd_(gd), tex_(esm, gd) {}
    GameWorld* world = nullptr;
    float t = 0, late = 3, readyAt = 0;
    int unloadAt = 3;    // a más celdas que estas se descargan
    int radius = 1;      // celdas montadas alrededor
    float lead[2] = {0, 0};  // desde dónde se piden, respecto al jugador
    bool follow = true;  // la colisión sigue a PlayGroup
    uint32_t space = 0;
    std::shared_ptr<Worldspace> ws;
    std::map<std::pair<int, int>, Cell> cells;
    float pos[3] = {0, 0, 0}, yaw = 0, velZ = 0;
    std::string inside;  // celda interior a la que ha ido

    void log(const std::string& s) override { std::printf("[%6.2f] %s\n", t, s.c_str()); }
    float speak(const SpeechLine& l) override {
        std::printf("[%6.2f]   habla %s\n", t, l.speakerName.c_str());
        return -1;
    }
    void movePlayer(uint32_t cell, const std::string& edid, const float p[3], float y) override {
        std::memcpy(pos, p, sizeof pos);
        yaw = y;
        velZ = 0;
        const Record* c = esm_.byFormId(cell);
        const uint32_t w = c ? esm_.worldOf(*c) : 0;
        std::printf("[%6.2f]   jugador -> %s %s (%.0f, %.0f, %.0f) giro %.0f\n", t, w ? formName(esm_, w).c_str() : "interior",
                    edid.c_str(), p[0], p[1], p[2], y * 57.2958f);
        inside = w ? "" : edid;
        if (w) enter(w);
    }
    void enableRef(uint32_t ref, bool on) override {
        int pi;
        if (Cell* c = find(ref, pi)) {
            Placement& p = c->data->scene.placements[size_t(pi)];
            p.hidden = p.disabled = !on;
            if (p.actor) c->data->collision.setActors(c->data->scene);
            else c->data->collision.setEnabled(pi, on);
        }
    }
    void moveRef(uint32_t ref, const float to[3], const float rot[3]) override {
        int pi;
        if (Cell* c = find(ref, pi)) {
            movePlacement(c->data->scene.placements[size_t(pi)], to, rot);
            c->data->collision.setActors(c->data->scene);
        }
    }
    float animGroup(uint32_t ref, int group, float since) override {
        int pi;
        Cell* c = find(ref, pi);
        const float d = c ? c->doors.playGroup(c->data->scene, pi, group, since) : -1.0f;
        const char* n = DoorAnimator::groupName(group);
        std::printf("[%6.2f]   PlayGroup %s %s: %s (%.2f s)\n", t, formName(esm_, ref).c_str(), n ? n : "?",
                    c ? "montado" : "SIN MONTAR", d);
        return d;
    }

    void enter(uint32_t w) {
        cells.clear();
        space = w;
        ws = std::make_shared<Worldspace>();
        std::string err;
        if (!ws->open(esm_, w, &err)) std::printf("mundo %08X: %s\n", w, err.c_str());
        readyAt = t + late;
    }
    // Las celdas de alrededor de la del jugador (las que chocan en las gafas: la suya y sus 8 vecinas)
    void stream() {
        if (!ws || t < readyAt) return;
        const int cx = cellCoord(pos[0] + lead[0]), cy = cellCoord(pos[1] + lead[1]);
        // Fuera las que quedan lejos (en las gafas, a más de kObjectRadius + 1)
        for (auto it = cells.begin(); it != cells.end();)
            it = std::max(std::abs(it->first.first - cx), std::abs(it->first.second - cy)) > unloadAt ? cells.erase(it) : std::next(it);
        for (int dy = -radius; dy <= radius; ++dy)
            for (int dx = -radius; dx <= radius; ++dx) {
                Cell& c = cells[{cx + dx, cy + dy}];
                if (c.data || c.shown) continue;
                c.shown = true;
                auto d = std::make_unique<ExteriorCell>();
                std::string err;
                if (!buildExteriorCell(esm_, gd_, *ws, tex_, cx + dx, cy + dy, true, *d, &err)) continue;
                d->collision.build(d->scene);
                placeActorsOnGround(d->scene, d->collision);
                if (d->terrainPlacement >= 0) d->collision.setEnabled(d->terrainPlacement, false);
                c.data = std::move(d);
                std::printf("[%6.2f]   celda %d,%d montada\n", t, cx + dx, cy + dy);
                world->exteriorCellShown(cx + dx, cy + dy);
            }
    }
    // Lo que la partida tiene activado y en su sitio, y la vista no enseña
    size_t missing(size_t& total) const {
        size_t n = 0;
        for (const auto& [k, c] : cells) {
            if (!c.data) continue;
            size_t here = 0;
            for (const Placement& p : c.data->scene.placements) {
                if (!p.refId || p.actor || p.look > 0 || !world->enabled(p.refId)) continue;
                ++total;
                here += p.disabled;
            }
            if (here) std::printf("  celda %d,%d: %zu objetos escondidos\n", k.first, k.second, here);
            n += here;
        }
        return n;
    }
    bool ready() const {
        auto it = cells.find({cellCoord(pos[0]), cellCoord(pos[1])});
        return it != cells.end() && it->second.data;
    }
    void animate(float dt) {
        for (auto& [k, c] : cells)
            if (c.data) c.doors.update(c.data->scene, dt, follow ? &c.data->collision : nullptr);
    }
    bool terrain(float x, float y, float& h) const {
        auto it = cells.find({cellCoord(x), cellCoord(y)});
        if (it == cells.end() || !it->second.data || !it->second.data->hasLand) return false;
        h = it->second.data->terrain.heightAt(x, y);
        return true;
    }
    bool ground(float x, float y, float top, float bottom, float& z) const {
        bool any = false;
        float best = bottom, h;
        for (const auto& [k, c] : cells)
            if (c.data && c.data->collision.groundHeight(x, y, top, best, h) && h >= best) best = h, any = true;
        if (terrain(x, y, h) && h <= top && h >= best) best = h, any = true;
        if (any) z = best;
        return any;
    }
    // Como ExteriorView::move, sin saltos ni el desatasco (aquí interesa saber si se atasca)
    bool walk(float dx, float dy, float dt) {
        const float step = velZ == 0 ? 56.0f : CollisionWorld::kStepHeight, z0 = pos[2];
        const int n = std::max(1, int(std::ceil(std::hypot(dx, dy) / (CollisionWorld::kRadius * 0.5f))));
        for (int i = 0; i < n; ++i) {
            pos[0] += dx / float(n);
            pos[1] += dy / float(n);
            for (const auto& [k, c] : cells)
                if (c.data) c.data->collision.pushOut(pos);
        }
        float g;
        const bool has = ground(pos[0], pos[1], z0 + step, z0 - 4096, g);
        if (has && (g >= z0 - 2 || (velZ == 0 && z0 - g < CollisionWorld::kStepHeight * 2))) {
            pos[2] = g;
            velZ = 0;
            return true;
        }
        velZ -= CollisionWorld::kGravity * dt;
        pos[2] = z0 + velZ * dt;
        if (has && pos[2] <= g) pos[2] = g, velZ = 0;
        return velZ == 0;
    }
    // Qué hay a la altura del pecho en una dirección
    std::string ahead(float dx, float dy, float dist) const {
        const float o[3] = {pos[0], pos[1], pos[2] + 70}, l = std::hypot(dx, dy), dir[3] = {dx / l, dy / l, 0};
        CollisionWorld::RayHit best;
        best.t = dist;
        uint32_t what = 0;
        for (const auto& [k, c] : cells) {
            CollisionWorld::RayHit h;
            if (c.data && c.data->collision.raycast(o, dir, best.t, h)) best = h, what = c.data->scene.placements[size_t(h.placement)].baseId;
        }
        if (!what) return "nada delante";
        char b[32];
        std::snprintf(b, sizeof b, " a %.0f", best.t);
        return formName(esm_, what) + b;
    }
    const Door* aimed() const {
        const Door* best = nullptr;
        float bestCos = std::cos(0.6f);
        for (const auto& [k, c] : cells) {
            if (!c.data) continue;
            for (const Door& d : c.data->scene.doors) {
                const float* p = d.placement >= 0 ? c.data->scene.placements[size_t(d.placement)].center : d.pos;
                const float vx = p[0] - pos[0], vy = p[1] - pos[1], vz = p[2] - pos[2], dist = std::hypot(vx, vy);
                if (dist > 160 || vz < -100 || vz > 250) continue;
                const float cs = dist < 1 ? 1 : (vx * std::sin(yaw) + vy * std::cos(yaw)) / dist;
                if (cs > bestCos) bestCos = cs, best = &d;
            }
        }
        return best;
    }
    Cell* find(uint32_t ref, int& pi) {
        for (auto& [k, c] : cells) {
            if (!c.data) continue;
            for (size_t i = 0; i < c.data->scene.placements.size(); ++i)
                if (c.data->scene.placements[i].refId == ref) return pi = int(i), &c;
        }
        return nullptr;
    }
    // Captura desde los ojos, con las formas movidas por las animaciones
    void shot(const std::string& file, float heading, float pitch) {
        CellScene all;
        exteriorDaylight(all);
        for (auto& [k, c] : cells) {
            if (!c.data) continue;
            const CellScene& s = c.data->scene;
            const int tb = int(all.textures.size());
            all.textures.insert(all.textures.end(), s.textures.begin(), s.textures.end());
            std::map<int, int> done;
            for (size_t i = 0; i < s.placements.size(); ++i) {
                Placement p = s.placements[i];
                if (p.hidden) continue;
                const auto* d = c.doors.shapeDeltas(int(i));
                auto it = done.find(p.model);
                if (d || it == done.end()) {
                    NifModel m = s.models[size_t(p.model)];
                    for (size_t k2 = 0; d && k2 < m.shapes.size() && k2 < d->size(); ++k2) {
                        std::vector<float>& v = m.shapes[k2].positions;
                        for (size_t j = 0; j + 2 < v.size(); j += 3) { float q[3]; (*d)[k2].apply(&v[j], q); std::memcpy(&v[j], q, 12); }
                    }
                    std::vector<int> st = s.shapeTexture[size_t(p.model)];
                    for (int& x : st) if (x >= 0) x += tb;
                    if (!d) done[p.model] = int(all.models.size());
                    all.models.push_back(std::move(m));
                    all.modelKeys.push_back(s.modelKeys[size_t(p.model)]);
                    all.modelRig.push_back(-1);
                    all.shapeTexture.push_back(std::move(st));
                    p.model = int(all.models.size()) - 1;
                } else p.model = it->second;
                p.lightCount = 0;
                all.placements.push_back(p);
            }
        }
        std::vector<Image> im(all.textures.size());
        std::vector<uint8_t> buf;
        for (size_t i = 0; i < im.size(); ++i)
            if (gd_.read(all.textures[i], buf)) decodeDds(buf.data(), buf.size(), im[i], 512);
        PreviewCamera cam{};
        std::memcpy(cam.pos, pos, sizeof pos);
        cam.pos[2] += 112;
        cam.heading = heading;
        cam.pitch = pitch;
        cam.fovDeg = 90;
        std::printf("%s %s\n", file.c_str(), renderPreview(all, im, cam, 1280, 720, file) ? "escrita" : "NO SE PUDO");
    }

private:
    const EsmFile& esm_;
    const GameData& gd_;
    LandTextures tex_;
};

}  // namespace

int cruzarCommand(int argc, char** argv) {
    if (argc < 5) return 2;
    std::setvbuf(stdout, nullptr, _IOFBF, 1 << 16);
    std::string err, dir = argv[2], png;
    std::vector<std::array<float, 3>> path;
    float limit = 60, late = 3;
    bool back = false, before = false, leave = false, ahead = false;
    float lead[2] = {0, 0};
    float far[2] = {0, 0};
    int unloadAt = 3;
    for (int i = 4; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--segundos" && i + 1 < argc) limit = float(std::atof(argv[++i]));
        else if (a == "--tarda" && i + 1 < argc) late = float(std::atof(argv[++i]));
        else if (a == "--png" && i + 1 < argc) png = argv[++i];
        else if (a == "--lejos" && i + 1 < argc) leave = std::sscanf(argv[++i], "%f,%f", far, far + 1) == 2;
        else if (a == "--descarga" && i + 1 < argc) unloadAt = std::atoi(argv[++i]);
        else if (a == "--adelantada" && i + 1 < argc) ahead = std::sscanf(argv[++i], "%f,%f", lead, lead + 1) == 2;
        else if (a == "--vuelta") back = true;
        else if (a == "--antes") before = true;
        else {
            std::array<float, 3> p{0, 0, 1e30f};
            if (std::sscanf(a.c_str(), "%f,%f,%f", &p[0], &p[1], &p[2]) < 2) return 2;
            path.push_back(p);
        }
    }
    if (path.empty()) return 2;
    EsmFile esm;
    if (!loadGame(esm, dir, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
    GameData gd;
    for (const std::string& pl : esm.plugins())
        for (const std::string& n : pluginArchives(pl)) {
            auto a = std::make_unique<BsaArchive>();
            if (a->open(dir + "/" + n, &err)) gd.addArchive(std::move(a));
        }
    const Record* dr = esm.byEditorId(argv[3]);
    if (!dr) dr = esm.byFormId(uint32_t(std::strtoul(argv[3], nullptr, 16)));
    const uint32_t w = dr ? esm.worldOf(*esm.cellOf(*dr)) : 0;
    if (!w) { std::fprintf(stderr, "la puerta no está en un exterior\n"); return 1; }
    QuestDb db;
    db.load(esm);
    Outside view(esm, gd);
    view.follow = !before;
    view.late = late;
    view.unloadAt = std::max(1, unloadAt);
    CharacterSystem character(esm);
    if (!character.load(&err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
    GameWorld world(esm, db, view);
    view.world = &world;
    GameHooks h;
    h.actors = &character;
    h.character = &character;
    world.setHooks(h);
    // Empieza en la celda del exterior donde cae el primer punto
    view.enter(w);
    view.readyAt = 0;
    const Worldspace::CellInfo* ci = view.ws->cell(cellCoord(path[0][0]), cellCoord(path[0][1]));
    if (!ci || !ci->cell) { std::fprintf(stderr, "no hay celda en el primer punto\n"); return 1; }
    std::memcpy(view.pos, path[0].data(), sizeof view.pos);
    if (path[0][2] > 1e29f) view.pos[2] = 0;
    world.cellReady(true);
    // newGame quiere una celda con nombre: la de la puerta. Después el jugador va al primer punto
    float dp[3] = {0, 0, 0};
    world.refPos(dr->formId, dp);
    const Worldspace::CellInfo* di = view.ws->cell(cellCoord(dp[0]), cellCoord(dp[1]));
    const std::string named = di && di->cell ? esm.editorId(*di->cell) : "";
    if (!world.newGame(named, "DialogueMegaton")) return 1;
    world.setPlayerPos(view.pos, 0);
    if (ahead && path.size() > 1) {
        view.radius = 2;
        view.lead[0] = lead[0], view.lead[1] = lead[1];
        for (int i = 0; i <= 400; ++i, view.t += 1.0f / 36) {
            for (int k = 0; k < 2; ++k) view.pos[k] = path[0][size_t(k)] + (path[1][size_t(k)] - path[0][size_t(k)]) * float(i) / 400;
            view.pos[2] = path[1][2] > 1e29f ? 0 : path[1][2];
            view.stream();
            world.cellReady(true);
            world.setPlayerPos(view.pos, 0);
            world.tick(1.0f / 36);
        }
        size_t total = 0;
        const size_t gone = view.missing(total);
        if (!png.empty()) view.shot(png + "_final.png", std::atan2(-3009 - view.pos[0], -23900 - view.pos[1]), 0);
        std::printf("RESULTADO: %zu de %zu objetos escondidos%s\n", gone, total, gone || !total ? "  MAL" : "");
        return gone || !total ? 1 : 0;
    }
    view.stream();
    float g;
    if (view.ground(view.pos[0], view.pos[1], path[0][2] > 1e29f ? 1e6f : path[0][2] + 60, -1e6f, g)) view.pos[2] = g;
    std::printf("empieza en (%.0f, %.0f, %.0f)\n", view.pos[0], view.pos[1], view.pos[2]);

    const float dt = 1.0f / 36, speed = 140;
    float stuck = 0;
    // Anda hasta cruzar esa puerta; false si no llega
    auto go = [&](uint32_t door, std::vector<std::array<float, 3>> pts, float seconds, const std::string& shotName) {
        float to[3];
        world.refPos(door, to);
        pts.push_back({to[0], to[1], to[2]});
        size_t at = 0;
        const float end = view.t + seconds;
        const uint32_t from = view.space;
        float say = view.t;
        stuck = 0;
        for (; view.t < end; view.t += dt) {
            view.stream();
            const bool ready = view.ready();
            world.cellReady(ready);
            world.setPlayerPos(view.pos, view.yaw);
            world.tick(dt);
            character.tick(dt);
            if (world.menuOpen()) world.pressButton(0);
            view.animate(dt);
            if (!ready) continue;
            float dx = pts[at][0] - view.pos[0], dy = pts[at][1] - view.pos[1], d = std::hypot(dx, dy);
            if (d < 25 && at + 1 < pts.size()) { ++at; continue; }
            view.yaw = std::atan2(dx, dy);
            if (const Door* a = view.aimed(); a && a->refId == door) {
                std::printf("[%6.2f] apunta a %s '%s' desde (%.0f, %.0f, %.0f), a %.0f\n", view.t, formName(esm, door).c_str(),
                            a->name.c_str(), view.pos[0], view.pos[1], view.pos[2], std::hypot(to[0] - view.pos[0], to[1] - view.pos[1]));
                if (!shotName.empty()) view.shot(shotName, view.yaw, 0);
                const bool ok = world.useTeleportDoor(door);
                std::printf("[%6.2f] activa la puerta: %s\n", view.t, ok ? "cruza" : "NO CRUZA");
                return ok && (view.space != from || !view.inside.empty());
            }
            float was[2] = {view.pos[0], view.pos[1]};
            if (d > 2) view.walk(dx / d * std::min(d, speed * dt), dy / d * std::min(d, speed * dt), dt);
            else view.walk(0, 0, dt);
            const float moved = std::hypot(view.pos[0] - was[0], view.pos[1] - was[1]);
            stuck = moved < speed * dt * 0.1f ? stuck + dt : 0;
            if (view.t >= say) {
                std::printf("[%6.2f]   en (%.0f, %.0f, %.0f), a %.0f de la puerta; %s\n", view.t, view.pos[0], view.pos[1], view.pos[2],
                            std::hypot(to[0] - view.pos[0], to[1] - view.pos[1]), view.ahead(dx, dy, 400).c_str());
                say = view.t + 2;
            }
        }
        std::printf("NO LLEGA: en (%.0f, %.0f, %.0f), a %.0f de la puerta, parado %.1f s; delante: %s\n", view.pos[0], view.pos[1], view.pos[2],
                    std::hypot(to[0] - view.pos[0], to[1] - view.pos[1]), stuck,
                    view.ahead(to[0] - view.pos[0], to[1] - view.pos[1], 400).c_str());
        if (!shotName.empty()) view.shot(shotName, view.yaw, 0);
        return false;
    };
    auto arrive = [&](const char* what) {
        // Espera a que lleguen las celdas y cae al suelo, sin moverse
        const float z = view.pos[2], x = view.pos[0], y = view.pos[1];
        for (float end = view.t + late + 3; view.t < end; view.t += dt) {
            view.stream();
            world.cellReady(view.ready());
            world.setPlayerPos(view.pos, view.yaw);
            world.tick(dt);
            character.tick(dt);
            view.animate(dt);
            if (view.ready()) view.walk(0, 0, dt);
        }
        const float off = std::hypot(view.pos[0] - x, view.pos[1] - y);
        std::printf("%s: %s, de pie a %+.0f del punto de la puerta, desplazado %.0f; delante: %s\n", what,
                    view.velZ == 0 && std::fabs(view.pos[2] - z) < 128 ? "bien" : "MAL", view.pos[2] - z, off,
                    view.ahead(std::sin(view.yaw), std::cos(view.yaw), 400).c_str());
        return view.velZ == 0 && std::fabs(view.pos[2] - z) < 128;
    };
    int fails = 0;
    if (!png.empty()) view.shot(png + "_llegada.png", std::atan2(-3008 - view.pos[0], -21976 - view.pos[1]), 0);
    const uint32_t door = dr->formId;
    std::vector<std::array<float, 3>> rest(path.begin() + 1, path.end());
    if (!go(door, rest, limit, png.empty() ? "" : png + "_puerta.png")) return std::printf("RESULTADO: no se entra\n"), 1;
    if (!view.inside.empty()) return std::printf("RESULTADO: cruza a %s\n", view.inside.c_str()), 0;
    fails += !arrive("al otro lado");
    if (!png.empty()) view.shot(png + "_dentro.png", view.yaw, 0);
    if (back) {
        uint32_t other = 0;
        for (const auto& [k, c] : view.cells)
            if (c.data)
                for (const Door& d : c.data->scene.doors)
                    if (d.destRef == door) other = d.refId;
        // Se aparta un poco y vuelve a por la puerta
        const float a = view.yaw;
        for (int i = 0; i < 36; ++i) view.walk(std::sin(a) * speed * dt, std::cos(a) * speed * dt, dt);
        if (!other || !go(other, {}, limit, "")) return std::printf("RESULTADO: se entra, pero no se sale\n"), 1;
        fails += !arrive("de vuelta");
        // Y se puede seguir andando hacia fuera por donde se vino
        const float x = view.pos[0], y = view.pos[1];
        std::array<float, 3> to = path.size() > 1 ? path[path.size() - 2] : path[0];
        for (int i = 0; i < int(4 / dt); ++i, view.t += dt) {
            world.setPlayerPos(view.pos, view.yaw);
            world.tick(dt);
            view.animate(dt);
            const float dx = to[0] - view.pos[0], dy = to[1] - view.pos[1], d = std::max(1.0f, std::hypot(dx, dy));
            view.walk(dx / d * speed * dt, dy / d * speed * dt, dt);
        }
        const float gone = std::hypot(view.pos[0] - x, view.pos[1] - y);
        std::printf("de vuelta, anda %.0f unidades hacia fuera en 4 s%s\n", gone, gone > 300 ? "" : "  ATASCADO");
        fails += gone <= 300;
        if (leave) {
            // Anda en línea recta hasta el punto lejano y vuelve por su rastro al sitio del que salió
            std::vector<std::array<float, 2>> trail{{view.pos[0], view.pos[1]}};
            const float home[2] = {view.pos[0], view.pos[1]};
            auto walkTo = [&](const float to2[2], float seconds) {
                float still = 0, turn = 0, turnUntil = 0;  // si se para contra algo, lo rodea: a un lado y luego al otro
                for (const float end = view.t + seconds; view.t < end; view.t += dt) {
                    view.stream();
                    world.cellReady(view.ready());
                    world.setPlayerPos(view.pos, view.yaw);
                    world.tick(dt);
                    character.tick(dt);
                    view.animate(dt);
                    if (!view.ready()) continue;
                    const float dx = to2[0] - view.pos[0], dy = to2[1] - view.pos[1], d = std::hypot(dx, dy);
                    if (d < 100) return true;
                    view.yaw = std::atan2(dx, dy) + (view.t < turnUntil ? turn : 0);
                    const float was[2] = {view.pos[0], view.pos[1]}, step = speed * 3 * dt;
                    view.walk(std::sin(view.yaw) * step, std::cos(view.yaw) * step, dt);
                    if (std::hypot(view.pos[0] - trail.back()[0], view.pos[1] - trail.back()[1]) > 150)
                        trail.push_back({view.pos[0], view.pos[1]});
                    still = std::hypot(view.pos[0] - was[0], view.pos[1] - was[1]) < step * 0.3f ? still + dt : 0;
                    if (still > 0.5f) still = 0, turn = turn > 0 ? -1.6f : 1.6f, turnUntil = view.t + 3;
                }
                return false;
            };
            float gate[3];
            world.refPos(door, gate);
            const bool away = walkTo(far, 200);
            const bool gone2 = view.cells.count({cellCoord(gate[0]), cellCoord(gate[1])}) == 0;
            std::printf("lejos: %s en (%.0f, %.0f, %.0f); la celda de la puerta %s\n", away ? "llega" : "NO LLEGA", view.pos[0],
                        view.pos[1], view.pos[2], gone2 ? "se ha descargado" : "SIGUE MONTADA");
            const std::vector<std::array<float, 2>> way(trail.rbegin(), trail.rend());
            bool home2;
            for (const auto& p : way) walkTo(p.data(), 8);  // si uno no sale (un salto que solo se baja), al siguiente
            home2 = walkTo(home, 60);
            std::printf("vuelve: %s en (%.0f, %.0f, %.0f)\n", home2 ? "llega" : "NO LLEGA", view.pos[0], view.pos[1], view.pos[2]);
            fails += !away + !gone2 + !home2;
            if (!go(door, {}, limit, png.empty() ? "" : png + "_otravez.png"))
                return std::printf("RESULTADO: al volver de lejos no se entra\n"), 1;
            fails += !arrive("otra vez dentro");
        }
    }
    std::printf("RESULTADO: %s\n", fails ? "con fallos" : back ? "se entra y se sale" : "se entra");
    return fails ? 1 : 0;
}
