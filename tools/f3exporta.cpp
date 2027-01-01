// f3info exporta <Data> <partida.fos> [partida.f3q | -] [salida.fos]
// Devolver al PC una partida que se trajo de él (src/world/export_pc.h). Sin nada más: la trae, juega y cambia un poco de todo,
// la devuelve, y comprueba que al leer lo devuelto queda lo mismo que había aquí. Con una partida, devuelve esa.
// "-" y un fichero de salida: la misma partida de PC con unos cambios fáciles de ver, para abrirla en el Fallout 3 de PC.
#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>

#include "coop_player.h"

#include "data/dds.h"
#include "data/fos_write.h"
#include "world/export_pc.h"
#include "world/import_pc.h"

namespace {

using Bytes = std::vector<uint8_t>;

Bytes slurp(const std::string& p) {
    std::ifstream f(std::filesystem::u8path(p), std::ios::binary);
    return Bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}
bool spill(const std::string& p, const Bytes& b) {
    std::ofstream f(std::filesystem::u8path(p), std::ios::binary);
    f.write(reinterpret_cast<const char*>(b.data()), std::streamsize(b.size()));
    return bool(f);
}
std::string hex(uint32_t id) { char s[16]; return std::snprintf(s, sizeof s, "%08X", id), s; }

// Lo que no es igual en dos partidas cargadas: a, la de aquí; b, la que ha ido al PC y ha vuelto
struct Differ {
    const EsmFile& esm;
    Player &a, &b;
    const FosFile& f;  // de la que salió
    int noMold;        // tantos muertos no han podido ir
    FosPatch there;    // lo de un DLC que esa partida no tiene tampoco va
    std::map<std::string, int> n;
    std::map<std::string, std::string> which;
    Differ(const EsmFile& e, Player& x, Player& y, const FosFile& from, int missing) : esm(e), a(x), b(y), f(from), noMold(missing), there(from, e) {}
    void no(const std::string& what, const std::string& who) { if (++n[what] <= 6) which[what] += " " + who; }
    void tidy(PcItems& m) const {  // el estado de lo que no se gasta no significa nada
        for (auto& [f, s] : m) if (const ItemInfo* in = a.cs.items().item(f); !in || in->health <= 0) s.second = 1;
    }
    bool items(PcItems& x0, PcItems& y0) const {
        tidy(x0), tidy(y0);
        PcItems x = x0, y = y0;
        for (auto* m : {&x, &y}) for (auto it = m->begin(); it != m->end();) it = it->second.first ? std::next(it) : m->erase(it);
        if (x.size() != y.size()) return false;
        for (const auto& [f, s] : x) if (const auto it = y.find(f); it == y.end() || it->second.first != s.first || std::fabs(it->second.second - s.second) > 0.02f) return false;
        return true;
    }
    int run() {
        PcPlayer x, y;
        a.cs.exportPc(x), b.cs.exportPc(y);
        if (x.level != y.level) no("nivel", std::to_string(x.level) + "/" + std::to_string(y.level));
        for (const auto& [i, v] : x.base) if (std::fabs(v - y.base[i]) > 0.01) no("valor", std::string(av::codeName(i)) + " " + std::to_string(v) + "/" + std::to_string(y.base[i]));
        for (const auto& [i, v] : x.lost) if (std::fabs(v - y.lost[i]) > 0.5) no("herida", std::string(av::codeName(i)) + " " + std::to_string(v) + "/" + std::to_string(y.lost[i]));
        if (!items(x.items, y.items))
            for (const auto* m : {&x.items, &y.items})
                for (const auto& [f, s] : *m) if (x.items[f].first != y.items[f].first || std::fabs(x.items[f].second - y.items[f].second) > 0.02f) no("objeto", hex(f) + " " + std::to_string(x.items[f].first) + "/" + std::to_string(y.items[f].first) + " " + std::to_string(x.items[f].second) + "/" + std::to_string(y.items[f].second));
        if (x.perks != y.perks) no("ventajas", std::to_string(x.perks.size()) + "/" + std::to_string(y.perks.size()));
        if (std::set<uint32_t>(x.notes.begin(), x.notes.end()) != std::set<uint32_t>(y.notes.begin(), y.notes.end())) no("notas", std::to_string(x.notes.size()) + "/" + std::to_string(y.notes.size()));
        for (uint32_t i : x.read) if (!y.read.count(i)) no("nota leída", hex(i));
        for (const auto& [i, v] : x.misc) if (std::fabs(v - y.misc[i]) >= 1) no("estadística", std::to_string(i) + " " + std::to_string(v) + "/" + std::to_string(y.misc[i]));
        const auto ga = a.w->quests().exportGlobals();
        auto gb = b.w->quests().exportGlobals();
        for (const auto& [i, v] : ga) if (std::fabs(v - gb[i]) > 0.01) no("global", esmName(i) + " " + std::to_string(v) + "/" + std::to_string(gb[i]));
        auto qb = b.w->quests().exportQuests();
        for (const auto& [i, q] : a.w->quests().exportQuests()) {
            if (!there.knows(i)) continue;
            PcQuest& r = qb[i];
            if (q.running != r.running || q.completed != r.completed) no("marcha de misión", esmName(i));
            if (q.done != r.done) no("etapas", esmName(i) + " " + std::to_string(q.done.size()) + "/" + std::to_string(r.done.size()));
            for (const auto& [v, k] : q.vars) if (std::fabs(k - r.vars[v]) > 1e-4) no("variable de misión", esmName(i) + "." + std::to_string(v) + " " + std::to_string(k) + "/" + std::to_string(r.vars[v]));
        }
        auto goals = [&](auto s) { for (auto it = s.begin(); it != s.end();) it = there.knows(it->first) ? std::next(it) : s.erase(it); return s; };
        if (goals(a.w->objectivesShown()) != goals(b.w->objectivesShown())) no("objetivos", std::to_string(a.w->objectivesShown().size()) + "/" + std::to_string(b.w->objectivesShown().size()));
        if (goals(a.w->objectivesDone()) != goals(b.w->objectivesDone())) no("objetivos hechos", std::to_string(a.w->objectivesDone().size()) + "/" + std::to_string(b.w->objectivesDone().size()));
        if (a.w->exportSaid() != b.w->exportSaid()) no("dicho", std::to_string(a.w->exportSaid().size()) + "/" + std::to_string(b.w->exportSaid().size()));
        uint32_t wa = 0, ca = 0, wb = 0, cb = 0;
        float pa[3], pb[3], r[3];
        a.w->exportPlace(wa, ca, pa, r), b.w->exportPlace(wb, cb, pb, r);
        if (wa != wb || ca != cb || std::hypot(pa[0] - pb[0], pa[1] - pb[1]) > 1) no("sitio", hex(ca) + "/" + hex(cb));
        std::set<uint32_t> ids;
        a.w->exportRefs(ids), b.w->exportRefs(ids);
        int dropA = 0, dropB = 0;
        for (uint32_t id : ids) {
            PcRef p, q;
            const bool ia = a.w->exportRef(id, p), ib = b.w->exportRef(id, q);
            if (id >> 24 == 0xFF) { dropA += ia && p.placed && !p.off && !p.actor, dropB += ib && q.placed && !q.off && !q.actor; continue; }
            if (!ia || !ib || !there.knows(id)) continue;
            if (p.dead && !q.dead && noMold > 0) { --noMold; continue; }
            if (p.off != q.off) {
                const auto x = std::find_if(f.forms.begin(), f.forms.end(), [id](const FosForm& y) { return y.id == id; });
                no(p.off ? "quitada aquí" : "puesta aquí", hex(id) + (x == f.forms.end() ? " sin forma" : " " + hex(x->flags)) + (p.deleted ? " borrada" : ""));
            }
            if (p.locked != q.locked) no("cerradura", hex(id));
            if (p.dead != q.dead) no(p.dead ? "muerto aquí" : "vivo aquí", hex(id));
            if (p.mate != q.mate) no("compañero", hex(id));
            if (p.marker != q.marker && p.marker > 0) no("sitio del mapa", hex(id));
            if (p.hasItems && q.hasItems && !items(p.items, q.items)) {
                std::string w = hex(id) + "(";
                for (const auto* m : {&p.items, &q.items}) for (const auto& [f, s] : *m) if (p.items[f].first != q.items[f].first || std::fabs(p.items[f].second - q.items[f].second) > 0.02f) w += " " + hex(f) + " " + std::to_string(p.items[f].first) + "/" + std::to_string(q.items[f].first) + " " + std::to_string(p.items[f].second).substr(0, 4) + "/" + std::to_string(q.items[f].second).substr(0, 4);
                no(p.actor ? "lo que lleva" : "lo de dentro", w + ")");
            }
            if (!p.actor && !p.off && (p.cell != q.cell || std::hypot(p.pos[0] - q.pos[0], p.pos[1] - q.pos[1], p.pos[2] - q.pos[2]) > 3)) no("movido", hex(id));
            for (const auto& [v, k] : p.vars) if (const auto it = q.vars.find(v); std::fabs(k - (it == q.vars.end() ? 0 : it->second)) > 1e-4) no("variable", hex(id) + "." + std::to_string(v));
        }
        if (dropA != dropB) no("en el suelo", std::to_string(dropA) + "/" + std::to_string(dropB));
        int all = 0;
        for (const auto& [what, k] : n) std::printf("      distinto: %s, %d:%s\n", what.c_str(), k, which[what].c_str()), all += k;
        return all;
    }
    std::string esmName(uint32_t id) { const std::string s = a.w->editorIdOf(id); return s.empty() ? hex(id) : s; }
};

void play(Player& p, float secs) {
    for (float t = 0; t < secs; t += 0.1f) {
        p.tick(0.1f);
        if (p.w->menuOpen() && !p.w->hookMenuOpen()) p.w->pressButton(0);
    }
}

}  // namespace

