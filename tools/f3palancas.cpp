// f3info palancas <datos_fallout3\Data>: las consolas con palanca que abren las grandes puertas de los refugios.
//
// Las busca todas (un activador enlazado con una puerta, cuyo guion la activa), monta su celda, tira de la palanca como el jugador y
// comprueba que la consola sigue en su sitio (se ve y choca), que la puerta se abre del todo y que, mientras se está abriendo, otro
// tirón no la vuelve a cerrar. Tocar la puerta con la mano no debe abrirla. Las que esperan a su misión solo se cuentan.
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "data/bsa.h"
#include "data/esm.h"
#include "data/game_files.h"
#include "world/cell.h"
#include "world/character.h"
#include "world/collision.h"
#include "world/door_anim.h"
#include "world/game_world.h"
#include "world/hooks.h"

using namespace f3;

bool openGameArchives(const EsmFile& esm, const std::string& dir, GameData& gd, std::string* err);  // tools/f3info.cpp

namespace {

// Lo que hacen las gafas en un interior (main.cpp), sin pintar
struct Room : GameView {
    CellScene sc;
    CollisionWorld cw;
    DoorAnimator doors;
    int at(uint32_t ref) const {
        for (size_t i = 0; i < sc.placements.size(); ++i) if (sc.placements[i].refId == ref) return int(i);
        return -1;
    }
    float animGroup(uint32_t ref, int group, float since) override {
        const int i = at(ref);
        return i < 0 ? -1.0f : doors.playGroup(sc, i, group, since, &cw);
    }
    void setOpenState(uint32_t ref, bool open, bool instant) override {
        for (Door& d : sc.doors)
            if (d.refId == ref) {
                if (!d.teleport && d.open != open) d.open = open, doors.setOpen(sc, cw, d.placement, open, instant);
                return;
            }
        if (const int i = at(ref); i >= 0) doors.setOpen(sc, cw, i, open, instant);
    }
    bool doorMoving(uint32_t ref) override {
        const int i = at(ref);
        return i >= 0 && doors.swinging(i);
    }
};

}  // namespace

int palancasCommand(int argc, char** argv) {
    if (argc != 3) return 2;
    std::string err, dir = argv[2];
    EsmFile esm;
    QuestDb db;
    GameData data;
    if (!loadGame(esm, dir, &err) || !db.load(esm, &err) || !openGameArchives(esm, dir, data, &err)) {
        std::fprintf(stderr, "error: %s\n", err.c_str());
        return 1;
    }
    auto form = [&](const Record& r, uint32_t tag) -> uint32_t {
        std::vector<SubRecord> subs;
        std::vector<uint8_t> scratch;
        if (esm.subRecords(r, subs, scratch))
            for (const SubRecord& s : subs) if (s.type == tag && s.size >= 4) { uint32_t f; std::memcpy(&f, s.data, 4); return f; }
        return 0;
    };
    int bad = 0, tried = 0, waiting = 0;
    for (const Record& r : esm.records()) {
        if (r.type != fourcc("REFR")) continue;
        const Record* base = esm.byFormId(form(r, fourcc("NAME")));
        const Record* gate = base && base->type == fourcc("ACTI") ? esm.byFormId(form(r, fourcc("XLKR"))) : nullptr;
        const Record* gateBase = gate ? esm.byFormId(form(*gate, fourcc("NAME"))) : nullptr;
        const Record* cell = esm.cellOf(r);
        if (!gateBase || (gateBase->type != fourcc("DOOR") && gateBase->type != fourcc("ACTI")) || !cell || esm.worldOf(*cell)) continue;
        const std::string pod = esm.editorId(*base), where = esm.editorId(*cell);
        if (pod.find("ControlPanel") == std::string::npos && pod.find("ControlPod") == std::string::npos) continue;
        Room v;
        if (!buildCell(esm, data, where, v.sc, &err)) { ++bad, std::printf("MAL  %s: %s\n", where.c_str(), err.c_str()); continue; }
        v.cw.build(v.sc);
        CharacterSystem cs(esm);
        if (!cs.load(&err)) return 1;
        GameWorld w(esm, db, v);
        cs.attachQuests(&db, &w.objectivesShown(), &w.objectivesDone());
        GameHooks h;
        h.actors = &cs, h.character = &cs;
        w.setHooks(h);
        if (!w.newGame(where, "DialogueMegaton")) { ++bad, std::printf("MAL  %s: no empieza\n", where.c_str()); continue; }
        w.cellReady(true);
        const int podAt = v.at(r.formId), gateAt = v.at(gate->formId);
        auto run = [&](float s) {
            for (float t = 0; t < s; t += 1 / 30.0f) {
                while (w.menuOpen()) w.pressButton(0);
                w.tick(1 / 30.0f);
                v.doors.update(v.sc, 1 / 30.0f, &v.cw);
            }
        };
        auto isOpen = [&] { for (const Door& d : v.sc.doors) if (d.refId == gate->formId) return d.open; return false; };
        auto check = [&](bool ok, const char* what) { if (!ok) ++bad, std::printf("MAL  %s, %s %08X: %s\n", where.c_str(), pod.c_str(), r.formId, what); };
        // La del Refugio 101, al volver: su misión, y la palanca ya sacada (la saca Amata)
        const bool back = pod.rfind("MS16", 0) == 0;
        if (back) w.setQuestStage(esm.byEditorId("MS16")->formId, 10), w.setScriptVar(r.formId, 1, 1);
        run(1);
        if (podAt < 0 || gateAt < 0 || !w.enabled(r.formId) || !w.enabled(gate->formId)) { ++waiting; continue; }
        const bool was = isOpen();
        if (w.hasActivate(gate->formId) && !was) {
            w.activate(gate->formId);
            run(1);
            check(isOpen() == was, "la puerta se abre con la mano");
        }
        const Placement& p = v.sc.placements[size_t(podAt)];
        w.activate(r.formId);
        run(0.2f);
        check(!p.hidden, "la consola desaparece");
        run(6);
        if (isOpen() == was && !p.hidden && !w.hasActivate(r.formId)) { ++waiting; continue; }
        check(isOpen() != was, "la puerta no se mueve");
        if (isOpen() != was && !back) {
            check(v.doorMoving(gate->formId), "la puerta no tiene animación");
            w.activate(r.formId);
            run(6);
            check(isOpen() != was, "otro tirón a medio abrir la vuelve a cerrar");
            run(24);
            check(!v.doorMoving(gate->formId), "la puerta no acaba de moverse");
            if (pod.rfind("CG04", 0) == 0) { ++tried; continue; }  // la huida: una sola vez
            w.activate(r.formId);
            run(6);
            check(isOpen() == was, "con otro tirón al acabar no vuelve a su sitio");
        }
        check(!p.hidden, "la consola ha desaparecido al final");
        ++tried;
        std::printf("     %s: %s %08X mueve %s %08X\n", where.c_str(), pod.c_str(), r.formId, esm.editorId(*gateBase).c_str(), gate->formId);
    }
    std::printf("%d palancas probadas, %d a la espera de su misión, %d mal\n", tried, waiting, bad);
    return bad || !tried;
}
