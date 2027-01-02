#include "world/leveled.h"
#include "world/script_edits.h"
#include "world/savegame.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#ifndef _WIN32
#include <unistd.h>
#endif

#include "data/dds.h"
#include "world/character.h"
#include "world/combat.h"
#include "world/facegen.h"
#include "world/game_world.h"

namespace f3 {
namespace {

constexpr uint32_t kMagic = fourcc("F3QS");
constexpr uint32_t kHead = fourcc("HEAD"), kSpwn = fourcc("SPWN"), kQust = fourcc("QUST"), kWrld = fourcc("WRLD"), kChar = fourcc("CHAR"),
                   kCmbt = fourcc("CMBT"), kFace = fourcc("FACE"), kBack = fourcc("BACK"), kName = fourcc("NAME"), kPict = fourcc("PICT"), kHero = fourcc("HERO"), kBody = fourcc("BODY");  // BACK: el personaje tras una visita (carryHome)

uint32_t crc32(const uint8_t* p, size_t n) {
    static const std::vector<uint32_t> table = [] {
        std::vector<uint32_t> t(256);
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) c = (c >> 1) ^ ((c & 1) ? 0xEDB88320u : 0);
            t[i] = c;
        }
        return t;
    }();
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; ++i) c = table[(c ^ p[i]) & 0xFF] ^ (c >> 8);
    return ~c;
}

// Escribe en un fichero aparte y le cambia el nombre al acabar: lo que hubiera en dst sigue entero hasta entonces
bool writeFile(const std::string& dst, const std::vector<uint8_t>& bytes) {
    std::error_code ec;
    const std::string tmp = dst + ".tmp";
    FILE* f = std::fopen(tmp.c_str(), "wb");
    if (!f) return false;
    bool ok = std::fwrite(bytes.data(), 1, bytes.size(), f) == bytes.size() && std::fflush(f) == 0;
#ifndef _WIN32
    ok = ok && fsync(fileno(f)) == 0;  // que esté en el disco antes de sustituir a la otra
#endif
    ok = std::fclose(f) == 0 && ok;
    if (ok) {
        std::filesystem::rename(tmp, dst, ec);
        ok = !ec;
    }
    if (!ok) std::filesystem::remove(tmp, ec);
    return ok;
}

bool readFile(const std::string& src, std::vector<uint8_t>& bytes) {
    bytes.clear();
    FILE* f = std::fopen(src.c_str(), "rb");
    if (!f) return false;
    uint8_t buf[65536];
    while (size_t n = std::fread(buf, 1, sizeof buf, f)) bytes.insert(bytes.end(), buf, buf + n);
    const bool ok = !std::ferror(f);
    std::fclose(f);
    return ok;
}

}  // namespace

// ------------------------------------------------------------------ fichero

std::vector<uint8_t> packSave(const std::vector<std::pair<uint32_t, std::vector<uint8_t>>>& sections) {
    SaveWriter body;
    for (const auto& [tag, data] : sections) {
        uint32_t t = tag, v = kSaveVersion, n = uint32_t(data.size());
        io(body, t, v, n);
        body.out.insert(body.out.end(), data.begin(), data.end());
    }
    SaveWriter w;
    uint32_t m = kMagic, v = kSaveVersion, crc = crc32(body.out.data(), body.out.size());
    io(w, m, v, crc);
    w.out.insert(w.out.end(), body.out.begin(), body.out.end());
    return std::move(w.out);
}

bool unpackSave(const std::vector<uint8_t>& bytes, std::vector<SaveSection>& out, std::string* error) {
    auto fail = [&](const char* e) {
        if (error) *error = e;
        return false;
    };
    out.clear();
    SaveReader r(bytes.data(), bytes.size());
    uint32_t m = 0, v = 0, crc = 0;
    io(r, m, v, crc);
    if (!r.ok() || m != kMagic) return fail("no es una partida de F3Quest");
    if (v > kSaveVersion) return fail("la partida es de una versión más nueva de F3Quest");
    if (crc32(bytes.data() + 12, bytes.size() - 12) != crc) return fail("la partida está dañada (CRC)");
    size_t at = 12;
    while (at + 12 <= bytes.size()) {
        SaveReader h(bytes.data() + at, 12);
        SaveSection s;
        uint32_t n = 0;
        io(h, s.tag, s.version, n);
        at += 12;
        if (n > bytes.size() - at) return fail("la partida está cortada");
        s.data = bytes.data() + at;
        s.size = n;
        out.push_back(s);
        at += n;
    }
    return true;
}

bool readSaveHeader(const std::vector<uint8_t>& bytes, SaveHeader& out, std::string* error) {
    std::vector<SaveSection> secs;
    if (!unpackSave(bytes, secs, error)) return false;
    for (const SaveSection& s : secs)
        if (s.tag == kHead) {
            SaveReader r(s.data, s.size);
            r.version = s.version;
            io(r, out);
            if (r.ok()) return true;
        }
    if (error) *error = "la partida no tiene cabecera";
    return false;
}

std::vector<uint8_t> addSavePicture(const std::vector<uint8_t>& save, const Image& picture) {
    std::vector<SaveSection> secs;
    const size_t n = size_t(std::max(0, picture.width)) * size_t(std::max(0, picture.height));
    if (!n || picture.rgba.size() != n * 4 || !unpackSave(save, secs)) return save;
    std::vector<std::pair<uint32_t, std::vector<uint8_t>>> out;
    for (const SaveSection& s : secs)
        if (s.tag != kPict) out.push_back({s.tag, {s.data, s.data + s.size}});
    std::vector<uint8_t> px(n * 2);  // 565: la mitad de sitio
    for (size_t i = 0; i < n; ++i) {
        const uint8_t* c = &picture.rgba[i * 4];
        const uint32_t v = uint32_t(c[0] >> 3) << 11 | uint32_t(c[1] >> 2) << 5 | uint32_t(c[2] >> 3);
        px[i * 2] = uint8_t(v), px[i * 2 + 1] = uint8_t(v >> 8);
    }
    SaveWriter w;
    uint32_t wide = uint32_t(picture.width), high = uint32_t(picture.height);
    io(w, wide, high, px);
    out.push_back({kPict, std::move(w.out)});
    return packSave(out);
}

bool readSavePicture(const std::vector<uint8_t>& save, Image& out) {
    std::vector<SaveSection> secs;
    if (!unpackSave(save, secs)) return false;
    for (const SaveSection& s : secs) {
        if (s.tag != kPict) continue;
        SaveReader r(s.data, s.size);
        r.version = s.version;
        uint32_t wide = 0, high = 0;
        std::vector<uint8_t> px;
        io(r, wide, high, px);
        if (!r.ok() || !wide || !high || wide > 1024 || high > 1024 || px.size() != size_t(wide) * high * 2) return false;
        out = {};
        out.width = int(wide), out.height = int(high);
        out.rgba.resize(size_t(wide) * high * 4);
        for (size_t i = 0; i < px.size() / 2; ++i) {
            const uint32_t v = uint32_t(px[i * 2]) | uint32_t(px[i * 2 + 1]) << 8, r5 = v >> 11, g6 = v >> 5 & 63, b5 = v & 31;
            out.rgba[i * 4] = uint8_t(r5 << 3 | r5 >> 2), out.rgba[i * 4 + 1] = uint8_t(g6 << 2 | g6 >> 4);
            out.rgba[i * 4 + 2] = uint8_t(b5 << 3 | b5 >> 2), out.rgba[i * 4 + 3] = 255;
        }
        return true;
    }
    return false;
}

