// f3info misiones <esm> <partida.f3q> [--detalle]: las reglas del motor de misiones y de las charlas entre personajes,
// contra las del original (ver MISIONES.md). Las misiones, temas y frases con que se prueba se inventan aquí, sin
// textos: del juego solo se usan sus personajes y sitios, en una partida ya fuera del Refugio. Cada una dice OK o MAL.
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <functional>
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
constexpr uint32_t kQuest = 0x00FFF001, kQuestScript = 0x00FFF002, kTopicA = 0x00FFF010, kTopicB = 0x00FFF011,
                   kInfoA = 0x00FFF020, kInfoB = 0x00FFF021, kTopicAlone = 0x00FFF012, kInfoAlone = 0x00FFF022,
                   kTopicDay = 0x00FFF013, kInfoDay = 0x00FFF023, kTopicFar = 0x00FFF014, kInfoFar = 0x00FFF024;

struct View : GameView {
    bool quiet = true;
    std::vector<uint32_t> spoken;
    void log(const std::string& s) override {
        if (!quiet) std::printf("      | %s\n", s.c_str());
    }
    float speak(const SpeechLine& l) override {
        spoken.push_back(l.info);
        return 1.5f;
    }
};

int bad = 0;
void check(const std::string& what, bool ok, const std::string& extra = "") {
    std::printf("%-4s %s%s%s\n", ok ? "OK" : "MAL", what.c_str(), extra.empty() ? "" : ": ", extra.c_str());
    bad += !ok;
}

uint16_t op(const char* name) {
    const uint16_t o = opcodeByName(name);
    if (!o) std::printf("(no existe la función %s)\n", name);
    return o;
}

void put16(std::vector<uint8_t>& v, uint32_t x) { v.push_back(uint8_t(x)), v.push_back(uint8_t(x >> 8)); }

// Guion de resultado de una línea: "SetStage kQuest n"
ScriptCode setStage(int n) {
    ScriptCode s;
    s.refs.push_back({false, kQuest});
    put16(s.code, op("SetStage"));
    put16(s.code, 10);
    put16(s.code, 2);  // dos parámetros
    s.code.push_back('r'), put16(s.code, 1);
    s.code.push_back('n'), put16(s.code, uint32_t(n)), put16(s.code, 0);
    return s;
}

// "set <dueño>.variable to 1.7", con una variable entera
ScriptCode setRemote(uint32_t owner, int index) {
    ScriptCode s;
    s.refs.push_back({false, owner});
    put16(s.code, 0x15);
    std::vector<uint8_t> d;
    d.push_back('r'), put16(d, 1);
    d.push_back('s'), put16(d, uint32_t(index));
    const std::string e = " 1.7";
    put16(d, uint32_t(e.size()));
    d.insert(d.end(), e.begin(), e.end());
    put16(s.code, uint32_t(d.size()));
    s.code.insert(s.code.end(), d.begin(), d.end());
    return s;
}

// "SetStage kQuest <dueño>.variable"
ScriptCode setStageFrom(uint32_t owner, int index) {
    ScriptCode s;
    s.refs = {{false, kQuest}, {false, owner}};
    put16(s.code, op("SetStage"));
    put16(s.code, 11);
    put16(s.code, 2);
    s.code.push_back('r'), put16(s.code, 1);
    s.code.push_back('r'), put16(s.code, 2);
    s.code.push_back('s'), put16(s.code, uint32_t(index));
    return s;
}

QuestStage stage(int index, uint8_t flags = 0, int then = -1) {
    QuestStage s;
    s.index = uint16_t(index);
    QuestLogEntry e;
    e.flags = flags;
    if (then >= 0) e.script = setStage(then);
    s.entries.push_back(e);
    return s;
}

Condition cond(const char* fn, uint32_t p1, float value, uint32_t runOn = 0) {
    Condition c;
    c.function = uint16_t(op(fn) - 0x1000);
    c.param1 = p1;
    c.value = value;
    c.runOn = runOn;
    return c;
}

