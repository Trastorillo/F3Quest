#include "world/character.h"

#include "data/charset.h"
#include "data/own_records.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "world/esm_text.h"
#include "world/leveled.h"

namespace f3 {
namespace {

uint32_t rd32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | (uint32_t(p[3]) << 24); }

}  // namespace

CharacterSystem::CharacterSystem(const EsmFile& esm) : esm_(esm), items_(esm), menus_(*this), effects_(esm) {}

bool CharacterSystem::load(std::string* error) { return statsDb_.load(esm_, error); }

void CharacterSystem::attachQuests(const QuestDb* db, const std::set<std::pair<uint32_t, uint32_t>>* shown,
                                   const std::set<std::pair<uint32_t, uint32_t>>* done) {
    questDb_ = db;
    shown_ = shown;
    done_ = done;
}

uint32_t CharacterSystem::baseOf(uint32_t ref) {
    if (ref == kPlayerRef) return kPlayerBase;
    if (query)
        if (uint32_t b = query->refBase(ref)) return b;
    const Record* r = esm_.byFormId(ref);
    if (!r) return 0;
    if (!isPlacedType(r->type)) return ref;
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (esm_.subRecords(*r, subs, scratch))
        for (const SubRecord& s : subs)
            if (s.type == fourcc("NAME") && s.size >= 4) return rd32(s.data);
    return 0;
}

void CharacterSystem::setDictionary(const std::vector<uint8_t>& text) {
    dictionary_.clear();
    std::string word;
    for (size_t i = 0; i <= text.size(); ++i) {
        const char c = i < text.size() ? char(text[i]) : ' ';
        if (c >= 'A' && c <= 'Z') word += c;
        else if (c > ' ') word += '?';  // con otra cosa dentro no vale
        else {
            if (word.find('?') == std::string::npos && word.size() > 3) dictionary_.insert(word);
            word.clear();
        }
    }
}

std::vector<std::string> CharacterSystem::words(size_t letters) const {
    std::vector<std::string> out;
    for (const std::string& w : dictionary_)
        if (w.size() == letters) out.push_back(w);
    return out;
}

std::string CharacterSystem::formName(uint32_t form) const {
    const Record* r = esm_.byFormId(form);
    if (!r) return "?";
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    std::string edid;
    if (esm_.subRecords(*r, subs, scratch))
        for (const SubRecord& s : subs) {
            if (s.type == fourcc("FULL")) return gameTextToUtf8(s.data, s.size);
            if (s.type == fourcc("EDID")) edid = zstring(s);
        }
    return edid;
}

CharacterSystem::Actor& CharacterSystem::actor(uint32_t ref, uint32_t base) {
    Actor& a = actors_[ref];
    LeveledScope scope(ref == kPlayerRef ? 0 : ref);
    if (!a.base) a.base = base ? base : baseOf(ref);
    if (!a.stats.initialized()) {
        ActorBase b;
        statsDb_.actorBase(a.base, b);  // si no es un NPC_ (criatura, contenedor), valores por defecto
        if (!b.valid) b.health = 100;
        a.stats.init(b, statsDb_, ref == kPlayerRef);
        if (ref == kPlayerRef) female_ = b.female;
        // "Nivel del jugador por..." (ACBS 0x80)
        if (b.pcLevelMult && ref != kPlayerRef)
            a.stats.setLevel(int(float(currentSpawn().level) * (b.levelMult > 0 ? b.levelMult : 1)));
    }
    if (!a.invInit) {
        a.invInit = true;
        int lv = ref == kPlayerRef ? 1 : currentSpawn().level;  // las listas miran el nivel del jugador
        uint32_t h = ref * 2654435761u;
        for (const auto& [form, n] : items_.contents(a.base, lv)) {
            h = h * 1664525u + 1013904223u;
            // Lo del Yermo está gastado: entre el 35 % y el 85 % (lo del jugador, nuevo)
            a.inv.add(form, n, ref == kPlayerRef ? 1.0f : 0.35f + 0.5f * float(h >> 16) / 65535.0f);
        }
        a.inv.autoEquip(items_);
        dirtyMagic_.insert(ref);
    }
    return a;
}

