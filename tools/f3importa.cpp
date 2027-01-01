// f3info importa <Data> [partida.fos | log | cuántos ficheros estropeados se prueban (40)]
// Traer una partida del Fallout 3 de PC. Sin fichero, fabrica una con el formato del juego (los DLC en otro orden de carga, un
// mod que aquí no está, listas de todos los tipos y datos que no se saben leer por en medio), la importa y comprueba que ha
// pasado todo, que se puede seguir jugando, que guardada es una partida normal y que cortada o rota no se importa. Con un .fos
// de verdad, dice qué ha traído.
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <random>

#include "coop_player.h"

#include "data/dds.h"
#include "data/fos_write.h"
#include "world/export_pc.h"
#include "world/facegen.h"
#include "world/import_pc.h"
#include "world/script_edits.h"

namespace {

using Bytes = std::vector<uint8_t>;

// Escribe como el juego: casi todo acaba en '|'
struct Out {
    Bytes b;
    std::vector<uint32_t>* ids;
    explicit Out(std::vector<uint32_t>& i) : ids(&i) {}
    template <class T> Out& raw(T v) { const auto* p = reinterpret_cast<const uint8_t*>(&v); b.insert(b.end(), p, p + sizeof v); return *this; }
    template <class T> Out& put(T v) { raw(v); b.push_back('|'); return *this; }
    Out& u8(int v) { return put(uint8_t(v)); }
    Out& u32(uint32_t v) { return put(v); }
    Out& f(float v) { return put(v); }
    uint32_t code(uint32_t id) {  // los formID van aquí en el orden de carga del PC
        if (!id) return 0;
        if (id >> 24 == 0xFF) return 2u << 22 | (id & 0x3FFFFF);
        if (id < 0x400000 && id % 3 == 0) return 1u << 22 | id;  // unas de una manera y otras de otra
        auto it = std::find(ids->begin(), ids->end(), id);
        if (it == ids->end()) ids->push_back(id), it = ids->end() - 1;
        return uint32_t(it - ids->begin()) + 1;
    }
    Out& rawRef(uint32_t id) { const uint32_t c = code(id); b.push_back(uint8_t(c >> 16)), b.push_back(uint8_t(c >> 8)), b.push_back(uint8_t(c)); return *this; }
    Out& ref(uint32_t id) { rawRef(id); b.push_back('|'); return *this; }
    Out& count(uint32_t n) {
        if (n < 64) raw(uint8_t(n << 2));
        else if (n < 16384) raw(uint16_t(n << 2 | 1));
        else raw(n << 2 | 2);
        b.push_back('|');
        return *this;
    }
    Out& text(const std::string& s) { put(uint16_t(s.size())); if (!s.empty()) b.insert(b.end(), s.begin(), s.end()), b.push_back('|'); return *this; }
    Out& where(float x, float y, float z, float rz) { return raw(x).raw(y).raw(z).raw(0.0f).raw(0.0f).raw(rz); }
    Out& junk(int n) { for (int i = 0; i < n; ++i) u8(i * 37 % 251), u32(uint32_t(i) * 2654435761u), f(float(i) * 1.5f); return *this; }
};

struct Item { uint32_t form; int delta; float health; bool worn; int stack; };
void items(Out& o, const std::vector<Item>& list) {
    o.count(uint32_t(list.size()));
    for (const Item& i : list) {
        o.ref(i.form).put(int32_t(i.delta));
        const int extras = int(i.worn) + int(i.health >= 0) + int(i.stack > 0);
        o.count(extras ? 1 : 0);
        if (!extras) continue;
        o.count(uint32_t(extras));
        if (i.stack > 0) o.u8(0x24).put(int16_t(i.stack));
        if (i.health >= 0) o.u8(0x25).f(i.health);
        if (i.worn) o.u8(0x16);
    }
}

struct Pc {
    std::vector<uint32_t> ids;
    std::vector<std::string> plugins;
    Bytes changed;
    uint32_t forms = 0;
    void add(uint32_t id, uint8_t type, uint32_t flags, const Bytes& data) {
        Out o(ids);
        o.rawRef(id).raw(flags);
        const int width = data.size() < 256 ? 0 : data.size() < 65536 ? 1 : 2;
        o.raw(uint8_t(type | width << 6)).raw(uint8_t(0x15));
        if (width == 0) o.raw(uint8_t(data.size()));
        else if (width == 1) o.raw(uint16_t(data.size()));
        else o.raw(uint32_t(data.size()));
        changed.insert(changed.end(), o.b.begin(), o.b.end());
        changed.insert(changed.end(), data.begin(), data.end());
        ++forms;
    }
    Bytes file(const std::string& name, int level, const std::string& place, const Bytes& stats, const Bytes& where, const Bytes& globals, bool language) {
        std::vector<uint32_t> none;
        Out head(none), o(none);
        head.u32(48);
        if (language) { head.b.resize(head.b.size() + 64), head.b.push_back('|'); }
        const int w = 64, h = 36;
        head.u32(w).u32(h).u32(12).text(name).text("Wanderer").u32(uint32_t(level)).text(place).text("012.34.56");
        for (char c : std::string("FO3SAVEGAME")) o.raw(c);
        o.raw(uint32_t(head.b.size()));
        o.b.insert(o.b.end(), head.b.begin(), head.b.end());
        for (int i = 0; i < w * h; ++i) o.raw(uint8_t(200)).raw(uint8_t(100)).raw(uint8_t(50));
        o.raw(uint8_t(0x15));
        Out list(none);
        list.u8(int(plugins.size()));
        for (const std::string& p : plugins) list.text(p);
        o.raw(uint32_t(list.b.size()));
        o.b.insert(o.b.end(), list.b.begin(), list.b.end());
        const uint32_t at = uint32_t(o.b.size()) + 0x6E;
        Out data(none);
        for (const auto& [type, bytes] : {std::pair<uint32_t, const Bytes*>{0, &stats}, {1, &where}, {3, &globals}}) {
            data.raw(type).raw(uint32_t(bytes->size()));
            data.b.insert(data.b.end(), bytes->begin(), bytes->end());
        }
        const uint32_t formsAt = at + uint32_t(data.b.size()), idsAt = formsAt + uint32_t(changed.size());
        const uint32_t unknown = idsAt + 4 + uint32_t(ids.size()) * 4 + 4;
        const size_t table = o.b.size();
        for (uint32_t v : {idsAt, unknown, at, formsAt, idsAt, 3u, 0u, forms, 0u}) o.raw(v);
        o.b.resize(table + 0x6E);
        o.b.insert(o.b.end(), data.b.begin(), data.b.end());
        o.b.insert(o.b.end(), changed.begin(), changed.end());
        o.raw(uint32_t(ids.size()));
        for (uint32_t id : ids) o.raw(id);
        o.raw(uint32_t(0)).raw(uint32_t(0));
        return o.b;
    }
};

// Un jugador que cuenta lo que pasa (lo que empiece por what)
struct Talker : Player {
    using Player::Player;
    std::string what;
    void log(const std::string& s) override { if (s.rfind(what, 0) == 0) std::printf("      %s\n", s.c_str()); }
};

Bytes slurp(const std::string& p) {
    std::ifstream f(std::filesystem::u8path(p), std::ios::binary);
    return Bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}
void play(Player& p, float secs) {
    for (float t = 0; t < secs; t += 0.1f) {
        p.tick(0.1f);
        if (p.w->menuOpen() && !p.w->hookMenuOpen()) p.w->pressButton(0);
    }
}

}  // namespace

