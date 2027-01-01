#include "world/export_pc.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <memory>

#include "data/dds.h"
#include "data/fos_write.h"
#include "world/character.h"
#include "world/facegen.h"
#include "world/game_world.h"
#include "world/import_pc.h"
#include "world/leveled.h"
#include "world/savegame.h"
#include "world/script_edits.h"

namespace f3 {
namespace {

constexpr uint32_t kDeleted = 0x20, kDisabled = 0x800, kPlayer = 0x14;
constexpr uint32_t bit(int n) { return 1u << n; }
using Bytes = std::vector<uint8_t>;

// Un mundo sin nada que pintar, solo para leer una partida
struct Loaded : GameView {
    CharacterSystem cs;
    std::unique_ptr<GameWorld> w;
    Loaded(const EsmFile& esm, const QuestDb& db) : cs(esm) {
        cs.load(nullptr);
        w = std::make_unique<GameWorld>(esm, db, *this);
        cs.attachQuests(&db, &w->objectivesShown(), &w->objectivesDone());
        GameHooks h;
        h.actors = &cs, h.character = &cs;
        w->setHooks(h);
    }
};

bool sameItems(const PcItems& a, const PcItems& b) {
    auto covers = [](const PcItems& x, const PcItems& y) {
        for (const auto& [form, n] : x) {
            const auto it = y.find(form);
            if ((it == y.end() ? 0 : it->second.first) != n.first) return false;
            if (n.first && std::fabs(it->second.second - n.second) > 0.01f) return false;
        }
        return true;
    };
    return covers(a, b) && covers(b, a);
}

}  // namespace

// ------------------------------------------------------------------ lo que hay en una partida

std::map<uint32_t, PcQuest> QuestRuntime::exportQuests() const {
    std::map<uint32_t, PcQuest> out;
    for (const auto& [id, s] : quests_) out[id] = {s.running, s.completed, s.done, {s.locals.v.begin(), s.locals.v.end()}};
    return out;
}

std::map<uint32_t, double> QuestRuntime::exportVars(uint32_t ref) const {
    const auto it = refLocals_.find(ref);
    if (it == refLocals_.end()) return {};
    return {it->second.v.begin(), it->second.v.end()};
}

void QuestRuntime::exportVarRefs(std::set<uint32_t>& out) const {
    for (const auto& [id, l] : refLocals_)
        if (!l.v.empty()) out.insert(id);
}

std::set<uint32_t> QuestRuntime::refVars(uint32_t id) {
    std::set<uint32_t> out;
    if (const ScriptCode* s = script(id))
        for (const ScriptRef& r : s->refs)
            if (r.isLocal) out.insert(r.id);
    return out;
}

bool CharacterSystem::exportItems(uint32_t ref, PcItems& out) {
    const auto it = actors_.find(ref);
    if (it == actors_.end() || !it->second.invInit) return false;
    for (const InvEntry& e : it->second.inv.items()) {
        auto& [n, condition] = out[e.form];
        condition = n ? std::max(condition, e.condition) : e.condition;
        n += e.count;
    }
    return true;
}

void CharacterSystem::exportItemRefs(std::set<uint32_t>& out) {
    for (const auto& [id, a] : actors_)
        if (a.invInit) out.insert(id);
}

void CharacterSystem::exportPc(PcPlayer& out) {
    ActorStats& s = player();
    out.level = s.level();
    for (int a = 0; a < av::Count; ++a) {
        if (av::isSpecial(a) || av::isSkill(a) || a == av::Karma || a == av::XP || a == av::RadiationRads) out.base[a] = s.base(a);
        else if (a == av::Health || (a >= av::PerceptionCondition && a <= av::BrainCondition)) out.lost[a] = s.damageOf(a);
    }
    exportItems(kPlayerRef, out.items);
    out.perks = perks_, out.notes = noteList_, out.read = readNotes_;
    out.misc = {misc_.begin(), misc_.end()};
}

void GameWorld::exportRefs(std::set<uint32_t>& out) {
    std::set<uint32_t> loose;
    for (auto& [id, s] : refs_)
        if (s.placed || refHash(s) != s.pristine) out.insert(id);
    out.insert(hooks_.combat->deadRefs().begin(), hooks_.combat->deadRefs().end());
    out.insert(x_.deleted.begin(), x_.deleted.end()), out.insert(x_.teammates.begin(), x_.teammates.end());
    for (const auto& [id, state] : x_.mapMarkers) out.insert(id);
    rt_.exportVarRefs(out);
    hooks_.actors->exportItemRefs(out);
    out.erase(QuestRuntime::kPlayerRef);
}

bool GameWorld::exportRef(uint32_t id, PcRef& out) {
    RefState* s = ref(id);
    if (!s) return false;
    out = {};
    out.actor = s->actor, out.placed = s->placed, out.base = s->base, out.baseType = s->baseType, out.bornDead = s->bornDead;
    out.deleted = x_.deleted.count(id) != 0;
    out.off = out.deleted || !s->enabled;
    out.locked = s->locked, out.lockLevel = s->lockDiff, out.lockKey = s->lockKey;
    out.dead = s->actor && hooks_.combat->isDead(id), out.mate = x_.teammates.count(id) != 0;
    out.cell = s->cell, out.world = s->world, out.homeCell = s->homeCell, out.script = s->script;
    if (const Record* home = s->homeCell ? esm_.byFormId(s->homeCell) : nullptr) out.homeWorld = esm_.worldOf(*home);
    std::copy(std::begin(s->pos), std::end(s->pos), out.pos);
    std::copy(std::begin(s->rot), std::end(s->rot), out.rot);
    std::copy(std::begin(s->homePos), std::end(s->homePos), out.homePos);
    if (const auto it = x_.mapMarkers.find(id); it != x_.mapMarkers.end()) out.marker = it->second;
    if (const auto it = x_.dropped.find(id); it != x_.dropped.end()) out.count = it->second.first, out.condition = it->second.second;
    if (s->actor || s->baseType == fourcc("CONT")) out.hasItems = hooks_.actors->exportItems(id, out.items);
    out.vars = rt_.exportVars(id);
    return true;
}

void GameWorld::exportPlace(uint32_t& world, uint32_t& cell, float pos[3], float rot[3]) {
    const RefState& p = player();
    world = p.world, cell = p.cell;
    std::copy(std::begin(p.pos), std::end(p.pos), pos);
    std::copy(std::begin(p.rot), std::end(p.rot), rot);
}

// ------------------------------------------------------------------ de ahí al .fos

namespace {

// Una referencia del .fos, en trozos que se pueden cambiar
struct Parts {
    uint32_t flags = 0;
    Bytes place, process, scale, tail;
    uint32_t marks = 0;
    std::vector<std::pair<uint8_t, Bytes>> extras;
    Bytes items;
    bool hasItems = false;
    size_t lifeAt = 0, mateAt = 0;  // en tail; 0: no se sabe
};

class Exporter {
public:
    Exporter(const EsmFile& esm, const FosFile& f, Loaded& was, Loaded& now) : esm_(esm), f_(f), patch(f, esm), was_(was), now_(now) {}