ActorStats& CharacterSystem::stats(uint32_t ref, uint32_t base) { return actor(ref, base).stats; }
Inventory& CharacterSystem::inventory(uint32_t ref, uint32_t base) { return actor(ref, base).inv; }

// ------------------------------------------------------------------ valores de actor

double CharacterSystem::getAV(uint32_t ref, int a) {
    if (a == av::InventoryWeight) return inventory(ref).weight(items_);
    if (a == av::DamageResist) {  // la de la ropa, según su estado
        Actor& ac = actor(ref);
        const double lo = statsDb_.gmst("fArmorRatingBase", 0.2f), hi = statsDb_.gmst("fArmorRatingMax", 1);
        double dr = ac.stats.get(a);
        for (const InvEntry& e : ac.inv.items())
            if (e.equipped)
                if (const ItemInfo* in = items_.item(e.form); in && in->dr > 0) dr += in->dr * (lo + (hi - lo) * e.condition);
        return std::min(dr, double(statsDb_.gmst("fMaxArmorRating", 85)));
    }
    if (a == av::CarryWeight && ref == kPlayerRef) return perkValue(entry::MaxCarry, stats(ref).get(a));
    return stats(ref).get(a);
}
double CharacterSystem::getBaseAV(uint32_t ref, int a) { return stats(ref).base(a); }
void CharacterSystem::setAV(uint32_t ref, int a, double v) {
    stats(ref).setBase(a, v);
    if (ref == kPlayerRef) menus_.touch();
}
void CharacterSystem::forceAV(uint32_t ref, int a, double v) {
    stats(ref).force(a, v);
    if (ref == kPlayerRef) menus_.touch();
}
void CharacterSystem::modAV(uint32_t ref, int a, double d) {
    stats(ref).modify(a, d);
    if (ref == kPlayerRef) menus_.touch();
}
void CharacterSystem::restoreAV(uint32_t ref, int a, double d) {
    stats(ref).restore(a, d);
    if (ref == kPlayerRef) menus_.touch();
}
void CharacterSystem::damageAV(uint32_t ref, int a, double d) {
    stats(ref).damage(a, d);
    if (ref == kPlayerRef) menus_.touch();
}
int CharacterSystem::level(uint32_t ref) { return stats(ref).level(); }

void CharacterSystem::setSPECIALPoints(int points) {
    specialPoints_ = points;
    trace("  (personaje) S.P.E.C.I.A.L.: " + std::to_string(points) + " puntos en total");
}

void CharacterSystem::setTagSkills(int count) {
    tagCount_ = count;
    trace("  (personaje) habilidades destacadas por elegir: " + std::to_string(count));
}

void CharacterSystem::setPlayerTagSkill(int a) {
    if (!av::usedSkill(a)) return;
    // El G.O.A.T. destaca tres: las nuevas sustituyen a las más antiguas
    std::set<int> t = player().tags();
    if (t.count(a)) return;
    std::vector<int>& order = tagOrder_;
    order.push_back(a);
    int maxTags = tagCount_ > 0 ? tagCount_ : 3;
    t.insert(a);
    while (int(t.size()) > maxTags && !order.empty()) {
        int old = order.front();
        order.erase(order.begin());
        if (old != a) t.erase(old);
    }
    player().setTags(t);
    menus_.touch();
    trace("  (personaje) habilidad destacada: " + statsDb_.name(a));
}

bool CharacterSystem::isTagSkill(int a) { return player().tagged(a); }

void CharacterSystem::setSpecial(const int values[7]) {
    for (int i = 0; i < 7; ++i) player().setBase(av::Strength + i, std::clamp(values[i], 1, 10));
    menus_.touch();
}

void CharacterSystem::setTags(const std::set<int>& skills) {
    player().setTags(skills);
    menus_.touch();
}

double CharacterSystem::miscStat(int index) {
    auto it = misc_.find(index);
    return it == misc_.end() ? 0 : it->second;
}
void CharacterSystem::modMiscStat(int index, double delta) { misc_[index] += delta; }

