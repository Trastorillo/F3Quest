#include "world/char_menus.h"

#include <algorithm>
#include <cstdio>

#include "world/character.h"
#include "world/esm_text.h"
#include "world/load_screens.h"

namespace f3 {
namespace {

// Etiquetas propias del menú (no son textos del juego)
const char* const kTabs[] = {"STATS", "ITEMS", "DATA"};
const char* const kStatSub[] = {"STATUS", "S.P.E.C.I.A.L.", "SKILLS", "PERKS", "GENERAL"};
const char* const kItemSub[] = {"WEAPONS", "APPAREL", "AID", "MISC", "AMMO"};
const char* const kDataSub[] = {"LOCAL MAP", "WORLD MAP", "QUESTS", "NOTES", "RADIO"};
const int kSubCount[3] = {5, 5, 5};

std::string fmt(const char* f, double v) {
    char b[48];
    std::snprintf(b, sizeof(b), f, v);
    return b;
}

std::string str(const std::string& raw) {
    return gameTextToUtf8(reinterpret_cast<const uint8_t*>(raw.data()), raw.size());
}

bool kindInSub(ItemKind k, int sub) {
    switch (sub) {
        case 0: return k == ItemKind::Weapon;
        case 1: return k == ItemKind::Apparel;
        case 2: return k == ItemKind::Aid;
        case 3: return k == ItemKind::Misc || k == ItemKind::Book || k == ItemKind::Key;
        case 4: return k == ItemKind::Ammo;
        default: return false;
    }
}

}  // namespace

void CharacterMenus::itemInfo(const ItemInfo& in, const InvEntry* e, std::vector<std::string>& out) const {
    const bool wear = in.kind == ItemKind::Weapon || in.kind == ItemKind::Apparel;
    if (in.kind == ItemKind::Weapon) out.push_back("DAM " + std::to_string(in.damage));
    if (in.kind == ItemKind::Apparel) out.push_back("DR " + fmt("%.0f", in.dr));
    out.push_back("WG " + fmt("%.1f", in.weight) + "  VAL " +
                  fmt("%.0f", cs_.itemWorth(in.form, e ? e->condition : 1)) +
                  (e && in.health > 0 && wear ? "  CND " + fmt("%.0f", e->condition * 100) + "%" : ""));
    // Lo que hace al usarlo o al llevarlo puesto
    const uint32_t from = in.kind == ItemKind::Aid ? in.form : wear ? cs_.effects().enchantment(in.form) : 0;
    if (const EffectSource* src = from ? cs_.effects().source(from) : nullptr) {
        std::string line;
        for (const Effect& ef : src->effects)
            if (ef.av >= 0 && (ef.kind == EffectKind::Value || ef.kind == EffectKind::Stimpak) &&
                (ef.conditions.empty() || !cs_.query || cs_.query->conditions(ef.conditions, CharacterSystem::kPlayerRef, 0)))
                line += (line.empty() ? "" : ", ") + cs_.statsDb().name(ef.av) + (ef.detrimental ? " -" : " +") +
                        fmt("%.0f", ef.magnitude) + (ef.duration > 0 ? " (" + std::to_string(ef.duration) + " s)" : "");
        if (!line.empty()) out.push_back(line);
    }
    if (in.bookSkill >= 0) out.push_back("TEACHES " + cs_.statsDb().name(in.bookSkill) + " +1");
}

void CharacterMenus::openPipBoy() {
    kind_ = kPipBoy;
    item_ = 0;
    sel_ = 0;
    reading_ = false;
    travel_ = 0;
    cursor_ = free_ = snap_ = keyring_ = air_ = false;
    limb_ = -1;
    scroll_ = 0;
    local_.reset();
    touch();
}

void CharacterMenus::openSpecial(int totalPoints) {
    kind_ = kSpecial;
    specialTotal_ = totalPoints;
    for (int i = 0; i < 7; ++i) special_[i] = int(cs_.player().base(av::Strength + i)), specialLow_[i] = 1, specialMore_[i] = 0;
    sel_ = 0;
    touch();
}

void CharacterMenus::addSpecial(int points) {
    openSpecial(0);
    int room = 0;
    for (int i = 0; i < 7; ++i) {
        specialLow_[i] = special_[i];
        specialMore_[i] = int(cs_.player().scripted(av::Strength + i));
        specialTotal_ += special_[i];
        room += std::max(0, 10 - special_[i] - specialMore_[i]);
    }
    specialTotal_ += std::min(points, room);
}

void CharacterMenus::addTags(int count) {
    const int had = int(cs_.player().tags().size());
    int all = 0;
    for (int a = av::Barter; a <= av::Unarmed; ++a) all += av::usedSkill(a);
    openTags(std::min(all, had + count), true);
    tagKept_ = tagPick_.size();
}

void CharacterMenus::openTags(int count, bool keepCurrent) {
    kind_ = kTags;
    tagCount_ = count;
    tagPick_.clear();
    tagKept_ = 0;
    if (keepCurrent)
        for (int t : cs_.player().tags())
            if (int(tagPick_.size()) < count) tagPick_.push_back(t);
    sel_ = 0;
    touch();
}

void CharacterMenus::openContainer(uint32_t ref) {
    kind_ = kContainer;
    container_ = ref;
    side_ = 0;
    sel_ = 0;
    touch();
}

void CharacterMenus::close() {
    kind_ = kNone;
    item_ = 0;
    touch();
}

void CharacterMenus::tick(float dt) {
    if (kind_ != kPipBoy || tab_ != 2) return;
    WorldServices* w = cs_.query ? cs_.query->services() : nullptr;
    if (!w) return;
    if (const uint32_t now = w->notePlaying(); now != playing_) playing_ = now, touch();
    if (subtab_[2] != kSubRadio || (!w->station() && !airOn())) return;
    // El juego corre la onda un décimo de su ancho en cada paso y cada 750 ms elige una de sus tres imágenes. Aquí los
    // pasos van más espaciados: cada uno repinta la página entera
    waveTimer_ += dt, waveSwap_ += dt;
    if (waveTimer_ < 0.12f) return;
    waveTimer_ = 0;
    ++waveStep_;
    if (waveSwap_ >= 0.75f) waveSwap_ = 0, waveImage_ = int(cs_.random() * 3) % 3;
    touch();
}

void CharacterMenus::friendsChanged() {
    if (kind_ != kPipBoy || tab_ != 2 || (subtab_[2] != kSubLocal && subtab_[2] != kSubMap && subtab_[2] != kSubRadio)) return;
    clampSelection();
    touch();
}

void CharacterMenus::airChanged() {
    if (kind_ != kPipBoy || tab_ != 2 || subtab_[2] != kSubRadio) return;
    pickAir();
    clampSelection();
    touch();
}

bool CharacterMenus::mapHeading(float& yaw) const {
    float at[3];
    if (kind_ != kPipBoy || tab_ != 2 || (subtab_[2] != kSubLocal && subtab_[2] != kSubMap) || !world()) return false;
    world()->playerOnMap(at, yaw);
    return true;
}

void CharacterMenus::pauseChanged() {
    if (kind_ != kPause) return;
    clampSelection();
    touch();
}

void CharacterMenus::publicChanged() {
    if (kind_ != kPause || !public_) return;
    clampSelection();
    touch();
}

void CharacterMenus::boxChanged(uint32_t ref) {
    if (!(kind_ == kContainer && container_ == ref) && !(kind_ == kBarter && (container_ == ref || cs_.stockOf(container_) == ref))) return;
    clampSelection();
    touch();
}

int CharacterMenus::selectableCount() const {
    MenuScreen s;
    std::vector<Row> rows;
    build(s, &rows);
    return int(rows.size());
}

void CharacterMenus::clampSelection() {
    int n = selectableCount();
    if (sel_ >= n) sel_ = n - 1;
    if (sel_ < 0) sel_ = 0;
}

void CharacterMenus::input(MenuInput in) {
    if (kind_ == kNone) return;
    MenuScreen s;
    std::vector<Row> rows;
    build(s, &rows);
    const Row* row = sel_ >= 0 && sel_ < int(rows.size()) ? &rows[size_t(sel_)] : nullptr;
    touch();
    if (in == MenuInput::Map && kind_ == kPipBoy) {
        const bool there = mapShown() && subtab_[2] == kSubMap;
        const int zoom = zoom_;
        openMap();
        if (there) subtab_[2] = kSubLocal;
        zoom_ = zoom;
        return;
    }
    if (in == MenuInput::Map) in = MenuInput::NextTab;  // en los demás, al otro lado
    if (item_ && (in == MenuInput::NextTab || in == MenuInput::PrevTab)) item_ = 0, sel_ = itemSel_;
    if (kind_ == kPipBoy && !item_ && inputPipBoy(in, row)) return;
    if (in == MenuInput::Up) { if (sel_ > 0) --sel_; return; }
    if (in == MenuInput::Down) { if (sel_ + 1 < int(rows.size())) ++sel_; return; }
    if (inputPlayer(in, row)) return;

    if (kind_ == kPipBoy) {
        int nsub = kSubCount[tab_];
        if (in == MenuInput::NextTab || in == MenuInput::PrevTab) {
            keyring_ = air_ = false;
            tab_ = (tab_ + (in == MenuInput::NextTab ? 1 : 2)) % 3;
            sel_ = 0;
        } else if (in == MenuInput::Right || in == MenuInput::Left) {
            keyring_ = air_ = false;
            subtab_[tab_] = (subtab_[tab_] + (in == MenuInput::Right ? 1 : nsub - 1)) % nsub;
            sel_ = 0;
        } else if (in == MenuInput::Accept && row && row->kind == kRowItem) {
            cs_.useItem(row->id);
        } else if (in == MenuInput::Accept && row && row->kind == kRowQuest) {
            if (!questFinished(row->id)) activeQuest_ = row->id;  // la que se sigue en el mapa
        } else if (in == MenuInput::Accept && row && row->kind == kRowNote && cs_.notePlayable(row->id)) {
            // Suena sin salir de la página, y otra vez A la para. Si se cierra el Pip-Boy, sigue sonando
            WorldServices* w = cs_.query ? cs_.query->services() : nullptr;
            cs_.markRead(row->id);
            if (w && w->notePlaying() == row->id) w->stopNote();
            else cs_.playNote(row->id);
        } else if (in == MenuInput::Back) {
            cs_.closeMenu();
            return;
        }
        clampSelection();
        return;
    }

    if (kind_ == kSpecial) {
        int sum = 0;
        for (int v : special_) sum += v;
        if (row && row->kind == kRowSpecial && (in == MenuInput::Left || in == MenuInput::Right)) {
            int& v = special_[row->index];
            if (in == MenuInput::Left && v > specialLow_[row->index]) --v;
            if (in == MenuInput::Right && v + specialMore_[row->index] < 10 && sum < specialTotal_) ++v;
        } else if (in == MenuInput::Accept && row && row->kind == kRowDone && sum == specialTotal_) {
            cs_.setSpecial(special_);
            cs_.closeMenu();
        }
        return;
    }

    if (kind_ == kTags) {
        if (in == MenuInput::Accept && row && row->kind == kRowSkill) {
            auto it = std::find(tagPick_.begin(), tagPick_.end(), row->index);
            if (it != tagPick_.end()) {
                if (size_t(it - tagPick_.begin()) >= tagKept_) tagPick_.erase(it);
            }
            else if (int(tagPick_.size()) < tagCount_) tagPick_.push_back(row->index);
        } else if (in == MenuInput::Accept && row && row->kind == kRowDone && int(tagPick_.size()) == tagCount_) {
            cs_.setTags(std::set<int>(tagPick_.begin(), tagPick_.end()));
            cs_.closeMenu();
        }
        return;
    }

    if (kind_ == kContainer) {
        if (in == MenuInput::Left || in == MenuInput::Right || in == MenuInput::NextTab || in == MenuInput::PrevTab) {
            side_ = 1 - side_;
            sel_ = 0;
        } else if (in == MenuInput::Accept && row && row->kind == kRowItem) {
            cs_.transfer(container_, row->id, -1, side_ == 0);
        } else if (in == MenuInput::Accept && row && row->kind == kRowTakeAll) {
            std::vector<InvEntry> all = cs_.inventory(container_).items();
            for (const InvEntry& e : all) cs_.transfer(container_, e.form, -1, true);
        } else if (in == MenuInput::Back) {
            cs_.closeMenu();
            return;
        }
        clampSelection();
    }
}

MenuScreen CharacterMenus::screen() const {
    MenuScreen s;
    std::vector<Row> rows;
    build(s, &rows);
    // Marcar la línea seleccionada: la sel_-ésima seleccionable
    int k = 0;
    for (size_t i = 0; i < s.lines.size(); ++i)
        if (s.lines[i].selectable) {
            if (k == sel_) s.selected = int(i);
            ++k;
        }
    s.pointing = pointing_, s.scroll = dragged_;
    return s;
}

void CharacterMenus::build(MenuScreen& s, std::vector<Row>* rows) const {
    if (buildPlayer(s, rows)) return;
    switch (kind_) {
        case kPipBoy: buildPipBoy(s, rows); break;
        case kSpecial: buildSpecial(s, rows); break;
        case kTags: buildTags(s, rows); break;
        case kContainer: buildContainer(s, rows); break;
        default: break;
    }
}

// Una línea seleccionable con lo que representa; con sel: las líneas de información son de ella
#define ADD_ROW(line, rowv)                     \
    do {                                        \
        s.lines.push_back(line);                \
        if (rows) rows->push_back(rowv);        \
    } while (0)

void CharacterMenus::buildSpecial(MenuScreen& s, std::vector<Row>* rows) const {
    StatsDb& db = cs_.statsDb();
    s.title = "S.P.E.C.I.A.L.";
    int sum = 0;
    for (int v : special_) sum += v;
    for (int i = 0; i < 7; ++i) {
        MenuLine l;
        l.text = db.name(av::Strength + i);
        l.value = "< " + std::to_string(special_[i] + specialMore_[i]) + " >";
        ADD_ROW(l, (Row{kRowSpecial, 0, i}));
    }
    MenuLine done;
    done.text = "DONE";
    done.dim = sum != specialTotal_;
    ADD_ROW(done, (Row{kRowDone, 0, 0}));
    if (sel_ >= 0 && sel_ < 7) {
        std::string d = db.description(av::Strength + sel_);
        if (!d.empty()) s.info.push_back(d);
    }
    s.footer = "POINTS: " + std::to_string(specialTotal_ - sum) + "  STICK: CHANGE  A: DONE";
}

void CharacterMenus::buildTags(MenuScreen& s, std::vector<Row>* rows) const {
    StatsDb& db = cs_.statsDb();
    ActorStats& p = cs_.player();
    s.title = "TAG SKILLS";
    double bonus = db.gmst("fAVDTagSkillBonus", 15);
    int selSkill = -1, k = 0;
    for (int a = av::Barter; a <= av::Unarmed; ++a) {
        if (!av::usedSkill(a)) continue;
        bool picked = std::find(tagPick_.begin(), tagPick_.end(), a) != tagPick_.end();
        // Valor como quedaría: sin la bonificación de ahora, más la de si queda elegida
        double v = p.base(a) - (p.tagged(a) ? bonus : 0) + (picked ? bonus : 0);
        MenuLine l;
        l.text = db.name(a);
        l.value = std::to_string(int(v));
        l.mark = picked;
        if (k++ == sel_) selSkill = a;
        ADD_ROW(l, (Row{kRowSkill, 0, a}));
    }
    MenuLine done;
    done.text = "DONE";
    done.dim = int(tagPick_.size()) != tagCount_;
    ADD_ROW(done, (Row{kRowDone, 0, 0}));
    if (selSkill >= 0) {
        std::string d = db.description(selSkill);
        if (!d.empty()) s.info.push_back(d);
    }
    s.footer = "TAGGED " + std::to_string(tagPick_.size()) + "/" + std::to_string(tagCount_) + "   A: TAG";
}

void CharacterMenus::buildContainer(MenuScreen& s, std::vector<Row>* rows) const {
    // Del bolsillo de alguien vivo (agachado) o de algo con dueño: es robar (character_crime.cpp)
    const bool pocket = cs_.pickpocketing(container_);
    const bool owned = !pocket && cs_.crimeOwnerOf(container_) != 0;
    s.title = cs_.formName(cs_.baseOf(container_));
    s.tabs = {pocket ? "THEIR POCKETS" : owned ? "CONTAINER (OWNED)" : "CONTAINER", "YOUR ITEMS"};
    s.tab = side_;
    Inventory& inv = side_ == 0 ? cs_.inventory(container_) : cs_.playerInventory();
    const bool any = std::any_of(inv.items().begin(), inv.items().end(), [&](const InvEntry& e) {
        const ItemInfo* in = cs_.items().item(e.form);
        return in && in->lootable();
    });
    if (side_ == 0 && any && !pocket) {
        MenuLine l;
        l.text = owned ? "STEAL ALL" : "TAKE ALL";
        ADD_ROW(l, (Row{kRowTakeAll, 0, 0}));
    }
    int k = side_ == 0 && any && !pocket ? 1 : 0;
    for (const InvEntry& e : inv.items()) {
        const ItemInfo* in = cs_.items().item(e.form);
        if (!in || !in->lootable() || (!in->playable && side_ == 1)) continue;
        MenuLine l;
        l.text = in->name + (e.count > 1 ? " (" + std::to_string(e.count) + ")" : "");
        l.mark = e.equipped;
        if (pocket && !(side_ == 0 && e.equipped)) l.value = std::to_string(cs_.pickpocketChance(container_, e.form, 1)) + "%";
        if (k++ == sel_) itemInfo(*in, &e, s.info);
        ADD_ROW(l, (Row{kRowItem, e.form, 0}));
    }
    if (s.lines.empty()) s.lines.push_back({"(EMPTY)", "", false});
    s.footer = pocket ? "A: STEAL (RISKY)   B: EXIT"
               : owned ? "A: STEAL  STICK: SIDE  B: EXIT"
                       : "A: MOVE  STICK: SIDE  B: EXIT";
}

void CharacterMenus::buildPipBoy(MenuScreen& s, std::vector<Row>* rows) const {
    StatsDb& db = cs_.statsDb();
    ActorStats& p = cs_.player();
    for (const char* t : kTabs) s.tabs.push_back(t);
    s.tab = tab_;
    int sub = subtab_[tab_];
    const char* const* names = tab_ == 0 ? kStatSub : tab_ == 1 ? kItemSub : kDataSub;
    for (int i = 0; i < kSubCount[tab_]; ++i) s.subtabs.push_back(names[i]);
    s.subtab = sub;
    s.footer = tab_ == 1 ? "A: USE  Y: MORE  TRIGGERS: TAB" : "TRIGGERS: TAB  X: MAP  A: USE";
    if (buildPages(s, rows)) return;

    if (tab_ == 0 && sub == kSubGeneral) {
        buildGeneral(s, rows);
        return;
    }
    if (tab_ == 0 && sub == kSubStatus) {
        // Como en el juego: salud y partes del cuerpo, radiación, y lo que afecta al jugador
        auto info = [&](const std::string& t, const std::string& v) { s.lines.push_back({t, v, false}); };
        const char* const kWhat[3] = {"CND", "RAD", "EFF"};
        for (int i = 0; i < 3; ++i) ADD_ROW((MenuLine{kWhat[i], ""}), (Row{kRowCondition, 0, i}));
        info("LEVEL", std::to_string(p.level()));
        if (sel_ == 1) {
            info(db.name(av::RadiationRads), fmt("%.0f", p.get(av::RadiationRads)));
            info(db.name(av::RadResist), fmt("%.0f", cs_.getAV(CharacterSystem::kPlayerRef, av::RadResist)));
        } else if (sel_ == 2) {
            for (const auto& [name, what] : cs_.effectList()) info(name, what);
        } else {
            info(db.name(av::Health), fmt("%.0f", p.get(av::Health)) + "/" + fmt("%.0f", p.permanent(av::Health)));
            info(db.name(av::ActionPoints), fmt("%.0f", p.get(av::ActionPoints)) + "/" + fmt("%.0f", p.permanent(av::ActionPoints)));
            info(db.name(av::XP), fmt("%.0f", p.base(av::XP)) + "/" + fmt("%.0f", p.xpForLevel(p.level() + 1)));
            for (int a = av::PerceptionCondition; a <= av::RightMobilityCondition; ++a)
                info((a - av::PerceptionCondition == limb_ ? "> " : "") + db.name(a), fmt("%.0f", p.get(a)));
        }
        s.footer = limb_ >= 0 ? "STICK: LIMB  A: HEAL  B: BACK"
                   : sel_ == 1 ? "A: RADAWAY   Y: RAD-X" : sel_ == 0 ? "A: STIMPAK   Y: HEAL A LIMB" : "TRIGGERS: TAB   X: MAP";
        return;
    }
    if (tab_ == 0 && sub == kSubSpecial) {
        for (int i = 0; i < 7; ++i) {
            MenuLine l{db.name(av::Strength + i), fmt("%.0f", p.get(av::Strength + i))};
            if (i == sel_) {
                std::string d = db.description(av::Strength + i);
                if (!d.empty()) s.info.push_back(d);
            }
            ADD_ROW(l, (Row{kRowSpecial, 0, i}));
        }
        return;
    }
    if (tab_ == 0 && sub == kSubSkills) {
        int k = 0;
        for (int a = av::Barter; a <= av::Unarmed; ++a) {
            if (!av::usedSkill(a)) continue;
            MenuLine l{db.name(a), fmt("%.0f", p.get(a))};
            l.mark = p.tagged(a);
            if (k++ == sel_) {
                std::string d = db.description(a);
                if (!d.empty()) s.info.push_back(d);
            }
            ADD_ROW(l, (Row{kRowSkill, 0, a}));
        }
        return;
    }
    if (tab_ == 1) {
        int k = 0, keys = 0;
        for (const InvEntry& e : cs_.playerInventory().items()) {
            const ItemInfo* in = cs_.items().item(e.form);
            if (!in || !in->playable || !kindInSub(in->kind, sub)) continue;
            // Las llaves van juntas en el llavero
            if (in->kind == ItemKind::Key) ++keys;
            if ((in->kind == ItemKind::Key) != keyring_) continue;
            MenuLine l;
            l.text = in->name + (e.count > 1 ? " (" + std::to_string(e.count) + ")" : "");
            l.mark = e.equipped;
            if (k++ == sel_) itemInfo(*in, &e, s.info);
            ADD_ROW(l, (Row{kRowItem, e.form, 0}));
        }
        if (keys && !keyring_) ADD_ROW((MenuLine{"Keyring (" + std::to_string(keys) + ")", ""}), (Row{kRowKeyring, 0, 0}));
        if (keyring_) s.footer = "B: CLOSE KEYRING";
        if (s.lines.empty()) s.lines.push_back({"(NOTHING)", "", false});
        return;
    }
    if (tab_ == 2 && sub == kSubQuests) {
        // Misiones con algún objetivo a la vista: primero la activa, luego las que tienen algo por hacer y al final,
        // apagadas, las acabadas. De la elegida, sus objetivos y a qué distancia están los pendientes.
        const QuestDb* qdb = cs_.questDb();
        const auto* shown = cs_.objectivesShown();
        if (!qdb || !shown) {
            s.lines.push_back({"(NO QUESTS)", "", false});
            return;
        }
        const uint32_t active = activeQuest();
        std::vector<uint32_t> open, finished;
        for (uint32_t q : questOrder())
            (questFinished(q) ? finished : open).push_back(q);
        std::stable_partition(open.begin(), open.end(), [&](uint32_t q) { return q == active; });
        int k = 0;
        auto add = [&](uint32_t q, bool dim) {
            const Quest& quest = qdb->quests.at(q);
            MenuLine l;
            l.text = quest.name.empty() ? quest.edid : str(quest.name);
            l.dim = dim;
            l.mark = q == active;
            if (k++ == sel_) questInfo(q, s.info);
            ADD_ROW(l, (Row{kRowQuest, q, 0}));
        };
        for (uint32_t q : open) add(q, false);
        if (!finished.empty()) s.lines.push_back({"-- COMPLETED --", "", false, false, true});
        for (uint32_t q : finished) add(q, true);
        if (s.lines.empty()) s.lines.push_back({"(NO QUESTS)", "", false});
        s.footer = "A: MAKE ACTIVE   Y: ON MAP";
        return;
    }
    if (tab_ == 2 && sub == kSubNotes) {
        int k = 0;
        WorldServices* w = cs_.query ? cs_.query->services() : nullptr;
        const uint32_t quest = notesActive_ ? activeQuest() : 0, playing = w ? w->notePlaying() : 0;
        for (uint32_t n : cs_.noteList()) {
            if (notesActive_) {
                const ItemInfo* in = cs_.items().item(n);
                if (!in || std::find(in->noteQuests.begin(), in->noteQuests.end(), quest) == in->noteQuests.end()) continue;
            }
            MenuLine l;
            l.mark = n == playing;
            l.dim = cs_.noteRead(n);
            l.text = cs_.formName(n);
            if (cs_.notePlayable(n)) {
                l.value = "AUDIO";
                if (k == sel_) s.info.push_back("Holotape. A: Play Audio.");
            }
            if (k++ == sel_)
                if (const ItemInfo* in = cs_.items().item(n); in && !in->text.empty()) s.info.push_back(in->text);
            ADD_ROW(l, (Row{kRowNote, n, 0}));
        }
        if (s.lines.empty()) s.lines.push_back({notesActive_ ? "(NONE FOR THE ACTIVE QUEST)" : "(NO NOTES)", "", false});
        s.footer = notesActive_ ? "A: READ   Y: ALL NOTES" : "A: READ   Y: ACTIVE NOTES";
        return;
    }
}

// ---------------------------------------------------------------- misiones

std::vector<uint32_t> CharacterMenus::questOrder() const {
    std::vector<uint32_t> out;
    const QuestDb* qdb = cs_.questDb();
    const auto* shown = cs_.objectivesShown();
    if (!qdb || !shown) return out;
    for (const auto& [q, idx] : *shown)
        if (qdb->quests.count(q) && std::find(out.begin(), out.end(), q) == out.end()) out.push_back(q);
    // Orden de llegada: las que ya se conocían, y detrás las nuevas. Como en el juego, una misión nueva pasa a ser la
    // activa (salvo la primera vez que se miran, al cargar una partida)
    const bool first = questSeen_.empty();
    questSeen_.erase(std::remove_if(questSeen_.begin(), questSeen_.end(),
                                    [&](uint32_t q) { return std::find(out.begin(), out.end(), q) == out.end(); }),
                     questSeen_.end());
    for (uint32_t q : out)
        if (std::find(questSeen_.begin(), questSeen_.end(), q) == questSeen_.end()) {
            questSeen_.push_back(q);
            if (!first) activeQuest_ = q;
        }
    return questSeen_;
}

bool CharacterMenus::questFinished(uint32_t q) const {
    const auto* shown = cs_.objectivesShown();
    const auto* done = cs_.objectivesDone();
    if (!shown) return false;
    if (cs_.query && cs_.query->questCompleted(q)) return true;  // también la que ha fallado con algo por hacer
    for (const auto& k : *shown)
        if (k.first == q && !(done && done->count(k))) return false;
    return true;
}

uint32_t CharacterMenus::activeQuest() const {
    std::vector<uint32_t> all = questOrder();
    if (activeQuest_ && std::find(all.begin(), all.end(), activeQuest_) != all.end() && !questFinished(activeQuest_))
        return activeQuest_;
    // Sin elegir (o acabada): la última que tiene algo por hacer
    for (auto it = all.rbegin(); it != all.rend(); ++it)
        if (!questFinished(*it)) return *it;
    return 0;
}

std::vector<std::pair<std::string, std::array<float, 3>>> CharacterMenus::questMarkers() const {
    std::vector<std::pair<std::string, std::array<float, 3>>> out;
    const uint32_t q = activeQuest();
    const QuestDb* qdb = cs_.questDb();
    const auto* shown = cs_.objectivesShown();
    const auto* done = cs_.objectivesDone();
    if (!q || !qdb || !shown || !cs_.query) return out;
    auto qi = qdb->quests.find(q);
    if (qi == qdb->quests.end()) return out;
    for (const QuestObjective& o : qi->second.objectives) {
        const std::pair<uint32_t, uint32_t> key{q, uint32_t(o.index)};
        if (!shown->count(key) || (done && done->count(key))) continue;
        for (const QuestTarget& t : o.targets) {
            // Como el juego: de los destinos del objetivo, los que cumplen sus condiciones
            if (!t.conditions.empty() && !cs_.query->conditions(t.conditions, t.ref, 0)) continue;
            std::array<float, 3> p{};
            if (!cs_.query->refPos(t.ref, p.data())) continue;
            out.push_back({str(o.text), p});
        }
    }
    return out;
}

void CharacterMenus::questInfo(uint32_t q, std::vector<std::string>& out) const {
    const QuestDb* qdb = cs_.questDb();
    const auto* shown = cs_.objectivesShown();
    const auto* done = cs_.objectivesDone();
    auto qi = qdb->quests.find(q);
    if (qi == qdb->quests.end()) return;
    float me[3] = {0, 0, 0};
    const bool haveMe = cs_.query && cs_.query->refPos(CharacterSystem::kPlayerRef, me);
    for (const QuestObjective& o : qi->second.objectives) {
        const std::pair<uint32_t, uint32_t> key{q, uint32_t(o.index)};
        if (!shown->count(key)) continue;
        const bool ok = done && done->count(key);
        std::string line = std::string(ok ? "[X] " : "[ ] ") + str(o.text);
        // Distancia al destino más cercano (si está en el mismo sitio que el jugador)
        if (!ok && haveMe)
            for (const QuestTarget& t : o.targets) {
                float p[3];
                if (!cs_.query->refPos(t.ref, p) || cs_.query->refCell(t.ref) != cs_.query->playerCell()) continue;
                const float d = std::hypot(p[0] - me[0], p[1] - me[1]) / 70;  // 70 unidades ~ 1 m
                line += " (" + std::to_string(int(d + 0.5f)) + " m)";
                break;
            }
        out.push_back(line);
    }
}

// Los contadores de la partida (ModPCMiscStat y los del motor), por su número
std::vector<std::pair<std::string, double>> CharacterMenus::counters() const {
    std::vector<std::pair<std::string, double>> out;
    int finished = 0;
    for (uint32_t q : questOrder()) finished += questFinished(q);
    out.push_back({"Quests Completed", std::max(double(finished), cs_.miscStat(0))});
    static const char* const kCounters[] = {
        "Locations Discovered", "People Killed", "Creatures Killed", "Locks Picked", "Computers Hacked",
        "Stimpaks Taken", "Rad-X Taken", "RadAway Taken", "Chems Taken", "Times Addicted", "Mines Disarmed",
        "Speech Successes", "Pockets Picked", "Pants Exploded", "Books Read", "Bobbleheads Found",
        "Weapons Created", "People Mezzed", "Captives Rescued", "Sandman Kills", "Paralyzing Punches",
        "Robots Disabled", "Contracts Completed", "Corpses Eaten", "Mysterious Stranger Visits"};
    int i = 1;
    for (const char* t : kCounters) out.push_back({t, cs_.miscStat(i++)});
    if (cs_.origamiFound()) out.push_back({"Origami Figures Found", double(cs_.origamiFound())});  // no es del original: solo si hay
    return out;
}

void CharacterMenus::buildGeneral(MenuScreen& s, std::vector<Row>* rows) const {
    for (const auto& [t, v] : counters()) ADD_ROW((MenuLine{t, fmt("%.0f", v)}), (Row{kRowInfo, 0, 0}));
}

LoadPlayer CharacterMenus::loadPlayer() const {
    LoadPlayer out;
    const ActorStats& p = cs_.player();
    const double from = p.xpForLevel(p.level()), to = p.xpForLevel(p.level() + 1);
    out.level = p.level();
    // En el nivel máximo, a cero
    if (p.level() < p.maxLevel() && to > from) out.progress = float((p.base(av::XP) - from) / (to - from));
    out.counters = counters();
    const uint32_t q = activeQuest();
    const QuestDb* qdb = cs_.questDb();
    const auto *shown = cs_.objectivesShown(), *done = cs_.objectivesDone();
    if (!q || !qdb || !shown) return out;
    if (auto qi = qdb->quests.find(q); qi != qdb->quests.end())
        for (const QuestObjective& o : qi->second.objectives) {
            const std::pair<uint32_t, uint32_t> key{q, uint32_t(o.index)};
            if (shown->count(key) && !(done && done->count(key))) {
                out.objective = o.text;
                break;
            }
        }
    return out;
}

}  // namespace f3
