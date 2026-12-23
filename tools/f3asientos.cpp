// f3info asientos <datos_fallout3\Data\Fallout3.esm> [--parte i/n] [--celda EDID]... [--minutos m] [--detalle]
// f3info asientos <esm> --partes: la tabla de animaciones por tipo de marca (lado) y persona
// Sentarse y levantarse, con personajes de verdad en celdas de todo el juego ("EDID>": en la calle a la que da esa
// celda). Los asientos salen de los modelos de los muebles y de los GMST del ESM, no de lo que diga el mundo. Falla si:
//   - alguien con postura de sentado no está en un asiento, o no mira hacia donde ese asiento mira
//   - al sentarse salta de lejos: no estaba en la marca del asiento
//   - anda mientras se sienta, sentado o antes de acabar de levantarse
//   - dos comparten sitio
//   - va a un mueble y se queda sin llegar
//   - al cargar la partida alguien cambia de asiento
//   - alguien se queda de pie en el hueco de un asiento
//   - falta una parte (sentarse, postura, levantarse) en algún tipo de asiento y lado, para hombre, mujer, niño y niña
//   - una de ellas se corta antes de acabar, o alguien deja el asiento sin la de levantarse
//   - el jugador se queda encajado al levantarse (interiores; con la colisión de la celda)
//   - tras moverlo un guion, desactivarlo o morir sigue sentado; o en combate no se levanta
// Las cifras, por tipo de asiento.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "data/bsa.h"
#include "data/esm.h"
#include "world/character.h"
#include "world/cell.h"
#include "world/collision.h"
#include "world/furniture.h"
#include "world/game_world.h"
#include "world/hooks.h"
#include "world/idle.h"

using namespace f3;

namespace {
constexpr uint32_t P = QuestRuntime::kPlayerRef;
constexpr float kStep = 0.1f;

const char* const kKinds[] = {"silla", "sofá o banco", "banqueta", "pared", "barra", "suelo", "otro asiento", "cama", "de pie en mueble"};
enum { kChair, kSofa, kStool, kWall, kBar, kFloor, kOther, kBed, kStand, kKindCount };

struct Counts {
    int sits = 0, far = 0, turned = 0, jump = 0, slide = 0, shared = 0, stuck = 0, moved = 0;
    int bad() const { return far + turned + jump + slide + shared + stuck + moved; }
    void add(const Counts& o) {
        sits += o.sits, far += o.far, turned += o.turned, jump += o.jump, slide += o.slide, shared += o.shared,
            stuck += o.stuck, moved += o.moved;
    }
};

struct Game : GameView {
    const EsmFile& esm;
    const QuestDb& db;
    const GameData& data;
    std::unique_ptr<GameWorld> w;
    std::unique_ptr<CharacterSystem> cs;
    const CollisionWorld* solid = nullptr;
    bool verbose = false;
    IdlePlayer idles;
    struct Part { SitPhase phase; float end; };
    std::map<uint32_t, Part> playing;  // por qué parte va cada uno, y cuándo acaba
    bool forced = false;               // la prueba lo interrumpe adrede
    int enters = 0, exits = 0, cuts = 0, skipped = 0;
    std::string who(uint32_t ref) { return esm.byFormId(ref) ? esm.editorId(*esm.byFormId(ref)) : std::string("?"); }
    float playAnim(uint32_t ref, const std::string& anim) override {
        const auto p = playing.find(ref);
        if (!forced && p != playing.end() && t < p->second.end - 0.15f) {
            ++cuts;
            if (verbose) std::printf("   MAL [%.1f s] %s: %s corta la de %s\n", t, who(ref).c_str(), anim.c_str(), p->second.phase == SitPhase::kEnter ? "sentarse" : "levantarse");
        }
        return idles.play(ref, anim, t);
    }
    float t = 0;
    std::map<uint32_t, float> rose, roseFor;  // cuándo ha empezado a levantarse
    std::map<uint32_t, std::vector<SeatSpot>> spots;

