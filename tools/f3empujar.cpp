// f3info empujar <Data> ...: lo suelto que el jugador aparta al andar contra ello (LooseObjects::walk)
//   <celda> [--ver] [--solo REF]   cada cosa suelta que le corta el paso, andando contra ella desde cuatro lados: que se aparte, que
//                            acabe apoyada en el suelo y choque donde ha quedado, y que nunca lo deje encerrado
//   --calle x,y [--mundo W]  lo mismo en esa celda del exterior, con sus vecinas
//   --pesos     cuánto pesa lo que tiene un cuerpo que se mueve, por tipo de objeto, y lo más pesado
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "data/bsa.h"
#include "data/esm.h"
#include "data/game_files.h"
#include "data/nif.h"
#include "world/cell.h"
#include "world/collision.h"
#include "world/exterior.h"
#include "world/exterior_walk.h"
#include "world/loose.h"

using namespace f3;
bool openGameData(const EsmFile& esm, const std::string& dir, GameData& gd, std::string* err);

namespace {
std::string typeName(uint32_t t) { return std::string(reinterpret_cast<const char*>(&t), 4); }

int weights(const EsmFile& esm, const GameData& gd) {
    struct Base { uint32_t type = 0; std::string path; int uses = 0; };
    std::map<uint32_t, Base> bases;
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch, raw;
    for (const Record& r : esm.records()) {
        if (r.type == fourcc("REFR") || r.type == fourcc("ACHR") || r.type == fourcc("ACRE") || r.type == fourcc("LAND") || r.type == fourcc("NAVM") || !esm.subRecords(r, subs, scratch)) continue;
        for (const SubRecord& s : subs)
            if (s.type == fourcc("MODL") && s.size > 4) {
                bases[r.formId] = {r.type, "meshes\\" + BsaArchive::normalize(std::string(reinterpret_cast<const char*>(s.data), strnlen(reinterpret_cast<const char*>(s.data), s.size)))};
                break;
            }
    }
    for (const Record& r : esm.records()) {
        if (r.type != fourcc("REFR") || !esm.subRecords(r, subs, scratch)) continue;
        for (const SubRecord& s : subs)
            if (uint32_t b; s.type == fourcc("NAME") && s.size >= 4) {
                std::memcpy(&b, s.data, 4);
                if (auto it = bases.find(b); it != bases.end()) ++it->second.uses;
                break;
            }
    }
    struct Kind { std::vector<float> w; std::map<std::string, std::pair<float, int>> models; };
    std::map<uint32_t, Kind> kinds;
    std::map<std::string, float> mass;
    for (const auto& [id, b] : bases) {
        if (!b.uses) continue;
        auto [it, first] = mass.try_emplace(b.path, 0.0f);
        if (first && gd.read(b.path, raw)) it->second = nifLooseMass(raw.data(), raw.size());
        if (!(it->second > 0)) continue;
        Kind& k = kinds[b.type];
        for (int i = 0; i < b.uses; ++i) k.w.push_back(it->second);
        auto& m = k.models[b.path];
        m.first = it->second, m.second += b.uses;
    }
    for (auto& [type, k] : kinds) {
        std::sort(k.w.begin(), k.w.end());
        auto at = [&](float q) { return k.w[std::min(k.w.size() - 1, size_t(q * float(k.w.size())))]; };
        std::printf("%s: %zu colocados, %zu modelos; masa mediana %.1f, 90%% %.1f, 99%% %.1f, máxima %.1f\n", typeName(type).c_str(), k.w.size(), k.models.size(), at(0.5f), at(0.9f), at(0.99f), k.w.back());
        std::vector<std::pair<float, std::string>> top;
        for (const auto& [path, m] : k.models) top.push_back({m.first, path});
        std::sort(top.rbegin(), top.rend());
        for (size_t i = 0; i < std::min<size_t>(top.size(), type == fourcc("MSTT") ? 200 : 12); ++i) std::printf("    %8.1f  %4d  %s\n", top[i].first, k.models[top[i].second].second, top[i].second.c_str());
    }
    return 0;
}

// Un interior, o una celda de la calle con sus vecinas
struct Place {
    CellScene room;
    CollisionWorld roomWalls;
    std::map<std::pair<int, int>, std::unique_ptr<ExteriorCell>> cells;
    std::vector<std::pair<CellScene*, CollisionWorld*>> parts;  // la primera, la que se prueba
    ExteriorWalk walk;
    LooseObjects loose;
    const EsmFile* esm = nullptr;
    bool show = false;