    bool run(const FosTypeOf& type, std::string* error) {
        for (const FosForm& x : f_.forms) forms_[{x.type <= FosForm::kAcre ? 0 : x.type, x.id}] = &x;
        globals();
        if (!player(type, error)) return false;
        refs();
        quests();
        simple(now_.w->exportSaid(), was_.w->exportSaid(), FosForm::kInfo);
        simple(me_.read, had_.read, FosForm::kNote);
        return true;
    }

    int noMold() const { return nNoMold_; }
    std::string summary() const {
        std::string s = std::to_string(patch.edits()) + " formas: " + std::to_string(nRefs_) + " referencias, " + std::to_string(nQuests_) + " misiones, " +
                        std::to_string(nDead_) + " muertos, " + std::to_string(nItems_) + " inventarios, " + std::to_string(nDropped_) + " en el suelo";
        if (nUnread_ || nActors_ || nNoMold_) s += "; sin pasar: " + std::to_string(nUnread_) + " que no se entienden, " + std::to_string(nActors_) + " personajes creados, " + std::to_string(nNoMold_) + " sin molde";
        return s;
    }

private:
    const EsmFile& esm_;
    const FosFile& f_;

public:
    FosPatch patch;

private:
    Loaded &was_, &now_;
    std::map<std::pair<int, uint32_t>, const FosForm*> forms_;
    std::map<uint32_t, uint32_t> created_;  // lo creado aquí -> su número en el PC
    PcPlayer had_, me_;
    Parts mold_[2];
    int moldState_[2] = {0, 0};  // 1: lo hay, -1: no
    int nRefs_ = 0, nQuests_ = 0, nDead_ = 0, nItems_ = 0, nDropped_ = 0, nUnread_ = 0, nActors_ = 0, nNoMold_ = 0;

    const FosForm* form(int type, uint32_t id) const {
        const auto it = forms_.find({type <= FosForm::kAcre ? 0 : type, id});
        return it == forms_.end() ? nullptr : it->second;
    }
    void put(const FosForm* x, uint32_t id, uint8_t type, uint32_t flags, Bytes data) {
        if (x) patch.set(*x, flags, std::move(data));
        else patch.add(id, type, flags, std::move(data));
    }

    void globals() {
        const auto a = was_.w->quests().exportGlobals();
        for (const auto& [id, v] : now_.w->quests().exportGlobals())
            if (const auto it = a.find(id); it == a.end() || it->second != v) patch.globals[id] = float(v);
    }

    void simple(const std::set<uint32_t>& now, const std::set<uint32_t>& was, uint8_t type) {
        for (uint32_t id : now)
            if (!was.count(id) && !form(type, id) && patch.knows(id)) patch.add(id, type, bit(31), {});
    }

    // ---- objetos
    // Una lista de las del .fos con los cambios: lo que no ha cambiado se copia como estaba
    bool items(const FosForm* x, const std::vector<FosItem>& old, const PcItems& a, const PcItems& b, FosOut& out) {
        auto count = [](const PcItems& m, uint32_t form) { const auto it = m.find(form); return it == m.end() ? 0 : it->second.first; };
        auto state = [&](const PcItems& m, uint32_t form) {  // lo que no se gasta está siempre entero
            const auto it = m.find(form);
            const ItemInfo* in = it == m.end() ? nullptr : now_.cs.items().item(form);
            return in && in->health > 0 ? it->second.second : 1.0f;
        };
        std::set<uint32_t> changed;
        for (const PcItems* m : {&a, &b})
            for (const auto& [form, n] : *m)
                if (patch.knows(form) && form >> 24 != 0xFF && (count(a, form) != count(b, form) || (count(b, form) && std::fabs(state(a, form) - state(b, form)) > 0.01f))) changed.insert(form);
        if (changed.empty()) return false;
        FosOut body(patch);
        size_t n = 0;
        auto entry = [&](uint32_t form, const FosItem* it) {
            const int total = count(b, form), delta = (it ? it->delta : 0) + total - count(a, form);
            const ItemInfo* in = now_.cs.items().item(form);
            const float full = in && in->health > 0 ? float(in->health) : 0;
            const float health = state(b, form) * full;
            const bool worse = full > 0 && state(b, form) < 0.995f;
            // Las pilas que ya tenía se quedan mientras quepan: primero, la que lleva puesta
            std::vector<const FosStack*> keep;
            int kept = 0;
            if (it)
                for (const bool worn : {true, false})
                    for (const FosStack& s : it->stacks)
                        if (s.worn == worn && kept + s.count <= total) keep.push_back(&s), kept += s.count;
            bool told = false;
            FosOut stacks(patch);
            size_t ns = 0;
            for (const FosStack* s : keep) {
                FosOut one(patch);
                if (!s->healthAt && !told && worse) {  // estaba entero, y ya no
                    FosReader r(f_, *x);
                    r.seek(s->from);
                    const uint32_t extras = r.count();
                    one.count(extras + 1).copy(*x, r.at(), s->to).u8(0x25).f(health), told = true;
                } else {
                    one.copy(*x, s->from, s->to);
                    if (s->healthAt && !told) std::memcpy(&one.bytes[s->healthAt - s->from], &health, 4), told = true;
                }
                stacks.copy(one.bytes.data(), one.bytes.data() + one.bytes.size()), ++ns;
            }
            if (worse && !told && total > kept) {
                const int left = total - kept;
                stacks.count(left > 1 ? 2 : 1);
                if (left > 1) stacks.u8(0x24).put(int16_t(std::min(left, 32767)));
                stacks.u8(0x25).f(health), ++ns;
            }
            if (!total && !delta) return;  // no lo traía de serie: ya no está
            body.ref(form).put(int32_t(delta)).count(ns);
            body.copy(stacks.bytes.data(), stacks.bytes.data() + stacks.bytes.size()), ++n;
        };
        for (const FosItem& it : old) {
            if (changed.count(it.form)) entry(it.form, &it), changed.erase(it.form);
            else body.copy(*x, it.from, it.to), ++n;
        }
        for (uint32_t form : changed) entry(form, nullptr);
        out.count(n).copy(body.bytes.data(), body.bytes.data() + body.bytes.size());
        return true;
    }

