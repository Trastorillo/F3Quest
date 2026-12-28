#include "world/inventory.h"

#include <algorithm>
#include <cstring>
#include <optional>

#include "world/esm_text.h"
#include "world/leveled.h"
#include "world/script_edits.h"
#include "world/player_stats.h"
#include "world/weapon.h"

namespace f3 {
namespace {

uint32_t rd32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | (uint32_t(p[3]) << 24); }
uint16_t rd16(const uint8_t* p) { return uint16_t(p[0] | (p[1] << 8)); }
float rdf(const uint8_t* p) {
    float f;
    std::memcpy(&f, p, 4);
    return f;
}

constexpr uint8_t kBmdtNonPlayable = 0x40;
constexpr uint16_t kTplTraits = 0x1, kTplInventory = 0x100;
constexpr uint8_t kLvlAllLevels = 0x1, kLvlEach = 0x2, kLvlUseAll = 0x4;
constexpr uint32_t kMgefDetrimental = 0x4, kMgefRecover = 0x2;

}  // namespace

bool ItemDb::isItemType(uint32_t t) {
    return t == fourcc("WEAP") || t == fourcc("ARMO") || t == fourcc("AMMO") || t == fourcc("MISC") ||
           t == fourcc("KEYM") || t == fourcc("ALCH") || t == fourcc("BOOK") || t == fourcc("NOTE");
}