    std::pair<int, int> find(uint32_t ref) const {
        for (size_t k = 0; k < parts.size(); ++k)
            for (size_t i = 0; i < parts[k].first->placements.size(); ++i)
                if (parts[k].first->placements[i].refId == ref) return {int(k), int(i)};
        return {-1, -1};
    }
    bool ground(float x, float y, float top, float bottom, float& z) const {
        return cells.empty() ? roomWalls.groundHeight(x, y, top, bottom, z) : walk.ground(x, y, top, bottom, z);
    }
    void step(float p[3], float dx, float dy, float& vz, float dt, bool push) {
        const float was[3] = {p[0], p[1], p[2]};
        if (cells.empty()) roomWalls.move(p, dx, dy, vz, dt);
        else walk.move(p, dx, dy, vz, dt);
        if (push) loose.walk(dt, was, p, dx, dy), loose.update(dt, LooseObjects::Hand(), -1e9f);
    }
    // Como GameWorld::pushable
    bool pushable(uint32_t ref) const {
        const auto [k, i] = find(ref);
        const Record* b = k < 0 ? nullptr : esm->byFormId(parts[size_t(k)].first->placements[size_t(i)].baseId);
        if (!b) return false;
        for (const char* t : {"MSTT", "ACTI", "MISC", "ALCH", "BOOK", "WEAP", "AMMO", "ARMO", "NOTE", "KEYM", "INGR"})
            if (typeName(b->type) == t) return true;
        return false;
    }
    void connect() {
        loose.place = [this](uint32_t ref, const NifModel*& model, const float*& m) {
            const auto [k, i] = find(ref);
            if (k < 0) return false;
            const Placement& p = parts[size_t(k)].first->placements[size_t(i)];
            if (p.hidden || p.actor || p.model < 0) return false;
            model = &parts[size_t(k)].first->models[size_t(p.model)], m = p.m;
            return true;
        };
        loose.move = [this](uint32_t ref, const float pos[3], const float rot[3]) { const auto [k, i] = find(ref); movePlacement(parts[size_t(k)].first->placements[size_t(i)], pos, rot); };
        loose.onRest = [this](uint32_t ref, const float pos[3], const float*) { if (show) std::printf("    %08X se para en (%.0f, %.0f, %.0f)\n", ref, pos[0], pos[1], pos[2]); };
        loose.unsolid = [this](uint32_t ref) { if (show) std::printf("    empuja %08X\n", ref); const auto [k, i] = find(ref); parts[size_t(k)].second->setEnabled(i, false); };
        loose.gather = [this](const float lo[3], const float hi[3], std::vector<CollisionTri>& out) { for (auto& p : parts) p.second->trianglesIn(lo, hi, out); };
        loose.touching = [this](const float pos[3], float reach, std::vector<uint32_t>& out) {
            std::vector<int> at;
            for (auto& p : parts) {
                p.second->looseNear(pos, reach, at);
                for (int i : at) out.push_back(p.first->placements[size_t(i)].refId);
            }
        };
        loose.pushable = [this](uint32_t ref) { return pushable(ref); };
        loose.solid = [this](uint32_t ref, const float player[3], float room) { const auto [k, i] = find(ref); return parts[size_t(k)].second->settle(*parts[size_t(k)].first, i, player, room); };
    }
};

int walkInto(const EsmFile& esm, const GameData& gd, int argc, char** argv) {
    std::string err, world = "Wasteland";
    bool show = false;
    int cx = 0, cy = 0, street = 0;
    uint32_t only = 0;
    for (int i = 3; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--ver") show = true;
        else if (a == "--solo" && i + 1 < argc) only = uint32_t(std::strtoul(argv[++i], nullptr, 16)), show = true;
        else if (a == "--mundo" && i + 1 < argc) world = argv[++i];
        else if (a == "--calle" && i + 1 < argc) street = std::sscanf(argv[++i], "%d,%d", &cx, &cy) == 2;
    }
    Place at;
    at.esm = &esm;
    at.show = show;
    Worldspace ws;
    if (street) {
        if (!ws.open(esm, world, &err)) return std::printf("%s\n", err.c_str()), 1;
        LandTextures tex(esm, gd);
        for (const auto& [dx, dy] : std::vector<std::pair<int, int>>{{0, 0}, {-1, -1}, {0, -1}, {1, -1}, {-1, 0}, {1, 0}, {-1, 1}, {0, 1}, {1, 1}}) {
            auto c = std::make_unique<ExteriorCell>();
            if (!buildExteriorCell(esm, gd, ws, tex, cx + dx, cy + dy, true, *c, &err)) continue;
            c->collision.build(c->scene);
            at.parts.push_back({&c->scene, &c->collision});
            at.walk.near.push_back({&c->collision});
            if (!at.walk.own) at.walk.own = &c->collision;
            at.cells[{cx + dx, cy + dy}] = std::move(c);
        }
        at.walk.terrain = [](float, float, float&) { return false; };  // el terreno, como una colocación más
    } else {
        if (!buildCell(esm, gd, argv[3], at.room, &err)) return std::printf("%s\n", err.c_str()), 1;
        at.roomWalls.build(at.room);
        at.parts.push_back({&at.room, &at.roomWalls});
    }
    if (at.parts.empty()) return 1;
    at.connect();
    CellScene& sc = *at.parts[0].first;
    CollisionWorld& cw = *at.parts[0].second;
    constexpr float dt = 1.0f / 72, speed = 250;
    int things = 0, ways = 0, past = 0, stays = 0, ends = 0, locked = 0, lost = 0, hanging = 0, ghost = 0, heavy = 0;
    float farthest = 0;
    for (size_t pi = 0; pi < sc.placements.size(); ++pi) {
        Placement& p = sc.placements[pi];
        if (p.hidden || p.actor || p.model < 0 || !p.refId || !(sc.models[size_t(p.model)].looseMass > 0) || !at.pushable(p.refId)) continue;
        const Placement home = p;
        LooseBody body;
        if (!body.create(sc.models[size_t(p.model)], p.m)) continue;
        float o[3], e[3];
        body.origin(o), body.euler(e);
        bool counted = false;
        if (only && p.refId != only) continue;
        for (int side = 0; side < 4; ++side) {
            const float d[2] = {float(side == 0) - float(side == 1), float(side == 2) - float(side == 3)}, away = body.radius() + 50;
            const float start[2] = {body.center()[0] - d[0] * away, body.center()[1] - d[1] * away};
            float from[3] = {start[0], start[1], 0};
            if (!at.ground(start[0], start[1], body.lowest() + 40, body.lowest() - 40, from[2])) continue;
            // Lo que avanza en 4 s; clear: sin el objeto
            const auto walkFor = [&](float q[3], float seconds, float way, bool push) {
                float vz = 0;
                for (float t = 0; t < seconds; t += dt) at.step(q, d[0] * speed * dt * way, d[1] * speed * dt * way, vz, dt, push);
                return (q[0] - from[0]) * d[0] + (q[1] - from[1]) * d[1];
            };
            const float need = away + 5, seconds = 2 * away / speed + 0.3f;
            const auto reset = [&] {
                at.loose.clear();
                p = home;
                cw.settle(sc, int(pi), nullptr, 0);
            };
            reset();
            cw.setEnabled(int(pi), false);
            float q[3] = {from[0], from[1], from[2]};
            const bool clear = walkFor(q, seconds, 1, false) > need;
            reset();
            float r[3] = {from[0], from[1], from[2]};
            if (walkFor(r, seconds, 1, false) > need) continue;  // no estorba
            std::vector<uint32_t> front;
            const float ahead[3] = {r[0] + d[0] * 6, r[1] + d[1] * 6, r[2]};
            at.loose.touching(ahead, CollisionWorld::kRadius - 2, front);
            if (std::find(front.begin(), front.end(), p.refId) == front.end()) continue;  // lo para otra cosa
            if (show) std::printf("    sin empujar llega a (%.1f, %.1f, %.1f) de (%.1f, %.1f, %.1f)\n", r[0], r[1], r[2], from[0], from[1], from[2]);
            things += !counted, counted = true;
            if (sc.models[size_t(p.model)].heaviest > 150) { ++heavy; continue; }
            ++ways;
            float s[3] = {from[0], from[1], from[2]};
            float got = 0;
            bool against = false;  // acaba frenado por algo suelto
            for (int part = 0; part < 8; ++part) {  // --ver: por dónde va
                got = walkFor(s, (seconds + 5) / 8, 1, true);
                std::vector<uint32_t> by;
                const float at2[3] = {s[0] + d[0] * 6, s[1] + d[1] * 6, s[2]};
                at.loose.touching(at2, CollisionWorld::kRadius - 2, by);
                against = !by.empty();
                if (show) std::printf("    %.0f de %.0f, en (%.0f, %.0f, %.0f); se mueven %zu;", got, need, s[0], s[1], s[2], at.loose.movingCount());
                for (uint32_t r2 : by) if (show) std::printf(" %08X", r2);
                if (show) std::puts("");
            }
            const bool through = got > need;
            if (clear && (through || against)) past += through, stays += !through;
            else ++ends;
            // Se queda ahí hasta que todo se para. Luego tiene que poder irse hacia algún lado, si sin el objeto también podría
            walkFor(s, 16, 0, true);
            float gone[3] = {from[0] - d[0] * 300, from[1] - d[1] * 300, from[2]};
            at.loose.walk(dt, gone, gone, 0, 0);
            LooseBody now;
            now.create(sc.models[size_t(p.model)], p.m, true);
            const float moved = std::hypot(now.center()[0] - body.center()[0], now.center()[1] - body.center()[1], now.center()[2] - body.center()[2]);
            farthest = std::max(farthest, moved);
            // Apoyado: algo suyo está a ras de lo que hay debajo
            float z;
            bool rests = false;
            for (float ox = -1; ox <= 1; ++ox)
                for (float oy = -1; oy <= 1; ++oy)
                    rests = rests || (at.ground(now.center()[0] + ox * now.radius() * 0.4f, now.center()[1] + oy * now.radius() * 0.4f, now.lowest() + 30, now.lowest() - 20, z));
            const bool fell = now.center()[2] < body.center()[2] - 400;
            // Choca donde ha quedado
            bool solid = false;
            std::vector<CollisionTri> tris;
            const float lo[3] = {now.center()[0] - 2000, now.center()[1] - 2000, -1e9f}, hi[3] = {now.center()[0] + 2000, now.center()[1] + 2000, 1e9f};
            size_t with = 0, without = 0;
            cw.trianglesIn(lo, hi, tris), with = tris.size(), tris.clear();
            cw.setEnabled(int(pi), false);
            cw.trianglesIn(lo, hi, tris), without = tris.size();
            solid = with > without;
            const auto leaves = [&] {
                for (int k = 0; k < 12; ++k) {
                    float l[3] = {s[0], s[1], s[2]}, vz = 0;
                    for (float t = 0; t < 3; t += dt) at.step(l, std::sin(float(k) * 0.5236f) * speed * dt, std::cos(float(k) * 0.5236f) * speed * dt, vz, dt, true);
                    if (std::hypot(l[0] - s[0], l[1] - s[1]) > 60) return true;
                }
                return false;
            };
            cw.setEnabled(int(pi), solid);
            bool stuck = !leaves();
            if (stuck) cw.setEnabled(int(pi), false), stuck = leaves();  // sin él tampoco sale: no es por él
            locked += stuck, lost += fell, hanging += !rests && !fell, ghost += !solid;
            if (show || stuck || fell || !rests || (clear && !through && against) || !solid)
                std::printf("  %08X %s en (%.0f, %.0f, %.0f) hacia (%.0f, %.0f), %.0f de peso: %s, se mueve %.0f y queda en (%.0f, %.0f, %.0f)%s%s%s%s\n", p.refId, sc.modelKeys[size_t(p.model)].c_str(), o[0], o[1], o[2], d[0], d[1],
                            sc.models[size_t(p.model)].looseMass, through ? "pasa" : clear && against ? "NO PASA" : "detrás no hay paso", moved, p.m[12], p.m[13], p.m[14], stuck ? ", ENCERRADO" : "", fell ? ", SE CAE" : "", rests ? "" : ", EN EL AIRE", solid ? "" : ", no choca");
            reset();
        }
    }
    std::printf("%d cosas sueltas cortan el paso (%d veces, de las demasiado pesadas). Andando contra las demás: %d veces; %d pasa, %d no pasa, %d sin salida detrás; %d encerrado, %d al vacío, %d en el aire, %d sin volver a chocar. Lo más lejos, %.0f\n",
                things, heavy, ways, past, stays, ends, locked, lost, hanging, ghost, farthest);
    return locked || lost || hanging || stays || ghost;
}
}  // namespace

int empujarCommand(int argc, char** argv) {
    if (argc < 4) return 2;
    EsmFile esm;
    GameData gd;
    std::string err;
    if (!loadGame(esm, argv[2], &err) || !openGameData(esm, argv[2], gd, &err)) return std::printf("%s\n", err.c_str()), 1;
    if (std::string(argv[3]) == "--pesos") return weights(esm, gd);
    return walkInto(esm, gd, argc, argv);
}