    // ---- variables de un guion: la lista entera, con las cambiadas. tail: lo que va detrás
    void vars(const FosForm* x, const FosVars* old, size_t end, const std::map<uint32_t, double>& a, const std::map<uint32_t, double>& b, uint32_t script, FosOut& out) {
        const std::set<uint32_t> refs = now_.w->quests().refVars(script);
        std::map<uint32_t, double> changed;
        for (const auto& [id, v] : b)
            if (const auto it = a.find(id); (it == a.end() ? 0.0 : it->second) != v) changed[id] = v;
        FosOut body(patch);
        size_t n = 0;
        auto one = [&](uint32_t id, double v, bool isRef) {
            if (isRef) body.u32(id | 0x80000000u).ref(refId(uint32_t(v)));
            else body.u32(id).put(v);
            ++n;
        };
        if (old)
            for (size_t i = 0; i < old->starts.size(); ++i) {
                const size_t from = old->starts[i], to = i + 1 < old->starts.size() ? old->starts[i + 1] : old->tail;
                uint32_t id = 0;
                std::memcpy(&id, x->data + from, 4);
                const auto it = changed.find(id & 0x7FFFFFFF);
                if (it == changed.end()) body.copy(*x, from, to), ++n;
                else one(it->first, it->second, id >> 31), changed.erase(it);
            }
        for (const auto& [id, v] : changed) one(id, v, refs.count(id) != 0);
        out.count(n).copy(body.bytes.data(), body.bytes.data() + body.bytes.size());
        if (old) out.copy(*x, old->tail, end);
        else out.u8(0).u8(0);
    }
    uint32_t refId(uint32_t id) const {
        if (id >> 24 != 0xFF) return id;
        if (const auto it = created_.find(id); it != created_.end()) return it->second;
        return form(0, id) ? id : 0;
    }