std::shared_ptr<const Image> SaveStore::picture(const std::string& name) const {
    std::vector<uint8_t> bytes;
    auto im = std::make_shared<Image>();
    if (!read(name, bytes) || !readSavePicture(bytes, *im)) return nullptr;
    return im;
}

bool SaveStore::write(const std::string& name, const std::vector<uint8_t>& bytes, std::string* error) const {
    std::error_code ec;
    std::filesystem::create_directories(dir_, ec);
    if (!keepOld(name, error)) return false;
    if (writeFile(path(name), bytes)) return true;
    if (error) *error = "no se pudo escribir " + path(name);
    return false;
}

bool SaveStore::keepOld(const std::string& name, std::string* error) const {
    auto fail = [&](const std::string& e) {
        if (error) *error = "la partida " + name + " es de otro formato y " + e + ": no se toca";
        return false;
    };
    std::error_code ec;
    if (!std::filesystem::exists(path(name), ec)) return !ec || fail("no se puede mirar");
    std::vector<uint8_t> old, copy;
    if (!readFile(path(name), old)) return fail("no se puede leer");
    SaveReader r(old.data(), old.size());
    uint32_t magic = 0, version = 0;
    io(r, magic, version);
    if (!r.ok() || magic != kMagic || version == kSaveVersion) return true;  // de este formato, o no es una partida
    char tail[48];
    std::snprintf(tail, sizeof tail, ".v%u-%08x.copia", version, crc32(old.data(), old.size()));
    const std::string dst = dir_ + "/" + name + tail;
    if (readFile(dst, copy) && copy == old) return true;  // ya estaba
    if (!writeFile(dst, old)) return fail("no se pudo copiar a " + dst);
    if (!readFile(dst, copy) || copy != old) return fail("la copia no ha salido igual");
    return true;
}

std::vector<std::string> SaveStore::oldCopies() const {
    std::vector<std::string> out;
    std::error_code ec;
    for (std::filesystem::directory_iterator it(dir_, ec), end; !ec && it != end; it.increment(ec))
        if (it->path().extension() == ".copia") out.push_back(it->path().filename().string());
    std::sort(out.begin(), out.end());
    return out;
}

bool SaveStore::read(const std::string& name, std::vector<uint8_t>& bytes, std::string* error) const {
    if (readFile(path(name), bytes)) return true;
    if (error) *error = "no está la partida " + name;
    return false;
}

bool SaveStore::remove(const std::string& name) const {
    std::error_code ec;
    return std::filesystem::remove(path(name), ec);
}

bool SaveStore::writeAuto(const std::vector<uint8_t>& bytes, std::string* error) const {
    // Primero se escribe la nueva y luego se corren los nombres: si algo falla, no se pierde ninguna
    if (!write("autonueva", bytes, error)) return false;
    std::error_code ec;
    // auto3 es la que se pierde al correrlas
    bool ok = keepOld("auto3", error);
    for (const auto& [from, to] : {std::pair("auto2", "auto3"), {"auto1", "auto2"}, {"autonueva", "auto1"}}) {
        if (!ok) break;
        if (!std::filesystem::exists(path(from), ec) && !ec) continue;
        if (!ec) std::filesystem::rename(path(from), path(to), ec);
        if (ec) ok = false;  // sin seguir: la siguiente pisaría la que no se ha podido correr
        if (ec && error) *error = "no se pudo pasar " + std::string(from) + " a " + to + ": " + ec.message();
    }
    if (!ok) std::filesystem::remove(path("autonueva"), ec);
    return ok;
}

std::vector<SaveStore::Entry> SaveStore::list() const {
    std::vector<Entry> out;
    std::error_code ec;
    for (std::filesystem::directory_iterator it(dir_, ec), end; !ec && it != end; it.increment(ec)) {
        if (it->path().extension() != ".f3q") continue;
        Entry e;
        e.name = it->path().stem().string();
        std::vector<uint8_t> bytes;
        if (!read(e.name, bytes) || !readSaveHeader(bytes, e.header)) continue;
        std::vector<SaveSection> secs;
        unpackSave(bytes, secs);
        for (const SaveSection& s : secs)
            if (s.tag == kName) {
                SaveReader r(s.data, s.size);
                r.version = s.version;
                io(r, e.player);
                if (!r.ok()) e.player.clear();
            }
        out.push_back(std::move(e));
    }
    std::sort(out.begin(), out.end(), [](const Entry& a, const Entry& b) {
        return a.header.when != b.header.when ? a.header.when > b.header.when : a.name < b.name;
    });
    return out;
}

std::string SaveStore::newName() const {
    std::error_code ec;
    for (int i = 1;; ++i) {
        std::string n = "partida" + std::to_string(i);
        if (!std::filesystem::exists(path(n), ec)) return n;
    }
}

// ------------------------------------------------------------------ misiones y guiones

template <class A>
void QuestRuntime::QuestState::persist(A& a) {
    io(a, running, stage, done, locals.v, timer);
    if (a.version >= 2) io(a, completed, delay);
}

template <class A>
void QuestRuntime::persist(A& a) {
    io(a, quests_);
    uint32_t n = uint32_t(refLocals_.size());
    if constexpr (A::loading) {
        io(a, n);
        refLocals_.clear();
        for (uint32_t i = 0; i < n && a.ok(); ++i) {
            uint32_t id = 0;
            io(a, id);
            io(a, refLocals_[id].v);
        }
    } else {
        std::vector<uint32_t> ids;
        for (const auto& [id, l] : refLocals_)
            if (!l.v.empty()) ids.push_back(id);
        std::sort(ids.begin(), ids.end());
        n = uint32_t(ids.size());
        io(a, n);
        for (uint32_t id : ids) {
            io(a, id);
            io(a, refLocals_[id].v);
        }
    }
    io(a, refScript_);
    // Globales: solo las que no valen lo del ESM
    std::map<uint32_t, double> g;
    if constexpr (!A::loading)
        for (const auto& [id, v] : globals_) {
            auto it = db_.globals.find(id);
            if (it == db_.globals.end() || double(it->second.value) != v) g[id] = v;
        }
    io(a, g);
    if constexpr (A::loading) {
        globals_.clear();
        for (const auto& [id, x] : db_.globals) globals_[id] = x.value;
        for (const auto& [id, v] : g) globals_[id] = v;
        for (const auto& [id, v] : globals_) setListGlobal(id, v);
        secondsPassed_ = 0;
        actionRef_ = blockParam_ = 0;
        depth_ = 0;
    }
}

// ------------------------------------------------------------------ personaje

template <class A>
void ActorStats::persist(A& a) {
    io(a, level_, tags_);
    for (int i = 0; i < av::kSkillCount; ++i) io(a, skillExtra_[size_t(i)]);
    // Solo los valores tocados
    std::map<int, std::pair<double, std::pair<double, double>>> vals;  // código -> puesto, modificador, daño
    std::set<int> has;
    if constexpr (!A::loading)
        for (int i = 0; i < av::Count; ++i) {
            size_t k = size_t(i);
            if (hasSet_[k]) has.insert(i);
            if (hasSet_[k] || mod_[k] != 0 || damage_[k] != 0) vals[i] = {set_[k], {mod_[k], damage_[k]}};
        }
    io(a, vals, has);
    if constexpr (A::loading)
        for (const auto& [i, v] : vals) {
            if (!valid(i)) continue;
            size_t k = size_t(i);
            hasSet_[k] = has.count(i) != 0;
            set_[k] = v.first;
            mod_[k] = v.second.first;
            damage_[k] = v.second.second;
        }
}

template <class A>
void InvEntry::persist(A& a) {
    io(a, form, count, equipped, condition);
}

template <class A>
void CharacterSystem::TempEffect::persist(A& a) {
    io(a, ref, av, amount, left);
}

