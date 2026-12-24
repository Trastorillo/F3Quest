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
}

bool HelpSignal::mine(GameWorld& w, f3net::Beacon& out) const {
    out.name = f3net::cleanName(w.playerName());
    out.place = w.playerSpace(out.pos);
    out.data = data_;
    return !out.name.empty() && out.place;
}

void HelpSignal::toggle() {
    if (net_.raised()) {
        net_.lower();
        say(help_text::kTakenBack);
        return;
    }
    f3net::Beacon b;
    if (!world_ || !mine(*world_, b)) return say(help_text::kNotYet);  // aún sin nombre (el nacimiento)
    say(net_.raise(b) ? help_text::kSent : help_text::kNoNetwork);
}

void HelpSignal::detect() {
    if (net_.scanning()) return;
    net_.scan(now_);
    if (net_.scanning()) say(help_text::kLooking);
}

void HelpSignal::update(double now, GameWorld* w) {
    now_ = now;
    world_ = w;
    net_.log = log;
    f3net::Beacon b;
    if (w && net_.raised() && mine(*w, b)) net_.move(b);
    net_.update(now);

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
