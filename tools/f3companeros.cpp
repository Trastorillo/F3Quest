// f3info companeros <esm> <partida.f3q> [Nombre]: (con los DLC, como el juego; F3_SIN_DLC=1 sin ellos) prueba en el PC a los compañeros (Dogmeat y los contratables) sobre
// una partida de verdad (ya fuera del Refugio). Para cada uno: el jugador va a donde está, le habla y elige las
// opciones que llevan a contratarlo (las que acaban en SetPlayerTeammate 1); después le sigue al cruzar una puerta,
// espera, cambia de táctica, intercambia y se le despide. Cada comprobación dice OK o MAL.
// Si una condición del juego no deja contratarlo (karma, chapas, una misión), se dice cuál y se fuerza con --forzar.
// --limites: al revés, con el karma que no quiere o con otro seguidor ya contratado no se le tiene que poder contratar.
// Aquí solo hay EditorID; los textos y los datos son los del usuario.
#include <algorithm>
#include <cstdlib>
#include <cmath>
#include <cstdio>
#include <deque>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "data/game_files.h"
#include "script/bytecode.h"
#include "script/opcodes.h"
#include "world/character.h"
#include "world/game_world.h"
#include "world/player_stats.h"

using namespace f3;

namespace {

constexpr uint32_t P = CharacterSystem::kPlayerRef;

struct View : GameView {
    bool quiet = true;
    std::vector<std::string> lines;
    void log(const std::string& s) override {
        lines.push_back(s);
        if (!quiet) std::printf("      | %s\n", s.c_str());
    }
};

int bad = 0;
void check(const std::string& what, bool ok, const std::string& extra = "") {
    std::printf("%-4s %s%s%s\n", ok ? "OK" : "MAL", what.c_str(), extra.empty() ? "" : ": ", extra.c_str());
    bad += !ok;
}

uint16_t opOf(const char* name) {
    for (uint32_t op = 0; op < 0x1400; ++op)
        if (const char* s = opcodeName(uint16_t(op)); s && std::string(s) == name) return uint16_t(op);
    return 0;
}

// Un compañero: su referencia, lo que hay que hacer para que se le pueda contratar (si el juego pide algo)
struct Companion {
    const char* label;
    const char* ref;
    const char* arrive = nullptr;  // dónde tiene que ir el jugador antes (un disparador que lo hace aparecer)
    // Lo que el juego pide antes, como lo tendría el jugador: "dar:Objeto:n", "karma:n", "etapa:Mision:n" y
    // "parar:Mision", "var:Ref:indice:valor" y "hablar:Ref:texto" (hablar con alguien hasta una frase cuyo guion lleve ese texto: comprar a Clover)
    std::vector<const char*> setup = {};
    bool temporary = false;  // solo en su misión (Sydney): sin intercambiar ni despedirse
    std::set<std::string> waitTopics = {"FollowersWait", "DogmeatWait"};  // la orden de esperar
    std::set<std::string> goTopics = {"FollowersLetsGo"};                // y la de volver a seguir
    bool puppy = false;  // Broken Steel: muerto Dogmeat, con la ventaja de los cachorros vuelve uno
};
const Companion kAll[] = {
    {"Dogmeat", "DogmeatREF", "FFEU255DogmeatTriggerREF"},
    // Broken Steel (DLC03CreatorQuestScript, en modo menú): Dogmeat muerto, el jugador con «Puppies!» y a más de
    // 8000 unidades: un cachorro (el mismo DogmeatREF, resucitado) vuelve a ir con él
    {"Cachorro", "DogmeatREF", "FFEU255DogmeatTriggerREF", {}, false, {"FollowersWait", "DogmeatWait"},
     {"FollowersLetsGo"}, true},
    {"Charon", "CharonRef", nullptr, {"dar:FollowersCharonContract:1"}},
    {"Fawkes", "MQ08FawkesRef", nullptr, {"var:MQ08FawkesRef:9:1", "etapa:MQ09:1", "parar:MQ09", "karma:1000"}},
    {"Jericho", "JerichoRef", nullptr, {"dar:Caps001:1000", "karma:-1000"}},
    {"Clover", "CloverREF", nullptr, {"dar:Caps001:2000", "karma:-1000", "var:EulogyJonesRef:4:1", "hablar:EulogyJonesRef:CloverREF"}},
    {"Butch", "ButchRef", nullptr, {"etapa:MS16:200", "karma:0"}},
    {"Cross", "StarPaladinCrossREF", nullptr, {"karma:1000"}},
    {"RL-3", "RL3REF", nullptr, {"dar:Caps001:2000", "karma:0", "hablar:FFER54NPC1REF:RL3"}},
    // Espera con "Espera aquí" (MS15TLSydneyWaitHere) y vuelve a seguirle al despedirse de ella (GOODBYE)
    {"Sydney", "MS15SydneyRef", "MS15MutantWaveActivatorRef", {"etapa:MS15:10"}, true, {"MS15TLSydneyWaitHere"},
     {"GOODBYE"}},
};

}  // namespace

