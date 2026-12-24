#include "world/help_signal.h"

#include <algorithm>
#include <cstring>
#include <iterator>
#include <vector>

#include "world/character.h"
#include "world/game_world.h"

namespace f3 {
using f3net::Beacons;

void HelpSignal::attach(CharacterSystem& cs) {
    cs.saves.beaconOn = [this] { return net_.raised(); };
    cs.saves.toggleBeacon = [this] { toggle(); };
    cs.saves.searching = [this] { return net_.scanning(); };
    cs.saves.detectBeacons = [this] { detect(); };
    cs.saves.travelTo = [this](uint32_t id) { travelTo(id); };
    cs.saves.together = [this] { return visit_.together(); };
    cs.saves.goBack = [this] { goBack(); };
    net_.via(&relay_), visit_.via(&relay_);
    if (relay_.available()) {
        cs.saves.friendCode = [this] { return !relay_.hosting() ? "" : relay_.in() ? relay_.code() : std::string(help_text::kConnecting); };
        cs.saves.enterCode = [this] { enterCode(); };
    }
    visit_.tell = [this](FriendVisit::News n, const std::string& why) { news(n, why); };
    visit_.items().tell = [this](const std::string& s) { say(s); };
}

bool HelpSignal::mine(GameWorld& w, f3net::Beacon& out) const {
    out.name = f3net::cleanName(w.playerName());
    out.place = w.playerSpace(out.pos);
    out.data = data_;
    out.door = w.inCharGen() ? uint16_t(0) : visit_.door();
    return !out.name.empty() && out.place && !w.visiting();
}

void HelpSignal::toggle() {
    if (net_.raised()) {
        visit_.closeDoor();
        net_.lower();
        if (relay_.hosting()) relay_.leave();
        say(help_text::kTakenBack);
        return;
    }
    f3net::Beacon b;
    if (!world_ || !mine(*world_, b)) return say(help_text::kNotYet);  // aún sin nombre (el nacimiento)
    const bool ok = net_.raise(b);
    if (ok) {
        visit_.openDoor(b.name);
        if (!relay_.hosting()) net_.forgetOnline(), relay_.host();
    }
    say(ok ? help_text::kSent : help_text::kNoNetwork);
}

void HelpSignal::enterCode() {
    if (!askCode) return;
    if (!world_ || f3net::cleanName(world_->playerName()).empty()) return say(help_text::kNotYet);
    askCode([this](const std::string& typed) { joinCode(typed); });
}

void HelpSignal::joinCode(const std::string& typed) {
    if (visit_.together() || visit_.calling()) return say(help_text::kNotNow);
    if (f3net::cleanCode(typed).empty()) return say(help_text::nobody(typed));
    if (net_.raised()) toggle();  // quien va a ayudar no pide ayuda
    net_.forgetOnline();
    typed_ = f3net::cleanCode(typed);
    if (relay_.join(typed_)) say(help_text::kCalling);
}

void HelpSignal::updateOnline(double now) {
    relay_.log = log;
    if (relay_.hosting() && !net_.raised() && !visit_.guestHere()) relay_.leave();
    if (relay_.joined()) {  // mientras se siga su baliza, o se esté allí
        const auto& f = net_.found();
        if (!relay_.in() || net_.scanning() || visit_.busy() || std::any_of(f.begin(), f.end(), [](const Beacons::Found& o) { return o.at.relayed(); })) usedAt_ = now;
        if (now - usedAt_ > 5) relay_.leave();
    }
    relay_.update(now);
    for (const f3net::Relay::Event e : relay_.takeEvents()) {
        using E = f3net::Relay::Event;
        const bool host = relay_.hosting();
        switch (e) {
            case E::kIn:
                if (host) say(help_text::code(relay_.code()));
                else usedAt_ = now, net_.scan(now);
                break;
            case E::kNoServer: say(host ? help_text::kNoServer : help_text::kNoInternet); break;
            case E::kNobody: say(help_text::nobody(typed_)); break;
            case E::kFull: say(help_text::codeFull()); break;
        }
    }
}

void HelpSignal::travelTo(uint32_t id) {
    if (!world_ || visit_.away() || visit_.calling()) return;
    if (visit_.guestHere()) return say(help_text::kNotNow);  // con un invitado no se le deja solo
    std::string why;
    if (!world_->canVisit(&why)) return say(why);
    for (const Beacons::Found& f : net_.found()) {
        if (f.id != id) continue;
        const std::string me = f3net::cleanName(world_->playerName());
        if (me.empty()) return say(help_text::kNotYet);
        if (!f.beacon.door) return say(help_text::closed(f.beacon.name));
        visit_.closeDoor(), net_.lower();  // quien va a ayudar no pide ayuda
        say(help_text::traveling(f.beacon.name));
        visit_.travel(f.beacon.name, {f.at.ip, f.beacon.door}, me);
        return;
    }
}

void HelpSignal::goBack() {
    if (visit_.away()) return visit_.goBack();
    if (!visit_.guestHere()) return;
    const std::string who = visit_.friendName();
    visit_.closeDoor();
    net_.lower();
    say(help_text::left(who));
}

void HelpSignal::news(FriendVisit::News n, const std::string& why) {
    using N = FriendVisit::News;
    const std::string& who = visit_.friendName();
    switch (n) {
        case N::kNoAnswer: return say(help_text::noAnswer(who));
        case N::kWait: return say(help_text::waiting(who));
        case N::kVersion: return say(help_text::kVisitVersion);
        case N::kData: return say(help_text::kVisitData);
        case N::kBusy: return say(help_text::full(who));
        case N::kFailed: return say(help_text::kFailed);
        case N::kBadMoment: return say(why.empty() ? help_text::kNotNow : why);
        case N::kArrived: return say(help_text::arrived(who));
        case N::kBack: return say(help_text::kHome);
        case N::kEnded: return say(help_text::ended(who));
        case N::kLostHost: return say(help_text::cut(who));
        case N::kGuestHere: return say(help_text::here(who));
        case N::kGuestLeft: {  // ya ha ayudado. En un corte la baliza sigue, para que pueda volver
            const std::string name = who;
            visit_.closeDoor();
            net_.lower();
            return say(help_text::left(name));
        }
        case N::kGuestLost: return say(help_text::dropped(who));
    }
}

void HelpSignal::detect() {
    if (net_.scanning()) return;
    net_.scan(now_);
    if (net_.scanning()) say(help_text::kLooking);
}

void HelpSignal::update(double now, GameWorld* w, bool ready, const f3net::Pose* mine_) {
    now_ = now;
    world_ = w;
    net_.log = visit_.log = log;
    updateOnline(now);
    visit_.update(now, w, ready, mine_);
    f3net::Beacon b;
    if (w && net_.raised() && mine(*w, b)) net_.move(b);
    net_.update(now);
    relay_.flush(now);

    if (!w) return;  // lo que haya pasado se dice cuando vuelva a haber partida
    std::vector<GameWorld::Friend> all;
    for (const Beacons::Found& f : net_.found()) {
        GameWorld::Friend g;
        g.id = f.id, g.name = f.beacon.name, g.space = f.beacon.place;
        std::memcpy(g.pos, f.beacon.pos, sizeof(g.pos));
        all.push_back(std::move(g));
    }
    w->setFriends(all);
    // Si sale o no en el mapa solo cambia al pasar de un sitio a otro, él o el jugador
    const uint32_t map = all.empty() ? 0 : w->mapWorld();
    std::map<uint32_t, bool> was = onMap_;
    for (const GameWorld::Friend& g : all) {
        float at[3];
        if (map == mapOf_ && onMap_.count(g.id) && place_[g.id] == g.space) continue;
        place_[g.id] = g.space;
        onMap_[g.id] = w->friendAt(g, true, at);
    }
    mapOf_ = map;
    bool news = false;
    std::vector<uint32_t> said;
    for (const Beacons::Event& e : net_.takeEvents()) {
        news = true;
        switch (e.what) {
            case Beacons::Event::kFound:
                said.push_back(e.id);
                w->radioSignal(true);
                say(onMap_.count(e.id) && onMap_[e.id] ? help_text::found(e.name) : help_text::away(e.name));
                break;
            case Beacons::Event::kRemoved: w->radioSignal(false), say(help_text::removed(e.name)); break;
            case Beacons::Event::kLost: w->radioSignal(false), say(help_text::lost(e.name)); break;
            case Beacons::Event::kNone: say(help_text::kNone); break;
            case Beacons::Event::kVersion: say(help_text::kVersion); break;
            case Beacons::Event::kData: say(help_text::kData); break;
            case Beacons::Event::kNoNetwork: say(help_text::kNoNetwork); break;
        }
    }
    for (const GameWorld::Friend& g : all)
        if (auto o = was.find(g.id); o != was.end() && o->second != onMap_[g.id] && std::find(said.begin(), said.end(), g.id) == said.end())
            news = true, say(help_text::moved(g.name, onMap_[g.id]));
    for (auto it = onMap_.begin(); it != onMap_.end();)
        it = std::any_of(all.begin(), all.end(), [&](const GameWorld::Friend& g) { return g.id == it->first; }) ? std::next(it) : onMap_.erase(it);
    // Con el mapa abierto, las marcas se mueven cada segundo
    if (changed && (news || all.size() != friends_ || (!all.empty() && now - drawnAt_ > 1))) drawnAt_ = now, changed();
    friends_ = all.size();
}

}  // namespace f3