    // ---- el jugador
    bool player(const FosTypeOf& type, std::string* error) {
        auto fail = [&](const char* e) { if (error) *error = e; return false; };
        was_.cs.exportPc(had_), now_.cs.exportPc(me_);
        const SaveHeader h = now_.w->saveHeader();
        patch.level = me_.level, patch.place = h.place, patch.played = h.played;
        for (const auto& [i, v] : me_.misc)
            if (i >= 0 && size_t(i) < patch.stats.size()) patch.stats[size_t(i)] = uint32_t(std::max(0.0, v));
        uint32_t world = 0, cell = 0;
        float pos[3], rot[3];
        now_.w->exportPlace(world, cell, pos, rot);
        if (!patch.knows(cell) || !patch.knows(world ? world : cell)) return fail("está en un sitio que esa partida de PC no tiene");
        patch.player(world, cell, pos);

        FosPlayer p;
        const FosForm *x = form(FosForm::kAchr, kPlayer), *base = form(FosForm::kNpc, 7);
        if (!x || !readFosPlayer(f_, type, p) || !p.at.whole || !p.hasLists || !p.hasLog) return fail("no se entiende del todo el jugador de la partida de PC");
        if (me_.level != had_.level) level(base);
        FosOut o(patch);
        o.rawRef(world ? world : cell);
        for (float v : pos) o.raw(v);
        for (float v : rot) o.raw(v);
        o.bar();
        // Sus valores: la diferencia va a lo que han cambiado los guiones; lo que falta de salud, al daño
        Bytes values(x->data + p.valuesAt, x->data + p.at.process);
        auto shift = [&](int list, int a, double d) {
            float v = 0;
            uint8_t* at = &values[size_t(list * FosPlayer::kValues + a) * 5];
            std::memcpy(&v, at, 4), v = float(v + d), std::memcpy(at, &v, 4);
        };
        for (const auto& [a, v] : me_.base) {
            double d = v - had_.base[a];
            if (a >= FosPlayer::kValues || std::fabs(d) < 1e-6) continue;
            if (a == av::XP) d = v - (double(p.perm[a]) + p.damage[a]);  // al traerla puede haber subido a la que pide su nivel
            shift(1, a, d);
        }
        for (const auto& [a, v] : me_.lost)
            if (const double d = v - had_.lost[a]; a < FosPlayer::kValues && std::fabs(d) > 1e-6) shift(2, a, -d);
        o.copy(values.data(), values.data() + values.size());
        o.copy(*x, p.at.process, p.at.items);
        if (items(x, p.items, had_.items, me_.items, o)) ++nItems_;
        else o.copy(*x, p.at.items, p.at.tail);
        // Las listas de su cola
        const size_t notesEnd = skipList(*x, p.notesAt, 0), perksEnd = skipList(*x, p.perksAt, 1), logEnd = skipList(*x, p.logAt, 2), goalsEnd = skipList(*x, p.goalsAt, 3);
        if (!notesEnd || !perksEnd || !logEnd || !goalsEnd || p.at.tail > p.notesAt) return fail("no se entienden las listas del jugador de la partida de PC");
        o.copy(*x, p.at.tail, p.notesAt);
        const std::set<uint32_t> hadNotes(had_.notes.begin(), had_.notes.end());
        std::vector<uint32_t> fresh;
        for (uint32_t n : me_.notes)
            if (!hadNotes.count(n) && patch.knows(n) && n >> 24 != 0xFF) fresh.push_back(n);
        list(*x, p.notesAt, notesEnd, fresh.size(), false, o, [&](FosOut& l) { for (uint32_t n : fresh) l.ref(n); });
        o.copy(*x, notesEnd, p.perksAt);
        perks(*x, p.perksAt, perksEnd, o);
        o.copy(*x, perksEnd, p.logAt);
        log(*x, p.logAt, logEnd, goalsEnd, o);
        o.copy(*x, goalsEnd, x->size);
        patch.set(*x, (x->flags & ~(bit(2) | bit(3))) | bit(1), std::move(o.bytes));
        return true;
    }
    // El nivel va en su ficha (ACBS). Si en esa partida aún es la de los datos del juego, se le pone entera
    void level(const FosForm* x) {
        Bytes d = x ? Bytes(x->data, x->data + x->size) : Bytes();
        const size_t at = x && x->has(0) && !(x->has(1) && d.size() > 24 && d[24] == '|') ? 5 : 0;
        uint32_t flags = x ? x->flags : 0;
        if (!x || !x->has(1)) {
            std::vector<SubRecord> subs;
            std::vector<uint8_t> scratch;
            const Record* r = esm_.byFormId(7);
            if (!r || !esm_.subRecords(*r, subs, scratch) || d.size() < at) return;
            for (const SubRecord& s : subs)
                if (s.type == fourcc("ACBS") && s.size == 24) {
                    Bytes acbs(s.data, s.data + 24);
                    acbs.push_back('|');
                    d.insert(d.begin() + long(at), acbs.begin(), acbs.end()), flags |= bit(1);
                }
        }
        if (!(flags & bit(1)) || d.size() < at + 25 || d[at + 24] != '|') return;
        const int16_t lv = int16_t(me_.level);
        std::memcpy(&d[at + 8], &lv, 2);
        put(x, 7, FosForm::kNpc, flags, std::move(d));
    }
    // Dónde acaba una lista de referencias. kind 0: solas; 1: con un byte; 2: con dos; 3: con un número
    size_t skipList(const FosForm& x, size_t at, int kind) const {
        FosReader r(f_, x);
        r.seek(at);
        for (uint32_t n = r.count(); n && r.ok(); --n) {
            r.ref();
            if (kind == 1 || kind == 2) r.get<uint8_t>();
            if (kind == 2) r.get<uint8_t>();
            if (kind == 3) r.get<uint32_t>();
        }
        return r.ok() ? r.at() : 0;
    }
    template <class Fn>
    void list(const FosForm& x, size_t at, size_t end, size_t more, bool front, FosOut& o, Fn&& add) {
        if (!more) { o.copy(x, at, end); return; }
        FosReader r(f_, x);
        r.seek(at);
        const uint32_t n = r.count();
        o.count(n + more);
        if (front) add(o);
        o.copy(x, r.at(), end);
        if (!front) add(o);
    }
    void perks(const FosForm& x, size_t at, size_t end, FosOut& o) {
        FosReader r(f_, x);
        r.seek(at);
        std::vector<std::pair<uint32_t, int>> all;
        size_t n = r.count();
        FosOut body(patch);
        std::set<uint32_t> seen;
        for (size_t i = n; i && r.ok(); --i) {
            const size_t from = r.at();
            const uint32_t id = r.ref();
            r.get<uint8_t>();
            seen.insert(id);
            const auto it = me_.perks.find(id);
            if (it != me_.perks.end() && it->second != (had_.perks.count(id) ? had_.perks.at(id) : 0)) body.copy(x, from, from + 4).u8(it->second);
            else body.copy(x, from, r.at());
        }
        for (const auto& [id, rank] : me_.perks)
            if (!seen.count(id) && patch.knows(id)) body.ref(id).u8(rank), ++n;
        o.count(n).copy(body.bytes.data(), body.bytes.data() + body.bytes.size());
        (void)end;
    }
    // El diario (etapas con texto) y los objetivos que enseña el Pip-Boy: lo nuevo, delante
    void log(const FosForm& x, size_t logAt, size_t logEnd, size_t goalsEnd, FosOut& o) {
        const auto a = was_.w->quests().exportQuests();
        std::vector<std::array<uint32_t, 3>> lines;
        for (const auto& [id, q] : now_.w->quests().exportQuests()) {
            const auto before = a.find(id);
            const auto known = now_.w->questDb().quests.find(id);
            if (known == now_.w->questDb().quests.end() || !patch.knows(id)) continue;
            uint32_t index = 0;
            for (const QuestStage& s : known->second.stages) {
                const bool fresh = q.done.count(s.index) && !(before != a.end() && before->second.done.count(s.index));
                if (fresh && s.index < 256 && !s.entries.empty() && !s.entries[0].logText.empty() && index < 256) lines.push_back({id, s.index, index});
                index += uint32_t(s.entries.size());
            }
        }
        std::reverse(lines.begin(), lines.end());
        list(x, logAt, logEnd, lines.size(), true, o, [&](FosOut& l) { for (const auto& e : lines) l.ref(e[0]).u8(int(e[1])).u8(int(e[2])); });
        std::vector<std::pair<uint32_t, uint32_t>> goals;
        for (const auto& g : now_.w->objectivesShown())
            if (!was_.w->objectivesShown().count(g) && patch.knows(g.first)) goals.push_back({g.first, uint32_t(g.second)});
        std::reverse(goals.begin(), goals.end());
        list(x, logEnd, goalsEnd, goals.size(), true, o, [&](FosOut& l) { for (const auto& g : goals) l.ref(g.first).u32(g.second); });
    }

