// Las dos listas de objetos que se pasan de un lado a otro: los contenedores (también muertos, bolsillos y compañeros) y el
// comercio. Como en el juego: cada lado con su filtro por tipo, por orden alfabético, "How many?" con los montones, y el trato
// con el comerciante se junta y se acepta al final. Son parte de CharacterMenus (char_menus.h).
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>

#include "world/char_menus.h"
#include "world/character.h"

namespace f3 {
namespace {

const char* const kFilters[] = {"ALL", "WEAPONS", "APPAREL", "AID", "MISC", "AMMO"};
constexpr int kFilterCount = 6;
constexpr uint32_t P = CharacterSystem::kPlayerRef;
constexpr int kAskAt = 5;   // iInventoryAskQuantityAt, que no viene en el ESM: leído en Fallout3.exe 1.7.0.3 (0x00f636d8)

// Los libros van con las medicinas, y en varios, todo lo que no es de los otros
bool inFilter(ItemKind k, int filter) {
    const bool aid = k == ItemKind::Aid || k == ItemKind::Book;
    switch (filter) {
        case 1: return k == ItemKind::Weapon;
        case 2: return k == ItemKind::Apparel;
        case 3: return aid;
        case 4: return !aid && k != ItemKind::Weapon && k != ItemKind::Apparel && k != ItemKind::Ammo;
        case 5: return k == ItemKind::Ammo;
        default: return true;
    }
}

bool before(const std::string& a, const std::string& b) {
    return std::lexicographical_compare(a.begin(), a.end(), b.begin(), b.end(), [](char x, char y) {
        return std::tolower(static_cast<unsigned char>(x)) < std::tolower(static_cast<unsigned char>(y));
    });
}

std::string caps(double v) {  // lo que no llega a una chapa, con su décima
    char t[32];
    std::snprintf(t, sizeof t, v == std::floor(v) ? "%.0f" : "%.1f", v);
    return t;
}

}  // namespace

#define ADD_ROW(line, rowv)              \
    do {                                 \
        s.lines.push_back(line);         \
        if (rows) rows->push_back(rowv); \
    } while (0)

void CharacterMenus::startGoods() {
    filter_[0] = filter_[1] = 0;
    buy_.clear(), sell_.clear();
    amountOf_ = shownForm_ = 0;
    leaving_ = false;
}

std::vector<CharacterMenus::Goods> CharacterMenus::goods(int side, int filter) const {
    const bool shop = kind_ == kBarter;
    std::vector<Goods> out;
    const auto add = [&](const InvEntry& e, bool mine, int n, bool pending) {
        const ItemInfo* in = n > 0 ? cs_.items().item(e.form) : nullptr;
        if (!in || !in->lootable() || (!in->playable && (mine || shop)) || !inFilter(in->kind, filter)) return;
        if (shop && (in->quest || e.form == CharacterSystem::kCaps || in->kind == ItemKind::Note || (mine && !cs_.mayGive(e.form)))) return;
        out.push_back({in, e, pending});
        out.back().e.count = n;
    };
    const auto inDeal = [](const Deal& d, uint32_t form) { const auto it = d.find(form); return it == d.end() ? 0 : it->second; };
    const Inventory& theirs = cs_.inventory(shop ? cs_.stockOf(container_) : container_);
    const Inventory& ours = cs_.playerInventory();
    for (const InvEntry& e : (side == 0 ? theirs : ours).items()) add(e, side == 1, e.count - inDeal(side == 0 ? buy_ : sell_, e.form), false);
    if (shop)
        for (const InvEntry& e : (side == 0 ? ours : theirs).items()) add(e, side == 0, inDeal(side == 0 ? sell_ : buy_, e.form), true);
    std::stable_sort(out.begin(), out.end(), [](const Goods& a, const Goods& b) { return before(a.in->name, b.in->name); });
    return out;
}

// Los tipos de los que no hay nada se saltan
void CharacterMenus::nextFilter(int dir) {
    int& f = filter_[side_];
    do f = (f + dir + kFilterCount) % kFilterCount;
    while (f && goods(side_, f).empty());
    sel_ = 0;
}

void CharacterMenus::trimDeal() {
    if (kind_ != kBarter) return;
    const auto trim = [](Deal& d, const Inventory& from) {
        for (auto it = d.begin(); it != d.end();) {
            it->second = std::min(it->second, from.count(it->first));
            it = it->second > 0 ? std::next(it) : d.erase(it);
        }
    };
    trim(buy_, cs_.inventory(cs_.stockOf(container_)));
    trim(sell_, cs_.playerInventory());
}

void CharacterMenus::selectGoods(uint32_t form, bool pending) {
    MenuScreen s;
    std::vector<Row> rows;
    build(s, &rows);
    if (form)
        for (size_t i = 0; i < rows.size(); ++i)
            if (rows[i].kind == kRowItem && rows[i].id == form && bool(rows[i].index) == pending) sel_ = int(i);
    clampSelection();
}

void CharacterMenus::moveGoods(uint32_t form, bool pending, int n) {
    if (n <= 0) return;
    if (kind_ == kContainer) {
        cs_.transfer(container_, form, n, side_ == 0);
        return;
    }
    if (!pending) {
        (side_ == 0 ? buy_ : sell_)[form] += n;
    } else {  // se lo piensa mejor
        Deal& d = side_ == 0 ? sell_ : buy_;
        if (const auto it = d.find(form); it != d.end() && (it->second -= n) <= 0) d.erase(it);
    }
    trimDeal();
}

void CharacterMenus::endAmount() {
    const uint32_t form = amountOf_;
    amountOf_ = 0;
    selectGoods(form, amountPending_);
}

// Pasos como los del juego: las flechas de uno en uno, los gatillos un cuarto y, aquí, arriba y abajo la veinteava parte
void CharacterMenus::inputAmount(MenuInput in, const Row* row) {
    const int jump = std::max(amountMax_ / 4, 1);
    int step = std::max(amountMax_ / 20, 1);
    if (step > 10) step -= step % 10;
    int by = 0;
    switch (in) {
        case MenuInput::Left: by = -1; break;
        case MenuInput::Right: by = 1; break;
        case MenuInput::Down: by = -step; break;
        case MenuInput::Up: by = step; break;
        case MenuInput::PrevTab: by = -jump; break;
        case MenuInput::NextTab: by = jump; break;
        case MenuInput::Back: return endAmount();
        case MenuInput::Accept:
            if (row) {
                const uint32_t form = amountOf_;
                moveGoods(form, amountPending_, amount_);
                if (kind_ != kNone) endAmount();  // al robar del bolsillo le pueden pillar, y se cierra
            }
            return;
        default: return;
    }
    amount_ = std::clamp(amount_ + by, 0, amountMax_);
}

bool CharacterMenus::inputGoods(MenuInput in, const Row* row) {
    if (amountOf_) return inputAmount(in, row), true;
    if (leaving_) {
        if (in == MenuInput::Up || in == MenuInput::Down) sel_ = 1 - sel_;
        else if (in == MenuInput::Accept && row && row->index) cs_.closeMenu();
        else if (in == MenuInput::Accept || in == MenuInput::Back) leaving_ = false, sel_ = 0, selectGoods(shownForm_, shownPending_);
        return true;
    }
    switch (in) {
        case MenuInput::Up: --sel_; break;
        case MenuInput::Down: ++sel_; break;
        case MenuInput::Left:
        case MenuInput::Right:
        case MenuInput::Map: side_ = 1 - side_, sel_ = 0; break;
        case MenuInput::NextTab: nextFilter(1); break;
        case MenuInput::PrevTab: nextFilter(-1); break;
        case MenuInput::Alt:
            if (kind_ == kBarter && cs_.deal(container_, dealt(buy_), dealt(sell_))) buy_.clear(), sell_.clear();
            break;
        case MenuInput::Back:
            if (!buy_.empty() || !sell_.empty()) {
                leaving_ = true, sel_ = 0;
                return true;
            }
            cs_.closeMenu();
            return true;
        case MenuInput::Accept:
            if (row && row->kind == kRowTakeAll) {
                const std::vector<InvEntry> all = cs_.inventory(container_).items();
                for (const InvEntry& e : all) cs_.transfer(container_, e.form, -1, true);
            } else if (row && row->kind == kRowItem) {
                int have = 0;
                const ItemInfo* info = nullptr;
                for (const Goods& g : goods(side_, filter_[side_]))
                    if (g.e.form == row->id && g.pending == bool(row->index)) have = g.e.count, info = g.in;
                // Coger chapas, o lo que no pesa, no se pregunta: todo
                const bool all = kind_ == kContainer && side_ == 0 && info && (info->weight <= 0 || row->id == CharacterSystem::kCaps);
                if (!all && have > kAskAt) {
                    amountOf_ = row->id, amountPending_ = row->index != 0;
                    amount_ = amountMax_ = have;
                    sel_ = 0;
                    return true;
                }
                moveGoods(row->id, row->index != 0, all ? have : 1);
            }
            break;
    }
    clampSelection();
    return true;
}

// true: la pantalla es de aquí
bool CharacterMenus::buildGoods(MenuScreen& s, std::vector<Row>* rows) const {
    if (!goodsMenu()) return false;
    if (amountOf_) {
        s.title = cs_.formName(amountOf_);
        s.lines.push_back({"", "", false});
        // La regla se puede arrastrar con el puntero
        const size_t full = size_t(amount_ * 31 / std::max(1, amountMax_));
        const std::string bar = std::string(full, '=') + std::string(31 - full, '-');
        s.lines.push_back({bar, "", false});
        s.lines.back().icon = MenuLine::kRuler;
        ADD_ROW((MenuLine{"How many?", "< " + std::to_string(amount_) + " OF " + std::to_string(amountMax_) + " >"}), (Row{kRowAmount, amountOf_, 0}));
        s.footer = "A: OK   B: CANCEL";
        return true;
    }
    if (leaving_) {
        s.title = cs_.formName(cs_.baseOf(container_));
        s.lines.push_back({"Exit without trading?", "", false});
        ADD_ROW((MenuLine{"NO", ""}), (Row{kRowLeave, 0, 0}));
        ADD_ROW((MenuLine{"YES", ""}), (Row{kRowLeave, 0, 1}));
        s.footer = "A: SELECT   B: BACK";
        return true;
    }
    s.title = cs_.formName(cs_.baseOf(container_));
    s.tab = side_;
    s.filter = kFilters[filter_[side_]];
    if (kind_ == kContainer) buildContainer(s, rows);
    else buildBarter(s, rows);
    return true;
}

void CharacterMenus::buildContainer(MenuScreen& s, std::vector<Row>* rows) const {
    // Del bolsillo de alguien vivo (agachado) o de algo con dueño: es robar (character_crime.cpp)
    const bool pocket = cs_.pickpocketing(container_);
    const bool owned = !pocket && cs_.crimeOwnerOf(container_) != 0;
    s.tabs = {pocket ? "THEIR POCKETS" : owned ? "CONTAINER (OWNED)" : "CONTAINER", "YOUR ITEMS"};
    s.load = "WG " + std::to_string(std::lround(cs_.playerInventory().weight(cs_.items()))) + "/" + std::to_string(std::lround(cs_.getAV(P, av::CarryWeight)));
    if (side_ == 0 && !pocket && !goods(0, 0).empty()) ADD_ROW((MenuLine{owned ? "STEAL ALL" : "TAKE ALL", ""}), (Row{kRowTakeAll, 0, 0}));
    for (const Goods& g : goods(side_, filter_[side_])) {
        MenuLine l;
        l.text = g.in->name + (g.e.count > 1 ? " (" + std::to_string(g.e.count) + ")" : "");
        l.mark = g.e.equipped;
        if (pocket && !(side_ == 0 && g.e.equipped)) l.value = std::to_string(cs_.pickpocketChance(container_, g.e.form, 1)) + "%";
        if (int(s.lines.size()) == sel_) itemInfo(*g.in, &g.e, s.info);
        ADD_ROW(l, (Row{kRowItem, g.e.form, 0}));
    }
    if (s.lines.empty()) s.lines.push_back({"(EMPTY)", "", false});
    s.footer = pocket || owned ? "A: STEAL TRIGGER: TYPE B: EXIT" : "A: MOVE TRIGGER: TYPE B: EXIT";
}

void CharacterMenus::buildBarter(MenuScreen& s, std::vector<Row>* rows) const {
    s.tabs = {"BUY", "SELL"};
    bool pending = false;
    for (const Goods& g : goods(side_, filter_[side_])) {
        MenuLine l;
        l.text = (g.pending ? "+ " : "") + g.in->name + (g.e.count > 1 ? " (" + std::to_string(g.e.count) + ")" : "");
        l.value = caps(cs_.price(g.e.form, g.e.condition, (side_ == 0) != g.pending));
        l.mark = side_ == 1 && !g.pending && g.e.equipped;
        if (int(s.lines.size()) == sel_) itemInfo(*g.in, &g.e, s.info), pending = g.pending;
        ADD_ROW(l, (Row{kRowItem, g.e.form, g.pending}));
    }
    if (s.lines.empty()) s.lines.push_back({"(NOTHING)", "", false});
    const int ours = cs_.playerInventory().count(CharacterSystem::kCaps), theirs = cs_.merchantCaps(container_);
    const bool deal = !buy_.empty() || !sell_.empty();
    const int total = deal ? cs_.dealTotal(container_, dealt(buy_), dealt(sell_)) : 0;
    s.status = "YOU " + std::to_string(ours) + (deal ? (total >= 0 ? "  PAY " : "  GET ") + std::to_string(std::abs(total)) : "  ") +
               (deal ? "  THEM " : "THEM ") + std::to_string(theirs);
    const std::string a = pending ? "A: RETURN" : side_ == 0 ? "A: BUY" : "A: SELL";
    s.footer = a + (deal ? "  Y: ACCEPT  B: EXIT" : pending ? "  B: EXIT" : "  TRIGGER: TYPE  B: EXIT");
}

}  // namespace f3
