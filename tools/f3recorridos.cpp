// f3info recorridos <esm> <partida.f3q> <tools/recorridos.txt> [filtro] [--guardar] [--detalle]: hace misiones paso a
// paso como las haría un jugador (hablar con alguien hasta una frase, usar algo, matar...), cada salida desde la misma
// partida limpia, y comprueba etapas, objetivos, recompensas y quién queda dónde. A diferencia del piloto de "partida",
// no va a ciegas: si algo no pasa, es del juego o del recorrido. --guardar: guarda y carga la partida tras cada paso.
// El fichero solo lleva EditorID y números. Los pasos están explicados al principio de ese fichero.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "data/game_files.h"
#include "data/bsa.h"
#include "script/bytecode.h"
#include "script/opcodes.h"
#include "world/character.h"
#include "world/combat.h"
#include "world/furniture.h"
#include "world/idle.h"
#include "world/game_world.h"
#include "world/player_stats.h"

using namespace f3;

namespace {

constexpr uint32_t P = CharacterSystem::kPlayerRef;
using Words = std::vector<std::string>;

struct View : GameView {
    const EsmFile& esm;
    const GameData& data;
    View(const EsmFile& e, const GameData& d) : esm(e), data(d) { idles.init(&esm, &data); }
    bool furnitureMarks(uint32_t base, std::vector<FurnitureMarker>& out) override { return f3::furnitureMarks(esm, data, base, out); }
    // Lo que tardan los PlayGroup, como en las gafas: hay guiones que esperan a que acaben
    GameWorld* world = nullptr;
    std::map<std::pair<uint32_t, int>, float> groups;
    float animGroup(uint32_t ref, int group, float) override {
        const uint32_t base = world ? world->baseOf(ref) : 0;
        auto [it, first] = groups.try_emplace({base, group}, -1.0f);
        if (first && base) it->second = modelGroupTime(esm, data, base, group);
        return it->second;
    }
    int restGroup(uint32_t base) override { return modelRestGroup(esm, data, base); }
    // Y las de los personajes: sentarse, los gestos
    IdlePlayer idles;
    double now = 0;
    float playAnim(uint32_t ref, const std::string& a) override { return idles.play(ref, a, now); }
    float sit(uint32_t ref, SitPhase phase, const SeatClips& c) override {
        return ref == P ? 0 : idles.sit(ref, phase, c, now);
    }
    bool quiet = true;
    std::vector<uint32_t> spoken;
    std::vector<std::string> lines;
    void log(const std::string& s) override {
        lines.push_back(s);
        if (!quiet) std::printf("      | %s\n", s.c_str());
    }
    float speak(const SpeechLine& l) override {
        spoken.push_back(l.info);
        return 0.6f;
    }
};

struct Route {
    std::string quest, label;
    std::vector<Words> steps;
};

std::string low(std::string s) {
    for (char& c : s) c = char(std::tolower(uint8_t(c)));
    return s;
}

std::string join(const Words& w, size_t from = 0) {
    std::string s;
    for (size_t i = from; i < w.size(); ++i) s += (s.empty() ? "" : " ") + w[i];
    return s;
}

}  // namespace