template <class A>
void CharacterSystem::ActiveEffect::persist(A& a) {
    io(a, ref, source, index, left, amount, instance);
}

void ActorHooks::save(SaveWriter& w) {
    io(w, base_, damage_, items_, equipped_, tags_, notes_, perks_, spells_, specialPoints_, tagCount_);
}
bool ActorHooks::load(SaveReader& r) {
    io(r, base_, damage_, items_, equipped_, tags_, notes_);
    if (r.version >= 2) io(r, perks_, spells_);
    io(r, specialPoints_, tagCount_);
    return r.ok();
}

void CharacterSystem::save(SaveWriter& w) {
    std::vector<uint32_t> ids;
    for (const auto& [id, a] : actors_) ids.push_back(id);
    std::sort(ids.begin(), ids.end());
    uint32_t n = uint32_t(ids.size());
    io(w, n);
    for (uint32_t id : ids) {
        Actor& a = actors_[id];
        bool st = a.stats.initialized();
        io(w, id, a.base, st);
        if (st) a.stats.persist(w);
        io(w, a.invInit, a.inv.items_, a.locked);
    }
    io(w, perks_, spells_, noteList_, temps_, misc_, tagOrder_, specialPoints_, tagCount_, female_, toddler_, young_);
    io(w, active_, addicted_, pendingLevels_, nextInstance_);
    crime_.persist(w);
    io(w, readNotes_);
}

bool CharacterSystem::load(SaveReader& r) {
    actors_.clear();
    undressed_.clear(), dropWorn(0);
    uint32_t n = 0;
    io(r, n);
    for (uint32_t i = 0; i < n && r.ok(); ++i) {
        uint32_t id = 0;
        bool st = false;
        Actor a;
        io(r, id, a.base, st);
        if (st) {
            ActorBase b;
            LeveledScope scope(id == kPlayerRef ? 0 : id);
            statsDb_.actorBase(a.base, b);
            if (!b.valid) b.health = 100;
            a.stats.init(b, statsDb_, id == kPlayerRef);
            a.stats.persist(r);
        }
        io(r, a.invInit, a.inv.items_, a.locked);
        actors_[id] = std::move(a);
    }
    if (r.version >= 2) io(r, perks_, spells_);
    io(r, noteList_, temps_, misc_, tagOrder_, specialPoints_, tagCount_, female_, toddler_, young_);
    active_.clear();
    addicted_.clear();
    pendingLevels_ = 0;
    if (r.version >= 4) io(r, active_, addicted_, pendingLevels_, nextInstance_);
    dirtyMagic_.clear();
    for (const auto& [id, a] : actors_) dirtyMagic_.insert(id);  // la magia no se guarda: se vuelve a calcular
    magicTimer_ = secondTimer_ = 0;
    radStage_ = 1 << 20;  // que no anuncie la que ya tenía
    notes_ = std::set<uint32_t>(noteList_.begin(), noteList_.end());
    notices_.clear();
    menus_.close();
    menuDone_ = nullptr;
    bodyDirty_ = true;
    crime_ = CrimeState{};
    if (r.version >= 7) crime_.persist(r);
    readNotes_.clear();
    if (r.version >= 10) io(r, readNotes_);
    pickpocketing_.clear();
    attackedMe_.clear();
    warning_ = seenSecs_ = 0;
    trespassing_ = false;
    lastCell_ = 0;
    dead_ = false;  // se ha cargado otra: ya no está muerto
    deathLeft_ = deathTime_ = 0;
    return r.ok();
}

void CharacterSystem::savePlayer(SaveWriter& w) {
    // Lo mismo que save(), con lo de los demás fuera mientras se escribe
    actor(kPlayerRef);
    std::map<uint32_t, Actor> others;
    for (auto it = actors_.begin(); it != actors_.end();)
        if (it->first == kPlayerRef) ++it;
        else others[it->first] = std::move(it->second), it = actors_.erase(it);
    const auto temps = temps_;
    const auto active = active_;
    const auto addicted = addicted_;
    const CrimeState crime = crime_;
    auto other = [](const auto& e) { return e.ref != kPlayerRef; };
    temps_.erase(std::remove_if(temps_.begin(), temps_.end(), other), temps_.end());
    active_.erase(std::remove_if(active_.begin(), active_.end(), other), active_.end());
    crime_ = CrimeState{};  // con quién se lleva mal es de cada partida
    save(w);
    temps_ = temps, active_ = active, addicted_ = addicted, crime_ = crime;
    for (auto& [id, a] : others) actors_[id] = std::move(a);
}

void CharacterSystem::saveNewcomer(SaveWriter& w) {
    SaveWriter now, blank;
    save(now);
    {
        uint32_t none = 0;
        decltype(perks_) perks;
        decltype(spells_) spells;
        decltype(noteList_) notes;
        decltype(temps_) temps;
        decltype(misc_) misc;
        decltype(tagOrder_) tags;
        decltype(active_) active;
        decltype(addicted_) addicted;
        decltype(readNotes_) read;
        int points = 0, count = 0, levels = 0;
        bool no = false;
        auto next = nextInstance_;
        io(blank, none);
        io(blank, perks, spells, notes, temps, misc, tags, points, count, no, no, no);
        io(blank, active, addicted, levels, next);
        CrimeState{}.persist(blank);
        io(blank, read);
    }
    SaveReader from(blank.out.data(), blank.out.size());
    load(from);
    actor(kPlayerRef);
    // Con lo que se sale del Refugio 101
    auto give = [&](const char* edid, int n, bool wear) {
        const Record* r = esm_.byEditorId(edid);
        if (!r) return;
        addItem(kPlayerRef, r->formId, n, true);
        if (wear) equipItem(kPlayerRef, r->formId, false, true);
    };
    give("PipBoy", 1, true), give("PipboyGlove", 1, true), give("VaultSuit101", 1, true);
    give("Weap10mmPistol", 1, true), give("Ammo10mm", 48, false), give("Stimpak", 5, false);
    savePlayer(w);
    SaveReader back(now.out.data(), now.out.size());
    load(back);
}

bool CharacterSystem::loadVisit(SaveReader& theirs, SaveReader& mine) {
    if (!load(theirs)) return false;
    std::map<uint32_t, Actor> all;
    for (auto& [id, a] : actors_) all[id] = std::move(a);
    if (!load(mine)) return false;
    Actor me = std::move(actors_[kPlayerRef]);
    actors_.clear();
    for (auto& [id, a] : all) actors_[id] = std::move(a);
    actors_[kPlayerRef] = std::move(me);
    // Lo que hacía efecto sobre los de la otra partida no es de estos
    auto other = [](const auto& e) { return e.ref != kPlayerRef; };
    temps_.erase(std::remove_if(temps_.begin(), temps_.end(), other), temps_.end());
    active_.erase(std::remove_if(active_.begin(), active_.end(), other), active_.end());
    dirtyMagic_.clear();
    for (const auto& [id, a] : actors_) dirtyMagic_.insert(id);
    return true;
}