    Game(const EsmFile& e, const QuestDb& d, const GameData& g) : esm(e), db(d), data(g) {}
    void log(const std::string& s) override {
        if (verbose) std::printf("   [%6.1f] %s\n", t, s.c_str());
    }
    bool roomToWalk(const float pos[3]) override { return !solid || solid->roomToWalk(pos); }
    bool furnitureMarks(uint32_t base, std::vector<FurnitureMarker>& out) override { return f3::furnitureMarks(esm, data, base, out); }
    float sit(uint32_t ref, SitPhase phase, const SeatClips& c) override {
        if (ref == P) return 0;
        const float d = idles.sit(ref, phase, c, t);
        if (phase == SitPhase::kExit) rose[ref] = t, roseFor[ref] = d;
        const auto p = playing.find(ref);
        if (!forced && p != playing.end()) {
            const bool early = t < p->second.end - 0.15f, unfinished = phase == SitPhase::kNone && p->second.phase != SitPhase::kExit;
            cuts += early, skipped += !early && unfinished;
            if (verbose && (early || unfinished)) std::printf("   MAL [%.1f s] %s: %s\n", t, who(ref).c_str(), early ? "parte cortada" : "deja el asiento sin levantarse");
        }
        enters += phase == SitPhase::kEnter, exits += phase == SitPhase::kExit;
        if (phase == SitPhase::kNone) playing.erase(ref);
        else playing[ref] = {phase, t + d};
        return d;
    }
    const std::vector<SeatSpot>& of(uint32_t base) {
        auto it = spots.find(base);
        if (it != spots.end()) return it->second;
        std::vector<FurnitureMarker> m;
        f3::furnitureMarks(esm, data, base, m);
        return spots.emplace(base, seatSpots(esm, base, m)).first->second;
    }
    bool make(const std::string& cell) {
        std::string err;
        w.reset();
        rose.clear();
        t = 0;
        cs = std::make_unique<CharacterSystem>(esm);
        if (!cs->load(&err)) return false;
        w = std::make_unique<GameWorld>(esm, db, *this);
        cs->attachQuests(&db, &w->objectivesShown(), &w->objectivesDone());
        GameHooks h;
        h.actors = cs.get();
        h.character = cs.get();
        w->setHooks(h);
        return w->newGame(cell, "DialogueMegaton");
    }
    void step() {
        t += kStep;
        w->tick(kStep);
        cs->tick(kStep);
    }
    int kindOf(uint32_t base, int type) {
        if (type < 10) return kBed;
        if (type > 20) return kStand;
        if (type == 15) return kStool;
        if (type == 17) return kFloor;
        if (type == 19) return kWall;
        if (type == 20) return kBar;
        if (type > 14) return kOther;
        // Una silla lleva a un solo asiento, aunque se entre por varios lados
        const std::vector<SeatSpot>& all = of(base);
        for (const SeatSpot& a : all)
            for (const SeatSpot& b : all)
                if (std::hypot(a.pos[0] - b.pos[0], a.pos[1] - b.pos[1]) > 30) return kSofa;
        return kChair;
    }
};

struct Who {
    bool sat = false, bad = false;
    float pos[3] = {0, 0, 0};
    uint32_t goal = 0;
    float best = 1e9f, since = 0;  // hacia el mueble: lo más cerca que ha estado, y cuándo
    bool stuck = false, slid = false;
    uint32_t from = 0;  // el último asiento que ha dejado
};

struct Near {
    uint32_t ref = 0;
    int place = -1, kind = kChair;
    float d = 1e9f;
    SeatSpot spot;
};

Near nearest(Game& g, const std::vector<uint32_t>& furn, const float p[3], uint32_t only = 0, bool mark = false) {
    Near n;
    for (uint32_t f : furn) {
        if (only && f != only) continue;
        float at[3], rot[3];
        if (!g.w->refPos(f, at) || !g.w->refRot(f, rot)) continue;
        const uint32_t base = g.w->baseOf(f);
        const std::vector<SeatSpot>& all = g.of(base);
        for (size_t i = 0; i < all.size(); ++i) {
            const SeatSpot s = placeSeat(all[i], at, rot[2]);
            const float* q = mark ? s.mark : s.pos;
            const float d = std::hypot(std::hypot(q[0] - p[0], q[1] - p[1]), q[2] - p[2]);
            if (d < n.d) n.d = d, n.ref = f, n.place = int(i), n.spot = s, n.kind = g.kindOf(base, s.type);
        }
    }
    return n;
}

// El jugador se sienta en cada asiento de la celda y se levanta: ¿puede dar un paso largo hacia algún lado?
// from: desde el asiento mismo, para comparar.
void standUpCheck(const EsmFile& esm, const GameData& data, Game& g, const std::string& cell, bool verbose, int& seats, int& stuck, int& fromSeat) {
    CellScene scene;
    std::string err;
    if (!buildCell(esm, data, cell, scene, &err)) return;
    for (Placement& p : scene.placements)
        if (p.actor) p.hidden = p.disabled = true;
    CollisionWorld cw;
    cw.build(scene);
    g.solid = &cw;
    for (const Record& r : esm.records()) {
        if (r.type != fourcc("REFR") || !g.w->baseOf(r.formId) || !g.w->sameSpaceAsPlayer(r.formId) || !g.w->enabled(r.formId)) continue;
        float at[3], rot[3];
        const Record* b = esm.byFormId(g.w->baseOf(r.formId));
        if (!b || b->type != fourcc("FURN") || !g.w->refPos(r.formId, at) || !g.w->refRot(r.formId, rot)) continue;
        const std::vector<SeatSpot>& all = g.of(b->formId);
        for (size_t i = 0; i < all.size(); ++i) {
            if (!all[i].seat()) continue;
            const SeatSpot s = placeSeat(all[i], at, rot[2]);
            float up[3];
            if (!g.w->standSpot(r.formId, int(i), up)) continue;
            ++seats;
            fromSeat += !cw.roomToWalk(s.pos);
            if (cw.roomToWalk(up)) continue;
            ++stuck;
            if (verbose) std::printf("   encajado al levantarse: %08X %s, tipo %d\n", r.formId, esm.editorId(*b).c_str(), s.type);
        }
    }
    g.solid = nullptr;
}

// Cada tipo de marca de los muebles del juego (el lado por el que se entra) con cada clase de persona: qué animaciones le
// tocan según el árbol IDLE, y si se pueden leer
int partsTable(const EsmFile& esm, Game& g) {
    if (!g.make("MegatonMoriartysSaloon")) return 1;
    g.step();
    const std::pair<const char*, const char*> people[] = {{"hombre", "BillyCreelRef"}, {"mujer", "LucyWestRef"}, {"niño", "HardenSimmsRef"}, {"niña", "MaggieRef"}};
    static const std::map<int, const char*> names = {{11, "silla, izquierda"}, {12, "silla, derecha"}, {13, "silla, detrás"}, {14, "silla, delante"},
                                                     {15, "banqueta"}, {17, "suelo"}, {18, "atado"}, {19, "pared"}, {20, "barra"}};
    std::map<int, std::set<uint32_t>> types;
    std::map<uint32_t, bool> used;
    for (const Record& r : esm.records())
        if (r.type == fourcc("REFR")) used[g.w->baseOf(r.formId)] = true;
    for (const Record& r : esm.records())
        if (r.type == fourcc("FURN") && used.count(r.formId))
            for (const SeatSpot& s : g.of(r.formId)) types[s.type].insert(r.formId);
    std::printf("marca;mueble;persona;sentarse;postura;levantarse\n");
    int bad = 0;
    uint32_t fake = 0xF0000000;
    for (const auto& [type, bases] : types) {
        std::set<std::string> said;
        for (uint32_t base : bases)
            for (const auto& [what, edid] : people) {
                const Record* a = esm.byEditorId(edid);
                if (!a) { std::printf("no está %s\n", edid), ++bad; continue; }
                const SeatClips c = g.w->seatClips(a->formId, base, type);
                std::string row = std::string(what);
                int gone = 0;
                for (const std::string* kf : {&c.enter, &c.pose, &c.exit}) {
                    const std::string file = kf->substr(kf->find_last_of('\\') + 1);
                    const float d = kf->empty() ? -1 : g.idles.play(++fake, *kf, 0);
                    char len[32];
                    std::snprintf(len, sizeof len, " %.1f s", d);
                    row += ";" + (kf->empty() ? std::string("NO HAY") : file + (g.idles.playing(fake) ? len : " NO SE LEE"));
                    gone += type <= 20 && !g.idles.playing(fake);
                }
                if (!said.insert(row).second) continue;
                bad += gone;
                const auto n = names.find(type);
                std::printf("%d %s;%s;%s%s\n", type, type < 10 ? "cama" : type > 20 ? "de pie" : n == names.end() ? "otro" : n->second,
                            esm.editorId(*esm.byFormId(base)).c_str(), row.c_str(), gone ? ";FALTA" : "");
            }
    }
    return bad;
}

}  // namespace