    // ---- misiones
    void quests() {
        const auto a = was_.w->quests().exportQuests();
        const auto &shownA = was_.w->objectivesShown(), &doneA = was_.w->objectivesDone(), &shownB = now_.w->objectivesShown(), &doneB = now_.w->objectivesDone();
        std::map<uint32_t, std::map<uint32_t, uint32_t>> goals;  // misión -> objetivo -> cómo está, los que han cambiado
        for (const auto* set : {&shownA, &doneA, &shownB, &doneB})
            for (const auto& g : *set) {
                const uint32_t before = (shownA.count(g) ? 1u : 0u) | (doneA.count(g) ? 2u : 0u), after = (shownB.count(g) ? 1u : 0u) | (doneB.count(g) ? 2u : 0u);
                if (before != after) goals[g.first][uint32_t(g.second)] = after;
            }
        const double days = now_.w->daysPassed();
        for (const auto& [id, q] : now_.w->quests().exportQuests()) {
            const auto known = now_.w->questDb().quests.find(id);
            if (known == now_.w->questDb().quests.end() || !patch.knows(id)) continue;
            const Quest& quest = known->second;
            const auto it = a.find(id);
            const PcQuest none = [&] { PcQuest n; n.running = (quest.flags & 1) != 0; return n; }();
            const PcQuest& was = it == a.end() ? none : it->second;
            const bool state = q.running != was.running || q.completed != was.completed;
            std::set<uint16_t> fresh;
            for (uint16_t s : q.done) if (!was.done.count(s) && s < 256) fresh.insert(s);
            bool values = false;
            for (const auto& [v, n] : q.vars) { const auto o = was.vars.find(v); values = values || (o == was.vars.end() ? 0.0 : o->second) != n; }
            const auto g = goals.find(id);
            if (!state && fresh.empty() && !values && g == goals.end()) continue;
            const FosForm* x = form(FosForm::kQust, id);
            FosQuest old;
            if (x && !readFosQuest(f_, *x, old)) { ++nUnread_; continue; }
            uint32_t flags = x ? x->flags : 0;
            FosOut o(patch);
            if (x) o.copy(*x, 0, old.flagsAt);
            if (state || g != goals.end() || !fresh.empty() || old.flags >= 0) {
                int v = old.flags >= 0 ? old.flags : (quest.flags & 0x0D);
                if (state) v = (v & ~0x43) | (q.running ? 1 : 0) | (q.completed ? 2 | (v & 0x40) : 0);
                if (!fresh.empty()) v |= 0x10;
                if (g != goals.end()) v |= 0x30;
                o.u8(v), flags |= bit(1);
            }
            if (x) o.copy(*x, old.flagsAt + (old.flags >= 0 ? 2 : 0), old.stagesAt);
            if (!fresh.empty()) stages(x, old, quest, q, fresh, days, o), flags |= bit(31);
            else if (x) o.copy(*x, old.stagesAt, old.varsAt);
            if (values) vars(x, old.hasVars ? &old.vars : nullptr, old.goalsAt, was.vars, q.vars, quest.script, o), flags |= bit(30);
            else if (x) o.copy(*x, old.varsAt, old.goalsAt);
            if (g != goals.end()) {
                std::vector<std::pair<uint32_t, uint32_t>> all = old.objectives;
                for (const auto& [index, s] : g->second) {
                    const auto at = std::find_if(all.begin(), all.end(), [&, i = index](const auto& e) { return e.first == i; });
                    if (at != all.end()) at->second = (at->second & ~3u) | s;
                    else all.push_back({index, s});
                }
                o.count(all.size());
                for (const auto& [index, s] : all) o.u32(index).u32(s);
                flags |= bit(29);
            } else if (x) {
                o.copy(*x, old.goalsAt, old.end);
            }
            if (x) o.copy(*x, old.end, x->size);
            put(x, id, FosForm::kQust, flags, std::move(o.bytes));
            ++nQuests_;
        }
    }
    void stages(const FosForm* x, const FosQuest& old, const Quest& quest, const PcQuest& q, const std::set<uint16_t>& fresh, double days, FosOut& o) {
        const uint16_t day = uint16_t(std::clamp(days, 0.0, 65000.0)), year = 2277;
        if (x && x->has(31)) {
            // La misma lista; en las etapas nuevas, hecha y con la fecha en su primera línea
            Bytes d(x->data + old.stagesAt, x->data + old.varsAt);
            FosReader r(f_, d.data(), d.size());
            Bytes out;
            const uint32_t n = r.count();
            out.insert(out.end(), d.begin(), d.begin() + long(r.at()));
            for (uint32_t k = n; k && r.ok(); --k) {
                const size_t from = r.at();
                const uint8_t stage = r.get<uint8_t>();
                r.get<uint8_t>();
                const bool now = fresh.count(stage) != 0;
                FosOut s(patch);
                s.copy(&d[from], &d[from] + 2).u8(now ? 1 : d[from + 2]);
                const size_t lines = r.at();
                uint32_t e = r.count();
                s.copy(&d[lines], &d[0] + r.at());
                for (bool first = true; e && r.ok(); --e, first = false) {
                    const size_t at = r.at();
                    r.get<uint8_t>();
                    const bool has = r.get<uint8_t>() != 0;
                    if (has) r.raw<uint16_t>(), r.get<uint16_t>();
                    if (now && first && !has) s.copy(&d[at], &d[at] + 2).u8(1).raw(day).put(year);
                    else s.copy(&d[at], &d[0] + r.at());
                }
                out.insert(out.end(), s.bytes.begin(), s.bytes.end());
            }
            o.copy(out.data(), out.data() + out.size());
            return;
        }
        size_t n = 0;
        for (const QuestStage& s : quest.stages) n += s.index < 256;
        o.count(n);
        int line = 0;
        for (const QuestStage& s : quest.stages) {
            if (s.index >= 256) { line += int(s.entries.size()); continue; }
            const bool done = q.done.count(s.index) != 0;
            o.u8(s.index).u8(done).count(s.entries.size());
            for (size_t i = 0; i < s.entries.size(); ++i, ++line) {
                o.u8(line).u8(done && i == 0);
                if (done && i == 0) o.raw(day).put(year);
            }
        }
    }

