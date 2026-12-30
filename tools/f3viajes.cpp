// f3info viajes <Data>
// Lo que impide el viaje rápido y ya no debe: una pelea lejana, un muerto que seguía contando, e irse por una puerta desde una zona que lo
// apaga (DefaultDisableFastTravelSCRIPT). También el enfado de una facción por un delito, que se pasa a los tres días, y el enlace de
// Report a Problem: cabe, y no lleva direcciones de red ni nada del juego con amigos.
#include "coop_player.h"

#include "world/report.h"

int viajesCommand(int argc, char** argv) {
    if (argc < 3) return 2;
    std::printf("== informar de un fallo\n");
    {
        std::string raw;
        for (int i = 0; i < 400; ++i) raw += "04:22:28.151 I partida: celda Megaton número " + std::to_string(i) + ", ñ & # + \"x\"\n";
        raw += "04:22:28.152 I anfitrión en 81.32.4.5:28712, F3Quest 3.0\n04:22:28.153 I partida: celda X [2a02:9130:84:1:2:3:4:5]\n";
        raw += "04:22:28.153 I red 192.168.1.20 lista\n04:22:28.154 I partes, ms: partida 3.8\n04:22:28.155 E error en FIN\n";
        const std::string whole = reportLog(raw, false), brief = reportLog(raw, true);
        ReportInfo info;
        info.version = "3.0.1 (abc1234)", info.headset = "Quest 3S, Android 14", info.place = "Megaton";
        const std::string url = reportUrl(info, brief);
        check(whole.find("81.32") == std::string::npos && whole.find("192.168") == std::string::npos && whole.find("2a02") == std::string::npos, "sin direcciones de red");
        check(whole.find("04:22:28.155") != std::string::npos, "las horas se quedan");
        check(whole.find("partes, ms") != std::string::npos && brief.find("partes, ms") == std::string::npos, "en el enlace, sin las cifras de rendimiento");
        check(url.size() <= kReportUrl && url.find("FIN%0A%60%60%60") != std::string::npos, "cabe y acaba con lo último (" + std::to_string(url.size()) + " letras)");
        check(url.find_first_of(" \n\"&#+", url.find("&body=") + 1) == std::string::npos, "va codificado");
        check(reportUrl(info, std::string(9000, 'x')).size() <= kReportUrl, "una línea que no cabe no lo estropea");
        check(!reportUrl(info, "").empty(), "sin registro también vale");
    }
    EsmFile esm;
    QuestDb db;
    std::string err;
    if (!loadGame(esm, argv[2], &err) || !db.load(esm, &err)) return std::fprintf(stderr, "error: %s\n", err.c_str()), 1;
    auto F = [&](const char* e) { const Record* r = esm.byEditorId(e); return r ? r->formId : 0u; };
    CombatHooks fights;
    Player p(esm, db, "Alice");
    GameHooks h;
    h.actors = &p.cs, h.character = &p.cs, h.combat = &fights;
    p.w->setHooks(h);
    if (!p.start()) return std::fprintf(stderr, "no empieza\n"), 1;
    std::string why;
    auto can = [&] { return why.clear(), p.w->canFastTravel(&why); };

    std::printf("== enemigos cerca y lejos\n");
    check(p.go(F("Wasteland")), "en el Yermo");
    for (int i = 0; i < 20; ++i) p.tick(0.1f);
    check(can(), "sin peleas se puede viajar");
    uint32_t near = 0, far = 0;
    // Junto a cada personaje del Yermo, hasta dar con un sitio que tenga uno al lado y otro lejos
    std::vector<uint32_t> spots;
    for (const Record& r : esm.records())
        if ((r.type == fourcc("ACHR") || r.type == fourcc("ACRE")) && (r.flags & 0x400) && esm.worldOf(r) == F("Wasteland")) spots.push_back(r.formId);
    for (size_t k = 0; k < spots.size() && k < 60 && (!near || !far); ++k) {
        if (!p.w->enabled(spots[k])) continue;
        p.call(0x109E, spots[k]), p.w->cellReady(true), p.tick(0.1f);
        near = far = 0;
        float me[3], at[3];
        if (!p.w->refPos(P, me)) continue;
        for (uint32_t a : p.w->actorsInPlayerCell()) {
            if (a == P || !p.w->refPos(a, at) || p.w->isDead(a)) continue;
            const float d = std::hypot(at[0] - me[0], at[1] - me[1], at[2] - me[2]);
            if (d < 2500) near = a;
            if (d > 4500) far = a;
        }
    }
    if (check(near && far, "hay uno cerca y otro lejos")) {
        fights.startCombat(far, P);
        check(can(), "uno que va a por el jugador, pero lejos, no lo impide");
        fights.startCombat(near, P);
        check(!can() && why.find("enemies") != std::string::npos, "uno cerca, sí:");
        fights.stopCombat(near);
        check(can(), "al dejarlo, se puede");
        fights.stopCombat(far);
    }

    std::printf("== zonas que lo apagan\n");
    const uint32_t zone = F("DefaultDisableFastTravelSCRIPT");
    int zones = 0;
    for (const Record& r : esm.records()) {
        if (r.type != fourcc("REFR") || !zone) continue;
        std::vector<SubRecord> subs, bs;
        std::vector<uint8_t> scratch, bscratch;
        uint32_t base = 0, script = 0;
        bool box = false;
        if (!esm.subRecords(r, subs, scratch)) continue;
        for (const SubRecord& s : subs) {
            if (s.type == fourcc("NAME") && s.size >= 4) std::memcpy(&base, s.data, 4);
            box |= s.type == fourcc("XPRM");
        }
        if (!box) continue;
        const Record* b = esm.byFormId(base);
        if (!b || b->type != fourcc("ACTI") || !esm.subRecords(*b, bs, bscratch)) continue;
        for (const SubRecord& s : bs)
            if (s.type == fourcc("SCRI") && s.size >= 4) std::memcpy(&script, s.data, 4);
        if (script != zone) continue;
        p.call(0x109E, r.formId), p.w->cellReady(true);
        for (int i = 0; i < 10; ++i) p.tick(0.1f);
        for (int i = 0; i < 8 && p.w->menuOpen(); ++i) p.w->pressButton(0), p.tick(0.1f);
        char id[32];
        std::snprintf(id, sizeof id, "%08X: ", r.formId);
        const bool off = !can() && why.find("right now") != std::string::npos;
        if (!off) { std::printf("    %sno se ha pisado (%s)\n", id, why.c_str()); continue; }
        ++zones;
        p.go(F("MegatonCratersideSupply")), p.go(F("Wasteland"));
        for (int i = 0; i < 10; ++i) p.tick(0.1f);
        for (int i = 0; i < 8 && p.w->menuOpen(); ++i) p.w->pressButton(0), p.tick(0.1f);
        check(can(), std::string(id) + "al irse por una puerta se recupera");
    }
    check(zones > 0, std::to_string(zones) + " zonas probadas");

    std::printf("== facciones enfadadas\n");
    // Un guardia de caravana: su facción es la de los robots de Tinker Joe
    uint32_t guard = 0;
    const uint32_t trader = F("TraderFaction");
    for (const Record& r : esm.records())
        if (r.type == fourcc("ACHR") && !guard && p.w->isActor(r.formId) && p.w->factionRank(r.formId, trader) >= 0) guard = r.formId;
    if (check(guard != 0, "hay un comerciante")) {
        check(p.w->reaction(guard, P) != 1, "al empezar no es enemigo");
        p.call(0x109E, guard), p.w->cellReady(true), p.tick(0.1f);
        // Matar a uno con testigos: el muerto se defiende, y otro lo ve
        p.cs.actorAssaulted(guard);
        for (int i = 0; i < 3 && !p.cs.factionAngry(trader); ++i) p.cs.commitCrime(CharacterSystem::Crime::Murder, p.w->refBase(guard), guard, 0, guard);
        fights.stopCombat(guard);
        check(p.cs.factionAngry(trader) && p.w->reaction(guard, P) == 1, "tras un asesinato, toda la facción es enemiga");
        auto days = [&](double d) { p.w->passHours(d * 24, false); for (int i = 0; i < 30; ++i) p.tick(0.1f); for (uint32_t a : p.w->actorsInPlayerCell()) fights.stopCombat(a); };
        p.go(F("MegatonCratersideSupply"));
        days(2);
        check(p.cs.factionAngry(trader), "a los dos días sigue enfadada");
        SaveWriter sw;
        p.cs.save(sw);
        days(1.2);
        check(!p.cs.factionAngry(trader) && p.w->reaction(guard, P) != 1 && !p.cs.bounty(trader), "a los tres, se le ha pasado");
    }
    std::printf(failures ? "%d MAL\n" : "0 mal\n", failures);
    return failures ? 1 : 0;
}