bool CharacterSystem::loadBack(SaveReader& home, SaveReader& visit) {
    if (!load(home)) return false;
    // Lo que hacía efecto sobre los de su partida sigue; lo del jugador, como en la visita
    auto mine = [](const auto& e) { return e.ref == kPlayerRef; };
    auto others = [&](auto list) {
        list.erase(std::remove_if(list.begin(), list.end(), mine), list.end());
        return list;
    };
    const auto temps = others(temps_);
    const auto active = others(active_);
    const CrimeState crime = crime_;  // de visita no hay testigos: los delitos son los de casa
    std::map<uint32_t, Actor> all;
    for (auto& [id, a] : actors_)
        if (id != kPlayerRef) all[id] = std::move(a);
    if (!load(visit)) return false;
    auto notMine = [&](const auto& e) { return !mine(e); };
    temps_.erase(std::remove_if(temps_.begin(), temps_.end(), notMine), temps_.end());
    active_.erase(std::remove_if(active_.begin(), active_.end(), notMine), active_.end());
    Actor me = std::move(actors_[kPlayerRef]);
    actors_.clear();
    for (auto& [id, a] : all) actors_[id] = std::move(a);
    actors_[kPlayerRef] = std::move(me);
    temps_.insert(temps_.end(), temps.begin(), temps.end());
    active_.insert(active_.end(), active.begin(), active.end());
    crime_ = crime;
    dirtyMagic_.clear();
    for (const auto& [id, a] : actors_) dirtyMagic_.insert(id);
    return true;
}

// ------------------------------------------------------------------ combate

void CombatHooks::save(SaveWriter& w) { io(w, fighting_, fightTime_, dead_); }
bool CombatHooks::load(SaveReader& r) {
    io(r, fighting_, fightTime_, dead_);
    return r.ok();
}

void CombatWorld::save(SaveWriter& w) {
    CombatHooks::save(w);
    std::map<uint32_t, float> health = healthKeep_;
    for (const Combatant& c : actors_) health[c.ref] = c.health;
    io(w, health, relOverride_, extraFactions_, restrained_, ammo_, clip_, ownHealth_);
    // Cómo quedaron los muertos (versión 8)
    for (const Combatant& c : actors_) keepRagdoll(c);
    uint32_t n = uint32_t(fallen_.size());
    io(w, n);
    for (auto& [ref, f] : fallen_) {
        uint32_t id = ref;
        io(w, id, f.pos[0], f.pos[1], f.pos[2], f.yaw, f.bodies);
    }
}

bool CombatWorld::load(SaveReader& r) {
    bool ok = CombatHooks::load(r);
    // Los de ahora no cuentan. La vista suele recargar la celda, pero al continuar desde el título la que ya está
    // montada se queda si es la de la partida: sin volver a registrarlos, nadie movía las piernas ni recibía tiros
    actors_.clear();
    index_.clear();
    remount_ = true;
    projectiles_.clear();
    effects_.clear();
    clips_.clear();
    io(r, healthKeep_, relOverride_, extraFactions_, restrained_, ammo_, clip_, ownHealth_);
    fallen_.clear();
    grabbed_ = 0;
    if (r.version >= 8) {
        uint32_t n = 0;
        io(r, n);
        for (uint32_t i = 0; i < n && r.ok(); ++i) {
            uint32_t id = 0;
            Fallen f;
            io(r, id, f.pos[0], f.pos[1], f.pos[2], f.yaw, f.bodies);
            if (r.ok()) fallen_[id] = std::move(f);
        }
    }
    playerDead_ = false;
    flash_ = reloadLeft_ = shotCd_ = 0;
    return ok && r.ok();
}

// ------------------------------------------------------------------ mundo

// Lo que puede cambiar en una partida; lo demás se lee del ESM con el formID
template <class A>
void GameWorld::RefState::persist(A& a) {
    io(a, cell, pos, rot, selfEnabled, factions, talkingActor, sittingOn, furnitureGoal, talkedToPC, waitLeft,
       arrivedAt, packageTalked, talkPackage, donePackages, package, current, packageDone, evalTimer, open, locked,
       inside);
}

template <class A>
void GameWorld::Extras::persist(A& a) {
    io(a, unconscious, teammates, ghosts, deleted, questItems, destroyed, pickedLocks, alarmed, essential, mapMarkers,
       disposition, itemValue, owner, merchantBox, combatStyle, names, carried, relations, cellLeft, zoneRespawns, canTravel,
       powerArmor, forceSneak, sleepHours);
    if (a.version >= 3) io(a, objectHealth, inTrigger);
    if (a.version >= 4) io(a, jammed, hacked, failedSpeech, broadcast, dropped, station, outsideWorld, outsidePos);
    if (a.version >= 6) io(a, cellImageSpace, navOff, lodApocalypse);
    if (a.version >= 9) io(a, guestCell);
    if (a.version >= 10) io(a, seen, markerSpace, markerPos);
    if (a.version >= 11) io(a, saidToday);
}

// Quién está en qué sitio de su mueble y si se estaba sentando o levantando. En una partida sin esta sección, los
// sentados ocupan los sitios de su mueble por orden (loadGame).
template <class A>
void GameWorld::persistSeats(A& a) {
    uint32_t n = 0;
    std::vector<uint32_t> ids;
    if constexpr (!A::loading) {
        for (const auto& [id, s] : refs_)
            if (s.sittingOn || s.furnitureGoal) ids.push_back(id);
        std::sort(ids.begin(), ids.end());
        n = uint32_t(ids.size());
    }
    io(a, n);
    for (uint32_t i = 0; i < n; ++i) {
        uint32_t id = 0;
        int32_t place = 0, goal = 0;
        RefState none, *s = &none;
        if constexpr (!A::loading) {
            id = ids[i];
            s = &refs_.at(id);
            place = s->sitPlace, goal = s->goalPlace;
        }
        io(a, id);
        if constexpr (A::loading) {
            if (!a.ok()) return;
            if (RefState* r = ref(id)) s = r;
        }
        io(a, place, goal, s->sitStep, s->sitLeft, s->sitLeave);
        s->sitPlace = place, s->goalPlace = goal;
    }
}

template <class A>
void GameWorld::Talk::Line::persist(A& a) {
    io(a, speaker, target, topic, info);
}

template <class A>
void GameWorld::Talk::persist(A& a) {
    uint64_t resp = response;
    io(a, speaker, target, topic, info, resp, left);
    if constexpr (A::loading) response = size_t(resp);
    if (a.version >= 11) io(a, scene, rest);
}

template <class A>
void GameWorld::persistPaused(A& a) {
    uint32_t n = uint32_t(paused_.size());
    io(a, n);
    if constexpr (A::loading) paused_.clear();
    for (uint32_t i = 0; i < n; ++i) {
        Talk t;
        if constexpr (!A::loading) t = paused_[i];
        t.persist(a);
        if constexpr (A::loading) {
            if (!a.ok()) return;
            paused_.push_back(t);
        }
    }
}

uint64_t GameWorld::refHash(RefState& s) {
    SaveHash h;
    s.persist(h);
    return h.h;
}

template <class A>
void GameWorld::persist(A& a) {
    // Referencias puestas en la partida (PlaceAtMe), con su base
    std::map<uint32_t, uint32_t> placed;
    std::vector<uint32_t> changed;
    if constexpr (!A::loading) {
        for (auto& [id, s] : refs_) {
            // La voz de una holocinta que ya calló no vuelve (cargada sería una persona de verdad)
            if (s.placed && !s.actor && id != voiceRef_ &&
                (s.baseType == fourcc("NPC_") || s.baseType == fourcc("CREA"))) continue;
            if (s.placed) placed[id] = s.base;
            if (id == QuestRuntime::kPlayerRef || s.placed || refHash(s) != s.pristine) changed.push_back(id);
        }
        std::sort(changed.begin(), changed.end());
    }
    io(a, nextPlaced_, placed);
    uint32_t n = uint32_t(changed.size());
    io(a, n);
    for (uint32_t i = 0; i < n && a.ok(); ++i) {
        uint32_t id = A::loading ? 0 : changed[i];
        io(a, id);
        RefState* s = nullptr;
        if constexpr (A::loading) {
            auto p = placed.find(id);
            if (p != placed.end()) {
                RefState ps;
                ps.ref = id;
                ps.base = p->second;
                ps.placed = true;
                fillBase(ps);
                s = &refs_.insert_or_assign(id, std::move(ps)).first->second;
            } else {
                s = ref(id);
            }
        } else {
            s = &refs_.at(id);
        }
        RefState gone;  // ya no está en el ESM: se lee y se olvida
        (s ? s : &gone)->persist(a);
        if constexpr (A::loading)
            if (s) setCell(*s, s->cell);
    }
    io(a, talks_, said_, knownTopics_, objectivesShown_, objectivesDone_, conversation_, button_, controls_,
       pipBoyControls_, fightControls_, female_, scale_, toddler_, child_, inCharGen_, time_);
    if (a.version >= 2) io(a, x_);
    if (a.version >= 3) io(a, voiceRef_);
    if (a.version >= 5) io(a, playerName_);
    if constexpr (A::loading)
        if (auto v = refs_.find(voiceRef_); voiceRef_ && v != refs_.end()) v->second.actor = false;
}