void CharacterSystem::rewardXP(int xp) {
    xp = int(perkValue(entry::Experience, xp) + 0.5);
    int up = player().addXP(xp);
    pendingLevels_ += up;
    trace("  (personaje) +" + std::to_string(xp) + " PE");
    if (up) notice("Level " + std::to_string(player().level()));
    menus_.touch();
}

void CharacterSystem::rewardKarma(int karma) {
    player().setBase(av::Karma, player().base(av::Karma) + karma);
    menus_.touch();
}

// ------------------------------------------------------------------ inventario

void CharacterSystem::addItem(uint32_t ref, uint32_t item, int count, bool silent) {
    if (!item || count <= 0) return;
    std::vector<std::pair<uint32_t, int>> got;
    std::vector<uint32_t> list = items_.formList(item);
    if (!list.empty()) {
        for (uint32_t f : list) items_.resolve(f, count, level(kPlayerRef), got);
    } else {
        items_.resolve(item, count, level(kPlayerRef), got);
    }
    Inventory& inv = inventory(ref);
    for (const auto& [f, n] : got) {
        inv.add(f, n);
        itemEvent(ref, f, WorldEvents::kAdded);
        if (ref == kPlayerRef) {
            const ItemInfo* in = items_.item(f);
            if (in && in->kind == ItemKind::Note) {
                // Las notas van al Pip-Boy, no al inventario
                inv.remove(f, n);
                addNote(f);
                continue;
            }
            if (!silent && in) notice(in->name + (n > 1 ? " (" + std::to_string(n) + ")" : "") + " added");
        }
    }
    if (ref == kPlayerRef) menus_.touch();
    menus_.boxChanged(ref);
}

void CharacterSystem::removeItem(uint32_t ref, uint32_t item, int count, bool silent) {
    Inventory& inv = inventory(ref);
    bool wasEquipped = inv.equipped(item);
    int n = inv.remove(item, count);
    if (n && wasEquipped && !inv.count(item)) outfitChanged(ref), isWeapon(item) ? void() : clothesTaken(ref);
    if (ref == kPlayerRef && n) {
        if (!silent) notice(formName(item) + (n > 1 ? " (" + std::to_string(n) + ")" : "") + " removed");
        menus_.touch();
    }
    if (n) menus_.boxChanged(ref);
}

void CharacterSystem::removeAllItems(uint32_t ref, uint32_t dest) {
    Inventory& inv = inventory(ref);
    std::vector<InvEntry> all = inv.items();
    // El Pip-Boy no se lo quita nadie al jugador: sin él, en la simulación de Anchorage se quedaba sin brújula ni marca
    std::vector<std::pair<InvEntry, bool>> kept;
    if (ref == kPlayerRef)
        for (size_t i = 0; i < all.size();) {
            if (all[i].form != kPipBoy && all[i].form != kPipBoyGlove) { ++i; continue; }
            kept.push_back({all[i], inv.equipped(all[i].form)});
            all.erase(all.begin() + std::ptrdiff_t(i));
        }
    inv.clear();
    for (const auto& [e, worn] : kept) {
        inv.add(e.form, e.count, e.condition);
        if (worn) inv.equip(items_, e.form);
    }
    actor(ref).locked.clear();
    if (dest)
        for (const InvEntry& e : all) inventory(dest).add(e.form, e.count, e.condition);
    outfitChanged(ref), clothesTaken(ref);
    if (ref == kPlayerRef) menus_.touch();
    trace("  (personaje) " + std::string(ref == kPlayerRef ? "el jugador" : formName(baseOf(ref))) + " se queda sin nada");
}

int CharacterSystem::itemCount(uint32_t ref, uint32_t item) {
    Inventory& inv = inventory(ref);
    std::vector<uint32_t> list = items_.formList(item);
    if (list.empty()) return inv.count(item);
    int n = 0;
    for (uint32_t f : list) n += inv.count(f);
    return n;
}

bool CharacterSystem::canLend(uint32_t item) {
    const ItemInfo* in = items_.item(item);
    return in && !in->quest && in->playable && !in->script && in->kind != ItemKind::Key && in->kind != ItemKind::Note;
}

