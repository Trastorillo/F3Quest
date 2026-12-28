// f3info botin <Data> [celda]
// Lo que sueltan los muertos (INAM): sin el mundo, cuántas veces sale vacío cada uno frente a lo que dicen los datos, y la
// global de Scrounger; y en una celda, con el mundo, el personaje y el combate de verdad, matando a todos, guardando y cargando,
// y volviendo cuando ya se ha restablecido.
#include "coop_player.h"

#include "world/collision.h"
#include "world/combat.h"
#include "world/leveled.h"

namespace {
int total(const std::vector<std::pair<uint32_t, int>>& v) {
    int n = 0;
    for (const auto& [f, c] : v) n += c;
    return n;
}
}  // namespace

int botinCommand(int argc, char** argv) {
    if (argc < 3) return 2;
    const std::string dir = argv[2], cell = argc > 3 ? argv[3] : "RedRacer01";
    EsmFile esm;
    std::string err;
    if (!loadGame(esm, dir, &err)) {
        std::fprintf(stderr, "error: %s\n", err.c_str());
        return 1;
    }
    auto F = [&](const char* edid) {
        const Record* r = esm.byEditorId(edid);
        if (!r) std::printf("  no está %s\n", edid);
        return r ? r->formId : 0u;
    };
    ItemDb items(esm);
    constexpr int kTimes = 1000;
    std::puts("== lo que suelta cada uno al morir (1000 de cada, nivel 5)");
    for (const char* edid : {"LvlFeralGhoul", "CrFeralGhoul1A", "CrFeralGhoulGlowingOne", "CrSuperMutant1MeleeA", "CrDogVicious", "CrRadroach",
                             "CrMoleRat", "CrProtectron", "CrTurret01", "CrDeathClaw", "CrYaoGuai", "CrMirelurk1", "CrBrahmin", "Gob"}) {
        const Record* r = esm.byEditorId(edid);
        if (!r) continue;
        int empty = 0, alive = 0;
        std::map<std::string, int> what;
        for (uint32_t k = 1; k <= kTimes; ++k) {
            LeveledScope scope(0x0F000000 + k);
            alive += !items.contents(r->formId, 5).empty();
            const auto got = items.deathItems(r->formId, 5);
            empty += got.empty();
            for (const auto& [f, n] : got) ++what[items.item(f) ? items.item(f)->name : "?"];
        }
        std::vector<std::pair<int, std::string>> top;
        for (const auto& [n, c] : what) top.push_back({c, n});
        std::sort(top.rbegin(), top.rend());
        std::printf("  %-24s no suelta nada %5.1f %%; en vida lleva algo %5.1f %%;", edid, empty * 100.0 / kTimes, alive * 100.0 / kTimes);
        for (size_t i = 0; i < top.size() && i < 5; ++i) std::printf(" %s %.0f%%", top[i].second.c_str(), top[i].first * 100.0 / kTimes);
        std::puts("");
        if (std::string(edid).find("Ghoul") != std::string::npos) check(!empty && !alive, "un necrófago siempre suelta algo, y solo al morir");
    }

    std::puts("== la munición de más de Scrounger");
    const uint32_t odds = F("ScroungerOdds"), extra = F("Ammo10mmScrounger");
    auto rounds = [&](double none) {
        setListGlobal(odds, none);
        int n = 0;
        for (int k = 0; k < kTimes; ++k) {
            std::vector<std::pair<uint32_t, int>> out;
            items.resolve(extra, 12, 5, out);
            n += total(out);
        }
        return n / double(kTimes);
    };
    const double without = rounds(100), with = rounds(25);
    std::printf("    de 12 balas: sin ella %.1f, con ella %.1f\n", without, with);
    check(without == 0 && with > 8.5 && with < 9.5, "sin la ventaja ninguna; con ella, tres de cada cuatro");
    // La global no cambia nada de lo demás
    {
        const uint32_t list = F("LootGhoul"), ammo10 = F("Ammo10mm");
        bool same = true;
        for (uint32_t k = 1; k <= kTimes; ++k) {
            LeveledScope scope(0x0F000000 + k);
            std::vector<std::pair<uint32_t, int>> a[2];
            uint32_t next[2];
            for (int i = 0; i < 2; ++i) {
                setListGlobal(odds, i ? 25 : 100);
                items.rng().seed(k);
                items.resolve(list, 1, 5, a[i]);
                next[i] = items.rng()();
            }
            same = same && next[0] == next[1] && total(a[1]) >= total(a[0]);
        }
        check(same && ammo10, "y no mueve las tiradas de lo demás");
    }
    setListGlobal(odds, 100);

    GameData gd;
    QuestDb db;
    CellScene sc;
    if (!db.load(esm, &err) || !openGameData(esm, dir, gd, &err) || !buildCell(esm, gd, cell, sc, &err)) {
        std::fprintf(stderr, "error: %s\n", err.c_str());
        return 1;
    }
    std::printf("== matando a todos en %s\n", cell.c_str());
    CollisionWorld cw;
    cw.build(sc);
    placeActorsOnGround(sc, cw);
    CombatWorld w(esm, gd);
    Player p(esm, db, "Alice");
    GameHooks h;
    h.actors = &p.cs, h.character = &p.cs, h.combat = &w;
    p.w->setHooks(h);
    if (!p.start() || !p.go(F(cell.c_str()))) return 1;
    p.tick(0.02f);  // hasta el primer paso no se sabe quién hay en la celda
    w.setScene(&sc, &cw);
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    // Cuánto lleva cada uno de cada cosa (sin el orden ni el desgaste)
    using Bag = std::map<uint32_t, int>;
    auto bagOf = [](CharacterSystem& cs, uint32_t id) {
        Bag b;
        for (const InvEntry& e : cs.inventory(id).items()) b[e.form] += e.count;
        return b;
    };
    // Lo que dicen los datos que le toca a este al morir
    auto due = [&](uint32_t id, Bag b) {
        LeveledScope scope(id);
        for (const auto& [f, n] : items.deathItems(p.w->baseOf(id), currentSpawn().level)) b[f] += n;
        return b;
    };
    auto feral = [&](uint32_t id) {
        LeveledScope scope(id);
        const Record* r = esm.byFormId(pickLeveled(esm, p.w->baseOf(id), fourcc("CREA")));
        return r && esm.editorId(*r).find("Ghoul") != std::string::npos;
    };
    std::map<uint32_t, Bag> bodies;
    auto killAll = [&](bool print) {
        int killed = 0, dropped = 0, twice = 0, wrong = 0, ferals = 0, bare = 0, early = 0;
        bodies.clear();
        for (uint32_t id : p.w->actorsInPlayerCell()) {
            if (id == P || p.w->isDead(id)) continue;
            const Bag before = bagOf(p.cs, id), want = due(id, before);
            p.w->killActor(id, killed % 2 ? P : 0);
            if (!p.w->isDead(id)) continue;
            const Bag after = bagOf(p.cs, id);
            p.w->killActor(id, P);
            twice += bagOf(p.cs, id) != after;
            ++killed, dropped += after != before, wrong += after != want;
            if (feral(id)) ++ferals, bare += after.empty(), early += !before.empty();
            if (print) {
                std::printf("    %08X %-24s en vida %zu, muerto:", id, p.cs.formName(p.w->baseOf(id)).c_str(), before.size());
                for (const auto& [f, n] : after) std::printf(" %s x%d%s,", p.cs.formName(f).c_str(), n, before.count(f) ? "" : " (al morir)");
                std::puts("");
            }
            bodies[id] = after;
        }
        std::printf("    %d muertos, %d sueltan algo; %d necrófagos, %d vacíos, %d con algo en vida\n", killed, dropped, ferals, bare, early);
        check(killed > 0 && !twice && !wrong, "sueltan lo que dicen los datos, una sola vez, los mate quien los mate");
        check(!bare && !early, "ningún necrófago vacío, ni con el botín en vida");
    };
    killAll(true);

    std::puts("== guardar y cargar");
    if (!bodies.empty()) {  // a uno ya lo han vaciado
        const uint32_t id = bodies.begin()->first;
        for (const auto& [f, n] : bodies[id]) p.cs.removeItem(id, f, n, true);
        check(bagOf(p.cs, id).empty(), "se vacía uno");
        bodies[id].clear();
    }
    const std::map<uint32_t, Bag> first = bodies;
    auto same = [&](Player& q) {
        int n = 0;
        for (const auto& [id, b] : first) n += q.w->isDead(id) && bagOf(q.cs, id) == b;
        return n == int(first.size());
    };
    const std::vector<uint8_t> save = p.w->saveGame();
    {
        CombatWorld w2(esm, gd);
        Player q(esm, db, "Alice");
        GameHooks h2;
        h2.actors = &q.cs, h2.character = &q.cs, h2.combat = &w2;
        q.w->setHooks(h2);
        restoreSpawns({});  // como al abrir la aplicación
        const bool ok = q.w->loadGame(save, &err);
        q.w->cellReady(true);
        w2.setScene(&sc, &cw);
        for (int i = 0; i < 20; ++i) q.tick(0.05f);
        check(ok && same(q), "en una partida recién abierta, los muertos siguen muertos y con lo mismo");
        for (const auto& [id, b] : first) q.w->killActor(id, P);
        check(same(q), "y volver a matarlos no añade nada");
        const std::vector<uint8_t> again = q.w->saveGame();
        const bool ok2 = q.w->loadGame(again, &err);
        q.w->cellReady(true);
        for (int i = 0; i < 20; ++i) q.tick(0.05f);
        check(ok2 && same(q), "guardada y cargada otra vez, igual");
    }

    std::puts("== la celda se restablece");
    int respawns = 0;  // los que los datos dejan reaparecer
    for (const auto& [id, b] : first)
        if (const Record* r = esm.byFormId(p.w->baseOf(id)); r && esm.subRecords(*r, subs, scratch))
            for (const SubRecord& x : subs)
                if (x.type == fourcc("ACBS") && x.size >= 1 && (x.data[0] & 8)) ++respawns;
    check(p.w->loadGame(save, &err), "se carga la de los muertos " + err);
    p.w->cellReady(true), p.tick(0.02f);
    w.setScene(nullptr, nullptr);
    auto comeBack = [&](double days) {
        const bool out = p.go(F("MegatonCratersideSupply"));
        p.tick(0.02f);
        const uint32_t day = F("GameDaysPassed");
        p.w->quests().setGlobal(day, p.w->quests().getGlobal(day) + days);
        const bool in = p.go(F(cell.c_str()));
        p.tick(0.02f);
        w.setScene(&sc, &cw);
        return out && in;
    };
    // Casi todas las zonas dicen que no se restablecen nunca: con el permiso de un guion (SetZoneRespawns)
    if (const Record* r = esm.byEditorId(cell); r && esm.subRecords(*r, subs, scratch))
        for (const SubRecord& x : subs)
            if (x.type == fourcc("XEZN") && x.size >= 4) {
                ScriptCall c;
                c.op = 0x11EA, c.args.resize(2);
                c.args[0].kind = ScriptArg::kForm;
                std::memcpy(&c.args[0].form, x.data, 4);
                c.args[1].num = 1;
                p.w->call(c);
            }
    check(comeBack(0.5) && same(p), "al volver a las doce horas, los mismos muertos con lo mismo");
    for (int round = 1; round <= 2; ++round) {
        w.setScene(nullptr, nullptr);
        if (!check(comeBack(4), "vuelta " + std::to_string(round) + ", cuatro días después")) break;
        int back = 0, extra = 0;
        for (const auto& [id, b] : first) {
            if (p.w->isDead(id)) continue;
            ++back;
            Bag fresh;
            LeveledScope scope(id);
            for (const auto& [f, n] : items.contents(p.w->baseOf(id), currentSpawn().level)) fresh[f] += n;
            extra += bagOf(p.cs, id) != fresh;
        }
        std::printf("    reaparecen %d de %d que pueden (%zu muertos)\n", back, respawns, first.size());
        check(back == respawns && !extra, "los que reaparecen llevan lo suyo de nuevas, nada del muerto de antes");
        if (!back) break;
        killAll(false);
    }
    std::printf("%s (%d fallos)\n", failures ? "MAL" : "bien", failures);
    return failures ? 1 : 0;
}
