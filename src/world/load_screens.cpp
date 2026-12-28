#include "world/load_screens.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "data/esm.h"
#include "world/cell.h"
#include "world/esm_text.h"

namespace f3 {
namespace {

std::string lower(std::string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = char(c + 32);
    return s;
}

// Tamaño de la rueda: en el original lo pone el programa y su valor no se conoce. El XML da sus medidas a tamaño 1
constexpr float kWheelScale = 1;

}  // namespace

void LoadCards::load(const EsmFile& esm, const GameData& data) {
    all_.clear();
    std::vector<SubRecord> subs;
    std::vector<uint8_t> scratch;
    for (const Record& r : esm.records()) {
        if (r.type != fourcc("LSCR") || !esm.subRecords(r, subs, scratch)) continue;
        LoadCard c;
        c.id = r.formId;
        c.mainMenu = (r.flags & 0x400) != 0;
        for (const SubRecord& s : subs) {
            if (s.type == fourcc("ICON")) c.icon = zstring(s);
            else if (s.type == fourcc("DESC")) c.text = zstring(s);
            else if (s.type == fourcc("LNAM") && s.size >= 4) {
                // Sitio; detrás, un mundo y una casilla: así salen también por zonas de un exterior, pero ninguna los trae
                uint32_t place = 0;
                std::memcpy(&place, s.data, 4);
                c.places.push_back(place);
            }
        }
        if (!c.icon.empty() && data.exists("textures\\" + lower(c.icon))) all_.push_back(std::move(c));
    }
}

std::vector<LoadCard> LoadCards::pick(uint32_t place, bool mainMenu, bool onlyPlace, std::mt19937& rng) const {
    std::vector<LoadCard> out;
    // Al azar y sin repetir, tampoco la ilustración
    auto take = [&](auto fits, int limit) {
        std::vector<const LoadCard*> can;
        for (const LoadCard& c : all_)
            if (fits(c)) can.push_back(&c);
        while (int(out.size()) < limit && !can.empty()) {
            const size_t i = std::uniform_int_distribution<size_t>(0, can.size() - 1)(rng);
            const LoadCard* c = can[i];
            can.erase(can.begin() + ptrdiff_t(i));
            if (std::none_of(out.begin(), out.end(), [&](const LoadCard& o) { return lower(o.icon) == lower(c->icon); })) out.push_back(*c);
        }
    };
    if (mainMenu) {
        take([](const LoadCard& c) { return c.mainMenu; }, kMaxMainMenu);
    } else {
        if (place)
            take([&](const LoadCard& c) { return std::find(c.places.begin(), c.places.end(), place) != c.places.end(); },
                 onlyPlace ? kMax : kOfPlace);
        if (!onlyPlace) take([](const LoadCard& c) { return c.places.empty(); }, kMax);
    }
    if (out.empty()) {
        LoadCard c;
        c.icon = "Interface\\Loading\\loading_screen01.dds";  // sWelcomeScreen1
        out.push_back(std::move(c));
    }
    return out;
}

int LoadCards::plate(const std::string& icon) {
    uint32_t n = 0;
    for (char c : lower(icon)) n = n * 33 + uint32_t(int32_t(int8_t(c)));
    return int(n % 100000);
}

void LoadShow::start(int cards, double now) {
    *this = LoadShow{};
    cards_ = cards;
    moveStart_ = statsAt_ = now;
}

bool LoadShow::update(double now, const MenuSlides& slides, bool nextReady) {
    bool changed = false;
    if (now - statsAt_ >= kStatSeconds) stats_ += kStats, statsAt_ = now, changed = true;
    if (cards_ <= 0) return changed;
    if (!settled_ && time(now) >= slides.length(move_)) {
        settled_ = changed = true;
        settledAt_ = now;
        text_ = slot_[at_];
        // Con una sola ficha pasa una vez, a ella misma, y se queda
        next_ = cards_ == 1 && move_ != MenuSlides::kEnter ? -1 : (text_ + 1) % cards_;
    } else if (settled_ && next_ >= 0 && nextReady && now - settledAt_ >= kCardSeconds) {
        settled_ = false;
        changed = true;
        at_ = 1 - at_;
        slot_[at_] = next_;
        next_ = text_ = -1;
        move_ = at_ ? MenuSlides::kNext : MenuSlides::kBack;
        moveStart_ = now;
    }
    return changed;
}

bool LoadView::load(std::string* error) {
    // Rótulos del programa: no están en los XML ni en el ESM
    doc_.label = [](const std::string& name) -> std::string {
        if (name == "sVDSGPlate") return "VDSG Plate";
        if (name == "sCurrentObjective") return "Current Objective";
        if (name == "sLevelProgress") return "Level Progress";
        return {};
    };
    if (!doc_.load("loading_menu.xml", error)) return false;
    if (const float s = doc_.number(doc_.find("LoadingMenu"), "menufade"); s > 0) fade_ = s;
    if (MenuTile* w = doc_.find("loading_pinwheel")) {
        MenuDoc::set(w, "user0", kWheelScale);
        doc_.changed();
        wheel_[0] = doc_.number(w, "x"), wheel_[1] = doc_.number(w, "y"), wheel_[2] = kWheelScale;
    }
    return true;
}

void LoadView::render(const State& s, std::vector<uint8_t>& out) {
    out.assign(size_t(MenuDoc::kW) * MenuDoc::kH * 4, 0);
    doc_.setOverlay(true);
    auto show = [&](const std::string& name, bool on) { MenuDoc::set(doc_.find(name), "visible", std::string(on ? "&true;" : "&false;")); };
    auto put = [&](const std::string& name, const std::string& t) { MenuDoc::set(doc_.find(name), "string", t); };
    const bool text = s.card && !s.card->text.empty();
    show("loading_info_text", text);
    show("loading_plateno_text2", text);
    if (text) {
        const int n = LoadCards::plate(s.card->icon);
        char b[48];
        std::snprintf(b, sizeof b, "VDSG MANUAL.%d.%02d", n / 100, n % 100);
        put("loading_info_text", s.card->text);
        put("loading_plateno_text2", b);
    }
    const LoadPlayer* p = s.player;
    show("loading_currobj_text", p && !p->objective.empty());
    if (p) put("loading_currobj_text", p->objective);
    show("loading_levelprog_meter", p != nullptr);
    if (p) {
        MenuTile* m = doc_.find("loading_levelprog_meter");
        MenuDoc::set(m, "user0", std::clamp(p->progress, 0.0f, 1.0f));
        MenuDoc::set(m, "user1", float(p->level));
    }
    for (int i = 0; i < LoadShow::kStats; ++i) {
        const std::string tile = "loading_stat" + std::to_string(i + 1);
        const bool on = p && !p->counters.empty();
        show(tile + "_label", on), show(tile + "_val", on);
        if (!on) continue;
        size_t k = size_t(s.stats + i);
        if (!s.order.empty()) k = size_t(s.order[k % s.order.size()]);
        const auto& c = p->counters[k % p->counters.size()];
        char b[24];
        std::snprintf(b, sizeof b, "%.0f", c.second);
        put(tile + "_label", utf8ToGameText(c.first)), put(tile + "_val", b);
    }
    doc_.draw(out);
}

}  // namespace f3