void addInfo(QuestDb& db, uint32_t topic, uint32_t info, uint16_t flags, uint8_t next, int endStage,
             std::vector<uint32_t> choices = {}, std::vector<uint32_t> from = {}) {
    DialogTopic& t = db.topics[topic];
    t.formId = topic;
    t.type = kTopicTopic;
    t.quests = {kQuest};
    t.infos = {info};
    DialogInfo& in = db.infos[info];
    in.formId = info;
    in.topic = topic;
    in.quest = kQuest;
    in.flags = flags;
    in.nextSpeaker = next;
    Response r;
    r.number = 1;
    r.text = "...";
    in.responses = {r};
    in.choices = std::move(choices);
    in.linkFrom = std::move(from);
    if (endStage >= 0) in.endScript = setStage(endStage);
}

// Sin mundo: para probar el motor de misiones solo
struct Nobody : WorldHost {
    double call(const ScriptCall&) override { return 0; }
};

}  // namespace

int misionesCommand(int argc, char** argv) {
    if (argc < 4) return 2;
    const bool verbose = argc > 4 && !std::strcmp(argv[4], "--detalle");
    EsmFile esm;
    QuestDb db;
    std::string err;
    if (!loadGame(esm, argv[2], &err) || !db.load(esm, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
    std::vector<uint8_t> save;
    if (FILE* f = std::fopen(argv[3], "rb")) {
        uint8_t buf[65536];
        while (size_t n = std::fread(buf, 1, sizeof buf, f)) save.insert(save.end(), buf, buf + n);
        std::fclose(f);
    } else {
        std::fprintf(stderr, "no se puede leer %s\n", argv[3]);
        return 1;
    }
    auto F = [&](const char* e) -> uint32_t {
        const Record* r = esm.byEditorId(e);
        if (!r) std::printf("(no está %s)\n", e);
        return r ? r->formId : 0;
    };

    // La misión de prueba
    Quest q;
    q.formId = kQuest;
    q.edid = "F3InfoPrueba";
    q.flags = 0;
    q.stages = {stage(5), stage(10), stage(20, 0x01, 25), stage(25), stage(30), stage(40), stage(50), stage(60, 0x02), stage(70)};
    for (int i : {10, 20, 30}) {
        QuestObjective o;
        o.index = i;
        q.objectives.push_back(o);
    }
    db.quests[kQuest] = q;
    addInfo(db, kTopicA, kInfoA, 0x08, 0, 30, {kTopicB});
    addInfo(db, kTopicB, kInfoB, 0x08, 0, 40, {}, {kTopicA});
    addInfo(db, kTopicAlone, kInfoAlone, 0, 0, -1, {}, {kTopicA});
    addInfo(db, kTopicDay, kInfoDay, 0x100, 0, -1);
    addInfo(db, kTopicFar, kInfoFar, 0, 0, 50);

    std::printf("== Etapas\n");
    {
        Nobody host;
        QuestRuntime rt(esm, db, &host);
        rt.setStage(kQuest, 10);
        rt.setStage(kQuest, 11);
        check("SetStage de una etapa que no existe no cambia GetStage", rt.getStage(kQuest) == 10, std::to_string(rt.getStage(kQuest)));
        check("ni arranca otra vez nada ni se da por hecha", !rt.stageDone(kQuest, 11));
        rt.setStage(kQuest, 20);
        check("la etapa que completa la misión corre su guion", rt.stageDone(kQuest, 25));
        check("la misión queda completada", rt.completed(kQuest));
        check("completarla no la para: sigue corriendo", rt.running(kQuest));
        rt.stopQuest(kQuest);
        rt.setStage(kQuest, 30);
        check("SetStage no vuelve a arrancar una misión acabada y parada", !rt.running(kQuest));
        rt.resetQuest(kQuest);
        rt.setStage(kQuest, 60);
        check("una misión fallida cuenta como completada", rt.completed(kQuest));
        check("y tampoco se para", rt.running(kQuest));
        rt.setRemoteVar(kQuest, 3, 7);
        rt.resetQuest(kQuest);
        check("ResetQuest: sin etapa, sin variables, parada y sin completar",
              rt.getStage(kQuest) <= 0 && !rt.stageDone(kQuest, 60) && rt.getRemoteVar(kQuest, 3) == 0 &&
                  !rt.running(kQuest) && !rt.completed(kQuest));
        ScriptLocals none;
        rt.runResultScript(setRemote(kQuest, 3), P, "prueba");
        check("una variable entera de otra misión guarda un entero", rt.getRemoteVar(kQuest, 3) == 1,
              std::to_string(rt.getRemoteVar(kQuest, 3)));
    }

    std::printf("== Parámetros\n");
    {
        Nobody host;
        QuestRuntime rt(esm, db, &host);
        rt.setRemoteVar(kQuest, 3, 30);
        check("«misión.variable» como parámetro da su valor", (rt.runResultScript(setStageFrom(kQuest, 3), P, "prueba"), rt.stageDone(kQuest, 30)));
        // ShowMessage <mensaje> con dos números para el texto: uno del guion y otro de otra misión
        ScriptCode sc;
        sc.refs.push_back({false, kQuest});
        std::vector<uint8_t> d;
        put16(d, 1), d.push_back('r'), put16(d, 1);
        put16(d, 2), d.push_back('s'), put16(d, 5), d.push_back('r'), put16(d, 1), d.push_back('s'), put16(d, 3);
        put16(d, 0), put16(d, 0);
        ScriptLocals locals;
        locals.v[5] = 12;
        const auto args = decodeArgs(op("ShowMessage"), d.data(), uint16_t(d.size()), sc, locals, rt);
        check("ShowMessage recibe los números de su texto", args.size() == 3 && args[1].num == 12 && args[2].num == 30, std::to_string(args.size()));
    }

    std::printf("== Condiciones\n");
    {
        uint8_t raw[20] = {};
        raw[0] = 0x02;  // == , sobre el objetivo
        const uint16_t fn = uint16_t(op("GetDead") - 0x1000);
        std::memcpy(raw + 8, &fn, 2);
        SubRecord s{};
        s.data = raw;
        s.size = 20;
        Condition c;
        check("las condiciones cortas (20 bytes) dicen si van sobre el objetivo", readCondition(s, c) && c.runOn == 1);
        raw[0] = 0x08;
        Condition d;
        check("o sobre una referencia", readCondition(s, d) && d.runOn == 2);
    }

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
    auto run = [&](float secs, const std::function<bool()>& until = {}) {
        for (float t = 0; t < secs && !(until && until()); t += 0.1f) {
            world.tick(0.1f);
            cs.tick(0.1f);
            if (world.hookMenuOpen() && cs.menus().open()) cs.closeMenu();
            if (world.menuOpen() && !world.hookMenuOpen())
                world.pressButton(world.menu().kind == MessageBox::kDialogue ? int(world.menu().buttons.size()) - 1 : 0);
        }
    };
    auto call = [&](const char* fn, uint32_t target, std::vector<uint32_t> forms, std::vector<double> nums = {}) {
        ScriptCall k;
        k.op = op(fn);
        k.target = target;
        k.explicitTarget = target != 0;
        for (uint32_t f : forms) {
            ScriptArg a;
            a.kind = ScriptArg::kForm;
            a.form = f;
            k.args.push_back(a);
        }
        for (double n : nums) {
            ScriptArg a;
            a.num = n;
            k.args.push_back(a);
        }
        return world.quests().call(k);
    };
    // Probar los valores del ESM sin contaminar la partida proporcionada, que puede estar en MQ11.
    {
        GameWorld fresh(esm, db, view);
        for (const char* id : {"PPBulkhead01Ref", "PPBulkhead02Ref"}) {
            ScriptCall cmd;
            cmd.op = op("GetOpenState");
            cmd.explicitTarget = true;
            cmd.target = F(id);
            check(std::string(id) + " empieza abierta", cmd.target && fresh.call(cmd) == 1);
            ScriptCall close = cmd;
            close.op = op("SetOpenState");
            close.args.emplace_back();
            close.args.back().num = 0;
            fresh.call(close);
            check(std::string(id) + " se puede cerrar por guion", fresh.call(cmd) == 3);
        }
    }
    auto go = [&](uint32_t where) {
        call("MoveTo", P, {where});
        world.cellReady(true);
        run(1);
    };
    QuestRuntime& rt = world.quests();

    std::printf("== Objetivos\n");
    {
        call("SetObjectiveDisplayed", 0, {kQuest}, {10, 1});
        check("enseñar un objetivo arranca su misión", rt.running(kQuest));
        call("SetObjectiveDisplayed", 0, {kQuest}, {99, 1});
        check("uno que no existe no se enseña", call("GetObjectiveDisplayed", 0, {kQuest}, {99}) == 0);
        call("SetObjectiveCompleted", 0, {kQuest}, {10, 1});
        call("SetObjectiveDisplayed", 0, {kQuest}, {10, 0});
        check("esconderlo lo deja sin cumplir", call("GetObjectiveCompleted", 0, {kQuest}, {10}) == 0);
        call("CompleteAllObjectives", 0, {kQuest});
        check("CompleteAllObjectives cumple también los no enseñados", call("GetObjectiveCompleted", 0, {kQuest}, {30}) == 1);
        call("CompleteQuest", 0, {kQuest});
        call("SetObjectiveCompleted", 0, {kQuest}, {30, 0});
        check("en una misión completada los objetivos ya no cambian", call("GetObjectiveCompleted", 0, {kQuest}, {30}) == 1);
        rt.resetQuest(kQuest);
        check("ResetQuest olvida los objetivos", call("GetObjectiveCompleted", 0, {kQuest}, {30}) == 0 &&
                                                       call("GetObjectiveDisplayed", 0, {kQuest}, {10}) == 0);
    }

    // Dos vecinos del bar de Megatón, con el jugador
    go(F("JerichoRef"));
    std::vector<uint32_t> two;
    for (uint32_t a : world.actorsHere())
        if (a != P && world.enabled(a) && !world.isCreature(a) && !world.isDead(a) && world.sameSpaceAsPlayer(a)) two.push_back(a);
    if (two.size() < 2) { check("hay dos personajes con el jugador", false); return 1; }
    const uint32_t one = two[0], other = two[1];
    float home[3];
    world.refPos(P, home);
    rt.startQuest(kQuest);

    std::printf("== Condiciones sobre alguien\n");
    check("sin nadie con quien pelear, la condición sobre él no se cumple",
          !evalConditions({cond("GetDead", 0, 0, 3)}, one, 0, rt));
    check("sin referencia enlazada, tampoco", !evalConditions({cond("GetDead", 0, 0, 4)}, one, 0, rt));
    {
        QuestTarget t;
        t.ref = one;
        t.conditions = {cond("GetIsReference", one, 1)};
        db.quests[kQuest].objectives[0].targets = {t};
        const auto on = world.objectiveTargets(kQuest, 10);
        check("el marcador de un objetivo pregunta por su destino, no por el jugador", on.size() == 1);
    }

    std::printf("== Charlas entre personajes\n");
    auto talk = [&](uint32_t topic) {
        for (int i = 0; i < 600 && world.combatHooks().isDead(one) == false; ++i) {
            view.spoken.clear();
            call("StartConversation", one, {other, topic});
            if (!view.spoken.empty() && view.spoken.back() != 0) {
                for (uint32_t s : view.spoken)
                    if (s == kInfoA) return true;
            }
            run(0.1f);
        }
        return false;
    };
    check("empieza", talk(kTopicA));
    check("los guiones inmediatos de toda la charla ya han corrido", rt.stageDone(kQuest, 30) && rt.stageDone(kQuest, 40));
    std::vector<uint8_t> half;
    if (world.canSave()) half = world.saveGame();
    run(4);
    check("la contesta el otro", std::count(view.spoken.begin(), view.spoken.end(), kInfoB) == 1);
    if (half.empty()) check("se puede guardar a mitad de la charla", false);
    else {
        view.spoken.clear();
        check("se guarda y se carga a mitad de la charla", world.loadGame(half, &err), err);
        world.cellReady(true);
        run(5);
        check("y sigue donde iba, sin repetir", std::count(view.spoken.begin(), view.spoken.end(), kInfoB) == 1);
    }
    auto sayTo = [&](uint32_t who, uint32_t to, uint32_t topic, uint32_t info) {
        for (int i = 0; i < 100; ++i) {
            view.spoken.clear();
            call("SayTo", who, {to, topic});
            if (std::count(view.spoken.begin(), view.spoken.end(), info)) return true;
            run(0.1f);
        }
        return false;
    };
    check("una respuesta (TCLF) no se dice suelta entre personajes", !sayTo(one, other, kTopicAlone, kInfoAlone));
    check("una frase de una vez al día se dice", sayTo(one, other, kTopicDay, kInfoDay));
    run(4);
    check("y no se repite el mismo día", !sayTo(one, other, kTopicDay, kInfoDay));
    check("pero otro personaje sí la dice", sayTo(other, one, kTopicDay, kInfoDay));
    run(4);
    {
        if (world.canSave()) half = world.saveGame();
        world.loadGame(half, &err);
        world.cellReady(true);
        run(1);
        check("tampoco tras guardar y cargar", !sayTo(one, other, kTopicDay, kInfoDay));
        world.advanceHours(25);
        check("y al día siguiente, sí", sayTo(one, other, kTopicDay, kInfoDay));
    }

    std::printf("== Lejos del jugador\n");
    {
        const uint32_t far = F("ThreeDogRef");
        check("(está en otra parte)", !world.sameSpaceAsPlayer(far));
        call("SayTo", far, {P, kTopicFar});
        check("lo que dice alguien lejos corre sus guiones", rt.stageDone(kQuest, 50));
        // Un paquete de seguir al jugador, a alguien que se ha quedado en otra zona
        const uint32_t friendRef = F("MQ01SarahREF");
        call("Enable", friendRef, {});
        call("MoveTo", friendRef, {far});
        call("AddScriptPackage", friendRef, {F("MQ11SarahStage30FollowPlayer")});
        check("(sigue al jugador, desde otra parte)", world.followsPlayer(friendRef) && !world.sameSpaceAsPlayer(friendRef));
        run(60, [&] { return world.sameSpaceAsPlayer(friendRef); });
        check("quien sigue al jugador acaba alcanzándolo", world.sameSpaceAsPlayer(friendRef));
    }
    std::printf("== Guiones de los que aún no están\n");
    {
        const uint32_t mq04 = F("MQ04");
        std::vector<uint32_t> asleep;
        go(F("MQ04SoldierRef1"));
        for (uint32_t a : world.actorsHere())
            if (!world.enabled(a) && esm.editorId(*esm.byFormId(world.refBase(a))).find("ChineseSoldier") != std::string::npos) asleep.push_back(a);
        check("(hay soldados sin activar)", !asleep.empty(), std::to_string(asleep.size()));
        const Quest* mq = db.questByEdid("MQ04");
        const Record* sr = mq ? esm.byFormId(mq->script) : nullptr;
        ScriptCode sc;
        uint32_t index = 0;
        if (sr && loadScript(esm, *sr, sc))
            for (const ScriptVar& v : sc.vars)
                if (v.name == "Invasion" || v.name == "invasion") index = v.index;
        rt.stopQuest(mq04);  // que no los active ella: su guion también lo hace
        rt.setRemoteVar(mq04, index, 1);
        run(3);
        size_t up = 0;
        for (uint32_t a : asleep) up += world.enabled(a);
        check("un personaje desactivado corre su guion y se activa solo", index && up == asleep.size(), std::to_string(up));
    }
    std::printf(bad ? "\n%d mal\n" : "\ntodo bien\n", bad);
    return bad ? 1 : 0;
}