bool GameWorld::canSave() const {
    return !visiting_ && !aboard && !skipping() && !menuOpen() && waitingLines_.empty() && heldMenus_.empty() && heldHooks_.empty() && !hookMenu_ && activating_.empty() && player().cell != 0;
}

SaveHeader GameWorld::saveHeader() const {
    SaveHeader h;
    h.esmRecords = uint32_t(esm_.records().size());
    h.when = uint64_t(std::chrono::duration_cast<std::chrono::seconds>(
                          std::chrono::system_clock::now().time_since_epoch()).count());
    h.played = time_;
    h.level = hooks_.actors->level(QuestRuntime::kPlayerRef);
    h.hour = float(hour());
    h.day = uint32_t(daysPassed());
    const RefState& p = player();
    h.cell = p.cell;
    h.cellEdid = cellName(p.cell);
    std::memcpy(h.pos, p.pos, sizeof(h.pos));
    h.yaw = p.rot[2];
    h.place = placeName(p.cell);
    if (const Record* c = esm_.byFormId(p.cell)) h.world = esm_.worldOf(*c);
    for (const auto& k : objectivesShown_)
        if (!objectivesDone_.count(k))
            if (auto q = db_.quests.find(k.first); q != db_.quests.end() && !q->second.name.empty())
                h.quest = textOf(q->second.name);
    return h;
}

std::vector<uint8_t> GameWorld::saveGame() {
    std::vector<std::pair<uint32_t, std::vector<uint8_t>>> secs;
    auto add = [&](uint32_t tag, auto fn) {
        SaveWriter w;
        fn(w);
        secs.push_back({tag, std::move(w.out)});
    };
    add(kHead, [&](SaveWriter& w) {
        SaveHeader h = saveHeader();
        io(w, h);
    });
    add(kName, [&](SaveWriter& w) { io(w, playerName_); });  // para la lista de partidas
    add(kSpwn, [&](SaveWriter& w) {
        auto m = dumpSpawns();
        io(w, m);
    });
    add(kQust, [&](SaveWriter& w) { rt_.persist(w); });
    add(kWrld, [&](SaveWriter& w) { persist(w); });
    add(kChar, [&](SaveWriter& w) { hooks_.actors->save(w); });
    add(kCmbt, [&](SaveWriter& w) { hooks_.combat->save(w); });
    add(fourcc("CMPN"), [&](SaveWriter& w) { persistCompanions(w); });  // companions.cpp
    add(fourcc("SPOT"), [&](SaveWriter& w) {
        for (auto* m : {&ownSpot_, &startSpot_}) {
            uint32_t n = uint32_t(m->size());
            io(w, n);
            for (auto& [id, s] : *m) {
                uint32_t ref = id;
                io(w, ref, s.cell, s.pos, s.yaw);
            }
        }
    });
    add(fourcc("LOOK"), [&](SaveWriter& w) { io(w, looking_); });  // una app anterior se salta la sección
    add(fourcc("PATR"), [&](SaveWriter& w) {  // por qué marcador va cada patrulla
        std::map<uint32_t, uint32_t> at;
        for (const auto& [id, r] : roam_)
            if (const RefState* a = ref(id); a && r.at)
                if (const Package* p = package(a->current); p && p->type == 13) at[id] = r.at;
        io(w, at);
    });
    add(fourcc("THRU"), [&](SaveWriter& w) { io(w, through_); });  // quién habla por un interfono
    add(fourcc("NOAI"), [&](SaveWriter& w) { io(w, x_.noAi); });
    add(fourcc("ANIM"), [&](SaveWriter& w) { io(w, animGroups_); });  // cómo han dejado los guiones cada objeto
    add(fourcc("EDIT"), [&](SaveWriter& w) {  // listas y aguas que han cambiado los guiones
        ScriptEdits e = scriptEdits();
        io(w, e.forms, e.items, e.water);
    });
    add(fourcc("LSCR"), [&](SaveWriter& w) { io(w, placeScreensOnly_); });  // igual
    add(fourcc("SEAT"), [&](SaveWriter& w) { persistSeats(w); });
    if (!playerAnim_.idle.empty()) add(fourcc("PCAM"), [&](SaveWriter& w) {
        io(w, playerAnim_.idle, playerAnim_.at, playerAnim_.length, playerAnim_.based, playerAnim_.base, playerAnim_.yaw);
    });
    add(fourcc("RADI"), [&](SaveWriter& w) { io(w, x_.onAir); });
    add(fourcc("PAUS"), [&](SaveWriter& w) { persistPaused(w); });
    if (!hooks_.combat->risen.empty()) add(fourcc("RISN"), [&](SaveWriter& w) { io(w, hooks_.combat->risen); });  // cadáveres que un guion ha resucitado
    if (pcBase) add(fourcc("PCFO"), [&](SaveWriter& w) { io(w, pcBase); });  // el .fos del que salió (export_pc.h)
    add(fourcc("ORIG"), [&](SaveWriter& w) { io(w, origamiFound_); });
    add(fourcc("KITS"), [&](SaveWriter& w) { io(w, kitsGiven_); });
    add(fourcc("ACTQ"), [&](SaveWriter& w) {  // la misión que sigue la brújula
        std::vector<uint32_t> all = hooks_.actors->questsFollowed();
        io(w, all);
    });
    if (ParkedVertibird& v = vertibirds.moved[0]; v.world) add(fourcc("VBRD"), [&](SaveWriter& w) { io(w, v.world, v.pos[0], v.pos[1], v.pos[2], v.yaw); });
    for (int32_t i = 1; i < VertibirdFleet::kCount; ++i)  // los del mapa que ya no están en su sitio, uno por sección
        if (ParkedVertibird& v = vertibirds.moved[i]; v.world) add(fourcc("VBRM"), [&](SaveWriter& w) { io(w, i, v.world, v.pos[0], v.pos[1], v.pos[2], v.yaw); });
    if (whaleSecret_.stage) add(fourcc("WHAL"), [&](SaveWriter& w) { io(w, whaleSecret_.stage, whaleSecret_.mine, whaleSecret_.theirs); });
    if (campaign.id) secs.push_back({fourcc("CAMP"), campaignBytes()});
    add(kBody, [&](SaveWriter& w) { for (uint32_t& s : bodySlots) io(w, s); });  // las armas de la cadera y la espalda
    add(kFace, [&](SaveWriter& w) {
        std::string s = FaceState::get().save();
        io(w, s);
    });
    return packSave(secs);
}