const ItemInfo* ItemDb::item(uint32_t form) {
    if (auto it = items_.find(form); it != items_.end()) return &it->second;
    if (missing_.count(form)) return nullptr;
    const Record* r = esm_.byFormId(form);
    if (!r || !isItemType(r->type)) {
        missing_[form] = true;
        return nullptr;
    }
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (!esm_.subRecords(*r, subs, scratch)) {
        missing_[form] = true;
        return nullptr;
    }
    ItemInfo in;
    in.form = form;
    in.type = r->type;
    in.quest = (r->flags & 0x400) != 0;  // "objeto de misión" en la cabecera del registro
    const uint32_t t = r->type;
    in.kind = t == fourcc("WEAP")   ? ItemKind::Weapon
              : t == fourcc("ARMO") ? ItemKind::Apparel
              : t == fourcc("AMMO") ? ItemKind::Ammo
              : t == fourcc("ALCH") ? ItemKind::Aid
              : t == fourcc("BOOK") ? ItemKind::Book
              : t == fourcc("KEYM") ? ItemKind::Key
              : t == fourcc("NOTE") ? ItemKind::Note
                                    : ItemKind::Misc;
    ItemEffect* cur = nullptr;
    for (const SubRecord& s : subs) {
        if (s.type == fourcc("EDID")) in.edid = zstring(s);
        else if (s.type == fourcc("FULL")) in.name = gameTextToUtf8(s.data, s.size);
        else if (s.type == fourcc("ICON")) in.icon = zstring(s);
        else if (s.type == fourcc("SCRI") && s.size >= 4) in.script = rd32(s.data);
        else if (s.type == fourcc("REPL") && s.size >= 4) in.repairList = rd32(s.data);
        else if (s.type == fourcc("ONAM") && s.size >= 4 && t == fourcc("NOTE")) in.noteQuests.push_back(rd32(s.data));
        else if (s.type == fourcc("BMDT") && s.size >= 4) {
            in.slots = rd32(s.data);
            if (s.size >= 5) in.playable = (s.data[4] & kBmdtNonPlayable) == 0, in.powerArmor = (s.data[4] & 0x20) != 0;
        } else if (s.type == fourcc("NAM0") && s.size >= 4 && t == fourcc("WEAP")) in.ammo = rd32(s.data);
        else if (s.type == fourcc("DATA") && t == fourcc("NOTE") && s.size >= 1) in.noteType = s.data[0];
        else if (s.type == fourcc("TNAM") && t == fourcc("NOTE")) {
            if (in.noteType == 3 && s.size == 4) in.noteTopic = rd32(s.data);
            else in.text = gameTextToUtf8(s.data, s.size);
        } else if (s.type == fourcc("SNAM") && t == fourcc("NOTE") && s.size >= 4) in.noteSpeaker = rd32(s.data);
        else if (s.type == fourcc("DNAM") && s.size >= 4 && t == fourcc("WEAP")) {
            in.thrown = rd32(s.data) == kAnimGrenadeThrow;
            if (s.size >= 13) in.playable = (s.data[12] & 0x80) == 0;
        }
        else if (s.type == fourcc("DNAM") && s.size >= 2 && t == fourcc("ARMO")) in.dr = float(int16_t(rd16(s.data))) / 100;
        else if (s.type == fourcc("DATA")) {
            if (t == fourcc("WEAP") && s.size >= 15) {
                in.value = int32_t(rd32(s.data));
                in.health = int32_t(rd32(s.data + 4));
                in.weight = rdf(s.data + 8);
                in.damage = int16_t(rd16(s.data + 12));
                in.clip = s.data[14];
            } else if (t == fourcc("ARMO") && s.size >= 12) {
                in.value = int32_t(rd32(s.data));
                in.health = int32_t(rd32(s.data + 4));
                in.weight = rdf(s.data + 8);
            } else if (t == fourcc("AMMO") && s.size >= 12) {
                in.value = int32_t(rd32(s.data + 8));
            } else if ((t == fourcc("MISC") || t == fourcc("KEYM")) && s.size >= 8) {
                in.value = int32_t(rd32(s.data));
                in.weight = rdf(s.data + 4);
            } else if (t == fourcc("ALCH") && s.size >= 4) {
                in.weight = rdf(s.data);
            } else if (t == fourcc("BOOK") && s.size >= 10) {
                int sk = int8_t(s.data[1]);
                in.bookSkill = sk >= 0 && sk < av::kSkillCount ? av::Barter + sk : -1;
                in.value = int32_t(rd32(s.data + 2));
                in.weight = rdf(s.data + 6);
            }
        } else if (s.type == fourcc("ENIT") && s.size >= 4 && t == fourcc("ALCH")) {
            in.value = int32_t(rd32(s.data));
        } else if (s.type == fourcc("EFID") && s.size >= 4) {
            in.effects.push_back({});
            cur = &in.effects.back();
            cur->mgef = rd32(s.data);
        } else if (s.type == fourcc("EFIT") && s.size >= 20 && cur) {
            cur->magnitude = float(rd32(s.data));
            cur->duration = int(rd32(s.data + 8));
            cur->av = int32_t(rd32(s.data + 16));
        }
    }
    // Efectos: lo que hace cada MGEF (si resta y si vuelve). Dos seguidos con el mismo efecto y valor son variantes
    // con condiciones (p. ej. con una ventaja): se queda el primero.
    std::vector<ItemEffect> eff;
    for (ItemEffect e : in.effects) {
        if (!eff.empty() && eff.back().mgef == e.mgef && eff.back().av == e.av) continue;
        if (const Record* m = esm_.byFormId(e.mgef); m && m->type == fourcc("MGEF")) {
            std::vector<SubRecord> ms;
            std::vector<uint8_t> msc;
            if (esm_.subRecords(*m, ms, msc))
                for (const SubRecord& s : ms)
                    if (s.type == fourcc("DATA") && s.size >= 72) {
                        uint32_t fl = rd32(s.data);
                        e.detrimental = (fl & kMgefDetrimental) != 0;
                        e.recover = (fl & kMgefRecover) != 0;
                        if (e.av < 0 || e.av >= av::Count) e.av = int32_t(rd32(s.data + 68));
                    }
        }
        eff.push_back(e);
    }
    in.effects = std::move(eff);
    if (in.name.empty()) in.name = in.edid;
    return &(items_[form] = std::move(in));
}

