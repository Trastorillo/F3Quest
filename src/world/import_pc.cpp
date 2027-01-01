#include "world/import_pc.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>

#include "data/dds.h"
#include "data/fos.h"
#include "world/character.h"
#include "world/export_pc.h"
#include "world/facegen.h"
#include "world/game_world.h"
#include "world/leveled.h"
#include "world/savegame.h"
#include "world/script_edits.h"

namespace f3 {
namespace {

constexpr uint32_t kFos3 = fourcc("FOS3");
constexpr uint32_t kDeleted = 0x20, kDisabled = 0x800;
bool carried(uint32_t type) {  // lo que se coge
    for (uint32_t t : {fourcc("WEAP"), fourcc("ARMO"), fourcc("ALCH"), fourcc("AMMO"), fourcc("MISC"), fourcc("KEYM"), fourcc("BOOK"), fourcc("NOTE")})
        if (t == type) return true;
    return false;
}

FosTypeOf typesOf(const EsmFile& esm) {
    return [&esm](uint32_t id) { const Record* r = esm.byFormId(id); return r ? r->type : 0u; };
}

// La foto, al tamaño de las de aquí (en el PC es de la forma de su pantalla: se recorta lo que sobra)
Image pictureOf(const FosFile& f) {
    Image im;
    im.width = kSavePictureW, im.height = kSavePictureH;
    im.rgba.resize(size_t(im.width) * size_t(im.height) * 4);
    const float scale = std::min(float(f.shotW) / float(im.width), float(f.shotH) / float(im.height));
    const float left = (float(f.shotW) - scale * float(im.width)) / 2, top = (float(f.shotH) - scale * float(im.height)) / 2;
    for (int y = 0; y < im.height; ++y)
        for (int x = 0; x < im.width; ++x) {
            const int sx = std::clamp(int(left + (float(x) + 0.5f) * scale), 0, f.shotW - 1);
            const int sy = std::clamp(int(top + (float(y) + 0.5f) * scale), 0, f.shotH - 1);
            const uint8_t* s = f.shot + (size_t(sy) * size_t(f.shotW) + size_t(sx)) * 3;
            uint8_t* d = &im.rgba[(size_t(y) * size_t(im.width) + size_t(x)) * 4];
            d[0] = s[0], d[1] = s[1], d[2] = s[2], d[3] = 255;
        }
    return im;
}

}  // namespace

namespace {
namespace fs = std::filesystem;
std::vector<fs::path> waiting(const std::string& folder) {
    std::vector<fs::path> out;
    std::error_code e;
    for (fs::directory_iterator it(folder, e), end; !e && it != end; it.increment(e))
        if (it->path().extension() == ".fos") out.push_back(it->path());
    std::sort(out.begin(), out.end());
    return out;
}
uint64_t secondsNow() { return uint64_t(std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count()); }
}  // namespace

bool pcSavesWaiting(const std::string& folder) { return !waiting(folder).empty(); }

PcImport importPcSaves(const EsmFile& esm, const std::string& folder, const SaveStore& store) {
    PcImport out;
    const std::vector<fs::path> files = waiting(folder);
    const uint64_t now = secondsNow();
    for (size_t i = 0; i < files.size(); ++i) {
        std::vector<uint8_t> bytes;
        {
            std::ifstream f(files[i], std::ios::binary);
            bytes.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
        }
        std::string err;
        // Una partida de aquí, sacada con Export: vuelve tal cual, que lo dice su cabecera y no el nombre del fichero
        SaveHeader mine;
        const bool ours = readSaveHeader(bytes, mine);
        const std::vector<uint8_t> save = ours ? bytes : packPcSave(esm, bytes, &err, now - (files.size() - 1 - i));
        if (!ours && !save.empty()) keepPcBase(store.dir(), bytes);  // para poder devolverla (export_pc.h)
        if (!save.empty() && store.write(store.newName(), save, &err)) ++out.done;
        else ++out.failed, out.errors += files[i].filename().string() + ": " + err + "; ";
        std::error_code e;
        fs::remove(files[i], e);
    }
    return out;
}

std::vector<uint8_t> packPcSave(const EsmFile& esm, const std::vector<uint8_t>& fos, std::string* error, uint64_t when) {
    auto fail = [&](const char* e) {
        if (error) *error = e;
        return std::vector<uint8_t>();
    };
    FosFile f;
    FosPlayer me;
    if (!f.open(fos, error) || !f.read(esm, error)) return {};
    if (!readFosPlayer(f, typesOf(esm), me)) return fail("no se entiende el personaje de la partida");
    const Record* world = f.world ? esm.byFormId(f.world) : nullptr;
    const Record* cell = f.cell ? esm.byFormId(f.cell) : nullptr;
    if (!(world && world->type == fourcc("WRLD")) && !(cell && cell->type == fourcc("CELL"))) return fail("la partida está en un sitio que no está en esta copia del juego");
    SaveHeader h;
    h.esmRecords = uint32_t(esm.records().size());
    h.when = when ? when : secondsNow();
    h.played = f.played;
    h.place = f.place;
    h.level = f.level;
    h.world = world && world->type == fourcc("WRLD") ? f.world : 0;
    h.cell = cell ? f.cell : 0;
    if (cell) h.cellEdid = esm.editorId(*cell);
    std::copy(std::begin(f.pos), std::end(f.pos), h.pos);
    SaveWriter head, name;
    io(head, h);
    std::string who = !me.name.empty() ? me.name : f.player;
    io(name, who);
    return addSavePicture(packSave({{fourcc("HEAD"), std::move(head.out)}, {fourcc("NAME"), std::move(name.out)}, {kFos3, fos}}), pictureOf(f));
}

// ------------------------------------------------------------------ misiones

void QuestRuntime::importQuest(uint32_t id, const FosQuest& q) {
    if (!db_.quests.count(id)) return;
    QuestState& s = state(id);
    if (q.flags >= 0) s.running = (q.flags & 1) != 0, s.completed = (q.flags & 0x42) != 0;
    if (q.delay >= 0) s.delay = q.delay;
    if (q.hasStages) {
        s.done = std::set<uint16_t>(q.stages.begin(), q.stages.end());
        s.stage = s.done.empty() ? -1 : int(*s.done.rbegin());
    }
    for (const auto& [var, v] : q.vars.values) s.locals.v[var] = v;
}

void QuestRuntime::importVars(uint32_t ref, const FosVars& vars) {
    for (const auto& [var, v] : vars.values) refLocals_[ref].v[var] = v;
}

// ------------------------------------------------------------------ personajes

float CharacterSystem::pcCondition(uint32_t form, float health) {
    const ItemInfo* in = items_.item(form);
    if (health < 0 || !in || in->health <= 0) return 1;
    return std::clamp(health <= 1 ? health : health / float(in->health), 0.0f, 1.0f);
}

void CharacterSystem::importItems(uint32_t ref, uint32_t base, const std::vector<FosItem>& items) {
    Actor& a = actor(ref, base);
    a.inv.clear();
    // El .fos dice cuánto cambia lo que trae en los datos. Lo de las listas por nivel ya está repartido en lo que cambia
    std::map<uint32_t, std::pair<int, float>> have;
    for (const auto& [form, n] : items_.contents(a.base, 1, false)) have[form] = {have[form].first + n, 1.0f};
    std::vector<uint32_t> worn;
    for (const FosItem& it : items) {
        if (!items_.item(it.form)) continue;  // de un mod que no está, o creado en la partida
        auto& [n, condition] = have[it.form];
        n += it.delta;
        float best = -1, on = -1;
        for (const FosStack& s : it.stacks) {
            const float c = pcCondition(it.form, s.health);
            best = std::max(best, c);
            if (s.worn) on = c;
        }
        condition = on >= 0 ? on : best >= 0 ? best : 1;
        if (on >= 0) worn.push_back(it.form);
    }
    for (const auto& [form, x] : have) a.inv.add(form, x.first, x.second);
    for (uint32_t form : worn)
        if (a.inv.count(form)) a.inv.equip(items_, form);
    if (worn.empty() && ref != kPlayerRef) a.inv.autoEquip(items_);
    outfitChanged(ref);
}

void CharacterSystem::importPc(const FosPlayer& me, int level, const std::vector<uint32_t>& stats, const std::set<uint32_t>& read) {
    importItems(kPlayerRef, kPlayerBase, me.items);
    ActorStats& s = player();
    s.setLevel(level);
    // Cada valor es el de su base más lo que han cambiado los guiones y lo que le falta. Lo que sumaban la ropa, las drogas
    // y las ventajas no se copia: aquí lo vuelven a sumar ellas
    auto perm = [&](int a) { return double(me.perm[a]); };
    for (int i = 0; i < av::kSpecialCount; ++i) {
        const int a = av::kSpecialFirst + i;
        s.setBase(a, std::clamp((me.hasSpecial ? double(me.special[i]) : s.base(a)) + perm(a), 1.0, 10.0));
    }
    s.setTags(std::set<int>(me.tags.begin(), me.tags.end()));
    tagOrder_ = me.tags;
    // Las habilidades salen de la fórmula y las destacadas; lo demás son los puntos puestos al subir de nivel y los libros
    bool spent = false;
    for (int i = 0; i < av::kSkillCount; ++i) spent = spent || me.offsets[i] || perm(av::kSkillFirst + i) != 0;
    for (int i = 0; i < av::kSkillCount; ++i) {
        const int a = av::kSkillFirst + i;
        const double formula = s.base(a);
        double v = formula + me.offsets[i] + perm(a);
        if (!spent && me.hasSkills) v = std::max(formula, double(me.skills[i]));
        s.setBase(a, std::clamp(v, 0.0, 100.0));
    }
    for (int a = 0; a < av::Count; ++a) {
        if (av::isSpecial(a) || av::isSkill(a) || a == av::InventoryWeight) continue;
        const double lost = std::max(0.0, -double(me.damage[a]) - (a == av::Health ? double(me.healthDamage) : 0.0));
        if (a == av::Karma) s.setBase(a, (me.hasBase ? double(me.karma) : 0.0) + perm(a) + me.damage[a]);
        else if (a == av::XP) s.setBase(a, std::max(perm(a) + me.damage[a], s.xpForLevel(level)));
        else if (a == av::RadiationRads) s.setBase(a, std::clamp(perm(a) + me.damage[a], 0.0, 999.0));
        else {
            s.modify(a, perm(a));
            if (a == av::Health) s.damage(a, std::min(lost, std::max(0.0, s.permanent(a) - 1)));
            else if (a >= av::PerceptionCondition && a <= av::BrainCondition) s.damage(a, std::min(lost, 100.0));
        }
    }
    for (const auto& [perk, rank] : me.perks) perks_[perk] = rank;
    for (uint32_t n : me.notes)
        if (notes_.insert(n).second) noteList_.push_back(n);
    for (uint32_t n : noteList_)
        if (read.count(n)) readNotes_.insert(n);
    for (size_t i = 0; i < stats.size(); ++i)
        if (stats[i]) misc_[int(i)] = stats[i];
    if (!nextInstance_) nextInstance_ = 0xFE000001;
    dirtyMagic_.insert(kPlayerRef);
    bodyDirty_ = true;
    notices_.clear();
}

// ------------------------------------------------------------------ mundo

bool GameWorld::importPc(const std::vector<uint8_t>& bytes, std::string* error) {
    FosFile f;
    FosPlayer me;
    pcBase = pcHash(bytes);
    if (!f.open(bytes, error) || !f.read(esm_, error)) return false;
    if (!readFosPlayer(f, typesOf(esm_), me)) {
        if (error) *error = "no se entiende el personaje de la partida";
        return false;
    }
    // Como en una partida nueva: todo a cero, y las misiones que empiezan solas
    const std::vector<uint8_t> zero(4096);
    SaveReader none(zero.data(), zero.size()), quiet(zero.data(), zero.size());
    if (!hooks_.actors->load(none) || !hooks_.combat->load(quiet)) return false;
    talks_.clear(), said_.clear(), knownTopics_.clear(), objectivesShown_.clear(), objectivesDone_.clear();
    conversation_ = voiceRef_ = 0;
    button_ = -1;
    controls_ = pipBoyControls_ = fightControls_ = true;
    inCharGen_ = toddler_ = child_ = false;
    oldLocks_ = false;
    rt_.newGame();
    for (const auto& [id, v] : f.globals) rt_.setGlobal(id, v);
    setLeveledPlayerLevel(f.level);

    // Listas que han cambiado los guiones: antes de leer ninguna referencia
    ScriptEdits edits;
    std::set<uint32_t> read;
    for (const FosForm& x : f.forms) {
        FosReader r(f, x);
        if (x.type == FosForm::kFlst && x.has(31)) {
            if (x.has(0)) r.get<uint32_t>();
            for (uint32_t n = r.get<uint32_t>(); n && r.ok(); --n)
                if (const uint32_t id = r.ref(); id && r.ok()) edits.forms[x.id].push_back(id);
        } else if (x.type == FosForm::kLvli && x.has(31)) {
            if (x.has(0)) r.get<uint32_t>();
            for (uint32_t n = r.count(); n && r.ok(); --n) {
                AddedItem a;
                a.item = r.ref(), a.level = r.get<uint16_t>(), a.count = r.get<uint16_t>();
                r.get<float>();
                if (a.item && r.ok()) edits.items[x.id].push_back(a);
            }
        } else if (x.type == FosForm::kWatr && x.has(31)) {
            if (x.has(0)) r.get<uint32_t>();
            if (const uint32_t to = r.ref(); to && r.ok()) edits.water[x.id] = to;
        } else if (x.type == FosForm::kNote && x.has(31)) {
            read.insert(x.id);
        } else if (x.type == FosForm::kInfo && x.has(31)) {
            said_.insert(x.id);
        } else if (x.type == FosForm::kFact && x.has(2)) {
            if (x.has(0)) r.get<uint32_t>();
            if (x.has(1)) r.get<uint32_t>();
            for (uint32_t n = r.count(); n && r.ok(); --n) {
                const uint32_t other = r.ref();
                r.get<int32_t>();
                const uint32_t mood = r.get<uint32_t>();
                if (other && mood < 4 && r.ok()) x_.relations[x.id][other] = int(mood);
            }
        }
    }
    setScriptEdits(edits);

    int quests = 0, badQuests = 0;
    for (const FosForm& x : f.forms) {
        if (x.type != FosForm::kQust) continue;
        FosQuest q;
        readFosQuest(f, x, q) ? ++quests : ++badQuests;
        rt_.importQuest(x.id, q);
        for (const auto& [index, state] : q.objectives) {
            if (state & 1) objectivesShown_.insert({x.id, index});
            if (state & 2) objectivesDone_.insert({x.id, index});
        }
    }

    // El jugador. De los dos sitios de una referencia que ha cambiado de celda, el primero es donde está y el otro, su casa
    RefState& p = player();
    for (const FosForm& x : f.forms) {
        if (x.id != QuestRuntime::kPlayerRef) continue;
        const FosRef r = readFosRef(f, x, 0);
        if (r.moved) std::copy(std::begin(r.rot), std::end(r.rot), p.rot);
    }
    std::copy(std::begin(f.pos), std::end(f.pos), p.pos);
    const uint32_t here = f.world ? cellAt(f.world, f.pos[0], f.pos[1]) : f.cell;
    const Record* cell = esm_.byFormId(here);
    if (!cell || cell->type != fourcc("CELL")) {
        if (error) *error = "la partida está en un sitio que no está en esta copia del juego";
        return false;
    }
    setCell(p, here);
    playerName_ = !me.name.empty() ? me.name : f.player;
    time_ = float(f.played);
    scale_ = me.scale;
    FaceState& faces = FaceState::get();
    faces.reset();
    faces.ensurePlayer(esm_);
    ActorLook look;
    if (faces.playerLook(look)) {
        const auto is = [&](uint32_t id, uint32_t type) { const Record* r = id ? esm_.byFormId(id) : nullptr; return r && r->type == type; };
        if (me.female >= 0) look.female = me.female != 0;
        if (is(me.race, fourcc("RACE"))) look.race = me.race;
        if (me.hasFace) {
            if (is(me.hair, fourcc("HAIR"))) look.hair = me.hair;
            if (is(me.eyes, fourcc("EYES"))) look.eyes = me.eyes;
            look.headParts.clear();
            for (uint32_t h : me.headParts)
                if (is(h, fourcc("HDPT"))) look.headParts.push_back(h);
            look.hasHairColor = look.hasFace = true;
            for (int i = 0; i < 3; ++i) look.hairColor[i] = float(me.hairColor >> (8 * i) & 0xFF) / 255.0f;
            std::copy_n(me.face, kFaceGS, look.face.gs);
            std::copy_n(me.face + kFaceGS, kFaceGA, look.face.ga);
            std::copy_n(me.face + kFaceGS + kFaceGA, kFaceTS, look.face.ts);
            look.withRace = false;  // la partida de PC guarda el NPC_ del jugador: solo lo suyo, como el ESM
            addRaceTone(esm_, look);
        }
        faces.setPlayerLook(look);
        RaceInfo race;
        child_ = readRace(esm_, look.race, race) && race.child;
        faces.setPlayerYoung(child_);
    }
    female_ = look.female;
    if (const Quest *one = db_.questByEdid("CG01"), *two = db_.questByEdid("CG02"); one && two) toddler_ = rt_.running(one->formId) && !rt_.running(two->formId) && !rt_.completed(one->formId);
    if (me.extra.hasVars) rt_.importVars(QuestRuntime::kPlayerRef, me.extra.vars);

    // Las referencias
    int refs = 0, unread = 0, dead = 0, made = 0, lost = 0;
    nextPlaced_ = 0xFF000800;
    std::vector<uint32_t> gone;  // con padre de activación y quitadas
    for (const FosForm& x : f.forms) {
        if (x.type > FosForm::kAcre || x.id == QuestRuntime::kPlayerRef) continue;
        if (x.created()) nextPlaced_ = std::max(nextPlaced_, x.id + 1);
        const Record* rec = x.created() ? nullptr : esm_.byFormId(x.id);
        if (!x.created() && (!rec || !isPlacedType(rec->type))) {
            ++lost;
            continue;
        }
        RefState* s = x.created() ? nullptr : ref(x.id);
        const FosRef r = readFosRef(f, x, s ? s->base : 0);
        if (x.created()) {
            if (!r.moved || !r.base || (r.flags & (kDeleted | kDisabled)) || !esm_.byFormId(r.base)) continue;
            RefState n;
            n.ref = x.id, n.base = r.base, n.placed = true;
            fillBase(n);
            if (n.actor != (x.type != FosForm::kRefr)) continue;
            s = &refs_.insert_or_assign(x.id, std::move(n)).first->second;
            ++made;
        }
        if (!s) continue;
        ++refs;
        if (!r.extra.whole) ++unread;
        if (r.moved) {
            const uint32_t place = r.place[0];
            const Record* at = place ? esm_.byFormId(place) : nullptr;
            const uint32_t c = !at ? 0 : at->type == fourcc("WRLD") ? cellAt(place, r.pos[0], r.pos[1]) : at->type == fourcc("CELL") ? place : 0;
            if (c) {
                std::copy(std::begin(r.pos), std::end(r.pos), s->pos);
                std::copy(std::begin(r.rot), std::end(r.rot), s->rot);
                setCell(*s, c);
            } else if (x.created()) {
                refs_.erase(x.id);
                continue;
            }
        }
        // Las que tienen padre de activación van con él; en el PC, el padre les pone la marca a cada una
        if (r.hasFlags && (r.flags & kDeleted)) x_.deleted.insert(x.id), s->selfEnabled = false;
        else if (r.hasFlags && !s->enableParent) s->selfEnabled = !(r.flags & kDisabled);
        else if (r.hasFlags && (r.flags & kDisabled) && (s->baseType == fourcc("ACTI") || carried(s->baseType))) gone.push_back(x.id);
        if (s->baseType == fourcc("DOOR") && !s->teleport && x.type == FosForm::kRefr && (x.has(22) || x.has(23))) s->open = x.has(23);
        if (r.extra.hasLock) s->lockable = true, s->locked = (r.extra.lockFlags & 1) != 0, s->lockDiff = uint8_t(r.extra.lockLevel), s->lockKey = r.extra.lockKey;
        else if (x.type == FosForm::kRefr && x.has(12) && r.extra.whole) s->locked = false;
        if (r.extra.marker >= 0) x_.mapMarkers[x.id] = (r.extra.marker & 2) ? 2 : r.extra.marker & 1;
        if (r.extra.owner) x_.owner[x.id] = r.extra.owner;
        for (const auto& [faction, rank] : r.extra.factions) s->factions[faction] = rank;
        if (r.extra.hasVars) rt_.importVars(x.id, r.extra.vars);
        if (r.hasInventory && (s->actor || s->baseType == fourcc("CONT"))) hooks_.actors->importItems(x.id, s->base, r.items);
        if (x.created() && !s->actor && (r.extra.count > 1 || r.extra.health >= 0))
            x_.dropped[x.id] = {std::max(1, r.extra.count), hooks_.actors->pcCondition(s->base, r.extra.health)};
        if (!s->actor) continue;
        if (r.life == 1 || r.life == 2) hooks_.combat->markDead(x.id), ++dead;
        else if (r.life == 3) x_.unconscious.insert(x.id);
        else if (r.life == 5) hooks_.combat->setRestrained(x.id, true);
        if (r.teammate == 1 && r.life != 1 && r.life != 2) x_.teammates.insert(x.id);
    }
    // Lo recogido, y los disparadores ya gastados, no están aunque su padre diga que sí. El resto se deja al padre: el juego no
    // se lo pone a todas a la vez, y en una partida hay decorados a medias
    std::vector<uint32_t> ids;
    for (const auto& [id, s] : refs_) ids.push_back(id);
    bool again = true;
    for (int pass = 0; again && pass < 16; ++pass) {
        again = false;
        for (uint32_t id : ids) {
            RefState* s = ref(id);
            const bool was = s->enabled;
            if (computeEnabled(*s) != was) again = true;
        }
        if (again) continue;
        for (uint32_t id : gone)
            if (RefState* s = ref(id); s && s->enabled) s->selfEnabled = false, again = true;
        gone.clear();
    }
    hooks_.actors->importPc(me, f.level, f.stats, read);
    // El permiso para la servoarmadura va con su ventaja: al darla corre la etapa que lo concede
    if (const Record* training = esm_.byEditorId("PowerArmorTraining"))
        for (const auto& [perk, rank] : me.perks) x_.powerArmor |= perk == training->formId;
    hooks_.actors->playerBody(female_, toddler_, child_);
    log("partida de PC: nivel " + std::to_string(f.level) + ", " + std::to_string(f.forms.size()) + " cambios (" +
        std::to_string(f.missing) + " de plugins que no están); " + std::to_string(quests) + " misiones (" + std::to_string(badQuests) + " a medias), " +
        std::to_string(refs) + " referencias (" + std::to_string(unread) + " a medias, " + std::to_string(lost) + " sin sitio, " + std::to_string(made) + " de la partida), " +
        std::to_string(dead) + " muertos, " + std::to_string(me.items.size()) + " objetos, " + std::to_string(me.perks.size()) + " ventajas, " +
        std::to_string(me.notes.size()) + " notas");
    return true;
}

}  // namespace f3