// Partidas anteriores a la distinción entre SayTo y GREETING y al soporte de PLDT 6.
void GameWorld::rescueZeta() {
    const Quest* q = db_.questByEdid("DLC05MZ1");
    if (!q || !rt_.running(q->formId) || rt_.getStage(q->formId) >= 30) return;
    const uint32_t zeta = q->formId & 0xFF000000u;
    constexpr uint16_t kAbducted = 5, kFight = 10;  // DLC05MZ1QuestScript
    if (player().cell != (zeta | 0x96F) || rt_.getRemoteVar(q->formId, kAbducted) != -1) return;
    if (!controls_ && !said_.count(zeta | 0x33B2)) {
        const auto wrong = [zeta](const Talk& t) { return t.info == (zeta | 0x1606); };
        if (said_.count(zeta | 0x1606) || std::any_of(talks_.begin(), talks_.end(), wrong)) {
            // El saludo repetido omitió EnablePlayerControls. Conservar elecciones y combate.
            controls_ = activateControls_ = pipBoyControls_ = fightControls_ = true;
            log("  Zeta: controles recuperados tras el saludo de Somah");
        } else if (said_.count(zeta | 0x9947)) {
            // Guardado entre la llamada de Somah y el primer saludo.
            if (RefState* somah = ref(zeta | 0x988)) somah->talkedToPC = false;
        }
    }
    if (rt_.getRemoteVar(q->formId, kFight) != 1) return;
    for (uint32_t local : {0x40A3u, 0x40A4u}) {
        RefState* guard = ref(zeta | local);
        if (!guard || guard->current != (zeta | 0x40A9) || !guard->packageDone) continue;
        const RefState* goal = ref(guard->linkedRef);
        if (goal && std::hypot(guard->pos[0] - goal->pos[0], guard->pos[1] - goal->pos[1]) >= 50)
            guard->packageDone = false;
    }
}

bool savedPlaceScreensOnly(const std::vector<uint8_t>& bytes) {
    std::vector<SaveSection> secs;
    bool on = false;
    if (unpackSave(bytes, secs))
        for (const SaveSection& s : secs)
            if (s.tag == fourcc("LSCR")) {
                SaveReader r(s.data, s.size);
                io(r, on);
            }
    return on;
}

