// f3info botin <Data> [celda]
// Lo que sueltan los muertos (INAM): sin el mundo, cuántas veces sale vacío cada uno frente a lo que dicen los datos, y la
// global de Scrounger; y en una celda, con el mundo, el personaje y el combate de verdad, matando a todos.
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
    w.setScene(&sc, &cw);
    int killed = 0, dropped = 0, twice = 0;
    std::vector<std::pair<uint32_t, std::vector<InvEntry>>> bodies;
    for (uint32_t id : p.w->actorsInPlayerCell()) {
        if (id == P || p.w->isDead(id)) continue;
        const uint32_t base = p.w->baseOf(id);
        const int before = [&] { int n = 0; for (const InvEntry& e : p.cs.inventory(id).items()) n += e.count; return n; }();
        p.w->killActor(id, killed % 2 ? P : 0);
        if (!p.w->isDead(id)) continue;
        auto count = [&] { int n = 0; for (const InvEntry& e : p.cs.inventory(id).items()) n += e.count; return n; };
        const int after = count();
        p.w->killActor(id, P);
        twice += count() != after;
        ++killed, dropped += after > before;
        std::printf("    %08X %-28s %d -> %d:", id, p.cs.formName(base).c_str(), before, after);
        for (const InvEntry& e : p.cs.inventory(id).items()) std::printf(" %s x%d,", p.cs.formName(e.form).c_str(), e.count);
        std::puts("");
        bodies.push_back({id, p.cs.inventory(id).items()});
    }
    std::printf("    %d muertos, %d sueltan algo\n", killed, dropped);
    check(killed > 0 && dropped > 0 && !twice, "sueltan lo suyo una sola vez, los mate quien los mate");
    std::printf("%s (%d fallos)\n", failures ? "MAL" : "bien", failures);
    return failures ? 1 : 0;
}