int recorridosCommand(int argc, char** argv) {
    if (argc < 5) return 2;
    std::string only, out;  // out: dónde dejar la partida al acabar, para seguir desde ahí con otra ruta
    bool verbose = false, saving = false, fighting = false;
    for (int i = 5; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--detalle") verbose = true;
        else if (a == "--guardar") saving = true;
        else if (a == "--con-combate") fighting = true;  // con --salida
        else if (a == "--salida" && i + 1 < argc) out = argv[++i];
        else only = low(a);
    }
    std::vector<Route> routes;
    {
        std::ifstream f(argv[4]);
        if (!f) { std::fprintf(stderr, "no se puede leer %s\n", argv[4]); return 1; }
        for (std::string line; std::getline(f, line);) {
            if (const size_t h = line.find('#'); h != std::string::npos) line.resize(h);
            std::istringstream in(line);
            Words w;
            for (std::string x; in >> x;) w.push_back(x);
            if (w.empty()) continue;
            if (w[0] == "copia" && w.size() > 2 && !routes.empty()) {  // copia RUTA marca: sus pasos hasta «marca nombre»
                std::vector<Words> copied;
                for (const Route& r : routes)
                    if (r.quest == w[1])
                        for (const Words& s : r.steps) {
                            if (s[0] == "marca" && s.size() > 1 && s[1] == w[2]) break;
                            copied.push_back(s);
                        }
                routes.back().steps.insert(routes.back().steps.end(), copied.begin(), copied.end());
                continue;
            }
            if (w[0] == "ruta" && w.size() > 2) routes.push_back({w[1], join(w, 2), {}});
            else if (!routes.empty()) routes.back().steps.push_back(w);
        }
    }
    EsmFile esm;
    QuestDb db;
    std::string err;
    if (!loadGame(esm, argv[2], &err) || !db.load(esm, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
    GameData data;
    std::string dir = argv[2];
    dir = dir.substr(0, dir.find_last_of("/\\") + 1);
    // Las mallas: dónde se sienta uno en cada mueble
    for (const std::string& plugin : gamePlugins())
        if (const std::string at = dir + pluginArchives(plugin).front(); std::ifstream(at).good()) {
            auto bsa = std::make_unique<BsaArchive>();
            if (bsa->open(at, &err)) data.addArchive(std::move(bsa));
        }
    std::vector<uint8_t> save;
    if (FILE* f = std::fopen(argv[3], "rb")) {
        uint8_t buf[65536];
        while (size_t n = std::fread(buf, 1, sizeof buf, f)) save.insert(save.end(), buf, buf + n);
        std::fclose(f);
    } else {
        std::fprintf(stderr, "no se puede leer %s\n", argv[3]);
        return 1;
    }
    auto F = [&](const std::string& e) -> uint32_t {
        if (e == "player" || e == "jugador") return P;
        if (e.size() > 2 && e[0] == '0' && e[1] == 'x') return uint32_t(std::strtoul(e.c_str(), nullptr, 16));
        const Record* r = esm.byEditorId(e);
        return r ? r->formId : 0;
    };
    auto N = [&](uint32_t id) -> std::string {
        const Record* r = id ? esm.byFormId(id) : nullptr;
        const std::string e = r ? esm.editorId(*r) : "";
        char b[16];
        std::snprintf(b, sizeof b, "0x%X", id);
        return e.empty() ? b : e;
    };
    ScriptNames names;
    names.function = [](uint16_t op) -> std::string { const char* s = opcodeName(op); return s ? s : ""; };
    names.form = [&](uint32_t id) { return N(id); };
    std::map<uint32_t, std::string> texts;  // INFO -> sus guiones
    for (const auto& [id, in] : db.infos)
        if (!in.beginScript.empty() || !in.endScript.empty())
            texts[id] = low(disassemble(in.beginScript, names) + "\n" + disassemble(in.endScript, names)) + "\n";
    std::map<uint32_t, std::vector<uint32_t>> from;  // tema -> los que llevan a él
    for (const auto& [id, t] : db.topics)
        for (uint32_t i : t.infos)
            if (const auto it = db.infos.find(i); it != db.infos.end()) {
                for (uint32_t c : it->second.choices) from[c].push_back(id);
                for (uint32_t c : it->second.linkFrom) from[id].push_back(c);
            }
    // Las frases a las que se quiere llegar: un tema, una INFO (0x...) o lo que hace su guion ("SetStage_MS10_20")
    auto goalInfos = [&](const std::string& goal) {
        std::set<uint32_t> out;
        const uint32_t id = F(goal);
        if (const auto t = db.topics.find(id); id && t != db.topics.end()) out.insert(t->second.infos.begin(), t->second.infos.end());
        else if (id && db.infos.count(id)) out.insert(id);
        else {
            std::string what = low(goal);
            std::replace(what.begin(), what.end(), '_', ' ');
            for (const auto& [i, s] : texts)
                if (s.find(what + "\n") != std::string::npos || s.find(what + " ") != std::string::npos) out.insert(i);
        }
        return out;
    };
    auto distances = [&](const std::set<uint32_t>& goals) {
        std::map<uint32_t, int> dist;
        std::deque<uint32_t> q;
        for (uint32_t g : goals)
            if (dist.emplace(db.infos.at(g).topic, 0).second) q.push_back(db.infos.at(g).topic);
        while (!q.empty()) {
            const uint32_t t = q.front();
            q.pop_front();
            for (uint32_t p : from[t])
                if (dist.emplace(p, dist[t] + 1).second) q.push_back(p);
        }
        return dist;
    };

    int failed = 0, done = 0;
    for (const Route& route : routes) {
        if (!only.empty() && low(route.quest + " " + route.label).find(only) == std::string::npos) continue;
        ++done;
        View view(esm, data);
        view.quiet = !verbose;
        GameWorld world(esm, db, view);
        view.world = &world;
        world.alwaysPersuade = true;
        CharacterSystem cs(esm);
        if (!cs.load(&err)) return 1;
        cs.attachQuests(&db, &world.objectivesShown(), &world.objectivesDone());
        GameHooks h;
        h.actors = &cs;
        h.character = &cs;
        world.setHooks(h);
        if (!world.loadGame(save, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
        QuestRuntime& rt = world.quests();

        std::vector<int> buttons;  // lo que se pulsa en los menús que salgan, por orden
        uint32_t keep = 0;         // la conversación con este no se cierra sola
        auto step = [&] {
            world.cellReady(true);
            view.now += 0.05;
            world.tick(0.05f);
            cs.tick(0.05f);
            if (world.hookMenuOpen() && cs.menus().open()) cs.closeMenu();
            if (!world.menuOpen() || world.hookMenuOpen()) return;
            const MessageBox m = world.menu();
            if (m.kind == MessageBox::kDialogue) {
                if (world.conversationWith() != keep) world.pressButton(int(m.buttons.size()) - 1);
                return;
            }
            int b = m.kind == MessageBox::kTerminal ? int(m.buttons.size()) - 1 : 0;
            if (!buttons.empty()) b = buttons.front(), buttons.erase(buttons.begin());
            if (b < 0 || b >= int(m.buttons.size())) b = int(m.buttons.size()) - 1;
            if (verbose) {
                std::printf("      menú:");
                for (size_t i = 0; i < m.buttons.size(); ++i) std::printf(" <%zu%s>", i, int(i) == b ? "*" : "");
                std::printf("\n");
            }
            world.pressButton(b);
        };
        auto run = [&](float secs, const std::function<bool()>& until = {}) {
            for (float t = 0; t < secs; t += 0.05f) {
                if (until && until()) return true;
                step();
            }
            return until ? until() : true;
        };
        auto call = [&](const std::string& fn, uint32_t target, const Words& args) {
            ScriptCall k;
            k.op = opcodeByName(fn);
            k.target = target;
            k.explicitTarget = target != 0;
            for (const std::string& a : args) {
                ScriptArg x;
                if (std::isdigit(uint8_t(a[0])) && a.find('x') == std::string::npos || a[0] == '-') x.num = std::atof(a.c_str());
                else x.kind = ScriptArg::kForm, x.form = F(a);
                k.args.push_back(x);
            }
            return rt.call(k);
        };
        auto go = [&](uint32_t where) {
            ScriptCall k;
            k.op = opcodeByName("MoveTo");
            k.target = P;
            k.explicitTarget = true;
            ScriptArg a;
            a.kind = ScriptArg::kForm;
            a.form = where;
            k.args.push_back(a);
            // Al llegar a una celda cada uno aparece en su sitio del horario: solo si se cambia de verdad, o la persona a la que
            // se va se iría de al lado
            const bool here = world.sameSpaceAsPlayer(where);
            world.call(k);
            if (!here) world.cellReady(true);
        };
        // "Mision.variable" o "Referencia.variable"
        auto variable = [&](const std::string& what, uint32_t& owner, uint32_t& index) {
            const size_t dot = what.find('.');
            if (dot == std::string::npos) return false;
            owner = F(what.substr(0, dot));
            const std::string v = low(what.substr(dot + 1));
            uint32_t script = 0;
            if (const auto q = db.quests.find(owner); q != db.quests.end()) script = q->second.script;
            else if (const Record* b = esm.byFormId(world.baseOf(owner))) {
                std::vector<SubRecord> subs;
                std::vector<uint8_t> scratch;
                if (esm.subRecords(*b, subs, scratch))
                    for (const SubRecord& s : subs)
                        if (s.type == fourcc("SCRI") && s.size >= 4) std::memcpy(&script, s.data, 4);
            }
            const Record* r = script ? esm.byFormId(script) : nullptr;
            ScriptCode sc;
            if (!r || !loadScript(esm, *r, sc)) return false;
            for (const ScriptVar& x : sc.vars)
                if (low(x.name) == v) { index = x.index; return true; }
            return false;
        };
        // Habla con alguien hasta que diga una frase de cada grupo, por orden; true si las dice
        auto talk = [&](uint32_t who, const std::vector<std::set<uint32_t>>& groups, std::string& path) {
            size_t now = 0;  // el grupo que toca
            keep = who;
            // Por un activador (el interfono) contesta quien esté detrás
            const Record* self = esm.byFormId(who);
            const bool device = self && self->type == fourcc("REFR");
            auto with = [&] { return device ? world.conversationWith() != 0 : world.conversationWith() == who; };
            view.spoken.clear();
            std::map<uint32_t, int> dist = distances(groups[0]);
            std::map<uint32_t, int> tried;
            auto near = [&](uint32_t id) {  // también si está lejos en el mismo mundo
                const auto here = world.actorsHere();
                return world.sameSpaceAsPlayer(id) && (!world.isActor(id) || std::find(here.begin(), here.end(), id) != here.end());
            };
            auto said = [&] {
                while (now < groups.size() &&
                       std::any_of(view.spoken.begin(), view.spoken.end(), [&](uint32_t i) { return groups[now].count(i) != 0; })) {
                    view.spoken.clear();
                    tried.clear();
                    if (++now < groups.size()) dist = distances(groups[now]);
                }
                return now == groups.size();
            };
            bool ok = false;
            int menus = 0;
            for (int round = 0; round < 6 && !ok; ++round) {
                for (int i = 0; i < 4 && !near(who); ++i) go(who), run(0.5f);  // si al llegar se va, se le sigue
                if (!run(20, [&] { return with() || (!world.menuOpen() && !world.conversationWith() && (world.hasActivate(who) ? world.activate(who) : world.talkTo(who)) && with()); })) {
                    path += " (no habla:";
                    if (!world.enabled(who)) path += " desactivado";
                    if (world.isDead(who)) path += " muerto";
                    if (world.combatHooks().isInCombat(who)) path += " en combate";
                    if (!world.sameSpaceAsPlayer(who)) path += " está en " + N(world.refCell(who));
                    if (world.menuOpen()) path += " hay un menú: " + world.menu().title + world.menu().text;
                    if (world.conversationWith()) path += " se habla con " + N(world.conversationWith());
                    path += " " + N(world.currentPackage(who)) + ")";
                    break;
                }
                for (int i = 0; i < 4000; ++i) {
                    step();
                    ok = ok || said();
                    if (!world.conversationWith()) break;
                    if (!world.menuOpen() || world.menu().kind != MessageBox::kDialogue) continue;
                    const std::vector<uint32_t>& topics = world.menuTopics();
                    int best = int(topics.size()) - 1, cost = 1 << 30;
                    for (size_t t = 0; !ok && t < topics.size(); ++t) {
                        const auto d = dist.find(topics[t]);
                        const int c = tried[topics[t]] * 1000 + (d == dist.end() ? 500 + (t + 1 == topics.size() ? 400 : 0) : d->second);
                        if (c < cost) cost = c, best = int(t);
                    }
                    if (verbose) {
                        std::printf("      temas:");
                        for (size_t t = 0; t < topics.size(); ++t) std::printf(" %s%s", int(t) == best ? "*" : "", N(topics[t]).c_str());
                        std::printf("\n");
                    }
                    if (best >= 0 && size_t(best) < topics.size()) {
                        ++tried[topics[size_t(best)]];
                        if (path.size() < 600) path += " " + N(topics[size_t(best)]);
                    }
                    if (++menus > 80) best = int(topics.size()) - 1;
                    world.pressButton(best);
                }
                if (menus > 80) break;
                run(0.5f);
                ok = ok || said();
            }
            keep = 0;
            run(1);
            return ok;
        };
        auto quest = [&](const std::string& e) { return F(e); };
        auto caps = [&] { return cs.itemCount(P, F("Caps001")); };

        run(1);
        const int caps0 = caps();
        const double karma0 = world.actorValue(P, av::Karma), xp0 = world.actorValue(P, av::XP);
        std::string why;
        size_t at = 0;
        for (; at < route.steps.size() && why.empty(); ++at) {
            const Words& w = route.steps[at];
            const std::string& k = w[0];
            if (k == "marca") continue;
            auto arg = [&](size_t i) { return i < w.size() ? w[i] : std::string(); };
            auto num = [&](size_t i, double other) { return i < w.size() ? std::atof(w[i].c_str()) : other; };
            if (verbose) std::printf("   > %s\n", join(w).c_str());
            const bool questStep = k == "etapa" || k == "hecha" || k == "nohecha" || k == "completa" || k == "fallida" || k == "corre" ||
                                   k == "parada" || k == "objetivo" || k == "visible" || k == "oculto";
            const uint32_t id = F(arg(1));
            if (w.size() > 1 && !id && k != "var" && k != "es" && k != "esperar" && k != "limpiar" && k != "hora" && k != "horas" && k != "fn" && k != "karma" && k != "xp" && k != "chapas") {
                why = "no existe " + arg(1);
                break;
            }
            const uint32_t q = questStep ? quest(arg(1)) : 0;
            const int n = int(num(2, 0));
            if (k == "ir") go(id), run(float(num(2, 1)));
            else if (k == "seguir") {  // va con alguien que lo lleva a algún sitio, hasta n s o hasta que se cumpla la variable
                const float until = float(num(2, 30));
                uint32_t owner = 0, index = 0;
                if (w.size() > 4 && !variable(w[3], owner, index)) why = "no hay variable " + w[3];
                for (float t = 0; t < until && why.empty(); t += 1) {
                    if (owner && rt.getRemoteVar(owner, index) >= std::atof(w[4].c_str())) break;
                    float a[3] = {}, b[3] = {};
                    const bool near = world.sameSpaceAsPlayer(id) && world.refPos(id, a) && world.refPos(P, b) &&
                                      std::hypot(a[0] - b[0], a[1] - b[1]) < 250;
                    if (!near) go(id);
                    run(1);
                }
            } else if (k == "entrar") {  // en un disparador
                go(id);
                if (!run(10, [&] { return world.playerInside(id); })) why = "no se entra";
                else run(1);
            } else if (k == "hablar") {
                std::vector<std::set<uint32_t>> goals(1);
                for (size_t i = 2; i < w.size(); ++i) {
                    if (w[i] == "+") {
                        goals.push_back({});
                        continue;
                    }
                    const std::set<uint32_t> g = goalInfos(w[i]);
                    if (g.empty()) why = "ninguna frase hace " + w[i];
                    goals.back().insert(g.begin(), g.end());
                }
                std::string path;
                if (why.empty() && !talk(id, goals, path)) why = "no se llega a la frase:" + path;
            } else if (k == "usar") {
                if (!world.sameSpaceAsPlayer(id)) go(id), run(1);
                else go(id), run(0.3f);
                buttons.clear();
                for (size_t i = 2; i < w.size(); ++i) buttons.push_back(std::atoi(w[i].c_str()));
                run(10, [&] { return !world.menuOpen() && !world.conversationWith(); });
                if (!world.enabled(id)) why = "no está";
                else if (world.isPassage(id)) world.useTeleportDoor(id);
                else world.activate(id);
                run(2);
            } else if (k == "matar") {
                // Al llegar puede que se vaya a donde le toca a esa hora: se le sigue
                for (int i = 0; i < 4 && !world.sameSpaceAsPlayer(id); ++i) go(id), run(1);
                world.combatHooks().kill(id, P);
                run(2);
            } else if (k == "limpiar") {  // limpiar [s] [Mision.var valor]: mata a lo que le ataca, también lo que va apareciendo
                const float until = float(num(1, 30));
                uint32_t owner = 0, index = 0;
                if (w.size() > 3 && !variable(w[2], owner, index)) why = "no hay variable " + w[2];
                for (float t = 0; t < until && why.empty(); t += 2) {
                    if (owner && rt.getRemoteVar(owner, index) >= std::atof(w[3].c_str())) break;
                    for (uint32_t a : world.actorsInPlayerCell())
                        if (a != P && world.enabled(a) && !world.isDead(a) && world.hostile(a, P)) world.combatHooks().kill(a, P);
                    run(2);
                }
            } else if (k == "golpear") {  // golpear Ref Arma: el aviso de que le ha dado con ella
                if (!world.sameSpaceAsPlayer(id)) go(id), run(1);
                f3::WorldEvents& ev = world;
                world.isActor(id) ? ev.actorHit(id, P, F(arg(2))) : ev.objectHit(id, P, F(arg(2)));
                run(2);
            } else if (k == "nota") cs.playNote(id), run(float(num(2, 20)));  // la escucha en el Pip-Boy
            else if (k == "poner") { if (!cs.itemCount(P, id)) call("AddItem", P, {arg(1), "1"}); cs.useItem(id), run(2); }
            else if (k == "dar") call("AddItem", P, {arg(1), std::to_string(n ? n : 1)}), run(0.5f);
            else if (k == "quitar") call("RemoveItem", P, {arg(1), std::to_string(n ? n : 1)}), run(0.5f);
            else if (k == "esperar") run(float(num(1, 5)));
            else if (k == "hora") {
                double left = num(1, 12) - world.hour();
                world.passTime(left <= 0 ? left + 24 : left);
                run(2);
            } else if (k == "horas") world.passTime(num(1, 24)), run(2);
            else if (k == "etapa") rt.setStage(q, uint16_t(n)), run(1);
            else if (k == "hecha") { if (!run(float(num(3, 30)), [&] { return rt.stageDone(q, uint16_t(n)); })) why = "etapa " + std::to_string(rt.getStage(q)); }
            else if (k == "nohecha") { if (rt.stageDone(q, uint16_t(n))) why = "ya está hecha"; }
            else if (k == "completa") { if (!run(30, [&] { return rt.completed(q); })) why = "etapa " + std::to_string(rt.getStage(q)); }
            else if (k == "corre") { if (!run(10, [&] { return rt.running(q); })) why = "está parada"; }
            else if (k == "parada") { if (!run(10, [&] { return !rt.running(q); })) why = "sigue"; }
            else if (k == "objetivo") { if (!run(5, [&] { return world.objectivesDone().count({q, uint32_t(n)}) != 0; })) why = "sin cumplir"; }
            else if (k == "visible") { if (!run(5, [&] { return world.objectivesShown().count({q, uint32_t(n)}) != 0 && !world.objectivesDone().count({q, uint32_t(n)}); })) why = "no se ve"; }
            else if (k == "oculto") { if (!run(5, [&] { return !world.objectivesShown().count({q, uint32_t(n)}); })) why = "se ve"; }
            else if (k == "var" || k == "es") {
                uint32_t owner = 0, index = 0;
                if (!variable(arg(1), owner, index)) why = "no existe " + arg(1);
                else if (k == "var") rt.setRemoteVar(owner, index, num(2, 0)), run(1);
                else if (!run(float(num(3, 30)), [&] { return rt.getRemoteVar(owner, index) == num(2, 0); })) why = "vale " + std::to_string(rt.getRemoteVar(owner, index));
            } else if (k == "tiene") { const int c = cs.itemCount(P, id); if (c < std::max(1, n)) why = "lleva " + std::to_string(c); }
            else if (k == "notiene") { const int c = cs.itemCount(P, id); if (c) why = "lleva " + std::to_string(c); }
            else if (k == "activo") { if (!run(20, [&] { return world.enabled(id); })) why = "desactivado"; }
            else if (k == "inactivo") { if (!run(20, [&] { return !world.enabled(id); })) why = "sigue activado"; }
            else if (k == "muerto") { if (!run(20, [&] { return world.isDead(id); })) why = "vive"; }
            else if (k == "vivo") { if (world.isDead(id)) why = "está muerto"; }
            else if (k == "abierta") { if (world.doorLocked(id) && call("GetOpenState", id, {}) != 1) why = "sigue cerrada con llave"; }
            else if (k == "cerrada") { if (!world.doorLocked(id)) why = "no está cerrada"; }
            else if (k == "aqui") { if (!run(60, [&] { return world.sameSpaceAsPlayer(id); })) why = "está en " + N(world.refCell(id)); }
            else if (k == "karma") { const double d = world.actorValue(P, av::Karma) - karma0; if (d != num(1, 0)) why = "ha cambiado " + std::to_string(int(d)); }
            else if (k == "xp") { const double d = world.actorValue(P, av::XP) - xp0; if (d < num(1, 0)) why = "ha ganado " + std::to_string(int(d)); }
            else if (k == "chapas") { const int d = caps() - caps0; if (d != int(num(1, 0))) why = "ha ganado " + std::to_string(d); }
            else if (k == "fn") {
                const double v = call(arg(1), F(arg(2)), Words(w.begin() + std::min<size_t>(3, w.size()), w.end()));
                if (!view.quiet) std::printf("      = %g\n", v);
                run(1);
            }  // fn Funcion sobre quién (o -) argumentos
            else why = "paso desconocido";
            // En mitad de una charla no se guarda, como en el juego: salir de ella sería contestar algo que la ruta no ha elegido
            if (saving && why.empty() && !world.conversationWith() && run(20, [&] { return world.canSave() || world.conversationWith(); }) &&
                !world.conversationWith() && world.canSave()) {
                const std::vector<uint8_t> now = world.saveGame();
                if (!world.loadGame(now, &err)) why = "no se carga lo guardado: " + err;
                run(0.5f);
            }
        }
        if (!out.empty() && why.empty()) {
            if (!run(30, [&] { return world.canSave(); })) why = "no se puede guardar";
            // Para seguirla en "partida --escena" o en las gafas, con la sección del combate del motor
            CombatWorld real(esm, data);
            if (fighting) h.combat = &real, world.setHooks(h);
            const std::vector<uint8_t> now = world.saveGame();
            std::ofstream f(out, std::ios::binary);
            if (!f.write(reinterpret_cast<const char*>(now.data()), std::streamsize(now.size()))) why = "no se puede escribir " + out;
        }
        const Quest* main = db.questByEdid(route.quest);
        std::printf("%-4s %s %s (etapa %d, %+d PE, %+d karma, %+d chapas)%s\n", why.empty() ? "OK" : "MAL", route.quest.c_str(), route.label.c_str(),
                    main ? rt.getStage(main->formId) : -1, int(world.actorValue(P, av::XP) - xp0), int(world.actorValue(P, av::Karma) - karma0), caps() - caps0,
                    why.empty() ? "" : ("\n       en «" + join(route.steps[at ? at - 1 : 0]) + "»: " + why).c_str());
        for (const auto& [f, times] : world.unsupported()) std::printf("       sin hacer: %s x%d\n", f.c_str(), times);
        failed += !why.empty();
    }
    std::printf("%d recorridos, %d mal\n", done, failed);
    return failed ? 1 : 0;
}