bool GameWorld::loadGame(const std::vector<uint8_t>& bytes, std::string* error) {
    std::vector<SaveSection> secs;
    SaveHeader head;
    if (!readSaveHeader(bytes, head, error) || !unpackSave(bytes, secs, error)) return false;
    if (head.esmRecords != uint32_t(esm_.records().size()))
        log("cargar: la partida se guardó con otro Fallout3.esm; lo que falte se ignora");
    // Como recién creado
    ++loads_;
    skip_ = kSkipNo, making_ = -1;
    friendSilence();
    // Jugando la campaña, quien haya entrado después de guardarse esta partida no pierde su personaje
    const Campaign before = together && !visiting_ ? campaign : Campaign{};
    campaign = readCampaign(bytes);
    if (before.id && !campaign.id) campaign.id = before.id;
    if (before.id == campaign.id)
        for (const Campaign::Member& m : before.all)
            if (!campaign.find(m.id)) campaign.all.push_back(m);
    if (visiting_) together = false;
    sharedId_ = sharedSeen_ = menuTold_ = 0, sharedOn_ = false, talkSeat_ = -1, doorAsked_ = -100;
    questTold_.clear();
    visiting_ = false;
    making_ = -1;
    rt_.setFrozen(false);
    hooks_.combat->setFrozen(false);
    menu_ = MessageBox{}, answer_ = nullptr;
    menu_.kind = MessageBox::kNotification;
    hookMenu_ = pipBoyOpen_ = false;
    noteNow_ = 0;
    menuTopics_.clear();
    termItems_.clear();
    termPath_.clear();
    termBack_ = termPage_ = termDeeper_ = false;
    waits_ = {}, std::fill(std::begin(guestTerms_), std::end(guestTerms_), GuestTerm{});
    activating_.clear();
    waitingLines_.clear();
    activateControls_ = true;
    random_.clear();
    scripted_.clear();
    actors_.clear();
    hereRefs_.clear();
    areaWorld_ = 0;
    RefState me = player();
    refs_.clear();
    x_ = Extras{};
    for (uint32_t& s : bodySlots) s = 0;
    friendTuned_ = 0;
    roam_.clear();
    through_.clear();
    walkers_.clear();
    away_.clear();
    awayFor_.clear();
    animUntil_.clear();
    animPlays_.clear();
    animGroups_.clear();
    enterUntil_.clear();
    enableChildren_.clear();
    activateChildren_.clear();
    pendingActivations_.clear();
    waiting_.clear();
    fetching_.clear();
    looking_.clear();
    ownSpot_.clear(), startSpot_.clear(), goBack_.clear();
    barTalk_ = askedBar_ = 0;
    manners_.clear(), mannerNow_.clear(), grabUntil_.clear(), fightNext_.clear(), gestureUntil_.clear(), idleRest_.clear();
    bool spots = false;
    origamiFound_.clear();
    kitsGiven_ = -1;
    vertibirds = {};
    pcBase = 0;
    whale_ = {}, whaleSecret_ = {}, whaleTaken_ = {}, whaleNumbers_ = {};
    whaleGuess_ = -1, whaleWait_ = 0, toast_ = false, std::fill(std::begin(friendDrunk_), std::end(friendDrunk_), false), saidDrunk_ = 0;
    wandererWait_ = 0, clueAt_ = 0;
    paused_.clear();
    lateIdle_.clear();
    playerAnim_ = {};
    view_.playAnim(QuestRuntime::kPlayerRef, "");  // la de la partida de antes
    settled_.clear();
    noWay_.clear();
    seatPlayer_ = false;
    chatRest_.clear();
    loggedTalk_ = 0;
    placeScreensOnly_ = false;
    heldMenus_.clear(), heldHooks_.clear();
    refs_[QuestRuntime::kPlayerRef] = me;
    // Las listas por nivel se reparten como en la partida guardada: antes de leer ninguna referencia
    {
        std::map<uint32_t, std::pair<int, uint32_t>> m;
        for (const SaveSection& s : secs)
            if (s.tag == kSpwn) {
                SaveReader r(s.data, s.size);
                r.version = s.version;
                io(r, m);
            }
        restoreSpawns(m);
        ScriptEdits e;
        for (const SaveSection& s : secs)
            if (s.tag == fourcc("EDIT")) {
                SaveReader r(s.data, s.size);
                r.version = s.version;
                io(r, e.forms, e.items, e.water);
                if (!r.ok()) e = {};
            }
        setScriptEdits(e);
    }
    bool ok = true;
    hooks_.combat->risen.clear();
    std::vector<uint32_t> followed;
    for (const SaveSection& s : secs) {
        SaveReader r(s.data, s.size);
        r.version = s.version;
        if (s.tag == fourcc("FOS3")) {  // una partida de PC recién traída
            if (!importPc({s.data, s.data + s.size}, error)) return false;
        } else if (s.tag == kQust) rt_.persist(r);
        else if (s.tag == kWrld) persist(r), oldLocks_ = r.version < 9;
        else if (s.tag == fourcc("CMPN")) persistCompanions(r);
        else if (s.tag == fourcc("LOOK")) io(r, looking_);
        else if (s.tag == fourcc("SPOT")) {
            spots = true;
            for (auto* m : {&ownSpot_, &startSpot_}) {
                uint32_t n = 0;
                io(r, n);
                for (uint32_t i = 0; i < n && r.ok(); ++i) {
                    uint32_t ref = 0;
                    OwnSpot at;
                    io(r, ref, at.cell, at.pos, at.yaw);
                    (*m)[ref] = at;
                }
            }
        }
        else if (s.tag == fourcc("PATR")) {
            std::map<uint32_t, uint32_t> at;
            io(r, at);
            for (const auto& [id, marker] : at) roam_[id].at = marker;
        }
        else if (s.tag == fourcc("THRU")) io(r, through_);
        else if (s.tag == fourcc("NOAI")) io(r, x_.noAi);
        else if (s.tag == fourcc("ANIM")) io(r, animGroups_);
        else if (s.tag == fourcc("LSCR")) io(r, placeScreensOnly_);
        else if (s.tag == fourcc("SEAT")) persistSeats(r);
        else if (s.tag == fourcc("PCAM")) {
            io(r, playerAnim_.idle, playerAnim_.at, playerAnim_.length, playerAnim_.based, playerAnim_.base, playerAnim_.yaw);
            if (!r.ok()) playerAnim_ = {};
        }
        else if (s.tag == fourcc("PAUS")) persistPaused(r);
        else if (s.tag == fourcc("RISN")) io(r, hooks_.combat->risen);
        else if (s.tag == fourcc("PCFO")) io(r, pcBase);
        else if (s.tag == fourcc("ORIG")) io(r, origamiFound_);
        else if (s.tag == fourcc("KITS")) io(r, kitsGiven_);
        else if (s.tag == fourcc("ACTQ")) io(r, followed);
        else if (s.tag == fourcc("WHAL")) {
            io(r, whaleSecret_.stage, whaleSecret_.mine, whaleSecret_.theirs);
            if (whaleSecret_.stage < 0 || whaleSecret_.stage > WhaleSecret::kFound || whaleSecret_.mine < 0 || whaleSecret_.mine > 9 || whaleSecret_.theirs < 0 || whaleSecret_.theirs > 9) whaleSecret_ = {};
        }
        else if (s.tag == fourcc("RADI")) io(r, x_.onAir);
        else if (s.tag == fourcc("VBRD")) {
            ParkedVertibird& v = vertibirds.moved[0];
            io(r, v.world, v.pos[0], v.pos[1], v.pos[2], v.yaw);
            if (!r.ok() || !v.sane()) v = {};
        }
        else if (s.tag == fourcc("VBRM")) {
            int32_t i = 0;
            ParkedVertibird v;
            io(r, i, v.world, v.pos[0], v.pos[1], v.pos[2], v.yaw);
            if (r.ok() && v.sane() && i > 0 && i < VertibirdFleet::kCount) vertibirds.moved[i] = v;
        }
        else if (s.tag == kBody) for (uint32_t& slot : bodySlots) io(r, slot);
        else if (s.tag == kChar) {
            const auto back = std::find_if(secs.begin(), secs.end(), [](const SaveSection& x) { return x.tag == kBack; });
            if (back == secs.end()) hooks_.actors->load(r);
            else {
                SaveReader mine(back->data, back->size);
                mine.version = back->version;
                if (!hooks_.actors->loadBack(r, mine)) r.fail();
            }
        }
        else if (s.tag == kCmbt) hooks_.combat->load(r);
        else if (s.tag == kFace) {
            std::string t;
            io(r, t);
            if (r.ok() && !FaceState::get().load(t)) r.fail();
        }
        if (!r.ok()) {
            ok = false;
            if (error) *error = "sección " + fourccStr(s.tag) + " ilegible";
        }
    }
    // Una partida de antes no dice a quién ha movido un guion: quien está en otro sitio que el del ESM se queda donde está,
    // que los encuentros del yermo, si no, se volverían al mundo del que se los trajo
    if (!spots)
        for (auto& [id, s] : refs_)
            if (const Package* p = s.actor && !s.placed ? package(s.current) : nullptr; p && p->locType == 3) {
                const uint32_t world = worldOfCell(s.homeCell);
                if (world ? world != s.world : s.homeCell != s.cell) ownSpot_[id] = spotNow(s);
            }
    if (!ok) return false;
    for (const auto& [id, s] : refs_)  // leídas antes que la lista de muertos de la partida
        if (s.bornDead) hooks_.combat->markBornDead(id);
    hooks_.actors->dressDead();
    hooks_.actors->followQuests(followed);
    hooks_.actors->setOrigamiFound(int(origamiFound_.size()));
    if (kitsGiven_ < 0) kitsGiven_ = int(origamiFound_.size()) / 3;  // antes de Trastorillo los daba la propia figura
    // Un DLC que no estaba cuando se guardó: sus misiones de inicio empiezan ahora
    if (int n = rt_.startMissingQuests()) log("cargar: " + std::to_string(n) + " misiones nuevas al empezar (DLC)");
    // Las puertas de adorno se podían abrir en versiones anteriores: en una partida de entonces, otra vez cerradas
    for (auto& [id, s] : refs_)
        if (s.inaccessible) s.open = false;
    // Activadas según sus padres (que también han podido cambiar). De padres a hijas: hasta que nada cambie.
    std::vector<uint32_t> ids;
    for (const auto& [id, s] : refs_) ids.push_back(id);
    for (int pass = 0; pass < 8; ++pass) {
        bool moved = false;
        for (uint32_t id : ids) {
            RefState* s = ref(id);
            bool was = s->enabled;
            if (computeEnabled(*s) != was) moved = true;
        }
        if (!moved) break;
    }
    for (const auto& [id, s] : refs_)
        if (s.actor && s.current && id != QuestRuntime::kPlayerRef) away_.insert(id);
    // Partidas anteriores a la sección SEAT
    for (uint32_t id : ids) {
        RefState* s = ref(id);
        if (!s->sittingOn || s->sitStep) continue;
        s->sitStep = kSeated;
        s->sitPlace = -1;
        int place = 0;
        for (uint32_t o : ids)
            if (const RefState* b = ref(o); o != id && b->sittingOn == s->sittingOn && b->sitStep && b->sitPlace == place) ++place;
        const RefState* f = ref(s->sittingOn);
        s->sitPlace = f && size_t(place) < spotsOf(f->base).size() ? place : 0;
    }
    if (playerAnim_.based) std::memcpy(player().pos, playerAnim_.base, sizeof(playerAnim_.base)), player().rot[2] = playerAnim_.yaw;
    seatPlayer_ = player().sittingOn != 0;
    if (seatPlayer_) showSeated(player());
    else view_.sit(QuestRuntime::kPlayerRef, SitPhase::kNone, {});  // que no siga sentado de la partida de antes
    restoring_ = true;
    replayTalks_ = !talks_.empty();
    if (const RefState* s = ref(conversation_); s && !here(*s) && speaksThrough(conversation_)) through_.insert(conversation_);
    enteredCell_ = 0;
    // Frases a medias de un DLC que ya no está en la carpeta
    talks_.erase(std::remove_if(talks_.begin(), talks_.end(), [&](const Talk& t) { return !db_.infos.count(t.info); }), talks_.end());
    if (std::none_of(talks_.begin(), talks_.end(), [&](const Talk& t) { return t.speaker == voiceRef_; })) voiceRef_ = 0;
    rescueZeta();
    const RefState& p = player();
    log("partida cargada: " + head.place + ", nivel " + std::to_string(head.level) + ", " +
        std::to_string(int(time_ / 60)) + " min");
    view_.playerScale(scale_, toddler_);
    view_.playerSex(female_);
    view_.playerAge(child_);
    view_.playerYoung(FaceState::get().playerYoung());
    view_.playerControls(controls_);
    view_.facesChanged();
    for (const auto& [cell, imgs] : x_.cellImageSpace) view_.cellImageSpace(cell, imgs);
    if (x_.lodApocalypse) view_.lodApocalypse();
    nav().disabled = x_.navOff;
    imageOn_.clear();
    view_.loadCell(p.cell, cellName(p.cell), p.pos, p.rot[2]);
    return true;
}