    // ---- referencias
    // Las que siguen a un padre de activación: en el PC lleva la marca cada una
    void children(std::set<uint32_t>& ids) {
        std::set<uint32_t> parents;
        for (uint32_t id : ids) {
            PcRef a, b;
            if (was_.w->exportRef(id, a) && now_.w->exportRef(id, b) && a.off != b.off) parents.insert(id);
        }
        if (parents.empty()) return;
        std::multimap<uint32_t, uint32_t> all;
        std::vector<SubRecord> subs;
        std::vector<uint8_t> scratch;
        for (const Record& r : esm_.records()) {
            if (r.type != fourcc("REFR") && r.type != fourcc("ACHR") && r.type != fourcc("ACRE")) continue;
            if (!esm_.subRecords(r, subs, scratch)) continue;
            for (const SubRecord& s : subs)
                if (s.type == fourcc("XESP") && s.size >= 4) { uint32_t p = 0; std::memcpy(&p, s.data, 4); all.emplace(p, r.formId); }
        }
        std::vector<uint32_t> todo(parents.begin(), parents.end());
        while (!todo.empty()) {
            const uint32_t p = todo.back();
            todo.pop_back();
            for (auto [i, end] = all.equal_range(p); i != end; ++i)
                if (ids.insert(i->second).second) todo.push_back(i->second);
        }
    }

    bool parts(const FosForm& x, uint32_t base, Parts& p) const {
        const FosRef r = readFosRef(f_, x, base);
        if (!r.at.whole) return false;
        const uint8_t* d = x.data;
        p.flags = x.flags;
        p.place.assign(d, d + r.at.process);
        p.process.assign(d + r.at.process, d + r.at.flags);
        p.marks = r.flags;
        p.scale.assign(d + r.at.scale, d + r.at.extras);
        for (size_t i = 0; i < r.extra.parts.size(); ++i)
            p.extras.push_back({r.extra.parts[i].first, {d + r.extra.parts[i].second, d + (i + 1 < r.extra.parts.size() ? r.extra.parts[i + 1].second : r.at.items)}});
        p.hasItems = x.has(5) || x.has(27);
        p.items.assign(d + r.at.items, d + r.at.tail);
        p.tail.assign(d + r.at.tail, d + x.size);
        if (r.lifeAt >= r.at.tail && r.lifeAt) p.lifeAt = r.lifeAt - r.at.tail, p.mateAt = r.mateAt - r.at.tail;
        return true;
    }
    // Un personaje del que esa partida no dice nada: como el más sencillo de los suyos, que no lleva nada de nadie
    const Parts* mold(bool creature) {
        int& state = moldState_[creature];
        if (!state) {
            state = -1;
            const FosForm* best = nullptr;
            for (const FosForm& x : f_.forms)
                if (x.type == (creature ? FosForm::kAcre : FosForm::kAchr) && x.flags == 1 && x.size > 200 && x.data[0] == 0xFF && (!best || x.size < best->size)) best = &x;
            if (Parts p; best && parts(*best, 0, p) && p.lifeAt) p.flags = 0, p.marks = 0, mold_[creature] = std::move(p), state = 1;
        }
        return state > 0 ? &mold_[creature] : nullptr;
    }
    Bytes join(const Parts& p, uint8_t type) {
        FosOut o(patch);
        auto all = [&](const Bytes& b) { o.copy(b.data(), b.data() + b.size()); };
        all(p.place), all(p.process);
        if (p.flags & bit(0)) o.u32(p.marks);
        all(p.scale);
        if (p.flags & (type == FosForm::kRefr ? kFosObjectExtras : kFosActorExtras)) {
            o.count(p.extras.size());
            for (const auto& [id, b] : p.extras) all(b);
        }
        all(p.items), all(p.tail);
        return std::move(o.bytes);
    }
    static Bytes* extra(Parts& p, uint8_t id) {
        for (auto& [i, b] : p.extras) if (i == id) return &b;
        return nullptr;
    }
    void setExtra(Parts& p, uint8_t id, Bytes b) {
        if (Bytes* old = extra(p, id)) *old = std::move(b);
        else p.extras.push_back({id, std::move(b)});
    }

    void refs() {
        std::set<uint32_t> ids;
        was_.w->exportRefs(ids), now_.w->exportRefs(ids);
        // Lo creado aquí, con un número libre allí: las variables pueden nombrarlo
        for (uint32_t id : ids) {
            PcRef b;
            if (id >> 24 != 0xFF || form(0, id) || !now_.w->exportRef(id, b) || !b.placed || b.off || !patch.knows(b.base)) continue;
            if (b.actor) { ++nActors_; continue; }
            if (!now_.cs.items().item(b.base) || b.base >> 24 == 0xFF) continue;
            created_[id] = patch.newId();
        }
        children(ids);
        for (uint32_t id : ids) {
            if (id >> 24 == 0xFF) { created(id); continue; }
            PcRef a, b;
            if (!patch.knows(id) || !was_.w->exportRef(id, a) || !now_.w->exportRef(id, b)) continue;
            change(id, a, b);
        }
    }