int exportChecks(const EsmFile& esm, const QuestDb& db, const Bytes& fos, int broken, const std::string& out, bool easy);  // tools/f3exporta.cpp

int importaCommand(int argc, char** argv) {
    if (argc < 3) return 2;
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    const std::string dir = argv[2], extra = argc > 3 ? argv[3] : "";
    const bool real = extra.size() > 4 && extra.substr(extra.size() - 4) == ".fos", log = real || extra == "log";
    EsmFile esm;
    QuestDb db;
    std::string err;
    if (!loadGame(esm, dir, &err) || !db.load(esm, &err)) return std::fprintf(stderr, "error: %s\n", err.c_str()), 1;
    const int broken = extra.empty() || log ? 40 : std::max(1, std::atoi(extra.c_str()));
    if (real) {
        const Bytes fos = slurp(extra), save = packPcSave(esm, fos, &err);
        if (save.empty()) return std::printf("no se importa (%zu bytes): %s\n", fos.size(), err.c_str()), 1;
        Talker p(esm, db, "Alice");
        p.what = "partida";
        if (!check(p.start() && p.w->loadGame(save, &err), "se carga " + err)) return 1;
        // Jugando lo que tardan en avisar las misiones de los DLC, ninguna vuelve atrás ni empieza otra vez
        auto stages = [&] {
            std::map<uint32_t, int> m;
            for (const auto& [id, q] : db.quests) m[id] = p.w->quests().getStage(id);
            return m;
        };
        const auto before = stages();
        play(p, 120);
        for (const auto& [id, n] : stages())
            if (n != before.at(id)) std::printf("jugando: %s pasa de %d a %d\n", db.quests.at(id).edid.c_str(), before.at(id), n);
        for (const char* q : {"MQ01", "MS11", "DLC01Quest01", "DLC02OA1", "DLC03WQ01", "DLC04MQ01", "DLC05MZ1", "CGTutorial"})
            if (const Quest* x = db.questByEdid(q)) std::printf("%s: etapa %d%s\n", q, p.w->quests().getStage(x->formId), p.w->quests().completed(x->formId) ? ", completada" : "");
        {
            FosFile f;
            FosPlayer me;
            f.open(fos), f.read(esm);
            readFosPlayer(f, [&](uint32_t id) { const Record* r = esm.byFormId(id); return r ? r->type : 0u; }, me);
            std::printf("karma: base %.0f, permanente %.0f, daño %.0f, temporal %.0f\n", me.karma, me.perm[av::Karma], me.damage[av::Karma], me.temp[av::Karma]);
            std::map<int, int> stuck;
            std::map<int, std::string> which;
            for (const FosForm& x : f.forms)
                if (x.type <= FosForm::kAcre && x.id != P)
                    if (const FosRef r = readFosRef(f, x, 0); !r.extra.whole) {
                        const int k = r.extra.last + 1000 * x.type;
                        if (++stuck[k] > 4) continue;
                        char hex[32];
                        std::snprintf(hex, sizeof hex, " %08X/%08X:", x.id, x.flags), which[k] += hex;
                        for (size_t i = 0; i < std::min<size_t>(x.size, 90); ++i) std::snprintf(hex, sizeof hex, "%02x", x.data[i]), which[k] += hex;
                        which[k] += "\n";
                    }
            for (const auto& [k, n] : stuck) std::printf("a medias, tipo %d dato %02X: %d\n%s", (k + 1) / 1000, unsigned((k + 1) % 1000 - 1), n, which[k].c_str());
        }
        const SaveHeader h = p.w->saveHeader();
        std::printf("%s, nivel %d, en %s, %.1f h, misión: %s\n", GameWorld::onlineName(p.w->onlineGame()).c_str(), h.level, h.place.c_str(), h.hour, h.quest.c_str());
        for (int a = 0; a < av::Count; ++a) std::printf("%s %.0f%s", av::codeName(a), p.cs.getAV(P, a), a % 6 == 5 ? "\n" : "  ");
        std::puts("");
        for (const InvEntry& e : p.cs.playerInventory().items()) std::printf("%d x %s %.0f%%%s\n", e.count, p.cs.formName(e.form).c_str(), e.condition * 100, e.equipped ? " (puesto)" : "");
        for (const auto& [perk, rank] : p.cs.perkRanks()) std::printf("ventaja %s %d\n", p.cs.formName(perk).c_str(), rank);
        std::printf("%zu notas\n", p.cs.noteList().size());
        int dead = 0, off = 0;
        for (const Record& r : esm.records())
            if (r.type == fourcc("ACHR") || r.type == fourcc("ACRE")) dead += p.w->combatHooks().isDead(r.formId);
            else if (r.type == fourcc("REFR")) off += !p.w->enabled(r.formId);
        std::printf("%d muertos de los del juego, %d objetos que ya no están\n", dead, off);
        for (const char* who : {"LucasSimmsREF", "MoiraBrownREF", "MrBurkeRef", "ThreeDogREF", "JamesREF", "OverseerREF"})
            if (const Record* r = esm.byEditorId(who)) std::printf("%s: %s, %s\n", who, p.w->combatHooks().isDead(r->formId) ? "ha muerto" : "vivo", p.w->enabled(r->formId) ? "puesto" : "quitado");
        // Lo mismo tras guardar aquí
        const Bytes ours = p.w->saveGame();
        Talker b(esm, db, "Alice");
        b.what = "partida";
        check(b.start() && b.w->loadGame(ours, &err) && b.w->objectivesShown() == p.w->objectivesShown() && b.cs.perkRanks() == p.cs.perkRanks(), "guardada aquí (" + std::to_string(ours.size() / 1024) + " KB) y vuelta a cargar, igual " + err);
        for (const auto& [q, n] : p.w->objectivesShown()) if (!p.w->objectivesDone().count({q, n})) std::printf("pendiente: %s %u\n", db.quests.at(q).name.c_str(), n);
        return failures != 0;
    }

    auto F = [&](const char* edid) { const Record* r = esm.byEditorId(edid); if (!r) std::printf("  falta %s\n", edid), ++failures; return r ? r->formId : 0u; };
    // En el PC, los plugins en otro orden y con un mod en medio
    Pc pc;
    pc.plugins = {"Fallout3.esm", "Zeta.esm", "SomeMod.esp", "BrokenSteel.esm", "Anchorage.esm"};
    std::map<uint32_t, uint32_t> toPc;
    for (size_t i = 0; i < pc.plugins.size(); ++i)
        if (const int here = esm.pluginIndex(pc.plugins[i]); here >= 0) toPc[uint32_t(here)] = uint32_t(i);
    auto G = [&](uint32_t id) { return id >> 24 == 0xFF ? id : toPc[id >> 24] << 24 | (id & 0xFFFFFF); };  // el formID, como en el PC

    const uint32_t rifle = F("WeapHuntingRifle"), stim = F("Stimpak"), suit = F("VaultSuit101"), caps = 0xF, pip = F("PipBoy");
    const uint32_t megaton = F("MegatonWorld"), shop = F("MegatonCratersideSupply"), mine = 0x785BB, atom = F("MS11"), follow = F("MQ02");
    const uint32_t sniper = F("Sniper"), moira = F("MoiraBrownRef"), race = F("Hispanic"), stage = 10;
    uint32_t dlcItem = 0, note = 0, note2 = 0, info = 0, marker = 0, box = 0, door = 0, locked = 0, list = 0, npc = 0, npc2 = 0, var = 0, dlcQuest = 0;
    for (const Record& r : esm.records()) {
        if (r.type == fourcc("ARMO") && r.file == esm.pluginIndex("BrokenSteel.esm") && !dlcItem) dlcItem = r.formId;
        if (r.type == fourcc("NOTE") && r.file == 0) note ? (note2 ? note2 : note2 = r.formId) : note = r.formId;
        if (r.type == fourcc("INFO") && r.file == 0 && !info) info = r.formId;
        if (r.type == fourcc("FLST") && r.file == 0 && !list) list = r.formId;
        if (r.type == fourcc("QUST") && r.file == esm.pluginIndex("Anchorage.esm") && !dlcQuest && db.quests.count(r.formId) && !db.quests.at(r.formId).stages.empty()) dlcQuest = r.formId;
    }
    if (const Quest* q = db.questByEdid("MS11")) var = 1, (void)q;
    if (const Record* c = esm.byFormId(shop))
        for (const Record* r : esm.cellChildren(*c)) {
            std::vector<SubRecord> subs;
            std::vector<uint8_t> scratch;
            esm.subRecords(*r, subs, scratch);
            uint32_t base = 0;
            bool lock = false, goes = false, parent = false;
            for (const SubRecord& s : subs) {
                if (s.type == fourcc("NAME")) std::memcpy(&base, s.data, 4);
                lock = lock || s.type == fourcc("XLOC"), goes = goes || s.type == fourcc("XTEL"), parent = parent || s.type == fourcc("XESP");
            }
            const Record* b = esm.byFormId(base);
            if (!b || parent) continue;
            if (b->type == fourcc("CONT") && lock && !locked) locked = r->formId;
            else if (b->type == fourcc("CONT") && !box) box = r->formId;
            if (b->type == fourcc("DOOR") && !goes && !door) door = r->formId;
            if (r->type == fourcc("ACHR") && r->formId != moira && !npc) npc = r->formId;
        }
    for (const Record& r : esm.records()) {
        if (r.type == fourcc("REFR") && esm.worldOf(r) == F("Wasteland") && !marker && (r.flags & 0x400)) {
            std::vector<SubRecord> subs;
            std::vector<uint8_t> scratch;
            esm.subRecords(r, subs, scratch);
            for (const SubRecord& s : subs)
                if (s.type == fourcc("XMRK")) marker = r.formId;
        }
        if (r.type == fourcc("ACHR") && r.file == 0 && !npc2 && esm.worldOf(r) == megaton) npc2 = r.formId;
        if (marker && npc2) break;
    }
    auto baseOf = [&](uint32_t id) {
        std::vector<SubRecord> subs;
        std::vector<uint8_t> scratch;
        uint32_t base = 0;
        if (const Record* r = esm.byFormId(id); r && esm.subRecords(*r, subs, scratch))
            for (const SubRecord& s : subs) if (s.type == fourcc("NAME")) std::memcpy(&base, s.data, 4);
        return base;
    };

    // ---- el jugador
    const float spot[3] = {100, 250, 8};
    {
        Out o(pc.ids);
        o.raw(uint32_t(0x81)).raw(uint16_t(200)).raw(uint16_t(0)).raw(int16_t(9)).raw(uint16_t(1)).raw(uint16_t(20)).raw(uint16_t(100)).raw(312.0f).raw(int16_t(35)).put(uint16_t(0));
        for (int v : {6, 5, 7, 4, 9, 6, 3}) o.raw(uint8_t(v));
        o.b.push_back('|');
        o.text("Mar\xED" "a");
        for (int i = 0; i < 14; ++i) o.raw(uint8_t(15));
        for (int i = 0; i < 14; ++i) o.raw(uint8_t(i == 9 ? 32 : 0));  // armas pequeñas
        o.b.push_back('|');
        o.ref(G(race)).ref(0);
        o.u8(1);
        for (int i = 0; i < 130; ++i) o.f(float(i) / 100);
        o.ref(0).ref(0).f(0.5f).u32(0x00102030).count(0);
        o.u8(1);
        pc.add(7, FosForm::kNpc, 1u << 1 | 1u << 2 | 1u << 5 | 1u << 9 | 1u << 11 | 1u << 24 | 1u << 25, o.b);
    }
    {
        Out o(pc.ids);
        for (int v : {41, 36, 40, 43}) o.put(int32_t(v));
        pc.add(0x57E6A, FosForm::kClas, 2, o.b);
    }
    size_t oddFrom = 0, oddTo = 0;
    Bytes plain;  // el mismo jugador sin lo que no se sabe leer, para poder devolverlo
    for (const bool odd : {true, false}) {
        Out o(pc.ids);
        o.rawRef(shop).where(spot[0], spot[1], spot[2], 0).rawRef(G(F("MegatonPlayerHouse"))).raw(int16_t(0)).put(int16_t(0));
        for (int l = 0; l < 3; ++l)
            for (int a = 0; a < 73; ++a) o.f(l == 1 && a == av::XP ? 6400.f : l == 1 && a == av::RadiationRads ? 120.f : l == 1 && a == av::Strength ? 1.f : l == 2 && a == av::LeftAttackCondition ? -40.f : l == 0 && a == av::DamageResist ? 12.f : 0.f);
        o.f(-55);
        o.put(int8_t(0));
        o.f(1.0f);
        if (odd) o.count(2).u8(0x70).junk(3);  // un paquete: no se sabe leer
        else o.count(0);
        items(o, {{stim, 7, -1, false, 7}, {caps, 1234, -1, false, 0}, {rifle, 1, 100, true, 0}, {suit, 1, 50, true, 0}, {G(dlcItem), 1, 0, false, 0}, {0x02001234, 3, -1, false, 0}, {0xFF000999, 1, -1, false, 0}, {pip, 0, -1, true, 0}});
        o.junk(400);
        o.ref(0).ref(0);
        o.count(0);
        o.count(2).ref(note).ref(note2);
        items(o, {{stim, 0, -1, false, 0}});
        o.count(1).ref(rifle).u8(1).u8(0);
        o.count(1).ref(sniper).u8(1);
        o.count(0);
        o.count(2).ref(atom).u8(int(stage)).u8(0).ref(follow).u8(1).u8(0);
        o.count(1).ref(atom).u32(10);
        o.junk(6);
        const size_t from = pc.changed.size();
        pc.add(P, FosForm::kAchr, 1u << 3 | 1u << 4 | 1u << 5 | 1u << 11, o.b);
        if (odd) oddFrom = from, oddTo = pc.changed.size();
        else plain.assign(pc.changed.begin() + long(from), pc.changed.end()), pc.changed.resize(from), --pc.forms;
    }
    // ---- misiones, listas, lo dicho, notas leídas y globales
    auto quest = [&](uint32_t id, int flags, std::vector<int> stages, int objective, int state, double value) {
        Out o(pc.ids);
        o.u8(flags);
        o.count(uint32_t(stages.size()));
        for (int s : stages) o.u8(s).u8(1).count(1).u8(0).u8(1).raw(uint16_t(200)).put(uint16_t(2277));
        o.count(2).u32(var).put(value).u32(0x80000000u | (var + 1)).ref(moira).u8(0).u8(1);
        o.count(1).u32(uint32_t(objective)).u32(uint32_t(state));
        pc.add(G(id), FosForm::kQust, 1u << 1 | 1u << 29 | 1u << 30 | 1u << 31, o.b);
    };
    quest(atom, 1, {5, int(stage)}, 10, 1, 7);
    quest(follow, 3, {1, 200}, 20, 3, 2);
    if (dlcQuest) quest(dlcQuest, 1, {int(db.quests.at(dlcQuest).stages.front().index)}, 1, 1, 0);
    { Out o(pc.ids); o.u32(1).ref(rifle); o.b.resize(0); o.put(uint32_t(1)).ref(rifle); pc.add(list, FosForm::kFlst, 1u << 31, o.b); }
    pc.add(info, FosForm::kInfo, 1u << 31, {});
    pc.add(note, FosForm::kNote, 1u << 31, {});
    // ---- referencias
    { Out o(pc.ids); o.u32(0x20); pc.add(mine, FosForm::kRefr, 1, o.b); }
    if (box) { Out o(pc.ids); items(o, {{stim, 4, -1, false, 0}, {rifle, 1, 40, false, 0}}); pc.add(box, FosForm::kRefr, 1u << 5, o.b); }
    if (locked) { Out o(pc.ids); o.count(1).u8(0x2A).u8(50).u8(0).ref(0).u32(0).u32(0); pc.add(locked, FosForm::kRefr, 1u << 12, o.b); }
    if (door) pc.add(door, FosForm::kRefr, 1u << 23, {});
    { Out o(pc.ids); o.count(1).u8(0x2C).u8(3); pc.add(marker, FosForm::kRefr, 1u << 31, o.b); }
    { Out o(pc.ids); o.rawRef(shop).where(120, 260, 9, 1).raw(uint8_t(0)).ref(stim).count(1).u8(0x24).put(int16_t(3)); pc.add(0xFF001234, FosForm::kRefr, 1u << 31, o.b); }
    auto actor = [&](uint32_t id, int life, int mate, float x) {
        Out o(pc.ids);
        o.rawRef(shop).raw(x).raw(200.0f).raw(8.0f).raw(std::numeric_limits<float>::max()).raw(0.0f).raw(2.0f).b.push_back('|');
        o.put(int8_t(0));
        o.count(1).u8(0x8B).raw(x).raw(200.0f).put(8.0f).ref(shop).u32(1).u8(0);
        items(o, {{stim, 3, -1, false, 0}});
        o.junk(60);
        o.u8(mate).u32(0).u32(0).u8(0).u8(0).u32(0).u8(0).u32(0).u8(0).u32(0).u32(0).u32(0).ref(0).ref(id == moira ? baseOf(id) : 0).ref(0);  // la base casi nunca la dice
        if (life >= 0) o.u8(life);
        if (life >= 0) o.count(1).u8(0x40).f(-1);
        o.put(uint16_t(1)).put(uint16_t(1)).u8(0).u32(0x101).u8(0).u32(0).u8(0).u8(0);
        for (int i = 0; i < 2; ++i) o.raw(0.0f).raw(0.0f).put(0.0f);
        o.u32(0).u8(0).u8(0).u8(0).u8(0).u8(1).u32(6).u32(0xDA209).u32(0);
        o.junk(10);
        pc.add(id, FosForm::kAchr, 2 | 1u << 5 | 1u << 11 | (life >= 0 ? 1u << 10 | 1u << 22 : 0), o.b);
    };
    actor(moira, -1, 1, 140);
    if (npc) actor(npc, 2, 0, 60);
    if (npc2) actor(npc2, 2, 0, 40);
    pc.add(0x02000800, FosForm::kRefr, 1, {1, 2});  // del mod que no está

    Out stats(pc.ids), where(pc.ids), globals(pc.ids);
    stats.u32(4).u32(3).u32(21).u32(9).u32(14);
    where.u32(0).ref(0).put(int32_t(0)).put(int32_t(0)).ref(shop).raw(spot[0]).raw(spot[1]).put(spot[2]).ref(atom).u32(10).f(0).u32(9).u8(0);
    globals.count(2).ref(F("GameHour")).f(17.5f).ref(F("GameDaysPassed")).f(33.0f);
    const Bytes fos = pc.file("Mar\xED" "a", 9, "Craterside Supply", stats.b, where.b, globals.b, false);
    const Bytes fos2 = pc.file("Mar\xED" "a", 9, "Craterside Supply", stats.b, where.b, globals.b, true);

    Pc clear = pc;
    clear.changed.erase(clear.changed.begin() + long(oddFrom), clear.changed.begin() + long(oddTo));
    clear.changed.insert(clear.changed.begin() + long(oddFrom), plain.begin(), plain.end());
    const Bytes fos3 = clear.file("Mar\xED" "a", 9, "Craterside Supply", stats.b, where.b, globals.b, true);
    std::puts("== el fichero");
    const Bytes save = packPcSave(esm, fos, &err);
    if (!check(!save.empty(), "se entiende " + err)) return 1;
    check(!packPcSave(esm, fos2, &err).empty(), "y con el idioma en la cabecera " + err);
    SaveHeader h;
    Image pic;
    check(readSaveHeader(save, h) && h.level == 9 && h.place == "Craterside Supply" && std::abs(h.played - (12 * 3600 + 34 * 60 + 56)) < 1 && h.cellEdid == "MegatonCratersideSupply", "la lista enseña el nivel, el sitio y el tiempo");
    check(readSavePicture(save, pic) && pic.width == kSavePictureW && pic.rgba.size() > 4 && std::abs(pic.rgba[0] - 200) < 10 && std::abs(pic.rgba[1] - 100) < 10, "y la foto");
    int accepted = 0, tried = 0;
    for (size_t cut = 0; cut < fos.size(); cut += std::max<size_t>(1, fos.size() / 60)) {
        ++tried;
        std::string e;
        if (!packPcSave(esm, Bytes(fos.begin(), fos.begin() + long(cut)), &e).empty()) ++accepted;
    }
    check(accepted == 0, "cortado por " + std::to_string(tried) + " sitios no se importa, ni se cierra");
    {
        // Como en las gafas: dos buenas y una que no lo es, en la carpeta donde las deja la pantalla 2D
        namespace fs = std::filesystem;
        const fs::path root = fs::temp_directory_path() / ("f3importa_" + std::to_string(uint64_t(seconds() * 1e6))), in = root / "importar";
        fs::create_directories(in);
        for (const auto& [name, bytes] : {std::pair<std::string, Bytes>{"000.fos", fos}, {"001.fos", Bytes(5000, 'x')}, {"002.fos", fos3}})
            std::ofstream(in / name, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
        SaveStore store((root / "partidas").string());
        const bool before = pcSavesWaiting(in.string());
        const PcImport r = importPcSaves(esm, in.string(), store);
        const auto list = store.list();
        check(before && r.done == 2 && r.failed == 1 && list.size() == 2 && !pcSavesWaiting(in.string()), "de tres ficheros elegidos, dos a la lista y uno que no es una partida");
        check(list.size() == 2 && list[0].player == "Mar\xC3\xAD" "a" && list[0].header.when > list[1].header.when, "con su nombre, y la última arriba");
        // Una de las gafas, sacada con Export y traída otra vez
        Bytes mine, back;
        check(store.read(list[0].name, mine) && !mine.empty(), "se lee la que se va a sacar");
        fs::create_directories(in);
        std::ofstream(in / "000.fos", std::ios::binary).write(reinterpret_cast<const char*>(mine.data()), std::streamsize(mine.size()));
        const std::string next = store.newName();
        const PcImport again = importPcSaves(esm, in.string(), store);
        check(again.done == 1 && again.failed == 0 && store.read(next, back) && back == mine && store.list().size() == 3, "una de las gafas vuelve idéntica, sin pisar ninguna");
        // La primera, jugada aquí y devuelta con Export; la otra, sin jugar, no hace falta
        {
            Player g(esm, db, "Alice");
            Bytes first;
            store.read(list[0].name, first);
            g.start();
            check(g.w->loadGame(first, &err), "se juega una de las traídas " + err);
            g.w->cellReady(true), play(g, 2), g.cs.addItem(P, stim, 3, true);
            store.write(store.newName(), g.w->saveGame());
            const std::string before = FaceState::get().save();
            const PcExports x = exportPcSaves(esm, store), y = exportPcSaves(esm, store);
            int fosses = 0;
            std::error_code none;
            for (const auto& f : fs::directory_iterator(root / "partidas" / "pc" / "salida", none)) fosses += f.path().extension() == ".fos" && packPcSave(esm, slurp(f.path().u8string())).size() > 100;
            check(x.done == 1 && !x.failed && !x.noBase && y.done == 1 && y.log.empty() && fosses == 1, "de las cuatro, la que se ha jugado sale en .fos (" + x.log + ")");
            check(FaceState::get().save() == before, "sin tocar la partida en marcha");
        }
        fs::remove_all(root);
    }
    std::mt19937 dice(7);
    int survived = 0;
    {
        Player w(esm, db, "Alice");
        w.start();
        for (int i = 0; i < broken; ++i) {
            Bytes bad = fos;
            for (int k = 0; k < 12; ++k) bad[64 * 36 * 3 + dice() % (bad.size() - 64 * 36 * 3)] = uint8_t(dice());
            const Bytes s = packPcSave(esm, bad);
            if (!s.empty()) w.w->loadGame(s, nullptr);
            ++survived;
        }
    }
    check(survived == broken, "con " + std::to_string(broken) + " ficheros estropeados al azar, no se cierra");

    std::puts("== la partida");
    Talker p(esm, db, "Alice");
    p.what = log ? "" : "partida";
    p.start();
    p.cs.addItem(P, rifle, 5, true);  // lo de la partida de antes no se queda
    if (!check(p.w->loadGame(save, &err), "se carga " + err)) return 1;
    auto looks = [&](Player& g, const std::string& when) {
        std::printf("-- %s\n", when.c_str());
        GameWorld& w = *g.w;
        CharacterSystem& c = g.cs;
        ActorStats& s = c.player();
        check(GameWorld::onlineName(w.onlineGame()) == "Mar\xC3\xAD" "a" && c.playerFemale(), "se llama María y es una mujer");
        ActorLook look;
        RaceInfo tone;
        readRace(esm, race, tone);
        check(FaceState::get().playerLook(look) && look.race == race && std::abs(look.face.gs[10] - 0.1f) < 1e-4f && std::abs(look.face.ts[0] - 0.8f - tone.face[1].ts[0]) < 1e-4f && std::abs(look.hairColor[0] - 0x30 / 255.f) < 1e-3f, "con su raza, su cara y su color de pelo");
        check(c.level(P) == 9 && s.base(av::XP) == 6400 && s.base(av::Karma) == 312, "nivel 9, 6400 de experiencia y 312 de karma");
        check(s.base(av::Strength) == 7 && s.base(av::Intelligence) == 9 && s.base(av::Luck) == 3, "S.P.E.C.I.A.L. con lo que han sumado los guiones");
        const double guns = s.base(av::SmallGuns), barter = s.base(av::Barter);
        check(guns == 2 + 6 * 2 + 2 + 15 + 32 && barter == 2 + 4 * 2 + 2, "habilidades: la fórmula, las destacadas y los puntos (" + std::to_string(int(guns)) + " y " + std::to_string(int(barter)) + ")");
        check(s.tags() == std::set<int>({36, 40, 41, 43}), "las cuatro destacadas");
        check(std::abs(s.damageOf(av::Health) - 55) < 6 && s.damageOf(av::LeftAttackCondition) == 40 && s.base(av::RadiationRads) == 120, "la salud que le faltaba, el brazo herido y la radiación");
        check(c.itemCount(P, stim) == 7 && c.itemCount(P, caps) == 1234 && c.itemCount(P, rifle) == 1 && c.itemCount(P, dlcItem) == 1, "inventario, con lo del DLC en su sitio");
        const ItemInfo* in = c.items().item(rifle);
        check(c.isEquipped(P, rifle) && c.isEquipped(P, suit) && std::abs(c.itemCondition(P, rifle) - 100.f / float(in->health)) < 0.02f, "el rifle en la mano, con su estado, y el mono puesto");
        check(c.pipBoyAvailable(), "y el Pip-Boy");
        check(c.perkRank(sniper) == 1 && c.noteList().size() == 2 && c.noteRead(note) && !c.noteRead(note2), "ventajas, y notas leídas y sin leer");
        check(c.miscStat(0) == 3 && c.miscStat(1) >= 21 && c.miscStat(3) == 14, "estadísticas del Pip-Boy");
        float at[3];
        check(w.refPos(P, at) && w.refCell(P) == shop && std::hypot(at[0] - spot[0], at[1] - spot[1]) < 1, "en el mismo sitio");
        check(std::abs(w.hour() - 17.5) < 0.5 && int(w.daysPassed()) == 33, "a la misma hora, el día 33");
        const QuestRuntime& rt = w.quests();
        check(rt.running(atom) && rt.getStage(atom) == int(stage) && rt.stageDone(atom, 5) && !rt.completed(atom), "The Power of the Atom, por su etapa");
        check(rt.completed(follow) && rt.getStage(follow) == 200, "otra misión, completada");
        check(!dlcQuest || rt.running(dlcQuest), "y una de un DLC, en marcha");
        check(w.objectivesShown().count({atom, 10}) && !w.objectivesDone().count({atom, 10}) && w.objectivesDone().count({follow, 20}), "objetivos pendientes y hechos");
        check(!w.enabled(mine), "la mina que ya había cogido no está");
        check(!box || (c.itemCount(box, stim) >= 4 && c.itemCount(box, rifle) >= 1), "lo que dejó en un contenedor");
        check(!npc || w.combatHooks().isDead(npc), "un muerto de la tienda");
        check(!npc2 || w.combatHooks().isDead(npc2), "y uno de fuera");
        check(!w.combatHooks().isDead(moira) && w.refPos(moira, at) && w.refCell(moira) == shop && w.isTeammate(moira), "Moira, viva, en la tienda y de compañera");
        check(c.itemCount(moira, stim) >= 3, "y lo que llevaba encima");
        check(w.enabled(0xFF001234) && w.refBase(0xFF001234) == stim, "lo que se había caído al suelo");
        bool found = false;
        for (const auto& m : w.mapMarkers()) found = found || (m.ref == marker && m.state == 2);
        check(found, "un sitio descubierto en el mapa");
        const std::vector<uint32_t> added = addedForms(list);
        check(std::find(added.begin(), added.end(), rifle) != added.end(), "lo que un guion había añadido a una lista");
    };
    looks(p, "recién cargada");
    play(p, 3);
    check(!p.cs.playerDead() && p.w->canSave(), "se puede jugar y guardar");
    const Bytes again = p.w->saveGame();
    std::vector<SaveSection> secs;
    bool pcInside = false;
    if (unpackSave(again, secs)) for (const SaveSection& s : secs) pcInside = pcInside || s.tag == fourcc("FOS3");
    check(!pcInside && again.size() > 1000, "guardada es una partida normal (" + std::to_string(again.size() / 1024) + " KB)");
    Player q(esm, db, "Alice");
    q.start();
    if (check(q.w->loadGame(again, &err), "y se vuelve a cargar " + err)) looks(q, "guardada aquí y vuelta a cargar");
    std::puts("== y devolverla al PC");
    const int others = failures;
    const int bad = exportChecks(esm, db, fos3, 2, "", false);
    failures = others + bad;
    {
        // Una partida de PC en la que la ficha del jugador sigue siendo la del juego
        FosFile f;
        f.open(fos3), f.read(esm);
        FosPatch bare(f, esm);
        for (const FosForm& x : f.forms)
            if (x.type == FosForm::kNpc && x.id == 7) bare.set(x, x.flags & ~2u, Bytes(x.data + 25, x.data + x.size));
        const Bytes early = bare.build();
        Player g(esm, db, "Alice");
        g.start();
        if (check(g.w->loadGame(packPcSave(esm, early, &err), &err), "una partida de PC muy temprana " + err)) {
            g.cs.player().setLevel(11);
            const PcExport e = exportPcSave(esm, db, early, g.w->saveGame());
            FosFile h;
            FosPlayer me;
            check(h.open(e.fos) && h.read(esm) && readFosPlayer(h, [&](uint32_t id) { const Record* r = esm.byFormId(id); return r ? r->type : 0u; }, me) && me.level == 11 && h.level == 11 && me.hasBase && me.name == "Mar\xC3\xAD" "a",
                  "el nivel llega aunque no trajera la ficha " + e.error);
        }
    }
    const PcExport no = exportPcSave(esm, db, fos, again);
    check(no.fos.empty() && !no.error.empty(), "con un jugador que no se entiende entero no se toca: " + no.error);
    std::puts("== una partida larga");
    {
        // Miles de referencias de todo el Yermo, movidas y con cosas dentro: lo que tarda en convertirse
        int many = 0;
        for (const Record& r : esm.records()) {
            if (r.file != 0 || (r.type != fourcc("REFR") && r.type != fourcc("ACHR") && r.type != fourcc("ACRE")) || r.formId == P || r.formId % 13) continue;
            Out o(pc.ids);
            o.rawRef(F("Wasteland")).where(float(many % 200 - 100) * 900, float(many / 200 - 50) * 900, 500, 0).b.push_back('|');
            if (r.type != fourcc("REFR")) o.put(int8_t(0));
            o.count(2).u8(0x1E).u32(4).u8(0x60).u32(9);
            pc.add(r.formId, r.type == fourcc("REFR") ? FosForm::kRefr : r.type == fourcc("ACHR") ? FosForm::kAchr : FosForm::kAcre, 2 | 1u << 11, o.b);
            if (++many == 25000) break;
        }
        const Bytes big = pc.file("Mar\xED" "a", 9, "Craterside Supply", stats.b, where.b, globals.b, false);
        double t = seconds();
        const Bytes s = packPcSave(esm, big, &err);
        const double packed = seconds() - t;
        Player l(esm, db, "Alice");
        l.start();
        t = seconds();
        const bool ok = l.w->loadGame(s, &err);
        const double took = seconds() - t;
        std::printf("    %d referencias, %zu KB: %.2f s en comprobarla y %.2f s en cargarla\n", many, big.size() / 1024, packed, took);
        check(ok && packed + took < 8, "se convierte sin eternizarse " + err);
        t = seconds();
        const Bytes back = l.w->saveGame();
        std::printf("    guardada: %zu KB en %.2f s\n", back.size() / 1024, seconds() - t);
    }
    std::puts(failures ? "HAY FALLOS" : "todo bien");
    return failures != 0;
}