int exportChecks(const EsmFile& esm, const QuestDb& db, const Bytes& fos, int broken, const std::string& out, bool easy) {
    failures = 0;
    std::string err;
    FosFile f;
    if (!check(f.open(fos, &err) && f.read(esm, &err), "se lee " + err)) return failures;
    {
        FosPatch none(f, esm);
        const Bytes same = none.build();
        size_t at = 0;
        while (at < same.size() && at < fos.size() && same[at] == fos[at]) ++at;
        if (!check(same == fos, "sin cambios sale el mismo fichero, " + std::to_string(same.size()) + " bytes de " + std::to_string(fos.size()) + (same == fos ? "" : ", distinto en " + std::to_string(at)))) return failures;
    }
    Player p(esm, db, "Alice");
    p.start();
    if (!check(p.w->loadGame(packPcSave(esm, fos, &err), &err), "se trae " + err)) return failures;
    check(p.w->pcBase == pcHash(fos), "y sabe de qué fichero ha salido");
    const auto there = [&](const std::string& what, const Bytes& base, const Bytes& save, Bytes* keep) {
        const double t = seconds();
        const PcExport e = exportPcSave(esm, db, base, save);
        std::printf("-- %s: %.1f s, %s\n", what.c_str(), seconds() - t, e.fos.empty() ? e.error.c_str() : e.summary.c_str());
        if (!check(!e.fos.empty(), "sale")) return;
        if (keep) *keep = e.fos;
        Player a(esm, db, "Alice"), b(esm, db, "Alice");
        const Bytes back = packPcSave(esm, e.fos, &err);
        if (!check(!back.empty() && b.w->loadGame(back, &err) && a.w->loadGame(save, &err), "y se vuelve a leer " + err)) return;
        Differ d(esm, a, b, f, e.noMold);
        const int bad = d.run();
        check(bad == 0, "queda igual que aquí (" + std::to_string(bad) + " diferencias)");
        FosFile g;
        const bool whole = g.open(e.fos) && g.read(esm);
        check(whole && g.forms.size() >= f.forms.size() && g.level == a.w->saveHeader().level, "con todas sus formas (" + std::to_string(g.forms.size()) + " de " + std::to_string(f.forms.size()) + ")");
    };
    auto F = [&](const char* edid) { const Record* r = esm.byEditorId(edid); return r ? r->formId : 0u; };
    GameWorld& w = *p.w;
    if (easy) {  // para el PC: lo que se ve nada más cargar
        p.cs.addItem(P, 0xF, 1000, true), p.cs.addItem(P, F("Stimpak"), 50, true);
        there("para abrirla en el PC", fos, w.saveGame(), nullptr);
        const PcExport e = exportPcSave(esm, db, fos, w.saveGame());
        check(!e.fos.empty() && spill(out, e.fos), "escrita en " + out);
        return failures;
    }
    there("recién traída", fos, w.saveGame(), nullptr);

    // ---- un poco de todo
    play(p, 5);
    check(p.go(F("MegatonCratersideSupply")), "a la tienda de Moira");
    play(p, 5);
    const uint32_t stim = F("Stimpak"), rifle = F("WeapHuntingRifle"), sniper = F("Sniper"), atom = F("MS11");
    p.cs.addItem(P, stim, 5, true), p.cs.addItem(P, rifle, 1, true);
    p.cs.removeItem(P, 0xF, 20, true);
    w.dropItem(rifle, 1, 0.5f), w.dropItem(stim, 3, 1);
    if (!p.cs.perkRank(sniper)) p.cs.addPerk(sniper);
    p.cs.modAV(P, av::Karma, -30), p.cs.damageAV(P, av::Health, 25), p.cs.setAV(P, av::Repair, p.cs.getBaseAV(P, av::Repair) + 3);
    {
        ActorStats& me = p.cs.player();
        me.setLevel(me.level() + 1), me.setBase(av::XP, me.xpForLevel(me.level()) + 40);
    }
    const Record* shop = esm.byEditorId("MegatonCratersideSupply");
    int opened = 0, filled = 0, killed = 0, taken = 0;
    for (const Record* r : shop ? esm.cellChildren(*shop) : std::vector<const Record*>()) {
        PcRef s;
        if (!w.exportRef(r->formId, s) || s.off) continue;
        if (s.locked && opened < 2) w.unlock(r->formId), ++opened;
        if (s.baseType == fourcc("CONT") && filled < 2) p.cs.addItem(r->formId, stim, 2, true), ++filled;
        if (s.actor && !s.dead && r->formId != F("MoiraBrownRef") && killed < 2) w.combatHooks().kill(r->formId, P), ++killed;
        if (s.baseType == fourcc("ALCH") && taken < 3) w.activate(r->formId), ++taken;
    }
    // Otro muerto lejos, del que esa partida no diga nada
    for (const Record& r : esm.records())
        if (r.type == fourcc("ACRE") && r.file == 0 && std::none_of(f.forms.begin(), f.forms.end(), [&](const FosForm& x) { return x.id == r.formId; }) && w.enabled(r.formId) && !w.isDead(r.formId)) {
            w.combatHooks().kill(r.formId, P), ++killed;
            break;
        }
    // Una etapa de una misión sin acabar
    int staged = 0;
    for (const auto& [id, q] : db.quests) {
        if (w.quests().completed(id) || q.stages.empty() || staged >= 3) continue;
        for (const QuestStage& s : q.stages)
            if (s.index < 256 && !s.entries.empty() && !s.entries[0].logText.empty() && !w.quests().stageDone(id, s.index)) { w.setQuestStage(id, s.index), ++staged; break; }
    }
    (void)atom;
    play(p, 8);
    std::printf("-- cambios: %d cerraduras, %d contenedores, %d muertos, %d cogidos, %d etapas\n", opened, filled, killed, taken, staged);
    const Bytes mine = w.saveGame();
    Bytes sent;
    there("jugada aquí", fos, mine, &sent);
    if (sent.empty()) return failures;
    if (!out.empty()) spill(out, sent);
    check(pcBaseOf(mine) == pcHash(fos), "guardada aquí, sigue sabiendo de cuál salió");
    // Y otra vuelta, ya sobre la devuelta
    Player q(esm, db, "Alice");
    if (check(q.w->loadGame(packPcSave(esm, sent, &err), &err), "se vuelve a traer " + err)) {
        q.w->cellReady(true), play(q, 3), q.cs.addItem(P, stim, 1, true);
        there("otra vuelta", sent, q.w->saveGame(), nullptr);
    }
    std::mt19937 dice(11);
    for (int i = 0; i < broken; ++i) {
        Bytes bad = fos;
        for (int k = 0; k < 12; ++k) bad[bad.size() / 20 + dice() % (bad.size() - bad.size() / 20)] = uint8_t(dice());
        const PcExport e = exportPcSave(esm, db, bad, mine);
        if (!e.fos.empty()) packPcSave(esm, e.fos);
    }
    check(true, "con " + std::to_string(broken) + " ficheros estropeados, no se cierra");
    return failures;
}

int exportaCommand(int argc, char** argv) {
    if (argc < 4) return 2;
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    const std::string save = argc > 4 ? argv[4] : "", out = argc > 5 ? argv[5] : "";
    EsmFile esm;
    QuestDb db;
    std::string err;
    if (!loadGame(esm, argv[2], &err) || !db.load(esm, &err)) return std::fprintf(stderr, "error: %s\n", err.c_str()), 1;
    const Bytes fos = slurp(argv[3]);
    if (!save.empty() && save != "-") {
        const PcExport e = exportPcSave(esm, db, fos, slurp(save));
        std::printf("%s\n", e.fos.empty() ? e.error.c_str() : e.summary.c_str());
        return e.fos.empty() || (!out.empty() && !spill(out, e.fos));
    }
    const int bad = exportChecks(esm, db, fos, 4, out, save == "-");
    std::puts(bad ? "HAY FALLOS" : "todo bien");
    return bad != 0;
}