void CharacterSystem::equipItem(uint32_t ref, uint32_t item, bool noUnequip, bool silent) {
    Actor& a = actor(ref);
    if (!a.inv.equip(items_, item)) return;
    if (noUnequip) a.locked.insert(item);
    outfitChanged(ref, !isWeapon(item));
    itemEvent(ref, item, WorldEvents::kEquipped);
    if (ref == kPlayerRef) {
        if (!silent) notice(formName(item) + " equipped");
        menus_.touch();
    }
}

void CharacterSystem::unequipItem(uint32_t ref, uint32_t item, bool silent) {
    Actor& a = actor(ref);
    if (!a.inv.unequip(items_, item)) return;
    a.locked.erase(item);
    outfitChanged(ref, !isWeapon(item));
    itemEvent(ref, item, WorldEvents::kUnequipped);
    if (ref == kPlayerRef) {
        if (!silent) notice(formName(item) + " removed");
        menus_.touch();
    }
}

bool CharacterSystem::isEquipped(uint32_t ref, uint32_t item) { return inventory(ref).equipped(item); }

std::vector<uint32_t> CharacterSystem::equipped(uint32_t ref) {
    std::vector<uint32_t> out = inventory(ref).equippedArmor(items_);
    if (uint32_t w = inventory(ref).equippedWeapon(items_)) out.push_back(w);
    return out;
}

void CharacterSystem::addNote(uint32_t note) {
    if (std::find(noteList_.begin(), noteList_.end(), note) != noteList_.end()) return;
    noteList_.push_back(note);
    notes_.insert(note);
    notice("Note: " + formName(note));
    menus_.touch();
}

// Guion de un objeto que alguien lleva (solo si lo tiene)
void CharacterSystem::itemEvent(uint32_t ref, uint32_t item, WorldEvents::ItemEvent what) {
    const ItemInfo* in = events ? items_.item(item) : nullptr;
    if (in && in->script) events->itemEvent(ref, item, what);
}

std::vector<uint32_t> CharacterSystem::itemsOf(uint32_t ref) {
    std::vector<uint32_t> out;
    for (const InvEntry& e : inventory(ref).items()) out.push_back(e.form);
    return out;
}

void CharacterSystem::removeNote(uint32_t note) {
    noteList_.erase(std::remove(noteList_.begin(), noteList_.end(), note), noteList_.end());
    notes_.erase(note);
    menus_.touch();
}

bool CharacterSystem::notePlayable(uint32_t note) {
    const ItemInfo* in = items_.item(note);
    return in && in->noteTopic;
}

void CharacterSystem::playNote(uint32_t note) {
    if (events && notePlayable(note)) events->notePlayed(note);
}

// El contenido de los datos, otra vez (al volver a pedirlo se lee)
void CharacterSystem::resetInventory(uint32_t ref) {
    Actor& a = actor(ref);
    a.inv = Inventory{};
    a.invInit = false;
    a.locked.clear();
    dropWorn(ref);
    if (ref == kPlayerRef) a.invInit = true;
    outfitChanged(ref);
}

void CharacterSystem::forget(uint32_t ref) {
    if (ref != kPlayerRef) actors_.erase(ref), undressed_.erase(ref), dropWorn(ref);
}

// Solo a los muertos: lo que los guiones ponen y quitan a los vivos no se ve. Se queda con lo que tenía puesto, aunque lleve otra
// ropa en el bolsillo (la del jugador que se la deja)
void CharacterSystem::clothesTaken(uint32_t ref) {
    if (ref == kPlayerRef || !query || !query->isDead(ref)) return;
    const Record* b = esm_.byFormId(baseOf(ref));
    if (!b || b->type != fourcc("NPC_")) return;
    setWorn(ref, inventory(ref).equippedArmor(items_));
    undressed_.insert(ref);
}

void CharacterSystem::dressDead() {
    std::vector<uint32_t> dead;
    for (const auto& [id, a] : actors_)
        if (id != kPlayerRef && a.invInit && query && query->isDead(id)) dead.push_back(id);
    for (uint32_t id : dead) clothesTaken(id);
    undressed_.clear();  // la escena se monta después
}

bool CharacterSystem::hasNote(uint32_t note) {
    return std::find(noteList_.begin(), noteList_.end(), note) != noteList_.end();
}

