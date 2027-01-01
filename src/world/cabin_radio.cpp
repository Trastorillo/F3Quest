#include "world/cabin_radio.h"

#include <algorithm>

namespace f3 {

namespace {

constexpr uint8_t kBack[4] = {14, 10, 6, 255}, kBar[4] = {44, 27, 10, 255}, kLit[4] = {104, 60, 14, 255}, kInk[4] = {255, 176, 64, 255},
                  kFaint[4] = {168, 110, 40, 255}, kRed[4] = {255, 84, 40, 255};
constexpr int kLetter = 12, kRowTop = 80, kRowStep = 26, kFoot = 214;

std::string cut(const std::string& s, int letters) {
    std::string p = vrtext::plain(s);
    if (int(p.size()) > letters) p.resize(size_t(std::max(0, letters)));
    return p;
}

}  // namespace

void CabinRadio::aboard(bool yes) {
    if (yes == aboard_) return;
    aboard_ = yes, dirty_ = true;
    if (yes && items_.empty() && !waiting_) open(code_, title_);
    apply();
}

void CabinRadio::open(const std::string& code, const std::string& title) {
    code_ = code, title_ = title;
    items_.clear(), first_ = 0;
    waiting_ = dirty_ = true, broken_ = false;
    if (look) look(code);
}

void CabinRadio::give(const std::string& list) {
    size_t at = list.find('\n');
    if (list.empty() || at == list.npos || !waiting_ || list.substr(0, at) != code_) return;  // de otra que ya no se mira
    waiting_ = false, dirty_ = true;
    for (++at; at < list.size() && items_.size() < 400;) {
        size_t end = std::min(list.find('\n', at), list.size());
        const std::string row = list.substr(at, end - at);
        at = end + 1;
        const size_t a = row.find('\t'), b = a == row.npos ? a : row.find('\t', a + 1);
        if (b == row.npos) continue;
        items_.push_back({row.substr(0, a), row.substr(a + 1, b - a - 1), row.substr(b + 1)});
    }
    broken_ = items_.empty();
    retry_ = 10;
}

void CabinRadio::update(float dt) {
    if (aboard_ && broken_ && (retry_ -= dt) <= 0) open(code_, title_);  // sin internet: otra vez al rato
}

void CabinRadio::hear(int state, const std::string& name) {
    if (!tuned_.on()) state = kOff;
    if (state == state_ && (name.empty() || name == name_)) return;
    state_ = state, dirty_ = true;
    if (!name.empty()) name_ = name;
}

// Que suene la elegida, si no es la que ya sonaba
void CabinRadio::apply() {
    const std::string want = aboard_ ? tuned_.id() : std::string();
    dirty_ = true;
    if (want == playing_) return;
    playing_ = want;
    state_ = want.empty() ? kOff : kTuning;
    if (play) play(want);
}

void CabinRadio::tune(const std::string& id, const std::string& name) {
    f3net::Radio r;
    if (!r.set(id)) return;
    r.stamp = tuned_.stamp + 1;
    tuned_ = r, name_ = name;
    apply();
}

bool CabinRadio::adopt(const f3net::Radio& r) {
    if (!r.newer(tuned_)) return false;
    tuned_ = r, name_.clear();
    apply();
    return true;
}

void CabinRadio::scroll(int rows) {
    const int last = std::max(0, int(items_.size()) - 1) / this->rows() * this->rows(), was = first_;
    first_ = std::clamp(first_ + rows, 0, last);
    dirty_ = dirty_ || first_ != was;
}

bool CabinRadio::press(const MenuHit& hit) {
    if (hit.kind == MenuHit::kRow) {
        if (hit.index < 0 || size_t(hit.index) >= items_.size()) return false;
        const Item i = items_[size_t(hit.index)];
        if (code_ == "?") open(i.id == "*" ? "" : i.id, i.name);
        else if (i.id == tuned_.id() && state_ != kFailed) tune("", "");  // la que suena: apagarla
        else playing_.clear(), tune(i.id, i.name);                        // y si no sonaba, otra vez
        return true;
    }
    if (hit.kind != MenuHit::kButton) return false;
    dirty_ = true;
    if (hit.index == kMore && more) return more(), true;
    switch (hit.index) {
        case kPlace:
            if (code_ == "?") open("", "WORLD TOP");
            else open("?", "COUNTRIES");
            break;
        case kSwitch:
            if (!tuned_.on()) return false;
            tune("", "");
            break;
        case kPrev: scroll(-this->rows()); break;
        case kNext: scroll(this->rows()); break;
        case kQuieter: volume_ = std::max(0, volume_ - 1); break;
        case kLouder: volume_ = std::min(10, volume_ + 1); break;
        default: return false;
    }
    return true;
}

bool CabinRadio::draw(vrtext::Canvas& c, MenuHits& hits, const MenuHit* over) {
    const int now = over ? over->kind * 1000 + over->index : -1;
    if (!dirty_ && now == over_) return false;
    dirty_ = false, over_ = now;
    if (c.w != kWide || c.h != kHigh) c.resize(kWide, kHigh);
    hits.all.clear(), ++hits.revision;
    hits.step = float(kRowStep) / kHigh;
    c.fill(0, 0, kWide, kHigh, kBack);
    const auto lit = [&](int kind, int index) { return over && over->kind == kind && over->index == index; };
    const auto hit = [&](int x0, int y0, int x1, int y1, int kind, int index) {
        hits.add(float(x0) / kWide, float(y0) / kHigh, float(x1) / kWide, float(y1) / kHigh, kind, index);
    };
    const auto button = [&](int x0, int y0, int x1, int y1, const std::string& s, int index) {
        c.fill(x0, y0, x1, y1, lit(MenuHit::kButton, index) ? kLit : kBar);
        c.text((x0 + x1 - int(s.size()) * kLetter) / 2 + 1, (y0 + y1) / 2 - 7, s, kInk);
        hit(x0, y0, x1, y1, MenuHit::kButton, index);
    };
    button(6, 6, 130, 36, code_ == "?" ? "WORLD TOP" : "COUNTRIES", kPlace);
    c.text(139, 14, "RADIO MUNDIAL", kFaint);
    button(kWide - 114, 6, kWide - 6, 36, tuned_.on() ? "TURN OFF" : "OFF", kSwitch);

    c.fill(6, 42, kWide - 6, 74, kBar);
    const char* const kSays[] = {"RADIO OFF", "TUNING...", "ON AIR", "NO SIGNAL"};
    const int said = tuned_.on() ? std::clamp(state_, int(kTuning), int(kFailed)) : int(kOff);
    c.text(14, 51, kSays[said], said == kFailed ? kRed : said == kOn ? kInk : kFaint);
    c.text(134, 51, cut(said == kOff ? title_ : name_, 22), said == kOff ? kFaint : kInk);

    if (waiting_ || broken_) {
        c.text(14, kRowTop + 50, waiting_ ? "SEARCHING THE WORLD..." : "NO INTERNET. TRYING AGAIN SOON", waiting_ ? kFaint : kRed);
    } else {
        const std::string on = tuned_.id();
        for (int r = 0; r < rows() && size_t(first_ + r) < items_.size(); ++r) {
            const Item& i = items_[size_t(first_ + r)];
            const int y = kRowTop + r * kRowStep;
            const bool mine = !on.empty() && i.id == on;
            if (lit(MenuHit::kRow, first_ + r)) c.fill(6, y, kWide - 6, y + kRowStep - 2, kLit);
            if (mine) c.fill(6, y, 11, y + kRowStep - 2, kRed);
            const std::string info = cut(i.info, 6);
            c.text(18, y + 5, cut(i.name, 25), mine ? kRed : kInk);
            c.text(kWide - 12 - int(info.size()) * kLetter, y + 5, info, kFaint);
            hit(6, y, kWide - 6, y + kRowStep, MenuHit::kRow, first_ + r);
        }
    }
    if (more) button(6, kRowTop + rows() * kRowStep + 1, kWide - 6, kFoot - 5, "SEATS AND LOCKER", kMore);
    button(6, kFoot, 50, kHigh - 6, "<", kPrev);
    button(56, kFoot, 100, kHigh - 6, ">", kNext);
    const int pages = std::max(1, (int(items_.size()) + rows() - 1) / rows());
    c.text(110, kFoot + 9, std::to_string(first_ / rows() + 1) + "/" + std::to_string(pages), kFaint);
    button(kWide - 218, kFoot, kWide - 170, kHigh - 6, "-", kQuieter);
    for (int k = 0; k < 10; ++k) c.fill(kWide - 162 + k * 10, kFoot + 9, kWide - 155 + k * 10, kHigh - 15, k < volume_ ? kInk : kBar);
    button(kWide - 54, kFoot, kWide - 6, kHigh - 6, "+", kLouder);
    return true;
}

RadioLine::RadioLine() {
    CabinRadio* const both[2] = {&cabin, &pip};
    for (int i = 0; i < 2; ++i) {
        both[i]->look = [this, i](const std::string& c) { ask(i, c); };
        both[i]->play = [this, i](const std::string& id) { want_[i] = id, again_[i] = true; };
    }
}

void RadioLine::ask(int who, const std::string& code) {
    code_[who] = code, pending_[who] = true;
    if (asking_ >= 0 && asking_ != who) return;  // cuando llegue la del otro
    asking_ = who;
    if (look) look(code);
}

void RadioLine::give(const std::string& list) {
    if (list.empty()) return;
    const int who = asking_;
    if (who < 0 || list.substr(0, list.find('\n')) != code_[who]) return;
    pending_[who] = false, asking_ = -1;
    (who ? pip : cabin).give(list);
    if (pending_[1 - who]) ask(1 - who, code_[1 - who]);
}

void RadioLine::update(float dt) {
    cabin.update(dt), pip.update(dt);
    const int i = want_[0].empty() ? 1 : 0;
    if (want_[i] != sent_ || (again_[i] && !want_[i].empty())) {
        sent_ = want_[i];
        if (play) play(sent_);
    }
    again_[0] = again_[1] = false;
}

}  // namespace f3
