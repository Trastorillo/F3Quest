// Menús del jugador que llegan con el Yermo: subir de nivel, forzar cerraduras, piratear terminales, comerciar,
// reparar, esperar y dormir, qué hacer con un objeto, y las páginas del Pip-Boy de mapa, radio, ventajas y efectos.
// Son parte de CharacterMenus (char_menus.h). Los textos, en inglés como el juego; los nombres y descripciones, del ESM.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "data/charset.h"
#include "world/cabin_radio.h"
#include "world/char_menus.h"
#include "world/character.h"
#include "world/collision.h"
#include "world/esm_text.h"
#include "world/help_signal.h"
#include "world/pipboy_view.h"

namespace f3 {
namespace {

std::string pad(int v) { return std::to_string(v); }

// Contraseñas de los terminales: de cuántas letras son según la dificultad. Las palabras salen de menus\falloutdict.txt,
// la lista del propio juego (CharacterSystem::setDictionary); si la copia no la trae, estas, que son nuestras.
constexpr size_t kWordLength[5] = {5, 6, 7, 8, 9};
const std::vector<std::vector<const char*>> kWords = {
    {"CABLE", "METAL", "NORTH", "RADIO", "RIVER", "STEEL", "STONE", "TOWER", "TRAIN", "WATER"},
    {"ACCESS", "BRIDGE", "BUNKER", "CARBON", "ENGINE", "MARKET", "REPAIR", "SIGNAL", "TUNNEL", "WINDOW"},
    {"BATTERY", "BARRIER", "CENTRAL", "FACTORY", "MACHINE", "OUTPOST", "REACTOR", "SOLDIER", "STATION", "VILLAGE"},
    {"ELEVATOR", "FRONTIER", "HOSPITAL", "MEDICINE", "MOUNTAIN", "MILITARY", "PROTOCOL", "RAILROAD", "SECURITY", "TERMINAL"},
    {"AUTOMATIC", "CHEMISTRY", "COMMANDER", "DIRECTIVE", "EQUIPMENT", "FREQUENCY", "GENERATOR", "HYDRAULIC", "MECHANISM", "RADIATION"},
};

int alike(const std::string& a, const std::string& b) {
    int n = 0;
    for (size_t i = 0; i < a.size() && i < b.size(); ++i) n += a[i] == b[i];
    return n;
}

}  // namespace

#define ADD_ROW(line, rowv)              \
    do {                                 \
        s.lines.push_back(line);         \
        if (rows) rows->push_back(rowv); \
    } while (0)

WorldServices* CharacterMenus::world() const { return cs_.query ? cs_.query->services() : nullptr; }

// ------------------------------------------------------------------ abrir

void CharacterMenus::start(Kind k, uint32_t ref) {
    kind_ = k;
    container_ = ref;
    sel_ = side_ = step_ = 0;
    contacts_ = public_ = dev_ = false;
    deleting_.clear();
    touch();
}

void CharacterMenus::openLevelUp() {
    start(kLevelUp, 0);
    points_.clear();
}

bool CharacterMenus::openLock(uint32_t ref) {
    WorldServices* w = world();
    if (!w) return false;
    const int level = w->lockLevel(ref) <= 1 ? 0 : w->lockLevel(ref);
    if (w->jammed(ref) && cs_.perkValue(entry::RetryLock, 0) <= 0) {
        cs_.tell("The lock is broken");
        return false;
    }
    if (cs_.getAV(CharacterSystem::kPlayerRef, av::Lockpick) < level) {
        cs_.tell("Lock: requires " + cs_.statsDb().name(av::Lockpick) + " " + pad(level));
        return false;
    }
    if (!cs_.playerInventory().count(CharacterSystem::kLockpick)) {
        cs_.tell("You have no bobby pins");
        return false;
    }
    start(kLockpick, ref);
    level_ = level;
    target_ = 10 + int(cs_.random() * 160);
    pin_ = 90;
    pinLife_ = 1;
    turned_ = -1;
    return true;
}

bool CharacterMenus::openHack(uint32_t ref) {
    WorldServices* w = world();
    const int level = w ? w->terminalOf(ref) : -1;
    if (level < 0 || level > 100) return false;
    if (w->jammed(ref) && cs_.perkValue(entry::RetryTerminal, 0) <= 0) return false;
    if (cs_.getAV(CharacterSystem::kPlayerRef, av::Science) < level) {
        cs_.tell("Terminal: requires " + cs_.statsDb().name(av::Science) + " " + pad(level));
        return false;
    }
    start(kHack, ref);
    level_ = level;
    tries_ = 4;
    // Todas las palabras, del mismo largo
    const size_t grade = size_t(std::clamp(level / 25, 0, 4));
    std::vector<std::string> all = cs_.words(kWordLength[grade]);
    if (all.size() < 12) all.assign(kWords[grade].begin(), kWords[grade].end());
    for (size_t i = all.size(); i > 1; --i) std::swap(all[i - 1], all[size_t(cs_.random() * double(i)) % i]);
    // Cuanta más Ciencia sobre, menos palabras
    const double over = cs_.getAV(CharacterSystem::kPlayerRef, av::Science) - level;
    all.resize(std::min(all.size(), size_t(std::max(6, 12 - int(over / 12)))));
    words_ = all;
    tried_.clear();
    target_ = int(cs_.random() * double(words_.size())) % int(words_.size());
    return true;
}

void CharacterMenus::openBarter(uint32_t merchant) { start(kBarter, merchant); }
void CharacterMenus::openRepair(uint32_t who) { start(kRepair, who); }

void CharacterMenus::openWait(bool sleeping) {
    start(kWait, 0);
    sleeping_ = sleeping;
    hours_ = sleeping ? 8 : 1;
}

void CharacterMenus::openMap() {
    openPipBoy();
    tab_ = 2;
    subtab_[2] = kSubMap;
    touch();
}

uint32_t CharacterMenus::aid(const char* edid) const {
    const Record* r = cs_.esm().byEditorId(edid);
    return r && cs_.playerInventory().count(r->formId) ? r->formId : 0;
}

void CharacterMenus::openDeath() { start(kDeath, 0); }
void CharacterMenus::openPause() { start(kPause, 0); }
void CharacterMenus::openChoice() { start(kChoice, 0); }

// ------------------------------------------------------------------ pulsaciones

// true: lo ha atendido un menú de aquí
bool CharacterMenus::inputPlayer(MenuInput in, const Row* row) {
    const bool left = in == MenuInput::Left, right = in == MenuInput::Right, ok = in == MenuInput::Accept;
    if (item_) {  // qué hacer con un objeto del Pip-Boy
        if (in == MenuInput::Back || in == MenuInput::Alt) item_ = 0, sel_ = itemSel_;
        else if (ok && row) {
            const uint32_t form = item_;
            item_ = 0;
            sel_ = itemSel_;
            if (row->index == 0) cs_.useItem(form);
            else if (row->index == 1) cs_.repairOwn(form, row->id);
            else cs_.dropItem(form, dropCount_);
            clampSelection();
        } else if ((left || right) && row && row->index == 2) {  // cuántos se sueltan; con muchos, de diez en diez
            const int have = cs_.playerInventory().count(item_), step = have > 50 ? 10 : 1;
            dropCount_ = std::clamp(dropCount_ + (right ? step : -step), 1, std::max(1, have));
        }
        return true;
    }
    switch (kind_) {
        case kPipBoy: return false;
        case kLevelUp: {
            if (step_ == 0) {
                int used = 0;
                for (const auto& [a, n] : points_) used += n;
                if (row && row->kind == kRowSkill && (left || right || ok)) {
                    int& n = points_[row->index];
                    if (left && n > 0) --n;
                    if (!left && used < cs_.skillPoints() && cs_.player().base(row->index) + n < 100) ++n;
                } else if (ok && row && row->kind == kRowDone && pointsLeft() == 0) {
                    step_ = 1;
                    sel_ = 0;
                    if (cs_.perkChoices().empty()) finishLevel(0);
                }
            } else if (ok && row && row->kind == kRowPerk) {
                finishLevel(row->id);
            } else if (in == MenuInput::Back) {
                step_ = 0;
                sel_ = 0;
            }
            return true;
        }
        case kLockpick: inputLock(in, row); return true;
        case kHack: {
            if (in == MenuInput::Back) cs_.closeMenu();
            if (!ok || !row || tried_.count(row->index)) return true;
            WorldServices* w = world();
            const uint32_t ref = container_;
            if (row->index == target_) {
                if (w) w->terminalDone(ref, true);
                cs_.closeMenu();
                return true;
            }
            tried_.insert(row->index);
            if (--tries_ <= 0) {
                if (w && cs_.perkValue(entry::RetryTerminal, 0) <= 0) w->terminalDone(ref, false);
                cs_.tell("Terminal locked");
                cs_.closeMenu();
            }
            return true;
        }
        case kBarter:
            if (left || right || in == MenuInput::NextTab || in == MenuInput::PrevTab) side_ = 1 - side_, sel_ = 0;
            else if (ok && row) cs_.trade(container_, row->id, side_ == 0);
            else if (in == MenuInput::Back) {
                cs_.closeMenu();
                return true;
            }
            clampSelection();
            return true;
        case kRepair:
            if (ok && row) cs_.repairBy(row->id, container_);
            else if (in == MenuInput::Back) {
                cs_.closeMenu();
                return true;
            }
            clampSelection();
            return true;
        case kWait: {
            if (left || right) hours_ = std::clamp(hours_ + (right ? 1 : -1), 1, 24);
            else if (in == MenuInput::Back) cs_.closeMenu();
            else if (ok) {
                WorldServices* w = world();
                const int h = hours_;
                const bool sleep = sleeping_;
                cs_.closeMenu();
                if (w) w->passHours(h, sleep);
            }
            return true;
        }
        case kDeath:
        case kPause: inputSaves(in, row); return true;
        case kChoice:
            if (in == MenuInput::Back) cs_.closeMenu();
            else if (ok && row) cs_.chooseActivation(row->index);
            return true;
        default: return false;
    }
}

// Lo propio del Pip-Boy. true: atendido (lo demás, elegir y cambiar de página, es lo de siempre)
bool CharacterMenus::inputPipBoy(MenuInput in, const Row* row) {
    const bool ok = in == MenuInput::Accept, alt = in == MenuInput::Alt;
    const int sub = subtab_[tab_];
    WorldServices* w = world();
    if (reading_) {
        if (in == MenuInput::Up) scroll_ = std::max(0, std::min(scroll_, textEnd_) - 3);
        else if (in == MenuInput::Down) scroll_ = std::min(scroll_ + 3, std::max(0, textEnd_));
        else if (ok || in == MenuInput::Back) reading_ = false, scroll_ = 0;
        else reading_ = false, scroll_ = 0;
        if (in == MenuInput::Up || in == MenuInput::Down || ok || in == MenuInput::Back) return true;
    }
    if (cursor_ && inputCursor(in)) return true;
    if (limb_ >= 0 && inputLimb(in)) return true;
    if (travel_) {  // ¿seguro?
        const uint32_t place = travel_;
        travel_ = 0;
        if (in == MenuInput::Back) return true;
        if (ok && row && row->id == place && w) {
            const bool toFriend = row->kind == kRowFriend;
            cs_.closeMenu();
            if (toFriend) cs_.saves.travelTo(place);
            else w->fastTravel(place);
            return true;
        }
    }
    if (tab_ == 1) {
        if (keyring_ && in == MenuInput::Back) {
            keyring_ = false;
            selectRow(kRowKeyring);
            return true;
        }
        if (ok && row && row->kind == kRowKeyring) {
            keyring_ = true;
            sel_ = 0;
            return true;
        }
        if (!alt || !row || row->kind != kRowItem) return false;
        itemSel_ = sel_;
        item_ = row->id;
        dropCount_ = 1;
        if (const ItemInfo* i = cs_.items().item(item_); i && (i->kind == ItemKind::Ammo || item_ == CharacterSystem::kCaps))
            dropCount_ = cs_.playerInventory().count(item_);
        sel_ = 0;
        return true;
    }
    if (tab_ == 0) {
        if (!row || (!ok && !alt)) return false;
        if (row->kind == kRowCondition && alt && row->index == 0) {  // elegir qué se cura: se empieza por lo peor
            if (!aid("Stimpak")) {
                cs_.tell("You have none left");
                return true;
            }
            ActorStats& p = cs_.player();
            double worst = 2;
            for (int i = 0; i < 6; ++i) {
                const int a = av::PerceptionCondition + i;
                const double c = p.permanent(a) > 0 ? p.get(a) / p.permanent(a) : 1;
                if (c < worst - 0.001) worst = c, limb_ = i;
            }
            return true;
        }
        if (row->kind == kRowCondition) {
            const char* what = ok && row->index == 0 ? "Stimpak" : ok && row->index == 1 ? "RadAway" : alt && row->index == 1 ? "RadX" : nullptr;
            if (!what) return true;
            if (const uint32_t form = aid(what)) cs_.useItem(form);
            else cs_.tell("You have none left");
            return true;
        }
        if (ok && sub != kSubGeneral) reading_ = true, scroll_ = 0;  // descripción larga
        return true;
    }
    switch (sub) {
        case kSubLocal:
        case kSubMap:
            if (alt) {
                zoom_ = (zoom_ + 1) % 3;
                return true;
            }
            if (!ok || !row || !w) return ok;
            if (sub == kSubMap && row->kind == kRowFriend && cs_.saves.travelTo) {  // a su partida; la segunda pulsación lo confirma
                std::string why;
                if (!w->canVisit(&why)) cs_.tell(why);
                else travel_ = row->id;
                return true;
            }
            if (sub == kSubLocal || row->kind != kRowPlace) {  // desde ahí se busca dónde poner el marcador
                MenuScreen s;
                build(s, nullptr);
                for (const MapDot& d : s.map)
                    if (d.row == sel_) cursor_ = true, curX_ = d.x, curY_ = d.y;
                return true;
            }
            {
                std::string why;
                if (!row->index) cs_.tell("You haven't discovered this location");
                else if (!w->canFastTravel(&why)) cs_.tell(why);
                else travel_ = row->id;  // la segunda pulsación lo confirma
            }
            return true;
        case kSubQuests:
            if (alt && row && row->kind == kRowQuest) {  // dónde es: en el mapa, con su primer objetivo elegido
                if (questFinished(row->id)) return true;
                activeQuest_ = row->id;
                subtab_[2] = kSubMap;
                sel_ = 0;
                MenuScreen s;
                std::vector<Row> rows;
                build(s, &rows);
                for (size_t i = 0; i < rows.size(); ++i)
                    if (rows[i].kind == kRowTarget) {
                        sel_ = int(i);
                        break;
                    }
                return true;
            }
            return false;
        case kSubNotes:
            if (alt) {
                notesActive_ = !notesActive_;
                sel_ = 0;
                return true;
            }
            if (ok && row && row->kind == kRowNote && !cs_.notePlayable(row->id)) {
                reading_ = true, scroll_ = 0;
                cs_.markRead(row->id);
                return true;
            }
            return false;
        case kSubRadio:
            if (air_ || (ok && row && row->kind == kRowWorldRadio)) return inputAir(in, row);
            if (ok && row && row->kind == kRowStation && w) {
                if (cs_.worldRadio) cs_.worldRadio->off();
                w->tune(row->id == w->station() ? 0 : row->id);
                return true;
            }
            return false;
        default: return false;
    }
}

bool CharacterMenus::airOn() const { return cs_.worldRadio && cs_.worldRadio->tuned().on(); }

// Las emisoras de internet: A abre un país o pone una, Y va a los países y B vuelve a las del juego
bool CharacterMenus::inputAir(MenuInput in, const Row* row) {
    CabinRadio* r = cs_.worldRadio;
    const bool ok = in == MenuInput::Accept;
    if (!r) return air_ = false;
    if (!air_) {
        air_ = airPick_ = true;
        r->aboard(true);
        pickAir();
        clampSelection();
        return true;
    }
    if (in == MenuInput::Back || (ok && row && row->kind == kRowWorldRadio)) {
        air_ = false;
        selectRow(kRowWorldRadio);
        return true;
    }
    if (in == MenuInput::Alt) {
        r->press({0, 0, 0, 0, MenuHit::kButton, CabinRadio::kPlace});
        sel_ = 0, airPick_ = true;
        clampSelection();
        return true;
    }
    if (!ok || !row || row->kind != kRowAir) return ok;
    const bool country = r->countries();
    if (!country && world()) world()->tune(0);  // la del juego se apaga: no hay más que un altavoz
    r->press({0, 0, 0, 0, MenuHit::kRow, row->index});
    if (country) sel_ = 0, airPick_ = true;
    return true;
}

// Recién llegada una lista: en la que suena, si está, o en la primera
void CharacterMenus::pickAir() {
    const CabinRadio* r = cs_.worldRadio;
    if (!air_ || !airPick_ || !r || r->items().empty()) return;
    airPick_ = false;
    sel_ = 1;
    for (size_t i = 0; i < r->items().size(); ++i)
        if (r->tuned().on() && r->items()[i].id == r->tuned().id()) sel_ = int(i) + 1;
}

// Un nombre con las letras que tenga el juego: el cirílico, en una copia que no lo trae, en latinas
static std::string airName(const std::string& s) {
    const auto lost = [](const std::string& t) { return std::count(t.begin(), t.end(), '?'); };
    if (lost(utf8ToGameText(s)) == lost(s)) return s;
    static const char* const kLatin[32] = {"a", "b", "v", "g", "d", "e", "zh", "z", "i", "y", "k", "l", "m", "n", "o", "p",
                                           "r", "s", "t", "u", "f", "kh", "ts", "ch", "sh", "shch", "", "y", "", "e", "yu", "ya"};
    std::string o;
    for (size_t i = 0; i < s.size(); ++i) {
        const uint8_t c = uint8_t(s[i]);
        const uint32_t u = c >= 0xC0 && c < 0xE0 && i + 1 < s.size() ? uint32_t(c & 0x1F) << 6 | (uint8_t(s[i + 1]) & 0x3F) : 0;
        if (!u) { o += s[i]; continue; }
        if (u >= 0x410 && u < 0x450) {
            std::string l = kLatin[(u - 0x410) % 32];
            if (u < 0x430 && !l.empty()) l[0] = char(std::toupper(l[0]));
            o += l;
        } else if (u == 0x401 || u == 0x451) o += u == 0x401 ? "E" : "e";
        else o += vrtext::plain(s.substr(i, 2));  // á, ñ... en una copia rusa
        ++i;
    }
    return o;
}

void CharacterMenus::buildAir(MenuScreen& s, std::vector<Row>* rows) const {
    static const char* const kSays[] = {"", "  (tuning)", "", "  (no signal)"};
    const CabinRadio& r = *cs_.worldRadio;
    const std::string on = r.tuned().on() ? r.tuned().id() : std::string();
    ADD_ROW((MenuLine{"< Wasteland stations", ""}), (Row{kRowWorldRadio, 0, 0}));
    for (size_t i = 0; i < r.items().size(); ++i) {
        const CabinRadio::Item& it = r.items()[i];
        MenuLine l{airName(it.name), it.info};
        l.mark = !on.empty() && it.id == on;
        if (l.mark) l.text += kSays[std::clamp(r.state(), 0, 3)];
        ADD_ROW(l, (Row{kRowAir, 0, int(i)}));
    }
    if (r.items().empty()) s.lines.push_back({r.broken() ? "(NO INTERNET)" : "(SEARCHING)", "", false});
    s.footer = "A: TUNE/TURN OFF   Y: COUNTRIES   B: BACK";
}

// El stick va de una parte del cuerpo a otra, como están en el dibujo; A le pone un estimulante; Y y B salen
bool CharacterMenus::inputLimb(MenuInput in) {
    // arriba, abajo, izquierda, derecha. El brazo y la pierna izquierdos (2 y 4) se dibujan a la derecha
    static const int kNext[6][4] = {{0, 1, 3, 2}, {0, 5, 3, 2}, {0, 4, 1, 2}, {0, 5, 3, 1}, {2, 4, 5, 4}, {3, 5, 5, 4}};
    switch (in) {
        case MenuInput::Up: limb_ = kNext[limb_][0]; return true;
        case MenuInput::Down: limb_ = kNext[limb_][1]; return true;
        case MenuInput::Left: limb_ = kNext[limb_][2]; return true;
        case MenuInput::Right: limb_ = kNext[limb_][3]; return true;
        case MenuInput::Accept: {
            const int a = av::PerceptionCondition + limb_;
            if (cs_.player().get(a) >= cs_.player().permanent(a)) {
                cs_.tell("That limb doesn't need healing");
                return true;
            }
            if (const uint32_t form = aid("Stimpak")) cs_.useItem(form, a);
            if (!aid("Stimpak")) limb_ = -1;
            return true;
        }
        case MenuInput::Back:
        case MenuInput::Alt: limb_ = -1; return true;
        default: limb_ = -1; return false;
    }
}

void CharacterMenus::selectRow(int kind) {
    MenuScreen s;
    std::vector<Row> rows;
    build(s, &rows);
    sel_ = 0;
    for (size_t i = 0; i < rows.size(); ++i)
        if (rows[i].kind == kind) {
            sel_ = int(i);
            return;
        }
}

// El stick mueve el mapa bajo el recuadro del centro; A pone ahí el marcador (o lo trae), Y lo quita y B lo deja como
// estaba. false: la pulsación sigue su curso normal
bool CharacterMenus::inputCursor(MenuInput in) {
    if (free_) {
        if (in == MenuInput::Alt) return false;  // ampliar, sin moverse de ahí
        const bool here = in == MenuInput::Accept && !snap_;
        if (!here) {  // la lista sigue por lo último elegido; A, sobre un sitio, es lo de ese sitio
            cursor_ = free_ = snap_ = false;
            return in == MenuInput::Back;
        }
        free_ = false;
    }
    WorldServices* w = world();
    const bool big = subtab_[2] == kSubMap;
    float old[3];
    const bool has = w && w->marker(big, old);
    static const float kStep[3] = {2, 1, 0.5f};
    const float step = (big ? 2400.0f : 240.0f) * kStep[zoom_];
    switch (in) {
        case MenuInput::Up: curY_ += step; break;
        case MenuInput::Down: curY_ -= step; break;
        case MenuInput::Left: curX_ -= step; break;
        case MenuInput::Right: curX_ += step; break;
        case MenuInput::Accept:
            cursor_ = false;
            if (w) w->setMarker(big, curX_, curY_);
            selectRow(kRowMarker);
            return true;
        case MenuInput::Alt:
            if (!has) return false;  // sin marcador, lo de siempre: ampliar
            cursor_ = false;
            w->clearMarker();
            sel_ = 0;
            return true;
        case MenuInput::Back: cursor_ = false; return true;
        default: cursor_ = false; return false;
    }
    curX_ = std::clamp(curX_, mapLo_[0], mapHi_[0]), curY_ = std::clamp(curY_, mapLo_[1], mapHi_[1]);
    return true;
}

// El mapa bajo el centro del recuadro. Al pasar sobre un sitio conocido (o un amigo), queda elegido
void CharacterMenus::pan(float x, float y, float dt) {
    if (questsShown() && std::fabs(y) >= 0.3f && dt > 0) {
        MenuScreen s;
        std::vector<Row> rows;
        build(s, &rows);
        if (sel_ < 0 || size_t(sel_) >= rows.size() || rows[size_t(sel_)].kind != kRowQuest) return;
        const uint32_t id = rows[size_t(sel_)].id;
        if (goalsOf_ != id) goalsOf_ = id, goals_ = 0;
        const int was = int(goals_);
        goals_ = std::clamp(goals_ - y * 12 * dt, 0.0f, float(std::max(0, textEnd_)));  // renglones por segundo
        if (int(goals_) != was) touch();
        return;
    }
    if (!mapShown() || reading_ || std::hypot(x, y) < 0.3f || dt <= 0) return;
    MenuScreen s;
    std::vector<Row> rows;
    build(s, &rows);
    if (s.map.empty()) return;
    if (!cursor_) {
        const MapDot* at = &s.map[0];
        for (const MapDot& d : s.map)
            if (d.row == sel_) at = &d;
        curX_ = at->x, curY_ = at->y;
        cursor_ = free_ = true;
    }
    travel_ = 0;
    static const float kStep[3] = {2, 1, 0.5f};
    // Se cruza lo que se ve en segundo y medio, con cualquier ampliación
    const float w = mapHi_[0] - mapLo_[0], h = mapHi_[1] - mapLo_[1];
    if (w <= 0 || h <= 0 || w > 1e8f) return;  // aún no se ha pintado
    const float speed = 0.28f * std::max(w, h) * kStep[zoom_] * dt;
    moveMap(x * speed, y * speed, s, rows);
    if ((panWait_ -= dt) > 0) return;  // repintar la página cuesta: veinte veces por segundo sobran
    panWait_ = 0.05f;
    touch();
}

// El centro, a otro sitio del mapa
void CharacterMenus::moveMap(float dx, float dy, const MenuScreen& s, const std::vector<Row>& rows) {
    const bool big = subtab_[2] == kSubMap;
    static const float kStep[3] = {2, 1, 0.5f};
    const float w = mapHi_[0] - mapLo_[0], h = mapHi_[1] - mapLo_[1];
    curX_ = std::clamp(curX_ + dx, mapLo_[0], mapHi_[0]), curY_ = std::clamp(curY_ + dy, mapLo_[1], mapHi_[1]);
    if (free_) {
        snap_ = false;
        float best = 0.012f * kStep[zoom_];
        if (big)
            for (const MapDot& d : s.map) {
                if (d.row < 0 || d.row >= int(rows.size())) continue;
                const Row& r = rows[size_t(d.row)];
                if (!(r.kind == kRowPlace && r.index) && r.kind != kRowFriend) continue;
                if (const float far = std::hypot((d.x - curX_) / w, (d.y - curY_) / h); far < best) best = far, sel_ = d.row, snap_ = true;
            }
    }
}

void CharacterMenus::pointMap(float du, float dv) {
    if (!mapShown() || (du == 0 && dv == 0)) return;
    MenuScreen s;
    std::vector<Row> rows;
    build(s, &rows);
    const float w = mapHi_[0] - mapLo_[0], h = mapHi_[1] - mapLo_[1];
    if (s.map.empty() || w <= 0 || h <= 0 || w > 1e8f) return;
    reading_ = false, travel_ = 0;
    if (!cursor_) {
        const MapDot* at = &s.map[0];
        for (const MapDot& d : s.map)
            if (d.row == sel_) at = &d;
        curX_ = at->x, curY_ = at->y;
        cursor_ = free_ = true;
    }
    // El dibujo del mapa del mundo tiene un margen alrededor de lo que cuentan mapLo_ y mapHi_
    const float k = subtab_[2] == kSubMap ? 1 / (1 - 2 * 104.0f / 1024) : 1;
    moveMap(-du * w * k, dv * h * k, s, rows);
    touch();
}

void CharacterMenus::pointRow(int row) {
    if (kind_ == kNone || row < 0 || row >= selectableCount() || (row == sel_ && !cursor_ && !reading_ && limb_ < 0)) return;
    if (row == sel_ && reading_) return;  // leyendo lo suyo: pasar por encima no lo cierra
    cursor_ = free_ = snap_ = reading_ = false;
    if (row != sel_) travel_ = 0, scroll_ = 0;
    limb_ = -1;
    sel_ = row;
    touch();
}

void CharacterMenus::pointLine(int line) {
    MenuScreen s;
    build(s, nullptr);
    if (line < 0 || size_t(line) >= s.lines.size() || !s.lines[size_t(line)].selectable) return;
    int k = 0;
    for (int i = 0; i < line; ++i) k += s.lines[size_t(i)].selectable;
    pointRow(k);
}

void CharacterMenus::pointPin(float at) {
    const int to = std::clamp(int(std::lround(at * 90)) * 2, 0, 180);
    if (kind_ != kLockpick || to == pin_) return;
    pin_ = to, turned_ = -1;
    touch();
}

void CharacterMenus::pointTab(int top, int sub) {
    // Lo que esté a medias en la página se deja: si no, las pestañas serían para ello
    cursor_ = free_ = snap_ = reading_ = false;
    limb_ = -1, travel_ = 0;
    for (int i = 0; i < std::abs(top); ++i) input(top > 0 ? MenuInput::NextTab : MenuInput::PrevTab);
    if (item_ && sub) item_ = 0, sel_ = itemSel_;
    for (int i = 0; i < std::abs(sub); ++i) input(sub > 0 ? MenuInput::Right : MenuInput::Left);
}

void CharacterMenus::pointLimb(int limb) {
    if (kind_ != kPipBoy || tab_ != 0 || subtab_[0] != kSubStatus || limb < 0 || limb > 5) return;
    if (limb_ == limb) return input(MenuInput::Accept);
    sel_ = 0, limb_ = limb;
    touch();
}

void CharacterMenus::pointScroll(int rows, bool text) {
    if (!rows || kind_ == kNone) return;
    if (!text) {
        const int was = sel_, n = selectableCount();
        sel_ = std::clamp(sel_ + rows, 0, std::max(0, n - 1));
        dragged_ += rows;
        if (was != sel_) travel_ = 0;
    } else if (questsShown()) {
        MenuScreen s;
        std::vector<Row> all;
        build(s, &all);
        if (sel_ < 0 || size_t(sel_) >= all.size() || all[size_t(sel_)].kind != kRowQuest) return;
        if (const uint32_t id = all[size_t(sel_)].id; goalsOf_ != id) goalsOf_ = id, goals_ = 0;
        goals_ = std::clamp(goals_ + float(rows), 0.0f, float(std::max(0, textEnd_)));
    } else {
        if (textEnd_ <= 0) return;
        if (!reading_) reading_ = true, scroll_ = 0;
        scroll_ = std::clamp(scroll_ + rows, 0, textEnd_);
    }
    touch();
}

// De vuelta a la lista, en la partida que se iba a borrar (o en la que ha quedado en su sitio)
void CharacterMenus::stopDeleting() {
    const auto all = cs_.saves.list ? cs_.saves.list() : std::vector<std::pair<std::string, std::string>>{};
    size_t at = 0;
    while (at < all.size() && all[at].first != deleting_) ++at;
    if (at == all.size()) at = std::min(size_t(deletingAt_), all.empty() ? 0 : all.size() - 1);
    deleting_.clear();
    selectRow(kRowLoad);
    if (!all.empty()) sel_ += int(at);
}

// Muerte y pausa: seguir, guardar, cargar una partida de la lista o, si no hay ninguna, seguir con vida
void CharacterMenus::inputSaves(MenuInput in, const Row* row) {
    if (public_ && in == MenuInput::Alt && cs_.saves.lookPublic) {
        sel_ = 0;
        cs_.saves.lookPublic();
        return;
    }
    if (in == MenuInput::Alt && row && row->kind == kRowLoad && cs_.saves.remove && cs_.saves.list) {
        const auto all = cs_.saves.list();
        if (size_t(row->index) < all.size()) deleting_ = all[size_t(row->index)].first, deletingAt_ = row->index, sel_ = 0;
        return;
    }
    if (in == MenuInput::Back) {
        if (!deleting_.empty()) return stopDeleting();
        if (contacts_) return contacts_ = false, selectRow(kRowContacts);
        if (public_) return public_ = false, selectRow(kRowPublic);
        if (dev_) return dev_ = false, selectRow(kRowDev);
        if (kind_ == kPause) cs_.closeMenu();  // al morir no hay vuelta atrás
        return;
    }
    if (in != MenuInput::Accept || !row) return;
    switch (row->kind) {
        case kRowResume: cs_.closeMenu(); break;
        case kRowWait: {
            WorldServices* w = world();
            std::string why;
            if (w && w->canWait(&why)) openWait(false);
            else cs_.tell(why.empty() ? "You cannot wait right now" : why);
            break;
        }
        case kRowPosture:
            cs_.closeMenu();
            cs_.saves.toggleSeated();
            break;
        case kRowSettings: cs_.saves.settings(); break;
        case kRowDev:
            dev_ = true, sel_ = 0;
            break;
        case kRowDevMode:
            cs_.saves.dev.toggleOn();
            selectRow(kRowDevMode);
            break;
        case kRowLaser:
            cs_.closeMenu();
            cs_.saves.dev.toggleLaser();
            break;
        case kRowKind: cs_.saves.dev.nextKind(); break;
        case kRowUndo:
            cs_.saves.dev.undo();
            if (!cs_.saves.dev.count()) sel_ = 0;
            break;
        case kRowHours: cs_.saves.dev.skipHours(); break;
        case kRowFar:
            cs_.closeMenu();
            cs_.saves.dev.startFarTest();
            break;
        case kRowJetpack:
            cs_.closeMenu();
            cs_.saves.dev.toggleJetpack();
            break;
        case kRowSnow: cs_.saves.dev.cycleSnow(); break;
        case kRowHunt: cs_.saves.dev.cycleHunt(); break;
        case kRowAvatar: cs_.saves.dev.nextAvatar(); break;
        case kRowServing: cs_.saves.dev.toggleServing(); break;
        case kRowGoReport:
            cs_.closeMenu();
            cs_.saves.dev.goToReport();
            break;
        case kRowDismiss: case kRowBar:
            cs_.saves.dev.dismiss(row->kind == kRowBar);
            sel_ = 0;
            break;
        case kRowUnbar: cs_.saves.dev.unblock(); break;
        case kRowLive:
            cs_.closeMenu();
            cs_.saves.toggleLiveReport();
            break;
        case kRowBeacon:
            cs_.closeMenu();
            cs_.saves.toggleBeacon();
            break;
        case kRowBack:
            cs_.closeMenu();
            cs_.saves.goBack();
            break;
        case kRowDetect:
            cs_.closeMenu();
            cs_.saves.detectBeacons();
            break;
        case kRowCode:
            cs_.closeMenu();
            cs_.saves.enterCode();
            break;
        case kRowSendPublic:
            cs_.closeMenu();
            cs_.saves.togglePublic();
            break;
        case kRowPublic:
            public_ = true, sel_ = 0;
            cs_.saves.lookPublic();
            break;
        case kRowAnswer: {
            const int which = row->index;
            cs_.closeMenu();
            cs_.saves.answerPublic(which);
            break;
        }
        case kRowUnblock:
            cs_.saves.unblockAll();
            sel_ = 0;
            break;
        case kRowMayTake: {
            const bool yes = !cs_.saves.mayTake();
            cs_.closeMenu();
            cs_.saves.allowItems(yes);
            break;
        }
        case kRowSaveFriend: {
            const int which = row->index;
            cs_.closeMenu();
            cs_.saves.toggleFriend(which);
            break;
        }
        case kRowMeta:
            cs_.closeMenu();
            cs_.saves.shareMeta();
            break;
        case kRowVoice: cs_.saves.toggleVoice(); break;
        case kRowMic: cs_.saves.toggleMic(); break;
        case kRowContacts:
            contacts_ = true, sel_ = 0;
            break;
        case kRowForget:
            cs_.saves.forgetContact(row->index);
            if (cs_.saves.contacts().empty()) contacts_ = false, selectRow(kRowContacts);
            else sel_ = 0;
            break;
        case kRowBlock: {
            const int which = row->index;
            cs_.closeMenu();
            cs_.saves.blockStranger(which);
            break;
        }
        case kRowSave:
            cs_.closeMenu();
            if (cs_.saves.save) cs_.saves.save("");
            break;
        case kRowLoad: {
            if (!cs_.saves.list || !cs_.saves.load) return;
            auto all = cs_.saves.list();
            if (size_t(row->index) >= all.size()) return;
            cs_.closeMenu();
            cs_.loadingAfterDeath();
            cs_.saves.load(all[size_t(row->index)].first);
            break;
        }
        case kRowKeep: stopDeleting(); break;
        case kRowDelete:
            cs_.saves.remove(deleting_);
            stopDeleting();
            break;
        case kRowRevive:
            cs_.closeMenu();
            cs_.revive();
            break;
        default: break;
    }
}

int CharacterMenus::pointsLeft() const {
    int used = 0;
    bool room = false;
    for (const auto& [a, n] : points_) used += n;
    for (int a = av::Barter; a <= av::Unarmed; ++a) {
        auto it = points_.find(a);
        if (av::usedSkill(a) && cs_.player().base(a) + (it == points_.end() ? 0 : it->second) < 100) room = true;
    }
    return room ? cs_.skillPoints() - used : 0;
}

void CharacterMenus::finishLevel(uint32_t perk) {
    cs_.levelUp(points_, perk);
    points_.clear();
    step_ = sel_ = 0;
    if (cs_.pendingLevels() <= 0) cs_.closeMenu();
}

void CharacterMenus::inputLock(MenuInput in, const Row* row) {
    if (in == MenuInput::Left || in == MenuInput::Right) {
        pin_ = std::clamp(pin_ + (in == MenuInput::Right ? 4 : -4), 0, 180);
        turned_ = -1;
        return;
    }
    if (in == MenuInput::Back) {
        cs_.closeMenu();
        return;
    }
    if (in != MenuInput::Accept || !row) return;
    WorldServices* w = world();
    const double skill = cs_.getAV(CharacterSystem::kPlayerRef, av::Lockpick);
    if (row->index == 1) {  // forzarla por las bravas: o se abre, o se rompe
        if (cs_.random() * 100 < std::clamp(30 + (skill - level_) * 0.7, 10.0, 95.0)) {
            if (w) w->lockPicked(container_);
        } else {
            if (w) w->lockBroken(container_);
            cs_.tell("You broke the lock");
        }
        cs_.closeMenu();
        return;
    }
    // Girar: cuanto más cerca del punto bueno, más gira
    const double sweet = 4 + std::max(0.0, skill - level_) * 0.12, d = std::abs(pin_ - target_);
    if (d <= sweet) {
        if (w) w->lockPicked(container_);
        cs_.tell("Lock picked");
        cs_.closeMenu();
        return;
    }
    turned_ = int(std::clamp(1 - (d - sweet) / 60, 0.0, 0.95) * 100);
    pinLife_ -= 0.25 + 0.002 * level_;
    if (pinLife_ > 0) return;
    cs_.removeItem(CharacterSystem::kPlayerRef, CharacterSystem::kLockpick, 1, true);
    pinLife_ = 1;
    cs_.tell("Your bobby pin broke");
    if (!cs_.playerInventory().count(CharacterSystem::kLockpick)) cs_.closeMenu();
}

// ------------------------------------------------------------------ pantallas

// true: la pantalla es de aquí
bool CharacterMenus::buildPlayer(MenuScreen& s, std::vector<Row>* rows) const {
    StatsDb& db = cs_.statsDb();
    if (kind_ == kPipBoy && item_) {
        const ItemInfo* in = cs_.items().item(item_);
        if (!in) return false;
        s.title = in->name;
        const bool worn = cs_.playerInventory().equipped(item_);
        const bool wear = in->kind == ItemKind::Weapon || in->kind == ItemKind::Apparel;
        MenuLine use{wear ? (worn ? "UNEQUIP" : "EQUIP") : "USE", ""};
        ADD_ROW(use, (Row{kRowItem, item_, 0}));
        if (cs_.canRepair(item_))
            for (uint32_t part : cs_.repairParts(item_)) {
                const long now = std::lround(cs_.playerInventory().condition(item_) * 100), then = std::lround(cs_.repairResult(item_, part) * 100);
                if (then <= now) continue;
                MenuLine fix{part == item_ ? "REPAIR WITH ANOTHER" : "REPAIR WITH " + cs_.formName(part),
                             pad(int(now)) + "% > " + pad(int(then)) + "%"};
                ADD_ROW(fix, (Row{kRowItem, part, 1}));
            }
        if (!in->quest) {
            const int have = cs_.playerInventory().count(item_);
            MenuLine drop{"DROP", have > 1 ? "< " + pad(std::min(dropCount_, have)) + " OF " + pad(have) + " >" : ""};
            ADD_ROW(drop, (Row{kRowItem, item_, 2}));
        }
        s.footer = "A: SELECT   B: BACK";
        return true;
    }
    switch (kind_) {
        case kLevelUp: buildLevel(s, rows); return true;
        case kLockpick: {
            s.title = "LOCKPICK";
            // Una regla con la ganzúa; debajo, cuánto ha girado la última vez
            std::string bar(31, '-');
            bar[size_t(pin_ * 30 / 180)] = '|';
            s.lines.push_back({bar, "", false});
            s.lines.back().icon = MenuLine::kRuler;
            s.lines.push_back({"TURN", turned_ < 0 ? "" : pad(turned_) + "%", false});
            s.lines.push_back({"BOBBY PIN", pad(std::max(0, int(pinLife_ * 100))) + "%", false});
            s.lines.push_back({"PINS LEFT", pad(cs_.playerInventory().count(CharacterSystem::kLockpick)), false});
            ADD_ROW((MenuLine{"TURN LOCK", ""}), (Row{kRowDone, 0, 0}));
            ADD_ROW((MenuLine{"FORCE LOCK (MAY BREAK IT)", ""}), (Row{kRowDone, 0, 1}));
            s.info.push_back("Move the bobby pin and try the lock: the further it turns, the closer you are.");
            s.footer = "STICK: MOVE  A: TURN  B: EXIT";
            return true;
        }
        case kHack: {
            s.title = "PASSWORD";
            for (size_t i = 0; i < words_.size(); ++i) {
                MenuLine l{words_[i], ""};
                if (tried_.count(int(i))) {
                    l.dim = true;
                    l.value = pad(alike(words_[i], words_[size_t(target_)])) + "/" + pad(int(words_[i].size()));
                }
                ADD_ROW(l, (Row{kRowDone, 0, int(i)}));
            }
            s.info.push_back("Each miss tells you how many letters are in the right place.");
            s.footer = "TRIES: " + pad(tries_) + "   A: TRY   B: EXIT";
            return true;
        }
        case kBarter: {
            s.title = cs_.formName(cs_.baseOf(container_));
            s.tabs = {"BUY", "SELL"};
            s.tab = side_;
            const Inventory& inv = side_ == 0 ? cs_.inventory(cs_.stockOf(container_)) : cs_.playerInventory();
            int k = 0;
            for (const InvEntry& e : inv.items()) {
                const ItemInfo* in = cs_.items().item(e.form);
                if (!in || !in->playable || in->quest || e.form == CharacterSystem::kCaps || in->kind == ItemKind::Note) continue;
                MenuLine l;
                l.text = in->name + (e.count > 1 ? " (" + pad(e.count) + ")" : "");
                l.value = pad(cs_.price(e.form, e.condition, side_ == 0));
                l.mark = side_ == 1 && e.equipped;
                if (k++ == sel_) itemInfo(*in, &e, s.info);
                ADD_ROW(l, (Row{kRowItem, e.form, 0}));
            }
            if (s.lines.empty()) s.lines.push_back({"(NOTHING)", "", false});
            s.footer = "CAPS: YOU " + pad(cs_.playerInventory().count(CharacterSystem::kCaps)) + "  THEM " +
                       pad(cs_.merchantCaps(container_));
            return true;
        }
        case kRepair: {
            s.title = "REPAIR";
            for (const InvEntry& e : cs_.playerInventory().items()) {
                const ItemInfo* in = cs_.items().item(e.form);
                const int cost = in && in->playable ? cs_.repairCost(e.form, container_) : 0;
                if (!cost) continue;
                MenuLine l;
                l.text = in->name + " " + pad(int(e.condition * 100)) + "%";
                l.value = pad(cost);
                ADD_ROW(l, (Row{kRowItem, e.form, 0}));
            }
            if (s.lines.empty()) s.lines.push_back({"(NO ITEMS TO REPAIR)", "", false});
            s.info.push_back("Repairs up to " + pad(int(cs_.repairLimit(container_) * 100)) + "%");
            s.footer = "CAPS: " + pad(cs_.playerInventory().count(CharacterSystem::kCaps)) + " A: REPAIR B: EXIT";
            return true;
        }
        case kWait: {
            s.title = sleeping_ ? "SLEEP" : "WAIT";
            if (WorldServices* w = world()) s.lines.push_back({"TIME", w->clock(), false});
            ADD_ROW((MenuLine{sleeping_ ? "SLEEP FOR" : "WAIT FOR", "< " + pad(hours_) + " HR >"}), (Row{kRowDone, 0, 0}));
            if (sleeping_) s.info.push_back("Sleeping restores your health and limbs.");
            s.footer = "STICK: HOURS A: START B: BACK";
            return true;
        }
        case kDeath:
        case kPause: buildSaves(s, rows); return true;
        case kChoice: {
            s.title = "WHAT DO YOU DO?";
            const std::vector<std::string> all = cs_.activationChoices();
            for (size_t i = 0; i < all.size(); ++i) ADD_ROW((MenuLine{all[i], ""}), (Row{kRowDone, 0, int(i)}));
            s.footer = "A: SELECT   B: NOTHING";
            return true;
        }
        default: break;
    }
    if (kind_ != kPipBoy) return false;
    (void)db;
    return false;
}

void CharacterMenus::buildPublic(MenuScreen& s, std::vector<Row>* rows) const {
    s.title = help_text::kPublicList;
    std::string note;
    const auto all = cs_.saves.publicBeacons(note);
    for (size_t i = 0; i < all.size(); ++i) {
        if (int(i) == sel_) s.info.push_back(all[i].place);
        ADD_ROW((MenuLine{all[i].name, all[i].level}), (Row{kRowAnswer, 0, int(i)}));
    }
    if (!note.empty()) s.lines.push_back({note, "", false});
    if (const int n = cs_.saves.blockedPlayers()) ADD_ROW((MenuLine{help_text::kUnblock, pad(n)}), (Row{kRowUnblock, 0, 0}));
    s.footer = all.empty() ? "Y: REFRESH   B: BACK" : "A: TRAVEL  Y: REFRESH  B: BACK";
}

void CharacterMenus::buildSaves(MenuScreen& s, std::vector<Row>* rows) const {
    if (contacts_) {
        s.title = help_text::kFriends;
        const auto names = cs_.saves.contacts();
        for (size_t i = 0; i < names.size(); ++i)
            ADD_ROW((MenuLine{names[i], "REMOVE"}), (Row{kRowForget, 0, int(i)}));
        if (const std::string meta = cs_.saves.contactMeta ? cs_.saves.contactMeta(sel_) : ""; !meta.empty()) s.info.push_back(help_text::metaLine(meta));
        s.info.push_back("Find mutual friends under PUBLIC BEACONS.");
        s.footer = "A: REMOVE   B: BACK";
        return;
    }
    if (public_) return buildPublic(s, rows);
    if (dev_) {
        const auto& dev = cs_.saves.dev;
        s.title = "PORT DEV";
        const bool on = !dev.on || dev.on();
        if (!on) {
            ADD_ROW((MenuLine{"DEV MODE", "OFF"}), (Row{kRowDevMode, 0, 0}));
            s.footer = "A: ACCEPT   B: BACK";
            return;
        }
        if (dev.report)
            if (const auto [who, what] = dev.report(); !who.empty()) {
                ADD_ROW((MenuLine{std::string(help_text::kReportGo) + " " + who, ""}), (Row{kRowGoReport, 0, 0}));
                ADD_ROW((MenuLine{help_text::kReportNo, ""}), (Row{kRowDismiss, 0, 0}));
                ADD_ROW((MenuLine{help_text::kReportBlock, ""}), (Row{kRowBar, 0, 0}));
                s.info.push_back(who + "  " + what);
            }
        if (dev.on) ADD_ROW((MenuLine{"DEV MODE", "ON"}), (Row{kRowDevMode, 0, 0}));
        ADD_ROW((MenuLine{"LASER", dev.laser() ? "ON" : "OFF"}), (Row{kRowLaser, 0, 0}));
        ADD_ROW((MenuLine{"BUG TYPE", dev.kind()}), (Row{kRowKind, 0, 0}));
        if (dev.outside()) ADD_ROW((MenuLine{"SKY TIME", "+" + std::to_string(dev.skipped ? dev.skipped() : 0) + " HR"}), (Row{kRowHours, 0, 0}));
        if (dev.farTest && dev.outside()) ADD_ROW((MenuLine{"FAR SHADOWS TEST", dev.farTest()}), (Row{kRowFar, 0, 0}));
        s.lines.push_back({"MARKS", pad(dev.count()), false});
        if (dev.count()) {
            ADD_ROW((MenuLine{"DELETE LAST MARK", ""}), (Row{kRowUndo, 0, 0}));
            s.info.push_back(dev.last());
        }
        if (dev.jetpack) {
            ADD_ROW((MenuLine{"JETPACK", dev.jetpack() ? "ON" : "OFF"}), (Row{kRowJetpack, 0, 0}));
            s.info.push_back("Jetpack: hold B to rise. To go down, look down and move forward.");
        }
        if (dev.snow) ADD_ROW((MenuLine{"NEW YEAR EVENT", dev.snow()}), (Row{kRowSnow, 0, 0}));
        if (dev.hunt) ADD_ROW((MenuLine{"WEEKEND HUNT", dev.hunt()}), (Row{kRowHunt, 0, 0}));
        if (dev.avatar) ADD_ROW((MenuLine{"LOOK AS", dev.avatar()}), (Row{kRowAvatar, 0, 0}));
        if (dev.serving) {
            ADD_ROW((MenuLine{help_text::kReports, dev.serving()}), (Row{kRowServing, 0, 0}));
            ADD_ROW((MenuLine{help_text::kReportUnblock, ""}), (Row{kRowUnbar, 0, 0}));
        }
        s.info.push_back("With the laser on, the right trigger marks what it points at.");
        s.footer = "A: ACCEPT   B: BACK";
        return;
    }
    auto card = [&](const std::string& name) {
        if (!cs_.saves.card) return;
        const SaveCard c = cs_.saves.card(name);
        for (const std::string& t : {c.player, c.level, c.when, c.played})
            if (!t.empty()) s.info.push_back(t);
        s.picture = c.picture;
    };
    if (!deleting_.empty()) {
        s.title = "DELETE THIS SAVED GAME?";
        ADD_ROW((MenuLine{"NO", ""}), (Row{kRowKeep, 0, 0}));
        ADD_ROW((MenuLine{"YES", ""}), (Row{kRowDelete, 0, 0}));
        card(deleting_);
        s.footer = "A: ACCEPT   B: BACK";
        return;
    }
    // Lo que va por internet lleva la señal de wifi. Sin servidor, la baliza es solo para la red local
    auto online = [](const std::string& text, const std::string& value) {
        MenuLine l{text, value};
        l.icon = MenuLine::kOnline;
        return l;
    };
    const bool dead = kind_ == kDeath;
    s.title = dead ? "YOU ARE DEAD" : "PAUSED";
    if (!dead) ADD_ROW((MenuLine{"CONTINUE", ""}), (Row{kRowResume, 0, 0}));
    // En la partida de un amigo no se guarda, ni se espera, ni se pide ayuda: se vuelve a la propia
    const bool visiting = !dead && world() && world()->visitingFriend(), together = !dead && cs_.saves.together && cs_.saves.together();
    if (!dead && !visiting && cs_.saves.save) ADD_ROW((MenuLine{"SAVE GAME", ""}), (Row{kRowSave, 0, 0}));
    if (!dead && !visiting && world()) ADD_ROW((MenuLine{"WAIT...", world()->clock()}), (Row{kRowWait, 0, 0}));
    if (!dead && cs_.saves.toggleSeated)
        ADD_ROW((MenuLine{"PLAY", cs_.saves.seated && cs_.saves.seated() ? "SEATED" : "STANDING"}), (Row{kRowPosture, 0, 0}));
    if (together) ADD_ROW((MenuLine{help_text::kBack, ""}), (Row{kRowBack, 0, 0}));
    int left = 0;
    if (const std::string code = together && cs_.saves.roomLeft ? cs_.saves.roomLeft(left) : ""; !code.empty())
        s.lines.push_back({help_text::roomLeft(left), code, false});
    if (std::vector<std::pair<std::string, std::string>> theirs; together && cs_.saves.toggleVoice) {
        const auto chosen = [&] { return std::count_if(s.lines.begin(), s.lines.end(), [](const MenuLine& l) { return l.selectable; }) == sel_; };
        const bool on = cs_.saves.voice(theirs);
        if (chosen()) s.info.push_back(help_text::kVoiceHow);
        ADD_ROW((MenuLine{help_text::kVoice, on ? "ON" : "OFF"}), (Row{kRowVoice, 0, 0}));
        if (on) {
            ADD_ROW((MenuLine{help_text::kMic, cs_.saves.mic()}), (Row{kRowMic, 0, 0}));
            for (const auto& [who, how] : theirs) s.lines.push_back({who, how, false});
        }
    }
    for (int i = 0; i < HelpSignal::kFriends && together && cs_.saves.friendAction; ++i)
        if (const auto action = cs_.saves.friendAction(i); !action.empty()) ADD_ROW(online(action, ""), (Row{kRowSaveFriend, 0, i}));
    if (together && cs_.saves.shareMeta) {
        ADD_ROW(online(help_text::kShareMeta, cs_.saves.metaShared() ? "SENT" : ""), (Row{kRowMeta, 0, 0}));
        for (const auto& [who, meta] : cs_.saves.friendMetas()) s.lines.push_back({who, meta, false});
    }
    if (!dead && !together && cs_.saves.contacts && !cs_.saves.contacts().empty())
        ADD_ROW(online(help_text::kFriends, pad(int(cs_.saves.contacts().size()))), (Row{kRowContacts, 0, 0}));
    bool asked = false;
    for (int i = 0; i < HelpSignal::kFriends && together && cs_.saves.stranger; ++i) {
        const std::string who = cs_.saves.stranger(i);
        if (who.empty()) continue;
        if (!std::exchange(asked, true) && (!cs_.saves.debugVisit || !cs_.saves.debugVisit())) ADD_ROW((MenuLine{help_text::kMayTake, cs_.saves.mayTake() ? "YES" : "NO"}), (Row{kRowMayTake, 0, 0}));
        ADD_ROW((MenuLine{help_text::block(who), ""}), (Row{kRowBlock, 0, i}));
    }
    const int live = !dead && !together && world() && cs_.saves.liveReport ? cs_.saves.liveReport() : 0;
    if (live) {
        if (live == 1 && std::count_if(s.lines.begin(), s.lines.end(), [](const MenuLine& l) { return l.selectable; }) == sel_) s.info.push_back(help_text::kLiveHow);
        ADD_ROW(online(live == 2 ? help_text::kLiveCancel : help_text::kLive, ""), (Row{kRowLive, 0, 0}));
    }
    if (live == 2) {  // hasta que venga o se retire, lo demás no va a la vez
    } else if (!dead && !together && world() && cs_.saves.toggleBeacon) {
        MenuLine l{cs_.saves.beaconOn() ? help_text::kRemove : help_text::kSend, cs_.saves.friendCode ? cs_.saves.friendCode() : ""};
        if (cs_.saves.friendCode) l.icon = MenuLine::kOnline;
        ADD_ROW(l, (Row{kRowBeacon, 0, 0}));
    }
    if (live != 2 && !dead && !together && world() && cs_.saves.togglePublic && !cs_.saves.beaconOn())
        ADD_ROW(online(help_text::kSendPublic, ""), (Row{kRowSendPublic, 0, 0}));
    if (live != 2 && !dead && !together && world() && cs_.saves.detectBeacons) {
        if (std::count_if(s.lines.begin(), s.lines.end(), [](const MenuLine& l) { return l.selectable; }) == sel_) s.info.push_back(help_text::kDetectHow);
        ADD_ROW((MenuLine{help_text::kDetect, cs_.saves.searching() ? help_text::kSearching : ""}), (Row{kRowDetect, 0, 0}));
    }
    if (live != 2 && !dead && !together && world() && cs_.saves.enterCode) ADD_ROW(online(help_text::kEnter, ""), (Row{kRowCode, 0, 0}));
    if (live != 2 && !dead && !together && world() && cs_.saves.lookPublic) ADD_ROW(online(help_text::kPublicList, ""), (Row{kRowPublic, 0, 0}));
    if (!dead && cs_.saves.settings) ADD_ROW((MenuLine{"SETTINGS", ""}), (Row{kRowSettings, 0, 0}));
    if (!dead && cs_.saves.dev.toggleLaser) ADD_ROW((MenuLine{"PORT DEV", ""}), (Row{kRowDev, 0, 0}));
    std::vector<std::pair<std::string, std::string>> all;
    if (!visiting && cs_.saves.list && cs_.saves.load) all = cs_.saves.list();
    const int firstSave = int(std::count_if(s.lines.begin(), s.lines.end(), [](const MenuLine& l) { return l.selectable; }));
    if (!all.empty()) s.lines.push_back({dead ? "LOAD:" : "LOAD GAME:", "", false});
    for (size_t i = 0; i < all.size(); ++i) {
        MenuLine l{all[i].second, i == 0 ? "LATEST" : ""};
        l.indent = 1;
        ADD_ROW(l, (Row{kRowLoad, 0, int(i)}));
    }
    if (dead && all.empty()) {
        s.lines.push_back({"NO SAVED GAMES", "", false});
        ADD_ROW((MenuLine{"CONTINUE HERE", ""}), (Row{kRowRevive, 0, 0}));
    }
    s.footer = dead ? "STICK: SELECT   A: ACCEPT" : "A: ACCEPT   B: RESUME";
    if (const int at = sel_ - firstSave; at >= 0 && at < int(all.size())) {
        card(all[size_t(at)].first);
        if (cs_.saves.remove) s.footer = dead ? "A: ACCEPT   Y: DELETE" : "A: ACCEPT  Y: DELETE  B: RESUME";
    }
}

void CharacterMenus::buildLevel(MenuScreen& s, std::vector<Row>* rows) const {
    StatsDb& db = cs_.statsDb();
    ActorStats& p = cs_.player();
    s.title = "LEVEL " + pad(p.level() - cs_.pendingLevels() + 1);
    if (step_ == 0) {
        int k = 0;
        for (int a = av::Barter; a <= av::Unarmed; ++a) {
            if (!av::usedSkill(a)) continue;
            auto it = points_.find(a);
            const int n = it == points_.end() ? 0 : it->second;
            MenuLine l{db.name(a), "< " + pad(int(p.base(a)) + n) + (n ? " (+" + pad(n) + ")" : "") + " >"};
            l.mark = p.tagged(a);
            if (k++ == sel_)
                if (std::string d = db.description(a); !d.empty()) s.info.push_back(d);
            ADD_ROW(l, (Row{kRowSkill, 0, a}));
        }
        MenuLine done{"CONTINUE", ""};
        done.dim = pointsLeft() != 0;
        ADD_ROW(done, (Row{kRowDone, 0, 0}));
        s.footer = "POINTS: " + pad(pointsLeft()) + "   STICK: ASSIGN";
        return;
    }
    int k = 0;
    for (uint32_t id : cs_.perkChoices()) {
        const Perk* perk = cs_.effects().perk(id);
        MenuLine l{perk->name, perk->ranks > 1 ? pad(cs_.perkRank(id)) + "/" + pad(perk->ranks) : ""};
        if (k++ == sel_) s.info.push_back(perk->text);
        ADD_ROW(l, (Row{kRowPerk, id, 0}));
    }
    s.footer = "A: CHOOSE PERK   B: BACK";
}

// Las páginas nuevas del Pip-Boy. true: es una de ellas
bool CharacterMenus::buildPages(MenuScreen& s, std::vector<Row>* rows) const {
    const int sub = subtab_[tab_];
    if (tab_ == 0 && sub == kSubPerks) {
        int k = 0;
        for (const auto& [id, rank] : cs_.perkRanks()) {
            const Perk* p = cs_.effects().perk(id);
            if (!p || p->hidden) continue;
            if (k++ == sel_) s.info.push_back(p->text);
            ADD_ROW((MenuLine{p->name, p->ranks > 1 ? pad(rank) + "/" + pad(p->ranks) : ""}), (Row{kRowInfo, id, 0}));
        }
        if (s.lines.empty()) s.lines.push_back({"(NO PERKS)", "", false});
        return true;
    }
    WorldServices* w = world();
    if (tab_ == 2 && sub == kSubRadio && air_ && cs_.worldRadio) {
        buildAir(s, rows);
        return true;
    }
    if (tab_ == 2 && sub == kSubRadio) {
        if (w)
            for (const WorldServices::Station& st : w->stations()) {
                MenuLine l{st.name, pad(int(st.signal * 100)) + "%"};
                l.mark = st.ref == w->station();
                ADD_ROW(l, (Row{kRowStation, st.ref, 0}));
            }
        if (cs_.worldRadio) {
            MenuLine l{"World Radio", ""};
            l.mark = airOn();
            ADD_ROW(l, (Row{kRowWorldRadio, 0, 0}));
        }
        if (s.lines.empty()) s.lines.push_back({"(NO SIGNAL)", "", false});
        s.footer = "A: TUNE/TURN OFF   B: EXIT";
        return true;
    }
    if (tab_ == 2 && sub == kSubMap) {
        buildMap(s, rows);
        return true;
    }
    if (tab_ == 2 && sub == kSubLocal) {
        buildLocal(s, rows);
        return true;
    }
    return false;
}

// Objetivos pendientes de la misión activa, donde se señalan en el mapa grande o en el local
std::vector<MapDot> CharacterMenus::questDots(bool worldMap) const {
    std::vector<MapDot> out;
    const uint32_t q = activeQuest();
    const QuestDb* qdb = cs_.questDb();
    const auto* shown = cs_.objectivesShown();
    const auto* done = cs_.objectivesDone();
    WorldServices* w = world();
    if (!q || !qdb || !shown || !w) return out;
    auto qi = qdb->quests.find(q);
    if (qi == qdb->quests.end()) return out;
    for (const QuestObjective& o : qi->second.objectives) {
        const std::pair<uint32_t, uint32_t> key{q, uint32_t(o.index)};
        if (!shown->count(key) || (done && done->count(key))) continue;
        for (const QuestTarget& t : o.targets) {
            if (!t.conditions.empty() && !cs_.query->conditions(t.conditions, t.ref, 0)) continue;
            float p[3];
            if (!w->targetAt(t.ref, worldMap, p)) continue;
            MapDot d;
            d.x = p[0], d.y = p[1], d.kind = 4;
            d.name = gameTextToUtf8(reinterpret_cast<const uint8_t*>(o.text.data()), o.text.size());
            out.push_back(std::move(d));
        }
    }
    return out;
}

// Listas de los mapas: el jugador, los objetivos y los sitios (o las puertas), del más cercano al más lejano
void CharacterMenus::buildMap(MenuScreen& s, std::vector<Row>* rows) const {
    WorldServices* w = world();
    float me[3] = {0, 0, 0}, yaw = 0;
    if (w) w->playerOnMap(me, yaw);
    auto far = [&](float x, float y) { return std::hypot(x - me[0], y - me[1]); };
    auto add = [&](MapDot d, const Row& row) {
        MenuLine l{d.name, d.kind == 3 ? "" : pad(int(far(d.x, d.y) / 70 + 0.5f)) + " m"};  // 70 unidades ~ 1 m
        l.dim = !d.known;
        l.mark = d.kind == 4;
        d.row = int(s.lines.size());
        if (d.row == sel_ && d.kind < 2) d.kind = 2;
        ADD_ROW(l, row);
        s.map.push_back(std::move(d));
    };
    if (w) {
        MapDot d;
        d.x = me[0], d.y = me[1], d.kind = 3, d.yaw = yaw, d.name = "You are here";
        add(d, Row{kRowInfo, 0, 0});
        for (const MapDot& t : questDots(true)) add(t, Row{kRowTarget, 0, 0});
        if (float at[3]; w->marker(true, at)) {
            MapDot m;
            m.x = at[0], m.y = at[1], m.kind = 6, m.name = "Your marker";
            add(m, Row{kRowMarker, 0, 0});
        }
        for (const WorldServices::FriendMark& f : w->friendMarks(true)) {
            if (!f.onMap) {  // en otro mapa: sin marca, pero se puede ir
                ADD_ROW((MenuLine{f.here ? help_text::far(f.name) : help_text::elsewhere(f.name), ""}), (Row{f.here ? kRowInfo : kRowFriend, f.id, 0}));
                continue;
            }
            MapDot m;
            m.x = f.pos[0], m.y = f.pos[1], m.kind = f.hunt ? 6 : 7, m.name = f.here ? f.name : help_text::mark(f.name);
            add(m, Row{f.here ? kRowInfo : kRowFriend, f.id, 0});
        }
        std::vector<WorldServices::Place> all = w->places();
        std::sort(all.begin(), all.end(), [&](const auto& a, const auto& b) { return far(a.pos[0], a.pos[1]) < far(b.pos[0], b.pos[1]); });
        for (const WorldServices::Place& p : all) {
            MapDot m;
            m.x = p.pos[0], m.y = p.pos[1], m.kind = p.state == 2 ? 1 : 0, m.known = p.state == 2, m.type = p.type, m.name = p.name;
            add(m, Row{kRowPlace, p.ref, p.state == 2 ? 1 : 0});
        }
    }
    if (s.lines.empty()) s.lines.push_back({"(NO MAP)", "", false});
    s.footer = cursor_ ? "STICK: MOVE  A: PLACE  B: BACK"
               : travel_ ? "A: CONFIRM TRAVEL   B: NO" : "A: TRAVEL  Y: ZOOM  RIGHT STICK: PAN";
}

void CharacterMenus::buildLocal(MenuScreen& s, std::vector<Row>* rows) const {
    WorldServices* w = world();
    float me[3] = {0, 0, 0}, yaw = 0, on[3];
    if (!w || !cs_.query->refPos(CharacterSystem::kPlayerRef, me)) {
        s.lines.push_back({"(NO MAP)", "", false});
        return;
    }
    w->playerOnMap(on, yaw);
    auto add = [&](MapDot d, int kind) {
        const float far = std::hypot(d.x - me[0], d.y - me[1]);
        MenuLine l{d.name, d.kind == 3 ? "" : pad(int(far / 70 + 0.5f)) + " m"};
        l.mark = d.kind == 4;
        d.row = int(s.lines.size());
        ADD_ROW(l, (Row{kind, 0, 0}));
        s.map.push_back(std::move(d));
    };
    MapDot d;
    d.x = me[0], d.y = me[1], d.kind = 3, d.yaw = yaw, d.name = "You are here";
    add(d, kRowInfo);
    for (const MapDot& t : questDots(false)) add(t, kRowTarget);
    if (float at[3]; w->marker(false, at)) {
        MapDot m;
        m.x = at[0], m.y = at[1], m.kind = 6, m.name = "Your marker";
        add(m, kRowMarker);
    }
    for (const WorldServices::FriendMark& f : w->friendMarks(false)) {
        MapDot m;
        m.x = f.pos[0], m.y = f.pos[1], m.kind = f.hunt ? 6 : 7, m.name = f.here ? f.name : help_text::mark(f.name);
        add(m, f.here ? kRowInfo : kRowFriend);
    }
    std::vector<WorldServices::Place> all = w->doors();
    auto far = [&](const WorldServices::Place& p) { return std::hypot(p.pos[0] - me[0], p.pos[1] - me[1]); };
    std::sort(all.begin(), all.end(), [&](const auto& a, const auto& b) { return far(a) < far(b); });
    for (const WorldServices::Place& p : all) {
        if (far(p) > 6000) break;  // fuera del trozo que se enseña
        MapDot m;
        m.x = p.pos[0], m.y = p.pos[1], m.kind = 5, m.name = p.name;
        // Como en el juego: una puerta donde no se ha visto nada no sale, y en el borde de lo visto se ve apagada
        const float cell = WorldServices::kFogStep;
        m.light = w->seenAt(int(std::floor(m.x / cell + 0.5f)), int(std::floor(m.y / cell + 0.5f)));
        if (m.light <= 0) continue;
        add(m, kRowInfo);
    }
    s.footer = cursor_ ? "STICK: MOVE  A: PLACE  B: BACK" : "A: MARK  Y: ZOOM  RIGHT STICK: PAN";
}

}  // namespace f3