    void created(uint32_t id) {
        PcRef a, b;
        const FosForm* x = form(0, id);
        const bool was = x && was_.w->exportRef(id, a) && a.placed && !a.off, is = now_.w->exportRef(id, b) && b.placed && !b.off;
        if (x && was && !is) {  // ya no está
            Parts p;
            if (!parts(*x, a.base, p)) { ++nUnread_; return; }
            p.marks = (p.flags & bit(0) ? p.marks : 0x9u) | kDeleted, p.flags |= bit(0);
            patch.set(*x, p.flags, join(p, x->type)), ++nRefs_;
        } else if (x && was && is) {
            change(id, a, b);
        } else if (const auto it = created_.find(id); it != created_.end()) {
            FosOut o(patch);
            o.rawRef(b.world ? b.world : b.cell);
            for (float v : b.pos) o.raw(v);
            for (float v : b.rot) o.raw(v);
            o.raw(uint8_t(1)).ref(b.base);
            const ItemInfo* in = now_.cs.items().item(b.base);
            const bool worse = in && in->health > 0 && b.condition < 0.995f;
            o.count(size_t(b.count > 1) + size_t(worse));
            if (b.count > 1) o.u8(0x24).put(int16_t(std::min(b.count, 32767)));
            if (worse) o.u8(0x25).f(b.condition * float(in->health));
            patch.add(it->second, FosForm::kRefr, bit(1) | bit(10), std::move(o.bytes)), ++nDropped_;
        }
    }