bool CharacterSystem::useItem(uint32_t form, int limb) {
    Actor& p = actor(kPlayerRef);
    const ItemInfo* in = items_.item(form);
    if (!in || !p.inv.count(form)) return false;
    switch (in->kind) {
        case ItemKind::Weapon:
        case ItemKind::Apparel:
            if (!in->playable) return false;
            if (p.inv.equipped(form)) {
                if (p.locked.count(form)) {
                    notice("You cannot unequip this item");
                    return false;
                }
                unequipItem(kPlayerRef, form, true);
            } else {
                // Solo al ponérsela el jugador: la que ya llevara (o le ponga un guion) se queda, y siempre se la puede quitar
                if (in->powerArmor && query && !query->powerArmorTrained()) {
                    // El aviso es el del juego (MESG), en el idioma de los datos
                    std::string why = "You lack the specialized training needed to move in Power Armor.";
                    std::vector<SubRecord> subs;
                    std::vector<uint8_t> scratch;
                    if (const Record* m = esm_.byEditorId("PowerArmorMessage"); m && esm_.subRecords(*m, subs, scratch))
                        for (const SubRecord& s : subs)
                            if (s.type == fourcc("DESC") && s.size > 1) why = gameTextToUtf8(s.data, s.size);
                    notice(why);
                    if (WorldServices* ws = query->services()) ws->notify(why);
                    return false;
                }
                equipItem(kPlayerRef, form, false, true);
            }
            return true;
        case ItemKind::Aid:
            if (form == kRepairKit) return useRepairKit();
            p.inv.remove(form, 1);
            cast(kPlayerRef, form, 0, limb);
            notice(in->name + " used");
            menus_.touch();
            return true;
        case ItemKind::Book:
            if (in->bookSkill >= 0) {
                setAV(kPlayerRef, in->bookSkill, getBaseAV(kPlayerRef, in->bookSkill) + perkValue(entry::BookSkill, 1));
                p.inv.remove(form, 1);
                modMiscStat(15, 1);
                notice(statsDb_.name(in->bookSkill) + " +" + std::to_string(int(perkValue(entry::BookSkill, 1))));
                menus_.touch();
                return true;
            }
            return false;
        default:
            return false;
    }
}

// Deja como nueva la servoarmadura que se lleva puesta, casco incluido. Sin ella, o si no le hace falta, no se gasta
bool CharacterSystem::useRepairKit() {
    Inventory& inv = playerInventory();
    WorldServices* ws = query ? query->services() : nullptr;
    auto say = [&](const std::string& s) {
        notice(s);
        if (ws) ws->notify(s);
    };
    bool worn = false, worst = false;
    for (uint32_t f : inv.equippedArmor(items_))
        if (const ItemInfo* in = items_.item(f); in && in->powerArmor && in->health > 0) worn = true, worst = worst || inv.condition(f) < 0.995f;
    if (!worst) {
        say(worn ? "Your power armor does not need repairs" : "You are not wearing power armor");
        return false;
    }
    for (uint32_t f : inv.equippedArmor(items_))
        if (const ItemInfo* in = items_.item(f); in && in->powerArmor) inv.setCondition(f, 1);
    inv.remove(kRepairKit, 1);
    say("Power armor fully repaired");
    menus_.touch();
    return true;
}

// Lo de misión, el Pip-Boy y lo que un guion no deja quitarse no se dejan
bool CharacterSystem::mayGive(uint32_t form) {
    const ItemInfo* in = items_.item(form);
    return !(in && (in->quest || !in->playable)) && !actor(kPlayerRef).locked.count(form);
}

