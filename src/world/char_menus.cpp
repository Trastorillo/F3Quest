#include "world/char_menus.h"

#include <algorithm>
#include <cstdio>

#include "world/character.h"
#include "world/esm_text.h"

namespace f3 {
namespace {

// Etiquetas propias del menú (no son textos del juego)
const char* const kTabs[] = {"ESTADO", "OBJETOS", "DATOS"};
const char* const kStatSub[] = {"ESTADO", "EFECTOS", "S.P.E.C.I.A.L.", "HABILIDADES", "VENTAJAS", "GENERAL"};
const char* const kItemSub[] = {"ARMAS", "ROPA", "AYUDA", "VARIOS", "MUNICION"};
const char* const kDataSub[] = {"MISIONES", "MAPA", "NOTAS", "RADIO", "PARTIDA"};
const int kSubCount[3] = {6, 5, 5};

std::string fmt(const char* f, double v) {
    char b[48];
    std::snprintf(b, sizeof(b), f, v);
    return b;
}

std::string str(const std::string& raw) {
    return cp1252ToUtf8(reinterpret_cast<const uint8_t*>(raw.data()), raw.size());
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
    if (in.kind == ItemKind::Weapon) out.push_back("DAÑO " + std::to_string(in.damage));
    if (in.kind == ItemKind::Apparel) out.push_back("RD " + fmt("%.0f", in.dr));
    out.push_back("PESO " + fmt("%.1f", in.weight) + "  VALOR " +
                  fmt("%.0f", cs_.itemWorth(in.form, e ? e->condition : 1)) +
                  (e && in.health > 0 && wear ? "  ESTADO " + fmt("%.0f", e->condition * 100) + "%" : ""));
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
    if (in.bookSkill >= 0) out.push_back("ENSEÑA " + cs_.statsDb().name(in.bookSkill) + " +1");
}

void CharacterMenus::openPipBoy() {
    kind_ = kPipBoy;
    item_ = 0;
    sel_ = 0;
    touch();
}

void CharacterMenus::openSpecial(int totalPoints) {
    kind_ = kSpecial;
    specialTotal_ = totalPoints;
    for (int i = 0; i < 7; ++i) special_[i] = int(cs_.player().base(av::Strength + i));
    sel_ = 0;
    touch();
}

void CharacterMenus::openTags(int count, bool keepCurrent) {
    kind_ = kTags;
    tagCount_ = count;
    tagPick_.clear();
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
    if (in == MenuInput::Up) { if (sel_ > 0) --sel_; return; }
    if (in == MenuInput::Down) { if (sel_ + 1 < int(rows.size())) ++sel_; return; }
    if (inputPlayer(in, row)) return;

    if (kind_ == kPipBoy) {
        int nsub = kSubCount[tab_];
        if (in == MenuInput::NextTab || in == MenuInput::PrevTab) {
            tab_ = (tab_ + (in == MenuInput::NextTab ? 1 : 2)) % 3;
            sel_ = 0;
        } else if (in == MenuInput::Right || in == MenuInput::Left) {
            subtab_[tab_] = (subtab_[tab_] + (in == MenuInput::Right ? 1 : nsub - 1)) % nsub;
            sel_ = 0;
        } else if (in == MenuInput::Accept && row && row->kind == kRowItem) {
            cs_.useItem(row->id);
        } else if (in == MenuInput::Accept && row && row->kind == kRowQuest) {
            activeQuest_ = row->id;  // la que se sigue en el mapa
        } else if (in == MenuInput::Accept && row && row->kind == kRowNote && cs_.notePlayable(row->id)) {
            const uint32_t note = row->id;  // la holocinta se oye con el Pip-Boy cerrado
            cs_.closeMenu();
            cs_.playNote(note);
            return;
        } else if (in == MenuInput::Accept && row && row->kind == kRowSave && cs_.saves.save) {
            cs_.closeMenu();
            cs_.saves.save("");
            return;
        } else if (in == MenuInput::Accept && row && row->kind == kRowLoad && cs_.saves.load && cs_.saves.list) {
            auto all = cs_.saves.list();
            if (size_t(row->index) >= all.size()) return;
            cs_.closeMenu();
            cs_.saves.load(all[size_t(row->index)].first);
            return;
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
            if (in == MenuInput::Left && v > 1) --v;
            if (in == MenuInput::Right && v < 10 && sum < specialTotal_) ++v;
        } else if (in == MenuInput::Accept && row && row->kind == kRowDone && sum == specialTotal_) {
            cs_.setSpecial(special_);
            cs_.closeMenu();
        }
        return;
    }

    if (kind_ == kTags) {
        if (in == MenuInput::Accept && row && row->kind == kRowSkill) {
            auto it = std::find(tagPick_.begin(), tagPick_.end(), row->index);
            if (it != tagPick_.end()) tagPick_.erase(it);
            else if (int(tagPick_.size()) < tagCount_) tagPick_.push_back(row->index);
        } else if (in == MenuInput::Accept && row && row->kind == kRowDone && int(tagPick_.size()) == tagCount_) {
            cs_.setTags(std::set<int>(tagPick_.begin(), tagPick_.end()));
            cs_.closeMenu();
        }
        return;
    }

    if (kind_ == kContainer) {
        if (in == MenuInput::Left || in == MenuInput::Right || in == MenuInput::NextTab) {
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
        l.value = "< " + std::to_string(special_[i]) + " >";
        ADD_ROW(l, (Row{kRowSpecial, 0, i}));
    }
    MenuLine done;
    done.text = "LISTO";
    done.dim = sum != specialTotal_;
    ADD_ROW(done, (Row{kRowDone, 0, 0}));
    if (sel_ >= 0 && sel_ < 7) {
        std::string d = db.description(av::Strength + sel_);
        if (!d.empty()) s.info.push_back(d);
    }
    s.footer = "PUNTOS: " + std::to_string(specialTotal_ - sum) + "   STICK: CAMBIAR   A: LISTO";
}

void CharacterMenus::buildTags(MenuScreen& s, std::vector<Row>* rows) const {
    StatsDb& db = cs_.statsDb();
    ActorStats& p = cs_.player();
    s.title = "HABILIDADES DESTACADAS";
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
    done.text = "LISTO";
    done.dim = int(tagPick_.size()) != tagCount_;
    ADD_ROW(done, (Row{kRowDone, 0, 0}));
    if (selSkill >= 0) {
        std::string d = db.description(selSkill);
        if (!d.empty()) s.info.push_back(d);
    }
    s.footer = "ELEGIDAS " + std::to_string(tagPick_.size()) + "/" + std::to_string(tagCount_) + "   A: MARCAR";
}

void CharacterMenus::buildContainer(MenuScreen& s, std::vector<Row>* rows) const {
    // Del bolsillo de alguien vivo (agachado) o de algo con dueño: es robar (character_crime.cpp)
    const bool pocket = cs_.pickpocketing(container_);
    const bool owned = !pocket && cs_.crimeOwnerOf(container_) != 0;
    s.title = cs_.formName(cs_.baseOf(container_));
    s.tabs = {pocket ? "SUS BOLSILLOS" : owned ? "CONTENEDOR (AJENO)" : "CONTENEDOR", "TU INVENTARIO"};
    s.tab = side_;
    Inventory& inv = side_ == 0 ? cs_.inventory(container_) : cs_.playerInventory();
    if (side_ == 0 && !inv.items().empty() && !pocket) {
        MenuLine l;
        l.text = owned ? "ROBARLO TODO" : "COGERLO TODO";
        ADD_ROW(l, (Row{kRowTakeAll, 0, 0}));
    }
    int k = side_ == 0 && !inv.items().empty() && !pocket ? 1 : 0;
    for (const InvEntry& e : inv.items()) {
        const ItemInfo* in = cs_.items().item(e.form);
        if (!in || (!in->playable && side_ == 1)) continue;
        MenuLine l;
        l.text = in->name + (e.count > 1 ? " (" + std::to_string(e.count) + ")" : "");
        l.mark = e.equipped;
        if (pocket && !(side_ == 0 && e.equipped)) l.value = std::to_string(cs_.pickpocketChance(container_, e.form, 1)) + "%";
        if (k++ == sel_) itemInfo(*in, &e, s.info);
        ADD_ROW(l, (Row{kRowItem, e.form, 0}));
    }
    if (s.lines.empty()) s.lines.push_back({"(VACIO)", "", false});
    s.footer = pocket ? "A: ROBAR (SI TE PILLA, ATACA)   B: CERRAR"
               : owned ? "A: ROBAR   STICK: LADO   B: CERRAR"
                       : "A: PASAR   STICK: LADO   B: CERRAR";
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
    s.footer = tab_ == 1 ? "A: USAR  Y: MAS  X: PESTAÑA" : "X: PESTAÑA  STICK: MOVER  A: USAR";
    if (buildPages(s, rows)) return;

    if (tab_ == 0 && sub == kSubGeneral) {
        buildGeneral(s);
        return;
    }
    if (tab_ == 0 && sub == kSubStatus) {
        auto info = [&](const std::string& t, const std::string& v) { s.lines.push_back({t, v, false}); };
        if (WorldServices* w = world()) {
            info("HORA", w->clock());
            ADD_ROW((MenuLine{"ESPERAR...", ""}), (Row{kRowWait, 0, 0}));
        }
        info("NIVEL", std::to_string(p.level()));
        info(db.name(av::Health), fmt("%.0f", p.get(av::Health)) + "/" + fmt("%.0f", p.permanent(av::Health)));
        info(db.name(av::ActionPoints), fmt("%.0f", p.get(av::ActionPoints)) + "/" + fmt("%.0f", p.permanent(av::ActionPoints)));
        info(db.name(av::XP), fmt("%.0f", p.base(av::XP)) + "/" + fmt("%.0f", p.xpForLevel(p.level() + 1)));
        info(db.name(av::RadiationRads), fmt("%.0f", p.get(av::RadiationRads)));
        info(db.name(av::Karma), fmt("%.0f", p.get(av::Karma)));
        info(db.name(av::CarryWeight), fmt("%.0f", cs_.playerInventory().weight(cs_.items())) + "/" +
                                           fmt("%.0f", cs_.getAV(CharacterSystem::kPlayerRef, av::CarryWeight)));
        info(db.name(av::DamageResist), fmt("%.0f", cs_.getAV(CharacterSystem::kPlayerRef, av::DamageResist)));
        for (int a = av::PerceptionCondition; a <= av::RightMobilityCondition; ++a)
            info(db.name(a), fmt("%.0f", p.get(a)));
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
        int k = 0;
        for (const InvEntry& e : cs_.playerInventory().items()) {
            const ItemInfo* in = cs_.items().item(e.form);
            if (!in || !in->playable || !kindInSub(in->kind, sub)) continue;
            MenuLine l;
            l.text = in->name + (e.count > 1 ? " (" + std::to_string(e.count) + ")" : "");
            l.mark = e.equipped;
            if (k++ == sel_) itemInfo(*in, &e, s.info);
            ADD_ROW(l, (Row{kRowItem, e.form, 0}));
        }
        if (s.lines.empty()) s.lines.push_back({"(NADA)", "", false});
        return;
    }
    if (tab_ == 2 && sub == kSubQuests) {
        // Misiones con algún objetivo a la vista: primero la activa, luego las que tienen algo por hacer y al final,
        // apagadas, las acabadas. De la elegida, sus objetivos y a qué distancia están los pendientes.
        const QuestDb* qdb = cs_.questDb();
        const auto* shown = cs_.objectivesShown();
        if (!qdb || !shown) {
            s.lines.push_back({"(SIN MISIONES)", "", false});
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
        if (!finished.empty()) s.lines.push_back({"-- ACABADAS --", "", false, false, true});
        for (uint32_t q : finished) add(q, true);
        if (s.lines.empty()) s.lines.push_back({"(SIN MISIONES)", "", false});
        s.footer = "A: SEGUIR ESTA MISION   X: PESTAÑA";
        return;
    }
    if (tab_ == 2 && sub == kSubNotes) {
        int k = 0;
        for (uint32_t n : cs_.noteList()) {
            MenuLine l;
            l.text = cs_.formName(n);
            if (cs_.notePlayable(n)) {
                l.value = "VOZ";
                if (k == sel_) s.info.push_back("Holocinta. A: escuchar.");
            }
            if (k++ == sel_)
                if (const ItemInfo* in = cs_.items().item(n); in && !in->text.empty()) s.info.push_back(in->text);
            ADD_ROW(l, (Row{kRowNote, n, 0}));
        }
        if (s.lines.empty()) s.lines.push_back({"(SIN NOTAS)", "", false});
        return;
    }
    if (tab_ == 2 && sub == kSubSaves) {
        if (cs_.saves.save) {
            MenuLine l;
            l.text = "GUARDAR LA PARTIDA";
            ADD_ROW(l, (Row{kRowSave, 0, 0}));
        }
        if (cs_.saves.list && cs_.saves.load) {
            auto all = cs_.saves.list();
            for (size_t i = 0; i < all.size(); ++i) {
                MenuLine l;
                l.text = "CARGAR " + all[i].second;
                ADD_ROW(l, (Row{kRowLoad, 0, int(i)}));
            }
        }
        if (s.lines.empty()) s.lines.push_back({"(NO DISPONIBLE)", "", false});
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

// ESTADO > GENERAL: los contadores de la partida
void CharacterMenus::buildGeneral(MenuScreen& s) const {
    auto info = [&](const std::string& t, const std::string& v) { s.lines.push_back({t, v, false}); };
    int open = 0, finished = 0;
    for (uint32_t q : questOrder()) (questFinished(q) ? finished : open)++;
    info("MISIONES EN CURSO", std::to_string(open));
    info("MISIONES ACABADAS", std::to_string(finished));
    if (WorldServices* w = world()) {
        int known = 0, found = 0;
        for (const WorldServices::Place& p : w->places()) {
            ++known;
            if (p.state == 2) ++found;
        }
        info("SITIOS DESCUBIERTOS", std::to_string(found) + "/" + std::to_string(known));
        info("HORA", w->clock());
    }
    info("NOTAS", std::to_string(cs_.noteList().size()));
    const double karma = cs_.player().get(av::Karma);
    // Nombre del karma: los tramos del juego (muy malo, malo, neutral, bueno, muy bueno)
    const char* kname = karma <= -750 ? "MUY MALO" : karma <= -250 ? "MALO" : karma < 250 ? "NEUTRAL" : karma < 750 ? "BUENO" : "MUY BUENO";
    info(cs_.statsDb().name(av::Karma), fmt("%.0f", karma) + " (" + kname + ")");
    info("NIVEL", std::to_string(cs_.player().level()));
}

}  // namespace f3