    void change(uint32_t id, const PcRef& a, const PcRef& b) {
        const bool off = a.off != b.off, died = b.dead && !a.dead, mate = a.mate != b.mate && b.actor;
        const bool lock = !b.actor && (a.locked != b.locked), marker = b.marker != a.marker && b.marker >= 0;
        const float far = std::hypot(a.pos[0] - b.pos[0], a.pos[1] - b.pos[1], a.pos[2] - b.pos[2]);
        // Los personajes andan por su cuenta: solo cuenta dónde ha caído un muerto y dónde están los compañeros
        const bool moved = (a.cell != b.cell || far > 2) && (b.actor ? died || b.mate : a.cell != b.cell || far > 2) && b.cell && patch.knows(b.cell);
        const bool bag = b.hasItems && !sameItems(a.items, b.items) && (!b.actor || b.dead || b.mate || a.hasItems);
        bool values = false;
        for (const auto& [v, n] : b.vars) { const auto o = a.vars.find(v); values = values || (o == a.vars.end() ? 0.0 : o->second) != n; }
        if (!off && !died && !mate && !lock && !marker && !moved && !bag && !values) return;
        const FosForm* x = form(0, id);
        const Record* rec = esm_.byFormId(id);
        const uint8_t type = x ? x->type : !rec ? FosForm::kRefr : rec->type == fourcc("ACHR") ? FosForm::kAchr : rec->type == fourcc("ACRE") ? FosForm::kAcre : FosForm::kRefr;
        Parts p;
        if (x) {
            if (!parts(*x, b.base, p)) { ++nUnread_; return; }
        } else if (type != FosForm::kRefr) {
            const Parts* m = mold(type == FosForm::kAcre);
            if (!m) { ++nNoMold_; return; }
            p = *m;
        }
        if (off) {
            if (!(p.flags & bit(0))) p.marks = (rec ? rec->flags : 0) | 9;
            p.marks = (p.marks & ~(kDeleted | kDisabled)) | (!b.off ? 0 : b.deleted ? kDeleted : kDisabled);
            p.flags |= bit(0);
        }
        if (moved && !x_created(x)) {
            const uint32_t here = b.world ? b.world : b.cell, home = b.homeWorld ? b.homeWorld : b.homeCell;
            FosOut o(patch);
            o.rawRef(here);
            for (float v : b.pos) o.raw(v);
            for (float v : b.rot) o.raw(v);
            p.flags &= ~(bit(1) | bit(2) | bit(3));
            if (here == home) o.bar(), p.flags |= bit(1);
            else o.rawRef(home).raw(int16_t(std::floor(b.homePos[0] / 4096))).put(int16_t(std::floor(b.homePos[1] / 4096))), p.flags |= bit(3) | bit(1);
            p.place = std::move(o.bytes);
        }
        if (lock) {
            FosOut o(patch);
            o.u8(0x2A).u8(b.lockLevel).u8(b.locked ? 1 : 0).ref(b.lockKey).u32(0).u32(0);
            setExtra(p, 0x2A, std::move(o.bytes)), p.flags |= bit(12);
        }
        if (marker) {
            FosOut o(patch);
            o.u8(0x2C).u8(b.marker >= 2 ? 3 : b.marker);
            setExtra(p, 0x2C, std::move(o.bytes)), p.flags |= bit(31);
        }
        if (values) {
            // Las suyas de antes se leen del trozo que las lleva
            FosOut o(patch);
            FosForm part;
            FosVars old;
            const Bytes* had = extra(p, 0x0D);
            if (had) {
                part.data = had->data(), part.size = had->size();
                FosReader r(f_, part);
                r.get<uint8_t>(), r.ref(), readFosVars(r, f_.formVersion, old);
                if (!r.ok()) { ++nUnread_; return; }
                o.copy(part, 0, 6);
            } else {
                o.u8(0x0D).ref(b.script);
            }
            if (had || (b.script && patch.knows(b.script))) {
                vars(had ? &part : nullptr, had ? &old : nullptr, part.size, a.vars, b.vars, b.script, o);
                setExtra(p, 0x0D, std::move(o.bytes)), p.flags |= bit(31);
            }
        }
        if (bag) {
            FosOut o(patch);
            FosForm part;
            std::vector<FosItem> old;
            part.data = p.items.data(), part.size = p.items.size();
            if (p.hasItems) {
                FosReader r(f_, part);
                if (!readFosItems(r, f_.formVersion, old)) { ++nUnread_; return; }
            }
            // Si allí nadie había mirado dentro, se compara con lo que trae de serie
            PcItems serie;
            if (!a.hasItems) for (const auto& [f, n] : now_.cs.items().contents(b.base, 1, false)) serie[f] = {serie[f].first + n, 1.0f};
            if (items(&part, old, a.hasItems ? a.items : serie, b.items, o)) p.items = std::move(o.bytes), p.flags |= bit(5) | bit(27), ++nItems_;
            else if (!p.hasItems) { FosOut none(patch); none.count(0); p.items = std::move(none.bytes), p.flags |= bit(5) | bit(27); }
        }
        if (died || mate) {
            if (!p.lifeAt) { ++nUnread_; return; }
            if (mate) p.tail[p.mateAt] = b.mate ? 1 : 0;
            if (died) {
                if (p.flags & bit(10)) p.tail[p.lifeAt] = 2;
                else p.tail.insert(p.tail.begin() + long(p.lifeAt), {uint8_t(2), uint8_t('|')}), p.flags |= bit(10);
                ++nDead_;
            }
        }
        put(x, id, type, p.flags, join(p, type)), ++nRefs_;
    }
    static bool x_created(const FosForm* x) { return x && x->created(); }
};

}  // namespace

uint64_t pcHash(const std::vector<uint8_t>& fos) {
    SaveHash h;
    h.raw(const_cast<uint8_t*>(fos.data()), fos.size());
    return h.h;
}

uint64_t pcBaseOf(const std::vector<uint8_t>& save) {
    std::vector<SaveSection> secs;
    if (!unpackSave(save, secs)) return 0;
    uint64_t base = 0;
    for (const SaveSection& s : secs)
        if (s.tag == fourcc("PCFO")) {
            SaveReader r(s.data, s.size);
            io(r, base);
        }
    return base;
}

std::string pcBasePath(const std::string& saves, uint64_t hash) {
    char name[32];
    std::snprintf(name, sizeof name, "/pc/%016llx.fos", static_cast<unsigned long long>(hash));
    return saves + name;
}

namespace {
namespace fs = std::filesystem;
bool spill(const fs::path& to, const Bytes& b) {  // entero o nada
    std::error_code e;
    fs::create_directories(to.parent_path(), e);
    fs::path half = to;
    half += ".tmp";
    {
        std::ofstream f(half, std::ios::binary);
        f.write(reinterpret_cast<const char*>(b.data()), std::streamsize(b.size()));
        if (!f.flush()) return f.close(), fs::remove(half, e), false;
    }
    fs::rename(half, to, e);
    return !e;
}
}  // namespace

bool keepPcBase(const std::string& saves, const std::vector<uint8_t>& fos) {
    const fs::path to = fs::u8path(pcBasePath(saves, pcHash(fos)));
    std::error_code e;
    return (fs::exists(to, e) && fs::file_size(to, e) == fos.size()) || spill(to, fos);
}

void keepPcBaseOf(const std::string& saves, const std::vector<uint8_t>& save) {
    std::vector<SaveSection> secs;
    if (!unpackSave(save, secs)) return;
    for (const SaveSection& s : secs)
        if (s.tag == fourcc("FOS3")) keepPcBase(saves, {s.data, s.data + s.size});
}

PcExports exportPcSaves(const EsmFile& esm, const SaveStore& store) {
    PcExports out;
    const fs::path dir = fs::u8path(store.dir()), to = dir / "pc" / "salida";
    std::error_code e;
    std::set<std::string> mine;
    std::unique_ptr<QuestDb> db;
    for (const SaveStore::Entry& s : store.list()) {
        Bytes save, base;
        if (!store.read(s.name, save)) continue;
        keepPcBaseOf(store.dir(), save);
        const uint64_t from = pcBaseOf(save);
        if (!from) continue;
        const fs::path fos = to / fs::u8path(s.name + ".fos");
        const auto when = fs::last_write_time(dir / fs::u8path(s.name + ".f3q"), e);
        mine.insert(s.name + ".fos");
        if (fs::exists(fos, e) && fs::last_write_time(fos, e) == when) { ++out.done; continue; }
        {
            std::ifstream f(fs::u8path(pcBasePath(store.dir(), from)), std::ios::binary);
            base.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
        }
        if (base.empty() || pcHash(base) != from) { ++out.noBase, mine.erase(s.name + ".fos"), out.log += s.name + ": ya no está el .fos del que salió; "; continue; }
        if (!db) {
            db = std::make_unique<QuestDb>();
            std::string err;
            if (!db->load(esm, &err)) { ++out.failed, out.log += err; return out; }
        }
        const PcExport x = exportPcSave(esm, *db, base, save);
        out.log += s.name + ": " + (x.fos.empty() ? x.error : x.summary) + "; ";
        if (x.fos.empty() || !spill(fos, x.fos)) { ++out.failed, mine.erase(s.name + ".fos"); continue; }
        fs::last_write_time(fos, when, e);
        ++out.done;
    }
    std::vector<fs::path> old;
    for (fs::directory_iterator it(to, e), end; !e && it != end; it.increment(e))
        if (!mine.count(it->path().filename().u8string())) old.push_back(it->path());
    for (const fs::path& p : old) fs::remove(p, e);
    return out;
}

PcExport exportPcSave(const EsmFile& esm, const QuestDb& db, const std::vector<uint8_t>& base, const std::vector<uint8_t>& save) {
    PcExport out;
    // Cargar una partida cambia cosas de todos (caras, listas): aquí, solo para este hilo
    const auto faces = FaceState::apart(), edits = scriptEditsApart(), lists = leveledApart();
    const FosTypeOf type = [&esm](uint32_t id) { const Record* r = esm.byFormId(id); return r ? r->type : 0u; };
    FosFile f;
    if (!f.open(base, &out.error) || !f.read(esm, &out.error)) return out;
    const Bytes before = packPcSave(esm, base, &out.error);
    if (before.empty()) return out;
    Loaded now(esm, db), was(esm, db);
    if (!now.w->loadGame(save, &out.error) || !was.w->loadGame(before, &out.error)) return out;
    Exporter e(esm, f, was, now);
    if (!e.run(type, &out.error)) return out;
    Image pic;
    if (readSavePicture(save, pic)) e.patch.picture(pic.rgba.data(), pic.width, pic.height);
    out.fos = e.patch.build();
    if (out.fos.empty()) out.error = "la partida de PC no está colocada como se esperaba";
    out.summary = e.summary(), out.noMold = e.noMold();
    return out;
}

}  // namespace f3