void ItemDb::resolve(uint32_t form, int count, int level, std::vector<std::pair<uint32_t, int>>& out, int depth) {
    if (count <= 0 || depth > 8) return;
    const Record* r = esm_.byFormId(form);
    if (!r) return;
    if (r->type != fourcc("LVLI")) {
        if (isItemType(r->type)) out.push_back({form, count});
        return;
    }
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (!esm_.subRecords(*r, subs, scratch)) return;
    int chanceNone = 0;
    uint32_t chanceGlobal = 0;  // LVLG: la probabilidad de que no salga nada la pone una global (la de Scrounger)
    uint8_t flags = 0;
    struct E { int level; uint32_t form; int count; };
    std::vector<E> entries;
    for (const SubRecord& s : subs) {
        if (s.type == fourcc("LVLD") && s.size >= 1) chanceNone = s.data[0];
        else if (s.type == fourcc("LVLG") && s.size >= 4) chanceGlobal = rd32(s.data);
        else if (s.type == fourcc("LVLF") && s.size >= 1) flags = s.data[0];
        else if (s.type == fourcc("LVLO") && s.size >= 10)
            entries.push_back({int16_t(rd16(s.data)), rd32(s.data + 4), int16_t(rd16(s.data + 8))});
    }
    for (const AddedItem& a : addedItems(form)) entries.push_back({a.level, a.item, a.count});
    const int chanceNow = chanceGlobal ? int(listGlobal(esm_, chanceGlobal)) : chanceNone;
    std::uniform_int_distribution<int> pct(0, 99);
    int rolls = (flags & kLvlEach) ? count : 1;
    for (int k = 0; k < rolls; ++k) {
        const int roll = pct(rng_);
        // Una global que cambia no mueve las tiradas de lo demás: quien pide lo que lleva alguien (el modelo, el combate,
        // el inventario) lo hace en momentos distintos y ha de salirle lo mismo
        std::vector<std::pair<uint32_t, int>> unused;
        std::vector<std::pair<uint32_t, int>>& to = roll < chanceNow ? unused : out;
        const bool drawn = roll >= chanceNone;
        if (!drawn && roll < chanceNow) continue;
        std::optional<std::mt19937> before;
        if (!drawn) before = rng_;
        std::vector<const E*> ok;
        int best = -1;
        for (const E& e : entries)
            if (e.level <= level) best = std::max(best, e.level);
        for (const E& e : entries)
            if (e.level <= level && ((flags & kLvlAllLevels) || (flags & kLvlUseAll) || e.level == best)) ok.push_back(&e);
        if (ok.empty()) continue;
        int mult = (flags & kLvlEach) ? 1 : count;
        if (flags & kLvlUseAll) {
            for (const E* e : ok) resolve(e->form, e->count * mult, level, to, depth + 1);
        } else {
            const E* e = ok[size_t(std::uniform_int_distribution<int>(0, int(ok.size()) - 1)(rng_))];
            resolve(e->form, e->count * mult, level, to, depth + 1);
        }
        if (before) rng_ = *before;
    }
}

void ItemDb::contentsRec(const Record& r, int level, std::vector<std::pair<uint32_t, int>>& out, int depth, bool lists) {
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (depth > 6 || !esm_.subRecords(r, subs, scratch)) return;
    uint16_t tpl = 0;
    uint32_t tplId = 0;
    for (const SubRecord& s : subs) {
        if (s.type == fourcc("ACBS") && s.size >= 24) tpl = rd16(s.data + 22);
        else if (s.type == fourcc("TPLT") && s.size >= 4) tplId = rd32(s.data);
    }
    if ((r.type == fourcc("NPC_") || r.type == fourcc("CREA")) && tplId && (tpl & kTplInventory)) {
        if (const Record* t = esm_.byFormId(pickLeveled(esm_, tplId, r.type))) {
            contentsRec(*t, level, out, depth + 1, lists);
            return;
        }
    }
    for (const SubRecord& s : subs)
        if (s.type == fourcc("CNTO") && s.size >= 8 && (lists || item(rd32(s.data)))) resolve(rd32(s.data), int32_t(rd32(s.data + 4)), level, out);
}

std::vector<std::pair<uint32_t, int>> ItemDb::contents(uint32_t baseForm, int level, bool lists) {
    std::vector<std::pair<uint32_t, int>> out;
    if (LeveledScope::current()) rng_.seed(spawnSeed(baseForm));
    if (const Record* r = esm_.byFormId(baseForm); r && (r->type == fourcc("NPC_") || r->type == fourcc("CONT") ||
                                                        r->type == fourcc("CREA")))
        contentsRec(*r, level, out, 0, lists);
    return out;
}

std::vector<std::pair<uint32_t, int>> ItemDb::deathItems(uint32_t baseForm, int level) {
    std::vector<std::pair<uint32_t, int>> out;
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    const Record* r = esm_.byFormId(baseForm);
    for (int depth = 0; r && depth <= 6; ++depth) {
        if ((r->type != fourcc("NPC_") && r->type != fourcc("CREA")) || !esm_.subRecords(*r, subs, scratch)) break;
        uint16_t tpl = 0;
        uint32_t tplId = 0, item = 0;
        for (const SubRecord& s : subs) {
            if (s.type == fourcc("ACBS") && s.size >= 24) tpl = rd16(s.data + 22);
            else if (s.type == fourcc("TPLT") && s.size >= 4) tplId = rd32(s.data);
            else if (s.type == fourcc("INAM") && s.size >= 4) item = rd32(s.data);
        }
        if (tplId && (tpl & kTplTraits))
            if (const Record* t = esm_.byFormId(pickLeveled(esm_, tplId, r->type))) {
                r = t;
                continue;
            }
        if (!item) break;
        if (LeveledScope::current()) rng_.seed(spawnSeed(baseForm ^ item));
        resolve(item, 1, level, out);
        break;
    }
    return out;
}