int CharacterSystem::transfer(uint32_t container, uint32_t form, int n, bool toPlayer, bool paid) {
    Inventory& from = toPlayer ? inventory(container) : playerInventory();
    Inventory& to = toPlayer ? playerInventory() : inventory(container);
    if (!toPlayer && !mayGive(form)) return 0;
    if (const ItemInfo* in = items_.item(form); toPlayer && in && !in->lootable()) return 0;
    int have = from.count(form);
    if (n < 0 || n > have) n = have;
    if (n <= 0) return 0;
    WorldServices* ws = query ? query->services() : nullptr;
    if (ws && (toPlayer ? ws->takeFromFriend(container, form, n) : !ws->leaveWithFriend(form))) return 0;
    // Del bolsillo de alguien vivo: puede salir mal. De un sitio con dueño: es robar.
    uint32_t stealOwner = 0;
    if (paid) {
    } else if (pickpocketing_.count(container)) {
        if (toPlayer && from.equipped(form)) {
            tell("You cannot take an equipped item");
            return 0;
        }
        if (roll() * 100 >= pickpocketChance(container, form, n)) {
            const ItemInfo* in = items_.item(form);
            tell("You've been caught");
            crime_.noPickpocket.insert(container);
            closeMenu();
            commitCrime(Crime::Pickpocket, baseOf(container), container, in ? int(in->value) * n : n, container);
            return 0;
        }
        if (toPlayer) rewardKarma(int(statsDb_.gmst("fKarmaModStealing", -5)));
        modMiscStat(kPocketsPicked, 1);
    } else if (toPlayer) {
        stealOwner = crimeOwnerOf(container);
    }
    if (stealOwner) {
        const ItemInfo* in = items_.item(form);
        commitCrime(Crime::Steal, stealOwner, 0, in ? int(in->value) * n : n);
    }
    bool wasEq = !toPlayer && from.equipped(form) && n == have;
    const float condition = from.condition(form);
    const bool worn = toPlayer && n == have && from.equipped(form) && !isWeapon(form);
    from.remove(form, n);
    if (worn) clothesTaken(container);
    to.add(form, n, condition);
    if (wasEq) outfitChanged(kPlayerRef);
    if (wasEq) itemEvent(kPlayerRef, form, WorldEvents::kUnequipped);
    itemEvent(toPlayer ? kPlayerRef : container, form, WorldEvents::kAdded);
    if (ws) ws->movedInBox(container, form, toPlayer ? 0 : n, condition);
    if (const ItemInfo* in = items_.item(form); in && toPlayer && in->kind == ItemKind::Note) {
        to.remove(form, n);
        addNote(form);
    }
    menus_.touch();
    return n;
}

// ------------------------------------------------------------------ mundo

bool CharacterSystem::isActivatable(uint32_t t) { return ItemDb::isItemType(t) || t == fourcc("CONT"); }

CharacterSystem::Activation CharacterSystem::activate(uint32_t ref, uint32_t base) {
    if (!base) base = baseOf(ref);
    const Record* r = esm_.byFormId(base);
    if (!r) return Activation::None;
    if (r->type == fourcc("CONT")) {
        menus_.openContainer(ref);
        menuDone_ = nullptr;
        return Activation::Container;
    }
    if (!ItemDb::isItemType(r->type)) return Activation::None;
    // Cantidad de la referencia (XCNT), si la lleva
    int count = 1;
    if (const Record* rr = esm_.byFormId(ref)) {
        std::vector<SubRecord> subs;
        std::vector<uint8_t> scratch;
        if (esm_.subRecords(*rr, subs, scratch))
            for (const SubRecord& s : subs)
                if (s.type == fourcc("XCNT") && s.size >= 4) count = std::max(1, int(int32_t(rd32(s.data))));
    }
    addItem(kPlayerRef, base, count, false);
    return Activation::PickedUp;
}

void CharacterSystem::tick(float dt) {
    tickEffects(dt);
    for (size_t i = 0; i < temps_.size();) {
        TempEffect& t = temps_[i];
        t.left -= dt;
        if (t.left > 0) { ++i; continue; }
        modAV(t.ref, t.av, -t.amount);
        temps_.erase(temps_.begin() + long(i));
    }
    tickCrime(dt);
    if ((questClock_ += dt) > 1) questClock_ = 0, menus_.noteQuests();
    menus_.tick(dt);
    if (dead_) {
        // Muerto: el fundido sigue y, cuando acaba (o si no se pudo cargar la elegida), el menú para cargar
        deathTime_ += dt;
        if (deathLeft_ > 0) deathLeft_ -= dt;
        else if (menus_.kind() != CharacterMenus::kDeath) openOwnMenu(&CharacterMenus::openDeath);
    }
}