int companerosCommand(int argc, char** argv) {
    if (argc < 4) return 2;
    std::string only;
    bool force = false, verbose = false, limits = false;
    for (int i = 4; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--forzar") force = true;
        else if (a == "--detalle") verbose = true;
        else if (a == "--limites") limits = true;
        else only = a;
    }
    EsmFile esm;
    QuestDb db;
    std::string err;
    if (!loadGame(esm, argv[2], &err) || !db.load(esm, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
    std::vector<uint8_t> save;
    {
        FILE* f = std::fopen(argv[3], "rb");
        if (!f) { std::fprintf(stderr, "no se puede leer %s\n", argv[3]); return 1; }
        uint8_t buf[65536];
        while (size_t n = std::fread(buf, 1, sizeof buf, f)) save.insert(save.end(), buf, buf + n);
        std::fclose(f);
    }
    auto F = [&](const std::string& e) -> uint32_t {
        const Record* r = esm.byEditorId(e);
        return r ? r->formId : 0;
    };
    auto N = [&](uint32_t id) -> std::string {
        const Record* r = id ? esm.byFormId(id) : nullptr;
        std::string e = r ? esm.editorId(*r) : "";
        char b[16];
        std::snprintf(b, sizeof b, "%08X", id);
        return e.empty() ? b : e;
    };
    ScriptNames names;
    names.function = [](uint16_t op) -> std::string { const char* s = opcodeName(op); return s ? s : ""; };
    names.form = [&](uint32_t id) { return N(id); };
    auto scriptText = [&](const DialogInfo& in) {
        return disassemble(in.beginScript, names) + "\n" + disassemble(in.endScript, names);
    };

    // Temas que llevan a una INFO cuyo guion cumple 'goal': distancia en el grafo de opciones (TCLT)
    auto distances = [&](const std::function<bool(const std::string&)>& goal, std::set<std::string> edids = {}) {
        std::map<uint32_t, int> dist;
        std::map<uint32_t, std::vector<uint32_t>> from;  // tema -> temas que lo ofrecen
        std::deque<uint32_t> q;
        for (const auto& [id, t] : db.topics)
            for (uint32_t i : t.infos) {
                const auto it = db.infos.find(i);
                if (it == db.infos.end()) continue;
                for (uint32_t c : it->second.choices) from[c].push_back(id);
                for (uint32_t c : it->second.linkFrom) from[id].push_back(c);
                if (!dist.count(id) && (edids.count(t.edid) || goal(scriptText(it->second)))) dist[id] = 0, q.push_back(id);
            }
        while (!q.empty()) {
            uint32_t t = q.front();
            q.pop_front();
            for (uint32_t p : from[t])
                if (!dist.count(p)) dist[p] = dist[t] + 1, q.push_back(p);
        }
        return dist;
    };
    const auto toHire = distances([](const std::string& s) { return s.find("SetPlayerTeammate 1") != std::string::npos; });

    const uint16_t opMoveTo = opOf("MoveTo");
    int tested = 0;
    // Lo que se prueba: cada compañero entero, o con --limites lo que le impide ir con el jugador (el karma que no
    // quiere, otro seguidor ya contratado): entonces no se le tiene que poder contratar
    struct Trial {
        Companion c;
        std::string why;  // vacío: contratarle y todo lo demás
        std::vector<std::string> steps;
    };
    std::vector<Trial> trials;
    for (const Companion& c : kAll) {
        std::vector<std::string> base(c.setup.begin(), c.setup.end());
        if (!limits) {
            trials.push_back({c, "", base});
            continue;
        }
        for (const std::string& st : base)
            if (st.rfind("karma:", 0) == 0) {
                const int k = std::atoi(st.c_str() + 6);
                for (int other : {1000, 0, -1000}) {
                    if ((k > 0) == (other > 0) && (k < 0) == (other < 0)) continue;
                    std::vector<std::string> v = base;
                    for (std::string& x : v)
                        if (x == st) x = "karma:" + std::to_string(other);
                    trials.push_back({c, "karma " + std::to_string(other), v});
                }
            }
        // Dogmeat va aparte del otro seguidor; el diálogo de Fawkes en Raven Rock (FollowersHireFawkes) no lo mira,
        // así que en el juego también se le contrata con otro; Sydney va por su misión, no como seguidora
        if (std::string(c.label) != "Dogmeat" && std::string(c.label) != "Fawkes" && !c.temporary && !c.puppy) {
            std::vector<std::string> v = base;
            v.insert(v.begin(), "var:Followers:24:1");
            trials.push_back({c, "ya hay otro seguidor", v});
        }
    }
    for (const Trial& trial : trials) {
        const Companion& c = trial.c;
        if (!only.empty() && only != c.label) continue;
        const uint32_t who = F(c.ref);
        std::printf("== %s (%s)%s\n", c.label, c.ref, trial.why.empty() ? "" : (" con " + trial.why).c_str());
        if (!who) { check("está en el ESM", false); continue; }
        ++tested;
        View view;
        view.quiet = !verbose;
        GameWorld world(esm, db, view);
        CharacterSystem cs(esm);
        if (!cs.load(&err)) return 1;
        cs.attachQuests(&db, &world.objectivesShown(), &world.objectivesDone());
        GameHooks h;
        h.actors = &cs;
        h.character = &cs;
        world.setHooks(h);
        if (!world.loadGame(save, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
        world.cellReady(true);
        std::set<uint32_t> tried;  // temas ya elegidos con este compañero
        uint32_t talkingTo = who;  // con quién habla la prueba: las demás conversaciones se cierran
        std::function<bool()> stopWhen;  // la conversación se deja en cuanto esto se cumple
        bool closing = true;  // la conversación que hubiera al cargar se cierra
        auto run = [&](float secs) {
            for (float t = 0; t < secs; t += 0.1f) {
                world.tick(0.1f);
                cs.tick(0.1f);
                if (world.hookMenuOpen() && cs.menus().open()) cs.closeMenu();
                if (world.menuOpen() && !world.hookMenuOpen() && world.menu().kind != MessageBox::kDialogue)
                    world.pressButton(0);
                if ((closing || (talkingTo && world.conversationWith() && world.conversationWith() != talkingTo)) &&
                    world.menuOpen() && world.menu().kind == MessageBox::kDialogue)
                    world.pressButton(int(world.menu().buttons.size()) - 1);
            }
        };
        run(1);
        closing = false;
        auto moveTo = [&](uint32_t mover, uint32_t target) {
            ScriptCall call;
            call.op = opMoveTo;
            call.target = mover;
            call.explicitTarget = true;
            ScriptArg a;
            a.kind = ScriptArg::kForm;
            a.form = target;
            call.args.push_back(a);
            world.call(call);
            world.cellReady(true);
        };
        auto teammate = [&] { return world.call([&] { ScriptCall k; k.op = opOf("GetPlayerTeammate"); k.target = who; k.explicitTarget = true; return k; }()) != 0; };
        if (teammate()) std::printf("    (ya es compañero en la partida cargada)\n");
        // Una conversación: en cada menú, el botón más cerca del objetivo (o adiós si no hay ninguno)
        auto talkTo = [&](uint32_t who, const std::map<uint32_t, int>& toward, int maxMenus, bool explore) {
            talkingTo = who;
            std::string path;
            // Si ya le habla él (su paquete de diálogo), se sigue esa conversación; antes, que acabe la frase que
            // esté diciendo (la despedida de la conversación anterior la cierra)
            for (int i = 0; i < 100 && world.conversationWith() == who && !world.menuOpen(); ++i) run(0.1f);
            bool started = world.conversationWith() == who;
            for (int i = 0; i < 40 && !started && !(started = world.startConversation(who, 0)); ++i) {
                run(0.25f);  // está hablando o hay un menú: luego
                if (world.menuOpen() && world.menu().kind == MessageBox::kDialogue && world.conversationWith() != who)
                    world.pressButton(int(world.menu().buttons.size()) - 1);
            }
            if (!started) return std::string("(no habla)");
            for (int m = 0; m < 80 * maxMenus; ++m) {
                run(0.1f);
                if (!world.menuOpen() && !world.conversationWith()) break;
                if (!world.menuOpen() || world.menu().kind != MessageBox::kDialogue) continue;
                const std::vector<uint32_t>& topics = world.menuTopics();
                int best = -1, bestD = 1 << 30;
                for (size_t i = 0; i < topics.size(); ++i)
                    if (auto it = toward.find(topics[i]); it != toward.end() && it->second < bestD) best = int(i), bestD = it->second;
                std::string offered;
                for (uint32_t t : topics) offered += " " + N(t);
                if (best < 0) {
                    // Sin camino: se prueba un tema que aún no se haya elegido (las contrataciones en dos partes,
                    // como Charon, que antes tiene que ir a por Ahzrukhal); si no queda ninguno, adiós
                    best = int(topics.size()) - 1;
                    for (size_t i = 0; explore && i + 1 < topics.size(); ++i)
                        if (topics[i] && !tried.count(topics[i])) { best = int(i); break; }
                    path += " [sin camino:" + offered + "]";
                    if (best + 1 < int(topics.size())) path += " " + N(topics[size_t(best)]);
                } else {
                    path += " " + N(topics[size_t(best)]);
                }
                if (--maxMenus < 0 || (stopWhen && stopWhen())) {
                    world.pressButton(int(topics.size()) - 1);
                    break;
                }
                if (best >= 0 && size_t(best) < topics.size()) tried.insert(topics[size_t(best)]);
                world.pressButton(best);
            }
            run(1);
            return path;
        };
        auto talk = [&](const std::map<uint32_t, int>& toward, int maxMenus = 12, bool explore = false) {
            return talkTo(who, toward, maxMenus, explore);
        };
        auto call = [&](const char* fn, uint32_t target, std::vector<ScriptArg> args) {
            ScriptCall k;
            k.op = opOf(fn);
            k.target = target;
            k.explicitTarget = true;
            k.args = std::move(args);
            return world.call(k);
        };
        auto form = [](uint32_t f) { ScriptArg a; a.kind = ScriptArg::kForm; a.form = f; return a; };
        auto number = [](double v) { ScriptArg a; a.num = v; return a; };
        auto where = [&](uint32_t id) {
            float p[3] = {0, 0, 0};
            world.refPos(id, p);
            return N(world.refCell(id));
        };

        for (const std::string& stepText : trial.steps) {
            const char* step = stepText.c_str();
            std::vector<std::string> f;
            for (std::string x = step; ; ) {
                const size_t k = x.find(':');
                f.push_back(x.substr(0, k));
                if (k == std::string::npos) break;
                x = x.substr(k + 1);
            }
            if (f[0] == "dar") call("AddItem", P, {form(F(f[1])), number(std::atof(f[2].c_str()))});
            else if (f[0] == "karma") cs.setAV(P, av::Karma, std::atof(f[1].c_str()));
            else if (f[0] == "var") world.setScriptVar(F(f[1]), uint32_t(std::atoi(f[2].c_str())), std::atof(f[3].c_str()));
            else if (f[0] == "parar") world.stopQuest(F(f[1]));
            else if (f[0] == "etapa") world.setQuestStage(F(f[1]), std::atoi(f[2].c_str()));
            else if (f[0] == "hablar") {
                const uint32_t seller = F(f[1]);
                const std::string text = f[2];
                talkingTo = seller;  // las demás conversaciones (alguna que viniera en la partida) se cierran
                run(5);
                std::string p2;
                for (int i = 0; i < 3 && p2.find(text) == std::string::npos; ++i) {
                    moveTo(P, seller);  // se habrá movido (su paquete)
                    run(0.5f);
                    p2 += talkTo(seller, distances([&](const std::string& s) { return s.find(text) != std::string::npos; }), 12, true);
                }
                std::printf("    con %s (en %s; el jugador en %s%s):%s\n", f[1].c_str(), where(seller).c_str(), where(P).c_str(),
                            world.sameSpaceAsPlayer(seller) ? "" : ", otro sitio", p2.c_str());
                talkingTo = who;
            }
            run(1);
        }
        if (c.arrive) {
            moveTo(P, F(c.arrive));
            // El encuentro: aquí no se pelea de verdad; los que pelean contra él caen
            for (int i = 0; i < 40; ++i) {
                run(0.5f);
                for (int k = 0; k < 8; ++k)
                    if (uint32_t e = world.combatHooks().combatTarget(who)) world.combatHooks().kill(e, who);
                // y los que van a por el jugador (las oleadas de supermutantes de la rotonda, con Sydney)
                for (uint32_t e : world.actorsInPlayerCell())
                    if (e != who && !world.combatHooks().isDead(e) &&
                        (world.combatHooks().combatTarget(e) == P || world.hostile(e, P)))
                        world.combatHooks().kill(e, P);
                if (world.menuOpen() && world.menu().kind == MessageBox::kDialogue && world.conversationWith() != who)
                    world.pressButton(int(world.menu().buttons.size()) - 1);
            }
        }
        std::printf("    en %s%s\n", where(who).c_str(), world.enabled(who) ? "" : " (desactivado)");
        moveTo(P, who);
        run(2);
        if (!world.sameSpaceAsPlayer(who)) moveTo(P, who), run(0.5f);  // se ha ido mientras (su horario)
        check("el jugador llega a su lado", world.sameSpaceAsPlayer(who), where(P));
        // Hasta cuatro conversaciones, con tiempo entre ellas para lo que haga (ir a por alguien y volver)
        // Sydney ya es aliada en la pelea de la rotonda; contratada es cuando además le sigue
        auto hired = [&] { return teammate() && (!c.temporary || world.followsPlayer(who)); };
        for (int round = 0; round < 4 && !hired(); ++round) {
            if (round) {
                run(40);
                moveTo(P, who);
                for (int i = 0; i < 20 && world.conversationWith() != who; ++i) run(0.5f);
            }
            stopWhen = hired;
            std::string path = talk(toHire, 12, true);
            stopWhen = nullptr;
            std::printf("    diálogo:%s\n", path.c_str());
        }
        std::string path;
        if (!teammate() && force) {
            // El juego pide algo que aquí no se tiene: se ejecuta el guion de la INFO que lo contrata
            std::printf("    (se fuerza la contratación)\n");
            for (const auto& [id, d] : toHire)
                if (d == 0)
                    for (uint32_t i : db.topics.at(id).infos) {
                        const DialogInfo& in = db.infos.at(i);
                        bool mine = false;
                        for (const Condition& k : in.conditions)
                            if (opcodeName(uint16_t(0x1000 + k.function)) && std::string(opcodeName(uint16_t(0x1000 + k.function))) == "GetIsID" && k.param1 == world.baseOf(who)) mine = true;
                        if (mine && !teammate()) world.runInfoScript(in, who);
                    }
            run(1);
        }
        if (!trial.why.empty()) {
            check("no se le puede contratar", !teammate(), "paquete " + N(world.currentPackage(who)));
            continue;
        }
        check("se le contrata hablando", hired(), "paquete " + N(world.currentPackage(who)));
        if (!hired()) continue;
        if (c.puppy) {
            const uint32_t perk = F("DLC03Puppies"), msg = F("DLC03StartMessage"), far = F("CharonRef");
            if (!perk || !msg) {
                std::printf("    (sin Broken Steel: no hay cachorros)\n");
                continue;
            }
            world.killActor(who, P);
            run(1);
            cs.addPerk(perk);
            moveTo(P, far);  // lejos: el Inframundo
            run(2);
            float dp[3], pp[3];
            world.refPos(who, dp);
            world.refPos(P, pp);
            std::printf("    Dogmeat muerto; el jugador en %s, a %.0f\n", where(P).c_str(),
                        world.sameSpaceAsPlayer(who) ? std::hypot(dp[0] - pp[0], dp[1] - pp[1]) : -1.0f);
            for (int i = 0; i < 5 && world.combatHooks().isDead(who); ++i) {  // modo menú (un aviso abierto)
                ScriptCall k;
                k.op = opOf("ShowMessage");
                ScriptArg a;
                a.kind = ScriptArg::kForm;
                a.form = msg;
                k.args.push_back(a);
                world.call(k);
                run(0.5f);
            }
            check("vuelve un cachorro", !world.combatHooks().isDead(who) && world.enabled(who) && teammate(),
                  world.refName(who) + " en " + where(who));
            // se va a esperar fuera del Refugio 101 (FollowersDogmeatFiredWaitV101)
            for (int i = 0; i < 40 && teammate(); ++i) run(0.5f);
            run(1);
            check("espera fuera del Refugio 101", !teammate() && !world.followsPlayer(who),
                  N(world.currentPackage(who)) + ", en " + where(who));
            // El jugador va a por él y lo contrata hablando, como a Dogmeat
            moveTo(P, who);
            run(2);
            for (int round = 0; round < 3 && !hired(); ++round) {
                stopWhen = hired;
                std::string path = talk(toHire, 12, true);
                stopWhen = nullptr;
                std::printf("    diálogo:%s\n", path.c_str());
                run(2);
            }
            run(3);
            check("se contrata al cachorro hablando", hired() && world.followsPlayer(who), N(world.currentPackage(who)));
            continue;
        }
        run(3);
        const uint32_t pack = world.currentPackage(who);
        check("sigue al jugador", world.followsPlayer(who), N(pack));
        // Cruzar una puerta: tiene que llegar a la otra celda
        auto doors = world.doorsHere();
        uint32_t door = 0;
        for (auto& [d, cell] : doors)
            if (cell && cell != world.refCell(P) && !world.doorLocked(d)) { door = d; break; }
        if (door) {
            const uint32_t before = world.refCell(P);
            world.crossDoor(door);
            world.cellReady(true);
            run(4);
            check("cruza la puerta con el jugador", world.refCell(P) != before && world.refCell(who) == world.refCell(P),
                  N(door) + ": jugador en " + where(P) + ", " + c.label + " en " + where(who));
        } else {
            std::printf("    (no hay puerta abierta para probar)\n");
        }
        // Esperar y volver a seguir
        const auto toWait = distances([](const std::string&) { return false; }, c.waitTopics);
        path = talk(toWait);
        run(3);
        std::printf("    diálogo:%s\n", path.c_str());
        float p0[3], p1[3];
        world.refPos(who, p0);
        float pp[3];
        world.refPos(P, pp);
        const float away[3] = {pp[0] + 600, pp[1], pp[2]};
        world.setPlayerPos(away, 0);
        run(5);
        world.refPos(who, p1);
        check("espera donde se le dice", !world.followsPlayer(who) && std::hypot(p1[0] - p0[0], p1[1] - p0[1]) < 60,
              N(world.currentPackage(who)));
        const auto toGo = distances([](const std::string&) { return false; }, c.goTopics);
        moveTo(P, who);
        path = talk(toGo);
        run(3);
        std::printf("    diálogo:%s\n", path.c_str());
        check("vuelve a seguirle", world.followsPlayer(who), N(world.currentPackage(who)));
        // Wait <paquete> (las órdenes de los guiones, Cherry o el doctor Li): parado en su paquete hasta StopWaiting
        {
            const uint32_t pk = world.currentPackage(who);
            auto waitCall = [&](const char* fn) {
                ScriptCall k;
                k.op = opOf(fn);
                k.target = who;
                k.explicitTarget = true;
                ScriptArg a;
                a.kind = ScriptArg::kForm;
                a.form = pk;
                k.args.push_back(a);
                world.call(k);
            };
            waitCall("Wait");
            {  // se guarda y se vuelve a cargar: la espera va en la partida
                std::string e2;
                const std::vector<uint8_t> bytes = world.saveGame();
                if (!world.loadGame(bytes, &e2)) std::printf("    (no se pudo volver a cargar: %s)\n", e2.c_str());
                world.cellReady(true);
            }
            float w0[3], w1[3], q[3];
            world.refPos(who, w0);
            world.refPos(P, q);
            const float far[3] = {q[0] + 600, q[1], q[2]};
            world.setPlayerPos(far, 0);
            run(5);
            world.refPos(who, w1);
            const float still = std::hypot(w1[0] - w0[0], w1[1] - w0[1]);
            world.refPos(P, q);  // donde ha quedado el jugador (puede haber caído)
            const float before = std::hypot(w1[0] - q[0], w1[1] - q[1]);
            waitCall("StopWaiting");
            float after = before;
            for (int i = 0; i < 20 && after >= 450; ++i) {  // por la malla puede dar un rodeo
                run(1);
                world.refPos(who, w1);
                world.refPos(P, q);
                after = std::hypot(w1[0] - q[0], w1[1] - q[1]);
            }
            check("Wait y StopWaiting", still < 60 && after < 450,
                  "se movió " + std::to_string(int(still)) + " esperando; luego de " + std::to_string(int(before)) +
                      " a " + std::to_string(int(after)) + " del jugador");
            moveTo(P, who);
            run(1);
        }
        if (c.ref == std::string("DogmeatREF")) {
            // Buscar algo: va a por ello, vuelve y se lo da al jugador
            const auto toFind = distances([](const std::string&) { return false; }, {"DogmeatSearchAmmo"});
            // Munición en el suelo, a unos metros
            const uint32_t ammo = F("Ammo10mm");
            {
                ScriptCall k;
                k.op = opOf("PlaceAtMe");
                k.target = P;
                k.explicitTarget = true;
                ScriptArg f, n;
                f.kind = ScriptArg::kForm;
                f.form = ammo;
                n.num = 1;
                k.args = {f, n};
                world.call(k);
            }
            const double had = cs.itemCount(P, ammo);
            const size_t from = view.lines.size();
            path = talk(toFind);
            std::printf("    diálogo:%s\n", path.c_str());
            bool took = false, gave = false;
            for (int i = 0; i < 120 && !gave; ++i) {
                run(0.5f);
                if (world.menuOpen() && world.menu().kind == MessageBox::kDialogue) world.pressButton(int(world.menu().buttons.size()) - 1);
                for (size_t k = from; k < view.lines.size(); ++k) {
                    took |= view.lines[k].find("DogmeatREF coge") != std::string::npos;
                    gave = cs.itemCount(P, ammo) > had;
                }
            }
            std::string got;
            for (size_t k = from; k < view.lines.size(); ++k)
                if (view.lines[k].find(" coge ") != std::string::npos) got = view.lines[k];
            check("busca algo y se lo trae", took && gave, got);
            run(3);
        }
        if (c.temporary) continue;  // Sydney: ni intercambio ni despedida (se va sola al acabar su misión)
        // Intercambiar
        const auto toTrade = distances([](const std::string& s) { return s.find("OpenTeammateContainer") != std::string::npos; });
        bool opened = false;
        if (world.startConversation(who, 0)) {
            for (int m = 0; m < 400 && !opened; ++m) {
                world.tick(0.1f);
                cs.tick(0.1f);
                if (cs.menus().open()) opened = true;
                if (world.menuOpen() && !world.hookMenuOpen() && world.menu().kind == MessageBox::kDialogue) {
                    const auto& topics = world.menuTopics();
                    int best = int(topics.size()) - 1, bestD = 1 << 30;
                    for (size_t i = 0; i < topics.size(); ++i)
                        if (auto it = toTrade.find(topics[i]); it != toTrade.end() && it->second < bestD) best = int(i), bestD = it->second;
                    world.pressButton(best);
                } else if (world.menuOpen() && !world.hookMenuOpen()) {
                    world.pressButton(0);
                }
            }
            if (opened) cs.closeMenu();
            run(2);
        }
        check("intercambia objetos", opened || c.ref == std::string("DogmeatREF"), opened ? "" : "no se abre su inventario");
        // Despedirlo
        const auto toFire = distances([](const std::string& s) { return s.find("SetPlayerTeammate 0") != std::string::npos; });
        path = talk(toFire);
        run(3);
        std::printf("    diálogo:%s\n", path.c_str());
        check("se le despide", !teammate() && !world.followsPlayer(who), N(world.currentPackage(who)) + ", en " + where(who));
    }
    std::printf("%d compañeros, %d comprobaciones mal\n", tested, bad);
    return bad ? 1 : 0;
}