std::vector<uint32_t> ItemDb::formList(uint32_t form) const {
    std::vector<uint32_t> out;
    const Record* r = esm_.byFormId(form);
    if (!r || r->type != fourcc("FLST")) return out;
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    if (esm_.subRecords(*r, subs, scratch))
        for (const SubRecord& s : subs)
            if (s.type == fourcc("LNAM") && s.size >= 4) out.push_back(rd32(s.data));
    for (uint32_t f : addedForms(form)) out.push_back(f);
    return out;
}

// ------------------------------------------------------------------ Inventory

int Inventory::add(uint32_t form, int count, float condition) {
    if (count <= 0 || !form) return 0;
    for (InvEntry& e : items_)
        if (e.form == form) {
            e.count += count;
            e.condition = std::max(e.condition, condition);  // el montón vale lo que la mejor
            return count;
        }
    items_.push_back({form, count, false, condition});
    return count;
}

int Inventory::remove(uint32_t form, int count) {
    for (size_t i = 0; i < items_.size(); ++i) {
        InvEntry& e = items_[i];
        if (e.form != form) continue;
        int n = std::min(count, e.count);
        e.count -= n;
        if (e.count <= 0) items_.erase(items_.begin() + long(i));
        return n;
    }
    return 0;
}

int Inventory::count(uint32_t form) const {
    for (const InvEntry& e : items_)
        if (e.form == form) return e.count;
    return 0;
}

bool Inventory::equipped(uint32_t form) const {
    for (const InvEntry& e : items_)
        if (e.form == form) return e.equipped;
    return false;
}

bool Inventory::equip(ItemDb& db, uint32_t form) {
    const ItemInfo* in = db.item(form);
    if (!in || (in->kind != ItemKind::Apparel && in->kind != ItemKind::Weapon)) return false;
    if (!count(form)) add(form, 1);
    for (InvEntry& e : items_) {
        if (e.form == form || !e.equipped) continue;
        const ItemInfo* o = db.item(e.form);
        if (!o) continue;
        if (in->kind == ItemKind::Weapon && o->kind == ItemKind::Weapon) e.equipped = false;
        if (in->kind == ItemKind::Apparel && o->kind == ItemKind::Apparel && (o->slots & in->slots)) e.equipped = false;
    }
    for (InvEntry& e : items_)
        if (e.form == form) e.equipped = true;
    return true;
}

bool Inventory::unequip(ItemDb& db, uint32_t form) {
    (void)db;
    for (InvEntry& e : items_)
        if (e.form == form && e.equipped) {
            e.equipped = false;
            return true;
        }
    return false;
}

void Inventory::autoEquip(ItemDb& db) {
    uint32_t taken = 0;
    bool weapon = false;
    for (InvEntry& e : items_) {
        const ItemInfo* in = db.item(e.form);
        if (!in) continue;
        if (in->kind == ItemKind::Apparel && in->slots && !(in->slots & taken)) {
            taken |= in->slots;
            e.equipped = true;
        } else if (in->kind == ItemKind::Weapon && !weapon) {
            weapon = true;
            e.equipped = true;
        }
    }
}

float Inventory::weight(ItemDb& db) const {
    float w = 0;
    for (const InvEntry& e : items_)
        if (const ItemInfo* in = db.item(e.form)) w += in->weight * float(e.count);
    return w;
}

float Inventory::equippedWeight(ItemDb& db) const {
    float w = 0;
    for (const InvEntry& e : items_)
        if (e.equipped)
            if (const ItemInfo* in = db.item(e.form)) w += in->weight * float(in->thrown ? 1 : e.count);
    return w;
}

std::vector<uint32_t> Inventory::equippedArmor(ItemDb& db) const {
    std::vector<uint32_t> out;
    for (const InvEntry& e : items_)
        if (e.equipped)
            if (const ItemInfo* in = db.item(e.form); in && in->kind == ItemKind::Apparel) out.push_back(e.form);
    return out;
}

uint32_t Inventory::equippedWeapon(ItemDb& db) const {
    for (const InvEntry& e : items_)
        if (e.equipped)
            if (const ItemInfo* in = db.item(e.form); in && in->kind == ItemKind::Weapon) return e.form;
    return 0;
}

float Inventory::condition(uint32_t form) const {
    for (const InvEntry& e : items_)
        if (e.form == form) return e.condition;
    return 1;
}

void Inventory::setCondition(uint32_t form, float c) {
    for (InvEntry& e : items_)
        if (e.form == form) e.condition = std::clamp(c, 0.0f, 1.0f);
}

}  // namespace f3