// ------------------------------------------------------------------ muerte y pausa

void CharacterSystem::playerDied() {
    if (dead_) return;
    dead_ = true;
    deathLeft_ = 2.5f;
    deathTime_ = 0;
    notice("You have died");
    trace("el jugador ha muerto");
}

float CharacterSystem::deathFade() const {
    if (!dead_) return 0;
    return std::min(1.0f, deathTime_ / 2.5f) * 0.85f;
}

void CharacterSystem::revive() {
    dead_ = false;
    deathLeft_ = deathTime_ = 0;
    restoreAV(kPlayerRef, av::Health, 1e9);
}

bool CharacterSystem::openPauseMenu() {
    if (dead_ || menus_.modal()) return false;
    return openOwnMenu(&CharacterMenus::openPause);
}

bool CharacterSystem::openOwnMenu(void (CharacterMenus::*openFn)()) {
    if (menus_.open() || menuDone_) closeMenu();
    auto open = [this, openFn](std::function<void()> done) {
        (menus_.*openFn)();
        menuDone_ = std::move(done);
        return true;
    };
    if (holdWorld && holdWorld(open)) return true;
    return open(nullptr);
}

// ------------------------------------------------------------------ menús

bool CharacterSystem::open(GameMenu menu, int arg, std::function<void()> done) {
    if (menuDone_) closeMenu();  // uno encima de otro: el primero se da por cerrado, que alguien lo espera
    switch (menu) {
        case GameMenu::kSpecialBook:
            if (arg < 0) menus_.addSpecial(-arg);
            else menus_.openSpecial(arg > 0 ? arg : specialPoints_ > 0 ? specialPoints_ : 40);
            break;
        case GameMenu::kTagSkills:
            if (arg < 0) menus_.addTags(-arg);
            else menus_.openTags(arg > 0 ? arg : tagCount_ > 0 ? tagCount_ : 3, true);
            break;
        case GameMenu::kContainer:
            menus_.openContainer(uint32_t(arg));
            break;
        case GameMenu::kPipboy:
            if (!pipBoyAvailable()) return false;
            menus_.openPipBoy();
            break;
        case GameMenu::kMap:
            if (!pipBoyAvailable()) return false;
            menus_.openMap();
            break;
        case GameMenu::kLevelUp:
            if (pendingLevels_ <= 0) return false;
            menus_.openLevelUp();
            break;
        case GameMenu::kLockpick:
            if (!menus_.openLock(uint32_t(arg))) return false;
            break;
        case GameMenu::kHack:
            if (!menus_.openHack(uint32_t(arg))) return false;
            break;
        case GameMenu::kBarter: menus_.openBarter(uint32_t(arg)); break;
        case GameMenu::kRepair: menus_.openRepair(uint32_t(arg)); break;
        case GameMenu::kWait: menus_.openWait(arg == 1); break;
        default:
            return false;
    }
    menuDone_ = std::move(done);
    return true;
}

void CharacterSystem::closeMenu() {
    menus_.close();
    pickpocketing_.clear();
    if (menuDone_) {
        auto d = std::move(menuDone_);
        menuDone_ = nullptr;
        d();
    }
}

bool CharacterSystem::pipBoyAvailable() {
    if (toddler_) return false;
    for (uint32_t f : inventory(kPlayerRef).equippedArmor(items_))
        if (const ItemInfo* in = items_.item(f); in && (in->slots & slot::PipBoy)) return true;
    return false;
}

std::vector<std::string> CharacterSystem::takeNotices() {
    std::vector<std::string> v;
    v.swap(notices_);
    return v;
}

bool CharacterSystem::takeBodyDirty() {
    bool d = bodyDirty_;
    bodyDirty_ = false;
    return d;
}

std::vector<uint32_t> CharacterSystem::playerOutfit() { return inventory(kPlayerRef).equippedArmor(items_); }
float CharacterSystem::playerEquippedWeight() { return inventory(kPlayerRef).equippedWeight(items_); }
uint32_t CharacterSystem::playerWeapon() { return inventory(kPlayerRef).equippedWeapon(items_); }

}  // namespace f3