int asientosCommand(int argc, char** argv) {
    if (argc < 3) return 2;
    int part = 0, parts = 1;
    float minutes = 5;
    bool verbose = false, table = false;
    std::vector<std::string> cells;
    for (int i = 3; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--parte" && i + 1 < argc) std::sscanf(argv[++i], "%d/%d", &part, &parts);
        else if (a == "--celda" && i + 1 < argc) cells.push_back(argv[++i]);
        else if (a == "--minutos" && i + 1 < argc) minutes = float(std::atof(argv[++i]));
        else if (a == "--partes") table = true;
        else if (a == "--detalle") verbose = true;
        else return 2;
    }
    if (cells.empty())
        cells = {"Vault101d", "Vault101b", "Vault101dMS16", "Vault101bMS16", "MegatonCommonHouse", "MegatonMoriartysSaloon",
                 "MegatonTheBrassLantern", "MegatonChildrenofAtom", "MegatonClinic", "MegatonCratersideSupply>", "Tenpenny01",
                 "Tenpenny02", "Tenpenny03", "RCUpperDeckMid", "RCHangarDeckMid", "RCTower", "RCLowerDeck", "UnderworldConcourse",
                 "Underworld9thCircle", "UnderworldCarolsPlace", "CitadelBRing", "CitadelARing", "CitadelLab",
                 "EverGreenMillsBazaar", "PFallsEulogysPad", "RepDaveCapitol", "RepDaveCapitol>", "BigTownCommonHouse2",
                 "BigTownCommonHouse2>", "AndaleTheSmithsHouse>", "CanterburyUncleRoesHouse>", "DukovsPlace01"};
    std::string err, dir = argv[2];
    EsmFile esm;
    QuestDb db;
    if (!esm.load(argv[2], &err) || !db.load(esm, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
    dir = dir.substr(0, dir.find_last_of("/\\"));
    GameData data;
    auto bsa = std::make_unique<BsaArchive>();
    if (!bsa->open(dir + "/Fallout - Meshes.bsa", &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
    data.addArchive(std::move(bsa));
    Game g(esm, db, data);
    g.verbose = verbose;
    g.idles.init(&esm, &data);
    if (table) {
        const int bad = partsTable(esm, g);
        std::printf("partes que faltan: %d\n%s\n", bad, bad ? "MAL" : "OK");
        return bad ? 1 : 0;
    }
    Counts total[kKindCount];
    int standing = 0;
    int interrupted = 0, badInterrupt = 0, seats = 0, stuckSeats = 0, stuckFromSeat = 0;

    for (size_t ci = 0; ci < cells.size(); ++ci) {
        if (int(ci) % parts != part) continue;
        std::string cell = cells[ci];
        const bool street = cell.back() == '>';
        if (street) cell.pop_back();
        Counts here[kKindCount];
        int people = 0;
        for (double hour : {10.0, 20.0}) {
            g.forced = true;  // al colocarlos y al pasar las horas
            if (!g.make(cell)) { std::printf("no se puede empezar en %s\n", cell.c_str()); return 1; }
            g.w->cellReady(true);
            g.step();
            if (street)
                for (const auto& [door, to] : g.w->doorsHere()) {
                    const Record* c = esm.byFormId(to);
                    if (c && esm.worldOf(*c)) { g.w->crossDoor(door); g.step(); break; }
                }
            g.w->passTime(std::fmod(hour - g.w->hour() + 48, 24), false);
            g.step();
            g.forced = false;
            g.rose.clear();
            g.playing.clear();

            if (!street && hour < 12) standUpCheck(esm, data, g, cell, verbose, seats, stuckSeats, stuckFromSeat);
            // Todos los muebles del juego: los de aquí se reconocen porque comparten espacio con el jugador
            std::vector<uint32_t> furn;
            for (const Record& r : esm.records())
                if (r.type == fourcc("REFR") && g.w->baseOf(r.formId))
                    if (const Record* b = esm.byFormId(g.w->baseOf(r.formId)); b && b->type == fourcc("FURN") && g.w->sameSpaceAsPlayer(r.formId))
                        furn.push_back(r.formId);
            std::map<uint32_t, Who> all;
            std::set<std::pair<uint32_t, uint32_t>> couples;
            auto name = [&](uint32_t id) { return g.w->editorId(id).empty() ? g.w->editorId(g.w->baseOf(id)) : g.w->editorId(id); };
            auto say = [&](const char* what, uint32_t id, const Near& n) {
                if (verbose) std::printf("   MAL [%.0f h, %.1f s] %s: %s (%s, %s, a %.0f)\n", hour, g.t, name(id).c_str(), what,
                                         g.w->editorId(g.w->baseOf(n.ref)).c_str(), kKinds[n.kind], n.d);
            };
            auto look = [&](bool first) {
                std::vector<std::pair<uint32_t, Near>> seated;
                for (uint32_t id : g.w->actorsHere()) {
                    float p[3], rot[3];
                    if (!g.w->enabled(id) || g.w->isDead(id) || g.w->isCreature(id) || !g.w->refPos(id, p) || !g.w->refRot(id, rot)) continue;
                    const bool known = all.count(id) != 0;
                    Who& k = all[id];
                    const bool sat = g.w->sitting(id);
                    const float moved = known ? std::hypot(p[0] - k.pos[0], p[1] - k.pos[1]) : 0;
                    if (sat) {
                        const Near n = nearest(g, furn, p, g.w->seatOf(id));
                        if (!k.sat) {
                            ++here[n.kind].sits;
                            k.bad = false;
                            if (known && !first && g.w->seatOf(id) == k.goal) {
                                const Near m = nearest(g, furn, k.pos, g.w->seatOf(id), true);
                                // La malla puede ir algo por debajo del suelo (hasta 33 en Tenpenny): la vista lo pega a él
                                const bool off = std::hypot(m.spot.mark[0] - k.pos[0], m.spot.mark[1] - k.pos[1]) > 25 || std::fabs(m.spot.mark[2] - k.pos[2]) > 60;
                                if (off) ++here[n.kind].jump, say("salta al asiento sin estar en su marca", id, m);
                            }
                        } else if (moved > 3) {
                            if (!k.slid) ++here[n.kind].slide, say("anda sentado", id, n);
                            k.slid = true;
                        }
                        if (!k.bad && n.d > 10) ++here[n.kind].far, k.bad = true, say("sentado lejos del asiento", id, n);
                        if (!k.bad && std::fabs(std::remainder(rot[2] - n.spot.yaw, 6.2831853f)) > 0.35f)
                            ++here[n.kind].turned, k.bad = true, say("mal girado", id, n);
                        for (const auto& [o, m] : seated)
                            if (m.ref == n.ref && std::hypot(m.spot.pos[0] - n.spot.pos[0], m.spot.pos[1] - n.spot.pos[1]) < 20 &&
                                couples.insert({o, id}).second)
                                ++here[n.kind].shared, say("comparte sitio", id, n);
                        seated.push_back({id, n});
                        k.goal = 0;
                    } else {
                        // Mientras se levanta no anda; el cambio del asiento a la marca no cuenta
                        const auto r = g.rose.find(id);
                        if (r != g.rose.end() && g.t - r->second > 0.05f && g.t - r->second < g.roseFor[id] - 0.2f && moved > 1 && !k.slid) {
                            const Near n = nearest(g, furn, k.pos);
                            ++here[n.kind].slide, k.slid = true, say("anda antes de levantarse", id, n);
                        }
                        const Near over = nearest(g, furn, p);
                        const bool inIt = over.ref == k.from && over.d < 25 && over.spot.seat() && std::hypot(over.spot.mark[0] - p[0], over.spot.mark[1] - p[1]) > 15;
                        if (k.from && inIt) ++standing, say("de pie en el hueco del asiento", id, over);
                        k.from = 0;  // solo al levantarse: que luego pase por ahí es cosa del camino
                        const uint32_t goal = g.w->seatGoal(id);
                        if (goal != k.goal) k.goal = goal, k.best = 1e9f, k.stuck = false;
                        if (goal) {
                            const Near n = nearest(g, furn, p, goal, true);
                            if (n.d < k.best - 10) k.best = n.d, k.since = g.t;
                            if (!k.stuck && g.t - k.since > 45) ++here[n.kind].stuck, k.stuck = true, say("se queda sin llegar", id, n);
                        }
                    }
                    if (sat != k.sat) k.slid = false;
                    if (sat) k.from = g.w->seatOf(id);
                    k.sat = sat;
                    std::memcpy(k.pos, p, sizeof(p));
                }
            };
            look(true);
            for (float s = 0; s < minutes * 60; s += kStep) {
                g.step();
                look(false);
            }
            people = std::max(people, int(all.size()));
            // Guardar y cargar: cada uno en su asiento
            const std::vector<uint8_t> bytes = g.w->saveGame();
            g.playing.clear();
            if (!g.w->loadGame(bytes, &err)) { std::printf("MAL  no carga: %s\n", err.c_str()); return 1; }
            g.w->cellReady(true);
            g.step();
            for (const auto& [id, k] : all) {
                float p[3];
                if (!k.sat || !g.w->refPos(id, p)) continue;
                const float d = std::hypot(std::hypot(p[0] - k.pos[0], p[1] - k.pos[1]), p[2] - k.pos[2]);
                if (d > 5 && g.w->sitting(id)) {
                    const Near n = nearest(g, furn, k.pos);
                    ++here[n.kind].moved, say("cambia de asiento al cargar", id, n);
                }
            }
            // Interrumpirlos: a cada uno le pasa una cosa
            g.forced = true;
            int turn = 0;
            const float none[3] = {0, 0, 0};
            const std::vector<uint32_t> list = g.w->actorsHere();
            for (uint32_t id : list) {
                if (!g.w->sitting(id) || g.w->isDead(id) || !g.w->enabled(id)) continue;
                const int what = turn++ % 4;
                static const char* const names[] = {"MoveTo", "Disable", "muerte", "combate"};
                ScriptCall c;
                c.self = c.target = id;
                c.explicitTarget = true;
                float seat[3], p[3];
                g.w->refPos(id, seat);
                bool ok = true;
                if (what == 0) {
                    ScriptArg to;
                    to.kind = ScriptArg::kForm;
                    to.form = P;
                    c.op = 0x109E;
                    c.args.push_back(to);
                    g.w->call(c);
                    ok = !g.w->sitting(id);
                } else if (what == 1) {
                    c.op = 0x1022;
                    g.w->call(c);
                    ok = !g.w->sitting(id);
                } else if (what == 2) {
                    g.w->combatHooks().kill(id, 0);
                    ok = !g.w->sitting(id);
                } else {
                    g.w->combatHooks().startCombat(id, P);
                    for (int i = 0; i < 60 && g.w->sitting(id); ++i) g.step();
                    g.w->refPos(id, p);
                    ok = !g.w->sitting(id);
                    g.w->combatHooks().stopCombat(id);
                }
                ++interrupted;
                if (!ok) ++badInterrupt, std::printf("   MAL %s sigue sentado tras %s\n", name(id).c_str(), names[what]);
            }
            (void)none;
        }
        Counts sum;
        for (int k = 0; k < kKindCount; ++k) total[k].add(here[k]), sum.add(here[k]);
        std::printf("%-4s %-28s %3d personas, %3d veces se sientan, %d mal\n", sum.bad() ? "MAL" : "OK", cells[ci].c_str(), people, sum.sits, sum.bad());
        std::fflush(stdout);
    }
    std::printf("tipo;veces;lejos;girado;salta;anda;comparte;sin llegar;al cargar\n");
    Counts sum;
    for (int k = 0; k < kKindCount; ++k) {
        const Counts& c = total[k];
        sum.add(c);
        std::printf("%s;%d;%d;%d;%d;%d;%d;%d;%d\n", kKinds[k], c.sits, c.far, c.turned, c.jump, c.slide, c.shared, c.stuck, c.moved);
    }
    std::printf("interrupciones;%d;%d mal\n", interrupted, badInterrupt);
    std::printf("de pie en el hueco de un asiento;%d mal\n", standing);
    std::printf("partes de la animación;%d sentarse;%d levantarse;%d cortadas;%d sin levantarse\n", g.enters, g.exits, g.cuts, g.skipped);
    std::printf("el jugador al levantarse;%d asientos;%d encajado;%d si saliera del asiento\n", seats, stuckSeats, stuckFromSeat);
    const int bad = sum.bad() + badInterrupt + standing + g.cuts + g.skipped + stuckSeats;
    std::printf("%s\n", bad ? "MAL" : "OK");
    return bad ? 1 : 0;
}