// Las secciones de siempre que son del personaje, y HERO con lo suelto. No es una partida: no se puede cargar
std::vector<uint8_t> GameWorld::onlineGame() {
    std::vector<std::pair<uint32_t, std::vector<uint8_t>>> secs;
    auto add = [&](uint32_t tag, auto fn) {
        SaveWriter w;
        fn(w);
        secs.push_back({tag, std::move(w.out)});
    };
    add(kHero, [&](SaveWriter& w) { int level = hooks_.actors->level(QuestRuntime::kPlayerRef);
        io(w, female_, scale_, level);
    });
    add(kName, [&](SaveWriter& w) { io(w, playerName_); });
    add(kChar, [&](SaveWriter& w) { hooks_.actors->savePlayer(w); });
    add(kBody, [&](SaveWriter& w) { for (uint32_t& s : bodySlots) io(w, s); });
    add(kFace, [&](SaveWriter& w) {
        std::string s = FaceState::visit("", FaceState::get().save());
        io(w, s);
    });
    return packSave(secs);
}

std::vector<uint8_t> GameWorld::newcomerGame() {
    std::vector<std::pair<uint32_t, std::vector<uint8_t>>> secs;
    auto add = [&](uint32_t tag, auto fn) {
        SaveWriter w;
        fn(w);
        secs.push_back({tag, std::move(w.out)});
    };
    add(kHero, [&](SaveWriter& w) {
        bool female = false;
        float scale = 1;
        int level = 1;
        io(w, female, scale, level);
    });
    add(kName, [&](SaveWriter& w) { io(w, playerName_); });  // el que sale escrito en el teclado
    add(kChar, [&](SaveWriter& w) { hooks_.actors->saveNewcomer(w); });
    add(kFace, [&](SaveWriter& w) {
        std::string s = FaceState::visit("", "");
        io(w, s);
    });
    return packSave(secs);
}

std::string GameWorld::onlineName(const std::vector<uint8_t>& hero) {
    std::vector<SaveSection> secs;
    std::string name;
    bool good = false;
    if (!unpackSave(hero, secs)) return {};
    for (const SaveSection& s : secs) {
        good = good || s.tag == kHero;
        if (s.tag != kName) continue;
        SaveReader r(s.data, s.size);
        io(r, name);
        if (!r.ok()) return {};
    }
    return good ? name : std::string();
}

int GameWorld::onlineLevel(const std::vector<uint8_t>& hero) {
    std::vector<SaveSection> secs;
    bool female = false;
    float scale = 1;
    int level = 0;
    if (!unpackSave(hero, secs)) return 0;
    for (const SaveSection& s : secs)
        if (s.tag == kHero) {
            SaveReader r(s.data, s.size);
            io(r, female, scale, level);
            if (!r.ok()) return 0;
        }
    return std::max(level, 0);
}

std::vector<uint8_t> GameWorld::carryHome(const std::vector<uint8_t>& home) {
    std::vector<SaveSection> own;
    std::vector<std::pair<uint32_t, std::vector<uint8_t>>> secs;
    if (!unpackSave(home, own)) return home;
    for (const SaveSection& s : own)
        if (s.tag != kBack) secs.push_back({s.tag, {s.data, s.data + s.size}});
    // La ballena que ha visto de visita, si en su partida aún no había pasado
    if (whaleTaken_.stage && std::none_of(secs.begin(), secs.end(), [](const auto& s) { return s.first == fourcc("WHAL"); })) {
        SaveWriter seen;
        io(seen, whaleTaken_.stage, whaleTaken_.mine, whaleTaken_.theirs);
        secs.push_back({fourcc("WHAL"), std::move(seen.out)});
    }
    SaveWriter w;
    hooks_.actors->savePlayer(w);
    secs.push_back({kBack, std::move(w.out)});
    return packSave(secs);
}

bool GameWorld::visitGame(const std::vector<uint8_t>& mine, const std::vector<uint8_t>& hero, const std::vector<uint8_t>& theirs, std::string* error) {
    std::vector<SaveSection> own, his;
    SaveHeader head;
    if (!unpackSave(hero, own, error) || !readSaveHeader(theirs, head, error) || !unpackSave(theirs, his, error)) return false;
    auto fail = [&](const char* s) {
        if (error) *error = s;
        return false;
    };
    // Los formID no dirían lo mismo
    if (head.esmRecords != uint32_t(esm_.records().size())) return fail("la partida es de otros datos");
    if (!esm_.byFormId(head.cell)) return fail("no hay esa celda");
    auto part = [](const std::vector<SaveSection>& all, uint32_t tag) {
        for (const SaveSection& s : all)
            if (s.tag == tag) return s;
        return SaveSection{};
    };
    auto face = [](const SaveSection& s) {
        SaveReader r(s.data, s.size);
        std::string t;
        io(r, t);
        return t;
    };
    std::string name;
    bool female = false;
    float scale = 1;
    {
        const SaveSection who = part(own, kHero), called = part(own, kName);
        SaveReader r(who.data, who.size), n(called.data, called.size);
        io(r, female, scale), io(n, name);
        if (!r.ok() || !n.ok() || !(scale > 0.1f && scale < 4)) return fail("el personaje no se lee");
    }
    const uint32_t station = x_.station;
    const bool trained = x_.powerArmor;  // la servoarmadura la sabe llevar él, no el amigo
    if (!loadGame(theirs, error)) {
        loadGame(mine);
        return false;
    }
    if (inCharGen_ || !player().cell) {
        loadGame(mine);
        return fail("todavía es un niño");
    }
    // El personaje es el que ha venido, y ya es mayor
    playerName_ = name;
    female_ = female, toddler_ = child_ = false, scale_ = scale;
    x_.station = station, x_.powerArmor = trained, x_.markerSpace = 0;
    const SaveSection hisChar = part(his, kChar), ownChar = part(own, kChar);
    SaveReader a(hisChar.data, hisChar.size), b(ownChar.data, ownChar.size);
    a.version = hisChar.version, b.version = ownChar.version;
    if (!hooks_.actors->loadVisit(a, b) || !FaceState::get().load(FaceState::visit(face(part(his, kFace)), face(part(own, kFace))))) {
        loadGame(mine);
        return fail("el personaje no se lee");
    }
    // Sus armas en la cadera y la espalda, no las del amigo
    const SaveSection onBody = part(own, kBody);
    SaveReader worn(onBody.data, onBody.size);
    for (uint32_t& s : bodySlots)
        if (io(worn, s), !worn.ok()) s = 0;
    // Nadie a medias de una frase, ni el jugador en el asiento del amigo
    talks_.clear(), paused_.clear(), heldMenus_.clear(), heldHooks_.clear();
    conversation_ = voiceRef_ = 0;
    replayTalks_ = false;
    seatPlayer_ = false;
    RefState& p = player();
    p.sittingOn = p.furnitureGoal = 0;
    p.sitStep = {};
    view_.sit(QuestRuntime::kPlayerRef, SitPhase::kNone, {});
    controls_ = pipBoyControls_ = true;
    visiting_ = true;
    fightControls_ = true;
    setLeveledPlayerLevel(head.level);  // los enemigos que salgan de una lista, los mismos que le salen a él
    nextPlaced_ |= 0x00800000;  // los números que use el amigo para lo que aparezca en su partida, libres también aquí
    rt_.setFrozen(true);
    hooks_.combat->setFrozen(true);
    view_.playerScale(scale_, toddler_);
    view_.playerSex(female_);
    view_.playerAge(child_);
    view_.playerYoung(FaceState::get().playerYoung());
    view_.playerControls(controls_);
    log("de visita en la partida de un amigo: " + head.place);
    return true;
}

}  // namespace f3
